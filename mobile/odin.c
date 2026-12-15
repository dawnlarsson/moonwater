/*
        Samsung's download side, the Odin 3 protocol: what a Samsung phone in
        Download Mode takes its images with, as fastboot.c is what a fastboot
        phone takes them with. (mobile/odin.c: src/build/build.c includes it,
        so it is ./build's.)

            build odin <usb device> <interface[:alt]> <out endpoint> <in endpoint> info
            build odin <usb device> <interface[:alt]> <out endpoint> <in endpoint> pit <out file>
            build odin <usb device> <interface[:alt]> <out endpoint> <in endpoint> flash <partition> <file>
            build odin <usb device> <interface[:alt]> <out endpoint> <in endpoint> reboot

        mobile/phone.sh finds the phone in sysfs: a Samsung (vendor 04e8) whose
        interface is the CDC data class (0a) with two bulk endpoints, and
        passes that interface number, its alternate setting (zero when the
        phone has one setting), the two endpoints in hex as sysfs spells them,
        and the device node /dev/bus/usb/BBB/DDD. Linux's usbfs does the rest,
        through usbfs ioctls (the ones fastboot.c uses, and the ones that let a
        kernel driver go), so the machine needs no Samsung tools. Before the
        interface is claimed, whatever kernel driver is bound to it is let go:
        cdc_acm, which Samsung's Download Mode is, and with it the tty
        ModemManager may hold. The run does not bind it again: a phone that
        reboots re-enumerates with its own drivers, and one that stays in
        Download Mode is not given a serial port it would only be probed on.

        The exchange is Heimdall's (github.com/Benjamin-Dobell/Heimdall):
        BridgeManager.cpp for the order of the packets and the zero-length
        transfers that go with them, the *Packet.h files for the words, and
        libpit's PitData and PitEntry for the PIT's layout.

        Every command begins with the handshake: "ODIN" is sent and "LOKE"
        comes back. A session then begins, and the phone answers with one
        word. Each packet after that is 1024 bytes, its words little-endian:
        a type word (0x64 session, 0x65 PIT, 0x66 file transfer, 0x67 end of
        session), a request word, and up to six more. The phone answers with 8
        bytes, the type and one word. The PIT comes in parts of up to 500 bytes,
        each asked for by a packet. A file goes in sequences of parts, each
        part answered by 0x00 and its index in the sequence, and each sequence
        closed by an end packet that names the partition's destination (the
        phone's partition, or the modem's for a PIT entry whose binary type is
        1), the sequence's bytes, the PIT entry's device type and, for the
        phone, its identifier.

        The begin word asks for the protocol version the phone speaks, and the
        answer carries that version in its high half (the low half is two bytes
        Samsung has not named). Version 0 and 1 keep the 128 KiB parts. Version
        2 and up are answered by asking for 1 MiB parts at once, which the phone
        must accept with zero. Heimdall sends a zero begin word and reads any
        non-zero answer as "larger parts"; the begin word and the version
        reading here are Thor's.
*/

//      The ioctl that sets an interface's alternate setting: _IOR('U', 4, the
//      two words of struct usbdevfs_setinterface).
#define ODIN_SETINTERFACE 0x80085504u

//      Taking the interface away from its kernel driver, from
//      linux/usbdevice_fs.h of Linux 7.4. DISCONNECT_CLAIM does the release
//      and the claim in one call: _IOR('U', 27, struct usbdevfs_disconnect_claim),
//      an interface, flags and a 256-byte driver name, 264 bytes. Kernels
//      without it answer ENOTTY, and take DISCONNECT instead, which usbfs only
//      reaches through USBDEVFS_IOCTL: _IOWR('U', 18, struct usbdevfs_ioctl),
//      naming the interface and the code, _IO('U', 22). DISCONNECT answers
//      ENODATA when no driver is bound, which is not an error.
#define ODIN_DISCONNECT_CLAIM 0x8108551bu
#define ODIN_IOCTL 0xc0105512u
#define ODIN_DISCONNECT 0x5516u

//      A stalled endpoint's halt is cleared with CLEAR_HALT (an endpoint
//      address), and the device is reset with RESET, both from the same header.
#define ODIN_CLEAR_HALT 0x80045515u
#define ODIN_RESET 0x5514u

typedef struct odin_disconnect_claim
{
        p32 interface, flags;
        p8 driver[256];
} odin_disconnect_claim;

typedef struct odin_usbfs_ioctl
{
        p32 interface, code;
        p64 data;
} odin_usbfs_ioctl;

//      The packets' type words, from Heimdall's ControlPacket and the
//      ResponsePacket types, with the requests under each.
#define ODIN_TYPE_SESSION 0x64u
#define ODIN_TYPE_PIT 0x65u
#define ODIN_TYPE_FILE 0x66u
#define ODIN_TYPE_END 0x67u
#define ODIN_TYPE_PART 0x00u

#define ODIN_SESSION_BEGIN 0u
#define ODIN_SESSION_TOTAL 2u
#define ODIN_SESSION_PART_SIZE 5u
#define ODIN_PIT_DUMP 1u
#define ODIN_PIT_PART 2u
#define ODIN_PIT_END 3u
#define ODIN_FILE_FLASH 0u
#define ODIN_FILE_PART 2u
#define ODIN_FILE_END 3u
#define ODIN_END_SESSION 0u
#define ODIN_END_REBOOT 1u

//      The destinations in an end packet, and the binary types a PIT entry
//      has: 0 is the application processor's partition, 1 the modem's.
#define ODIN_TO_PHONE 0u
#define ODIN_TO_MODEM 1u
#define ODIN_BINARY_AP 0u
#define ODIN_BINARY_CP 1u

//      Sizes of the packets, and the PIT's layout (libpit: a 28-byte header,
//      then 132-byte entries, each a binary type, a device type, an
//      identifier, four words, the file's offset and size, and three 32-byte
//      names with the partition's first).
#define ODIN_CONTROL 1024u
#define ODIN_ANSWER 8u
#define ODIN_PIT_PART_MAX 500u
#define ODIN_PIT_MAGIC 0x12349876u
#define ODIN_PIT_HEADER 28u
#define ODIN_PIT_ENTRY 132u
#define ODIN_PIT_NAME 36u
#define ODIN_PIT_NAME_LEN 32u

//      Timeouts in milliseconds: Heimdall's defaults for a packet and a part,
//      the 100 of its zero-length transfers, and the sequence end's, which
//      takes two minutes once the phone has a larger part. The session end
//      and the reboot are waited for five seconds, as Thor's reads wait; three
//      seconds has been seen to miss a session end on newer phones.
#define ODIN_HANDSHAKE_MS 1000u
#define ODIN_MS 3000u
#define ODIN_END_MS 5000u
#define ODIN_EMPTY_MS 100u
#define ODIN_SEQUENCE_MS 30000u
#define ODIN_SEQUENCE_MS_LARGE 120000u

//      The protocol version the begin word asks for: the largest, so the phone
//      answers with the version it speaks (Thor sends the same). A version of
//      two or more gets 1 MiB parts.
#define ODIN_PROTOCOL_MAX 0x7fffffffu
#define ODIN_VERSION_LARGE 2u

//      Parts and the parts a sequence holds for each: 128 KiB and 240, which is
//      30 MiB a sequence, as Thor sends them, when the phone keeps its own part
//      size, and 1 MiB and 30, also 30 MiB, when it takes a larger one. A
//      sequence's end is answered once the phone has written the sequence, so
//      a 30 MiB sequence leaves more of the end wait for that write than a 100
//      MiB one does. A part that the phone refuses is sent again up to four
//      more times.
#define ODIN_PART_SMALL 131072u
#define ODIN_PARTS_SMALL 240u
#define ODIN_PART_LARGE 1048576u
#define ODIN_PARTS_LARGE 30u
#define ODIN_PART_RETRIES 4u

//      Heimdall's pause after the session begins, whatever the answer, and
//      the retries its bulk transfers make when one fails: five more tries,
//      each after a wait of 250 ms times the number of the try.
#define ODIN_BEGIN_WAIT_NS 3000000000u
#define ODIN_BULK_RETRIES 5u
#define ODIN_BULK_WAIT_NS 250000000u

//      Zero-length transfers that go before a packet and after it.
#define ODIN_EMPTY_BEFORE 1u
#define ODIN_EMPTY_AFTER 2u

//      What the session's begin said, and the part size and sequence it
//      gave. The part and sequence are what the phone's answer picks.
typedef struct odin_session
{
        p32 answer;
        positive part, parts, sequence_ms;
} odin_session;

//      The PIT the phone sent, in memory it was mapped into.
typedef struct odin_pit
{
        p8 address_to bytes;
        positive size;
} odin_pit;

//      The PIT entry a partition is flashed to: a modem's takes no identifier.
typedef struct odin_target
{
        bool modem;
        p32 device, identifier;
} odin_target;

//      Odin's transfers are fastboot's: the same usbfs bulk transfer, and the
//      same link (fd, and the endpoints the phone was given). Their names are
//      fastboot's, and the calls are the same.

//      A zero-length transfer, which the phone reads as a packet of its own.
//      Out, it is a zero-length write. In, Heimdall reads one byte, because
//      WinUSB ignores a read of length zero, and the same read is made here.
//      Heimdall does not check its result either, and a phone that takes it
//      or not carries on the same.
static fn odin_empty(fastboot_link address_to phone, p32 endpoint)
{
        p8 scratch[1];
        positive length = (endpoint & 0x80) ? 1 : 0;

        (void)fastboot_transfer(phone, endpoint, scratch, length, ODIN_EMPTY_MS);
}

//      Writes data as usbfs transfers, a megabyte at a time as fastboot's are.
//      The result is the bytes sent, or the negative errno that stopped it.
static bipolar odin_write(fastboot_link address_to phone, p8 address_to data, positive length, p32 milliseconds)
{
        positive done = 0;

        while (done < length)
        {
                positive piece = length - done < FASTBOOT_PIECE ? length - done : FASTBOOT_PIECE;
                bipolar sent = fastboot_transfer(phone, phone->out, data + done, piece, milliseconds);

                if (sent <= 0 || (positive)sent > piece)
                        return sent < 0 ? sent : -EIO;
                done += (positive)sent;
        }
        return (bipolar)done;
}

//      Clears the halt a stalled endpoint is left in. Until the halt is
//      cleared, every transfer on the endpoint stalls the same way, so a retry
//      that is not preceded by this can only fail again (Heimdall forks do
//      the same before they resend).
static bipolar odin_clear_halt(fastboot_link address_to phone, p32 endpoint)
{
        p32 which = endpoint;

        return (bipolar)system_call_3(syscall(ioctl), (positive)phone->fd, ODIN_CLEAR_HALT, (positive)address_of which);
}

//      A bulk write that is tried again when it fails, as Heimdall's
//      SendBulkTransfer does: the whole data is sent again, after the wait
//      for that try. A stall clears its halt first. Sending stops at the first
//      try that works.
static bool odin_send_bulk(fastboot_link address_to phone, p8 address_to data, positive length, p32 milliseconds)
{
        bipolar sent = 0;

        for (positive attempt = 0; attempt <= ODIN_BULK_RETRIES; attempt++)
        {
                if (attempt > 0)
                        process_nap_ns(ODIN_BULK_WAIT_NS * attempt);
                sent = odin_write(phone, data, length, milliseconds);
                if (sent == (bipolar)length)
                        return true;
                if (sent == -EPIPE)
                        (void)odin_clear_halt(phone, phone->out);
        }
        return false;
}

//      A bulk read that is tried again when it fails, as Heimdall's
//      ReceiveBulkTransfer does, with the same halt clearing on a stall. It
//      returns what the last try returned: the bytes read, or a negative errno.
static bipolar odin_receive(fastboot_link address_to phone, p8 address_to data, positive length, p32 milliseconds)
{
        bipolar got = fastboot_transfer(phone, phone->in, data, length, milliseconds);

        for (positive attempt = 1; got < 0 && attempt <= ODIN_BULK_RETRIES; attempt++)
        {
                if (got == -EPIPE)
                        (void)odin_clear_halt(phone, phone->in);
                process_nap_ns(ODIN_BULK_WAIT_NS * attempt);
                got = fastboot_transfer(phone, phone->in, data, length, milliseconds);
        }
        return got;
}

//      Writes data as one transfer, with the zero-length transfers that go
//      before it or after it.
static bool odin_send(fastboot_link address_to phone, address_any data, positive length, p32 milliseconds,
                      positive empties)
{
        if (empties & ODIN_EMPTY_BEFORE)
                odin_empty(phone, phone->out);
        if (!odin_send_bulk(phone, data, length, milliseconds))
                return false;
        if (empties & ODIN_EMPTY_AFTER)
                odin_empty(phone, phone->out);
        return true;
}

//      A control packet: 1024 bytes, the type and request words, and six
//      more (null for zeros). Its zero-length transfers are the caller's.
static bool odin_control(fastboot_link address_to phone, p32 type, p32 request, p32 address_to words,
                         positive empties)
{
        p8 packet[ODIN_CONTROL];

        memory_fill(packet, 0, sizeof packet);
        build_put32(packet, type);
        build_put32(packet + 4, request);
        for (positive at = 0; at < 6; at++)
                build_put32(packet + 8 + 4 * at, words ? words[at] : 0);
        return odin_send(phone, packet, ODIN_CONTROL, ODIN_MS, empties);
}

//      What the phone's refusal names. These are the codes a bootloader sends
//      when it will not write a partition (Thor names them the same way, from
//      its OdinFailCheck), and any other code is given as a number alone.
static string_address odin_refusal_name(b32 code)
{
        switch (code)
        {
        case -2: return (string_address)"WP";
        case -3: return (string_address)"Erase";
        case -4: return (string_address)"Write";
        case -5: return (string_address)"Auth";
        case -6: return (string_address)"Size";
        case -7: return (string_address)"Ext4";
        default: return (string_address)"unnamed";
        }
}

//      What a refusal means for the user. Auth is the one users meet: the
//      bootloader would not take the file's signature. The phone's own screen
//      says why (see the message), and this program does not get past it.
static string_address odin_refusal_cause(b32 code)
{
        switch (code)
        {
        case -2: return (string_address)"The phone's bootloader has the partition write-protected. Nothing was written to it";
        case -3: return (string_address)"The phone's bootloader could not erase the partition before the write. Try again once; if it repeats, the phone's storage needs a look";
        case -4: return (string_address)"The phone's storage refused the write. Try again once; if it repeats, the phone's storage needs a look";
        case -5: return (string_address)"The bootloader refused the file's signature. Either the file is for another model, or it is an older build than the phone's rollback counter (the RP SWREV line in Download Mode), or the phone's own lock refuses a file that is not Samsung's: its screen says 'Custom binary blocked by FRP lock' or 'OEM lock'. This program does not change either lock or the rollback counter, so use the firmware for this model at the build the phone has or a newer one";
        case -6: return (string_address)"The file does not fit the partition the phone's PIT gives it. Check that the file is for this model, and the partition name";
        case -7: return (string_address)"The partition's filesystem check failed on the phone's side. Check that the file is the image for this partition";
        default: return (string_address)"The phone gave no name for the code: its screen shows the reason";
        }
}

//      The phone refused a packet: 0xFF where the type word goes, and the code
//      after it, signed. What was asked for is named, with the code and what
//      it means, so the user sees the phone's reason and not a type mismatch.
static fn odin_refused(p8 address_to packet, string_address what)
{
        b32 code = (b32)build_le32(packet + 4);
        p8 shown[19];

        string_format(log_error, (string_address)"odin: %s: the phone refused it with code %s (%s). %s\n", what,
                      build_hex_number((positive)(p32)code, 8, shown), odin_refusal_name(code), odin_refusal_cause(code));
}

//      The phone's answer: 8 bytes, a type word that must be the one asked
//      for, then one word, which is copied to word. A refusal is named with
//      its code. A failure that is not a refusal is said on stderr, and the
//      caller decides whether to ask again.
static bool odin_answer(fastboot_link address_to phone, p32 type, p32 milliseconds, p32 address_to word,
                        string_address what)
{
        p8 packet[ODIN_ANSWER];
        bipolar got = odin_receive(phone, packet, ODIN_ANSWER, milliseconds);
        p32 answered;

        if (got != (bipolar)ODIN_ANSWER)
        {
                string_format(log_error, (string_address)"odin: %s: the phone did not answer in %p ms\n", what,
                              (positive)milliseconds);
                return false;
        }
        if (packet[0] == 0xff)
        {
                odin_refused(packet, what);
                return false;
        }
        answered = build_le32(packet);
        if (answered != type)
        {
                p8 seen[19], want[19];

                string_format(log_error, (string_address)"odin: %s: the phone answered with type %s, not %s\n", what,
                              build_hex_number(answered, 8, seen), build_hex_number(type, 8, want));
                return false;
        }
        *word = build_le32(packet + 4);
        return true;
}

//      ODIN goes out, as Heimdall's handshake does: its send is tried again as
//      its bulk writes are. A port that still refuses it after that is reset
//      once, since some USB 3 hosts leave a device in a state that only a
//      reset clears, and it is sent again. The reply is read into seven bytes,
//      so a longer one is refused, and only the four bytes LOKE are accepted;
//      that read is not retried.
static bool odin_handshake(fastboot_link address_to phone)
{
        p8 hello[4] = {'O', 'D', 'I', 'N'};
        p8 reply[7];
        bipolar got, result;

        if (!odin_send_bulk(phone, hello, 4, ODIN_HANDSHAKE_MS))
        {
                result = (bipolar)system_call_3(syscall(ioctl), (positive)phone->fd, ODIN_RESET, 0);
                if (result < 0)
                {
                        string_format(log_error, (string_address)"odin: the phone did not take the handshake, and the device would not reset (errno %p). Plug the phone in again, through a direct port, and try again\n",
                                      (positive)(-result));
                        return false;
                }
                if (!odin_send_bulk(phone, hello, 4, ODIN_HANDSHAKE_MS))
                {
                        string_format(log_error, (string_address)"odin: the phone did not take the handshake, even after a reset. Try another port, a USB 2.0 one if the computer has it and not through a hub, then plug the phone in again\n");
                        return false;
                }
        }
        got = fastboot_transfer(phone, phone->in, reply, 7, ODIN_HANDSHAKE_MS);
        if (got == 4 && !memory_compare(reply, "LOKE", 4))
                return true;
        string_format(log_error, (string_address)"odin: the phone did not answer the handshake with LOKE\n");
        return false;
}

//      Begins the session. The begin word asks for the largest protocol version,
//      and the answer's high half is the version the phone speaks. Below two,
//      the parts stay at 128 KiB, which is Heimdall's default. From two up, 1 MiB
//      parts are asked for, and the phone must accept them with zero.
static bool odin_begin(fastboot_link address_to phone, odin_session address_to session)
{
        p32 ask[6] = {ODIN_PROTOCOL_MAX}, size[6] = {ODIN_PART_LARGE};
        p32 accepted, version;

        if (!odin_control(phone, ODIN_TYPE_SESSION, ODIN_SESSION_BEGIN, ask, ODIN_EMPTY_AFTER) ||
            !odin_answer(phone, ODIN_TYPE_SESSION, ODIN_MS, address_of session->answer, (string_address)"session begin"))
                return false;
        //      Heimdall waits here whatever the answer is, before it asks for a
        //      part size. Its note that some devices take up to two minutes to
        //      answer is for that wait, so the user can read it. The wait is at
        //      the same point here, so the packets come with the same gaps.
        process_nap_ns(ODIN_BEGIN_WAIT_NS);
        session->part = ODIN_PART_SMALL;
        session->parts = ODIN_PARTS_SMALL;
        session->sequence_ms = ODIN_SEQUENCE_MS;
        version = session->answer >> 16;
        if (version < ODIN_VERSION_LARGE)
                return true;
        if (!odin_control(phone, ODIN_TYPE_SESSION, ODIN_SESSION_PART_SIZE, size, ODIN_EMPTY_AFTER) ||
            !odin_answer(phone, ODIN_TYPE_SESSION, ODIN_MS, address_of accepted, (string_address)"file part size"))
                return false;
        if (accepted != 0)
        {
                p8 answer[19];

                string_format(log_error, (string_address)"odin: the phone refused %p byte file parts, answering %s\n",
                              (positive)ODIN_PART_LARGE, build_hex_number(accepted, 8, answer));
                return false;
        }
        session->part = ODIN_PART_LARGE;
        session->parts = ODIN_PARTS_LARGE;
        session->sequence_ms = ODIN_SEQUENCE_MS_LARGE;
        return true;
}

//      Tells the phone the file's size, which the session totals in one
//      32-bit word, before anything else is sent.
static bool odin_total(fastboot_link address_to phone, p32 total)
{
        p32 words[6] = {total}, accepted;

        if (!odin_control(phone, ODIN_TYPE_SESSION, ODIN_SESSION_TOTAL, words, ODIN_EMPTY_AFTER) ||
            !odin_answer(phone, ODIN_TYPE_SESSION, ODIN_MS, address_of accepted, (string_address)"session total bytes"))
                return false;
        if (accepted != 0)
        {
                p8 answer[19];

                string_format(log_error, (string_address)"odin: the phone refused the session's total bytes, answering %s\n",
                              build_hex_number(accepted, 8, answer));
                return false;
        }
        return true;
}

//      Ends the session, and with reboot the phone too: Heimdall sends the end
//      and then the reboot, each answered.
static bool odin_end(fastboot_link address_to phone, bool reboot)
{
        p32 answer;

        if (!odin_control(phone, ODIN_TYPE_END, ODIN_END_SESSION, null, ODIN_EMPTY_AFTER) ||
            !odin_answer(phone, ODIN_TYPE_END, ODIN_END_MS, address_of answer, (string_address)"end of session"))
                return false;
        if (!reboot)
                return true;
        if (!odin_control(phone, ODIN_TYPE_END, ODIN_END_REBOOT, null, ODIN_EMPTY_AFTER) ||
            !odin_answer(phone, ODIN_TYPE_END, ODIN_END_MS, address_of answer, (string_address)"reboot"))
                return false;
        return true;
}

static fn odin_pit_free(odin_pit address_to pit)
{
        if (pit->bytes)
                memory_free(pit->bytes, pit->size);
        pit->bytes = null;
        pit->size = 0;
}

//      The PIT, read the way Heimdall reads it: a dump request that answers
//      the PIT's size, then one request a part, each answered by up to 500
//      bytes, and an end. The parts run until the size is reached, and the
//      zero-length transfer after the last one is read as Heimdall reads it.
static bool odin_pit_read(fastboot_link address_to phone, odin_pit address_to pit)
{
        p32 size, closing;
        positive at = 0;

        pit->bytes = null;
        pit->size = 0;
        if (!odin_control(phone, ODIN_TYPE_PIT, ODIN_PIT_DUMP, null, ODIN_EMPTY_AFTER) ||
            !odin_answer(phone, ODIN_TYPE_PIT, ODIN_MS, address_of size, (string_address)"PIT size"))
                return false;
        if (size == 0)
        {
                string_format(log_error, (string_address)"odin: the phone says its PIT is empty\n");
                return false;
        }
        pit->bytes = memory_checked(size);
        if (!pit->bytes)
        {
                string_format(log_error, (string_address)"odin: no memory for a PIT of %p bytes\n", (positive)size);
                return false;
        }
        pit->size = size;
        for (p32 index = 0; at < pit->size; index++)
        {
                p32 part[6] = {index};
                positive ask = pit->size - at < ODIN_PIT_PART_MAX ? pit->size - at : ODIN_PIT_PART_MAX;
                bipolar got;

                if (!odin_control(phone, ODIN_TYPE_PIT, ODIN_PIT_PART, part, ODIN_EMPTY_AFTER))
                {
                        string_format(log_error, (string_address)"odin: the phone would not send PIT part %p\n", (positive)index);
                        return false;
                }
                got = odin_receive(phone, pit->bytes + at, ask, ODIN_MS);
                if (got <= 0)
                {
                        string_format(log_error, (string_address)"odin: PIT part %p did not arrive\n", (positive)index);
                        return false;
                }
                at += (positive)got;
                if (at == pit->size)
                        odin_empty(phone, phone->in);
        }
        if (!odin_control(phone, ODIN_TYPE_PIT, ODIN_PIT_END, null, ODIN_EMPTY_AFTER) ||
            !odin_answer(phone, ODIN_TYPE_PIT, ODIN_MS, address_of closing, (string_address)"PIT end"))
                return false;
        return true;
}

//      A PIT starts with its magic, and its entries must all fit in it. False
//      says why on stderr.
static bool odin_pit_check(odin_pit address_to pit)
{
        positive count;

        if (pit->size < ODIN_PIT_HEADER || build_le32(pit->bytes) != ODIN_PIT_MAGIC)
        {
                string_format(log_error, (string_address)"odin: the phone's PIT does not start with its magic\n");
                return false;
        }
        count = build_le32(pit->bytes + 4);
        if (count > (pit->size - ODIN_PIT_HEADER) / ODIN_PIT_ENTRY)
        {
                string_format(log_error, (string_address)"odin: the phone's PIT says %p entries and is %p bytes\n", count, pit->size);
                return false;
        }
        return true;
}

//      A name as a field holds it, copied to room with a zero after it.
//      Bytes that a terminal would not show come out as '?'.
static fn odin_name(p8 address_to field, p8 address_to room)
{
        positive at = 0;

        for (; at < ODIN_PIT_NAME_LEN && field[at]; at++)
                room[at] = field[at] >= 0x20 && field[at] < 0x7f ? field[at] : '?';
        room[at] = 0;
}

//      The entry whose name is name, the way libpit's FindEntry matches one: a
//      name of at least one character, equal up to the zero after it.
static p8 address_to odin_entry(odin_pit address_to pit, string_address name)
{
        positive length = string_length(name), count = build_le32(pit->bytes + 4);

        if (length == 0 || length >= ODIN_PIT_NAME_LEN)
                return null;
        for (positive i = 0; i < count; i++)
        {
                p8 address_to entry = pit->bytes + ODIN_PIT_HEADER + i * ODIN_PIT_ENTRY;

                if (!memory_compare(entry + ODIN_PIT_NAME, name, length) && entry[ODIN_PIT_NAME + length] == 0)
                        return entry;
        }
        return null;
}

//      What flashing an entry takes from it. An entry that is neither binary
//      type is refused, since Heimdall would send it as the application's.
static bool odin_target_of(p8 address_to entry, odin_target address_to target)
{
        p32 binary = build_le32(entry);

        if (binary != ODIN_BINARY_AP && binary != ODIN_BINARY_CP)
                return false;
        target->modem = binary == ODIN_BINARY_CP;
        target->device = build_le32(entry + 4);
        target->identifier = build_le32(entry + 8);
        return true;
}

static fn odin_print_pit(odin_pit address_to pit)
{
        positive count = build_le32(pit->bytes + 4);

        string_format(log, (string_address)"pit: %p entries, %p bytes\n", count, pit->size);
        for (positive i = 0; i < count; i++)
        {
                p8 address_to entry = pit->bytes + ODIN_PIT_HEADER + i * ODIN_PIT_ENTRY;
                p8 name[ODIN_PIT_NAME_LEN + 1];
                p32 binary = build_le32(entry), device = build_le32(entry + 4);

                odin_name(entry + ODIN_PIT_NAME, name);
                string_format(log, (string_address)"  %p  %s  %s  %s\n", (positive)build_le32(entry + 8),
                              binary == ODIN_BINARY_AP ? "AP" : binary == ODIN_BINARY_CP ? "CP" : "?",
                              device == 0 ? "OneNAND" : device == 1 ? "FAT" : device == 2 ? "MMC" : device == 3 ? "All" : "?",
                              (string_address)name);
        }
        log_flush();
}

//      Sends one file part, and reads its answer, which is the part's index.
//      A part whose answer does not come, or is not an answer, is sent again,
//      up to the retries Heimdall allows. A refusal is not sent again: the
//      phone has said no, and a second copy gets the same no. A send that
//      fails is not retried either.
static bool odin_part(fastboot_link address_to phone, p8 address_to data, positive length, p32 index,
                      positive empties)
{
        for (positive attempt = 0; attempt <= ODIN_PART_RETRIES; attempt++)
        {
                p8 packet[ODIN_ANSWER];
                bipolar got;

                if (!odin_send(phone, data, length, ODIN_MS, empties))
                {
                        string_format(log_error, (string_address)"odin: sending file part %p failed\n", (positive)index);
                        return false;
                }
                got = odin_receive(phone, packet, ODIN_ANSWER, ODIN_MS);
                if (got != (bipolar)ODIN_ANSWER)
                        continue;
                if (packet[0] == 0xff)
                {
                        odin_refused(packet, (string_address)"file part");
                        return false;
                }
                if (build_le32(packet) == ODIN_TYPE_PART)
                {
                        p32 answered = build_le32(packet + 4);

                        if (answered == index)
                                return true;
                        string_format(log_error, (string_address)"odin: file part %p was answered as part %p\n", (positive)index,
                                      (positive)answered);
                        return false;
                }
        }
        string_format(log_error, (string_address)"odin: file part %p was not answered after %p tries\n", (positive)index,
                      (positive)(ODIN_PART_RETRIES + 1));
        return false;
}

//      Sends the file in sequences. Each sequence is announced with its byte
//      count (its last part is padded with zeros to a whole part), then its
//      parts, then its end packet. A part is sent from the file's own mapping
//      where it is whole, and from a stage of zeros where it runs past the end.
static bool odin_send_file(fastboot_link address_to phone, odin_session address_to session, build_mapped address_to file,
                           string_address name, odin_target address_to target)
{
        positive parts = (file->size + session->part - 1) / session->part;
        positive sequences = (parts + session->parts - 1) / session->parts;
        p8 address_to stage;
        p32 answered;
        bool ok = true;

        if (!odin_control(phone, ODIN_TYPE_FILE, ODIN_FILE_FLASH, null, ODIN_EMPTY_AFTER) ||
            !odin_answer(phone, ODIN_TYPE_FILE, ODIN_MS, address_of answered, (string_address)"file transfer"))
                return false;
        stage = memory_checked(session->part);
        if (!stage)
        {
                string_format(log_error, (string_address)"odin: no memory for a file part of %p bytes\n", session->part);
                return false;
        }
        for (positive sequence = 0; ok && sequence < sequences; sequence++)
        {
                positive first = sequence * session->parts;
                positive count = parts - first < session->parts ? parts - first : session->parts;
                positive bytes = count * session->part;
                positive used = file->size - first * session->part < bytes ? file->size - first * session->part : bytes;
                positive done = (first + count) * session->part;
                bool last = sequence + 1 == sequences;
                p32 announce[6] = {(p32)bytes}, closing[6];

                ok = odin_control(phone, ODIN_TYPE_FILE, ODIN_FILE_PART, announce, ODIN_EMPTY_AFTER) &&
                     odin_answer(phone, ODIN_TYPE_FILE, ODIN_MS, address_of answered, (string_address)"file part sequence");
                for (positive index = 0; ok && index < count; index++)
                {
                        positive at = (first + index) * session->part;
                        p8 address_to data = file->bytes + at;

                        if (file->size - at < session->part)
                        {
                                memory_copy(stage, file->bytes + at, file->size - at);
                                memory_fill(stage + (file->size - at), 0, session->part - (file->size - at));
                                data = stage;
                        }
                        ok = odin_part(phone, data, session->part, (p32)index, index == 0 ? 0 : ODIN_EMPTY_BEFORE);
                }
                if (ok)
                {
                        if (target->modem)
                        {
                                closing[0] = ODIN_TO_MODEM;
                                closing[1] = (p32)used;
                                closing[2] = 0;
                                closing[3] = target->device;
                                closing[4] = last;
                                closing[5] = 0;
                        }
                        else
                        {
                                closing[0] = ODIN_TO_PHONE;
                                closing[1] = (p32)used;
                                closing[2] = 0;
                                closing[3] = target->device;
                                closing[4] = target->identifier;
                                closing[5] = last;
                        }
                        ok = odin_control(phone, ODIN_TYPE_FILE, ODIN_FILE_END, closing, ODIN_EMPTY_BEFORE | ODIN_EMPTY_AFTER) &&
                             odin_answer(phone, ODIN_TYPE_FILE, session->sequence_ms, address_of answered,
                                         (string_address)"end of a file sequence");
                }
                if (ok)
                        string_format(log_error, (string_address)"odin: %s, %p of %p bytes\n", name,
                                      done < file->size ? done : file->size, file->size);
        }
        memory_free(stage, session->part);
        return ok;
}

//      The flash: the file's size is told first, then the PIT is read and
//      the partition found in it, and the file goes to the entry. The
//      partition must be an entry of the phone's own PIT, and the file must
//      fit the 32-bit total.
static bool odin_flash(fastboot_link address_to phone, odin_session address_to session, string_address name,
                       string_address path)
{
        build_mapped file;
        odin_pit pit = {null, 0};
        odin_target target;
        p8 address_to entry;
        bool ok = false;

        if (!build_map_file(path, address_of file))
        {
                string_format(log_error, (string_address)"odin: cannot read %s, or it is empty\n", path);
                return false;
        }
        if (file.size > 0xffffffffu)
        {
                string_format(log_error, (string_address)"odin: %s is %p bytes, more than a session totals (4 GiB)\n", path, file.size);
                build_unmap(address_of file);
                return false;
        }
        if (odin_total(phone, (p32)file.size) && odin_pit_read(phone, address_of pit) && odin_pit_check(address_of pit))
        {
                entry = odin_entry(address_of pit, name);
                if (!entry)
                        string_format(log_error, (string_address)"odin: the phone's PIT has no partition %s\n", name);
                else if (!odin_target_of(entry, address_of target))
                        string_format(log_error, (string_address)"odin: partition %s has a binary type that is neither AP nor CP\n", name);
                else
                        ok = odin_send_file(phone, session, address_of file, name, address_of target);
        }
        odin_pit_free(address_of pit);
        build_unmap(address_of file);
        return ok;
}

//      The interface argument: a hex interface number and, after a colon, the
//      hex alternate setting the phone's endpoints are in. Without a colon the
//      setting is zero.
static bool odin_interface(string_address text, p32 address_to number, p32 address_to alt)
{
        p8 head[9];
        positive split = 0;
        bool good;

        while (text[split] && text[split] != ':' && split < sizeof head - 1)
                split++;
        if (text[split] && text[split] != ':')
                return false;
        memory_copy(head, text, split);
        head[split] = 0;
        *number = fastboot_hex((string_address)head, address_of good);
        if (!good)
                return false;
        if (!text[split])
        {
                *alt = 0;
                return true;
        }
        *alt = fastboot_hex(text + split + 1, address_of good);
        return good;
}

//      Takes the interface, letting its kernel driver go first: the driver is
//      cdc_acm for Samsung's Download Mode, and the release takes ModemManager's
//      tty with it. DISCONNECT_CLAIM does both where the kernel has it. Older
//      kernels answer ENOTTY to it, and get DISCONNECT, where ENODATA (no
//      driver bound) is fine, and then the plain claim. Returns zero, or the
//      negative errno that stopped it.
static bipolar odin_take(fastboot_link address_to phone, p32 number)
{
        odin_disconnect_claim claim;
        odin_usbfs_ioctl detach;
        bipolar result;

        memory_fill(address_of claim, 0, sizeof claim);
        claim.interface = number;
        result = (bipolar)system_call_3(syscall(ioctl), (positive)phone->fd, ODIN_DISCONNECT_CLAIM,
                                        (positive)address_of claim);
        if (result != -ENOTTY)
                return result;
        memory_fill(address_of detach, 0, sizeof detach);
        detach.interface = number;
        detach.code = ODIN_DISCONNECT;
        result = (bipolar)system_call_3(syscall(ioctl), (positive)phone->fd, ODIN_IOCTL, (positive)address_of detach);
        if (result < 0 && result != -ENODATA)
                return result;
        return (bipolar)system_call_3(syscall(ioctl), (positive)phone->fd, FASTBOOT_CLAIM, (positive)address_of number);
}

//      The errno's name, for the messages that name it.
static string_address odin_errno_name(bipolar error)
{
        switch (-error)
        {
        case EBUSY: return (string_address)"EBUSY";
        case ENODEV: return (string_address)"ENODEV";
        case ENOENT: return (string_address)"ENOENT";
        case EINVAL: return (string_address)"EINVAL";
        case EHOSTUNREACH: return (string_address)"EHOSTUNREACH";
        case EPROTO: return (string_address)"EPROTO";
        case EPIPE: return (string_address)"EPIPE";
        case ENOMEM: return (string_address)"ENOMEM";
        default: return (string_address)"unnamed";
        }
}

//      What the errno usually means for the phone and the host, and what to
//      do about it. The messages end with it.
static string_address odin_errno_cause(bipolar error)
{
        switch (-error)
        {
        case EBUSY: return (string_address)"Another program has the interface open through usbfs, or a kernel driver is still bound to it. Stop that program, unplug the phone and plug it in again, then try again";
        case ENOENT:
        case EINVAL: return (string_address)"The phone has no such interface or alternate setting: it changed mode after it was found, or its row in mobile/phones names the wrong interface. Plug it in again, and check that row if this repeats";
        case ENODEV: return (string_address)"The phone went away while its interface was being set up. Unplug it and plug it in again";
        case EHOSTUNREACH: return (string_address)"The phone is not configured: it is suspended, or still starting. Plug it in again and try again";
        case EPROTO: return (string_address)"A protocol error on the control transfer: a bad cable, hub or port, or the phone reset in the middle. Use a direct port and a data cable, and plug it in again";
        case EPIPE: return (string_address)"The phone stalled the request: it does not take this interface setting";
        case ENOMEM: return (string_address)"The host has no memory or USB bandwidth for this interface setting";
        default: return (string_address)"The kernel refused the request. Plug the phone in again and try again; the kernel log (dmesg) shows what it saw";
        }
}

//      Says that an interface would not be claimed, with the errno and what
//      it usually means.
static fn odin_claim_failed(string_address device, string_address interface, bipolar error)
{
        string_format(log_error, (string_address)"odin: cannot claim interface %s of %s (errno %p, %s). %s\n", interface, device,
                      (positive)(-error), odin_errno_name(error), odin_errno_cause(error));
}

//      Says that an alternate setting would not be set, with the errno and
//      what it usually means. The setting is named, so the message says which.
static fn odin_setting_failed(string_address device, string_address interface, p32 alt, bipolar error)
{
        string_format(log_error, (string_address)"odin: cannot set interface %s of %s to alternate setting %p (errno %p, %s). %s\n",
                      interface, device, (positive)alt, (positive)(-error), odin_errno_name(error),
                      odin_errno_cause(error));
}

//      Opens the phone's device node, takes the interface and sets its
//      alternate setting. False says why on stderr, and the node is closed.
static bool odin_open(fastboot_link address_to phone, string_address device, string_address interface, p32 number,
                      p32 alt)
{
        p32 setting[2] = {number, alt};
        bipolar result;

        phone->fd = system_open_at(AT_FDCWD, device, O_RDWR | O_CLOEXEC);
        if (phone->fd < 0)
        {
                string_format(log_error, (string_address)"odin: cannot open %s (errno %p): the phone is gone, or this user may not open it\n",
                              device, (positive)(-phone->fd));
                return false;
        }
        result = odin_take(phone, number);
        if (result < 0)
        {
                odin_claim_failed(device, interface, result);
                system_close(phone->fd);
                return false;
        }
        result = (bipolar)system_call_3(syscall(ioctl), (positive)phone->fd, ODIN_SETINTERFACE, (positive)address_of setting);
        if (result < 0)
        {
                odin_setting_failed(device, interface, alt, result);
                system_close(phone->fd);
                return false;
        }
        return true;
}

typedef enum odin_command
{
        ODIN_INFO,
        ODIN_PIT_OUT,
        ODIN_FLASH,
        ODIN_REBOOT
} odin_command;

//      A phone takes the ODIN/LOKE handshake once each time it enters
//      Download Mode: a second program that sends it again gets no answer. So
//      every command after the first in one Download Mode visit starts with
//      the word resume, which skips the handshake and goes straight to the
//      session, as Heimdall's --resume does.
static b32 build_odin(string_address device, string_address interface, string_address out, string_address in,
                      string_address command, string_address argument, string_address file, string_address more)
{
        fastboot_link phone;
        odin_session session;
        odin_command kind;
        bool good_out, good_in, ok = false, resume = string_equals(command, (const_string)"resume");
        p32 number, alt;

        if (resume)
        {
                command = argument;
                argument = file;
                file = more;
        }
        else if (more)
                return build_die((string_address)"odin: only a command after resume takes that many arguments");
        if (!command)
                return build_die((string_address)"odin: resume is followed by the command: info, pit, flash or reboot");

        if (!odin_interface(interface, address_of number, address_of alt))
                return build_die((string_address)"odin: the interface is hex, with an optional :alternate setting after it");
        phone.out = fastboot_hex(out, address_of good_out);
        phone.in = fastboot_hex(in, address_of good_in);
        if (!good_out || !good_in || (phone.out & 0x80) || !(phone.in & 0x80))
                return build_die((string_address)"odin: the endpoints are hex: an out endpoint, then an in one (80 set)");
        if (string_equals(command, (const_string)"info"))
                kind = ODIN_INFO;
        else if (string_equals(command, (const_string)"pit"))
                kind = ODIN_PIT_OUT;
        else if (string_equals(command, (const_string)"flash"))
                kind = ODIN_FLASH;
        else if (string_equals(command, (const_string)"reboot"))
                kind = ODIN_REBOOT;
        else
                return build_die((string_address)"odin: the command is info, pit, flash or reboot");
        if ((kind == ODIN_INFO || kind == ODIN_REBOOT) && (argument || file))
                return build_die((string_address)"odin: info and reboot take no arguments");
        if ((kind == ODIN_PIT_OUT || kind == ODIN_FLASH) && (!argument || !argument[0]))
                return build_die(kind == ODIN_PIT_OUT ? (string_address)"odin: pit takes the file to write the PIT to"
                                                      : (string_address)"odin: flash takes a partition, and the file to flash");
        if (kind == ODIN_FLASH && (!file || !file[0]))
                return build_die((string_address)"odin: flash takes a partition, and the file to flash");
        if (kind == ODIN_PIT_OUT && file)
                return build_die((string_address)"odin: pit takes one file, the one to write the PIT to");

        if (!odin_open(address_of phone, device, interface, number, alt))
                return 1;

        if (!resume && !odin_handshake(address_of phone))
                ok = false;
        else if (!odin_begin(address_of phone, address_of session))
                ok = false;
        else if (kind == ODIN_REBOOT)
                ok = odin_end(address_of phone, true);
        else
        {
                if (kind == ODIN_INFO)
                {
                        odin_pit pit = {null, 0};
                        p8 answer[19];

                        string_format(log, (string_address)"odin: session answer %s: file parts of %p bytes, %p to a sequence\n",
                                      build_hex_number(session.answer, 8, answer), session.part, session.parts);
                        ok = odin_pit_read(address_of phone, address_of pit) && odin_pit_check(address_of pit);
                        if (ok)
                                odin_print_pit(address_of pit);
                        odin_pit_free(address_of pit);
                }
                else if (kind == ODIN_PIT_OUT)
                {
                        odin_pit pit = {null, 0};

                        ok = odin_pit_read(address_of phone, address_of pit) && odin_pit_check(address_of pit);
                        if (ok && !build_write_file(argument, (string_address)pit.bytes, pit.size))
                        {
                                string_format(log_error, (string_address)"odin: cannot write %s\n", argument);
                                ok = false;
                        }
                        if (ok)
                                string_format(log, (string_address)"odin: the PIT, %p bytes, is in %s\n", pit.size, argument);
                        odin_pit_free(address_of pit);
                }
                else
                        ok = odin_flash(address_of phone, address_of session, argument, file);
                //      Every session that began ends, with or without an error, and
                //      stays in Download Mode, so a flash can be looked at, retried, or
                //      rebooted by the reboot command.
                if (!odin_end(address_of phone, false))
                {
                        string_format(log_error, (string_address)"odin: the phone did not end the session\n");
                        ok = false;
                }
        }
        log_flush();
        system_close(phone.fd);
        return ok ? 0 : 1;
}
