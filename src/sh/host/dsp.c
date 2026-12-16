/*
        src/sh/host/dsp.c: the files a phone's audio DSP asks of the phone
        at the start of its sensors domain, answered over FastRPC.

        A run of src/sh/host.c, which includes this file where the run stood:
        it is compiled only as part of that file, with its statics and macros,
        and never on its own.

        A Snapdragon phone with no sensors processor of its own runs its
        sensors in a process domain of the ADSP. That domain reads its
        configuration from the phone as it starts: the sensors' settings under
        the vendor partition (etc/sensors/config, etc/sensors/sns_reg_config),
        the registry the phone keeps in its persist partition
        (sensors/registry), the DSP's own libraries in the dsp partition and
        what the kernel says of the chip (/sys/devices/soc0). It asks through
        the FastRPC channel the other way round: a process of the phone's
        attaches to the domain (FASTRPC_IOCTL_INIT_ATTACH_SNS), registers as
        its listener and then answers its calls. A domain nobody answers waits
        for its files until its own watchdog ends the ADSP, every time it
        starts again, and the ADSP's audio services go with it.

        One process of Moonwater's own answers them, started by the lifeline
        when it links the firmware and the phone has an ADSP. It waits for the
        DSP's FastRPC node, attaches, answers, and when the DSP goes down (its
        node goes away with it) waits for it to come back and attaches again.
        It serves files read-only, each resolved beneath one of the firmware
        partitions the lifeline mounted read-only, or beneath the kernel's
        /sys/devices/soc0, through no link that leaves it; a name with a ..
        part, an empty name or a control byte is refused, and so is every
        open for writing and every mkdir.

        The wire. A call either way is a FastRPC invocation: a handle (which
        interface), a scalars word (the method in bits 24-28, the count of
        input buffers in bits 16-23 and of output buffers in bits 8-15) and
        the buffers. The words and the lengths of a call's sequences go in its
        first input buffer, a sequence's bytes each in a buffer of their own
        after it; what a call returns of fixed size goes in its first output
        buffer, each returned sequence in its own after it. A method numbered
        past 30 is method 31 in the scalars, with its own number as the first
        word of the first input buffer.

        The domain's calls reach this process through the DSP's listener
        (handle 3): method 3 makes the listener and method 4 hands back the
        last call's answer and waits for the next call. The next call comes as
        its context, its handle, its scalars and its input buffers, packed one
        after another, each a 32-bit length and then, past zero bytes to an
        8-byte boundary, its bytes; the answer goes back packed the same way.
        The handles a call names are this side's: 0 is its control interface
        (method 0 opens an interface by name, method 1 closes one) and the
        others are what the control interface handed out, here apps_std only,
        the file calls.
*/

#define DSP_NODE "/dev/fastrpc-adsp"
#define DSP_LOCK HOST_STATE "/dsp.lock"
#define DSP_PARTS HOST_FIRMWARE_PARTS
#define DSP_INVOKE 0xc0105203u         // FASTRPC_IOCTL_INVOKE, _IOWR('R', 3, struct fastrpc_invoke)
#define DSP_ATTACH_SENSORS 0x5208u     // FASTRPC_IOCTL_INIT_ATTACH_SNS, _IO('R', 8)
#define DSP_CONTROL 0                  // the DSP's control interface, and this side's
#define DSP_LISTENER 3                 // the DSP's listener, a handle fixed in its image
#define DSP_FILES 1                    // this side's apps_std, as the control interface hands it out
#define DSP_EXTENDED 31                // the method of a call whose number is its first word
//      The room the control interface's open and close are given for the
//      DSP's error text, which is only logged.
#define DSP_ERROR_ROOM 256
#define DSP_PAUSE_LEAST_NS ((p64)50000000)
#define DSP_PAUSE_MOST_NS ((p64)1000000000)

//      The DSP's answers (its AEE codes).
#define DSP_FAILED 1
#define DSP_NO_MEMORY 2
#define DSP_BAD_PARAMETER 14
#define DSP_UNSUPPORTED 20
#define DSP_NOT_FOUND 39
#define DSP_READ_ONLY 49

//      apps_std's methods.
#define DSP_FFLUSH 2
#define DSP_FCLOSE 3
#define DSP_FREAD 4
#define DSP_FSEEK 9
#define DSP_FOPEN_WITH_ENV 19
#define DSP_OPENDIR 26
#define DSP_CLOSEDIR 27
#define DSP_READDIR 28
#define DSP_STAT 31
#define DSP_DIRECTORY_NAME 256         // readdir's name field, its NUL included
#define DSP_READDIR_SIZE (4 + DSP_DIRECTORY_NAME + 4)
#define DSP_STAT_SIZE 96

//      What a name may open as: a regular file, a directory, or either.
#define DSP_AS_FILE 0
#define DSP_AS_DIRECTORY 1
#define DSP_AS_EITHER 2

typedef struct
{
        p64 pointer;
        p64 length;
        b32 descriptor;
        p32 attributes;
} dsp_argument;

typedef struct
{
        p32 handle;
        p32 scalars;
        p64 arguments;
} dsp_call;

_Static_assert(sizeof(dsp_argument) == 24, "struct fastrpc_invoke_args is 24 bytes");
_Static_assert(sizeof(dsp_call) == 16, "struct fastrpc_invoke is 16 bytes");

/* A buffer of a call: where its bytes are and how many. */
typedef struct
{
        p8 address_to bytes;
        positive length;
} dsp_view;

typedef struct
{
        b64 seconds;
        p32 nanoseconds;
        b32 reserved;
} dsp_time;

/* struct statx, whole. */
typedef struct
{
        p32 mask;
        p32 block_size;
        p64 attributes;
        p32 links;
        p32 user;
        p32 group;
        p16 mode;
        p16 spare;
        p64 inode;
        p64 size;
        p64 blocks;
        p64 attributes_mask;
        dsp_time accessed;
        dsp_time born;
        dsp_time changed;
        dsp_time modified;
        p32 rdev_major;
        p32 rdev_minor;
        p32 dev_major;
        p32 dev_minor;
        p8 rest[112];
} dsp_facts;

_Static_assert(sizeof(dsp_facts) == 256, "struct statx is 256 bytes");

/* A file or a directory the DSP holds open: its number is its place. */
typedef struct
{
        bipolar handle;                         // -1 when the place is free
        bool directory;
        p8 address_to entries;                  // a directory's getdents64 records
        positive entries_room;
        positive entries_filled;
        positive entries_at;
} dsp_open;

typedef struct
{
        bipolar device;
        dsp_open address_to opens;
        positive open_room;
        positive open_count;
        p8 address_to calls;                    // the packed input buffers of the next call
        positive call_room;
        p8 address_to answer;                   // the packed output buffers of the last
        positive answer_room;
        positive answer_length;
        p64 unsupported;                        // the methods already said to be unsupported
        p64 answered;                           // calls answered since the last attach
        p64 failed;                             // of them, answered with an error
        p64 attaches;                           // the attaches so far; the first two say every call
} dsp_service;

/* Where a name the DSP asks for may be found: its place in the phone's own
   tree, and the directory it is in here. The longer of two places that
   share a start comes first. */
static const struct
{
        string_address place;
        string_address root;
} dsp_spaces[] = {
    {"/vendor/dsp", DSP_PARTS "/dsp"},
    {"/system/vendor/dsp", DSP_PARTS "/dsp"},
    {"/dsp", DSP_PARTS "/dsp"},
    {"/vendor", DSP_PARTS "/vendor"},
    {"/system/vendor", DSP_PARTS "/vendor"},
    {"/mnt/vendor/persist", DSP_PARTS "/persist"},
    {"/persist", DSP_PARTS "/persist"},
    {"/sys/devices/soc0", "/sys/devices/soc0"},
};

/* The directories a name relative to a search path's variable is looked
   for in, first to last. */
static const string_address dsp_library_path[] = {"/vendor/dsp/adsp", "/vendor/dsp", "/vendor/lib/rfsa/adsp", null};
static const string_address dsp_settings_path[] = {"/vendor/etc/acdbdata", null};

/* One line in the kernel log, after the service's own words. */
static fn dsp_said(string_address what, string_address name, string_address more)
{
        string_address line[] = {"dsp files: ", what, name ? name : (string_address) "",
                                 more ? more : (string_address) "", null};

        host_kmsg(line);
}

static fn dsp_said_number(string_address what, p64 number, string_address more)
{
        p8 text[24];
        byte_cursor cursor = byte_cursor_open(text, sizeof(text));

        byte_cursor_put_u64(address_of cursor, number);
        if (!byte_cursor_terminate(address_of cursor))
                text[0] = end;
        dsp_said(what, (string_address)text, more);
}

static p32 dsp_scalars(p32 method, positive in, positive out)
{
        return (method & 0x1f) << 24 | (p32)(in & 0xff) << 16 | (p32)(out & 0xff) << 8;
}

/* A call to the DSP: 0, or what failed (the kernel's error, or the DSP's
   answer when it is not 0). */
static bipolar dsp_invoke(bipolar device, p32 handle, p32 method, dsp_argument address_to arguments,
                          positive in, positive out)
{
        dsp_call call = {handle, dsp_scalars(method, in, out), (p64)(positive)arguments};
        bipolar got;

        for (positive at = 0; at < in + out; at++)
        {
                arguments[at].descriptor = -1;
                arguments[at].attributes = 0;
        }
        do
                got = system_call_3(syscall(ioctl), (positive)device, DSP_INVOKE, (positive)address_of call);
        while (got == -4);
        return got;
}

/* The DSP's default listener registered for this process's domain: opened
   by name through its control interface, its one method called, closed. */
static bool dsp_listener_register(bipolar device)
{
        static const p8 name[] = "adsp_default_listener";
        p8 error[DSP_ERROR_ROOM];
        p32 words[2] = {sizeof(name), sizeof(error)};
        p32 opened[2] = {0, 0};
        p32 closed = 0;
        dsp_argument arguments[4] = {{(p64)(positive)words, sizeof(words), 0, 0},
                                     {(p64)(positive)name, sizeof(name), 0, 0},
                                     {(p64)(positive)opened, sizeof(opened), 0, 0},
                                     {(p64)(positive)error, sizeof(error), 0, 0}};
        bipolar got;

        memory_zero(error, sizeof(error));
        if (dsp_invoke(device, DSP_CONTROL, 0, arguments, 2, 2) != 0 || opened[1] != 0)
        {
                error[sizeof(error) - 1] = end;
                dsp_said("the DSP's listener did not open: ", (string_address)error, null);
                return false;
        }
        got = dsp_invoke(device, opened[0], 0, arguments, 0, 0);
        words[0] = opened[0];
        arguments[0] = (dsp_argument){(p64)(positive)words, sizeof(words), 0, 0};
        arguments[1] = (dsp_argument){(p64)(positive)address_of closed, sizeof(closed), 0, 0};
        arguments[2] = (dsp_argument){(p64)(positive)error, sizeof(error), 0, 0};
        (void)dsp_invoke(device, DSP_CONTROL, 1, arguments, 1, 2);
        if (got != 0)
                dsp_said_number("the DSP's listener did not register: ", (p64)got, null);
        return got == 0;
}

/* The packed buffers of a call taken apart: false when they do not fill
   exactly count buffers of the length they say. */
static bool dsp_unpack(p8 address_to bytes, positive length, dsp_view address_to views, positive count)
{
        positive at = 0;

        for (positive which = 0; which < count; which++)
        {
                p32 size;

                if (length - at < 4)
                        return false;
                size = memory_load_unaligned(p32, bytes + at);
                at += 4;
                if (size)
                        at = (at + 7) & ~(positive)7;
                if (at > length || size > length - at)
                        return false;
                views[which] = (dsp_view){bytes + at, size};
                at += size;
        }
        return true;
}

/* The answer's output buffers laid out, zeroed, at the lengths given, and
   each one's place into views; false when there is no memory for them. */
static bool dsp_answer_lay(dsp_service address_to service, const positive address_to lengths, positive count,
                           dsp_view address_to views)
{
        positive total = 0;

        for (positive which = 0; which < count; which++)
        {
                total += 4;
                if (lengths[which])
                        total = (total + 7) & ~(positive)7;
                if (lengths[which] > (positive)-1 - total)
                        return false;
                total += lengths[which];
        }
        if (total > service->answer_room &&
            !memory_reserve((address_any address_to)address_of service->answer, address_of service->answer_room, 0,
                            total, 1, total))
                return false;
        memory_zero(service->answer, total);
        total = 0;
        for (positive which = 0; which < count; which++)
        {
                memory_store_unaligned(p32, service->answer + total, (p32)lengths[which]);
                total += 4;
                if (lengths[which])
                        total = (total + 7) & ~(positive)7;
                views[which] = (dsp_view){service->answer + total, lengths[which]};
                total += lengths[which];
        }
        service->answer_length = total;
        return true;
}

/* A string the DSP sent: its buffer ends in its NUL and holds no other. */
static bool dsp_string(const dsp_view address_to view)
{
        return view->length > 0 && view->bytes[view->length - 1] == 0 &&
               string_length((string_address)view->bytes) == view->length - 1;
}

/* A name of the phone's tree resolved beneath the directory its place is
   in here: opened read-only as a regular file, a directory or either, as
   asked, through no link that leaves it and no magic link. Its handle, or
   -1. */
static bipolar dsp_resolve(string_address name, p8 as)
{
        p8 rest[HOST_PATH_ROOM];
        positive kept = 0;
        string_address part = name;

        if (name[0] != '/')
                return -1;
        //      Its parts, the empty ones and the . ones left out; a .. part,
        //      a control byte or a backslash refuses it.
        for (string_address at = name;; at++)
        {
                if (*at == '/' || !*at)
                {
                        positive size = (positive)(at - part);

                        if (size == 2 && part[0] == '.' && part[1] == '.')
                                return -1;
                        if (size && !(size == 1 && part[0] == '.'))
                        {
                                if (kept + 1 + size + 1 > sizeof(rest))
                                        return -1;
                                rest[kept++] = '/';
                                memory_copy(rest + kept, part, size);
                                kept += size;
                        }
                        if (!*at)
                                break;
                        part = at + 1;
                        continue;
                }
                if (*at < 0x20 || *at == 0x7f || *at == '\\')
                        return -1;
        }
        rest[kept] = end;

        for (positive space = 0; space < array_count(dsp_spaces); space++)
        {
                positive prefix = string_length(dsp_spaces[space].place);
                string_address under;
                struct
                {
                        p64 flags;
                        p64 mode;
                        p64 resolve;
                } how = {O_RDONLY | O_CLOEXEC | O_NOFOLLOW | (as == DSP_AS_DIRECTORY ? O_DIRECTORY : 0), 0,
                         SYSTEM_RESOLVE_BENEATH | SYSTEM_RESOLVE_NO_MAGICLINKS};
                dsp_facts facts;
                bipolar root;
                bipolar file;

                if (kept < prefix || memory_compare(rest, dsp_spaces[space].place, prefix) != 0 ||
                    (kept > prefix && rest[prefix] != '/'))
                        continue;
                under = kept > prefix ? (string_address)(rest + prefix + 1) : (string_address) ".";
                root = system_open_at(AT_FDCWD, dsp_spaces[space].root, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
                if (root < 0)
                        return -1;
                file = system_call_4(syscall(openat2), (positive)root, (positive)under, (positive)address_of how,
                                     sizeof(how));
                system_close(root);
                if (file < 0)
                        return -1;
                if (as != DSP_AS_DIRECTORY &&
                    (system_call_5(syscall(statx), (positive)file, (positive) "", 0x1000, 0x1,
                                   (positive)address_of facts) < 0 ||
                     ((facts.mode & 0170000) != 0100000 &&
                      (as == DSP_AS_FILE || (facts.mode & 0170000) != 0040000))))
                {
                        system_close(file);
                        return -1;
                }
                return file;
        }
        return -1;
}

/* A name as fopen_with_env and stat look for it: a whole name in the
   phone's tree, else in each directory of its search path in turn. */
static bipolar dsp_find(string_address name, const string_address address_to search, p8 as)
{
        p8 whole[HOST_PATH_ROOM];

        if (name[0] == '/')
                return dsp_resolve(name, as);
        for (positive at = 0; search && search[at]; at++)
        {
                bipolar file;

                if (!host_join(whole, sizeof(whole), search[at], "/", name))
                        continue;
                file = dsp_resolve((string_address)whole, as);
                if (file >= 0)
                        return file;
        }
        return -1;
}

/* A place for an open file, its number; -1 when there is no memory for one.
   A number is its place plus one: the DSP takes a directory's handle for a
   pointer, and a 0 for an opendir that failed. */
static bipolar dsp_open_add(dsp_service address_to service, bipolar handle, bool directory)
{
        positive at = 0;

        while (at < service->open_count && service->opens[at].handle >= 0)
                at++;
        if (at == service->open_count)
        {
                if (at + 1 > service->open_room &&
                    !memory_reserve((address_any address_to)address_of service->opens, address_of service->open_room,
                                    service->open_count, at + 1, sizeof(dsp_open), 8))
                        return -1;
                service->open_count++;
        }
        memory_zero(address_of service->opens[at], sizeof(dsp_open));
        service->opens[at].handle = handle;
        service->opens[at].directory = directory;
        return (bipolar)at + 1;
}

static dsp_open address_to dsp_open_of(dsp_service address_to service, p64 number, bool directory)
{
        if (number == 0 || number > service->open_count || service->opens[number - 1].handle < 0 ||
            service->opens[number - 1].directory != directory)
                return null;
        return address_of service->opens[number - 1];
}

static fn dsp_open_end(dsp_open address_to open)
{
        system_close(open->handle);
        if (open->entries)
                memory_release((address_any address_to)address_of open->entries, address_of open->entries_room,
                               address_of open->entries_filled, 1);
        memory_zero(open, sizeof(*open));
        open->handle = -1;
}

/* Every file the DSP held, closed: a domain that went down holds none. */
static fn dsp_opens_end(dsp_service address_to service)
{
        for (positive at = 0; at < service->open_count; at++)
                if (service->opens[at].handle >= 0)
                        dsp_open_end(address_of service->opens[at]);
        service->open_count = 0;
}

/* The next name in a directory, . and .. left out, into name; false at its
   end. */
static bool dsp_directory_next(dsp_open address_to open, p8 address_to name)
{
        for (;;)
        {
                if (open->entries_at >= open->entries_filled)
                {
                        bipolar got;

                        if (!open->entries_room &&
                            !memory_reserve((address_any address_to)address_of open->entries,
                                            address_of open->entries_room, 0, 32768, 1, 32768))
                                return false;
                        got = system_read_directory(open->handle, open->entries, open->entries_room);
                        if (got <= 0)
                                return false;
                        open->entries_filled = (positive)got;
                        open->entries_at = 0;
                }
                {
                        p8 address_to record = open->entries + open->entries_at;
                        p16 size;
                        string_address leaf;
                        positive length;

                        if (open->entries_filled - open->entries_at < 19)
                        {
                                open->entries_at = open->entries_filled;
                                continue;
                        }
                        size = memory_load_unaligned(p16, record + 16);
                        if (size < 20 || size > open->entries_filled - open->entries_at)
                        {
                                open->entries_at = open->entries_filled;
                                continue;
                        }
                        open->entries_at += size;
                        leaf = (string_address)(record + 19);
                        length = string_length_max(leaf, (positive)size - 19);
                        if (length == (positive)size - 19 || length >= DSP_DIRECTORY_NAME || string_equals(leaf, ".") ||
                            string_equals(leaf, ".."))
                                continue;
                        memory_copy(name, leaf, length + 1);
                        return true;
                }
        }
}

/* stat's answer from what statx says of an open file. */
static fn dsp_stat_fill(p8 address_to out, const dsp_facts address_to facts)
{
        p64 device = (p64)facts->dev_major << 8 | facts->dev_minor;
        p64 special = (p64)facts->rdev_major << 8 | facts->rdev_minor;

        memory_store_unaligned(p64, out + 8, device);
        memory_store_unaligned(p64, out + 16, facts->inode);
        memory_store_unaligned(p32, out + 24, (p32)facts->mode);
        memory_store_unaligned(p32, out + 28, facts->links);
        memory_store_unaligned(p64, out + 32, special);
        memory_store_unaligned(p64, out + 40, facts->size);
        memory_store_unaligned(b64, out + 48, facts->accessed.seconds);
        memory_store_unaligned(b64, out + 56, (b64)facts->accessed.nanoseconds);
        memory_store_unaligned(b64, out + 64, facts->modified.seconds);
        memory_store_unaligned(b64, out + 72, (b64)facts->modified.nanoseconds);
        memory_store_unaligned(b64, out + 80, facts->changed.seconds);
        memory_store_unaligned(b64, out + 88, (b64)facts->changed.nanoseconds);
}

/*
        One apps_std call answered: its result, the answer laid out in the
        service. words are the first input buffer's words past the method
        number, views the call's input buffers.
*/
static p32 dsp_files_call(dsp_service address_to service, p32 method, const p8 address_to words,
                          positive word_bytes, dsp_view address_to views, positive in, positive out)
{
        dsp_view answer[2];
        positive lengths[2];

        switch (method)
        {
        case DSP_FFLUSH:
                if (in != 1 || out != 0 || word_bytes < 4 ||
                    !dsp_open_of(service, memory_load_unaligned(p32, words), false))
                        return DSP_BAD_PARAMETER;
                return dsp_answer_lay(service, lengths, 0, answer) ? 0 : DSP_NO_MEMORY;
        case DSP_FCLOSE:
        case DSP_CLOSEDIR:
        {
                bool directory = method == DSP_CLOSEDIR;
                dsp_open address_to open;

                if (in != 1 || out != 0 || word_bytes < (directory ? 8u : 4u))
                        return DSP_BAD_PARAMETER;
                open = dsp_open_of(service,
                                   directory ? memory_load_unaligned(p64, words) : memory_load_unaligned(p32, words),
                                   directory);
                if (!open)
                        return DSP_BAD_PARAMETER;
                dsp_open_end(open);
                return dsp_answer_lay(service, lengths, 0, answer) ? 0 : DSP_NO_MEMORY;
        }
        case DSP_FREAD:
        {
                dsp_open address_to open;
                p32 wanted;
                positive got = 0;

                if (in != 1 || out != 2 || word_bytes < 8)
                        return DSP_BAD_PARAMETER;
                open = dsp_open_of(service, memory_load_unaligned(p32, words), false);
                wanted = memory_load_unaligned(p32, words + 4);
                if (!open)
                        return DSP_BAD_PARAMETER;
                lengths[0] = 8;
                lengths[1] = wanted;
                if (!dsp_answer_lay(service, lengths, 2, answer))
                        return DSP_NO_MEMORY;
                while (got < wanted)
                {
                        bipolar read = system_read_retry((positive)open->handle, answer[1].bytes + got, wanted - got);

                        if (read < 0)
                                return DSP_FAILED;
                        if (read == 0)
                                break;
                        got += (positive)read;
                }
                memory_store_unaligned(p32, answer[0].bytes, (p32)got);
                memory_store_unaligned(p32, answer[0].bytes + 4, got < wanted ? 1u : 0u);
                return 0;
        }
        case DSP_FSEEK:
        {
                dsp_open address_to open;
                p32 whence;

                if (in != 1 || out != 0 || word_bytes < 12)
                        return DSP_BAD_PARAMETER;
                open = dsp_open_of(service, memory_load_unaligned(p32, words), false);
                whence = memory_load_unaligned(p32, words + 8);
                //      SEEK_SET, SEEK_CUR and SEEK_END are the DSP's 0, 1 and 2 too.
                if (!open || whence > 2)
                        return DSP_BAD_PARAMETER;
                if (system_seek(open->handle, (bipolar)memory_load_unaligned(b32, words + 4), whence) < 0)
                        return DSP_FAILED;
                return dsp_answer_lay(service, lengths, 0, answer) ? 0 : DSP_NO_MEMORY;
        }
        case DSP_FOPEN_WITH_ENV:
        {
                string_address variable, name, mode;
                bipolar file;
                bipolar number;

                if (in != 5 || out != 1 || word_bytes < 16)
                        return DSP_BAD_PARAMETER;
                for (positive at = 1; at < 5; at++)
                        if (memory_load_unaligned(p32, words + 4 * (at - 1)) != views[at].length)
                                return DSP_BAD_PARAMETER;
                if (!dsp_string(address_of views[1]) || !dsp_string(address_of views[3]) ||
                    !dsp_string(address_of views[4]))
                        return DSP_BAD_PARAMETER;
                variable = (string_address)views[1].bytes;
                name = (string_address)views[3].bytes;
                mode = (string_address)views[4].bytes;
                //      Read only: the file is opened so whatever the mode, and
                //      a mode that would write or make it is refused.
                lengths[0] = 4;
                if (!dsp_answer_lay(service, lengths, 1, answer))
                        return DSP_NO_MEMORY;
                if (mode[0] != 'r')
                {
                        dsp_said("refused, a write: ", name, null);
                        return DSP_READ_ONLY;
                }
                file = dsp_find(name,
                                string_equals(variable, "ADSP_LIBRARY_PATH")   ? dsp_library_path
                                : string_equals(variable, "ADSP_AVS_CFG_PATH") ? dsp_settings_path
                                                                               : null,
                                DSP_AS_EITHER);
                if (file < 0)
                {
                        dsp_said("not found (fopen): ", name, null);
                        return DSP_NOT_FOUND;
                }
                number = dsp_open_add(service, file, false);
                if (number < 0)
                {
                        system_close(file);
                        return DSP_NO_MEMORY;
                }
                memory_store_unaligned(p32, answer[0].bytes, (p32)number);
                return 0;
        }
        case DSP_OPENDIR:
        case DSP_STAT:
        {
                bool directory = method == DSP_OPENDIR;
                bipolar file;

                if (in != 2 || out != 1 || word_bytes < 4 || memory_load_unaligned(p32, words) != views[1].length ||
                    !dsp_string(address_of views[1]))
                        return DSP_BAD_PARAMETER;
                lengths[0] = directory ? 8 : DSP_STAT_SIZE;
                if (!dsp_answer_lay(service, lengths, 1, answer))
                        return DSP_NO_MEMORY;
                //      stat answers for a directory as for a file: the
                //      sensors' registry is one, and is stat'ed before it is
                //      listed.
                file = directory ? dsp_resolve((string_address)views[1].bytes, DSP_AS_DIRECTORY)
                                 : dsp_find((string_address)views[1].bytes, dsp_library_path, DSP_AS_EITHER);
                if (file < 0)
                {
                        dsp_said(directory ? "not found (opendir): " : "not found (stat): ",
                                 (string_address)views[1].bytes, null);
                        return DSP_NOT_FOUND;
                }
                if (directory)
                {
                        bipolar number = dsp_open_add(service, file, true);

                        if (number < 0)
                        {
                                system_close(file);
                                return DSP_NO_MEMORY;
                        }
                        memory_store_unaligned(p64, answer[0].bytes, (p64)number);
                        return 0;
                }
                {
                        dsp_facts facts;
                        bipolar looked = system_call_5(syscall(statx), (positive)file, (positive) "", 0x1000, 0x7ff,
                                                       (positive)address_of facts);

                        system_close(file);
                        if (looked < 0)
                                return DSP_FAILED;
                        dsp_stat_fill(answer[0].bytes, address_of facts);
                        return 0;
                }
        }
        case DSP_READDIR:
        {
                dsp_open address_to open;

                if (in != 1 || out != 1 || word_bytes < 8)
                        return DSP_BAD_PARAMETER;
                open = dsp_open_of(service, memory_load_unaligned(p64, words), true);
                if (!open)
                        return DSP_BAD_PARAMETER;
                lengths[0] = DSP_READDIR_SIZE;
                if (!dsp_answer_lay(service, lengths, 1, answer))
                        return DSP_NO_MEMORY;
                if (!dsp_directory_next(open, answer[0].bytes + 4))
                        memory_store_unaligned(p32, answer[0].bytes + 4 + DSP_DIRECTORY_NAME, 1u);
                return 0;
        }
        default:
                if (method < 64 && !(service->unsupported & (p64)1 << method))
                {
                        service->unsupported |= (p64)1 << method;
                        dsp_said_number("apps_std method unsupported: ", method, null);
                }
                return DSP_UNSUPPORTED;
        }
}

/* One control interface call answered: open hands out apps_std, close
   closes nothing. */
static p32 dsp_control_call(dsp_service address_to service, p32 method, const p8 address_to words,
                            positive word_bytes, dsp_view address_to views, positive in, positive out)
{
        dsp_view answer[2];
        positive lengths[2];

        if (method == 0)
        {
                bool known;

                if (in != 2 || out != 2 || word_bytes < 8 || memory_load_unaligned(p32, words) != views[1].length ||
                    !dsp_string(address_of views[1]))
                        return DSP_BAD_PARAMETER;
                known = string_equals((string_address)views[1].bytes, "apps_std");
                lengths[0] = 8;
                lengths[1] = memory_load_unaligned(p32, words + 4);
                if (!dsp_answer_lay(service, lengths, 2, answer))
                        return DSP_NO_MEMORY;
                if (known)
                {
                        memory_store_unaligned(p32, answer[0].bytes, (p32)DSP_FILES);
                        return 0;
                }
                dsp_said("interface asked for and not served: ", (string_address)views[1].bytes, null);
                memory_store_unaligned(p32, answer[0].bytes + 4, (p32)-5);
                return (p32)-5;
        }
        if (method == 1)
        {
                if (in != 1 || out != 2 || word_bytes < 8)
                        return DSP_BAD_PARAMETER;
                lengths[0] = 4;
                lengths[1] = memory_load_unaligned(p32, words + 4);
                return dsp_answer_lay(service, lengths, 2, answer) ? 0 : DSP_NO_MEMORY;
        }
        return DSP_UNSUPPORTED;
}

/* The call that came, answered: its result, with the answer laid out in
   the service. */
static p32 dsp_call_answer(dsp_service address_to service, p32 handle, p32 scalars, positive length)
{
        positive in = (scalars >> 16) & 0xff;
        positive out = (scalars >> 8) & 0xff;
        p32 method = (scalars >> 24) & 0x1f;
        dsp_view views[256];
        const p8 address_to words;
        positive word_bytes;
        p32 result;

        service->answer_length = 0;
        //      Handles passed in a call (the scalars' low byte) are not taken.
        if ((scalars & 0xff) || !dsp_unpack(service->calls, length, views, in))
                return DSP_BAD_PARAMETER;
        words = in ? views[0].bytes : null;
        word_bytes = in ? views[0].length : 0;
        if (method == DSP_EXTENDED)
        {
                if (word_bytes < 4)
                        return DSP_BAD_PARAMETER;
                method = memory_load_unaligned(p32, words);
                words += 4;
                word_bytes -= 4;
        }
        if (handle == DSP_CONTROL)
                result = dsp_control_call(service, method, words, word_bytes, views, in, out);
        else if (handle == DSP_FILES)
                result = dsp_files_call(service, method, words, word_bytes, views, in, out);
        else
                result = DSP_UNSUPPORTED;
        //      A call that failed past its checks answers with its outputs laid
        //      out and zeroed, as one that worked does; one that failed them
        //      has none.
        if (result == DSP_BAD_PARAMETER || result == DSP_UNSUPPORTED)
                service->answer_length = 0;
        if (service->attaches <= 2)
        {
                p8 text[64];
                byte_cursor cursor = byte_cursor_open(text, sizeof(text));
                string_address name = null;

                for (positive at = 1; at < in && !name; at++)
                        if (dsp_string(address_of views[at]) && views[at].length > 1)
                                name = (string_address)views[at].bytes;
                byte_cursor_put_string(address_of cursor, "call ");
                byte_cursor_put_u64(address_of cursor, handle);
                byte_cursor_put_string(address_of cursor, ".");
                byte_cursor_put_u64(address_of cursor, method);
                byte_cursor_put_string(address_of cursor, " answered ");
                byte_cursor_put_u64(address_of cursor, result);
                byte_cursor_put_string(address_of cursor, name ? ": " : "");
                if (byte_cursor_terminate(address_of cursor))
                        dsp_said((string_address)text, name, null);
        }
        return result;
}

/* Attached to the sensors domain of the DSP behind device, its calls
   answered until the DSP goes. */
static fn dsp_serve(dsp_service address_to service)
{
        dsp_argument arguments[4];
        p32 words[4];
        p32 came[4];
        p32 context = 0;
        p32 result = (p32)-1;
        bipolar got;

        if (system_call_3(syscall(ioctl), (positive)service->device, DSP_ATTACH_SENSORS, 0) < 0)
        {
                dsp_said("the sensors domain could not be attached to", null, null);
                return;
        }
        if (!dsp_listener_register(service->device))
                return;
        memory_zero(arguments, sizeof(arguments));
        got = dsp_invoke(service->device, DSP_LISTENER, 3, arguments, 0, 0);
        if (got != 0)
        {
                dsp_said_number("the DSP's listener did not start: ", (p64)got, null);
                return;
        }
        dsp_said("attached to the ADSP's sensors domain", null, null);
        service->answer_length = 0;
        service->answered = 0;
        service->failed = 0;
        service->attaches++;
        for (;;)
        {
                //      The packed buffers of the next call have the room
                //      the largest one so far needed, a page at first.
                if (!service->call_room &&
                    !memory_reserve((address_any address_to)address_of service->calls, address_of service->call_room, 0,
                                    4096, 1, 4096))
                {
                        host_pause(DSP_PAUSE_MOST_NS);
                        continue;
                }
                words[0] = context;
                words[1] = result;
                words[2] = (p32)service->answer_length;
                words[3] = (p32)service->call_room;
                memory_zero(came, sizeof(came));
                arguments[0] = (dsp_argument){(p64)(positive)words, sizeof(words), 0, 0};
                arguments[1] = (dsp_argument){(p64)(positive)service->answer, service->answer_length, 0, 0};
                arguments[2] = (dsp_argument){(p64)(positive)came, sizeof(came), 0, 0};
                arguments[3] = (dsp_argument){(p64)(positive)service->calls, service->call_room, 0, 0};
                got = dsp_invoke(service->device, DSP_LISTENER, 4, arguments, 2, 2);
                if (got != 0)
                {
                        p8 failed[24];
                        byte_cursor cursor = byte_cursor_open(failed, sizeof(failed));

                        byte_cursor_put_u64(address_of cursor, service->failed);
                        if (!byte_cursor_terminate(address_of cursor))
                                failed[0] = end;
                        dsp_said_number("the DSP went away after calls answered: ", service->answered, null);
                        dsp_said("of them failed: ", (string_address)failed, null);
                        dsp_said_number("the error: ", (p64)(got < 0 ? -got : got), null);
                        return;
                }
                context = came[0];
                if (came[3] > service->call_room)
                {
                        //      Cut short: answered as a bad call, with the room
                        //      to take the next one whole.
                        positive want = came[3];

                        if (memory_reserve((address_any address_to)address_of service->calls,
                                           address_of service->call_room, 0, want, 1, want))
                                dsp_said_number("a call was longer than its room, now ", want, " bytes");
                        service->answer_length = 0;
                        result = DSP_BAD_PARAMETER;
                        continue;
                }
                result = dsp_call_answer(service, came[1], came[2], came[3]);
                service->answered++;
                service->failed += result != 0;
        }
}

static DEAD_END fn dsp_files_run(void)
{
        dsp_service service;
        p64 pause = DSP_PAUSE_LEAST_NS;

        memory_zero(address_of service, sizeof(service));
        for (;;)
        {
                service.device = system_open_at(AT_FDCWD, DSP_NODE, FILE_READ_WRITE | O_CLOEXEC | O_NOFOLLOW);
                if (service.device < 0)
                {
                        host_pause(pause);
                        pause = pause * 2 < DSP_PAUSE_MOST_NS ? pause * 2 : DSP_PAUSE_MOST_NS;
                        continue;
                }
                dsp_serve(address_of service);
                dsp_opens_end(address_of service);
                system_close(service.device);
                pause = DSP_PAUSE_LEAST_NS;
                host_pause(pause);
        }
}

/* Whether the machine has an ADSP: a remote processor of that name. */
static bool dsp_adsp_visit(string_address directory, string_address name, address_any opaque)
{
        p8 path[HOST_PATH_ROOM];
        p8 value[HOST_NAME_ROOM];

        if (host_join(path, sizeof(path), directory, "/", name, "/name") &&
            host_read_kernel(path, value, sizeof(value)) > 0 && string_equals(value, "adsp"))
        {
                address_to(bool address_to) opaque = true;
                return false;
        }
        return true;
}

/*
        The service running for a machine with an ADSP: started unless a
        process already holds its lock. The process is a session of its own,
        its descriptors /dev/null, and outlives whoever started it; nobody
        waits for it, since it waits for the DSP itself.
*/
static fn dsp_files_start(void)
{
        bool adsp = false;
        bipolar lock;

        host_each_entry("/sys/class/remoteproc", dsp_adsp_visit, address_of adsp);
        if (!adsp || host_lock_owner(DSP_LOCK) > 0 || !host_detach(0, 0))
                return;
        host_state_ready();
        lock = host_lock_file(DSP_LOCK, HOST_FILE_SETLK, null);
        if (lock < 0)
                system_call_1(syscall(exit_group), 0);
        dsp_files_run();
}
