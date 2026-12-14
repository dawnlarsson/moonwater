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
*/

//      usbfs's requests, from linux/usbdevice_fs.h: _IOR('U', 15, unsigned)
//      and _IOWR('U', 2, struct usbdevfs_bulktransfer) on a 64-bit machine,
//      whose transfer is three 32-bit words, padding and a pointer.
#define FASTBOOT_CLAIM 0x8004550fu
#define FASTBOOT_BULK 0xc0185502u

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

static fn fastboot_put_hex8(p8 address_to room, p32 value)
{
        for (positive at = 0; at < 8; at++)
                room[at] = (p8)"0123456789abcdef"[(value >> (28 - 4 * at)) & 15];
}

//      Sends a command, then reads until it ends. Returns 0 on OKAY, the
//      size the bootloader takes on DATA (download only), -1 on FAIL or a
//      lost device. A bootloader that is busy (an erase, a flash) says INFO
//      as it goes, and a minute of silence is a bootloader that has hung.
static bipolar fastboot_answer(fastboot_link address_to phone, string_address command, bool print_value);

static bipolar fastboot_command(fastboot_link address_to phone, string_address command, bool print_value)
{
        positive length = string_length(command);

        if (fastboot_transfer(phone, phone->out, (address_any)command, length, 10000) != (bipolar)length)
        {
                string_format(log_error, "fastboot: the phone did not take '%s'\n", command);
                return -1;
        }
        return fastboot_answer(phone, command, print_value);
}

static bipolar fastboot_answer(fastboot_link address_to phone, string_address command, bool print_value)
{
        p8 answer[257];

        for (;;)
        {
                bipolar got = fastboot_transfer(phone, phone->in, answer, 256, 60000);
                if (got < 4)
                {
                        string_format(log_error, "fastboot: no answer to '%s'\n", command);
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
                        if (print_value)
                                string_format(log, "%s\n", rest);
                        return 0;
                }
                if (!memory_compare(answer, "DATA", 4))
                {
                        bool good;
                        p32 size = fastboot_hex(rest, address_of good);
                        return good ? (bipolar)size : -1;
                }
                string_format(log_error, "fastboot: '%s' failed: %s\n", command, rest);
                return -1;
        }
}

static bipolar fastboot_download(fastboot_link address_to phone, string_address path)
{
        build_mapped file;
        p8 command[18] = "download:";

        if (!build_map_file(path, address_of file))
        {
                string_format(log_error, "fastboot: cannot read %s\n", path);
                return -1;
        }
        if (file.size > 0xffffffffu)
        {
                string_format(log_error, "fastboot: %s is more than a download holds\n", path);
                return -1;
        }
        fastboot_put_hex8(command + 9, (p32)file.size);
        command[17] = 0;
        bipolar taken = fastboot_command(phone, (string_address)command, false);
        if (taken != (bipolar)file.size)
        {
                string_format(log_error, "fastboot: the phone would not take %s (%p bytes)\n", path, file.size);
                return -1;
        }
        //      In MiB pieces: usbfs holds 16 MiB of transfers in flight by
        //      default, and a piece is all a bulk write needs to keep a
        //      USB 2 bootloader busy.
        for (positive sent = 0; sent < file.size;)
        {
                positive piece = file.size - sent < 1048576 ? file.size - sent : 1048576;
                if (fastboot_transfer(phone, phone->out, file.bytes + sent, piece, 30000) != (bipolar)piece)
                {
                        string_format(log_error, "fastboot: sending %s stopped at %p bytes\n", path, sent);
                        return -1;
                }
                sent += piece;
        }
        return fastboot_answer(phone, (string_address)command, false) == 0 ? 0 : -1;
}

static b32 build_fastboot(string_address device, string_address interface, string_address out, string_address in,
                          string_address command, string_address file)
{
        fastboot_link phone;
        bool good_interface, good_out, good_in;
        p32 number = fastboot_hex(interface, address_of good_interface);

        phone.out = fastboot_hex(out, address_of good_out);
        phone.in = fastboot_hex(in, address_of good_in);
        if (!good_interface || !good_out || !good_in || (phone.out & 0x80) || !(phone.in & 0x80))
                return build_die("fastboot: the interface and endpoints are hex: an out endpoint, then an in one (80 set)");
        phone.fd = system_open_at(AT_FDCWD, device, O_RDWR | O_CLOEXEC);
        if (phone.fd < 0)
        {
                string_format(log_error, "fastboot: cannot open %s\n", device);
                return 1;
        }
        if ((bipolar)system_call_3(syscall(ioctl), (positive)phone.fd, FASTBOOT_CLAIM, (positive)address_of number) < 0)
        {
                string_format(log_error, "fastboot: %s's interface %s is someone else's\n", device, interface);
                system_close(phone.fd);
                return 1;
        }
        bipolar status = file && file[0] ? fastboot_download(address_of phone, file) : 0;
        if (status == 0)
                status = fastboot_command(address_of phone, command, !memory_compare(command, "getvar:", 7));
        //      A reboot answers OKAY and is gone, or is gone first: either way
        //      it went.
        if (status < 0 && !memory_compare(command, "reboot", 6))
                status = 0;
        log_flush();
        system_close(phone.fd);
        return status == 0 ? 0 : 1;
}
