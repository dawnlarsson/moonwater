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
        it is empty and the root is the kernel's built-in initramfs. The id
        field (a digest
        mkbootimg fills) is zero: an unlocked bootloader does not check it.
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
                return false;
        into->bytes = (p8 address_to)mapped;
        return true;
}

static p32 build_le32(p8 address_to at) { return (p32)at[0] | (p32)at[1] << 8 | (p32)at[2] << 16 | (p32)at[3] << 24; }
static fn build_put32(p8 address_to at, p32 value)
{
        at[0] = (p8)value; at[1] = (p8)(value >> 8); at[2] = (p8)(value >> 16); at[3] = (p8)(value >> 24);
}
static fn build_put64(p8 address_to at, p64 value)
{
        build_put32(at, (p32)value);
        build_put32(at + 4, (p32)(value >> 32));
}

static string_address build_hex32(p32 value, p8 address_to room)
{
        room[0] = '0'; room[1] = 'x';
        for (positive at = 0; at < 8; at++)
                room[2 + at] = "0123456789abcdef"[(value >> (28 - 4 * at)) & 15];
        room[10] = 0;
        return (string_address)room;
}

/*      What a stock image says. Offsets are the header's, from AOSP's
        bootimg.h: v0 to v2 share the first 1632 bytes, v3 and v4 another. */
typedef struct build_bootimg
{
        p32 version, page, kernel_size, ramdisk_size, second_size, os_version;
        p32 kernel_addr, ramdisk_addr, second_addr, tags_addr;
        p32 dtb_size;
        p64 dtb_addr;
        p8 cmdline[1536 + 1];
} build_bootimg_header;

static bool build_bootimg_read(build_mapped address_to image, build_bootimg_header address_to out)
{
        p8 address_to h = image->bytes;

        memory_fill(out, 0, sizeof *out);
        if (image->size < 1660 || memory_compare(h, BOOTIMG_MAGIC, 8))
                return false;
        out->kernel_size = build_le32(h + 8);
        //      Every version keeps header_version at 40, and only v3 and v4
        //      have 3 or 4 there; past the kernel size the two layouts part.
        if (build_le32(h + 40) >= 3 && build_le32(h + 40) <= 4)
        {
                out->version = build_le32(h + 40);
                out->ramdisk_size = build_le32(h + 12);
                out->os_version = build_le32(h + 16);
                out->page = 4096;
                memory_copy(out->cmdline, h + 44, 1536);
                return true;
        }
        out->ramdisk_size = build_le32(h + 16);
        out->kernel_addr = build_le32(h + 12);
        out->ramdisk_addr = build_le32(h + 20);
        out->second_size = build_le32(h + 24);
        out->second_addr = build_le32(h + 28);
        out->tags_addr = build_le32(h + 32);
        out->page = build_le32(h + 36);
        out->version = build_le32(h + 40);
        out->os_version = build_le32(h + 44);
        memory_copy(out->cmdline, h + 64, 512);
        if (out->version >= 2)
        {
                out->dtb_size = build_le32(h + 1648);
                out->dtb_addr = build_le32(h + 1652) | (p64)build_le32(h + 1656) << 32;
        }
        if (out->version > 2 || out->page < 2048 || out->page > 65536 || (out->page & (out->page - 1)))
                return false;
        return true;
}

static b32 build_bootimg_info(string_address path)
{
        build_mapped image;
        build_bootimg_header b;
        p8 hex[4][11];

        if (!build_map_file(path, address_of image) || !build_bootimg_read(address_of image, address_of b))
        {
                string_format(log_error, "bootimg-info: %s is not an Android boot image\n", path);
                return 1;
        }
        string_format(log, "header_version %p\npage_size %p\nkernel_size %p\nramdisk_size %p\nsecond_size %p\ndtb_size %p\n",
                      (positive)b.version, (positive)b.page, (positive)b.kernel_size, (positive)b.ramdisk_size,
                      (positive)b.second_size, (positive)b.dtb_size);
        string_format(log, "kernel_addr %s\nramdisk_addr %s\nsecond_addr %s\ntags_addr %s\n",
                      build_hex32(b.kernel_addr, hex[0]), build_hex32(b.ramdisk_addr, hex[1]),
                      build_hex32(b.second_addr, hex[2]), build_hex32(b.tags_addr, hex[3]));
        string_format(log, "os_version %p.%p.%p patch %p-%p\ncmdline %s\n",
                      (positive)(b.os_version >> 25), (positive)((b.os_version >> 18) & 127),
                      (positive)((b.os_version >> 11) & 127), (positive)(2000 + ((b.os_version >> 4) & 127)),
                      (positive)(b.os_version & 15), (string_address)b.cmdline);
        log_flush();
        return 0;
}

static positive build_pages(positive bytes, positive page) { return (bytes + page - 1) / page * page; }

static b32 build_bootimg(string_address out, string_address stock_path, string_address kernel_path,
                         string_address dtb_path, string_address cmdline, string_address ramdisk_path)
{
        build_mapped stock, kernel, dtb = {null, 0}, ramdisk = {null, 0};
        build_bootimg_header b;

        //      "v0" to "v4" in place of a stock image: AOSP mkbootimg's
        //      offsets from a base of zero, which is where Qualcomm's
        //      bootloaders put them, and a page of 4096.
        if (stock_path[0] == 'v' && stock_path[1] >= '0' && stock_path[1] <= '4' && !stock_path[2])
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
        else if (!build_map_file(stock_path, address_of stock) || !build_bootimg_read(address_of stock, address_of b))
                return build_die("bootimg: the stock image is not an Android boot image");
        if (!build_map_file(kernel_path, address_of kernel))
                return build_die("bootimg: cannot read the kernel");
        //      The spec addresses hold a kernel of up to 15 MiB, and ours
        //      unpacks to many times that (the root is inside it): a device
        //      tree or ramdisk loaded where the unpacked kernel lands is
        //      overwritten before the kernel reads it. Past the kernel's
        //      unpacked size (a gzip's last four bytes), with a quarter more
        //      for what it clears after itself, in whole 16 MiB steps.
        if (stock_path[0] == 'v' && kernel.size > 18 && kernel.bytes[0] == 0x1f && kernel.bytes[1] == 0x8b)
        {
                p64 top = b.kernel_addr + (p64)build_le32(kernel.bytes + kernel.size - 4) * 5 / 4;
                top = (top + 0xffffff) & ~(p64)0xffffff;
                if (top > b.dtb_addr)
                {
                        b.dtb_addr = top;
                        b.ramdisk_addr = (p32)(top + 0x1000000);
                }
        }
        if (ramdisk_path && ramdisk_path[0] && !build_map_file(ramdisk_path, address_of ramdisk))
                return build_die("bootimg: cannot read the ramdisk");
        if (dtb_path && dtb_path[0] && !build_map_file(dtb_path, address_of dtb))
                return build_die("bootimg: cannot read the device tree");
        if (cmdline && string_length(cmdline) > (b.version >= 3 ? 1535u : 511u))
                return build_die("bootimg: the command line is longer than the header holds");

        positive page = b.page;
        bool appended = b.version < 2 && dtb.size;
        positive kernel_bytes = kernel.size + (appended ? dtb.size : 0);
        positive dtb_bytes = b.version == 2 ? dtb.size : 0;
        //      Header, kernel, ramdisk, then (v2) the device tree, each from a
        //      page of its own; second and recovery_dtbo are empty.
        positive ramdisk_at = page + build_pages(kernel_bytes, page);
        positive dtb_at = ramdisk_at + build_pages(ramdisk.size, page);
        positive total = dtb_at + (b.version == 2 ? build_pages(dtb_bytes, page) : 0);
        bipolar mapped = (bipolar)system_call_6(syscall(mmap), 0, total, FILE_PROTECT_READ | FILE_PROTECT_WRITE,
                                                FILE_MAP_PRIVATE | FILE_MAP_ANONYMOUS, (positive)-1, 0);

        if (mapped < 0 && mapped > -4096)
                return build_die("bootimg: no memory for the image");
        p8 address_to h = (p8 address_to)mapped;

        memory_copy(h, BOOTIMG_MAGIC, 8);
        build_put32(h + 8, (p32)kernel_bytes);
        if (b.version >= 3)
        {
                build_put32(h + 12, (p32)ramdisk.size);       // ramdisk_size
                build_put32(h + 16, b.os_version);
                build_put32(h + 20, b.version == 4 ? 1584 : 1580); // header_size
                build_put32(h + 40, b.version);
                if (cmdline)
                        memory_copy(h + 44, cmdline, string_length(cmdline));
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
                if (cmdline)
                        memory_copy(h + 64, cmdline, string_length(cmdline));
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
        if (dtb_bytes)
                memory_copy(h + dtb_at, dtb.bytes, dtb.size);
        if (ramdisk.size)
                memory_copy(h + ramdisk_at, ramdisk.bytes, ramdisk.size);
        if (!build_write_file(out, (string_address)h, total))
                return build_die("bootimg: cannot write the image");
        string_format(log, "bootimg: %s, header %p, page %p, %p bytes%s\n", out, (positive)b.version, page, total,
                      b.version >= 3 ? " (the device tree goes in vendor_boot)" : "");
        log_flush();
        return 0;
}
