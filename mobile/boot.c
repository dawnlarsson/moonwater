/*
        Android boot images, the one thing a phone's bootloader boots.
        (mobile/boot.c: src/build/build.c includes it, so it is ./build's.)

            build bootimg-info <boot.img | vendor_boot.img>
            build bootimg <out> <stock boot.img | vN[+OPTION...]> <kernel> [dtb] [cmdline] [ramdisk]
            build vendorbootimg <out> <v3 | v4> <dtb> [cmdline] [ramdisk]
            build qcdt <out> <dtb...>

        A phone's bootloader takes a partition of a header and pages after it,
        and the header says where each part goes in memory. Which of five
        headers (versions 0 to 4), the page size, the load addresses and the
        os_version a bootloader accepts differ by phone, and the stock image
        on the phone already has them right: so the packer reads the stock
        image and writes ours with its numbers. Versions 0 and 1 carry the
        device tree appended to the kernel, which is where the bootloaders of
        that age look for it; version 2 has a section for it; 3 and 4 keep it
        in vendor_boot, a partition of its own that vendorbootimg writes. The
        ramdisk is the root, a compressed cpio, for a bootloader that will not
        load a kernel with the root built in (Qualcomm's stop near 85 MB
        unpacked); without one it is empty and the root is the kernel's
        built-in initramfs.

        Qualcomm's older LK bootloaders (the msm8916 to msm8974 era) take a
        version 0 image whose device tree is a QCDT table instead: dtbtool's
        table of the device trees by their qcom,msm-id, qcom,board-id and
        qcom,pmic-id, which qcdt writes. The table goes where the second stage
        is, after the ramdisk, and the header field that AOSP calls
        header_version holds its size there (dt_size), so a version 0 header
        with a table reads as version 0 with dt_size set.

        The id of a version 0 to 2 header is the SHA-1 mkbootimg puts there:
        the kernel, the ramdisk and the second stage, each followed by its
        size, and the device tree with its size when there is one (a QCDT
        table in the place osm0sis's mkbootimg hashes its --dt). A stock
        image whose id is SHA-256 (bytes past 20 not all zero) gets a
        SHA-256 id, as magiskboot keeps it. Versions 3 and 4 have no id. A
        command line longer than 511 bytes is cut at
        byte 511, as AOSP mkbootimg cuts it: the first 511 bytes are cmdline,
        and the rest, from byte 511 on, is extra_cmdline. The two read back
        as one line.

        A vN spec in place of the stock image takes options after its
        version, each after a '+'. append puts the device tree at the end
        of the kernel, as a version 0 or 1 image has it by default; a
        version 2 image without it has the device tree in its section.
        mtk puts a MediaTek header (mkmtkhdr's: magic 0x58881688, the
        payload's size, the name KERNEL or ROOTFS, then 0xff to 512 bytes)
        on the kernel and the ramdisk. seandroid appends the 16 bytes
        SEANDROIDENFORCE after the last section, where a Samsung bootloader
        looks for them. page=N sets a version 0 to 2 image's page (a power
        of two from 2 KiB to 64 KiB) and base=ADDR the base its load
        addresses are offsets from (version 0 to 2 only). os=A.B.C and
        patch=YYYY-MM set the os_version and patch level a bootloader may
        compare with the phone's own (a patch level older than the phone's
        is refused by some bootloaders); without them both are 0. Any other
        option is refused.
*/
#define BOOTIMG_MAGIC "ANDROID!"
#define BUILD_VENDOR_MAGIC "VNDRBOOT"

static bool build_write_file(string_address path, string_address data, positive length);

typedef struct build_mapped
{
        p8 address_to bytes;
        positive size;
} build_mapped;

static b32 build_vendor_info(string_address path, build_mapped address_to image);

static bool build_map_file(string_address path, build_mapped address_to into)
{
        error_stat status;
        bipolar fd = system_open_at(AT_FDCWD, path, O_RDONLY | O_CLOEXEC);

        into->bytes = null;
        into->size = 0;
        if (fd < 0)
                return false;
        if (fstat((b32)fd, address_of status) < 0 || status.st_size <= 0)
        {
                system_close(fd);
                return false;
        }
        into->size = (positive)status.st_size;
        bipolar mapped = (bipolar)system_call_6(syscall(mmap), 0, into->size, FILE_PROTECT_READ,
                                                FILE_MAP_PRIVATE, (positive)fd, 0);
        system_close(fd);
        if (mapped < 0 && mapped > -4096)
        {
                into->size = 0;
                return false;
        }
        into->bytes = (p8 address_to)mapped;
        return true;
}

static fn build_unmap(build_mapped address_to mapped)
{
        if (mapped->bytes)
                system_call_2(syscall(munmap), (positive)mapped->bytes, mapped->size);
        mapped->bytes = null;
        mapped->size = 0;
}

static p32 build_le16(p8 address_to at) { return (p32)at[0] | (p32)at[1] << 8; }
static p32 build_le32(p8 address_to at) { return (p32)at[0] | (p32)at[1] << 8 | (p32)at[2] << 16 | (p32)at[3] << 24; }
static p64 build_le64(p8 address_to at) { return build_le32(at) | (p64)build_le32(at + 4) << 32; }
static fn build_put16(p8 address_to at, p32 value) { at[0] = (p8)value; at[1] = (p8)(value >> 8); }
static fn build_put32(p8 address_to at, p32 value)
{
        build_put16(at, value);
        build_put16(at + 2, value >> 16);
}
static fn build_put64(p8 address_to at, p64 value)
{
        build_put32(at, (p32)value);
        build_put32(at + 4, (p32)(value >> 32));
}

//      Zeroed memory for a table, or null when it is empty or there is none.
static p8 address_to build_anon(positive bytes)
{
        bipolar mapped;

        if (!bytes)
                return null;
        mapped = (bipolar)system_call_6(syscall(mmap), 0, bytes, FILE_PROTECT_READ | FILE_PROTECT_WRITE,
                                        FILE_MAP_PRIVATE | FILE_MAP_ANONYMOUS, (positive)-1, 0);
        if (mapped < 0 && mapped > -4096)
                return null;
        return (p8 address_to)mapped;
}

//      A value as that many hexadecimal digits, the most significant first,
//      with no prefix and no terminator.
static fn build_hex_digits(p64 value, positive digits, p8 address_to room)
{
        for (positive at = 0; at < digits; at++)
                room[at] = (p8)"0123456789abcdef"[(value >> (4 * (digits - 1 - at))) & 15];
}

//      A value as 0x and that many hexadecimal digits, into room (19 bytes
//      at most).
static string_address build_hex_number(p64 value, positive digits, p8 address_to room)
{
        room[0] = '0'; room[1] = 'x';
        build_hex_digits(value, digits, room + 2);
        room[2 + digits] = 0;
        return (string_address)room;
}

//      The value of one hexadecimal digit, or 16, which no base up to 16 reads.
static p64 build_digit(p8 c)
{
        if (c >= '0' && c <= '9')
                return c - '0';
        if (c >= 'a' && c <= 'f')
                return c - 'a' + 10;
        if (c >= 'A' && c <= 'F')
                return c - 'A' + 10;
        return 16;
}

/*
        The digits of text, length of them, read in base (2 to 16) into out. False
        when there are none, when one is not a digit of the base, or when the
        number would pass largest. The test is made before each digit is added,
        so the value cannot wrap around and pass.
*/
static bool build_digits(string_address text, positive length, p64 base, p64 largest, p64 address_to out)
{
        p64 value = 0;

        if (!length)
                return false;
        for (positive at = 0; at < length; at++)
        {
                p64 digit = build_digit((p8)text[at]);

                if (digit >= base || value > (largest - digit) / base)
                        return false;
                value = value * base + digit;
        }
        *out = value;
        return true;
}

//      A page size a bootloader takes: a power of two from 2 KiB to 64 KiB.
static bool build_page_ok(p64 page) { return page >= 2048 && page <= 65536 && !(page & (page - 1)); }

static positive build_pages(positive bytes, positive page) { return (bytes + page - 1) / page * page; }

/*      What a stock image says. Offsets are the header's, from AOSP's
        bootimg.h: v0 to v2 share the first 1632 bytes, v3 and v4 another.
        dt_size is the size of a QCDT table that a version 0 header keeps at
        offset 40, where the other versions keep header_version; it is 0 for
        any other image. */
typedef struct build_bootimg
{
        p32 version, page, kernel_size, ramdisk_size, second_size, os_version;
        p32 kernel_addr, ramdisk_addr, second_addr, tags_addr;
        p32 header_size, recovery_dtbo_size, dtb_size, signature_size, dt_size;
        p64 recovery_dtbo_offset, dtb_addr;
        p8 name[16 + 1], id[32], cmdline[1536 + 1], extra_cmdline[1024 + 1];
} build_bootimg_header;

//      Where a version 0 header's QCDT table starts: after the header's page,
//      then the kernel, the ramdisk and the second stage, each from a page of
//      its own.
static positive build_bootimg_dt_at(build_bootimg_header address_to b)
{
        return b->page + build_pages(b->kernel_size, b->page) + build_pages(b->ramdisk_size, b->page) +
               build_pages(b->second_size, b->page);
}

/*      Reads a header. The reason it refuses an image is returned, and null
        is returned for one it reads. A field at 40 past 2 is a QCDT table's
        size in a version 0 header (dt_size): the image reads as version 0,
        and is refused unless the table's magic is where dt_size puts it. */
static string_address build_bootimg_read(build_mapped address_to image, build_bootimg_header address_to out)
{
        p8 address_to h = image->bytes;
        p32 version;

        memory_fill(out, 0, sizeof *out);
        //      A header fills a page of at least 2 KiB, so an image shorter
        //      than the largest version 0 to 2 header cannot be one, and every
        //      field read below is inside the file.
        if (image->size < 1660)
                return (string_address)"it is shorter than an Android header";
        //      The wrappers other vendors put in front of an image are named,
        //      so the refusal says what is there.
        if (!memory_compare(h, "DHTB", 4))
                return (string_address)"it starts with a DHTB header, a wrapper in front of the image, which pack does not strip";
        if (!memory_compare(h, "\177ELF", 4))
                return (string_address)"it is an ELF file, which some vendors' boot images are, and pack does not unwrap";
        if (memory_compare(h, BOOTIMG_MAGIC, 8))
                return (string_address)"it has no ANDROID! magic at its start";
        //      Every version keeps header_version at 40, and only v3 and v4
        //      have 3 or 4 there; past the kernel size the two layouts part.
        version = build_le32(h + 40);
        out->kernel_size = build_le32(h + 8);
        if (version == 3 || version == 4)
        {
                out->version = version;
                out->ramdisk_size = build_le32(h + 12);
                out->os_version = build_le32(h + 16);
                out->header_size = build_le32(h + 20);
                out->page = 4096;
                if (version == 4)
                        out->signature_size = build_le32(h + 1580);
                memory_copy(out->cmdline, h + 44, 1536);
                return null;
        }
        out->dt_size = version > 2 ? version : 0;
        version = version > 2 ? 0 : version;
        out->version = version;
        out->kernel_addr = build_le32(h + 12);
        out->ramdisk_size = build_le32(h + 16);
        out->ramdisk_addr = build_le32(h + 20);
        out->second_size = build_le32(h + 24);
        out->second_addr = build_le32(h + 28);
        out->tags_addr = build_le32(h + 32);
        out->page = build_le32(h + 36);
        out->os_version = build_le32(h + 44);
        memory_copy(out->name, h + 48, 16);
        memory_copy(out->cmdline, h + 64, 512);
        memory_copy(out->id, h + 576, 32);
        memory_copy(out->extra_cmdline, h + 608, 1024);
        if (version >= 1)
        {
                out->recovery_dtbo_size = build_le32(h + 1632);
                out->recovery_dtbo_offset = build_le64(h + 1636);
                out->header_size = build_le32(h + 1644);
        }
        if (version == 2)
        {
                out->dtb_size = build_le32(h + 1648);
                out->dtb_addr = build_le64(h + 1652);
        }
        if (!build_page_ok(out->page))
                return (string_address)"its page size is not a power of two from 2 KiB to 64 KiB";
        if (out->dt_size)
        {
                positive at = build_bootimg_dt_at(out);

                //      A table is at least its 12-byte header, and it has to
                //      lie inside the file.
                if (out->dt_size < 12 || at > image->size || image->size - at < out->dt_size ||
                    memory_compare(h + at, "QCDT", 4))
                        return (string_address)"its header version is not one of 0 to 4, and no QCDT table is where its dt_size is";
        }
        return null;
}

//      a + b, or the largest value when the sum would wrap.
static positive build_add(positive a, positive b) { return a > (positive)-1 - b ? (positive)-1 : a + b; }

//      reach, or the end of a section of size bytes at at if that is past it.
//      An empty section adds nothing.
static positive build_extend(positive reach, positive at, positive size)
{
        positive stop = build_add(at, size);

        if (!size)
                return reach;
        return stop > reach ? stop : reach;
}

/*      How far into the file the header's sections reach. Each section starts
        where the one before it ends, padded to a page, and the last one counts
        unpadded: an image without the padding after its last section is still
        whole. A version 1 recovery section is where its header says, and a
        version 2 device tree follows it. */
static positive build_bootimg_reach(build_bootimg_header address_to b)
{
        positive page = b->page;
        positive reach = page;
        positive at = page;

        reach = build_extend(reach, at, b->kernel_size);
        at += build_pages(b->kernel_size, page);
        reach = build_extend(reach, at, b->ramdisk_size);
        at += build_pages(b->ramdisk_size, page);
        if (b->version >= 3)
                return b->version == 4 ? build_extend(reach, at, b->signature_size) : reach;
        reach = build_extend(reach, at, b->second_size);
        at += build_pages(b->second_size, page);
        //      A version 0 header's QCDT table takes the second stage's place.
        if (b->version == 0)
                reach = build_extend(reach, at, b->dt_size);
        if (b->version >= 1 && b->recovery_dtbo_size)
        {
                reach = build_extend(reach, b->recovery_dtbo_offset, b->recovery_dtbo_size);
                at = build_add(b->recovery_dtbo_offset, build_pages(b->recovery_dtbo_size, page));
        }
        if (b->version == 2)
                reach = build_extend(reach, at, b->dtb_size);
        return reach;
}

static b32 build_bootimg_info(string_address path)
{
        build_mapped image;
        build_bootimg_header b;
        string_address reason;
        p8 hex[5][19], id[65];

        if (!build_map_file(path, address_of image))
        {
                string_format(log_error, (string_address)"bootimg-info: %s cannot be read, or is empty\n", path);
                return 1;
        }
        if (image.size >= 8 && !memory_compare(image.bytes, BUILD_VENDOR_MAGIC, 8))
                return build_vendor_info(path, address_of image);
        reason = build_bootimg_read(address_of image, address_of b);
        if (reason)
        {
                string_format(log_error, (string_address)"bootimg-info: %s is not an Android boot image: %s\n", path, reason);
                build_unmap(address_of image);
                return 1;
        }
        string_format(log, (string_address)"header_version %p\npage_size %p\nkernel_size %p\nramdisk_size %p\n",
                      (positive)b.version, (positive)b.page, (positive)b.kernel_size, (positive)b.ramdisk_size);
        if (b.version < 3)
        {
                string_format(log, (string_address)"second_size %p\nkernel_addr %s\nramdisk_addr %s\nsecond_addr %s\ntags_addr %s\n",
                              (positive)b.second_size, build_hex_number(b.kernel_addr, 8, hex[0]),
                              build_hex_number(b.ramdisk_addr, 8, hex[1]), build_hex_number(b.second_addr, 8, hex[2]),
                              build_hex_number(b.tags_addr, 8, hex[3]));
                string_format(log, (string_address)"name %s\n", (string_address)b.name);
                if (b.dt_size)
                        string_format(log, (string_address)"dt_size %p (a QCDT table: version %p, %p entries)\n", (positive)b.dt_size,
                                      (positive)build_le32(image.bytes + build_bootimg_dt_at(address_of b) + 4),
                                      (positive)build_le32(image.bytes + build_bootimg_dt_at(address_of b) + 8));
        }
        if (b.version >= 1)
                string_format(log, (string_address)"recovery_dtbo_size %p\nrecovery_dtbo_offset %p\n", (positive)b.recovery_dtbo_size,
                              (positive)b.recovery_dtbo_offset);
        if (b.version == 2)
                string_format(log, (string_address)"dtb_size %p\ndtb_addr %s\n", (positive)b.dtb_size,
                              build_hex_number(b.dtb_addr, b.dtb_addr >> 32 ? 16 : 8, hex[4]));
        if (b.version >= 1)
                string_format(log, (string_address)"header_size %p\n", (positive)b.header_size);
        if (b.version == 4)
                string_format(log, (string_address)"signature_size %p\n", (positive)b.signature_size);
        if (b.os_version)
                string_format(log, (string_address)"os_version %p.%p.%p patch %p-%s%p\n", (positive)(b.os_version >> 25),
                              (positive)((b.os_version >> 18) & 127), (positive)((b.os_version >> 11) & 127),
                              (positive)(2000 + ((b.os_version >> 4) & 127)), (b.os_version & 15) < 10 ? "0" : "",
                              (positive)(b.os_version & 15));
        else
                string_format(log, (string_address)"os_version none\n");
        if (b.version < 3)
        {
                for (positive at = 0; at < 32; at++)
                        build_hex_digits(b.id[at], 2, id + 2 * at);
                id[64] = 0;
                string_format(log, (string_address)"id %s\n", (string_address)id);
        }
        string_format(log, (string_address)"cmdline %s%s\n", (string_address)b.cmdline, (string_address)b.extra_cmdline);
        log_flush();
        if (build_bootimg_reach(address_of b) > image.size)
        {
                string_format(log_error, (string_address)"bootimg-info: %s is truncated: its sections reach %p bytes and the file has %p\n",
                              path, build_bootimg_reach(address_of b), image.size);
                build_unmap(address_of image);
                return 1;
        }
        build_unmap(address_of image);
        return 0;
}

//      Adds one section of a version 0 to 2 id: its bytes, then its size.
static fn build_id_section(digest_state address_to sha, p8 address_to bytes, positive size)
{
        p8 length[4];

        if (size)
                digest_write(sha, bytes, size);
        build_put32(length, (p32)size);
        digest_write(sha, length, 4);
}

//      The options of a vN spec (see the top of this file). Each flag is
//      set by its word, and the numbers by page= and base=.
typedef struct build_bootimg_options
{
        bool append, mtk, seandroid, page_set, base_set, os_set, patch_set;
        positive page;
        p64 base;
        p32 os, patch;
} build_bootimg_options;

#define BUILD_MTK_HEADER 512
#define BUILD_MTK_MAGIC 0x58881688u
#define BUILD_MTK_NAME 32
#define BUILD_SEANDROID "SEANDROIDENFORCE"
#define BUILD_SEANDROID_BYTES 16
#define BUILD_BASE_ROOM 0xefffffffu
#define BUILD_FDT_MAGIC 0xd00dfeedu
#define BUILD_LZ4_LEGACY 0x184c2102u
#define BUILD_LZ4_FRAME 0x184d2204u
#define BUILD_LZ4_UNCOMPRESSED 0x80000000u

//      A decimal or 0x hexadecimal number of up to 64 bits, into out. False
//      when the text is not one, or does not fit.
static bool build_spec_number(string_address text, positive length, p64 address_to out)
{
        positive at = 0;
        p64 radix = 10;

        if (length > 2 && text[0] == '0' && text[1] == 'x')
        {
                radix = 16;
                at = 2;
        }
        return build_digits(text + at, length - at, radix, (p64)-1, out);
}

//      A version for os=, as A, A.B or A.B.C with each number under 128, packed
//      as mkbootimg packs it: 7 bits each, the first highest.
static bool build_spec_os(string_address text, positive length, p32 address_to out)
{
        p32 field[3] = {0, 0, 0};
        positive part = 0, digits = 0;

        for (positive at = 0; at < length; at++)
        {
                p8 c = (p8)text[at];

                if (c == '.')
                {
                        if (!digits || part == 2)
                                return false;
                        part++;
                        digits = 0;
                        continue;
                }
                if (c < '0' || c > '9' || digits == 3)
                        return false;
                field[part] = field[part] * 10 + (p32)(c - '0');
                if (field[part] > 127)
                        return false;
                digits++;
        }
        if (!digits)
                return false;
        *out = field[0] << 14 | field[1] << 7 | field[2];
        return true;
}

//      A patch level for patch=, as YYYY-MM or YYYY-MM-DD from 2000 to 2127 and
//      months 1 to 12, packed as mkbootimg packs it: the year less 2000 over
//      the month, 4 bits. The day is not kept, as mkbootimg does not keep it.
static bool build_spec_patch(string_address text, positive length, p32 address_to out)
{
        positive year, month;

        if ((length != 7 && length != 10) || text[4] != '-' || (length == 10 && text[7] != '-'))
                return false;
        for (positive at = 0; at < length; at++)
                if (at != 4 && at != 7 && (text[at] < '0' || text[at] > '9'))
                        return false;
        year = (positive)((text[0] - '0') * 1000 + (text[1] - '0') * 100 + (text[2] - '0') * 10 + (text[3] - '0'));
        month = (positive)((text[5] - '0') * 10 + (text[6] - '0'));
        if (year < 2000 || year > 2127 || month < 1 || month > 12)
                return false;
        *out = (p32)((year - 2000) << 4 | month);
        return true;
}

static bool build_spec_word(string_address text, positive length, string_address word);

//      The options after a spec's version: each begins with a '+', and the
//      version and its digit are the spec's first two bytes. The reason one is
//      refused is returned, or null.
static string_address build_spec_options(string_address spec, positive length, build_bootimg_options address_to o)
{
        positive at = 2;

        while (at < length)
        {
                positive start = at + 1, stop = start, n;
                bool address_to flag = null;
                p64 value = 0;

                if (spec[at] != '+')
                        return (string_address)"its options follow the version, each after a '+'";
                while (stop < length && spec[stop] != '+')
                        stop++;
                n = stop - start;
                if (!n)
                        return (string_address)"it has an empty option";
                if (build_spec_word(spec + start, n, (string_address)"append"))
                        flag = &o->append;
                else if (build_spec_word(spec + start, n, (string_address)"mtk"))
                        flag = &o->mtk;
                else if (build_spec_word(spec + start, n, (string_address)"seandroid"))
                        flag = &o->seandroid;
                if (flag)
                {
                        if (*flag)
                                return (string_address)"an option is given twice";
                        *flag = true;
                }
                else if (n >= 5 && !memory_compare(spec + start, "page=", 5))
                {
                        if (o->page_set)
                                return (string_address)"page is given twice";
                        if (!build_spec_number(spec + start + 5, n - 5, address_of value) || !build_page_ok(value))
                                return (string_address)"page is not a number, or not a power of two from 2 KiB to 64 KiB";
                        o->page_set = true;
                        o->page = (positive)value;
                }
                else if (n >= 5 && !memory_compare(spec + start, "base=", 5))
                {
                        if (o->base_set)
                                return (string_address)"base is given twice";
                        if (!build_spec_number(spec + start + 5, n - 5, address_of value) || value > BUILD_BASE_ROOM)
                                return (string_address)"base is not a number, or is past 0xefffffff (the room a 32-bit ramdisk "
                                       "address needs)";
                        o->base_set = true;
                        o->base = value;
                }
                else if (n >= 3 && !memory_compare(spec + start, "os=", 3))
                {
                        p32 packed = 0;

                        if (o->os_set)
                                return (string_address)"os is given twice";
                        if (!build_spec_os(spec + start + 3, n - 3, address_of packed))
                                return (string_address)"os is not A, A.B or A.B.C with each number under 128";
                        o->os_set = true;
                        o->os = packed;
                }
                else if (n >= 6 && !memory_compare(spec + start, "patch=", 6))
                {
                        p32 packed = 0;

                        if (o->patch_set)
                                return (string_address)"patch is given twice";
                        if (!build_spec_patch(spec + start + 6, n - 6, address_of packed))
                                return (string_address)"patch is not YYYY-MM or YYYY-MM-DD, from 2000 to 2127 and months 1 to 12";
                        o->patch_set = true;
                        o->patch = packed;
                }
                else
                        return (string_address)"an option is not append, mtk, seandroid, page=N, base=ADDR, os=A.B.C or patch=YYYY-MM";
                at = stop;
        }
        return null;
}

//      Whether the length bytes at text are the word.
static bool build_spec_word(string_address text, positive length, string_address word)
{
        return length == string_length(word) && !memory_compare(text, word, length);
}

//      A MediaTek header, as mkmtkhdr writes it: the magic, the payload's
//      size, and the name (NUL-padded to 32 bytes), then 0xff to the end of
//      the header's 512 bytes.
static fn build_mtk_header(p8 address_to at, positive payload, string_address name)
{
        memory_fill(at, 0xff, BUILD_MTK_HEADER);
        build_put32(at, BUILD_MTK_MAGIC);
        build_put32(at + 4, (p32)payload);
        memory_fill(at + 8, 0, BUILD_MTK_NAME);
        memory_copy(at + 8, name, string_length(name));
}

//      Where a kernel's gzip member ends. A device tree appended to it (an
//      Image.gz-dtb, from cat) starts where it ends: the first flattened tree
//      whose chain of trees runs to the file's end. Without one, the member
//      runs to the file's end.
static positive build_gzip_end(p8 address_to bytes, positive size)
{
        for (positive at = 18; at + 8 <= size; at++)
        {
                positive pos = at;

                if (network_load_32(bytes + at) != BUILD_FDT_MAGIC)
                        continue;
                while (pos + 8 <= size && network_load_32(bytes + pos) == BUILD_FDT_MAGIC)
                {
                        positive total = network_load_32(bytes + pos + 4);

                        if (total < 40 || total > size - pos)
                                break;
                        pos += total;
                }
                if (pos == size)
                        return at;
        }
        return size;
}

//      Adds the byte count an LZ4 length extension holds to value, and moves
//      at past it. False when the block ends inside the extension.
static bool build_lz4_extend(p8 address_to bytes, positive size, positive address_to at, positive address_to value)
{
        p8 n;

        do
        {
                if (*at >= size)
                        return false;
                n = bytes[*at];
                (*at)++;
                *value += n;
        } while (n == 255);
        return true;
}

//      The bytes one LZ4 block unpacks to, counted from its sequences without
//      copying them. False when the sequences do not reach the block's end
//      exactly, or a match has offset 0.
static bool build_lz4_block(p8 address_to bytes, positive size, positive address_to total)
{
        positive at = 0, produced = 0;

        while (at < size)
        {
                positive literals = bytes[at] >> 4, match = bytes[at] & 15;

                at++;
                if (literals == 15 && !build_lz4_extend(bytes, size, address_of at, address_of literals))
                        return false;
                if (size - at < literals)
                        return false;
                at += literals;
                produced += literals;
                //      The last sequence has literals and no match, and the
                //      block ends with them.
                if (at == size)
                        break;
                if (size - at < 2 || (!bytes[at] && !bytes[at + 1]))
                        return false;
                at += 2;
                if (match == 15 && !build_lz4_extend(bytes, size, address_of at, address_of match))
                        return false;
                produced += match + 4;
        }
        *total = produced;
        return produced > 0;
}

//      The size an LZ4 kernel unpacks to, from its legacy stream (what Linux's
//      Image.lz4 is) or its frame: each block's sequences are counted. False
//      when a block does not parse, or the stream is empty.
static bool build_lz4_unpacked(p8 address_to bytes, positive size, positive address_to out)
{
        positive at, total = 0;
        bool frame;
        p32 flags = 0;

        if (size < 8)
                return false;
        frame = build_le32(bytes) == BUILD_LZ4_FRAME;
        if (frame)
        {
                flags = bytes[4];
                if (flags >> 6 != 1)
                        return false;
                //      The frame header: magic, FLG, BD, then the content size
                //      and dictionary id its flags name, and HC.
                at = 6 + ((flags & 8) ? 8 : 0) + ((flags & 1) ? 4 : 0) + 1;
                if (at > size)
                        return false;
        }
        else
                at = 4;
        for (;;)
        {
                p32 n;
                positive block = 0;

                if (!frame && at == size)
                        break;
                if (size - at < 4)
                        return false;
                n = build_le32(bytes + at);
                at += 4;
                if (frame && n == 0)
                        break;
                if (n & BUILD_LZ4_UNCOMPRESSED)
                {
                        n &= ~BUILD_LZ4_UNCOMPRESSED;
                        if (size - at < n)
                                return false;
                        block = n;
                }
                else
                {
                        if (n == 0 || size - at < n || !build_lz4_block(bytes + at, n, address_of block))
                                return false;
                }
                total += block;
                at += n;
                if (frame && (flags & 16))
                {
                        if (size - at < 4)
                                return false;
                        at += 4;
                }
        }
        *out = total;
        return total > 0;
}

//      Whether a version 0 to 2 id is SHA-256: its bytes past the 20 of SHA-1
//      are not all zero.
static bool build_id_is_sha256(p8 address_to id)
{
        for (positive at = 20; at < 32; at++)
                if (id[at])
                        return true;
        return false;
}

static b32 build_bootimg(string_address out, string_address stock_path, string_address kernel_path,
                         string_address dtb_path, string_address cmdline, string_address ramdisk_path)
{
        build_mapped stock = {null, 0}, kernel = {null, 0}, dtb = {null, 0}, ramdisk = {null, 0};
        build_bootimg_header b;
        build_bootimg_options o;
        string_address reason;
        positive cmdline_length = cmdline ? string_length(cmdline) : 0;
        positive split = cmdline_length;
        bool spec = stock_path[0] == 'v' && stock_path[1] >= '0' && stock_path[1] <= '4' &&
                    (!stock_path[2] || stock_path[2] == '+');

        memory_fill(address_of o, 0, sizeof o);

        //      "v0" to "v4" in place of a stock image: AOSP mkbootimg's
        //      offsets from a base of zero, which is where Qualcomm's
        //      bootloaders put them, and a page of 4096.
        if (spec)
        {
                memory_fill(address_of b, 0, sizeof b);
                b.version = (p32)(stock_path[1] - '0');
                b.page = 4096;
                reason = build_spec_options(stock_path, string_length(stock_path), address_of o);
                if (reason)
                        return build_die(build_join((string_address)"bootimg: the spec ", stock_path, " is not usable: ", reason, null));
                if (b.version >= 3 && o.base_set)
                        return build_die((string_address)"bootimg: a version 3 or 4 image has no load addresses (vendor_boot holds "
                                         "them), so base= is for version 0 to 2");
                if (b.version >= 3 && o.page_set && o.page != 4096)
                        return build_die((string_address)"bootimg: a version 3 or 4 image's page is 4096, as mkbootimg hardcodes it");
                if (o.page_set)
                        b.page = (p32)o.page;
                b.os_version = (o.os << 11) | o.patch;
                b.kernel_addr = (p32)(o.base + 0x00008000);
                b.ramdisk_addr = (p32)(o.base + 0x01000000);
                b.second_addr = (p32)(o.base + 0x00f00000);
                b.tags_addr = (p32)(o.base + 0x00000100);
                b.dtb_addr = o.base + 0x01f00000;
        }
        else
        {
                if (!build_map_file(stock_path, address_of stock))
                        return build_die(build_join((string_address)"bootimg: cannot read the stock image ", stock_path,
                                                    " (it is neither an Android boot image nor vN, 0 to 4)", null));
                reason = build_bootimg_read(address_of stock, address_of b);
                if (reason)
                        return build_die(build_join((string_address)"bootimg: the stock image ", stock_path, " is not usable: ",
                                                    reason, null));
        }
        if (cmdline_length > (b.version >= 3 ? 1535u : 1534u))
                return build_die((string_address)"bootimg: the command line is longer than the header holds (1534 bytes in a "
                                 "version 0 to 2 header, 1535 in a version 3 or 4 header)");
        //      A version 0 to 2 header holds 511 bytes of command line and its
        //      NUL in cmdline, and the rest, from byte 511 on, in extra_cmdline:
        //      AOSP mkbootimg.py's split (parse_cmdline), cut at byte 511 whether
        //      or not a space is there. Read back as one, the two are the line.
        //      A version 3 or 4 header holds the whole line in cmdline.
        if (b.version < 3 && cmdline_length > 511)
                split = 511;
        positive args_extra = b.version < 3 ? cmdline_length - split : 0;

        if (!build_map_file(kernel_path, address_of kernel))
                return build_die(build_join((string_address)"bootimg: cannot read the kernel ", kernel_path, null));
        if (ramdisk_path && ramdisk_path[0] && !build_map_file(ramdisk_path, address_of ramdisk))
                return build_die(build_join((string_address)"bootimg: cannot read the ramdisk ", ramdisk_path, null));
        if (dtb_path && dtb_path[0] && !build_map_file(dtb_path, address_of dtb))
                return build_die(build_join((string_address)"bootimg: cannot read the device tree ", dtb_path, null));

        //      A QCDT table (its magic) is a version 0 image's device tree, which
        //      goes where the second stage is, after the ramdisk, and not
        //      appended to the kernel.
        bool qcdt = dtb.size >= 4 && !memory_compare(dtb.bytes, "QCDT", 4);
        //      The device tree goes at the end of the kernel with +append, and
        //      by default in a version 0 or 1 image, which has no section for
        //      it. A version 2 image without +append has it in its section; a
        //      version 3 or 4 image has none (its device tree is in vendor_boot).
        bool appended = dtb.size && !qcdt && (o.append || b.version < 2);
        positive kernel_bytes = kernel.size + (appended ? dtb.size : 0);
        //      The sections as the file holds them. A MediaTek header is in
        //      front of the kernel's bytes and of the ramdisk's, and its 512
        //      bytes are in the section's size.
        positive kernel_section = kernel_bytes + (o.mtk ? BUILD_MTK_HEADER : 0);
        positive ramdisk_section = ramdisk.size ? ramdisk.size + (o.mtk ? BUILD_MTK_HEADER : 0) : 0;
        positive dtb_bytes = (qcdt || (b.version == 2 && !appended)) ? dtb.size : 0;

        if (qcdt && b.version)
                return build_die((string_address)"bootimg: a QCDT table goes in a version 0 image, whose second stage it takes; a "
                                 "version 1 or 2 image takes a device tree, and a version 3 or 4 one a vendor_boot");
        if (o.append && !dtb.size)
                return build_die((string_address)"bootimg: +append puts the device tree at the end of the kernel, and there is none");
        if (o.append && qcdt)
                return build_die((string_address)"bootimg: +append does not take a QCDT table, which is a version 0 image's second stage");
        if (b.version == 2 && !dtb.size)
                return build_die((string_address)"bootimg: a version 2 image has its device tree in a section of its own, and none was "
                                 "given; give the dtb, or +append it to the kernel");
        if (b.version >= 3 && dtb.size && !appended)
                return build_die((string_address)"bootimg: a version 3 or 4 image has no device tree section: its device tree is in "
                                 "vendor_boot (vendorbootimg), or +append puts it at the end of the kernel");
        if (kernel_section > 0xffffffff || ramdisk_section > 0xffffffff || dtb_bytes > 0xffffffff)
                return build_die((string_address)"bootimg: a section is larger than a header's 32-bit size field holds");

        //      The kernel's footprint in memory is what it unpacks to: a gzip's
        //      last four bytes, or the file's own size when it is not
        //      compressed. The spec's addresses hold a kernel of up to 15 MiB,
        //      and ours is many times that (the root is inside it), so a device
        //      tree or ramdisk loaded where it lands is overwritten before the
        //      kernel reads it. The footprint is taken with a quarter more for
        //      what the kernel clears after itself, in whole 16 MiB steps. A
        //      gzip trailer that gives less than the file is not one gzip
        //      stream whose size is known, so it is refused.
        //      Three kinds are read: gzip (the trailer's size, from the gzip
        //      member's end, which an appended device tree moves), LZ4 (its
        //      blocks are counted), and an arm64 Image, whose header gives the
        //      image_size that counts the bss the kernel clears. Anything else
        //      is taken as its file size.
        bool gzip = kernel.size > 18 && kernel.bytes[0] == 0x1f && kernel.bytes[1] == 0x8b && kernel.bytes[2] == 8;
        bool lz4 = kernel.size >= 4 && (build_le32(kernel.bytes) == BUILD_LZ4_LEGACY ||
                                        build_le32(kernel.bytes) == BUILD_LZ4_FRAME);
        positive unpacked = kernel.size;

        if (gzip)
        {
                positive member = build_gzip_end(kernel.bytes, kernel.size);

                unpacked = build_le32(kernel.bytes + member - 4);
                if (unpacked < member)
                        return build_die((string_address)"bootimg: the kernel's gzip trailer gives a size smaller than its gzip stream, "
                                         "so it is not one gzip stream and where it unpacks is not known");
        }
        else if (lz4 && !build_lz4_unpacked(kernel.bytes, kernel.size, address_of unpacked))
                return build_die((string_address)"bootimg: the kernel is LZ4 but its blocks do not parse as one LZ4 stream, so where "
                                 "it unpacks is not known; give the kernel as gzip or raw");
        else if (kernel.size >= 64 && !memory_compare(kernel.bytes + 56, "ARM\x64", 4))
        {
                p64 image_size = build_le64(kernel.bytes + 16);

                if (image_size > unpacked)
                        unpacked = image_size > 0xffffffffu ? 0xffffffffu : (positive)image_size;
        }
        p64 top = b.kernel_addr + (p64)unpacked * 5 / 4;
        top = (top + 0xffffff) & ~(p64)0xffffff;
        if (top + 0x1000000 > 0xffffffff)
                return build_die((string_address)"bootimg: the kernel unpacks past what a header address can name");
        if (spec)
        {
                if (top > b.ramdisk_addr || top > b.dtb_addr)
                {
                        b.dtb_addr = top;
                        b.ramdisk_addr = (p32)(top + 0x1000000);
                }
        }
        else if ((b.version < 3 && ramdisk.size && top > b.ramdisk_addr) ||
                 (b.version == 2 && dtb_bytes && top > b.dtb_addr))
                return build_die((string_address)"bootimg: the kernel unpacks over the stock image's ramdisk or device tree "
                                 "address; a vN in place of the stock image places them past it");

        positive page = b.page;
        //      Header, kernel, ramdisk, then (v2, or a QCDT table) the device
        //      tree, each from a page of its own; second and recovery_dtbo are
        //      empty.
        positive ramdisk_at = page + build_pages(kernel_section, page);
        positive dtb_at = ramdisk_at + build_pages(ramdisk_section, page);
        positive total = dtb_at + build_pages(dtb_bytes, page);
        //      The SEANDROIDENFORCE trailer follows the last section's padding,
        //      where echo >> would put it.
        positive trailer = o.seandroid ? BUILD_SEANDROID_BYTES : 0;
        build_mapped image = {null, total + trailer};
        p8 address_to h = build_anon(total + trailer);

        if (!h)
                return build_die((string_address)"bootimg: no memory for the image");
        image.bytes = h;

        memory_copy(h, BOOTIMG_MAGIC, 8);
        build_put32(h + 8, (p32)kernel_section);
        if (b.version >= 3)
        {
                build_put32(h + 12, (p32)ramdisk_section);
                build_put32(h + 16, b.os_version);
                build_put32(h + 20, b.version == 4 ? 1584 : 1580); // header_size
                build_put32(h + 40, b.version);
                if (cmdline_length)
                        memory_copy(h + 44, cmdline, cmdline_length);
        }
        else
        {
                //      A section that is absent has load address 0, as AOSP
                //      mkbootimg.py writes it: the ramdisk's when there is none,
                //      and always the second stage's, which we never write.
                build_put32(h + 12, b.kernel_addr);
                build_put32(h + 16, (p32)ramdisk_section);
                build_put32(h + 20, ramdisk_section ? b.ramdisk_addr : 0);
                build_put32(h + 28, 0);
                build_put32(h + 32, b.tags_addr);
                build_put32(h + 36, (p32)page);
                //      A QCDT table's size is in this field, where header_version
                //      is in every other image.
                build_put32(h + 40, qcdt ? (p32)dtb_bytes : b.version);
                build_put32(h + 44, b.os_version);
                memory_copy(h + 48, "moonwater", 9);
                if (split)
                        memory_copy(h + 64, cmdline, split);
                if (args_extra)
                        memory_copy(h + 608, cmdline + split, args_extra);
                if (b.version >= 1)
                        build_put32(h + 1644, b.version == 1 ? 1648 : 1660); // header_size
                if (b.version == 2)
                {
                        build_put32(h + 1648, (p32)dtb_bytes);
                        build_put64(h + 1652, dtb_bytes ? b.dtb_addr : 0);
                }
        }
        //      The kernel's bytes come after its MediaTek header, when it has
        //      one, and the appended device tree after the kernel's own.
        positive kernel_at = page + (o.mtk ? BUILD_MTK_HEADER : 0);
        positive ramdisk_data_at = ramdisk_at + (o.mtk ? BUILD_MTK_HEADER : 0);

        memory_copy(h + kernel_at, kernel.bytes, kernel.size);
        if (appended)
                memory_copy(h + kernel_at + kernel.size, dtb.bytes, dtb.size);
        if (o.mtk)
                build_mtk_header(h + page, kernel_bytes, (string_address)"KERNEL");
        if (ramdisk.size)
        {
                if (o.mtk)
                        build_mtk_header(h + ramdisk_at, ramdisk.size, (string_address)"ROOTFS");
                memory_copy(h + ramdisk_data_at, ramdisk.bytes, ramdisk.size);
        }
        if (dtb_bytes)
                memory_copy(h + dtb_at, dtb.bytes, dtb.size);
        if (o.seandroid)
                memory_copy(h + total, BUILD_SEANDROID, BUILD_SEANDROID_BYTES);
        if (b.version < 3)
        {
                digest_state sha;

                bool wide = build_id_is_sha256(b.id);

                digest_open(address_of sha, wide ? DIGEST_SHA256 : DIGEST_SHA1, wide ? 32 : 20);
                build_id_section(address_of sha, h + page, kernel_section);
                build_id_section(address_of sha, h + ramdisk_at, ramdisk_section);
                build_id_section(address_of sha, null, 0);
                //      mkbootimg hashes every section the version has, an
                //      absent one as its size 0: recovery_dtbo from v1 on (we
                //      write none), the dtb from v2 on. A QCDT table takes the
                //      dt's place, which osm0sis's mkbootimg hashes after the
                //      second stage.
                if (qcdt)
                        build_id_section(address_of sha, h + dtb_at, dtb_bytes);
                else
                {
                        if (b.version >= 1)
                                build_id_section(address_of sha, null, 0);
                        if (b.version >= 2)
                                build_id_section(address_of sha, h + dtb_at, dtb_bytes);
                }
                digest_close(address_of sha, h + 576);
        }
        //      The image is written beside its name and renamed over it once
        //      whole, so a write that fails leaves no half image under the
        //      name that phone.sh looks for, only a .part beside it.
        string_address part = build_join(out, ".part", null);
        bool written = build_write_file(part, (string_address)h, total + trailer);
        bipolar renamed = written ? (bipolar)system_rename_at(AT_FDCWD, part, AT_FDCWD, out, 0) : -1;
        build_unmap(address_of image);
        build_unmap(address_of kernel);
        build_unmap(address_of ramdisk);
        build_unmap(address_of dtb);
        build_unmap(address_of stock);
        if (renamed < 0)
                return build_die(build_join((string_address)"bootimg: cannot write ", out, null));
        if (split < cmdline_length)
                string_format(log, (string_address)"bootimg: command line of %p bytes: %p in cmdline, %p in extra_cmdline\n",
                              (positive)cmdline_length, split, args_extra);
        string_format(log, (string_address)"bootimg: %s, header %p, page %p, %p bytes%s\n", out, (positive)b.version, page,
                      total + trailer, b.version >= 3 ? " (the device tree goes in vendor_boot)"
                                     : qcdt ? " (the device tree is a QCDT table)" : "");
        log_flush();
        return 0;
}

/*      vendor_boot, which a version 3 or 4 phone takes its device tree and its
        vendor ramdisk from, and which vendorbootimg writes (AOSP's
        vendor_boot_img_hdr_v3 and _v4 in bootimg.h). The header is 2112 bytes,
        or 2128 in version 4, and each field sits at its offset from the start:
        magic 0, header_version 8, page_size 12, kernel_addr 16, ramdisk_addr
        20, vendor_ramdisk_size 24, cmdline 28 (2048 bytes), tags_addr 2076,
        name 2080 (16 bytes), header_size 2096, dtb_size 2100, dtb_addr 2104
        (8 bytes). Version 4 adds vendor_ramdisk_table_size 2112,
        vendor_ramdisk_table_entry_num 2116, vendor_ramdisk_table_entry_size
        2120 and bootconfig_size 2124. Every section starts on a page boundary,
        and the header takes the pages it fills: the vendor ramdisk, the device
        tree, then in version 4 the table and the bootconfig. A table entry is
        108 bytes: ramdisk_size, ramdisk_offset, ramdisk_type, ramdisk_name (32
        bytes) and board_id (16 words). */
#define BUILD_VENDOR_ARGS 2048
#define BUILD_VENDOR_HEADER_V3 2112
#define BUILD_VENDOR_HEADER_V4 2128
#define BUILD_VENDOR_NAME 32
#define BUILD_VENDOR_ENTRY 108
#define BUILD_VENDOR_TYPE_PLATFORM 1

//      The load addresses vendorbootimg gives, the spec's at base zero that
//      build_bootimg gives a version 0 image: the kernel at 0x8000, the
//      ramdisk at 16 MiB, the tags at 0x100 and the device tree at 31 MiB.
#define BUILD_VENDOR_KERNEL 0x00008000
#define BUILD_VENDOR_RAMDISK 0x01000000
#define BUILD_VENDOR_TAGS 0x00000100
#define BUILD_VENDOR_DTB 0x01f00000

typedef struct build_vendor_header
{
        p32 version, page, kernel_addr, ramdisk_addr, ramdisk_size, tags_addr, header_size, dtb_size;
        p32 table_size, table_entries, entry_size, bootconfig_size;
        p64 dtb_addr;
        p8 cmdline[BUILD_VENDOR_ARGS + 1], name[16 + 1];
} build_vendor_header;

//      Reads a vendor_boot header. The reason it refuses an image is returned,
//      and null is returned for one it reads.
static string_address build_vendor_read(build_mapped address_to image, build_vendor_header address_to out)
{
        p8 address_to h = image->bytes;

        memory_fill(out, 0, sizeof *out);
        if (image->size < BUILD_VENDOR_HEADER_V3)
                return (string_address)"it is shorter than a vendor_boot header";
        if (memory_compare(h, BUILD_VENDOR_MAGIC, 8))
                return (string_address)"it has no VNDRBOOT magic at its start";
        out->version = build_le32(h + 8);
        if (out->version != 3 && out->version != 4)
                return (string_address)"its header version is not 3 or 4";
        if (out->version == 4 && image->size < BUILD_VENDOR_HEADER_V4)
                return (string_address)"it is shorter than a version 4 vendor_boot header";
        out->page = build_le32(h + 12);
        if (!build_page_ok(out->page))
                return (string_address)"its page size is not a power of two from 2 KiB to 64 KiB";
        out->kernel_addr = build_le32(h + 16);
        out->ramdisk_addr = build_le32(h + 20);
        out->ramdisk_size = build_le32(h + 24);
        memory_copy(out->cmdline, h + 28, BUILD_VENDOR_ARGS);
        out->tags_addr = build_le32(h + 2076);
        memory_copy(out->name, h + 2080, 16);
        out->header_size = build_le32(h + 2096);
        out->dtb_size = build_le32(h + 2100);
        out->dtb_addr = build_le64(h + 2104);
        if (out->version == 4)
        {
                out->table_size = build_le32(h + 2112);
                out->table_entries = build_le32(h + 2116);
                out->entry_size = build_le32(h + 2120);
                out->bootconfig_size = build_le32(h + 2124);
        }
        return null;
}

//      How far into the image the sections reach. Each starts on a page
//      boundary after the one before, and the last one is not padded.
static positive build_vendor_reach(build_vendor_header address_to b)
{
        positive page = b->page;
        positive reach = b->version == 4 ? BUILD_VENDOR_HEADER_V4 : BUILD_VENDOR_HEADER_V3;
        positive at = build_pages(reach, page);

        reach = build_extend(reach, at, b->ramdisk_size);
        at += build_pages(b->ramdisk_size, page);
        reach = build_extend(reach, at, b->dtb_size);
        at += build_pages(b->dtb_size, page);
        reach = build_extend(reach, at, b->table_size);
        at += build_pages(b->table_size, page);
        return build_extend(reach, at, b->bootconfig_size);
}

static b32 build_vendor_info(string_address path, build_mapped address_to image)
{
        build_vendor_header b;
        string_address reason = build_vendor_read(image, address_of b);
        p8 hex[4][19];
        positive reach;

        if (reason)
        {
                string_format(log_error, (string_address)"bootimg-info: %s is not a vendor_boot image: %s\n", path, reason);
                build_unmap(image);
                return 1;
        }
        reach = build_vendor_reach(address_of b);
        if (reach > image->size)
        {
                string_format(log_error, (string_address)"bootimg-info: %s is truncated: its sections reach %p bytes and the file has %p\n",
                              path, reach, image->size);
                build_unmap(image);
                return 1;
        }
        string_format(log, (string_address)"header_version %p\npage_size %p\nkernel_addr %s\nramdisk_addr %s\n"
                      "vendor_ramdisk_size %p\ntags_addr %s\nname %s\nheader_size %p\ndtb_size %p\ndtb_addr %s\n",
                      (positive)b.version, (positive)b.page, build_hex_number(b.kernel_addr, 8, hex[0]),
                      build_hex_number(b.ramdisk_addr, 8, hex[1]), (positive)b.ramdisk_size,
                      build_hex_number(b.tags_addr, 8, hex[2]), (string_address)b.name, (positive)b.header_size,
                      (positive)b.dtb_size, build_hex_number(b.dtb_addr, b.dtb_addr >> 32 ? 16 : 8, hex[3]));
        string_format(log, (string_address)"cmdline %s\n", (string_address)b.cmdline);
        if (b.version == 4)
        {
                positive table_at = build_pages(BUILD_VENDOR_HEADER_V4, b.page) + build_pages(b.ramdisk_size, b.page) +
                                    build_pages(b.dtb_size, b.page);

                string_format(log, (string_address)"vendor_ramdisk_table_size %p\nvendor_ramdisk_table_entry_num %p\n"
                              "vendor_ramdisk_table_entry_size %p\nbootconfig_size %p\n",
                              (positive)b.table_size, (positive)b.table_entries, (positive)b.entry_size,
                              (positive)b.bootconfig_size);
                //      Each entry is listed when the table holds whole entries
                //      of at least the 44 bytes that reach the name.
                for (positive i = 0; i < b.table_entries && b.entry_size >= 44 &&
                                      (positive)b.table_entries * b.entry_size <= b.table_size; i++)
                {
                        p8 address_to e = image->bytes + table_at + i * b.entry_size;
                        p8 name[BUILD_VENDOR_NAME + 1];

                        memory_copy(name, e + 12, BUILD_VENDOR_NAME);
                        name[BUILD_VENDOR_NAME] = 0;
                        string_format(log, (string_address)"vendor_ramdisk %p: name %s, type %p, size %p, offset %p\n", i,
                                      (string_address)name, (positive)build_le32(e + 8), (positive)build_le32(e),
                                      (positive)build_le32(e + 4));
                }
        }
        log_flush();
        build_unmap(image);
        return 0;
}

//      Writes a vendor_boot image: the header, the vendor ramdisk, the device
//      tree and, in version 4, the table. A version 3 image needs its vendor
//      ramdisk; a version 4 one takes it as the table's single entry, of the
//      platform type with an empty name, as mkbootimg writes it. The page is
//      4096, the size a boot image of version 3 or 4 has.
static b32 build_vendorbootimg(string_address out, string_address header, string_address dtb_path,
                               string_address cmdline, string_address ramdisk_path)
{
        build_mapped dtb = {null, 0}, ramdisk = {null, 0}, image;
        positive cmdline_length = cmdline ? string_length(cmdline) : 0;
        positive page = 4096, header_size, ramdisk_at, dtb_at, table_at, table_size, entries, total;
        bool v4;
        p8 address_to h;
        string_address part;
        bool written;
        bipolar renamed;

        if (header[0] != 'v' || (header[1] != '3' && header[1] != '4') || header[2])
                return build_die(build_join((string_address)"vendorbootimg: the header version is v3 or v4, not ", header, null));
        v4 = header[1] == '4';
        header_size = v4 ? BUILD_VENDOR_HEADER_V4 : BUILD_VENDOR_HEADER_V3;
        if (cmdline_length >= BUILD_VENDOR_ARGS)
                return build_die((string_address)"vendorbootimg: the command line is longer than the 2048 bytes of vendor_cmdline "
                                 "holds, with its NUL");
        if (!build_map_file(dtb_path, address_of dtb))
                return build_die(build_join((string_address)"vendorbootimg: cannot read the device tree ", dtb_path, null));
        if (dtb.size < 4 || network_load_32(dtb.bytes) != 0xd00dfeedu)
                return build_die(build_join((string_address)"vendorbootimg: ", dtb_path, " is not a device tree (no flattened "
                                            "device tree magic)", null));
        if (ramdisk_path && ramdisk_path[0] && !build_map_file(ramdisk_path, address_of ramdisk))
                return build_die(build_join((string_address)"vendorbootimg: cannot read the vendor ramdisk ", ramdisk_path, null));
        if (!v4 && !ramdisk.size)
                return build_die((string_address)"vendorbootimg: a version 3 vendor_boot takes a vendor ramdisk; give one, or write "
                                 "version 4");
        if (ramdisk.size > 0xffffffff || dtb.size > 0xffffffff)
                return build_die((string_address)"vendorbootimg: a section is larger than a header's 32-bit size field holds");

        entries = v4 && ramdisk.size ? 1 : 0;
        table_size = entries * BUILD_VENDOR_ENTRY;
        ramdisk_at = build_pages(header_size, page);
        dtb_at = ramdisk_at + build_pages(ramdisk.size, page);
        table_at = dtb_at + build_pages(dtb.size, page);
        total = table_at + build_pages(table_size, page);

        h = build_anon(total);
        if (!h)
                return build_die((string_address)"vendorbootimg: no memory for the image");
        image.bytes = h;
        image.size = total;
        memory_copy(h, BUILD_VENDOR_MAGIC, 8);
        build_put32(h + 8, v4 ? 4 : 3);
        build_put32(h + 12, (p32)page);
        build_put32(h + 16, BUILD_VENDOR_KERNEL);
        build_put32(h + 20, BUILD_VENDOR_RAMDISK);
        build_put32(h + 24, (p32)ramdisk.size);
        if (cmdline_length)
                memory_copy(h + 28, cmdline, cmdline_length);
        build_put32(h + 2076, BUILD_VENDOR_TAGS);
        memory_copy(h + 2080, "moonwater", 9);
        build_put32(h + 2096, header_size);
        build_put32(h + 2100, (p32)dtb.size);
        build_put64(h + 2104, BUILD_VENDOR_DTB);
        if (v4)
        {
                build_put32(h + 2112, (p32)table_size);
                build_put32(h + 2116, (p32)entries);
                build_put32(h + 2120, BUILD_VENDOR_ENTRY);
                //      The bootconfig size stays 0: there is no bootconfig section.
        }
        if (ramdisk.size)
                memory_copy(h + ramdisk_at, ramdisk.bytes, ramdisk.size);
        memory_copy(h + dtb_at, dtb.bytes, dtb.size);
        if (entries)
        {
                p8 address_to e = h + table_at;

                //      The entry's size, its offset in the section (the start),
                //      its type. The name and the board_id stay empty.
                build_put32(e, (p32)ramdisk.size);
                build_put32(e + 4, 0);
                build_put32(e + 8, BUILD_VENDOR_TYPE_PLATFORM);
        }
        //      Written beside the name and renamed over it once whole, as
        //      build_bootimg does.
        part = build_join(out, ".part", null);
        written = build_write_file(part, (string_address)h, total);
        renamed = written ? (bipolar)system_rename_at(AT_FDCWD, part, AT_FDCWD, out, 0) : -1;
        //      The sizes are kept for the log: unmapping a file clears its size.
        positive dtb_size = dtb.size, ramdisk_size = ramdisk.size;

        build_unmap(address_of image);
        build_unmap(address_of dtb);
        build_unmap(address_of ramdisk);
        if (renamed < 0)
                return build_die(build_join((string_address)"vendorbootimg: cannot write ", out, null));
        string_format(log, (string_address)"vendorbootimg: %s, header v%p, page %p, %p bytes: device tree %p bytes, vendor ramdisk %p "
                      "bytes, table %p bytes\n", out, (positive)(v4 ? 4 : 3), page, total, dtb_size, ramdisk_size,
                      table_size);
        log_flush();
        return 0;
}

/*      A Qualcomm device table (QCDT) in dtbtool's format, which dtbtool writes
        as version 3 whatever its trees hold. It is "QCDT", the version and the
        number of entries, 12 bytes; then a 40-byte entry for each device tree
        entry: chipset, platform, subtype and soc revision, the four pmic ids,
        the offset of the device tree from the magic and its size; then a zero
        word, the table padded to a page, and the device trees, each from a page
        boundary. Entries that share a device tree share its offset.

        The entries come from the device trees' properties. qcom,msm-id is
        chipset and revision pairs, qcom,board-id is platform and subtype
        pairs, and qcom,pmic-id is sets of four; a tree with qcom,board-id
        gives every msm-id pair with every board-id pair and every pmic set (the
        zero set when it has none). A tree with qcom,msm-id triplets and no
        board-id gives chipset, platform and revision of each triplet, with
        subtype zero, which is how dtbtool's version 1 reads them.

        The table is sorted by chipset, platform, subtype and revision. Entries
        that tie on those keep the order dtbtool gives them: within a tree its
        lists put the first item first and the rest last to first, and the
        trees are taken in the order they are named on the command line (where
        dtbtool reads a directory in whatever order readdir returns). Entries
        from different trees that tie on all four keys and on the pmic ids are
        refused. */
#define BUILD_QCDT_MAGIC "QCDT"
#define BUILD_QCDT_VERSION 3
#define BUILD_QCDT_PAGE 2048
#define BUILD_QCDT_ENTRY 40
#define BUILD_QCDT_MSM "qcom,msm-id"
#define BUILD_QCDT_BOARD "qcom,board-id"
#define BUILD_QCDT_PMIC "qcom,pmic-id"

typedef struct build_fdt_cells
{
        positive count[3];
        p32 address_to cells[3];
} build_fdt_cells;

typedef struct build_qcdt_entry
{
        p32 chipset, platform, subtype, revision, pmic[4];
        positive file;
} build_qcdt_entry;

typedef struct build_qcdt_file
{
        string_address path;
        build_mapped image;
        build_fdt_cells cells;
        positive entries, offset, size;
        bool placed;
} build_qcdt_file;

//      Which of the three properties a name is: 0 for qcom,msm-id, 1 for
//      qcom,board-id, 2 for qcom,pmic-id, and -1 for any other.
static b32 build_qcdt_kind(p8 address_to name, positive length)
{
        if (length == sizeof BUILD_QCDT_MSM - 1 && !memory_compare(name, BUILD_QCDT_MSM, length))
                return 0;
        if (length == sizeof BUILD_QCDT_BOARD - 1 && !memory_compare(name, BUILD_QCDT_BOARD, length))
                return 1;
        if (length == sizeof BUILD_QCDT_PMIC - 1 && !memory_compare(name, BUILD_QCDT_PMIC, length))
                return 2;
        return -1;
}

/*      Walks a flattened device tree (a dtb) and finds the cells of the three
        properties, at any node. With fill false it only counts them, so the
        caller can allocate; with fill true it stores them, the counts having
        been cleared. The reason the file is not a tree is returned, or null. */
static string_address build_fdt_walk(p8 address_to dtb, positive size, bool fill, build_fdt_cells address_to got)
{
        positive total, structure, structure_size, strings, strings_size, at, stop;

        if (size < 40 || network_load_32(dtb) != BUILD_FDT_MAGIC)
                return (string_address)"it has no flattened device tree magic";
        total = network_load_32(dtb + 4);
        structure = network_load_32(dtb + 8);
        strings = network_load_32(dtb + 12);
        strings_size = network_load_32(dtb + 32);
        structure_size = network_load_32(dtb + 36);
        if (total > size || structure > total || structure_size > total - structure || strings > total ||
            strings_size > total - strings)
                return (string_address)"its blocks are outside the file";
        at = structure;
        stop = structure + structure_size;
        while (at + 4 <= stop)
        {
                p32 token = network_load_32(dtb + at);

                at += 4;
                if (token == 1)
                {
                        //      FDT_BEGIN_NODE: the name, NUL-ended, then padded to 4.
                        while (at < stop && dtb[at])
                                at++;
                        if (at >= stop)
                                return (string_address)"a node name runs past the structure block";
                        at = (at + 4) & ~(positive)3;
                }
                else if (token == 2 || token == 4)
                        continue;
                else if (token == 3)
                {
                        //      FDT_PROP: the value's length, the name's offset in the
                        //      strings block, then the value, padded to 4.
                        positive length, name_at, name_length = 0;
                        b32 kind;

                        if (at + 8 > stop)
                                return (string_address)"a property header runs past the structure block";
                        length = network_load_32(dtb + at);
                        name_at = network_load_32(dtb + at + 4);
                        at += 8;
                        if (length > stop - at)
                                return (string_address)"a property's value runs past the structure block";
                        if (name_at >= strings_size)
                                return (string_address)"a property name is outside the strings block";
                        while (name_at + name_length < strings_size && dtb[strings + name_at + name_length])
                                name_length++;
                        if (name_at + name_length >= strings_size)
                                return (string_address)"a property name runs past the strings block";
                        kind = build_qcdt_kind(dtb + strings + name_at, name_length);
                        if (kind >= 0)
                        {
                                positive cells = length / 4;

                                if (length % 4)
                                        return (string_address)"a device tree property is not whole cells";
                                for (positive i = 0; fill && i < cells; i++)
                                        got->cells[kind][got->count[kind] + i] = network_load_32(dtb + at + 4 * i);
                                got->count[kind] += cells;
                        }
                        at = (at + length + 3) & ~(positive)3;
                }
                else if (token == 9)
                        break;
                else
                        return (string_address)"its structure block has a token that is not one";
        }
        return null;
}

//      The order of the table: chipset, platform, subtype, then revision. Entries
//      that tie on all four keep the order they came in.
static bool build_qcdt_before(build_qcdt_entry address_to a, build_qcdt_entry address_to b)
{
        if (a->chipset != b->chipset)
                return a->chipset < b->chipset;
        if (a->platform != b->platform)
                return a->platform < b->platform;
        if (a->subtype != b->subtype)
                return a->subtype < b->subtype;
        return a->revision < b->revision;
}

static bool build_qcdt_tied(build_qcdt_entry address_to a, build_qcdt_entry address_to b)
{
        return a->chipset == b->chipset && a->platform == b->platform && a->subtype == b->subtype &&
               a->revision == b->revision;
}

static bool build_qcdt_same(build_qcdt_entry address_to a, build_qcdt_entry address_to b)
{
        return build_qcdt_tied(a, b) && a->pmic[0] == b->pmic[0] && a->pmic[1] == b->pmic[1] &&
               a->pmic[2] == b->pmic[2] && a->pmic[3] == b->pmic[3];
}

static fn build_qcdt_sort(build_qcdt_entry address_to e, positive count)
{
        for (positive i = 1; i < count; i++)
        {
                build_qcdt_entry held = e[i];
                positive j = i;

                while (j > 0 && build_qcdt_before(&held, &e[j - 1]))
                {
                        e[j] = e[j - 1];
                        j--;
                }
                e[j] = held;
        }
}

//      The index of the t-th item of a list of n items as dtbtool builds it,
//      putting each new item just after the first: the first item, then the
//      last, the one before it, and so on down to the second.
static positive build_qcdt_listed(positive t, positive n)
{
        return t ? n - t : 0;
}

static fn build_qcdt_reverse(build_qcdt_entry address_to e, positive count)
{
        for (positive i = 0, j = count; i + 1 < j; i++, j--)
        {
                build_qcdt_entry held = e[i];

                e[i] = e[j - 1];
                e[j - 1] = held;
        }
}

//      How many entries a device tree gives, or the reason it gives none.
static string_address build_qcdt_shape(build_qcdt_file address_to f)
{
        positive msm = f->cells.count[0], board = f->cells.count[1], pmic = f->cells.count[2];

        if (!board)
        {
                if (pmic)
                        return (string_address)"it has qcom,pmic-id but no qcom,board-id";
                if (!msm)
                        return (string_address)"it has no qcom,msm-id";
                if (msm % 3)
                        return (string_address)"its qcom,msm-id is not chipset, platform and revision triplets";
                f->entries = msm / 3;
                return null;
        }
        if (!msm)
                return (string_address)"it has qcom,board-id but no qcom,msm-id";
        if (msm % 2)
                return (string_address)"its qcom,msm-id is not chipset and revision pairs";
        if (board % 2)
                return (string_address)"its qcom,board-id is not platform and subtype pairs";
        if (pmic % 4)
                return (string_address)"its qcom,pmic-id is not sets of four ids";
        f->entries = msm / 2 * (board / 2) * (pmic ? pmic / 4 : 1);
        return null;
}

static b32 build_qcdt(string_address out, string_address address_to paths, positive count)
{
        build_qcdt_file address_to files = (build_qcdt_file address_to)build_anon(count * sizeof(build_qcdt_file));
        build_qcdt_entry address_to entries;
        build_mapped entry_table = {null, 0}, table = {null, 0};
        positive total_entries = 0, kept = 0, n = 0, header, expected, total;
        string_address part;
        bool written;
        bipolar renamed;

        if (!files)
                return build_die((string_address)"qcdt: no memory for the device trees");
        for (positive d = 0; d < count; d++)
        {
                build_qcdt_file address_to f = &files[d];
                string_address reason;

                f->path = paths[d];
                if (!build_map_file(f->path, address_of f->image))
                        return build_die(build_join((string_address)"qcdt: cannot read the device tree ", f->path, null));
                reason = build_fdt_walk(f->image.bytes, f->image.size, false, address_of f->cells);
                if (reason)
                        return build_die(build_join((string_address)"qcdt: ", f->path, " is not a device tree: ", reason, null));
                //      The first walk counted the cells; the second fills arrays
                //      of exactly that size.
                for (b32 k = 0; k < 3; k++)
                {
                        f->cells.cells[k] = (p32 address_to)build_anon(f->cells.count[k] * sizeof(p32));
                        if (f->cells.count[k] && !f->cells.cells[k])
                                return build_die((string_address)"qcdt: no memory for a device tree's properties");
                        f->cells.count[k] = 0;
                }
                build_fdt_walk(f->image.bytes, f->image.size, true, address_of f->cells);
                reason = build_qcdt_shape(f);
                if (reason)
                        return build_die(build_join((string_address)"qcdt: ", f->path, " ", reason, null));
                total_entries += f->entries;
                //      dtbtool's size: the file rounded up to the next page, and
                //      a whole page more when it already ends on one.
                f->size = f->image.size + (BUILD_QCDT_PAGE - f->image.size % BUILD_QCDT_PAGE);
        }

        entries = (build_qcdt_entry address_to)build_anon(total_entries * sizeof(build_qcdt_entry));
        if (!entries)
                return build_die((string_address)"qcdt: no memory for the entries");
        entry_table.bytes = (p8 address_to)entries;
        entry_table.size = total_entries * sizeof(build_qcdt_entry);
        for (positive d = 0; d < count; d++)
        {
                build_qcdt_file address_to f = &files[d];
                positive msm = f->cells.count[0], board = f->cells.count[1], pmic = f->cells.count[2];
                positive sets = pmic ? pmic / 4 : 1, first = n;

                if (!board)
                {
                        for (positive i = 0; i < msm / 3; i++, n++)
                        {
                                p32 address_to c = f->cells.cells[0] + 3 * i;

                                entries[n].chipset = c[0];
                                entries[n].platform = c[1];
                                entries[n].revision = c[2];
                                entries[n].file = d;
                        }
                }
                else
                {
                        //      dtbtool builds each list by putting every item after its
                        //      first, so its entries come out in the order the lists
                        //      give (build_qcdt_listed), and that is the order they
                        //      are offered to the table.
                        for (positive ti = 0; ti < msm / 2; ti++)
                                for (positive tj = 0; tj < board / 2; tj++)
                                        for (positive tk = 0; tk < sets; tk++, n++)
                                        {
                                                positive i = build_qcdt_listed(ti, msm / 2), j = build_qcdt_listed(tj, board / 2),
                                                         k = build_qcdt_listed(tk, sets);
                                                build_qcdt_entry address_to e = &entries[n];

                                                e->chipset = f->cells.cells[0][2 * i];
                                                e->revision = f->cells.cells[0][2 * i + 1];
                                                e->platform = f->cells.cells[1][2 * j];
                                                e->subtype = f->cells.cells[1][2 * j + 1];
                                                for (positive q = 0; pmic && q < 4; q++)
                                                        e->pmic[q] = f->cells.cells[2][4 * k + q];
                                                e->file = d;
                                        }
                        //      The first entry is offered first, then the rest last to
                        //      first, as dtbtool offers its list: that fixes the order
                        //      of entries that tie on chipset, platform, subtype and
                        //      revision.
                        build_qcdt_reverse(entries + first + 1, f->entries - 1);
                }
        }

        //      Sorted, and an entry that repeats one from the same tree is
        //      dropped; one that repeats another tree's is refused, since
        //      which tree it should be is not known.
        build_qcdt_sort(entries, total_entries);
        for (positive i = 0; i < total_entries; i++)
        {
                build_qcdt_entry address_to e = &entries[i];
                bool duplicate = false;

                for (positive j = kept; j > 0 && build_qcdt_tied(&entries[j - 1], e); j--)
                        if (build_qcdt_same(&entries[j - 1], e))
                        {
                                if (entries[j - 1].file != e->file)
                                        return build_die(build_join((string_address)"qcdt: ", files[e->file].path, " and ",
                                                                    files[entries[j - 1].file].path,
                                                                    " give the same chipset, platform, subtype, "
                                                                    "revision and pmic ids", null));
                                duplicate = true;
                                break;
                        }
                if (!duplicate)
                        entries[kept++] = *e;
        }

        //      Each device tree follows the table at a page boundary. dtbtool's
        //      table padding is the page's rest, a whole page when the table
        //      already ends on one, and the offsets follow that.
        header = 12 + BUILD_QCDT_ENTRY * kept + 4;
        expected = header + (BUILD_QCDT_PAGE - header % BUILD_QCDT_PAGE);
        for (positive i = 0; i < kept; i++)
        {
                build_qcdt_file address_to f = &files[entries[i].file];

                if (!f->placed)
                {
                        f->placed = true;
                        f->offset = expected;
                        expected += f->size;
                }
        }
        total = expected;
        if (total > 0xffffffff)
                return build_die((string_address)"qcdt: the table is larger than its 32-bit offsets hold");

        table.bytes = build_anon(total);
        table.size = total;
        if (!table.bytes)
                return build_die((string_address)"qcdt: no memory for the table");
        memory_copy(table.bytes, BUILD_QCDT_MAGIC, 4);
        build_put32(table.bytes + 4, BUILD_QCDT_VERSION);
        build_put32(table.bytes + 8, (p32)kept);
        for (positive i = 0; i < kept; i++)
        {
                build_qcdt_entry address_to e = &entries[i];
                build_qcdt_file address_to f = &files[e->file];
                p8 address_to at = table.bytes + 12 + BUILD_QCDT_ENTRY * i;

                build_put32(at, e->chipset);
                build_put32(at + 4, e->platform);
                build_put32(at + 8, e->subtype);
                build_put32(at + 12, e->revision);
                for (positive q = 0; q < 4; q++)
                        build_put32(at + 16 + 4 * q, e->pmic[q]);
                build_put32(at + 32, (p32)f->offset);
                build_put32(at + 36, (p32)f->size);
        }
        for (positive d = 0; d < count; d++)
                memory_copy(table.bytes + files[d].offset, files[d].image.bytes, files[d].image.size);

        part = build_join(out, ".part", null);
        written = build_write_file(part, (string_address)table.bytes, total);
        renamed = written ? (bipolar)system_rename_at(AT_FDCWD, part, AT_FDCWD, out, 0) : -1;
        if (renamed < 0)
                return build_die(build_join((string_address)"qcdt: cannot write ", out, null));
        string_format(log, (string_address)"qcdt: %s, version %p, %p entries from %p device trees, %p bytes\n", out,
                      (positive)BUILD_QCDT_VERSION, kept, count, total);
        for (positive i = 0; i < kept; i++)
        {
                build_qcdt_entry address_to e = &entries[i];

                string_format(log, (string_address)"qcdt: chipset %p, platform %p, subtype %p, revision %p, pmic %p %p %p %p: %s\n",
                              (positive)e->chipset, (positive)e->platform, (positive)e->subtype,
                              (positive)e->revision, (positive)e->pmic[0], (positive)e->pmic[1],
                              (positive)e->pmic[2], (positive)e->pmic[3], files[e->file].path);
        }
        log_flush();
        build_unmap(address_of table);
        build_unmap(address_of entry_table);
        for (positive d = 0; d < count; d++)
                build_unmap(address_of files[d].image);
        return 0;
}
