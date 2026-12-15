/*
        A phone's userdata partition as a Moonwater install.
        (mobile/disk.c: src/build/build.c includes it, so it is ./build's.)

            build phonedisk <out> <bytes> <sector> <efi image> [device tree]

        A phone booted through a chain loader (U-Boot) is a disk inside its
        userdata partition: U-Boot maps userdata as a block device of its
        own and boots \EFI\BOOT\BOOTAA64.EFI from the system partition it
        finds there, as any EFI machine boots a disk. So the disk is the one
        moonwater install writes on a PC, by the same code: a GPT with
        moonwater-boot (FAT32) and moonwater-data (ext4), placed by
        host_install_place and written by host_install_lay, then
        moonwater-logs after the data partition (phonedisk_logs_place), the
        size of the userdata partition (bytes) in its blocks (sector: 4096 on
        UFS). The sector is the device's own logical block size: U-Boot maps
        userdata in those blocks, and its FAT driver refuses a volume whose
        sector size is not its device's. The image goes onto the FAT32 as
        \EFI\BOOT\BOOTAA64.EFI, laid out here, since nothing is mounted to
        build it. The phone's device tree,
        when given, goes beside it as \EFI\BOOT\DEVICE.DTB, and the kernel's
        stub loads it (dtb= in the mobile profile's command line): U-Boot
        otherwise hands the kernel its own built-in tree, which is not the
        tree this kernel was built with, and the kernel stops before its
        first line.

        The disk is as large as userdata (a hundred gigabytes and more) and
        almost all of it is never written, so it is built as a sparse file
        and sent as an Android sparse image (out): the bytes written go as
        they are, a run of zero blocks as a fill, and what was never written
        as don't-care, which the bootloader skips. What goes over USB is the
        image and the filesystems' metadata.
*/

#define PHONEDISK_BLOCK 4096u

//      The largest sector the disk can have. U-Boot's FAT driver takes a
//      sector of 512 to 4096 bytes, and the install's GPT layout
//      (storage_gpt_span) has no larger one. A sector divides the sparse
//      block, so the disk's length in sectors is whole.
#define PHONEDISK_SECTOR_MOST 4096u

/* The sparse format counts blocks in 32 bits: 16 TiB less a block is the most. */
#define PHONEDISK_MOST_BYTES ((p64)0xffffffffu * PHONEDISK_BLOCK)

//      A whole transfer. pwrite and pread may move fewer bytes than asked
//      (Linux moves at most 2 GiB less a page in one call), so what is left
//      is asked for again. The count moved comes back: the length when all of
//      it went, a short count at an end of file, or a negative errno.
static bipolar phonedisk_transfer(bool writing, bipolar handle, address_any bytes, positive length, p64 offset)
{
        p8 address_to at = bytes;
        positive done = 0;

        while (done < length)
        {
                bipolar moved = writing
                                    ? (bipolar)system_call_4(syscall(pwrite64), (positive)handle, (positive)(at + done),
                                                             length - done, (positive)(offset + done))
                                    : (bipolar)system_call_4(syscall(pread64), (positive)handle, (positive)(at + done),
                                                             length - done, (positive)(offset + done));

                if (moved <= 0)
                        return moved < 0 ? moved : (bipolar)done;
                done += (positive)moved;
        }
        return (bipolar)done;
}

static bipolar phonedisk_pwrite(bipolar handle, address_any bytes, positive length, p64 offset)
{
        return phonedisk_transfer(true, handle, bytes, length, offset);
}

static bipolar phonedisk_pread(bipolar handle, address_any bytes, positive length, p64 offset)
{
        return phonedisk_transfer(false, handle, bytes, length, offset);
}

//      A FAT32 laid down by storage_format_fat32: its numbers, read back
//      from its boot sector, and the next cluster nothing holds.
typedef struct phonedisk_fat
{
        bipolar handle;
        p64 base;              // the partition's first byte on the disk
        p32 sector, per_cluster, reserved, fats, fat_sectors;
        p32 next;              // the next free cluster
        p32 last;              // the last cluster the partition has
        p32 cluster_bytes;
} phonedisk_fat;

static p64 phonedisk_cluster_at(phonedisk_fat address_to fat, p32 cluster)
{
        p64 data = (p64)fat->reserved + (p64)fat->fats * fat->fat_sectors;
        return fat->base + (data + (p64)(cluster - 2) * fat->per_cluster) * fat->sector;
}

static bool phonedisk_fat_link(phonedisk_fat address_to fat, p32 cluster, p32 value)
{
        p8 entry[4];

        build_put32(entry, value);
        for (p32 copy = 0; copy < fat->fats; copy++)
        {
                p64 at = fat->base + ((p64)fat->reserved + (p64)copy * fat->fat_sectors) * fat->sector + (p64)cluster * 4;
                if (phonedisk_pwrite(fat->handle, entry, 4, at) != 4)
                        return false;
        }
        return true;
}

//      Clusters for length bytes, one chain, from the next free one: a
//      fresh FAT32 has nothing past the root, so every file is contiguous.
static p32 phonedisk_fat_take(phonedisk_fat address_to fat, positive length)
{
        p32 count = length ? (p32)((length + fat->cluster_bytes - 1) / fat->cluster_bytes) : 1;
        p32 first = fat->next;

        //      A chain past the partition's last cluster would run into
        //      moonwater-data, so it is refused here whatever the caller asked.
        if ((p64)first + count > (p64)fat->last + 1)
                return 0;
        for (p32 at = 0; at < count; at++)
                if (!phonedisk_fat_link(fat, first + at, at + 1 == count ? 0x0fffffffu : first + at + 1))
                        return 0;
        fat->next += count;
        return first;
}

//      A short (8.3) entry in a directory's one cluster, in the first free
//      slot. name is the eleven bytes of the entry, already upper case.
static bool phonedisk_fat_entry(phonedisk_fat address_to fat, p32 directory, string_address name, p8 attributes,
                                p32 cluster, p32 size)
{
        p8 entry[32];

        for (p32 slot = 0; slot < fat->cluster_bytes / 32; slot++)
        {
                p64 at = phonedisk_cluster_at(fat, directory) + (p64)slot * 32;
                if (phonedisk_pread(fat->handle, entry, 32, at) != 32)
                        return false;
                if (entry[0])
                        continue;
                memory_zero(entry, 32);
                memory_copy(entry, name, 11);
                entry[11] = attributes;
                build_put16(entry + 20, cluster >> 16);
                build_put16(entry + 26, cluster);
                build_put32(entry + 28, size);
                return phonedisk_pwrite(fat->handle, entry, 32, at) == 32;
        }
        return false;
}

//      A long name for the short entry written next in the directory: one
//      VFAT entry, which holds up to thirteen characters, its sum the short
//      name's. The short entry must follow it, so it is written just before.
static bool phonedisk_fat_long(phonedisk_fat address_to fat, p32 directory, string_address name, string_address short_name)
{
        p8 entry[32];
        p8 sum = 0;
        static const p8 places[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
        positive length = string_length(name);

        if (length > 13)
                return false;
        for (positive at = 0; at < 11; at++)
                sum = (p8)(((sum & 1) << 7) + (sum >> 1) + (p8)short_name[at]);
        memory_zero(entry, 32);
        entry[0] = 0x41;   // the last (and only) piece, number 1
        entry[11] = 0x0f;  // a long name's attributes
        entry[13] = sum;
        for (positive at = 0; at < 13; at++)
        {
                p16 c = at < length ? (p16)name[at] : at == length ? 0 : 0xffff;
                build_put16(entry + places[at], c);
        }
        for (p32 slot = 0; slot < fat->cluster_bytes / 32; slot++)
        {
                p8 first;
                p64 at = phonedisk_cluster_at(fat, directory) + (p64)slot * 32;
                if (phonedisk_pread(fat->handle, address_of first, 1, at) != 1)
                        return false;
                if (!first)
                        return phonedisk_pwrite(fat->handle, entry, 32, at) == 32;
        }
        return false;
}

static p32 phonedisk_fat_directory(phonedisk_fat address_to fat, p32 parent, string_address name)
{
        p32 cluster = phonedisk_fat_take(fat, fat->cluster_bytes);
        p8 dots[11];

        if (!cluster)
                return 0;
        memory_fill(dots, ' ', 11);
        dots[0] = '.';
        if (!phonedisk_fat_entry(fat, cluster, (string_address)dots, 0x10, cluster, 0))
                return 0;
        dots[1] = '.';
        //      ".." of a directory in the root names cluster 0.
        if (!phonedisk_fat_entry(fat, cluster, (string_address)dots, 0x10, parent == 2 ? 0 : parent, 0) ||
            !phonedisk_fat_entry(fat, parent, name, 0x10, cluster, 0))
                return 0;
        return cluster;
}

static bool phonedisk_fat_file(phonedisk_fat address_to fat, p32 directory, string_address name, build_mapped address_to file)
{
        p32 cluster;

        //      The size is checked before any cluster is taken for the file: a
        //      file over 4 GiB has no FAT32 size to be written as.
        if (file->size > 0xffffffffu)
                return false;
        //      An empty file has no clusters, and its first cluster is 0.
        if (!file->size)
                return phonedisk_fat_entry(fat, directory, name, 0x20, 0, 0);
        cluster = phonedisk_fat_take(fat, file->size);
        return cluster && phonedisk_pwrite(fat->handle, file->bytes, file->size, phonedisk_cluster_at(fat, cluster)) == (bipolar)file->size &&
               phonedisk_fat_entry(fat, directory, name, 0x20, cluster, (p32)file->size);
}

static bool phonedisk_fat_open(phonedisk_fat address_to fat, bipolar handle, p64 base)
{
        p8 boot[512];

        if (phonedisk_pread(handle, boot, 512, base) != 512 || boot[510] != 0x55 || boot[511] != 0xaa)
                return false;
        fat->handle = handle;
        fat->base = base;
        fat->sector = build_le16(boot + 11);
        fat->per_cluster = boot[13];
        fat->reserved = build_le16(boot + 14);
        fat->fats = boot[16];
        fat->fat_sectors = build_le32(boot + 36);
        fat->cluster_bytes = fat->sector * fat->per_cluster;
        fat->next = 3;          // the root is cluster 2, and nothing else is taken
        //      The clusters are the sectors after the FATs, a cluster a run of
        //      sectors-per-cluster, numbered from 2: the last is the count + 1.
        fat->last = 0;
        if (fat->per_cluster && build_le32(boot + 32) > (p64)fat->reserved + (p64)fat->fats * fat->fat_sectors)
                fat->last = (p32)(((p64)build_le32(boot + 32) - (p64)fat->reserved -
                                   (p64)fat->fats * fat->fat_sectors) / fat->per_cluster + 1);
        return fat->sector >= 512 && fat->per_cluster && fat->fats && fat->fat_sectors &&
               build_le32(boot + 44) == 2;
}

//      FSInfo's free count and next free cluster, after the files.
static bool phonedisk_fat_close(phonedisk_fat address_to fat)
{
        p8 info[512];
        p64 at = fat->base + fat->sector;

        if (phonedisk_pread(fat->handle, info, 512, at) != 512)
                return false;
        build_put32(info + 488, build_le32(info + 488) - (fat->next - 3));
        //      The next free cluster is only a hint, and 0xffffffff says there is
        //      none: a partition with no free cluster left has its next past the
        //      last, which is not a cluster to hint at.
        build_put32(info + 492, fat->next > fat->last ? 0xffffffffu : fat->next);
        return phonedisk_pwrite(fat->handle, info, 512, at) == 512 &&
               phonedisk_pwrite(fat->handle, info, 512, fat->base + 7 * (p64)fat->sector) == 512;
}

/*
        The raw disk as an Android sparse image (system/core/libsparse's
        sparse_format.h): a 28-byte header, then chunks of 4096-byte blocks,
        each a 12-byte header: raw (0xcac1, the blocks follow), fill (0xcac2,
        a 4-byte pattern follows) or don't care (0xcac3, nothing follows).
        Holes are found with SEEK_DATA and SEEK_HOLE, so a disk a hundred
        gigabytes long is read only where it was written.
*/
#define PHONEDISK_SEEK_DATA 3
#define PHONEDISK_SEEK_HOLE 4

typedef struct phonedisk_sparse
{
        bipolar out;
        p64 written;            // bytes of the sparse image so far
        p32 chunks;
} phonedisk_sparse;

static bool phonedisk_chunk(phonedisk_sparse address_to sparse, p16 type, p32 blocks, address_any body, p32 body_bytes)
{
        p8 header[12];

        build_put16(header, type);
        header[2] = header[3] = 0;
        build_put32(header + 4, blocks);
        build_put32(header + 8, 12 + body_bytes);
        if (phonedisk_pwrite(sparse->out, header, 12, sparse->written) != 12)
                return false;
        sparse->written += 12;
        if (body_bytes && phonedisk_pwrite(sparse->out, body, body_bytes, sparse->written) != (bipolar)body_bytes)
                return false;
        sparse->written += body_bytes;
        sparse->chunks++;
        return true;
}

static bool phonedisk_all_zero(p8 address_to bytes, positive length)
{
        for (positive at = 0; at < length; at += 8)
                if (*(p64 address_to)(bytes + at))
                        return false;
        return true;
}

//      The disk's pieces, each read through buffer (room bytes) and sent: a
//      run of raw blocks is at most room, and the header is written last.
static bool phonedisk_sparse_pieces(bipolar raw, p64 bytes, bipolar out, p8 address_to buffer, positive room)
{
        phonedisk_sparse sparse = {out, 28, 0};
        p64 blocks = bytes / PHONEDISK_BLOCK;
        p64 at = 0;
        p32 zero = 0;

        //      A piece is a whole number of blocks, and a buffer under one block
        //      holds none: the loop below would then send empty pieces forever.
        if (room < PHONEDISK_BLOCK)
                return false;
        //      SEEK_DATA answers ENXIO past the last data, which is a hole to
        //      the end. Any other error means this filesystem has no holes to
        //      find: the disk is then read whole, and every piece goes as fill
        //      or raw, the same image without the don't-care chunks.
        bool seeking = true;

        while (at < blocks)
        {
                p64 data_block = at;
                p64 data_at = at * PHONEDISK_BLOCK;

                if (seeking)
                {
                        bipolar data = (bipolar)system_call_3(syscall(lseek), (positive)raw, (positive)data_at,
                                                              PHONEDISK_SEEK_DATA);
                        if (data == -ENXIO)
                                data_block = blocks;
                        else if (data < 0)
                                seeking = false;
                        else
                        {
                                data_at = (p64)data;
                                data_block = data_at / PHONEDISK_BLOCK;
                        }
                }
                if (data_block > blocks)
                        data_block = blocks;
                if (data_block > at)
                {
                        if (!phonedisk_chunk(&sparse, 0xcac3, (p32)(data_block - at), null, 0))
                                return false;
                        at = data_block;
                        continue;
                }
                p64 end_block = blocks;

                //      The hole is searched for from the data itself, not from the
                //      block's start, which may be a hole of its own.
                if (seeking)
                {
                        bipolar hole = (bipolar)system_call_3(syscall(lseek), (positive)raw, (positive)data_at,
                                                              PHONEDISK_SEEK_HOLE);
                        if (hole < 0)
                                seeking = false;
                        else
                                end_block = ((p64)hole + PHONEDISK_BLOCK - 1) / PHONEDISK_BLOCK;
                }
                if (end_block > blocks)
                        end_block = blocks;
                //      Data sits in this block, so the run takes it whatever a
                //      filesystem reports: without this a hole inside the block
                //      would leave the run empty and the loop would not advance.
                if (end_block <= at)
                        end_block = at + 1;
                //      The written run, a piece at a time: zero pieces fill,
                //      the rest go raw.
                while (at < end_block)
                {
                        p64 count = end_block - at;
                        if (count > room / PHONEDISK_BLOCK)
                                count = room / PHONEDISK_BLOCK;
                        if (phonedisk_pread(raw, buffer, count * PHONEDISK_BLOCK, at * PHONEDISK_BLOCK) !=
                            (bipolar)(count * PHONEDISK_BLOCK))
                                return false;
                        bool ok = phonedisk_all_zero(buffer, count * PHONEDISK_BLOCK)
                                      ? phonedisk_chunk(&sparse, 0xcac2, (p32)count, &zero, 4)
                                      : phonedisk_chunk(&sparse, 0xcac1, (p32)count, buffer, (p32)(count * PHONEDISK_BLOCK));
                        if (!ok)
                                return false;
                        at += count;
                }
        }
        p8 header[28];
        memory_zero(header, 28);
        build_put32(header, 0xed26ff3au);
        header[4] = 1;                          // major 1, minor 0
        header[8] = 28;                         // file header
        header[10] = 12;                        // chunk header
        build_put32(header + 12, PHONEDISK_BLOCK);
        build_put32(header + 16, (p32)blocks);
        build_put32(header + 20, sparse.chunks);
        return phonedisk_pwrite(out, header, 28, 0) == 28;
}

/*
        The disk as a sparse image, through one buffer of 16 MiB that is freed
        on every path, the pieces' failures included.
*/
static bool phonedisk_sparsen(bipolar raw, p64 bytes, bipolar out)
{
        positive room = (positive)16 << 20;
        p8 address_to buffer = memory_checked(room);
        bool ok;

        if (!buffer)
                return false;
        ok = phonedisk_sparse_pieces(raw, bytes, out, buffer, room);
        memory_free(buffer, room);
        return ok;
}

/*
        What a failed build takes back: the raw disk, once it is made, and the
        output, once it is open. Opening the output truncates it, so from then
        on a failure leaves no half-written image for phone.sh to find.
*/
static string_address phonedisk_raw_path;
static string_address phonedisk_out_path;
static bool phonedisk_raw_made;
static bool phonedisk_out_made;

static b32 phonedisk_fail(string_address text)
{
        if (phonedisk_raw_made)
                system_call_3(syscall(unlinkat), (positive)AT_FDCWD, (positive)phonedisk_raw_path, 0);
        if (phonedisk_out_made)
                system_call_3(syscall(unlinkat), (positive)AT_FDCWD, (positive)phonedisk_out_path, 0);
        return build_die(text);
}

/*
        The logs' partition (HOST_LOGS_NAME): where a phone keeps the log of
        every start (src/sh/system.c, Logs), a ring that outlives the next
        install over userdata because nothing here ever writes it. It is left
        out of the image as don't-care, so the bootloader leaves what is
        there as it was. Its place is a function of the disk's size alone, so
        every install on one phone puts it where the last one did: a
        thousandth of the disk in whole MiB (at least one), cut from the end
        of the data partition, and ending before the last MiB, which the
        install zeroes. False when the data partition would be left smaller
        than the logs.
*/
static p8 phonedisk_logs_type[16] = {
    // Linux reserved, 8DA63339-0007-60C0-C436-083AC8230908: nothing mounts it.
    0x39, 0x33, 0xa6, 0x8d, 0x07, 0x00, 0xc0, 0x60, 0xc4, 0x36, 0x08, 0x3a, 0xc8, 0x23, 0x09, 0x08};

static bool phonedisk_logs_place(p64 bytes, p32 sector, storage_format_partition address_to parts)
{
        p64 align = HOST_ALIGN_BYTES / (p64)sector;
        p64 logs = bytes / 1024 / HOST_ALIGN_BYTES * align;
        p64 last = (bytes - HOST_ALIGN_BYTES) / (p64)sector - 1;

        if (!logs)
                logs = align;
        if (last > parts[1].last)
                last = parts[1].last;
        if (last + 1 < logs || last + 1 - logs <= parts[1].first + logs)
                return false;
        parts[2].first = (last + 1 - logs) / align * align;
        parts[2].last = parts[2].first + logs - 1;
        parts[1].last = parts[2].first - 1;
        return true;
}

static b32 build_phonedisk(string_address out, string_address bytes_text, string_address sector_text,
                           string_address efi_path, string_address dtb_path)
{
        p64 bytes = 0;
        p32 sector = 0;
        storage_format_partition parts[3];
        p8 random[96];
        build_mapped efi, dtb;
        phonedisk_fat fat;

        p64 sector_value = 0;

        if (!build_digits(bytes_text, string_length(bytes_text), 10, PHONEDISK_MOST_BYTES, address_of bytes))
                return build_die((string_address)"phonedisk: <bytes> is a count of bytes, digits only, of at most 2^32 blocks of 4 KiB (the sparse format counts its blocks in 32 bits)");
        if (!build_digits(sector_text, string_length(sector_text), 10, PHONEDISK_SECTOR_MOST, address_of sector_value) ||
            sector_value < 512 ||
            (sector_value & (sector_value - 1)))
                return build_die((string_address)"phonedisk: <sector> is the logical block size: a power of two, from 512 to 4096 bytes");
        sector = (p32)sector_value;
        bytes = bytes / PHONEDISK_BLOCK * PHONEDISK_BLOCK;
        if (!build_map_file(efi_path, address_of efi))
                return build_die((string_address)"phonedisk: cannot read the EFI image");
        if (dtb_path && !build_map_file(dtb_path, address_of dtb))
                return build_die((string_address)"phonedisk: cannot read the device tree");
        if (efi.size > 0xffffffffu)
                return build_die((string_address)"phonedisk: the EFI image is over 4 GiB, which a FAT32 file cannot be");
        if (dtb_path && dtb.size > 0xffffffffu)
                return build_die((string_address)"phonedisk: the device tree is over 4 GiB, which a FAT32 file cannot be");
        if (!host_install_place(bytes, sector, parts) || !phonedisk_logs_place(bytes, sector, parts))
                return build_die((string_address)"phonedisk: no install fits a disk that size");
        if ((bipolar)system_call_3(syscall(getrandom), (positive)random, sizeof random, 0) != (bipolar)sizeof random)
                return build_die((string_address)"phonedisk: no random bytes");
        phonedisk_raw_path = build_join(out, ".raw", null);
        //      Opened as the output is, without following a symlink: a link planted
        //      at the disk's name would otherwise have whatever it names truncated.
        bipolar raw = system_open_at_mode(AT_FDCWD, phonedisk_raw_path, O_RDWR | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (raw < 0)
                return phonedisk_fail((string_address)"phonedisk: cannot make the disk file beside the output");
        phonedisk_raw_made = true;
        if (system_call_2(syscall(ftruncate), (positive)raw, (positive)bytes) != 0)
                return phonedisk_fail((string_address)"phonedisk: cannot make the disk file (a sparse file the size of userdata)");
        if (host_install_lay(raw, bytes, sector, parts, random))
                return phonedisk_fail((string_address)"phonedisk: laying the install out failed");
        //      The table again with the logs' partition in it, under the disk's
        //      own GUID (random + 32, which host_install_lay made a version 4).
        memory_copy(parts[2].type, phonedisk_logs_type, 16);
        memory_copy(parts[2].unique, random + 80, 16);
        tools_uuid_version(parts[2].unique, 7, 4);
        parts[2].name = HOST_LOGS_NAME;
        if (storage_format_gpt(raw, bytes / (p64)sector, sector, random + 32, parts, 3) ||
            system_call_1(syscall(fsync), (positive)raw))
                return phonedisk_fail((string_address)"phonedisk: writing the partition table with the logs' partition failed");
        p32 efi_dir, boot_dir, kept_dir;
        p64 clusters = 3;               // the three directories, then the files
        //      The loader's count of starts that did not finish, 0: with it
        //      the first start that hangs is counted too (splash-stub.c).
        build_mapped tries = {(p8 address_to) "0\n", 2};

        if (!phonedisk_fat_open(address_of fat, raw, parts[0].first * (p64)sector))
                return phonedisk_fail((string_address)"phonedisk: the system partition is not the FAT32 the install makes");
        //      U-Boot's FAT driver refuses a volume whose sector size is not its
        //      device's block size, so a FAT of another sector size would not boot.
        if (fat.sector != sector)
                return phonedisk_fail((string_address)"phonedisk: the system partition's sector is not the disk's sector size");
        clusters += (efi.size + fat.cluster_bytes - 1) / fat.cluster_bytes;
        clusters += 1;                  // the count
        if (dtb_path)
                clusters += (dtb.size + fat.cluster_bytes - 1) / fat.cluster_bytes;
        if (clusters + fat.next > (p64)fat.last + 1)
                return phonedisk_fail((string_address)"phonedisk: the EFI image and device tree do not fit the system partition");
        if (!(efi_dir = phonedisk_fat_directory(address_of fat, 2, (string_address)"EFI        ")) ||
            !(boot_dir = phonedisk_fat_directory(address_of fat, efi_dir, (string_address)"BOOT       ")) ||
            !phonedisk_fat_file(address_of fat, boot_dir, (string_address)"BOOTAA64EFI", address_of efi) ||
            (dtb_path && !phonedisk_fat_file(address_of fat, boot_dir, (string_address)"DEVICE  DTB", address_of dtb)) ||
            !phonedisk_fat_long(address_of fat, efi_dir, (string_address)"moonwater", (string_address)"MOONWA~1   ") ||
            !(kept_dir = phonedisk_fat_directory(address_of fat, efi_dir, (string_address)"MOONWA~1   ")) ||
            !phonedisk_fat_file(address_of fat, kept_dir, (string_address)"TRIES      ", address_of tries) ||
            !phonedisk_fat_close(address_of fat))
                return phonedisk_fail((string_address)"phonedisk: writing the image onto the system partition failed");

        //      The output is opened as the installer opens its own: no following a
        //      symlink, and truncated, so the old image is gone once this is past.
        bipolar sparse = system_open_output_at(AT_FDCWD, out, true, 0644);
        if (sparse < 0)
                return phonedisk_fail((string_address)"phonedisk: cannot write the sparse image (no such directory, or a symlink at the output)");
        phonedisk_out_path = out;
        phonedisk_out_made = true;
        if (!phonedisk_sparsen(raw, bytes, sparse))
                return phonedisk_fail((string_address)"phonedisk: writing the sparse image failed");
        error_stat status;
        if (fstat((b32)sparse, address_of status) < 0)
                return phonedisk_fail((string_address)"phonedisk: cannot read the size of the sparse image");
        if (system_close(sparse) < 0)
                return phonedisk_fail((string_address)"phonedisk: closing the sparse image failed");
        if (system_close(raw) < 0)
                return phonedisk_fail((string_address)"phonedisk: closing the disk file failed");
        system_call_3(syscall(unlinkat), (positive)AT_FDCWD, (positive)phonedisk_raw_path, 0);
        string_format(log, (string_address)"phonedisk: %s, a %p MB disk, %p MB to send\n", out, (positive)(bytes >> 20),
                      (positive)((p64)status.st_size >> 20));
        log_flush();
        return 0;
}
