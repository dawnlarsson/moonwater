/*
        Android Verified Boot's vbmeta image, for a phone whose bootloader
        checks it.
        (mobile/vbmeta.c: src/build/build.c includes it, so it is ./build's.)

            build vbmeta <out> [--rollback-index N] [--rollback-index-location N]
                         [partition-name...]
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
        The rollback options are avbtool's --rollback_index and
        --rollback_index_location, and default to 0 as avbtool's do. The
        options come before the partition names. libavb compares the image's
        rollback index with the one stored on the phone before the
        verification-disabled flag ends its checks, so a phone that has stored
        a higher index refuses a lower one, even with verification off, unless
        the bootloader allows verification errors (avb_slot_verify.c).

        The layout is libavb's avb_vbmeta_image.h, and every number in the
        header is big-endian: the magic "AVB0", the libavb version an image
        needs (1.0, or 1.2 when there is a rollback index location, as avbtool
        writes it), the sizes of the authentication block and the auxiliary
        block (both zero for algorithm NONE and no descriptors), the rollback
        index and its location, the flags, and the release string. Each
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
#define VBMETA_MINOR_LOCATION 2u        // the minor version that a rollback index location needs
#define VBMETA_ALGORITHM_NONE 0u        // AVB_ALGORITHM_TYPE_NONE: no hash, no signature
#define VBMETA_HASHTREE_DISABLED 1u     // AVB_VBMETA_IMAGE_FLAGS_HASHTREE_DISABLED
#define VBMETA_VERIFICATION_DISABLED 2u // AVB_VBMETA_IMAGE_FLAGS_VERIFICATION_DISABLED
#define VBMETA_FLAGS (VBMETA_HASHTREE_DISABLED | VBMETA_VERIFICATION_DISABLED)
#define VBMETA_RELEASE ((string_address)"moonwater build")
#define VBMETA_PROPERTY 0u              // AVB_DESCRIPTOR_TAG_PROPERTY
#define VBMETA_PROPERTY_KEY ((string_address)"moonwater.partition")

//      A partition name as the bootloader asks for it: at least one character,
//      each a letter, a digit, '_', '-' or '.', and not starting with '-', which
//      is how an option word starts. Its length is what the argument is, so no
//      name is refused for being long.
static bool vbmeta_name_ok(string_address name)
{
        if (!*name || *name == '-')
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
        return 16 + build_pages(16 + key + 1 + value + 1, 8);
}

//      The property descriptor that records one partition name, written at
//      at, with its padding zeroed.
static positive vbmeta_put_partition(p8 address_to at, string_address name)
{
        positive key = string_length(VBMETA_PROPERTY_KEY);
        positive value = string_length(name);
        positive bytes = vbmeta_property_bytes(key, value);

        memory_zero(at, bytes);
        network_store_64(at, VBMETA_PROPERTY);
        network_store_64(at + 8, bytes - 16);
        network_store_64(at + 16, key);
        network_store_64(at + 24, value);
        memory_copy(at + 32, VBMETA_PROPERTY_KEY, key);
        memory_copy(at + 32 + key + 1, name, value);
        return bytes;
}

//      The base a 0 followed by this letter names (x, o or b, either case), or
//      0 when it names none.
static p64 vbmeta_prefix_base(p8 c)
{
        switch (c | 0x20)
        {
        case 'x':
                return 16;
        case 'o':
                return 8;
        case 'b':
                return 2;
        }
        return 0;
}

/*
        A number as avbtool's parse_number reads it, int(text, 0): decimal
        digits, or a 0x, 0o or 0b prefix and its digits. A sign, a space or an
        underscore is not read, so such a number is refused, and a value past
        largest is refused too, so it fits the field it is written to. The
        test is made before each digit is added, so the value cannot wrap
        around and pass.
*/
static bool vbmeta_number(string_address text, p64 largest, p64 address_to out)
{
        p64 base = 10;
        positive at = 0;
        p64 prefix = text[0] == '0' ? vbmeta_prefix_base((p8)text[1]) : 0;

        if (prefix)
        {
                base = prefix;
                at = 2;
        }
        return build_digits(text + at, string_length(text) - at, base, largest, out);
}

/*
        The options come first, each a word and then its number, and each is
        given once at most. A word that starts with -- and is not one of them
        is refused, so a mistyped option is never taken for a partition name.
*/
enum { VBMETA_OPT_INDEX, VBMETA_OPT_LOCATION, VBMETA_OPTIONS };

static const struct
{
        string_address name;
        p64 largest;
        string_address largest_text;
} vbmeta_option_table[VBMETA_OPTIONS] = {
        {(string_address)"--rollback-index", ~(p64)0, (string_address)"18446744073709551615"},
        {(string_address)"--rollback-index-location", 0xffffffffu, (string_address)"4294967295"},
};

typedef struct vbmeta_options
{
        p64 rollback_index, rollback_location;
        positive used;
} vbmeta_options;

//      The option a word is, by its whole text: a word that only starts with
//      a name is not it, so --rollback-index-location is not --rollback-index.
static positive vbmeta_option_index(string_address word)
{
        for (positive which = 0; which < VBMETA_OPTIONS; which++)
                if (string_equals(word, vbmeta_option_table[which].name))
                        return which;
        return VBMETA_OPTIONS;
}

//      Takes the options off the front of the arguments into o, and returns 1
//      after saying why one is refused. Each option's number is read with the
//      largest its field holds.
static b32 vbmeta_take_options(string_address address_to args, positive count, vbmeta_options address_to o)
{
        p64 values[VBMETA_OPTIONS] = {0, 0};
        bool given[VBMETA_OPTIONS] = {false, false};
        positive at = 0;

        while (at < count && args[at][0] == '-' && args[at][1] == '-')
        {
                positive which = vbmeta_option_index(args[at]);

                if (which == VBMETA_OPTIONS)
                {
                        string_format(log_error, (string_address)"vbmeta: %s is not an option. The options are --rollback-index N and --rollback-index-location N, and they come before the partition names\n", args[at]);
                        return 1;
                }
                if (at + 1 >= count)
                {
                        string_format(log_error, (string_address)"vbmeta: %s needs a number after it\n", args[at]);
                        return 1;
                }
                if (given[which])
                {
                        string_format(log_error, (string_address)"vbmeta: %s is given twice; give it once\n", args[at]);
                        return 1;
                }
                if (!vbmeta_number(args[at + 1], vbmeta_option_table[which].largest, address_of values[which]))
                {
                        string_format(log_error, (string_address)"vbmeta: %s %s is not a number for it: decimal, or 0x, 0o or 0b and its digits, at most %s\n",
                                      args[at], args[at + 1], vbmeta_option_table[which].largest_text);
                        return 1;
                }
                given[which] = true;
                at += 2;
        }
        o->rollback_index = values[VBMETA_OPT_INDEX];
        o->rollback_location = values[VBMETA_OPT_LOCATION];
        o->used = at;
        return 0;
}

/*
        The image: the header, then the auxiliary block with a descriptor per
        name, then zeros to the padding. Nothing is authenticated, so the
        authentication block is empty and the header's hash and signature
        fields stay zero.
*/
static b32 build_vbmeta(string_address out, string_address address_to names, positive count)
{
        vbmeta_options o;
        positive descriptors = 0;
        positive aux, total;
        p8 address_to image;
        p8 address_to at;
        bool written;

        if (vbmeta_take_options(names, count, address_of o))
                return 1;
        names += o.used;
        count -= o.used;
        for (positive n = 0; n < count; n++)
        {
                if (!vbmeta_name_ok(names[n]))
                        return build_die((string_address)"vbmeta: a partition name is letters, digits, '_', '-' and '.', does not start with '-', and is not empty; the rollback options come before the names");
                descriptors += vbmeta_property_bytes(string_length(VBMETA_PROPERTY_KEY), string_length(names[n]));
        }
        aux = build_pages(descriptors, VBMETA_BLOCK);
        total = build_pages(VBMETA_HEADER + aux, VBMETA_PADDING);
        image = memory_checked(total);
        if (!image)
                return build_die((string_address)"vbmeta: no memory for the image");
        memory_zero(image, total);

        memory_copy(image, VBMETA_MAGIC, 4);
        network_store_32(image + 4, VBMETA_MAJOR);
        //      avbtool requires 1.2 of libavb for a rollback index location above
        //      zero, and writes 1.0 otherwise, so this image does the same.
        network_store_32(image + 8, o.rollback_location ? VBMETA_MINOR_LOCATION : VBMETA_MINOR);
        network_store_64(image + 20, aux);
        network_store_32(image + 28, VBMETA_ALGORITHM_NONE);
        //      There is no public key and no metadata, so both sizes are zero and
        //      nothing reads their offsets. avbtool still points them at the end
        //      of the descriptors, and so does this, byte for byte.
        network_store_64(image + 64, descriptors);
        network_store_64(image + 80, descriptors);
        network_store_64(image + 104, descriptors);
        network_store_64(image + 112, o.rollback_index);
        network_store_32(image + 120, VBMETA_FLAGS);
        network_store_32(image + 124, (p32)o.rollback_location);
        memory_copy(image + 128, VBMETA_RELEASE, string_length(VBMETA_RELEASE));

        at = image + VBMETA_HEADER;
        for (positive n = 0; n < count; n++)
                at += vbmeta_put_partition(at, names[n]);

        written = build_write_file(out, (string_address)image, total);
        memory_free(image, total);
        if (!written)
                return build_die((string_address)"vbmeta: cannot write the image (no such directory, or a symlink at the output)");
        string_format(log, (string_address)"vbmeta: %s, %p bytes, %p partition%s\n", out, (positive)total, count,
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
                return (string_address)"it is shorter than a vbmeta header";
        if (b[0] != 'A' || b[1] != 'V' || b[2] != 'B' || b[3] != '0')
                return (string_address)"it does not start with AVB0";
        auth = network_load_64(b + 12);
        aux = network_load_64(b + 20);
        //      Each size is compared with what is left after the part before
        //      it, so a huge value cannot wrap around and pass.
        if (auth > size - VBMETA_HEADER || aux > size - VBMETA_HEADER - auth)
                return (string_address)"its authentication and auxiliary blocks run past its end";
        out->major = network_load_32(b + 4);
        out->minor = network_load_32(b + 8);
        out->auth_size = auth;
        out->aux_size = aux;
        out->algorithm = network_load_32(b + 28);
        out->descriptors_offset = network_load_64(b + 96);
        out->descriptors_size = network_load_64(b + 104);
        if (out->descriptors_offset > aux || out->descriptors_size > aux - out->descriptors_offset)
                return (string_address)"its descriptors run past its auxiliary block";
        out->rollback_index = network_load_64(b + 112);
        out->flags = network_load_32(b + 120);
        out->rollback_location = network_load_32(b + 124);
        memory_copy(out->release, b + 128, VBMETA_RELEASE_BYTES);
        out->release[VBMETA_RELEASE_BYTES] = 0;
        return null;
}

static string_address vbmeta_algorithm_name(p32 algorithm)
{
        static string_address names[] = {(string_address)"NONE", (string_address)"SHA256_RSA2048", (string_address)"SHA256_RSA4096", (string_address)"SHA256_RSA8192",
                                         (string_address)"SHA512_RSA2048", (string_address)"SHA512_RSA4096", (string_address)"SHA512_RSA8192"};

        if (algorithm < array_count(names))
                return names[algorithm];
        return (string_address)"unknown";
}

static string_address vbmeta_tag_name(p64 tag)
{
        static string_address names[] = {(string_address)"property", (string_address)"hashtree", (string_address)"hash", (string_address)"kernel_cmdline", (string_address)"chain_partition"};

        if (tag < array_count(names))
                return names[tag];
        return (string_address)"unknown";
}

//      Bytes from an image, printed: a byte that is not printable ASCII is a
//      '?', so a name in a hostile image cannot drive the terminal.
static fn vbmeta_say(p8 address_to bytes, positive length)
{
        p8 one[2] = {0, 0};

        for (positive at = 0; at < length; at++)
        {
                one[0] = bytes[at] >= 0x20 && bytes[at] < 0x7f ? bytes[at] : '?';
                string_format(log, (string_address)"%s", (string_address)one);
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
                        return (string_address)"a descriptor runs past its block";
                tag = network_load_64(at);
                following = network_load_64(at + 8);
                if (following > (p64)(block_end - at) - 16 || following % 8)
                        return (string_address)"a descriptor runs past its block, or its size is not a multiple of 8";
                if (tag == VBMETA_PROPERTY)
                {
                        p64 key_length, value_length;
                        p8 address_to key;
                        p8 address_to value;

                        //      Sixteen bytes of sizes, then a key and a value
                        //      with a NUL after each: at least 18 bytes.
                        if (following < 18)
                                return (string_address)"a property descriptor is shorter than its key and value";
                        key_length = network_load_64(at + 16);
                        value_length = network_load_64(at + 24);
                        if (key_length > following - 18 || value_length > following - 18 - key_length)
                                return (string_address)"a property descriptor's key and value run past it";
                        key = at + 32;
                        value = key + key_length + 1;
                        if (key[key_length] || value[value_length])
                                return (string_address)"a property descriptor's key or value is not NUL-terminated";
                        if (vbmeta_key_is(key, key_length, VBMETA_PROPERTY_KEY))
                        {
                                string_format(log, (string_address)"partition ");
                                vbmeta_say(value, value_length);
                        }
                        else
                        {
                                string_format(log, (string_address)"property ");
                                vbmeta_say(key, key_length);
                                string_format(log, (string_address)" = ");
                                vbmeta_say(value, value_length);
                        }
                        string_format(log, (string_address)"\n");
                }
                else
                        string_format(log, (string_address)"descriptor %s %p bytes\n", vbmeta_tag_name(tag), (positive)(16 + following));
                at += 16 + following;
                count++;
        }
        string_format(log, (string_address)"descriptors %p\n", (positive)count);
        return null;
}

static b32 build_vbmeta_info(string_address path)
{
        build_mapped image;
        vbmeta_header h;
        string_address reason;

        if (!build_map_file(path, address_of image))
        {
                string_format(log_error, (string_address)"vbmeta-info: %s cannot be read, or is empty\n", path);
                return 1;
        }
        reason = vbmeta_read(address_of image, address_of h);
        if (reason)
        {
                string_format(log_error, (string_address)"vbmeta-info: %s is not a vbmeta image: %s\n", path, reason);
                build_unmap(address_of image);
                return 1;
        }
        string_format(log, (string_address)"header_version %p.%p\n", (positive)h.major, (positive)h.minor);
        string_format(log, (string_address)"algorithm %s (%p)\n", vbmeta_algorithm_name(h.algorithm), (positive)h.algorithm);
        string_format(log, (string_address)"authentication_data_block_size %p\nauxiliary_data_block_size %p\n", (positive)h.auth_size,
                      (positive)h.aux_size);
        string_format(log, (string_address)"rollback_index %p\nrollback_index_location %p\n", (positive)h.rollback_index,
                      (positive)h.rollback_location);
        string_format(log, (string_address)"flags %p%s%s\n", (positive)h.flags,
                      h.flags & VBMETA_HASHTREE_DISABLED ? " hashtree_disabled" : "",
                      h.flags & VBMETA_VERIFICATION_DISABLED ? " verification_disabled" : "");
        string_format(log, (string_address)"release_string ");
        vbmeta_say(h.release, string_length((string_address)h.release));
        string_format(log, (string_address)"\n");
        reason = vbmeta_descriptors(address_of image, address_of h);
        log_flush();
        build_unmap(address_of image);
        if (reason)
        {
                string_format(log_error, (string_address)"vbmeta-info: %s: %s\n", path, reason);
                return 1;
        }
        return 0;
}
