/*
        A phone's logs, asked for over its USB cable.
        (mobile/console.c: src/build/build.c includes it, so it is ./build's.)

            build phonelog <usb device> <interface> <out endpoint> <in endpoint> <packet> <file> <seconds>

        Moonwater on a phone keeps the log of every start (the kernel's, the
        console's, and what pstore held) in a ring on its disk, and gives it
        over the second serial port of its USB gadget (src/sh/system.c, Logs).
        mobile/phone.sh finds that port's data interface in sysfs and names it
        here as fastboot's is named: its device node, its number and its two
        bulk endpoints, and the in endpoint's packet size (wMaxPacketSize, hex
        as sysfs spells it). The port is spoken to through usbfs, so the
        machine needs no serial driver (cdc_acm) for it, and one that has one
        bound there has it taken off first.

        usbfs gives nothing of a read that times out, so a read longer than a
        packet could lose what it had while it waited for the rest. Each read
        is one packet long. The gadget's serial function (u_serial) ends a
        run that empties its buffer on a whole packet with an empty one
        (req->zero), so a read can bring no bytes: that is the end of a run,
        not of the answer, and the next read goes on.

        A computer that stopped reading an answer part way (its time ran
        out, or it was stopped) leaves the rest of it on the port, and the
        phone's sender writes it as soon as anything reads again; the phone
        takes no new ask while that sender runs. So before the ask, what the
        port holds is read and dropped until it has been quiet for
        CONSOLE_QUIET_MS.

        The line "logs" asks for every record the phone has not been told was
        read. The answer is "moonwater-logs START", then frames "R START
        NUMBER FROM LENGTH" each followed by LENGTH bytes of text, then "E".
        The text goes into file in order, a line naming each start before its
        first text, and once the file is written and synced the phone is told
        how far it was read ("ack START NUMBER LENGTH"), so the next ask
        brings only what came after. What the port says before the answer
        (anything left from an earlier ask) is passed over.

        seconds is how long the phone may take to take the ask (its logs'
        port opens when Moonwater's keeper has it, which can be well after the
        gadget appears) and then to begin its answer. Once the answer has
        begun, it may be silent that long between two transfers before the
        ask is given up. Printed on stdout:
        START and the bytes written.
*/

//      How long the port must be quiet before the ask: longer than the
//      phone's sender takes between two records, and than its keeper takes
//      to see a finished sender gone (LIFELINE_POLL_NS in src/sh/system.c).
#define CONSOLE_QUIET_MS 1000u

typedef struct console_read
{
        p8 address_to buffer;
        positive room, have, at;
        bool started;
        p64 last_start, last_number, last_end;
        bool any;
        p64 current_start;
        bool start_said;
        bipolar file;
        positive written;
} console_read;

//      A number at text, up to a blank or the end of the line, and where it stopped.
static bool console_number(p8 address_to text, positive length, positive address_to at, p64 address_to value)
{
        positive from;

        while (*at < length && text[*at] == ' ')
                (*at)++;
        from = *at;
        while (*at < length && text[*at] >= '0' && text[*at] <= '9')
                (*at)++;
        return *at > from && build_digits(text + from, *at - from, 10, (p64)-1, value);
}

static bool console_write(console_read address_to read, const address_any bytes, positive length)
{
        if (system_write_all((positive)read->file, bytes, length) != length)
                return false;
        read->written += length;
        return true;
}

/*
        What has come so far, taken apart: 1 once the end is read, 0 for more
        to read, -1 for an answer that makes no sense or a file that would not
        take it.
*/
static b32 console_take(console_read address_to read)
{
        for (;;)
        {
                p8 address_to text = read->buffer + read->at;
                positive left = read->have - read->at;
                p8 address_to line_end = left ? (p8 address_to)memory_search(text, left, "\n", 1) : null;
                positive line;

                if (!line_end)
                        return 0;
                line = (positive)(line_end - text);
                if (!read->started)
                {
                        positive at = sizeof("moonwater-logs ") - 1;
                        p64 start;

                        if (line > at && !memory_compare(text, "moonwater-logs ", at) &&
                            console_number(text, line, address_of at, address_of start))
                                read->started = true;
                        read->at += line + 1;
                        continue;
                }
                if (line == 1 && text[0] == 'E')
                {
                        read->at += line + 1;
                        return 1;
                }
                if (line < 2 || text[0] != 'R')
                        return -1;
                {
                        positive at = 1;
                        p64 start, number, from, length;
                        p8 head[96];

                        if (!console_number(text, line, address_of at, address_of start) ||
                            !console_number(text, line, address_of at, address_of number) ||
                            !console_number(text, line, address_of at, address_of from) ||
                            !console_number(text, line, address_of at, address_of length) || at != line)
                                return -1;
                        if (left < line + 1 + length)
                                return 0;
                        if (!read->start_said || start != read->current_start)
                        {
                                string_address before = read->written ? "\n--- moonwater start " : "--- moonwater start ";
                                string_address after = start ? " ---\n" : " (held in memory: no logs partition) ---\n";
                                positive used = string_length(before);

                                memory_copy(head, before, used);
                                used += positive_into_string(head + used, (positive)start);
                                memory_copy(head + used, after, string_length(after));
                                used += string_length(after);
                                if (!console_write(read, head, used))
                                        return -1;
                                read->current_start = start;
                                read->start_said = true;
                        }
                        if (!console_write(read, text + line + 1, (positive)length))
                                return -1;
                        read->last_start = start;
                        read->last_number = number;
                        read->last_end = from + length;
                        read->any = true;
                        read->at += line + 1 + (positive)length;
                }
        }
}

static b32 build_phonelog(string_address device, string_address interface, string_address out, string_address in,
                          string_address packet_text, string_address path, string_address seconds_text)
{
        fastboot_link phone;
        bool good_interface, good_out, good_in, good_packet;
        p32 number = fastboot_hex(interface, address_of good_interface);
        p32 packet = fastboot_hex(packet_text, address_of good_packet) & 0x7ffu;
        p64 seconds = 0;
        console_read read;
        p64 began, now;
        bipolar result;
        b32 status = 0;
        positive stale = 0;

        phone.out = fastboot_hex(out, address_of good_out);
        phone.in = fastboot_hex(in, address_of good_in);
        if (!good_interface || !good_out || !good_in || (phone.out & 0x80) || !(phone.in & 0x80))
                return build_die((string_address)"phonelog: the interface and endpoints are hex: an out endpoint, then an in one (80 set)");
        if (!good_packet || !packet)
                return build_die((string_address)"phonelog: <packet> is the in endpoint's wMaxPacketSize, hex");
        if (!build_digits(seconds_text, string_length(seconds_text), 10, 0xffffffffu, address_of seconds) || !seconds)
                return build_die((string_address)"phonelog: <seconds> is how long the phone may take to answer, a count of seconds");
        phone.fd = system_open_at(AT_FDCWD, device, O_RDWR | O_CLOEXEC);
        if (phone.fd < 0)
        {
                fastboot_open_failed(device, (bipolar)phone.fd);
                return 1;
        }
        phone.chunk = FASTBOOT_PIECE;
        result = odin_take(address_of phone, number);
        if (result < 0)
        {
                fastboot_claim_failed(device, interface, result);
                system_close(phone.fd);
                return 1;
        }

        memory_zero(address_of read, sizeof read);
        read.room = (positive)packet * 2;
        read.buffer = memory_checked(read.room);
        if (!read.buffer)
        {
                system_close(phone.fd);
                return build_die((string_address)"phonelog: no memory for what the phone sends");
        }
        read.file = system_open_at_mode(AT_FDCWD, path, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0644);
        if (read.file < 0)
        {
                memory_free(read.buffer, read.room);
                system_close(phone.fd);
                return build_die((string_address)"phonelog: cannot write the log file");
        }

        //      What is left on the port from an answer no one finished reading.
        //      Empty packets bring nothing, so they do not end the quiet.
        began = system_clock_ns(HOST_CLOCK_BOOTTIME);
        for (;;)
        {
                bipolar got = fastboot_transfer(address_of phone, phone.in, read.buffer, packet, CONSOLE_QUIET_MS);

                now = system_clock_ns(HOST_CLOCK_BOOTTIME);
                if (got > 0)
                {
                        stale += (positive)got;
                        began = now;
                        continue;
                }
                if (got == 0 && now - began < CONSOLE_QUIET_MS * 1000000ull)
                        continue;
                if (got == -ENODEV || got == -ESHUTDOWN)
                {
                        string_format(log_error, (string_address)"phonelog: the phone went before its logs were asked for (error %p)\n",
                                      (positive)-got);
                        status = 1;
                        goto done;
                }
                break;
        }
        if (stale)
                string_format(log_error, (string_address)"phonelog: %p bytes left on the port from an earlier answer were passed over\n",
                              stale);

        //      The ask goes once the phone takes it: until its keeper has the
        //      port open, the gadget holds the transfer back, and it is sent
        //      again until it goes or the time is up.
        began = system_clock_ns(HOST_CLOCK_BOOTTIME);
        for (;;)
        {
                p8 ask[] = "logs\n";
                bipolar sent = fastboot_transfer(address_of phone, phone.out, ask, 5, 1000);

                now = system_clock_ns(HOST_CLOCK_BOOTTIME);
                if (sent == 5)
                        break;
                if (sent == -ENODEV || sent == -ESHUTDOWN || now - began >= seconds * 1000000000ull)
                {
                        string_format(log_error, (string_address)"phonelog: the phone took no ask for its logs in %p s (error %p)\n",
                                      (positive)seconds, (positive)(sent < 0 ? -sent : 0));
                        status = 1;
                        goto done;
                }
                //      A refusal that came at once is asked again after the
                //      time a held one waits, not at once.
                if (sent != -ETIMEDOUT)
                        host_pause(1000000000ull);
        }

        //      The answer, as it comes: seconds for it to begin, and once it
        //      has, seconds of silence between two transfers.
        began = system_clock_ns(HOST_CLOCK_BOOTTIME);
        for (;;)
        {
                b32 taken;
                bipolar got;

                if (read.at && read.at == read.have)
                        read.at = read.have = 0;
                if (read.room - read.have < packet)
                {
                        positive keep = read.have - read.at;

                        if (read.at && read.room - keep >= packet)
                                memory_copy(read.buffer, read.buffer + read.at, keep);
                        else
                        {
                                p8 address_to bigger = memory_checked(read.room * 2);

                                if (!bigger)
                                {
                                        string_format(log_error, (string_address)"phonelog: no memory for a record the phone sent\n");
                                        status = 1;
                                        goto done;
                                }
                                memory_copy(bigger, read.buffer + read.at, keep);
                                memory_free(read.buffer, read.room);
                                read.buffer = bigger;
                                read.room *= 2;
                        }
                        read.have = keep;
                        read.at = 0;
                }
                got = fastboot_transfer(address_of phone, phone.in, read.buffer + read.have, packet, 1000);
                now = system_clock_ns(HOST_CLOCK_BOOTTIME);
                if (got > 0)
                {
                        read.have += (positive)got;
                        began = now;
                        taken = console_take(address_of read);
                        if (taken < 0)
                        {
                                string_format(log_error, (string_address)"phonelog: the phone's answer made no sense, or %s would not take it: what was read is kept\n",
                                              path);
                                status = 1;
                                break;
                        }
                        if (taken > 0)
                                break;
                        continue;
                }
                //      An empty packet ends a run: the phone is still sending,
                //      but it brought nothing, so the silence goes on counting.
                if (got == 0 && now - began < seconds * 1000000000ull)
                        continue;
                if (got != -ETIMEDOUT || now - began >= seconds * 1000000000ull)
                {
                        string_format(log_error, (string_address)"phonelog: the phone %s (error %p): what was read is kept\n",
                                      read.started ? "stopped sending its logs" : "did not answer the ask for its logs",
                                      (positive)(got < 0 ? -got : 0));
                        status = 1;
                        break;
                }
        }

        if (system_call_1(syscall(fsync), (positive)read.file) < 0)
                status = 1;
        //      Told only once the text is safe here, and only for a whole answer.
        if (status == 0 && read.any)
        {
                p8 ack[96];
                positive used = 4;

                memory_copy(ack, "ack ", 4);
                used += positive_into_string(ack + used, (positive)read.last_start);
                ack[used++] = ' ';
                used += positive_into_string(ack + used, (positive)read.last_number);
                ack[used++] = ' ';
                used += positive_into_string(ack + used, (positive)read.last_end);
                ack[used++] = '\n';
                if (fastboot_transfer(address_of phone, phone.out, ack, used, 1000) != (bipolar)used)
                        string_format(log_error, (string_address)"phonelog: the phone was not told what was read: the next ask brings these logs again\n");
        }
        string_format(log, (string_address)"%p %p\n", (positive)(read.any ? read.last_start : 0), read.written);
        log_flush();

done:
        system_close(read.file);
        memory_free(read.buffer, read.room);
        system_close(phone.fd);
        return status;
}
