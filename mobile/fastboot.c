/*
        Fastboot, what a phone's bootloader speaks over USB.
        (mobile/fastboot.c: src/build/build.c includes it, so it is ./build's.)

            build fastboot <usb device> <interface> <out endpoint> <in endpoint> <command> [file]

        The phone is found by mobile/phone.sh, which reads sysfs for the
        interface fastboot answers on (class ff, subclass 42, protocol 03)
        and names its device node (/dev/bus/usb/BUS/DEV), its number and its
        two bulk endpoints (hex, as sysfs spells them). Linux's usbfs carries
        the rest, so the machine the phone is plugged into needs no Android
        tools: a bulk write for each command, and bulk reads for the
        answers.

        The command is the protocol's own words: getvar:product,
        erase:dtbo, flash:boot, boot, reboot, reboot-bootloader. With a
        file, the file is sent first (download:SIZE, the bootloader answers
        DATA, then the bytes) and the command acts on what was sent. INFO
        and TEXT lines are the bootloader talking, and go to stderr as they
        come; OKAY ends a command (getvar's value is what follows it, and is
        printed alone on stdout), FAIL ends it badly with the reason.

        A file bigger than one download holds (the bootloader's
        max-download-size) is sent in pieces when it is an Android sparse
        image and the command is a flash:. Each piece is downloaded and
        flashed before the next is read, as AOSP's fastboot does, and each
        piece is a sparse image of its own, so the bootloader writes its
        blocks where they belong in the partition. Any other file that big
        is refused before a byte is sent.
*/

//      usbfs's requests, from linux/usbdevice_fs.h: _IOR('U', 15, unsigned)
//      and _IOWR('U', 2, struct usbdevfs_bulktransfer) on a 64-bit machine,
//      whose transfer is three 32-bit words, padding and a pointer.
#define FASTBOOT_CLAIM 0x8004550fu
#define FASTBOOT_BULK 0xc0185502u

//      One usbfs transfer is at most this much: usbfs holds 16 MiB of
//      transfers in flight by default, and a megabyte is all a bulk write
//      needs to keep a USB 2 bootloader busy.
#define FASTBOOT_PIECE 1048576u

typedef struct fastboot_bulk
{
        p32 endpoint, length, timeout, padding;
        p64 data;
} fastboot_bulk;

typedef struct fastboot_link
{
        bipolar fd;
        p32 out, in;
} fastboot_link;

static bipolar fastboot_transfer(fastboot_link address_to phone, p32 endpoint, address_any data, positive length,
                                 p32 milliseconds)
{
        fastboot_bulk bulk = {endpoint, (p32)length, milliseconds, 0, (p64)(positive)data};

        return (bipolar)system_call_3(syscall(ioctl), (positive)phone->fd, FASTBOOT_BULK, (positive)address_of bulk);
}

//      Writes all of data, a megabyte of transfer at a time. usbfs says how
//      much the bootloader took, which can be less than was asked: the rest
//      is sent again from where it stopped.
static bool fastboot_send(fastboot_link address_to phone, address_any data, positive length, p32 milliseconds)
{
        p8 address_to at = (p8 address_to)data;

        while (length > 0)
        {
                positive piece = length < FASTBOOT_PIECE ? length : FASTBOOT_PIECE;
                bipolar sent = fastboot_transfer(phone, phone->out, at, piece, milliseconds);
                if (sent <= 0 || (positive)sent > piece)
                        return false;
                at += sent;
                length -= (positive)sent;
        }
        return true;
}

static p32 fastboot_hex(string_address text, bool address_to good)
{
        p32 value = 0;

        *good = text[0] != 0;
        for (; *text; text++)
        {
                p8 c = (p8)*text;
                p32 digit = c >= '0' && c <= '9' ? (p32)(c - '0') : c >= 'a' && c <= 'f' ? (p32)(c - 'a' + 10)
                          : c >= 'A' && c <= 'F' ? (p32)(c - 'A' + 10) : 16;
                if (digit > 15 || value >> 28)
                        *good = false;
                value = value << 4 | (digit & 15);
        }
        return value;
}

//      A number the bootloader says, in hex with 0x or in decimal, good only
//      when it fits in 64 bits.
static positive fastboot_number(string_address text, bool address_to good)
{
        positive value = 0;
        bool hex = text[0] == '0' && (text[1] == 'x' || text[1] == 'X');
        string_address digits = hex ? text + 2 : text;
        positive base = hex ? 16 : 10;

        *good = digits[0] != 0;
        for (; *digits; digits++)
        {
                p8 c = (p8)*digits;
                positive digit = c >= '0' && c <= '9' ? (positive)(c - '0') : c >= 'a' && c <= 'f' ? (positive)(c - 'a' + 10)
                               : c >= 'A' && c <= 'F' ? (positive)(c - 'A' + 10) : 16;
                if (digit >= base || value > (0xffffffffffffffffu - digit) / base)
                        *good = false;
                value = value * base + digit;
        }
        return value;
}

static fn fastboot_put_hex8(p8 address_to room, p32 value)
{
        for (positive at = 0; at < 8; at++)
                room[at] = (p8)"0123456789abcdef"[(value >> (28 - 4 * at)) & 15];
}

//      download:SIZE, with the size in the eight hex digits the protocol has.
static fn fastboot_download_text(p8 address_to text, positive size)
{
        memory_copy(text, "download:", 9);
        fastboot_put_hex8(text + 9, (p32)size);
        text[17] = 0;
}

static fn fastboot_put_le(p8 address_to at, positive value, positive bytes)
{
        for (positive i = 0; i < bytes; i++)
                at[i] = (p8)(value >> (8 * i));
}

static p32 fastboot_le16(p8 address_to at) { return (p32)at[0] | (p32)at[1] << 8; }

//      Copies what follows OKAY into value, which has room bytes, and ends it
//      with a zero. Nothing is copied into a value of no room.
static fn fastboot_copy(p8 address_to value, positive room, string_address from)
{
        positive at = 0;

        if (room == 0)
                return;
        for (; from[at] && at + 1 < room; at++)
                value[at] = (p8)from[at];
        value[at] = 0;
}

static bool fastboot_starts(string_address text, string_address prefix)
{
        positive n = string_length(prefix);

        return string_length(text) >= n && !memory_compare(text, prefix, n);
}

//      Reads the bootloader's answers until one ends the command. INFO and
//      TEXT lines go to stderr as they come, and a minute of silence is a
//      bootloader that has hung. OKAY returns 0, with what followed it in
//      value when there is one. DATA returns the size the bootloader takes
//      (download only). FAIL, a lost link and an answer nobody knows return
//      -1, and say so when report is set.
static bipolar fastboot_answer(fastboot_link address_to phone, string_address command, p8 address_to value,
                               positive room, bool report)
{
        p8 answer[257];

        for (;;)
        {
                bipolar got = fastboot_transfer(phone, phone->in, answer, 256, 60000);
                if (got == 0)
                        continue;
                if (got < 0)
                {
                        if (report)
                                string_format(log_error, "fastboot: no answer to '%s' in a minute: the phone went away or hung\n",
                                              command);
                        return -1;
                }
                if (got < 4)
                {
                        if (report)
                                string_format(log_error, "fastboot: the answer to '%s' is shorter than its four letters\n",
                                              command);
                        return -1;
                }
                answer[got] = 0;
                string_address rest = (string_address)answer + 4;
                if (!memory_compare(answer, "INFO", 4) || !memory_compare(answer, "TEXT", 4))
                {
                        string_format(log_error, "(bootloader) %s\n", rest);
                        log_flush();
                        continue;
                }
                if (!memory_compare(answer, "OKAY", 4))
                {
                        if (value)
                                fastboot_copy(value, room, rest);
                        return 0;
                }
                if (!memory_compare(answer, "DATA", 4))
                {
                        bool good;
                        p32 size = fastboot_hex(rest, address_of good);

                        if (good)
                                return (bipolar)size;
                        if (report)
                                string_format(log_error, "fastboot: '%s' was told a size it cannot read: %s\n", command, rest);
                        return -1;
                }
                if (report)
                {
                        if (!memory_compare(answer, "FAIL", 4))
                                string_format(log_error, "fastboot: '%s' failed: %s\n", command, rest);
                        else
                                string_format(log_error, "fastboot: '%s' got an answer it does not know: %s\n", command, answer);
                }
                return -1;
        }
}

//      Sends a command, then reads its answer. -1 when the phone did not take
//      the command, or the answer was not OKAY or DATA.
static bipolar fastboot_command(fastboot_link address_to phone, string_address command, p8 address_to value,
                                positive room, bool report)
{
        positive length = string_length(command);

        if (!fastboot_send(phone, command, length, 10000))
        {
                if (report)
                        string_format(log_error, "fastboot: the phone did not take '%s'\n", command);
                return -1;
        }
        return fastboot_answer(phone, command, value, room, report);
}

//      The most one download holds: the bootloader's max-download-size, and
//      never more than the eight hex digits of download:SIZE can name. A
//      bootloader that says nothing usable has no limit but that.
static positive fastboot_limit(fastboot_link address_to phone)
{
        p8 value[257];
        bool good;
        positive limit;

        if (fastboot_command(phone, (string_address)"getvar:max-download-size", value, 257, false) != 0)
                return 0xffffffffu;
        limit = fastboot_number((string_address)value, address_of good);
        return good && limit > 0 && limit < 0xffffffffu ? limit : 0xffffffffu;
}

//      Android sparse images (system/core/libsparse's sparse_format.h): a
//      28-byte file header, then chunks of blocks. A chunk is a 12-byte
//      header and its data: RAW blocks, one 4-byte FILL word for a run of
//      blocks, nothing for a DONT_CARE run (the bootloader skips it), and a
//      CRC32 word with no blocks.
#define SPARSE_MAGIC 0xed26ff3au
#define SPARSE_HEADER 28u
#define SPARSE_CHUNK 12u
#define SPARSE_RAW 0xcac1u
#define SPARSE_FILL 0xcac2u
#define SPARSE_DONT_CARE 0xcac3u
#define SPARSE_CRC32 0xcac4u

//      Where a walk through an image's blocks is: the chunk it reads next,
//      and the run of blocks it is in. A run is a chunk, or the rest of one
//      that a piece cut short.
typedef struct fastboot_sparse
{
        p8 address_to bytes;
        positive block, blocks, chunks_left, next;
        p32 run_type;
        positive run_blocks, run_data;
} fastboot_sparse;

typedef struct fastboot_piece
{
        positive blocks, bytes, chunks;
} fastboot_piece;

typedef struct fastboot_stage
{
        fastboot_link address_to phone;
        positive used;
        p8 bytes[FASTBOOT_PIECE];
} fastboot_stage;

//      Checks the whole image before a byte is sent: the header, that every
//      chunk fits in the file with the size its type has, and that the
//      chunks add up to the blocks the header names. A piece trusts the walk
//      only because this has looked at all of it. Leaves the walk at the
//      first chunk.
static bool fastboot_sparse_open(build_mapped address_to file, fastboot_sparse address_to walk)
{
        p8 address_to bytes = file->bytes;
        positive block, blocks = 0, at = SPARSE_HEADER;
        positive total_blocks, total_chunks;

        if (file->size < SPARSE_HEADER || build_le32(bytes) != SPARSE_MAGIC || fastboot_le16(bytes + 4) != 1 ||
            fastboot_le16(bytes + 8) != SPARSE_HEADER || fastboot_le16(bytes + 10) != SPARSE_CHUNK)
                return false;
        block = build_le32(bytes + 12);
        total_blocks = build_le32(bytes + 16);
        total_chunks = build_le32(bytes + 20);
        if (block == 0 || block % 4 != 0)
                return false;
        for (positive n = 0; n < total_chunks; n++)
        {
                positive run, total;
                p32 type;

                if (at + SPARSE_CHUNK > file->size)
                        return false;
                type = fastboot_le16(bytes + at);
                run = build_le32(bytes + at + 4);
                total = build_le32(bytes + at + 8);
                if (type == SPARSE_RAW)
                {
                        if (total != SPARSE_CHUNK + run * block)
                                return false;
                }
                else if (type == SPARSE_FILL)
                {
                        if (total != SPARSE_CHUNK + 4)
                                return false;
                }
                else if (type == SPARSE_DONT_CARE)
                {
                        if (total != SPARSE_CHUNK)
                                return false;
                }
                else if (type == SPARSE_CRC32)
                {
                        if (total != SPARSE_CHUNK + 4 || run != 0)
                                return false;
                }
                else
                        return false;
                if (total > file->size - at)
                        return false;
                blocks += run;
                at += total;
        }
        if (blocks != total_blocks)
                return false;
        walk->bytes = bytes;
        walk->block = block;
        walk->blocks = total_blocks;
        walk->chunks_left = total_chunks;
        walk->next = SPARSE_HEADER;
        walk->run_blocks = 0;
        walk->run_type = 0;
        walk->run_data = 0;
        return true;
}

//      Makes the walk's run the next one with blocks: a chunk's, or the rest
//      of one. CRC32 chunks have no blocks and are passed over. False at the
//      end of the image.
static bool fastboot_sparse_run(fastboot_sparse address_to walk)
{
        while (walk->run_blocks == 0)
        {
                positive here;

                if (walk->chunks_left == 0)
                        return false;
                here = walk->next;
                walk->run_type = fastboot_le16(walk->bytes + here);
                walk->run_blocks = build_le32(walk->bytes + here + 4);
                walk->run_data = here + SPARSE_CHUNK;
                walk->next = here + build_le32(walk->bytes + here + 8);
                walk->chunks_left--;
        }
        return true;
}

//      How much of the walk one download holds, in budget bytes of chunks:
//      whole runs while they fit, and the last RAW run cut to the blocks
//      that fit, which ends the piece. Runs the walk past what the piece
//      holds, so the caller plans on a copy.
static fn fastboot_piece_plan(fastboot_sparse address_to walk, positive budget, fastboot_piece address_to piece)
{
        piece->blocks = 0;
        piece->bytes = 0;
        piece->chunks = 0;
        while (fastboot_sparse_run(walk))
        {
                positive whole = walk->run_blocks, take = whole, cost;

                if (walk->run_type == SPARSE_RAW)
                {
                        if (budget < SPARSE_CHUNK + walk->block)
                                break;
                        if (take > (budget - SPARSE_CHUNK) / walk->block)
                                take = (budget - SPARSE_CHUNK) / walk->block;
                        cost = SPARSE_CHUNK + take * walk->block;
                }
                else
                {
                        cost = walk->run_type == SPARSE_FILL ? SPARSE_CHUNK + 4 : SPARSE_CHUNK;
                        if (budget < cost)
                                break;
                }
                budget -= cost;
                piece->bytes += cost;
                piece->blocks += take;
                piece->chunks++;
                walk->run_blocks -= take;
                if (walk->run_type == SPARSE_RAW)
                        walk->run_data += take * walk->block;
                if (take < whole)
                        break;
        }
}

static bool fastboot_stage_flush(fastboot_stage address_to stage)
{
        bool sent = stage->used == 0 || fastboot_send(stage->phone, stage->bytes, stage->used, 30000);

        stage->used = 0;
        return sent;
}

static bool fastboot_stage_put(fastboot_stage address_to stage, address_any data, positive length)
{
        p8 address_to from = (p8 address_to)data;

        while (length > 0)
        {
                positive room = FASTBOOT_PIECE - stage->used;
                positive now = length < room ? length : room;

                memory_copy(stage->bytes + stage->used, from, now);
                stage->used += now;
                from += now;
                length -= now;
                if (stage->used == FASTBOOT_PIECE && !fastboot_stage_flush(stage))
                        return false;
        }
        return true;
}

static bool fastboot_chunk(fastboot_stage address_to stage, positive type, positive blocks, positive total)
{
        p8 header[SPARSE_CHUNK];

        fastboot_put_le(header, type, 2);
        fastboot_put_le(header + 2, 0, 2);
        fastboot_put_le(header + 4, blocks, 4);
        fastboot_put_le(header + 8, total, 4);
        return fastboot_stage_put(stage, header, SPARSE_CHUNK);
}

//      Sends one piece: the file header, a DONT_CARE over the blocks before
//      it when there are any, the chunks that cover its blocks, cut the way
//      fastboot_piece_plan cut them, and a DONT_CARE over the blocks after
//      it when there are any. The walk moves along the chunks it sends.
static bool fastboot_piece_send(fastboot_link address_to phone, fastboot_sparse address_to walk, positive start,
                                positive total, fastboot_piece address_to piece)
{
        static fastboot_stage stage;
        p8 header[SPARSE_HEADER];
        positive stop = start + piece->blocks;
        bool head = start > 0, tail = stop < total;

        stage.phone = phone;
        stage.used = 0;
        fastboot_put_le(header, SPARSE_MAGIC, 4);
        fastboot_put_le(header + 4, 1, 2);
        fastboot_put_le(header + 6, 0, 2);
        fastboot_put_le(header + 8, SPARSE_HEADER, 2);
        fastboot_put_le(header + 10, SPARSE_CHUNK, 2);
        fastboot_put_le(header + 12, walk->block, 4);
        fastboot_put_le(header + 16, total, 4);
        fastboot_put_le(header + 20, piece->chunks, 4);
        fastboot_put_le(header + 24, 0, 4);
        if (!fastboot_stage_put(&stage, header, SPARSE_HEADER) ||
            (head && !fastboot_chunk(&stage, SPARSE_DONT_CARE, start, SPARSE_CHUNK)))
                return false;
        for (positive left = piece->blocks; left > 0;)
        {
                positive take;

                if (!fastboot_sparse_run(walk))
                        return false;
                take = walk->run_blocks < left ? walk->run_blocks : left;
                if (walk->run_type == SPARSE_RAW)
                {
                        if (!fastboot_chunk(&stage, SPARSE_RAW, take, SPARSE_CHUNK + take * walk->block) ||
                            !fastboot_stage_put(&stage, walk->bytes + walk->run_data, take * walk->block))
                                return false;
                        walk->run_data += take * walk->block;
                }
                else if (walk->run_type == SPARSE_FILL)
                {
                        if (!fastboot_chunk(&stage, SPARSE_FILL, take, SPARSE_CHUNK + 4) ||
                            !fastboot_stage_put(&stage, walk->bytes + walk->run_data, 4))
                                return false;
                }
                else if (!fastboot_chunk(&stage, SPARSE_DONT_CARE, take, SPARSE_CHUNK))
                        return false;
                walk->run_blocks -= take;
                left -= take;
        }
        if (tail && !fastboot_chunk(&stage, SPARSE_DONT_CARE, total - stop, SPARSE_CHUNK))
                return false;
        return fastboot_stage_flush(&stage);
}

//      A file the phone takes in one download: download:SIZE, the bytes, the
//      command that acts on them.
static bipolar fastboot_whole(fastboot_link address_to phone, build_mapped address_to file, string_address path,
                              string_address command)
{
        p8 text[18];

        fastboot_download_text(text, file->size);
        if (fastboot_command(phone, (string_address)text, null, 0, true) != (bipolar)file->size)
        {
                string_format(log_error, "fastboot: the phone would not take %s (%p bytes)\n", path, file->size);
                return -1;
        }
        if (!fastboot_send(phone, file->bytes, file->size, 30000))
        {
                string_format(log_error, "fastboot: sending %s stopped\n", path);
                return -1;
        }
        if (fastboot_answer(phone, (string_address)text, null, 0, true) != 0)
                return -1;
        return fastboot_command(phone, command, null, 0, true) == 0 ? 0 : -1;
}

//      A sparse image too big for one download, sent a piece at a time: each
//      piece is downloaded and flashed before the next is read, so the phone
//      never holds more than one, and the pieces write the partition in
//      order. Each is a sparse image of its own (fastboot_piece_send).
static bipolar fastboot_pieces(fastboot_link address_to phone, fastboot_sparse address_to walk, string_address path,
                               string_address command, positive limit)
{
        positive start = 0;
        p8 text[18];

        if (limit < SPARSE_HEADER + 3 * SPARSE_CHUNK + walk->block)
        {
                string_format(log_error, "fastboot: the phone takes %p bytes in a download, too few to hold a block of %s\n",
                              limit, path);
                return -1;
        }
        while (start < walk->blocks)
        {
                fastboot_sparse before = *walk, after = *walk;
                fastboot_piece piece;
                positive head = start > 0 ? SPARSE_CHUNK : 0, tail, stop;

                fastboot_piece_plan(&after, limit - SPARSE_HEADER - head - SPARSE_CHUNK, &piece);
                if (piece.blocks == 0)
                {
                        string_format(log_error, "fastboot: no piece of %s fits in the %p bytes the phone takes\n", path, limit);
                        return -1;
                }
                stop = start + piece.blocks;
                tail = stop < walk->blocks ? SPARSE_CHUNK : 0;
                piece.bytes += SPARSE_HEADER + head + tail;
                piece.chunks += (head ? 1 : 0) + (tail ? 1 : 0);
                fastboot_download_text(text, piece.bytes);
                if (fastboot_command(phone, (string_address)text, null, 0, true) != (bipolar)piece.bytes)
                {
                        string_format(log_error, "fastboot: the phone would not take a piece of %s\n", path);
                        return -1;
                }
                if (!fastboot_piece_send(phone, &before, start, walk->blocks, &piece))
                {
                        string_format(log_error, "fastboot: sending a piece of %s stopped\n", path);
                        return -1;
                }
                if (fastboot_answer(phone, (string_address)text, null, 0, true) != 0)
                        return -1;
                if (fastboot_command(phone, command, null, 0, true) != 0)
                        return -1;
                *walk = after;
                start = stop;
        }
        return 0;
}

//      Sends a file for a command: whole when the phone takes it in one
//      download, in pieces when it is a sparse image for a flash:, and refused
//      otherwise, before a byte is sent.
static bipolar fastboot_file(fastboot_link address_to phone, string_address path, string_address command)
{
        build_mapped file;
        fastboot_sparse walk;
        positive limit = fastboot_limit(phone);
        bipolar status = -1;

        if (!build_map_file(path, address_of file))
        {
                string_format(log_error, "fastboot: cannot read %s\n", path);
                return -1;
        }
        if (file.size <= limit)
                status = fastboot_whole(phone, address_of file, path, command);
        else if (!fastboot_starts(command, (string_address)"flash:"))
                string_format(log_error, "fastboot: %s is %p bytes, and the phone takes %p in one download\n", path, file.size,
                              limit);
        else if (!fastboot_sparse_open(address_of file, address_of walk))
                string_format(log_error, "fastboot: %s is %p bytes, more than the phone takes in one download (%p), and is not a sparse image that can go in pieces\n",
                              path, file.size, limit);
        else
                status = fastboot_pieces(phone, address_of walk, path, command, limit);
        system_call_2(syscall(munmap), (positive)file.bytes, file.size);
        return status;
}

static b32 build_fastboot(string_address device, string_address interface, string_address out, string_address in,
                          string_address command, string_address file)
{
        fastboot_link phone;
        bool good_interface, good_out, good_in;
        p32 number = fastboot_hex(interface, address_of good_interface);
        p8 value[257];
        bipolar status;

        phone.out = fastboot_hex(out, address_of good_out);
        phone.in = fastboot_hex(in, address_of good_in);
        if (!good_interface || !good_out || !good_in || (phone.out & 0x80) || !(phone.in & 0x80))
                return build_die("fastboot: the interface and endpoints are hex: an out endpoint, then an in one (80 set)");
        if (!command[0])
                return build_die("fastboot: no command to send");
        phone.fd = system_open_at(AT_FDCWD, device, O_RDWR | O_CLOEXEC);
        if (phone.fd < 0)
        {
                string_format(log_error, "fastboot: cannot open %s: the phone is gone, or this user may not open it\n", device);
                return 1;
        }
        if ((bipolar)system_call_3(syscall(ioctl), (positive)phone.fd, FASTBOOT_CLAIM, (positive)address_of number) < 0)
        {
                string_format(log_error, "fastboot: %s's interface %s is in use, or the phone is gone\n", device, interface);
                system_close(phone.fd);
                return 1;
        }
        if (file && file[0])
                status = fastboot_file(address_of phone, file, command);
        else
        {
                status = fastboot_command(address_of phone, command, value, 257, true);
                if (status == 0 && fastboot_starts(command, (string_address)"getvar:"))
                        string_format(log, "%s\n", value);
        }
        //      A reboot answers OKAY and is gone, or is gone first: either way
        //      it went.
        if (status < 0 && fastboot_starts(command, (string_address)"reboot"))
                status = 0;
        log_flush();
        system_close(phone.fd);
        return status == 0 ? 0 : 1;
}
