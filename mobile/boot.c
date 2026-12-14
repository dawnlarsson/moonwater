/*
        Android boot images, the one thing a phone's bootloader boots.
        (mobile/boot.c: src/build/build.c includes it, so it is ./build's.)

            build bootimg-info <boot.img>
            build bootimg <out> <stock boot.img | v0-v4> <kernel> [dtb] [cmdline] [ramdisk]

        A phone's bootloader takes a partition of a header and pages after it,
        and the header says where each part goes in memory. Which of five
        headers (versions 0 to 4), the page size, the load addresses and the
        os_version a bootloader accepts differ by phone, and the stock image
        on the phone already has them right: so the packer reads the stock
        image and writes ours with its numbers. Versions 0 and 1 carry the
        device tree appended to the kernel, which is where the bootloaders of
        that age look for it; version 2 has a section for it; 3 and 4 keep it
        in vendor_boot, so it is not written here. The ramdisk is the root,
        a compressed cpio, for a bootloader that will not load a kernel with
        the root built in (Qualcomm's stop near 85 MB unpacked); without one
        it is empty and the root is the kernel's built-in initramfs.

        The id of a version 0 to 2 header is the SHA-1 mkbootimg puts there:
        the kernel, the ramdisk and the second stage, each followed by its
        size, and the device tree with its size when there is one. Versions
        3 and 4 have no id. A command line longer than the 512 bytes of
        cmdline continues in extra_cmdline, as the version 0 to 2 header
        defines it.
*/
#define BOOTIMG_MAGIC "ANDROID!"

static bool build_write_file(string_address path, string_address data, positive length);

typedef struct build_mapped
{
        p8 address_to bytes;
        positive size;
} build_mapped;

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

static p32 build_le32(p8 address_to at) { return (p32)at[0] | (p32)at[1] << 8 | (p32)at[2] << 16 | (p32)at[3] << 24; }
static p64 build_le64(p8 address_to at) { return build_le32(at) | (p64)build_le32(at + 4) << 32; }
static fn build_put32(p8 address_to at, p32 value)
{
        at[0] = (p8)value; at[1] = (p8)(value >> 8); at[2] = (p8)(value >> 16); at[3] = (p8)(value >> 24);
}
static fn build_put64(p8 address_to at, p64 value)
{
        build_put32(at, (p32)value);
        build_put32(at + 4, (p32)(value >> 32));
}

//      A value as 0x and that many hexadecimal digits, into room (19 bytes
//      at most).
static string_address build_bootimg_hex(p64 value, positive digits, p8 address_to room)
{
        room[0] = '0'; room[1] = 'x';
        for (positive at = 0; at < digits; at++)
                room[2 + at] = "0123456789abcdef"[(value >> (4 * (digits - 1 - at))) & 15];
        room[2 + digits] = 0;
        return (string_address)room;
}

/*      What a stock image says. Offsets are the header's, from AOSP's
        bootimg.h: v0 to v2 share the first 1632 bytes, v3 and v4 another. */
typedef struct build_bootimg
{
        p32 version, page, kernel_size, ramdisk_size, second_size, os_version;
        p32 kernel_addr, ramdisk_addr, second_addr, tags_addr;
        p32 header_size, recovery_dtbo_size, dtb_size, signature_size;
        p64 recovery_dtbo_offset, dtb_addr;
        p8 name[16 + 1], id[32], cmdline[1536 + 1], extra_cmdline[1024 + 1];
} build_bootimg_header;

/*      Reads a header. The reason it refuses an image is returned, and null
        is returned for one it reads. */
static string_address build_bootimg_read(build_mapped address_to image, build_bootimg_header address_to out)
{
        p8 address_to h = image->bytes;
        p32 version;

        memory_fill(out, 0, sizeof *out);
        //      A header fills a page of at least 2 KiB, so an image shorter
        //      than the largest version 0 to 2 header cannot be one, and every
        //      field read below is inside the file.
        if (image->size < 1660)
                return "it is shorter than an Android header";
        if (memory_compare(h, BOOTIMG_MAGIC, 8))
                return "it has no ANDROID! magic at its start";
        //      Every version keeps header_version at 40, and only v3 and v4
        //      have 3 or 4 there; past the kernel size the two layouts part.
        version = build_le32(h + 40);
        out->version = version;
        out->kernel_size = build_le32(h + 8);
        if (version == 3 || version == 4)
        {
                out->ramdisk_size = build_le32(h + 12);
                out->os_version = build_le32(h + 16);
                out->header_size = build_le32(h + 20);
                out->page = 4096;
                if (version == 4)
                        out->signature_size = build_le32(h + 1580);
                memory_copy(out->cmdline, h + 44, 1536);
                return null;
        }
        if (version > 2)
                return "its header version is not one of 0 to 4";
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
        if (out->page < 2048 || out->page > 65536 || (out->page & (out->page - 1)))
                return "its page size is not a power of two from 2 KiB to 64 KiB";
        return null;
}

static positive build_pages(positive bytes, positive page) { return (bytes + page - 1) / page * page; }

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
                string_format(log_error, "bootimg-info: %s cannot be read, or is empty\n", path);
                return 1;
        }
        reason = build_bootimg_read(address_of image, address_of b);
        if (reason)
        {
                string_format(log_error, "bootimg-info: %s is not an Android boot image: %s\n", path, reason);
                build_unmap(address_of image);
                return 1;
        }
        string_format(log, "header_version %p\npage_size %p\nkernel_size %p\nramdisk_size %p\n",
                      (positive)b.version, (positive)b.page, (positive)b.kernel_size, (positive)b.ramdisk_size);
        if (b.version < 3)
        {
                string_format(log, "second_size %p\nkernel_addr %s\nramdisk_addr %s\nsecond_addr %s\ntags_addr %s\n",
                              (positive)b.second_size, build_bootimg_hex(b.kernel_addr, 8, hex[0]),
                              build_bootimg_hex(b.ramdisk_addr, 8, hex[1]), build_bootimg_hex(b.second_addr, 8, hex[2]),
                              build_bootimg_hex(b.tags_addr, 8, hex[3]));
                string_format(log, "name %s\n", (string_address)b.name);
        }
        if (b.version >= 1)
                string_format(log, "recovery_dtbo_size %p\nrecovery_dtbo_offset %p\n", (positive)b.recovery_dtbo_size,
                              (positive)b.recovery_dtbo_offset);
        if (b.version == 2)
                string_format(log, "dtb_size %p\ndtb_addr %s\n", (positive)b.dtb_size,
                              build_bootimg_hex(b.dtb_addr, b.dtb_addr >> 32 ? 16 : 8, hex[4]));
        if (b.version >= 1)
                string_format(log, "header_size %p\n", (positive)b.header_size);
        if (b.version == 4)
                string_format(log, "signature_size %p\n", (positive)b.signature_size);
        if (b.os_version)
                string_format(log, "os_version %p.%p.%p patch %p-%s%p\n", (positive)(b.os_version >> 25),
                              (positive)((b.os_version >> 18) & 127), (positive)((b.os_version >> 11) & 127),
                              (positive)(2000 + ((b.os_version >> 4) & 127)), (b.os_version & 15) < 10 ? "0" : "",
                              (positive)(b.os_version & 15));
        else
                string_format(log, "os_version none\n");
        if (b.version < 3)
        {
                for (positive at = 0; at < 32; at++)
                {
                        id[2 * at] = "0123456789abcdef"[b.id[at] >> 4];
                        id[2 * at + 1] = "0123456789abcdef"[b.id[at] & 15];
                }
                id[64] = 0;
                string_format(log, "id %s\n", (string_address)id);
        }
        string_format(log, "cmdline %s%s\n", (string_address)b.cmdline, (string_address)b.extra_cmdline);
        log_flush();
        if (build_bootimg_reach(address_of b) > image.size)
        {
                string_format(log_error, "bootimg-info: %s is truncated: its sections reach %p bytes and the file has %p\n",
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

static b32 build_bootimg(string_address out, string_address stock_path, string_address kernel_path,
                         string_address dtb_path, string_address cmdline, string_address ramdisk_path)
{
        build_mapped stock = {null, 0}, kernel = {null, 0}, dtb = {null, 0}, ramdisk = {null, 0};
        build_bootimg_header b;
        string_address reason;
        positive cmdline_length = cmdline ? string_length(cmdline) : 0;
        positive split = cmdline_length;
        bool spec = stock_path[0] == 'v' && stock_path[1] >= '0' && stock_path[1] <= '4' && !stock_path[2];

        //      "v0" to "v4" in place of a stock image: AOSP mkbootimg's
        //      offsets from a base of zero, which is where Qualcomm's
        //      bootloaders put them, and a page of 4096.
        if (spec)
        {
                memory_fill(address_of b, 0, sizeof b);
                b.version = (p32)(stock_path[1] - '0');
                b.page = 4096;
                b.kernel_addr = 0x00008000;
                b.ramdisk_addr = 0x01000000;
                b.second_addr = 0x00f00000;
                b.tags_addr = 0x00000100;
                b.dtb_addr = 0x01f00000;
        }
        else
        {
                if (!build_map_file(stock_path, address_of stock))
                        return build_die(build_join("bootimg: cannot read the stock image ", stock_path,
                                                    " (it is neither an Android boot image nor vN, 0 to 4)", null));
                reason = build_bootimg_read(address_of stock, address_of b);
                if (reason)
                        return build_die(build_join("bootimg: the stock image ", stock_path, " is not usable: ",
                                                    reason, null));
        }
        if (cmdline_length > (b.version >= 3 ? 1535u : 1534u))
                return build_die("bootimg: the command line is longer than the header holds (1534 bytes in a "
                                 "version 0 to 2 header, 1535 in a version 3 or 4 header)");
        //      A version 0 to 2 header holds 511 bytes of command line in
        //      cmdline (and its NUL) and up to 1023 more in extra_cmdline. The
        //      line past byte 511 goes to extra_cmdline, cut at the last space
        //      that keeps the rest within 1023 bytes, so no word is split across
        //      the two; with no such space the cut is at byte 511. Read back as
        //      one, the two are the line.
        if (b.version < 3 && cmdline_length > 511)
        {
                positive lowest = cmdline_length > 1023 ? cmdline_length - 1023 : 1;

                split = 511;
                while (split >= lowest && cmdline[split] != ' ')
                        split--;
                if (split < lowest)
                        split = 511;
        }
        positive args_extra = cmdline_length - split;

        if (!build_map_file(kernel_path, address_of kernel))
                return build_die(build_join("bootimg: cannot read the kernel ", kernel_path, null));
        if (ramdisk_path && ramdisk_path[0] && !build_map_file(ramdisk_path, address_of ramdisk))
                return build_die(build_join("bootimg: cannot read the ramdisk ", ramdisk_path, null));
        if (dtb_path && dtb_path[0] && !build_map_file(dtb_path, address_of dtb))
                return build_die(build_join("bootimg: cannot read the device tree ", dtb_path, null));

        bool appended = b.version < 2 && dtb.size;
        positive kernel_bytes = kernel.size + (appended ? dtb.size : 0);
        positive dtb_bytes = b.version == 2 ? dtb.size : 0;
        if (kernel_bytes > 0xffffffff || ramdisk.size > 0xffffffff || dtb_bytes > 0xffffffff)
                return build_die("bootimg: a section is larger than a header's 32-bit size field holds");

        //      The kernel's footprint in memory is what it unpacks to: a gzip's
        //      last four bytes, or the file's own size when it is not
        //      compressed. The spec's addresses hold a kernel of up to 15 MiB,
        //      and ours is many times that (the root is inside it), so a device
        //      tree or ramdisk loaded where it lands is overwritten before the
        //      kernel reads it. The footprint is taken with a quarter more for
        //      what the kernel clears after itself, in whole 16 MiB steps. A
        //      gzip trailer that gives less than the file is not one gzip
        //      stream whose size is known, so it is refused.
        bool gzip = kernel.size > 18 && kernel.bytes[0] == 0x1f && kernel.bytes[1] == 0x8b && kernel.bytes[2] == 8;
        positive unpacked = kernel.size;

        if (gzip)
        {
                unpacked = build_le32(kernel.bytes + kernel.size - 4);
                if (unpacked < kernel.size)
                        return build_die("bootimg: the kernel's gzip trailer gives a size smaller than the file, "
                                         "so it is not one gzip stream and where it unpacks is not known");
        }
        p64 top = b.kernel_addr + (p64)unpacked * 5 / 4;
        top = (top + 0xffffff) & ~(p64)0xffffff;
        if (top + 0x1000000 > 0xffffffff)
                return build_die("bootimg: the kernel unpacks past what a header address can name");
        if (spec)
        {
                if (top > b.ramdisk_addr || top > b.dtb_addr)
                {
                        b.dtb_addr = top;
                        b.ramdisk_addr = (p32)(top + 0x1000000);
                }
        }
        else if ((b.version < 3 && ramdisk.size && top > b.ramdisk_addr) ||
                 (b.version == 2 && dtb.size && top > b.dtb_addr))
                return build_die("bootimg: the kernel unpacks over the stock image's ramdisk or device tree "
                                 "address; a vN in place of the stock image places them past it");

        positive page = b.page;
        //      Header, kernel, ramdisk, then (v2) the device tree, each from a
        //      page of its own; second and recovery_dtbo are empty.
        positive ramdisk_at = page + build_pages(kernel_bytes, page);
        positive dtb_at = ramdisk_at + build_pages(ramdisk.size, page);
        positive total = dtb_at + build_pages(dtb_bytes, page);
        bipolar mapped = (bipolar)system_call_6(syscall(mmap), 0, total, FILE_PROTECT_READ | FILE_PROTECT_WRITE,
                                                FILE_MAP_PRIVATE | FILE_MAP_ANONYMOUS, (positive)-1, 0);
        build_mapped image = {null, total};

        if (mapped < 0 && mapped > -4096)
                return build_die("bootimg: no memory for the image");
        p8 address_to h = (p8 address_to)mapped;
        image.bytes = h;

        memory_copy(h, BOOTIMG_MAGIC, 8);
        build_put32(h + 8, (p32)kernel_bytes);
        if (b.version >= 3)
        {
                build_put32(h + 12, (p32)ramdisk.size);
                build_put32(h + 16, b.os_version);
                build_put32(h + 20, b.version == 4 ? 1584 : 1580); // header_size
                build_put32(h + 40, b.version);
                if (cmdline_length)
                        memory_copy(h + 44, cmdline, cmdline_length);
        }
        else
        {
                build_put32(h + 12, b.kernel_addr);
                build_put32(h + 16, (p32)ramdisk.size);
                build_put32(h + 20, b.ramdisk_addr);
                build_put32(h + 28, b.second_addr);
                build_put32(h + 32, b.tags_addr);
                build_put32(h + 36, (p32)page);
                build_put32(h + 40, b.version);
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
                        build_put64(h + 1652, b.dtb_addr);
                }
        }
        memory_copy(h + page, kernel.bytes, kernel.size);
        if (appended)
                memory_copy(h + page + kernel.size, dtb.bytes, dtb.size);
        if (ramdisk.size)
                memory_copy(h + ramdisk_at, ramdisk.bytes, ramdisk.size);
        if (dtb_bytes)
                memory_copy(h + dtb_at, dtb.bytes, dtb.size);
        if (b.version < 3)
        {
                digest_state sha;

                digest_open(address_of sha, DIGEST_SHA1, 20);
                build_id_section(address_of sha, h + page, kernel_bytes);
                build_id_section(address_of sha, h + ramdisk_at, ramdisk.size);
                build_id_section(address_of sha, null, 0);
                //      mkbootimg hashes every section the version has, an
                //      absent one as its size 0: recovery_dtbo from v1 on (we
                //      write none), the dtb from v2 on.
                if (b.version >= 1)
                        build_id_section(address_of sha, null, 0);
                if (b.version >= 2)
                        build_id_section(address_of sha, h + dtb_at, dtb_bytes);
                digest_close(address_of sha, h + 576);
        }
        //      The image is written beside its name and renamed over it once
        //      whole, so a write that fails leaves no half image under the
        //      name that phone.sh looks for, only a .part beside it.
        string_address part = build_join(out, ".part", null);
        bool written = build_write_file(part, (string_address)h, total);
        bipolar renamed = written ? (bipolar)system_rename_at(AT_FDCWD, part, AT_FDCWD, out, 0) : -1;
        build_unmap(address_of image);
        build_unmap(address_of kernel);
        build_unmap(address_of ramdisk);
        build_unmap(address_of dtb);
        build_unmap(address_of stock);
        if (renamed < 0)
                return build_die(build_join("bootimg: cannot write ", out, null));
        if (split < cmdline_length)
                string_format(log, "bootimg: command line of %p bytes: %p in cmdline, %p in extra_cmdline\n",
                              (positive)cmdline_length, split, args_extra);
        string_format(log, "bootimg: %s, header %p, page %p, %p bytes%s\n", out, (positive)b.version, page, total,
                      b.version >= 3 ? " (the device tree goes in vendor_boot)" : "");
        log_flush();
        return 0;
}
