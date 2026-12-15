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
        image and the command is a flash:. A piece is at most the smaller of
        max-download-size and max-sparse-size, rounded down to a 4 KiB page,
        and the limits are read again before each piece. Each piece is
        downloaded and flashed before the next is read, as AOSP's fastboot
        does, and each piece is a sparse image of its own, so the bootloader
        writes its blocks where they belong in the partition. Any other file
        that big is refused before a byte is sent.

        A command the phone answers only after a person confirms it on its
        screen (flashing unlock, for one) is waited for, up to fifteen
        minutes, and the line says to look at the phone. A flash:, erase: or
        format: is waited for as long: a big partition can be silent for
        minutes while the phone writes it.
*/

//      usbfs's requests, from linux/usbdevice_fs.h: _IOR('U', 15, unsigned)
//      and _IOWR('U', 2, struct usbdevfs_bulktransfer) on a 64-bit machine,
//      whose transfer is three 32-bit words, padding and a pointer.
#define FASTBOOT_CLAIM 0x8004550fu
#define FASTBOOT_BULK 0xc0185502u

//      A usbfs transfer starts at this much. The kernel places each one in a
//      single contiguous allocation, and every usbfs transfer in the machine
//      shares a 16 MiB budget, so a transfer it cannot place answers ENOMEM.
//      That halves the transfer, as AOSP's fastboot does, down to the floor.
//      The floor is the size AOSP falls back to, one every kernel accepts.
#define FASTBOOT_PIECE 1048576u
#define FASTBOOT_CHUNK_FLOOR 16384u

//      usbfs's USBDEVFS_CLEAR_HALT, _IOR('U', 21, unsigned int): the halt a
//      stalled endpoint is left in is cleared by this, the endpoint number
//      given as the argument.
#define FASTBOOT_CLEAR_HALT 0x80045515u

//      How long a reply may stay silent. A working bootloader answers within
//      a minute. A flash, erase or format of a big partition can be silent for
//      minutes, and a command the phone holds for a person to confirm on its
//      screen can be silent for fifteen: those get the long wait.
#define FASTBOOT_SILENCE 60000u
#define FASTBOOT_LONG_WAIT 900000u

//      The download limit when the bootloader gives no usable number for
//      either limit. A phone that will not take a piece of this size answers
//      with its own FAIL text, which is printed.
#define FASTBOOT_DEFAULT_LIMIT 0x10000000u

//      A piece's limit is rounded down to a page, so a piece never ends in
//      the middle of one.
#define FASTBOOT_PAGE 4096u

typedef struct fastboot_bulk
{
        p32 endpoint, length, timeout, padding;
        p64 data;
} fastboot_bulk;

typedef struct fastboot_link
{
        bipolar fd;
        p32 out, in;
        positive chunk;         // the most one usbfs transfer carries now
} fastboot_link;

static bipolar fastboot_bulk_once(fastboot_link address_to phone, p32 endpoint, address_any data, positive length,
                                  p32 milliseconds)
{
        fastboot_bulk bulk = {endpoint, (p32)length, milliseconds, 0, (p64)(positive)data};

        return (bipolar)system_call_3(syscall(ioctl), (positive)phone->fd, FASTBOOT_BULK, (positive)address_of bulk);
}

//      A bulk transfer. A stalled endpoint answers EPIPE, and every transfer
//      after it fails the same way until its halt is cleared, so the halt is
//      cleared and the transfer tried once more. A second stall is the answer.
static bipolar fastboot_transfer(fastboot_link address_to phone, p32 endpoint, address_any data, positive length,
                                 p32 milliseconds)
{
        bipolar got = fastboot_bulk_once(phone, endpoint, data, length, milliseconds);
        p32 number = endpoint;

        if (got != -EPIPE)
                return got;
        if (system_call_3(syscall(ioctl), (positive)phone->fd, FASTBOOT_CLEAR_HALT, (positive)address_of number) < 0)
                return got;
        return fastboot_bulk_once(phone, endpoint, data, length, milliseconds);
}

//      Writes all of data, a transfer of phone->chunk at a time. usbfs says how
//      much the bootloader took, which can be less than was asked: the rest
//      is sent again from where it stopped. A transfer the kernel cannot place
//      (ENOMEM) halves the chunk for the rest of the session, down to the
//      floor, and is sent again at the new size.
static bool fastboot_send(fastboot_link address_to phone, address_any data, positive length, p32 milliseconds)
{
        p8 address_to at = (p8 address_to)data;

        while (length > 0)
        {
                positive piece = length < phone->chunk ? length : phone->chunk;
                bipolar sent = fastboot_transfer(phone, phone->out, at, piece, milliseconds);
                if (sent == -ENOMEM && phone->chunk > FASTBOOT_CHUNK_FLOOR)
                {
                        phone->chunk = phone->chunk / 2 < FASTBOOT_CHUNK_FLOOR ? FASTBOOT_CHUNK_FLOOR : phone->chunk / 2;
                        continue;
                }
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

static bool fastboot_space(p8 c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

//      A size the bootloader says. The protocol gives sizes in hex, and
//      AOSP's fastboot reads them as hex with or without 0x, so this does
//      too. Spaces around it are skipped. Good only when it is all hex
//      digits and fits in 64 bits.
static positive fastboot_number(string_address text, bool address_to good)
{
        positive value = 0, base = 16, count = 0;

        while (fastboot_space(*text))
                text++;
        if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X'))
                text += 2;
        *good = true;
        for (; *text && !fastboot_space(*text); text++, count++)
        {
                p8 c = (p8)*text;
                positive digit = c >= '0' && c <= '9' ? (positive)(c - '0') : c >= 'a' && c <= 'f' ? (positive)(c - 'a' + 10)
                               : c >= 'A' && c <= 'F' ? (positive)(c - 'A' + 10) : 16;
                if (digit >= base || value > (0xffffffffffffffffu - digit) / base)
                        *good = false;
                else
                        value = value * base + digit;
        }
        while (fastboot_space(*text))
                text++;
        *good = *good && count > 0 && !*text;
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
//      with a zero. Nothing is copied into a value of no room. Spaces before
//      it and the spaces, tabs and line ends after it are dropped: some
//      bootloaders end a value with a carriage return, and the value is what
//      a script compares.
static fn fastboot_copy(p8 address_to value, positive room, string_address from)
{
        positive at = 0;

        if (room == 0)
                return;
        while (fastboot_space(*from))
                from++;
        for (; from[at] && at + 1 < room; at++)
                value[at] = (p8)from[at];
        while (at > 0 && fastboot_space(value[at - 1]))
                at--;
        value[at] = 0;
}

static bool fastboot_starts(string_address text, string_address prefix)
{
        positive n = string_length(prefix);

        return string_length(text) >= n && !memory_compare(text, prefix, n);
}

//      The commands the phone answers only once a person has confirmed them on
//      its screen with the volume keys: the unlock and lock ones. Their answer
//      can take minutes, and that is a person deciding, not a hang.
static bool fastboot_waits_for_user(string_address command)
{
        return fastboot_starts(command, (string_address)"flashing unlock") ||
               fastboot_starts(command, (string_address)"flashing lock") ||
               fastboot_starts(command, (string_address)"oem unlock") ||
               fastboot_starts(command, (string_address)"oem lock");
}

//      The commands whose answer can take minutes: writing, erasing and
//      formatting a partition, and the ones a person confirms. AOSP's
//      fastboot notes that INFO lines come during flash and erase "if they
//      are backed by slow media like NAND/NOR flash", and its reads have no
//      timeout at all; these are given the long wait rather than the minute.
static bool fastboot_waits_long(string_address command)
{
        return fastboot_starts(command, (string_address)"flash:") ||
               fastboot_starts(command, (string_address)"erase:") ||
               fastboot_starts(command, (string_address)"format:") || fastboot_waits_for_user(command);
}

//      Whether an answer is text the bootloader wrote: printable bytes, with
//      tabs and line ends allowed. A Qualcomm in 9008 mode or a MediaTek in
//      BROM or preloader mode answers in bytes of its own, and that is said
//      as such, not printed as garbage.
static bool fastboot_is_text(p8 address_to answer, positive length)
{
        for (positive i = 0; i < length; i++)
                if ((answer[i] < 0x20 && answer[i] != '\t' && answer[i] != '\r' && answer[i] != '\n') || answer[i] >= 0x7f)
                        return false;
        return true;
}

//      One INFO or TEXT line: the bootloader's own "(bootloader) " prefix is
//      not doubled, and a blank line is not printed. Trailing spaces and a
//      carriage return are dropped.
static fn fastboot_say_line(p8 address_to line)
{
        positive length = string_length(line);

        while (length && (line[length - 1] == '\r' || line[length - 1] == ' '))
                line[--length] = 0;
        if (fastboot_starts(line, (string_address)"(bootloader) "))
                line += 13;
        if (*line)
                string_format(log_error, "(bootloader) %s\n", line);
        log_flush();
}

//      An INFO or TEXT reply, which may run over several lines: each line is
//      printed with the prefix, so a reply that spans lines reads as one
//      message rather than a prefix and then bare text. The reply's buffer is
//      ours and is cut in place.
static fn fastboot_say(p8 address_to text)
{
        while (*text)
        {
                p8 address_to stop = text;
                bool more;

                while (*stop && *stop != '\n')
                        stop++;
                more = *stop == '\n';
                *stop = 0;
                fastboot_say_line(text);
                text = more ? stop + 1 : stop;
        }
}

//      Reads the bootloader's answers until one ends the command. INFO and
//      TEXT lines go to stderr as they come, and a minute of silence is a
//      bootloader that has hung, except for a command the person confirms on
//      the phone, which gets fifteen minutes. OKAY returns 0, with what
//      followed it in value when there is one. DATA returns the size the
//      bootloader takes (download only). FAIL, a lost link and an answer
//      nobody knows return -1, and say so when report is set. FAIL's text is
//      printed as the bootloader wrote it.
static bipolar fastboot_answer(fastboot_link address_to phone, string_address command, p8 address_to value,
                               positive room, bool report)
{
        p8 answer[257];
        p32 silence = fastboot_waits_long(command) ? FASTBOOT_LONG_WAIT : FASTBOOT_SILENCE;

        for (;;)
        {
                bipolar got = fastboot_transfer(phone, phone->in, answer, 256, silence);
                if (got == 0)
                        continue;
                if (got < 0)
                {
                        if (report && got == -ETIMEDOUT)
                                string_format(log_error, "fastboot: no answer to '%s' in %p seconds: the phone is silent or hung. A phone on a USB 3 port, or behind a hub, can go quiet: plug it straight into a USB 2 port and try again\n",
                                              command, (positive)silence / 1000);
                        else if (report)
                                string_format(log_error, "fastboot: the phone went away during '%s' (error %p)\n", command, (positive)(-got));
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
                        fastboot_say(rest);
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
                        positive size = fastboot_number(rest, address_of good);

                        if (good && size <= 0xffffffffu)
                                return (bipolar)size;
                        if (report)
                                string_format(log_error, "fastboot: '%s' was told a size it cannot read: %s\n", command, rest);
                        return -1;
                }
                if (report)
                {
                        if (!memory_compare(answer, "FAIL", 4))
                                string_format(log_error, "fastboot: '%s' failed: %s\n", command, rest);
                        else if (!fastboot_is_text(answer, (positive)got))
                                string_format(log_error, "fastboot: '%s' got bytes that are not fastboot. The phone is not in fastboot: a Qualcomm in 9008 mode, or a MediaTek in BROM or preloader mode, answers so\n",
                                              command);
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

        if (fastboot_waits_for_user(command))
        {
                string_format(log_error, "fastboot: look at the phone: '%s' waits for you to confirm it on its screen, for up to %p minutes\n",
                              command, (positive)FASTBOOT_LONG_WAIT / 60000);
                log_flush();
        }
        if (!fastboot_send(phone, command, length, 10000))
        {
                if (report)
                        string_format(log_error, "fastboot: the phone did not take '%s'\n", command);
                return -1;
        }
        return fastboot_answer(phone, command, value, room, report);
}

//      One getvar's number, or 0 when the bootloader gives nothing usable for
//      it. That is not an error: the other limit, or the default, stands in.
static positive fastboot_getvar_number(fastboot_link address_to phone, string_address command)
{
        p8 value[257];
        bool good;
        positive number;

        if (fastboot_command(phone, command, value, 257, false) != 0)
                return 0;
        number = fastboot_number((string_address)value, address_of good);
        return good ? number : 0;
}

typedef struct fastboot_limits
{
        positive download;      // the most one download holds
        positive piece;         // the most one sparse piece holds
} fastboot_limits;

//      Both limits, read from the phone now. download:SIZE has eight hex
//      digits, so neither limit is taken above 0xffffffff. A limit the
//      bootloader does not give stands in for the other one, and when it gives
//      neither, the default does. A piece is cut to the smaller limit, rounded
//      down to a page.
static fastboot_limits fastboot_read_limits(fastboot_link address_to phone)
{
        positive download = fastboot_getvar_number(phone, (string_address)"getvar:max-download-size");
        positive sparse = fastboot_getvar_number(phone, (string_address)"getvar:max-sparse-size");
        fastboot_limits limits;

        if (!download && !sparse)
                download = sparse = FASTBOOT_DEFAULT_LIMIT;
        if (!download)
                download = sparse;
        if (!sparse)
                sparse = download;
        if (download > 0xffffffffu)
                download = 0xffffffffu;
        if (sparse > 0xffffffffu)
                sparse = 0xffffffffu;
        limits.download = download;
        limits.piece = (download < sparse ? download : sparse) & ~(positive)(FASTBOOT_PAGE - 1);
        return limits;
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
//      The limits are read again for each piece: a piece is cut to what the
//      phone takes at the moment it is sent, not what it took when the file
//      was first looked at.
static bipolar fastboot_pieces(fastboot_link address_to phone, fastboot_sparse address_to walk, string_address path,
                               string_address command)
{
        positive start = 0;
        p8 text[18];

        while (start < walk->blocks)
        {
                fastboot_limits limits = fastboot_read_limits(phone);
                fastboot_sparse before = *walk, after = *walk;
                fastboot_piece piece;
                positive head = start > 0 ? SPARSE_CHUNK : 0, tail, stop;

                if (limits.piece < SPARSE_HEADER + 3 * SPARSE_CHUNK + walk->block)
                {
                        string_format(log_error, "fastboot: the phone takes %p bytes in a piece, too few to hold a block of %s\n",
                                      limits.piece, path);
                        return -1;
                }
                fastboot_piece_plan(&after, limits.piece - SPARSE_HEADER - head - SPARSE_CHUNK, &piece);
                if (piece.blocks == 0)
                {
                        string_format(log_error, "fastboot: no piece of %s fits in the %p bytes the phone takes\n", path, limits.piece);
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

//      Sends a file for a command. A sparse image for a flash: is cut into
//      pieces when it is over a piece, even one that would fit a download, so
//      every sparse piece is within the smaller limit. Any other file goes
//      whole when the download takes it, and is refused otherwise, before a
//      byte is sent.
static bipolar fastboot_file(fastboot_link address_to phone, string_address path, string_address command)
{
        build_mapped file;
        fastboot_sparse walk;
        fastboot_limits limits = fastboot_read_limits(phone);
        bool flash = fastboot_starts(command, (string_address)"flash:");
        bipolar status = -1;

        if (!build_map_file(path, address_of file))
        {
                string_format(log_error, "fastboot: cannot read %s\n", path);
                return -1;
        }
        if (flash && file.size > limits.piece && fastboot_sparse_open(address_of file, address_of walk))
                status = fastboot_pieces(phone, address_of walk, path, command);
        else if (file.size <= limits.download)
                status = fastboot_whole(phone, address_of file, path, command);
        else if (flash)
                string_format(log_error, "fastboot: %s is %p bytes, more than the phone takes in one download (%p), and is not a sparse image that can go in pieces\n",
                              path, file.size, limits.download);
        else
                string_format(log_error, "fastboot: %s is %p bytes, and the phone takes %p in one download\n", path, file.size,
                              limits.download);
        system_call_2(syscall(munmap), (positive)file.bytes, file.size);
        return status;
}

//      Appends text to at, ends it with a zero, and returns its length.
static positive fastboot_append(p8 address_to at, string_address text)
{
        positive n = 0;

        for (; text[n]; n++)
                at[n] = (p8)text[n];
        at[n] = 0;
        return n;
}

//      The decimal digits of value, written at at with a zero after them.
//      Returns how many digits there are.
static positive fastboot_put_decimal(p8 address_to at, positive value)
{
        p8 digits[24];
        positive n = 0, length = 0;

        do
        {
                digits[n++] = (p8)('0' + value % 10);
                value /= 10;
        } while (value);
        while (n)
                at[length++] = digits[--n];
        at[length] = 0;
        return length;
}

//      The vendor ID of the device a usb node is, as sysfs spells it. The
//      node's device number names its sysfs entry, /sys/dev/char/MAJOR:MINOR,
//      which any user may read even where the node may not be opened. False
//      when it cannot be read.
static bool fastboot_vendor(string_address device, p8 address_to vendor, positive room)
{
        error_stat node;
        p8 path[64];
        positive rdev, at;
        bipolar handle, got;

        if (stat(device, address_of node) != 0)
                return false;
        rdev = (positive)node.st_rdev;
        at = fastboot_append(path, (string_address)"/sys/dev/char/");
        at += fastboot_put_decimal(path + at, ((rdev >> 8) & 0xfffu) | ((rdev >> 32) & ~(positive)0xfffu));
        path[at++] = ':';
        at += fastboot_put_decimal(path + at, (rdev & 0xffu) | ((rdev >> 12) & ~(positive)0xffu));
        fastboot_append(path + at, (string_address)"/idVendor");
        handle = system_open_at(AT_FDCWD, (string_address)path, O_RDONLY | O_CLOEXEC);
        if (handle < 0)
                return false;
        got = system_call_3(syscall(read), (positive)handle, (positive)vendor, room - 1);
        system_close(handle);
        if (got <= 0)
                return false;
        while (got > 0 && (vendor[got - 1] == '\n' || vendor[got - 1] == ' '))
                got--;
        vendor[got] = 0;
        return got > 0;
}

//      Says why a phone's usb node would not open. A user the node's mode
//      keeps out needs a udev rule for the phone's vendor, so the vendor is
//      named and the rule spelled out. A node that is gone says so.
static fn fastboot_open_failed(string_address device, bipolar error)
{
        p8 vendor[32];

        if (error == -ENOENT || error == -ENODEV)
        {
                string_format(log_error, "fastboot: cannot open %s: the phone is gone\n", device);
                return;
        }
        if (error != -EACCES)
        {
                string_format(log_error, "fastboot: cannot open %s (error %p)\n", device, (positive)(-error));
                return;
        }
        if (!fastboot_vendor(device, vendor, sizeof vendor))
        {
                string_format(log_error, "fastboot: cannot open %s: this user may not open the phone. A udev rule is needed for the phone's USB vendor, which sysfs did not say (lsusb names it)\n",
                              device);
                return;
        }
        string_format(log_error, "fastboot: cannot open %s: this user may not open the phone. A udev rule is needed for USB vendor %s, to give this user access to it (SUBSYSTEM==\"usb\", ATTR{idVendor}==\"%s\", TAG+=\"uaccess\"). Then unplug the phone and plug it in again\n",
                      device, vendor, vendor);
}

//      Says why a phone's interface would not be claimed. Another driver
//      holding it is the usual cause, and gvfs (its MTP side) and ModemManager
//      are the ones that bind a phone on their own.
static fn fastboot_claim_failed(string_address device, string_address interface, bipolar error)
{
        if (error == -EBUSY)
                string_format(log_error, "fastboot: interface %s of %s is held by another driver. gvfs (its MTP) and ModemManager are the usual holders: stop them, or unplug the phone and plug it in again, then try again\n",
                              interface, device);
        else if (error == -ENOENT || error == -ENODEV)
                string_format(log_error, "fastboot: the phone at %s is gone before its interface %s could be claimed\n", device, interface);
        else
                string_format(log_error, "fastboot: cannot claim interface %s of %s (error %p)\n", interface, device, (positive)(-error));
}

static b32 build_fastboot(string_address device, string_address interface, string_address out, string_address in,
                          string_address command, string_address file)
{
        fastboot_link phone;
        bool good_interface, good_out, good_in;
        p32 number = fastboot_hex(interface, address_of good_interface);
        p8 value[257];
        bipolar status;
        bipolar claimed;

        phone.out = fastboot_hex(out, address_of good_out);
        phone.in = fastboot_hex(in, address_of good_in);
        if (!good_interface || !good_out || !good_in || (phone.out & 0x80) || !(phone.in & 0x80))
                return build_die("fastboot: the interface and endpoints are hex: an out endpoint, then an in one (80 set)");
        if (!command[0])
                return build_die("fastboot: no command to send");
        phone.fd = system_open_at(AT_FDCWD, device, O_RDWR | O_CLOEXEC);
        if (phone.fd < 0)
        {
                fastboot_open_failed(device, (bipolar)phone.fd);
                return 1;
        }
        phone.chunk = FASTBOOT_PIECE;
        claimed = (bipolar)system_call_3(syscall(ioctl), (positive)phone.fd, FASTBOOT_CLAIM, (positive)address_of number);
        if (claimed < 0)
        {
                fastboot_claim_failed(device, interface, claimed);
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
