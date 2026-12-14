/*
        Android Verified Boot's vbmeta image, for a phone whose bootloader
        checks it.
        (mobile/vbmeta.c: src/build/build.c includes it, so it is ./build's.)

            build vbmeta <out> [partition-name...]
            build vbmeta-info <image>

        A bootloader that checks Android Verified Boot reads the vbmeta
        partition before it loads boot, vendor_boot or system, and refuses an
        image it cannot match to a signature. Ours are not signed, so on such a
        phone the bootloader refuses to boot them. A vbmeta
        image whose flags say verification is disabled tells the bootloader to
        load the partitions it asks for as they are: libavb then checks no hash
        and parses no descriptor (avb_slot_verify.c, the VERIFICATION_DISABLED
        branch loads the requested partitions by name). The image made here is
        avbtool's make_vbmeta_image --flags 3 --padding_size 4096 with no key,
        byte for byte, apart from the release string, which names its maker.

        The layout is libavb's avb_vbmeta_image.h, and every number in the
        header is big-endian: the magic "AVB0", the libavb version an image
        needs (1.0, since nothing in this image needs more), the sizes of the
        authentication block and the auxiliary block (both zero for algorithm
        NONE and no descriptors), the flags, and the release string. Each
        partition name given becomes a property descriptor at the start of the
        auxiliary block, so vbmeta-info can list them. A bootloader does not
        read them once verification is off: they record what the image was
        made for and change nothing the bootloader does, since the flags apply
        to every partition it loads through this image. The image is padded
        with zeros to 4096 bytes.

        vbmeta-info prints the header, the flags and the descriptors of an
        image. An image that does not start with AVB0, or whose blocks run past
        its end, is refused.
*/

#define VBMETA_MAGIC "AVB0"
#define VBMETA_HEADER 256u              // AVB_VBMETA_IMAGE_HEADER_SIZE
#define VBMETA_RELEASE_BYTES 48u        // AVB_RELEASE_STRING_SIZE, NUL-terminated within it
#define VBMETA_BLOCK 64u                // the blocks are rounded to this, as avbtool rounds them
#define VBMETA_PADDING 4096u            // the image is padded with zeros to this
#define VBMETA_MAJOR 1u                 // AVB_VERSION_MAJOR
#define VBMETA_MINOR 0u                 // what this image needs of libavb: nothing past 1.0
#define VBMETA_ALGORITHM_NONE 0u        // AVB_ALGORITHM_TYPE_NONE: no hash, no signature
#define VBMETA_HASHTREE_DISABLED 1u     // AVB_VBMETA_IMAGE_FLAGS_HASHTREE_DISABLED
#define VBMETA_VERIFICATION_DISABLED 2u // AVB_VBMETA_IMAGE_FLAGS_VERIFICATION_DISABLED
#define VBMETA_FLAGS (VBMETA_HASHTREE_DISABLED | VBMETA_VERIFICATION_DISABLED)
#define VBMETA_RELEASE "moonwater build"
#define VBMETA_PROPERTY 0u              // AVB_DESCRIPTOR_TAG_PROPERTY
#define VBMETA_PROPERTY_KEY "moonwater.partition"

static p32 vbmeta_be32(p8 address_to at)
{
        return (p32)at[0] << 24 | (p32)at[1] << 16 | (p32)at[2] << 8 | (p32)at[3];
}

static p64 vbmeta_be64(p8 address_to at)
{
        return (p64)vbmeta_be32(at) << 32 | vbmeta_be32(at + 4);
}

static fn vbmeta_put_be32(p8 address_to at, p32 value)
{
        at[0] = (p8)(value >> 24);
        at[1] = (p8)(value >> 16);
        at[2] = (p8)(value >> 8);
        at[3] = (p8)value;
}

static fn vbmeta_put_be64(p8 address_to at, p64 value)
{
        vbmeta_put_be32(at, (p32)(value >> 32));
        vbmeta_put_be32(at + 4, (p32)value);
}

static positive vbmeta_round(positive size, positive unit)
{
        return (size + unit - 1) / unit * unit;
}

//      A partition name as the bootloader asks for it: at least one character,
//      each a letter, a digit, '_', '-' or '.'. Its length is what the argument
//      is, so no name is refused for being long.
static bool vbmeta_name_ok(string_address name)
{
        if (!*name)
                return false;
        for (string_address at = name; *at; at++)
                if (!((*at >= 'a' && *at <= 'z') || (*at >= 'A' && *at <= 'Z') || (*at >= '0' && *at <= '9') ||
                      *at == '_' || *at == '-' || *at == '.'))
                        return false;
        return true;
}

//      The bytes of one property descriptor with a key and a value of these
//      lengths: its tag and size (16 bytes), the key and value sizes (16),
//      the key and value each with a NUL after it, the whole padded to 8.
static positive vbmeta_property_bytes(positive key, positive value)
{
        return 16 + vbmeta_round(16 + key + 1 + value + 1, 8);
}

//      The property descriptor that records one partition name, written at
//      at, with its padding zeroed.
static positive vbmeta_put_partition(p8 address_to at, string_address name)
{
        positive key = string_length(VBMETA_PROPERTY_KEY);
        positive value = string_length(name);
        positive bytes = vbmeta_property_bytes(key, value);

        memory_zero(at, bytes);
        vbmeta_put_be64(at, VBMETA_PROPERTY);
        vbmeta_put_be64(at + 8, bytes - 16);
        vbmeta_put_be64(at + 16, key);
        vbmeta_put_be64(at + 24, value);
        memory_copy(at + 32, VBMETA_PROPERTY_KEY, key);
        memory_copy(at + 32 + key + 1, name, value);
        return bytes;
}

/*
        The image: the header, then the auxiliary block with a descriptor per
        name, then zeros to the padding. Nothing is authenticated, so the
        authentication block is empty and the header's hash and signature
        fields stay zero.
*/
static b32 build_vbmeta(string_address out, string_address address_to names, positive count)
{
        positive descriptors = 0;
        positive aux, total;
        p8 address_to image;
        p8 address_to at;
        bool written;

        for (positive n = 0; n < count; n++)
        {
                if (!vbmeta_name_ok(names[n]))
                        return build_die("vbmeta: a partition name is letters, digits, '_', '-' and '.', and is not empty");
                descriptors += vbmeta_property_bytes(string_length(VBMETA_PROPERTY_KEY), string_length(names[n]));
        }
        aux = vbmeta_round(descriptors, VBMETA_BLOCK);
        total = vbmeta_round(VBMETA_HEADER + aux, VBMETA_PADDING);
        image = memory_checked(total);
        if (!image)
                return build_die("vbmeta: no memory for the image");
        memory_zero(image, total);

        memory_copy(image, VBMETA_MAGIC, 4);
        vbmeta_put_be32(image + 4, VBMETA_MAJOR);
        vbmeta_put_be32(image + 8, VBMETA_MINOR);
        vbmeta_put_be64(image + 20, aux);
        vbmeta_put_be32(image + 28, VBMETA_ALGORITHM_NONE);
        //      There is no public key and no metadata, so both sizes are zero and
        //      nothing reads their offsets. avbtool still points them at the end
        //      of the descriptors, and so does this, byte for byte.
        vbmeta_put_be64(image + 64, descriptors);
        vbmeta_put_be64(image + 80, descriptors);
        vbmeta_put_be64(image + 104, descriptors);
        vbmeta_put_be32(image + 120, VBMETA_FLAGS);
        memory_copy(image + 128, VBMETA_RELEASE, string_length(VBMETA_RELEASE));

        at = image + VBMETA_HEADER;
        for (positive n = 0; n < count; n++)
                at += vbmeta_put_partition(at, names[n]);

        written = build_write_file(out, (string_address)image, total);
        memory_free(image, total);
        if (!written)
                return build_die("vbmeta: cannot write the image (no such directory, or a symlink at the output)");
        string_format(log, "vbmeta: %s, %p bytes, %p partition%s\n", out, (positive)total, count,
                      count == 1 ? "" : "s");
        log_flush();
        return 0;
}

typedef struct vbmeta_header
{
        p32 major, minor, algorithm, flags, rollback_location;
        p64 auth_size, aux_size, descriptors_offset, descriptors_size, rollback_index;
        p8 release[VBMETA_RELEASE_BYTES + 1];
} vbmeta_header;

//      Reads a header and checks that its blocks lie inside the image. The
//      reason it refuses an image is returned, and null is returned for one it
//      reads.
static string_address vbmeta_read(build_mapped address_to image, vbmeta_header address_to out)
{
        p8 address_to b = image->bytes;
        positive size = image->size;
        p64 auth, aux;

        if (size < VBMETA_HEADER)
                return "it is shorter than a vbmeta header";
        if (b[0] != 'A' || b[1] != 'V' || b[2] != 'B' || b[3] != '0')
                return "it does not start with AVB0";
        auth = vbmeta_be64(b + 12);
        aux = vbmeta_be64(b + 20);
        //      Each size is compared with what is left after the part before
        //      it, so a huge value cannot wrap around and pass.
        if (auth > size - VBMETA_HEADER || aux > size - VBMETA_HEADER - auth)
                return "its authentication and auxiliary blocks run past its end";
        out->major = vbmeta_be32(b + 4);
        out->minor = vbmeta_be32(b + 8);
        out->auth_size = auth;
        out->aux_size = aux;
        out->algorithm = vbmeta_be32(b + 28);
        out->descriptors_offset = vbmeta_be64(b + 96);
        out->descriptors_size = vbmeta_be64(b + 104);
        if (out->descriptors_offset > aux || out->descriptors_size > aux - out->descriptors_offset)
                return "its descriptors run past its auxiliary block";
        out->rollback_index = vbmeta_be64(b + 112);
        out->flags = vbmeta_be32(b + 120);
        out->rollback_location = vbmeta_be32(b + 124);
        memory_copy(out->release, b + 128, VBMETA_RELEASE_BYTES);
        out->release[VBMETA_RELEASE_BYTES] = 0;
        return null;
}

static string_address vbmeta_algorithm_name(p32 algorithm)
{
        static string_address names[] = {"NONE", "SHA256_RSA2048", "SHA256_RSA4096", "SHA256_RSA8192",
                                         "SHA512_RSA2048", "SHA512_RSA4096", "SHA512_RSA8192"};

        if (algorithm < array_count(names))
                return names[algorithm];
        return "unknown";
}

static string_address vbmeta_tag_name(p64 tag)
{
        static string_address names[] = {"property", "hashtree", "hash", "kernel_cmdline", "chain_partition"};

        if (tag < array_count(names))
                return names[tag];
        return "unknown";
}

//      Bytes from an image, printed: a byte that is not printable ASCII is a
//      '?', so a name in a hostile image cannot drive the terminal.
static fn vbmeta_say(p8 address_to bytes, positive length)
{
        p8 one[2] = {0, 0};

        for (positive at = 0; at < length; at++)
        {
                one[0] = bytes[at] >= 0x20 && bytes[at] < 0x7f ? bytes[at] : '?';
                string_format(log, "%s", (string_address)one);
        }
}

static bool vbmeta_key_is(p8 address_to key, positive length, string_address name)
{
        if (length != string_length(name))
                return false;
        for (positive at = 0; at < length; at++)
                if (key[at] != (p8)name[at])
                        return false;
        return true;
}

/*
        The descriptors in the auxiliary block, each a tag and a size then its
        body. A property prints as its key and value, and a partition name
        (the property build vbmeta writes) as "partition". Every other tag
        prints its name and size: the bootloader's own descriptors (hash,
        hashtree, chain partition) are counted, not decoded.
*/
static string_address vbmeta_descriptors(build_mapped address_to image, vbmeta_header address_to h)
{
        p8 address_to at = image->bytes + VBMETA_HEADER + h->auth_size + h->descriptors_offset;
        p8 address_to block_end = at + h->descriptors_size;
        positive count = 0;

        while (at < block_end)
        {
                p64 tag, following;

                if ((positive)(block_end - at) < 16)
                        return "a descriptor runs past its block";
                tag = vbmeta_be64(at);
                following = vbmeta_be64(at + 8);
                if (following > (p64)(block_end - at) - 16 || following % 8)
                        return "a descriptor runs past its block, or its size is not a multiple of 8";
                if (tag == VBMETA_PROPERTY)
                {
                        p64 key_length, value_length;
                        p8 address_to key;
                        p8 address_to value;

                        //      Sixteen bytes of sizes, then a key and a value
                        //      with a NUL after each: at least 18 bytes.
                        if (following < 18)
                                return "a property descriptor is shorter than its key and value";
                        key_length = vbmeta_be64(at + 16);
                        value_length = vbmeta_be64(at + 24);
                        if (key_length > following - 18 || value_length > following - 18 - key_length)
                                return "a property descriptor's key and value run past it";
                        key = at + 32;
                        value = key + key_length + 1;
                        if (key[key_length] || value[value_length])
                                return "a property descriptor's key or value is not NUL-terminated";
                        if (vbmeta_key_is(key, key_length, VBMETA_PROPERTY_KEY))
                        {
                                string_format(log, "partition ");
                                vbmeta_say(value, value_length);
                        }
                        else
                        {
                                string_format(log, "property ");
                                vbmeta_say(key, key_length);
                                string_format(log, " = ");
                                vbmeta_say(value, value_length);
                        }
                        string_format(log, "\n");
                }
                else
                        string_format(log, "descriptor %s %p bytes\n", vbmeta_tag_name(tag), (positive)(16 + following));
                at += 16 + following;
                count++;
        }
        string_format(log, "descriptors %p\n", (positive)count);
        return null;
}

static b32 build_vbmeta_info(string_address path)
{
        build_mapped image;
        vbmeta_header h;
        string_address reason;

        if (!build_map_file(path, address_of image))
        {
                string_format(log_error, "vbmeta-info: %s cannot be read, or is empty\n", path);
                return 1;
        }
        reason = vbmeta_read(address_of image, address_of h);
        if (reason)
        {
                string_format(log_error, "vbmeta-info: %s is not a vbmeta image: %s\n", path, reason);
                build_unmap(address_of image);
                return 1;
        }
        string_format(log, "header_version %p.%p\n", (positive)h.major, (positive)h.minor);
        string_format(log, "algorithm %s (%p)\n", vbmeta_algorithm_name(h.algorithm), (positive)h.algorithm);
        string_format(log, "authentication_data_block_size %p\nauxiliary_data_block_size %p\n", (positive)h.auth_size,
                      (positive)h.aux_size);
        string_format(log, "rollback_index %p\nrollback_index_location %p\n", (positive)h.rollback_index,
                      (positive)h.rollback_location);
        string_format(log, "flags %p%s%s\n", (positive)h.flags,
                      h.flags & VBMETA_HASHTREE_DISABLED ? " hashtree_disabled" : "",
                      h.flags & VBMETA_VERIFICATION_DISABLED ? " verification_disabled" : "");
        string_format(log, "release_string ");
        vbmeta_say(h.release, string_length((string_address)h.release));
        string_format(log, "\n");
        reason = vbmeta_descriptors(address_of image, address_of h);
        log_flush();
        build_unmap(address_of image);
        if (reason)
        {
                string_format(log_error, "vbmeta-info: %s: %s\n", path, reason);
                return 1;
        }
        return 0;
}
