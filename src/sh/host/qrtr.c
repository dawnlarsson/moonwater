/*
        src/sh/host/qrtr.c: the services a phone's modem asks of the phone,
        spoken over the kernel's QRTR sockets: its remote file system and
        its file server.

        A run of src/sh/host.c, which includes this file where the run stood:
        it is compiled only as part of that file, with its statics and macros,
        and never on its own.

        A Snapdragon phone's modem keeps its own files (the EFS: its settings,
        calibration and identity) on the phone's disk, in the partitions
        modemst1, modemst2, fsc and fsg, and it reads them through a service
        of the phone's (QMI service 14, the remote file system) that copies
        sectors between those partitions and a region of memory the two
        share (the device tree's qcom,rmtfs-mem node, which the kernel's
        qcom_rmtfs_mem driver hands out as /dev/qcom_rmtfs_memN). Its other
        files (the Wi-Fi processor's own code, wlanmdsp.mbn, and the carrier
        profiles under modem_pr) it fetches over TFTP from a server of the
        phone's (service 4096). A modem with neither never finishes starting,
        and the Wi-Fi of these phones (ath10k_snoc) answers through it, so
        both are served here, by one process of Moonwater's own, started
        before the modem is (radio_switch, and the lifeline when it links the
        firmware with Wi-Fi on). Nothing starts it while the radios are off.

        The remote file system is served from memory: each partition the
        modem opens is read whole once, its reads are answered from that
        copy and its writes go into that copy, so the modem sees what it
        wrote for as long as this process lives, and nothing is ever written
        to the disk. Its files on the disk stay as the phone came.

        The file server reads from the firmware partitions the lifeline
        mounted read-only (the modem's and apnhlos's image directories and
        vendor's firmware directory), and reads and writes the modem's
        scratch files in a small memory filesystem of its own, whose size is
        a hundredth of the machine's memory. A name is resolved under its
        directory and never above it, through no link that leaves it; a write
        is taken only into the scratch directory.

        Both answer the modem and only the modem: a request from this
        machine's own node (any program here can open a QRTR socket) is
        dropped unanswered.

        The wire: a QRTR datagram from a node and port; the name service's
        news (a node gone, a client gone) comes from its control port. A QMI
        message is a header (its type, 0 for a request and 2 for a response;
        a transaction number, the message's number and the length of what
        follows, each 16 bits, little-endian) and then records of a type
        byte, a 16-bit length and that many bytes. TFTP is RFC 1350's, with
        the options of RFC 2347 (blksize, tsize, the window wsize) and the
        modem's own: timeoutms, rsize (bytes to send at most) and seek (where
        in the file to start).
*/

#define QRTR_FAMILY 42                  // AF_QIPCRTR
#define QRTR_CONTROL_PORT 0xfffffffeu   // the name service's port on every node
#define QRTR_BYE 3                      // a node gone: its clients with it
#define QRTR_NEW_SERVER 4               // a service published
#define QRTR_DEL_CLIENT 6               // a port on a node closed
#define QRTR_CONTROL_SIZE 20            // a control message: its command and four words
#define QRTR_UNREAD 0x541b              // FIONREAD: the length of the datagram waiting
#define QRTR_LOCK HOST_STATE "/qrtr.lock"
#define QRTR_RMTFS_SERVICE 14
#define QRTR_TFTP_SERVICE 4096
#define QRTR_VERSION 1                  // both services' version; the instance is 0

#define QMI_REQUEST 0
#define QMI_RESPONSE 2
#define QMI_HEADER 7
#define QMI_RECORD 3                    // a record's type byte and length

#define RMTFS_CLASS "/sys/class/rmtfs"
#define RMTFS_CLIENT 1                  // the modem's region (qcom,client-id)
#define RMTFS_SECTOR 512
#define RMTFS_OPEN 1
#define RMTFS_CLOSE 2
#define RMTFS_IOVEC 3
#define RMTFS_ALLOCATE 4
#define RMTFS_DEVICE_ERROR 5
#define RMTFS_INTERNAL 1                // the error words of a failed answer
#define RMTFS_MALFORMED 2
#define RMTFS_ENTRY 12                  // one iovec entry: sector, physical address, sectors
//      A uevent is built in the kernel's UEVENT_BUFFER_SIZE, so none is longer.
#define RMTFS_UEVENT_ROOM 2048

#define TFTP_READ 1
#define TFTP_WRITE 2
#define TFTP_DATA 3
#define TFTP_ACK 4
#define TFTP_ERROR 5
#define TFTP_OACK 6
#define TFTP_NOT_FOUND 1
#define TFTP_ACCESS 2
#define TFTP_FULL 3
#define TFTP_BAD 4
#define TFTP_OPTIONS 8
#define TFTP_BLOCK 512                  // RFC 1350's block, when the request names none
#define TFTP_BLOCK_LEAST 8              // RFC 2348's range
#define TFTP_BLOCK_MOST 65464
#define TFTP_WINDOW_MOST 65535          // RFC 7440's
#define TFTP_TIMEOUT_MS 1000            // the modem's own default for timeoutms
#define TFTP_TIMEOUT_MOST_MS 255000
//      A transfer nobody has spoken on for this many of its timeouts is
//      dropped: the modem would have asked again long before.
#define TFTP_PATIENCE 10
#define TFTP_SCRATCH HOST_STATE "/modem"
#define TFTP_PARTS HOST_FIRMWARE_PARTS

typedef struct
{
        p16 family;
        p16 padding;
        p32 node;
        p32 port;
} qrtr_address;

_Static_assert(sizeof(qrtr_address) == 12, "struct sockaddr_qrtr is 12 bytes");

/* A datagram's room, grown to the largest one met. */
typedef struct
{
        p8 address_to bytes;
        positive room;
} qrtr_buffer;

/* One line in the kernel log, after the services' own words. */
static fn qrtr_said(string_address what, string_address name, string_address more)
{
        string_address line[] = {"modem services: ", what, name ? name : (string_address) "",
                                 more ? more : (string_address) "", null};

        host_kmsg(line);
}

/* A socket of the family, or the error. */
static bipolar qrtr_open(void)
{
        return socket_new(QRTR_FAMILY, SOCK_DGRAM | SOCK_CLOEXEC, 0);
}

/* The node and port the socket has, which the kernel gives it on its first
   send if it had none. */
static bool qrtr_self(bipolar handle, qrtr_address address_to self)
{
        p32 size = sizeof(*self);

        memory_zero(self, sizeof(*self));
        return socket_name((b32)handle, self, address_of size) >= 0 && self->family == QRTR_FAMILY;
}

static bipolar qrtr_send(bipolar handle, const qrtr_address address_to to, const p8 address_to bytes,
                         positive length)
{
        qrtr_address copy = *to;

        return socket_send((b32)handle, (address_any)bytes, length, 0, address_of copy, sizeof(copy));
}

/* The service published to this node's name service, which tells the modem
   where it is; the node and port the kernel takes from the sender. */
static bool qrtr_publish(bipolar handle, p32 service)
{
        p8 message[QRTR_CONTROL_SIZE];
        qrtr_address self;
        qrtr_address control;

        if (!qrtr_self(handle, address_of self))
                return false;
        memory_zero(message, sizeof(message));
        memory_store_unaligned(p32, message, QRTR_NEW_SERVER);
        memory_store_unaligned(p32, message + 4, service);
        memory_store_unaligned(p32, message + 8, QRTR_VERSION);
        memory_store_unaligned(p32, message + 12, self.node);
        memory_store_unaligned(p32, message + 16, self.port);
        control = self;
        control.port = QRTR_CONTROL_PORT;
        return qrtr_send(handle, address_of control, message, sizeof(message)) == (bipolar)sizeof(message);
}

/* A socket made and its service published, or -1. */
static bipolar qrtr_serve(p32 service)
{
        bipolar handle = qrtr_open();

        if (handle < 0)
                return -1;
        if (!qrtr_publish(handle, service))
        {
                system_close(handle);
                return -1;
        }
        return handle;
}

/* The datagram waiting, into a buffer as long as it is: its length, or the
   error. */
static bipolar qrtr_receive(bipolar handle, qrtr_buffer address_to buffer, qrtr_address address_to from)
{
        b32 waiting = 0;
        p32 size = sizeof(*from);
        bipolar asked = system_call_3(syscall(ioctl), (positive)handle, QRTR_UNREAD, (positive)address_of waiting);
        positive want = asked >= 0 && waiting > 0 ? (positive)waiting : 1;

        if (asked < 0)
                return asked;
        if (want > buffer->room && !memory_reserve((address_any address_to)address_of buffer->bytes,
                                                   address_of buffer->room, 0, want, 1, want))
                return -12;
        memory_zero(from, sizeof(*from));
        return socket_receive((b32)handle, buffer->bytes, buffer->room, MSG_DONTWAIT, from, address_of size);
}

/* Whether a sender is the modem: anyone but this machine's own node. */
static bool qrtr_remote(const qrtr_address address_to from, p32 own)
{
        return from->family == QRTR_FAMILY && from->node != own;
}

// The remote file system ---------------------------------------------

/* The partitions the modem may name, and the label of each on the disk. */
static const string_address rmtfs_labels[] = {
    "modemst1", "modemst2", "fsc", "fsg", "study", "tunning", "oem_stanvbk", "oem_dycnvbk",
};

static const struct
{
        string_address asked;
        p8 label;
} rmtfs_names[] = {
    {"/boot/modem_fs1", 0},     {"/boot/modem_fs2", 1},     {"/boot/modem_fsc", 2},
    {"/boot/modem_fsg", 3},     {"/boot/modem_study", 4},   {"/boot/modem_tunning", 5},
    {"/boot/modem_tng", 5},     {"/oem/nvbk/static", 6},    {"/oem/nvbk/dynamic", 7},
    {"/oppo/oem_partion", 6},
};

/* A partition as read, with the modem's writes since. */
typedef struct
{
        p8 address_to bytes;
        positive size;
        positive room;
        bool read;
} rmtfs_copy;

/* What the modem holds open: the node, and the label's index. */
typedef struct
{
        p32 node;
        p32 label;
        bool open;
} rmtfs_caller;

typedef struct
{
        bipolar socket;
        bipolar memory;                         // the shared region's device
        p64 base;                               // its physical address
        p64 size;
        p8 slot[4];
        rmtfs_copy copies[array_count(rmtfs_labels)];
        rmtfs_caller address_to callers;
        positive caller_room;
        positive caller_count;
} rmtfs_service;

/* A hexadecimal number as sysfs says it (with or without 0x); false when
   there is none or it does not fit. */
static bool rmtfs_hex(string_address text, p64 address_to value)
{
        p64 sum = 0;
        positive digits = 0;

        if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X'))
                text += 2;
        for (; *text; text++, digits++)
        {
                p8 c = *text;
                p64 digit = c >= '0' && c <= '9'   ? (p64)(c - '0')
                            : c >= 'a' && c <= 'f' ? (p64)(c - 'a' + 10)
                            : c >= 'A' && c <= 'F' ? (p64)(c - 'A' + 10)
                                                   : 16;

                if (digit == 16 || sum >> 60)
                        return false;
                sum = sum << 4 | digit;
        }
        address_to value = sum;
        return digits > 0;
}

/* The modem's region: the rmtfs device whose client is the modem's, its
   address and size from its own attributes. */
static bool rmtfs_region_visit(string_address directory, string_address name, address_any opaque)
{
        rmtfs_service address_to service = (rmtfs_service address_to)opaque;
        p8 path[HOST_PATH_ROOM];
        p8 value[HOST_NAME_ROOM];
        p64 client = 0;

        if (service->memory >= 0 || !host_join(path, sizeof(path), directory, "/", name, "/client_id") ||
            host_read_kernel(path, value, sizeof(value)) <= 0 || !rmtfs_hex(value, address_of client) ||
            !host_join(path, sizeof(path), directory, "/", name, "/phys_addr") ||
            host_read_kernel(path, value, sizeof(value)) <= 0 || !rmtfs_hex(value, address_of service->base) ||
            !host_join(path, sizeof(path), directory, "/", name, "/size") ||
            host_read_kernel(path, value, sizeof(value)) <= 0 || !rmtfs_hex(value, address_of service->size) ||
            !host_join(path, sizeof(path), "/dev/", name))
                return true;
        //      client_id is said in decimal; the one digit the modem's has
        //      reads the same either way.
        if (client != RMTFS_CLIENT || !service->size || service->base + service->size < service->base)
                return true;
        service->memory = system_open_at(AT_FDCWD, path, FILE_READ_WRITE | O_CLOEXEC | O_NOFOLLOW);
        return service->memory < 0;
}

typedef struct
{
        string_address label;
        string_address slot;
        p8 device[HOST_PATH_ROOM];
        bool exact;
} rmtfs_find;

/* The block device whose partition name is the label, or the label with the
   running slot's suffix; the bare label wins. */
static bool rmtfs_find_visit(string_address directory, string_address name, address_any opaque)
{
        rmtfs_find address_to find = (rmtfs_find address_to)opaque;
        p8 path[HOST_PATH_ROOM];
        p8 slotted[STORAGE_PARTLABEL_ROOM];
        p8 text[RMTFS_UEVENT_ROOM];
        string_address device = null;
        string_address partition = null;
        bipolar got;

        if (!host_join(path, sizeof(path), directory, "/", name, "/uevent") ||
            (got = file_slurp_once_at(AT_FDCWD, path, text, sizeof(text) - 1)) <= 0)
                return true;
        text[got] = end;
        for (p8 address_to line = text; *line;)
        {
                p8 address_to next = line;

                while (*next && *next != '\n')
                        next++;
                if (*next)
                        *next++ = end;
                if (host_starts(line, "DEVNAME="))
                        device = line + sizeof("DEVNAME=") - 1;
                else if (host_starts(line, "PARTNAME="))
                        partition = line + sizeof("PARTNAME=") - 1;
                line = next;
        }
        if (!device || !partition)
                return true;
        if (string_compare_folded(partition, find->label) == 0)
        {
                find->exact = host_join(find->device, sizeof(find->device), "/dev/", device);
                return !find->exact;
        }
        if (find->slot[0] && !find->device[0] && host_join(slotted, sizeof(slotted), find->label, find->slot) &&
            string_compare_folded(partition, slotted) == 0 &&
            !host_join(find->device, sizeof(find->device), "/dev/", device))
                find->device[0] = end;
        return true;
}

/* The partition read whole into its copy, once; false when it cannot be. */
static bool rmtfs_copy_read(rmtfs_service address_to service, p32 label)
{
        rmtfs_copy address_to copy = address_of service->copies[label];
        rmtfs_find find = {rmtfs_labels[label], (string_address)service->slot, {0}, false};
        positive taken = 0;
        bipolar handle;
        bipolar size;

        if (copy->read)
                return true;
        host_each_entry("/sys/class/block", rmtfs_find_visit, address_of find);
        if (!find.device[0])
        {
                qrtr_said("no partition ", rmtfs_labels[label], " on the disk");
                return false;
        }
        handle = system_open_at(AT_FDCWD, find.device, FILE_READ | O_CLOEXEC | O_NOFOLLOW);
        if (handle < 0)
                return false;
        size = system_seek(handle, 0, FILE_SEEK_END);
        if (size > 0 && memory_reserve((address_any address_to)address_of copy->bytes, address_of copy->room, 0,
                                       (positive)size, 1, (positive)size))
                while (taken < (positive)size)
                {
                        bipolar got = system_call_4(syscall(pread64), (positive)handle,
                                                    (positive)(copy->bytes + taken), (positive)size - taken, taken);

                        if (got == -4)
                                continue;
                        if (got <= 0)
                                break;
                        taken += (positive)got;
                }
        system_close(handle);
        if (size <= 0 || taken != (positive)size)
        {
                qrtr_said("could not read ", find.device, null);
                return false;
        }
        copy->size = (positive)size;
        copy->read = true;
        qrtr_said("the modem's ", rmtfs_labels[label], ", served from memory; the disk is not written");
        return true;
}

/* The record of a type in a message's records: its bytes and length. */
static bool qmi_record(const p8 address_to records, positive length, p8 type, const p8 address_to address_to value,
                       positive address_to value_length)
{
        positive at = 0;

        while (length - at >= QMI_RECORD)
        {
                positive size = memory_load_unaligned(p16, records + at + 1);

                if (size > length - at - QMI_RECORD)
                        return false;
                if (records[at] == type)
                {
                        address_to value = records + at + QMI_RECORD;
                        address_to value_length = size;
                        return true;
                }
                at += QMI_RECORD + size;
        }
        return false;
}

/* A 32-bit record of the type, exactly four bytes. */
static bool qmi_word(const p8 address_to records, positive length, p8 type, p32 address_to value)
{
        const p8 address_to at;
        positive size;

        if (!qmi_record(records, length, type, address_of at, address_of size) || size != 4)
                return false;
        address_to value = memory_load_unaligned(p32, at);
        return true;
}

/* The answer to a request: its result and, for one that went through, the
   value the request asks for (a record of type 0x10, size bytes). */
static fn rmtfs_answer(rmtfs_service address_to service, const qrtr_address address_to to, p16 transaction,
                       p16 message, p16 error, const p8 address_to value, positive size)
{
        p8 answer[QMI_HEADER + QMI_RECORD + 4 + QMI_RECORD + 8];
        positive length = QMI_HEADER;

        if (error || size > 8)
                size = 0;
        answer[0] = QMI_RESPONSE;
        memory_store_unaligned(p16, answer + 1, transaction);
        memory_store_unaligned(p16, answer + 3, message);
        answer[length] = 2;
        memory_store_unaligned(p16, answer + length + 1, 4);
        memory_store_unaligned(p16, answer + length + 3, (p16)(error ? 1 : 0));
        memory_store_unaligned(p16, answer + length + 5, error);
        length += QMI_RECORD + 4;
        if (size)
        {
                answer[length] = 0x10;
                memory_store_unaligned(p16, answer + length + 1, (p16)size);
                memory_copy(answer + length + QMI_RECORD, value, size);
                length += QMI_RECORD + size;
        }
        memory_store_unaligned(p16, answer + 5, (p16)(length - QMI_HEADER));
        if (qrtr_send(service->socket, to, answer, length) < 0)
                qrtr_said("an answer to the modem could not be sent", null, null);
}

/* The caller the modem names, when it is one this node holds open. */
static rmtfs_caller address_to rmtfs_caller_of(rmtfs_service address_to service, p32 node, p32 id)
{
        rmtfs_caller address_to caller;

        if (id >= service->caller_count)
                return null;
        caller = address_of service->callers[id];
        return caller->open && caller->node == node ? caller : null;
}

/* Open: the partition the path names, read once, and a caller for it (the
   one this node already has for it, else a free one, else a new one). */
static p16 rmtfs_open(rmtfs_service address_to service, p32 node, const p8 address_to records, positive length,
                      p32 address_to id)
{
        const p8 address_to path;
        positive size;
        positive found = array_count(rmtfs_names);
        positive free = service->caller_count;

        if (!qmi_record(records, length, 1, address_of path, address_of size))
                return RMTFS_MALFORMED;
        //      A string the modem ends with its NUL is the same name.
        if (size && path[size - 1] == end)
                size--;
        for (positive at = 0; at < array_count(rmtfs_names); at++)
                if (string_length(rmtfs_names[at].asked) == size &&
                    memory_compare(rmtfs_names[at].asked, path, size) == 0)
                        found = at;
        if (found == array_count(rmtfs_names))
        {
                p8 asked[HOST_NAME_ROOM];
                positive shown = size < sizeof(asked) - 1 ? size : sizeof(asked) - 1;

                for (positive at = 0; at < shown; at++)
                        asked[at] = path[at] >= 0x20 && path[at] < 0x7f ? path[at] : '?';
                asked[shown] = end;
                qrtr_said("the modem asked for ", asked, ", which is no partition of its");
                return RMTFS_INTERNAL;
        }
        if (!rmtfs_copy_read(service, rmtfs_names[found].label))
                return RMTFS_INTERNAL;
        for (positive at = 0; at < service->caller_count; at++)
        {
                rmtfs_caller address_to caller = address_of service->callers[at];

                if (caller->open && caller->node == node && caller->label == rmtfs_names[found].label)
                {
                        address_to id = (p32)at;
                        return 0;
                }
                if (!caller->open && free == service->caller_count)
                        free = at;
        }
        if (free == service->caller_count)
        {
                if (free >= 0xffffffffu ||
                    !memory_reserve((address_any address_to)address_of service->callers, address_of service->caller_room,
                                    service->caller_count, service->caller_count + 1, sizeof(rmtfs_caller), 8))
                        return RMTFS_INTERNAL;
                service->caller_count++;
        }
        service->callers[free] = (rmtfs_caller){node, rmtfs_names[found].label, true};
        address_to id = (p32)free;
        return 0;
}

/* The bytes between the copy and the region, all of them: a read of the
   partition is a write to the region, a write of it a read from there. */
static bool rmtfs_region_move(rmtfs_service address_to service, p8 address_to bytes, positive size, p64 at,
                              bool into_region)
{
        positive done = 0;

        while (done < size)
        {
                bipolar moved = into_region ? system_call_4(syscall(pwrite64), (positive)service->memory,
                                                            (positive)(bytes + done), size - done, (positive)(at + done))
                                            : system_call_4(syscall(pread64), (positive)service->memory,
                                                            (positive)(bytes + done), size - done, (positive)(at + done));

                if (moved == -4)
                        continue;
                if (moved <= 0)
                        return false;
                done += (positive)moved;
        }
        return true;
}

/* Read and write: each entry's sectors between the partition's copy and the
   region, every bound checked before any byte moves. A read past the
   partition's end is zeros, as the disk would never have them; a write
   there is refused. */
static p16 rmtfs_iovec(rmtfs_service address_to service, p32 node, const p8 address_to records, positive length)
{
        const p8 address_to direction;
        const p8 address_to entries;
        positive size;
        positive entries_size;
        p32 id;
        rmtfs_caller address_to caller;
        rmtfs_copy address_to copy;
        bool writing;
        positive count;
        static const p8 zeros[RMTFS_SECTOR];

        if (!qmi_word(records, length, 1, address_of id) ||
            !qmi_record(records, length, 2, address_of direction, address_of size) || size != 1 ||
            !qmi_record(records, length, 3, address_of entries, address_of entries_size) || entries_size < 1)
                return RMTFS_MALFORMED;
        count = entries[0];
        if (entries_size != 1 + count * RMTFS_ENTRY)
                return RMTFS_MALFORMED;
        caller = rmtfs_caller_of(service, node, id);
        if (!caller)
                return RMTFS_INTERNAL;
        copy = address_of service->copies[caller->label];
        writing = direction[0] != 0;
        for (positive at = 0; at < count; at++)
        {
                const p8 address_to entry = entries + 1 + at * RMTFS_ENTRY;
                p64 offset = (p64)memory_load_unaligned(p32, entry) * RMTFS_SECTOR;
                p64 physical = memory_load_unaligned(p32, entry + 4);
                p64 bytes = (p64)memory_load_unaligned(p32, entry + 8) * RMTFS_SECTOR;

                if (physical < service->base || bytes > service->size ||
                    physical - service->base > service->size - bytes ||
                    (writing && (offset > copy->size || bytes > copy->size - offset)))
                        return RMTFS_INTERNAL;
        }
        for (positive at = 0; at < count; at++)
        {
                const p8 address_to entry = entries + 1 + at * RMTFS_ENTRY;
                p64 offset = (p64)memory_load_unaligned(p32, entry) * RMTFS_SECTOR;
                p64 region = memory_load_unaligned(p32, entry + 4) - service->base;
                p64 bytes = (p64)memory_load_unaligned(p32, entry + 8) * RMTFS_SECTOR;
                p64 held = offset >= copy->size ? 0 : copy->size - offset < bytes ? copy->size - offset : bytes;

                if (writing)
                {
                        if (!rmtfs_region_move(service, copy->bytes + offset, bytes, region, false))
                                return RMTFS_INTERNAL;
                        continue;
                }
                if (held && !rmtfs_region_move(service, copy->bytes + offset, held, region, true))
                        return RMTFS_INTERNAL;
                for (p64 zero = held; zero < bytes; zero += RMTFS_SECTOR)
                        if (!rmtfs_region_move(service, (p8 address_to)zeros,
                                               bytes - zero < RMTFS_SECTOR ? bytes - zero : RMTFS_SECTOR,
                                               region + zero, true))
                                return RMTFS_INTERNAL;
        }
        return 0;
}

/* One request from the modem, answered. */
static fn rmtfs_request(rmtfs_service address_to service, const qrtr_address address_to from, const p8 address_to bytes,
                        positive length)
{
        const p8 address_to records = bytes + QMI_HEADER;
        positive size = length - QMI_HEADER;
        p16 transaction;
        p16 message;
        p16 error = 0;
        p32 id = 0;
        p32 wanted = 0;
        p64 address = 0;
        p8 value[8];
        positive value_size = 0;

        if (length < QMI_HEADER || bytes[0] != QMI_REQUEST || memory_load_unaligned(p16, bytes + 5) != size)
                return;
        transaction = memory_load_unaligned(p16, bytes + 1);
        message = memory_load_unaligned(p16, bytes + 3);
        switch (message)
        {
        case RMTFS_OPEN:
                error = rmtfs_open(service, from->node, records, size, address_of id);
                memory_store_unaligned(p32, value, id);
                value_size = 4;
                break;
        case RMTFS_CLOSE:
                if (!qmi_word(records, size, 1, address_of id))
                        error = RMTFS_MALFORMED;
                else if (!rmtfs_caller_of(service, from->node, id))
                        error = RMTFS_INTERNAL;
                else
                        service->callers[id].open = false;
                break;
        case RMTFS_IOVEC:
                error = rmtfs_iovec(service, from->node, records, size);
                break;
        case RMTFS_ALLOCATE:
                //      The region is the one buffer there is: any size it
                //      holds is answered with its address.
                if (!qmi_word(records, size, 1, address_of id) || !qmi_word(records, size, 2, address_of wanted))
                        error = RMTFS_MALFORMED;
                else if (wanted > service->size)
                        error = RMTFS_INTERNAL;
                address = service->base;
                memory_store_unaligned(p64, value, address);
                value_size = 8;
                break;
        case RMTFS_DEVICE_ERROR:
                if (!qmi_word(records, size, 1, address_of id))
                        error = RMTFS_MALFORMED;
                else if (!rmtfs_caller_of(service, from->node, id))
                        error = RMTFS_INTERNAL;
                value[0] = 0;
                value_size = 1;
                break;
        default:
                return;
        }
        rmtfs_answer(service, from, transaction, message, error, value, value_size);
}

// The file server ----------------------------------------------------

/* Where a name the modem asks for may be found: its namespace, the part of
   the name kept, and the directories under the firmware partitions it is
   looked for in, first to last. */
static const struct
{
        string_address prefix;
        positive keep;                          // bytes of the prefix that stay on the name
        string_address roots[2];
} tftp_spaces[] = {
    {"/readonly/firmware/image/", 0, {TFTP_PARTS "/modem/image", TFTP_PARTS "/apnhlos/image"}},
    {"/readonly/firmware/modem_pr/", sizeof("modem_pr/") - 1,
     {TFTP_PARTS "/modem/image", TFTP_PARTS "/apnhlos/image"}},
    {"/readonly/vendor/firmware_mnt/image/", 0, {TFTP_PARTS "/modem/image", TFTP_PARTS "/apnhlos/image"}},
    {"/readonly/vendor/firmware/", 0, {TFTP_PARTS "/vendor/firmware", null}},
    {"/readwrite/", 0, {TFTP_SCRATCH, null}},
};

typedef struct
{
        bipolar socket;                         // connected to the asker, a port of its own
        qrtr_address peer;
        bipolar file;
        bool writing;
        p64 start;                              // seek: the file's byte block 1 starts at
        p64 limit;                              // the bytes a read sends at most
        positive block;
        positive window;
        p64 done;                               // blocks acknowledged (read) or taken (write)
        p64 sent;                               // blocks sent, the most of them (read)
        p64 patience;                           // nanoseconds a quiet transfer is kept
        p64 heard;                              // when the asker last spoke
        p8 address_to packet;
        positive packet_room;
} tftp_transfer;

typedef struct
{
        bipolar socket;
        tftp_transfer address_to transfers;
        positive transfer_room;
        positive transfer_count;
} tftp_service;

/* Whether the rest of a name is one under its directory: not empty, no
   empty part, no . or .. part, no control byte, no backslash. */
static bool tftp_name_plain(string_address name)
{
        string_address part = name;

        if (!*name)
                return false;
        for (string_address at = name;; at++)
        {
                if (*at == '/' || !*at)
                {
                        positive size = (positive)(at - part);

                        if (!size || (size == 1 && part[0] == '.') || (size == 2 && part[0] == '.' && part[1] == '.'))
                                return false;
                        if (!*at)
                                return true;
                        part = at + 1;
                        continue;
                }
                if (*at < 0x20 || *at == 0x7f || *at == '\\')
                        return false;
        }
}

/* The file a name opens, as the request asks (a write only in the scratch
   directory): resolved beneath its root, through no link that leaves it and
   no magic link, and a regular file. The handle, or -1 with *why the
   protocol's error. */
static bipolar tftp_open(string_address name, bool writing, p16 address_to why)
{
        address_to why = TFTP_NOT_FOUND;
        for (positive space = 0; space < array_count(tftp_spaces); space++)
        {
                positive prefix = string_length(tftp_spaces[space].prefix);
                string_address rest;

                if (string_compare_max(name, tftp_spaces[space].prefix, prefix) != 0)
                        continue;
                rest = name + prefix - tftp_spaces[space].keep;
                if (!tftp_name_plain(rest) || (writing && !string_equals(tftp_spaces[space].roots[0], TFTP_SCRATCH)))
                {
                        address_to why = TFTP_ACCESS;
                        return -1;
                }
                for (positive at = 0; at < array_count(tftp_spaces[space].roots) && tftp_spaces[space].roots[at]; at++)
                {
                        struct
                        {
                                p64 flags;
                                p64 mode;
                                p64 resolve;
                        } how = {writing ? O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW
                                         : O_RDONLY | O_CLOEXEC | O_NOFOLLOW,
                                 writing ? 0600 : 0,
                                 SYSTEM_RESOLVE_BENEATH | SYSTEM_RESOLVE_NO_MAGICLINKS |
                                     (writing ? SYSTEM_RESOLVE_NO_SYMLINKS : 0)};
                        system_path_identity facts;
                        bipolar root = system_open_at(AT_FDCWD, tftp_spaces[space].roots[at],
                                                      O_RDONLY | O_DIRECTORY | O_CLOEXEC);
                        bipolar file;

                        if (root < 0)
                                continue;
                        file = system_call_4(syscall(openat2), (positive)root, (positive)rest, (positive)address_of how,
                                             sizeof(how));
                        system_close(root);
                        if (file < 0)
                                continue;
                        if (system_path_identity_at(file, (string_address) "", SYSTEM_PATH_AT_EMPTY_PATH,
                                                    SYSTEM_PATH_STATX_TYPE, address_of facts) >= 0 &&
                            (facts.mode & 0170000) == 0100000)
                                return file;
                        system_close(file);
                }
                return -1;
        }
        address_to why = TFTP_ACCESS;
        return -1;
}

/* A NUL-ended string at *at in the datagram, stepped over; null when the
   datagram ends first. */
static string_address tftp_string(const p8 address_to bytes, positive length, positive address_to at)
{
        string_address text = (string_address)(bytes + address_to at);

        for (positive here = address_to at; here < length; here++)
                if (!bytes[here])
                {
                        address_to at = here + 1;
                        return text;
                }
        return null;
}

/* A decimal option's value, from least to most; false for anything else. */
static bool tftp_number(string_address text, p64 least, p64 most, p64 address_to value)
{
        p64 sum = 0;

        if (!*text)
                return false;
        for (; *text; text++)
        {
                if (*text < '0' || *text > '9' || sum > (most - (p64)(*text - '0')) / 10)
                        return false;
                sum = sum * 10 + (p64)(*text - '0');
        }
        if (sum < least)
                return false;
        address_to value = sum;
        return true;
}

/* An error to the asker, from the transfer's socket, or from a port of its
   own (as a transfer's answer would come) when there is no transfer. */
static fn tftp_error(bipolar handle, const qrtr_address address_to to, p16 code, string_address text)
{
        positive size = string_length(text);
        bipolar own = handle < 0 ? qrtr_open() : -1;
        p8 packet[64];

        if (size > sizeof(packet) - 5)
                size = sizeof(packet) - 5;
        network_store_16(packet, TFTP_ERROR);
        network_store_16(packet + 2, code);
        memory_copy(packet + 4, text, size);
        packet[4 + size] = end;
        if (qrtr_send(handle < 0 ? own : handle, to, packet, size + 5) < 0)
                qrtr_said("a refusal could not be sent to the modem", null, null);
        if (own >= 0)
                system_close(own);
}

/* The transfer's packet room, at least size bytes. */
static bool tftp_room(tftp_transfer address_to transfer, positive size)
{
        return size <= transfer->packet_room ||
               memory_reserve((address_any address_to)address_of transfer->packet, address_of transfer->packet_room, 0,
                              size, 1, size);
}

static bool tftp_send(tftp_transfer address_to transfer, positive length)
{
        return qrtr_send(transfer->socket, address_of transfer->peer, transfer->packet, length) == (bipolar)length;
}

/* Block number of a read (from 1), sent: its bytes from the file, no more
   than the read's limit. False when it could not be. */
static bool tftp_block_send(tftp_transfer address_to transfer, p64 number)
{
        p64 offset = (number - 1) * transfer->block;
        positive want = offset >= transfer->limit ? 0
                        : transfer->limit - offset < transfer->block ? (positive)(transfer->limit - offset)
                                                                     : transfer->block;
        positive taken = 0;

        if (!tftp_room(transfer, transfer->block + 4))
                return false;
        network_store_16(transfer->packet, TFTP_DATA);
        network_store_16(transfer->packet + 2, (p16)number);
        while (taken < want)
        {
                bipolar got = system_call_4(syscall(pread64), (positive)transfer->file,
                                            (positive)(transfer->packet + 4 + taken), want - taken,
                                            (positive)(transfer->start + offset + taken));

                if (got == -4)
                        continue;
                if (got <= 0)
                        break;
                taken += (positive)got;
        }
        //      A file that ended early ends the read here, at a short block.
        if (taken < want)
                transfer->limit = offset + taken;
        if (number > transfer->sent)
                transfer->sent = number;
        return tftp_send(transfer, 4 + taken);
}

/* The read's last block: the first short one, which may hold nothing. */
static p64 tftp_last(const tftp_transfer address_to transfer)
{
        return transfer->limit / transfer->block + 1;
}

/* A window of blocks from after the one acknowledged. */
static bool tftp_window_send(tftp_transfer address_to transfer)
{
        //      The last block is asked again each time: a file that ended
        //      early has moved it nearer.
        for (p64 number = transfer->done + 1;
             number <= transfer->done + transfer->window && number <= tftp_last(transfer); number++)
                if (!tftp_block_send(transfer, number))
                        return false;
        return true;
}

/* An acknowledgement of a write, for the blocks taken. */
static bool tftp_ack_send(tftp_transfer address_to transfer)
{
        if (!tftp_room(transfer, 4))
                return false;
        network_store_16(transfer->packet, TFTP_ACK);
        network_store_16(transfer->packet + 2, (p16)transfer->done);
        return tftp_send(transfer, 4);
}

static fn tftp_transfer_end(tftp_service address_to service, positive at)
{
        tftp_transfer address_to transfer = address_of service->transfers[at];

        system_close(transfer->socket);
        system_close(transfer->file);
        if (transfer->packet)
                memory_free(transfer->packet, transfer->packet_room);
        service->transfers[at] = service->transfers[--service->transfer_count];
}

/* A block number of 16 bits as the whole number nearest after the base. */
static p64 tftp_widen(p64 base, p16 number)
{
        return base + (p16)(number - (p16)base);
}

/* An option's number in the list the server knows, 0 for one it does not. */
enum
{
        TFTP_OPTION_BLOCK = 1,
        TFTP_OPTION_WINDOW,
        TFTP_OPTION_TIMEOUT,
        TFTP_OPTION_LIMIT,
        TFTP_OPTION_SEEK,
        TFTP_OPTION_SIZE,
};

static p8 tftp_option(string_address name)
{
        static const string_address names[] = {"blksize", "wsize", "timeoutms", "rsize", "seek", "tsize"};

        for (positive at = 0; at < array_count(names); at++)
                if (string_compare_folded(name, names[at]) == 0)
                        return (p8)(at + 1);
        return 0;
}

/*
        A read or write request: the name opened, its options taken, and the
        transfer begun on a socket of its own (the answer comes from there),
        with an OACK naming each option it took, or at once without one.
*/
static fn tftp_request(tftp_service address_to service, const qrtr_address address_to from, const p8 address_to bytes,
                       positive length, bool writing)
{
        positive at = 2;
        string_address name = tftp_string(bytes, length, address_of at);
        string_address mode = name ? tftp_string(bytes, length, address_of at) : null;
        positive options_at = at;
        tftp_transfer transfer;
        p64 block = TFTP_BLOCK;
        p64 window = 1;
        p64 timeout = TFTP_TIMEOUT_MS;
        p64 limit = 0;
        p64 start = 0;
        p64 size_asked = 0;
        positive answer = 2;
        bool options = false;
        bipolar size;
        p16 why;

        if (!mode)
                return;
        if (string_compare_folded(mode, "octet") != 0)
        {
                tftp_error(-1, from, TFTP_BAD, "only octet");
                return;
        }
        //      Each option known, its value in range; one out of range is a
        //      refusal, one not known is let by and not answered.
        while (at < length)
        {
                string_address option = tftp_string(bytes, length, address_of at);
                string_address text = option ? tftp_string(bytes, length, address_of at) : null;
                p8 known;
                bool taken;

                if (!text)
                {
                        tftp_error(-1, from, TFTP_OPTIONS, "options cut short");
                        return;
                }
                known = tftp_option(option);
                taken = known == TFTP_OPTION_BLOCK     ? tftp_number(text, TFTP_BLOCK_LEAST, TFTP_BLOCK_MOST, address_of block)
                        : known == TFTP_OPTION_WINDOW  ? tftp_number(text, 1, TFTP_WINDOW_MOST, address_of window)
                        : known == TFTP_OPTION_TIMEOUT ? tftp_number(text, 1, TFTP_TIMEOUT_MOST_MS, address_of timeout)
                        : known == TFTP_OPTION_LIMIT   ? tftp_number(text, 1, (p64)-1, address_of limit)
                        : known == TFTP_OPTION_SEEK    ? tftp_number(text, 0, (p64)-1 >> 1, address_of start)
                        : known == TFTP_OPTION_SIZE    ? tftp_number(text, 0, (p64)-1, address_of size_asked)
                                                       : true;
                if (!taken)
                {
                        tftp_error(-1, from, TFTP_OPTIONS, "an option out of range");
                        return;
                }
                if (!known)
                        continue;
                options = true;
                //      Its name, its NUL, and a value of 20 digits at most and its NUL.
                answer += string_length(option) + 1 + 21;
        }
        memory_zero(address_of transfer, sizeof(transfer));
        transfer.socket = -1;
        transfer.file = tftp_open(name, writing, address_of why);
        if (transfer.file < 0)
        {
                p8 line[HOST_PATH_ROOM];
                positive shown = 0;

                for (; name[shown] && shown < sizeof(line) - 1; shown++)
                        line[shown] = name[shown] >= 0x20 && name[shown] < 0x7f ? name[shown] : '?';
                line[shown] = end;
                qrtr_said(writing ? "refused a write of " : "has no ", line, null);
                tftp_error(-1, from, why, why == TFTP_ACCESS ? "access violation" : "file not found");
                return;
        }
        size = system_seek(transfer.file, 0, FILE_SEEK_END);
        transfer.socket = qrtr_open();
        if (size < 0 || transfer.socket < 0 ||
            socket_connect((b32)transfer.socket, (address_any)from, sizeof(*from)) < 0 ||
            !tftp_room(address_of transfer, answer > block + 4 ? answer : (positive)block + 4))
                goto failed;
        transfer.peer = *from;
        transfer.writing = writing;
        transfer.start = start;
        transfer.block = (positive)block;
        transfer.window = (positive)window;
        transfer.patience = timeout * 1000000 * TFTP_PATIENCE;
        transfer.heard = system_clock_ns(HOST_CLOCK_BOOTTIME);
        transfer.limit = (p64)size > start ? (p64)size - start : 0;
        if (limit && limit < transfer.limit)
                transfer.limit = limit;

        //      The OACK: each option taken, as it was taken; tsize is the
        //      file's size for a read and the asker's own for a write.
        if (options)
        {
                byte_cursor cursor = byte_cursor_open(transfer.packet, transfer.packet_room);

                network_store_16(transfer.packet, TFTP_OACK);
                cursor.used = 2;
                at = options_at;
                while (at < length)
                {
                        string_address option = tftp_string(bytes, length, address_of at);
                        p8 known = tftp_option(option);
                        p64 said = known == TFTP_OPTION_BLOCK     ? block
                                   : known == TFTP_OPTION_WINDOW  ? window
                                   : known == TFTP_OPTION_TIMEOUT ? timeout
                                   : known == TFTP_OPTION_LIMIT   ? limit
                                   : known == TFTP_OPTION_SEEK    ? start
                                   : writing                      ? size_asked
                                                                  : (p64)size;

                        (void)tftp_string(bytes, length, address_of at);
                        if (known && (!byte_cursor_put_bytes(address_of cursor, option, string_length(option) + 1) ||
                                      !byte_cursor_put_u64(address_of cursor, said) ||
                                      !byte_cursor_put_byte(address_of cursor, end)))
                                goto failed;
                }
                if (!tftp_send(address_of transfer, cursor.used))
                        goto failed;
        }
        else if (writing ? !tftp_ack_send(address_of transfer) : !tftp_window_send(address_of transfer))
                goto failed;
        if (service->transfer_count == service->transfer_room &&
            !memory_reserve((address_any address_to)address_of service->transfers, address_of service->transfer_room,
                            service->transfer_count, service->transfer_count + 1, sizeof(tftp_transfer), 4))
                goto failed;
        service->transfers[service->transfer_count++] = transfer;
        return;

failed:
        tftp_error(transfer.socket, from, 0, "could not start");
        if (transfer.socket >= 0)
                system_close(transfer.socket);
        system_close(transfer.file);
        if (transfer.packet)
                memory_free(transfer.packet, transfer.packet_room);
}

/*
        A datagram on a transfer's socket: an acknowledgement of a read's
        block (the window after it is sent, or the read is over once its
        last block is acknowledged), a write's block (written where its
        number says, acknowledged at a window's end and at the last, short
        block), or an error (the transfer is over; the modem ends a read it
        only wanted the size of this way). False when the transfer is over.
*/
static bool tftp_transfer_heard(tftp_transfer address_to transfer, const p8 address_to bytes, positive length)
{
        p16 code;
        p64 number;

        if (length < 4)
                return false;
        code = network_load_16((p8 address_to)bytes);
        number = tftp_widen(transfer->writing ? transfer->done + 1 : transfer->done, network_load_16((p8 address_to)bytes + 2));
        transfer->heard = system_clock_ns(HOST_CLOCK_BOOTTIME);
        if (code == TFTP_ERROR)
                return false;
        if (!transfer->writing)
        {
                if (code != TFTP_ACK)
                {
                        tftp_error(transfer->socket, address_of transfer->peer, TFTP_BAD, "expected an ACK");
                        return false;
                }
                //      A number past what was sent is no acknowledgement.
                if (number > transfer->sent && !(number == 0 && transfer->sent == 0))
                        return true;
                if (number >= tftp_last(transfer))
                        return false;
                if (number >= transfer->done)
                        transfer->done = number;
                return tftp_window_send(transfer);
        }
        if (code != TFTP_DATA || length - 4 > transfer->block)
        {
                tftp_error(transfer->socket, address_of transfer->peer, TFTP_BAD, "expected a block");
                return false;
        }
        //      A block repeated or one after a gap: the asker is told where
        //      the file stands, and sends again from there.
        if (number != transfer->done + 1)
                return tftp_ack_send(transfer);
        for (positive taken = 0; taken < length - 4;)
        {
                bipolar put = system_call_4(syscall(pwrite64), (positive)transfer->file, (positive)(bytes + 4 + taken),
                                            length - 4 - taken, (positive)((number - 1) * transfer->block + taken));

                if (put == -4)
                        continue;
                if (put <= 0)
                {
                        tftp_error(transfer->socket, address_of transfer->peer, TFTP_FULL, "the write failed");
                        return false;
                }
                taken += (positive)put;
        }
        transfer->done = number;
        if (length - 4 < transfer->block)
        {
                if (!tftp_ack_send(transfer))
                        qrtr_said("the last acknowledgement could not be sent", null, null);
                return false;
        }
        return number % transfer->window ? true : tftp_ack_send(transfer);
}

/* The name service's news, on the server's socket: a node gone takes its
   transfers with it, a port closed its own. */
static fn tftp_control(tftp_service address_to service, const p8 address_to bytes, positive length)
{
        p32 command;
        p32 node;
        p32 port;

        if (length < QRTR_CONTROL_SIZE)
                return;
        command = memory_load_unaligned(p32, bytes);
        node = memory_load_unaligned(p32, bytes + 4);
        port = memory_load_unaligned(p32, bytes + 8);
        if (command != QRTR_BYE && command != QRTR_DEL_CLIENT)
                return;
        for (positive at = service->transfer_count; at-- > 0;)
                if (service->transfers[at].peer.node == node &&
                    (command == QRTR_BYE || service->transfers[at].peer.port == port))
                        tftp_transfer_end(service, at);
}

/* The scratch directory: a memory filesystem of its own, a hundredth of the
   machine's memory at most, mounted once. */
static fn tftp_scratch(void)
{
        system_path_identity state;
        system_path_identity scratch;
        bipolar mounted;

        host_state_ready();
        host_state_directory(TFTP_SCRATCH, 0700);
        if (system_path_identity_at(AT_FDCWD, HOST_STATE, SYSTEM_PATH_AT_SYMLINK_NOFOLLOW, SYSTEM_PATH_STATX_TYPE,
                                    address_of state) >= 0 &&
            system_path_identity_at(AT_FDCWD, TFTP_SCRATCH, SYSTEM_PATH_AT_SYMLINK_NOFOLLOW, SYSTEM_PATH_STATX_TYPE,
                                    address_of scratch) >= 0 &&
            (state.device_major != scratch.device_major || state.device_minor != scratch.device_minor))
                return;
        mounted = system_mount("modem", TFTP_SCRATCH, "tmpfs", MS_NOSUID | MS_NODEV | MS_NOEXEC, "size=1%,mode=0700");
        if (mounted < 0)
                qrtr_said("the scratch directory is no filesystem of its own", null, null);
}

// The process --------------------------------------------------------

/* A service's socket after a datagram, or after it failed (its node's name
   changed under it, ENETRESET, or anything else that is not a wait): the
   socket is made and published again. False when it cannot be. */
static bool qrtr_service_heard(bipolar address_to handle, p32 service, qrtr_buffer address_to buffer,
                               qrtr_address address_to from, bipolar address_to got)
{
        address_to got = qrtr_receive(address_to handle, buffer, from);
        if (address_to got >= 0 || address_to got == -11 || address_to got == -4)
                return true;
        system_close(address_to handle);
        address_to handle = qrtr_serve(service);
        return address_to handle >= 0;
}

static DEAD_END fn qrtr_services_run(bipolar ready)
{
        rmtfs_service files;
        tftp_service server;
        qrtr_buffer buffer = {null, 0};
        system_poll_descriptor address_to waited = null;
        positive waited_room = 0;
        qrtr_address from;
        qrtr_address self;
        p8 one = '1';

        memory_zero(address_of files, sizeof(files));
        memory_zero(address_of server, sizeof(server));
        files.memory = -1;
        host_slot_suffix(files.slot, sizeof(files.slot));
        host_each_entry(RMTFS_CLASS, rmtfs_region_visit, address_of files);
        tftp_scratch();
        files.socket = files.memory >= 0 ? qrtr_serve(QRTR_RMTFS_SERVICE) : -1;
        server.socket = qrtr_serve(QRTR_TFTP_SERVICE);
        if (files.memory < 0)
                qrtr_said("no shared region for the modem's files (", RMTFS_CLASS, ")");
        if (files.socket < 0 && server.socket < 0)
        {
                qrtr_said("no QRTR socket could be published", null, null);
                system_call_1(syscall(exit_group), 1);
        }
        qrtr_said(files.socket >= 0 ? "remote file system and file server published"
                                    : "file server published, remote file system not",
                  null, null);
        if (system_write_all((positive)ready, address_of one, 1) != 1)
                qrtr_said("the starter was gone before the services were up", null, null);
        system_close(ready);

        for (;;)
        {
                positive count = 2 + server.transfer_count;
                p64 now = system_clock_ns(HOST_CLOCK_BOOTTIME);
                p64 soonest = (p64)-1;
                timespec limit;
                bipolar woke;
                bipolar got = 0;
                p32 own = qrtr_self(server.socket >= 0 ? server.socket : files.socket, address_of self) ? self.node
                                                                                                           : (p32)-1;

                //      A transfer quiet for longer than its patience is over.
                for (positive at = server.transfer_count; at-- > 0;)
                {
                        tftp_transfer address_to transfer = address_of server.transfers[at];
                        p64 due = transfer->heard + transfer->patience;

                        if (now >= due)
                                tftp_transfer_end(address_of server, at);
                        else if (due - now < soonest)
                                soonest = due - now;
                }
                count = 2 + server.transfer_count;
                if (count > waited_room &&
                    !memory_reserve((address_any address_to)address_of waited, address_of waited_room, 0, count,
                                    sizeof(system_poll_descriptor), 8))
                {
                        host_pause(1000000000);
                        continue;
                }
                waited[0] = (system_poll_descriptor){(b32)files.socket, SYSTEM_POLL_READ, 0};
                waited[1] = (system_poll_descriptor){(b32)server.socket, SYSTEM_POLL_READ, 0};
                for (positive at = 0; at < server.transfer_count; at++)
                        waited[2 + at] = (system_poll_descriptor){(b32)server.transfers[at].socket, SYSTEM_POLL_READ, 0};
                limit.tv_sec = soonest == (p64)-1 ? 0 : (positive)(soonest / 1000000000);
                limit.tv_nsec = soonest == (p64)-1 ? 0 : (positive)(soonest % 1000000000);
                woke = system_poll_wait(waited, count, soonest == (p64)-1 ? null : address_of limit, null);
                if (woke <= 0)
                        continue;

                if (files.socket >= 0 && waited[0].returned)
                {
                        if (!qrtr_service_heard(address_of files.socket, QRTR_RMTFS_SERVICE, address_of buffer,
                                                address_of from, address_of got))
                                qrtr_said("the remote file system could not be published again", null, null);
                        else if (got > 0 && from.port != QRTR_CONTROL_PORT && qrtr_remote(address_of from, own))
                                rmtfs_request(address_of files, address_of from, buffer.bytes, (positive)got);
                }
                if (server.socket >= 0 && waited[1].returned)
                {
                        if (!qrtr_service_heard(address_of server.socket, QRTR_TFTP_SERVICE, address_of buffer,
                                                address_of from, address_of got))
                                qrtr_said("the file server could not be published again", null, null);
                        else if (got > 0 && from.port == QRTR_CONTROL_PORT)
                                tftp_control(address_of server, buffer.bytes, (positive)got);
                        else if (got >= 2 && qrtr_remote(address_of from, own))
                        {
                                p16 code = network_load_16(buffer.bytes);

                                if (code == TFTP_READ || code == TFTP_WRITE)
                                        tftp_request(address_of server, address_of from, buffer.bytes, (positive)got,
                                                     code == TFTP_WRITE);
                        }
                }
                //      From the last, so that a transfer ended moves one
                //      already looked at into its place.
                for (positive at = count - 2; at-- > 0;)
                {
                        tftp_transfer address_to transfer;

                        if (!waited[2 + at].returned || at >= server.transfer_count)
                                continue;
                        transfer = address_of server.transfers[at];
                        if (transfer->socket != waited[2 + at].descriptor)
                                continue;
                        got = qrtr_receive(transfer->socket, address_of buffer, address_of from);
                        if (got == -11 || got == -4)
                                continue;
                        //      Only the asker's own port speaks for its transfer.
                        if (got >= 0 && (from.node != transfer->peer.node || from.port != transfer->peer.port))
                                continue;
                        if (got < 0 || !tftp_transfer_heard(transfer, buffer.bytes, (positive)got))
                                tftp_transfer_end(address_of server, at);
                }
        }
}

/*
        The services running: true when they are (a process already holds
        their lock) or when one started here has published them. The process
        is a session of its own, its descriptors /dev/null, and outlives
        whoever started it; the starter waits for its word that both are
        published, so the modem started next finds them.
*/
static bool qrtr_services_start(void)
{
        b32 ends[2];
        p8 word = 0;
        bipolar got;
        bipolar lock;

        if (host_lock_owner(QRTR_LOCK) > 0)
                return true;
        if (system_pipe(ends, SHELL_PIPE_CLOSE_ON_EXEC) < 0)
                return false;
        if (!host_detach((p32)ends[1], (p32)ends[1]))
        {
                system_close(ends[1]);
                got = system_read_retry((positive)ends[0], address_of word, 1);
                system_close(ends[0]);
                return got == 1 && word == '1';
        }
        lock = host_lock_file(QRTR_LOCK, HOST_FILE_SETLK, null);
        if (lock < 0)
        {
                //      Another start took the lock first: it is that one's.
                word = '1';
                if (system_write_all((positive)ends[1], address_of word, 1) != 1)
                        system_call_1(syscall(exit_group), 1);
                system_call_1(syscall(exit_group), 0);
        }
        qrtr_services_run(ends[1]);
}
