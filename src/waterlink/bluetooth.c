/*
        Waterlink over Bluetooth: RFCOMM, the Serial Port profile, as the last
        carrier.

        A byte stream, as TCP is: the link's sealed datagrams go on it framed
        as stream.c frames them (a two-byte big-endian length, then the
        datagram), and a connection is one of stream.c's, kept in its table
        and read, written, bounded and closed by its turn. Nothing about the
        datagram changes. The handshake, the keys and the replay window are
        the ones UDP has, so Bluetooth is trusted with nothing: pairing two
        radios says nothing to the link, and a device that is not a peer's
        key is a stranger here as it is on any network.

        A PLACE

        A connection is found by its place, an address and a port. A
        Bluetooth place is an address no network has, in 100::/64, the
        discard-only block (RFC 6666): 0100:0:0:0:6274 ("bt") and the device's
        six bytes, most significant first; its port is the RFCOMM channel. A
        datagram sent to one goes on its connection or nowhere: never on UDP.
        A place of Bluetooth's is never kept in a machine's record or among
        its places (link_place_learn, link_peer_moved), and is none of the
        routes (direct, address, ...): a machine's Bluetooth address is kept
        here, in link.bluetooth, by its key, and a client takes its places
        from there (link_bluetooth_places).

        WHEN IT CARRIES

        moonwater link transport bluetooth: a client dials a machine's
        Bluetooth address alone, and the listener takes RFCOMM connections on
        LINK_BLUETOOTH_CHANNEL. moonwater link transport auto: UDP, then TCP
        (stream.c), on every route, then, for a machine whose Bluetooth
        address is kept and after every route has gone unanswered, Bluetooth
        (link_bluetooth_last); the listener takes connections when any
        machine's address is kept. Under network, tcp and modem nothing here
        is used. Only a client dials: a listener's session whose connection
        closed waits for the client to dial again, as one over TCP does.

        THE TWO ENDS

        Linux: an RFCOMM socket, AF_BLUETOOTH and BTPROTO_RFCOMM, made with
        the system calls the TCP carrier makes, connected without waiting
        (the connect finishes in the one poll) and listened on at the fixed
        channel. The kernel needs CONFIG_BT_RFCOMM, the radio has to be on
        (moonwater bluetooth on) and the controller has to let the other
        device in.

        A Mac: the link is a C program with no Objective-C in it, and
        IOBluetooth is a framework, so the channel is a helper's,
        waterlink-bluetooth (bluetooth_darwin.m), beside this binary or where
        WATERLINK_BLUETOOTH_HELPER names it. A dial is a socket pair: one end
        is the connection, and the helper, started on the other as descriptor
        3, opens the RFCOMM channel and moves bytes between the two until
        either ends. It reads nothing until the channel is open, so what the
        link sends first waits in the pair. A Mac has no listener on
        Bluetooth: it dials.

        Dawn Larsson - Apache-2.0 license
        github.com/dawnlarsson/moonwater
*/

#ifndef WATERLINK_BLUETOOTH_INCLUDED
#define WATERLINK_BLUETOOTH_INCLUDED

#define LINK_BLUETOOTH_CHANNEL 22       // the listener's, and the one a dial tries after a machine's own
#define LINK_BLUETOOTH_CHANNEL_MOST 30  // RFCOMM's server channels are 1 to 30
#define LINK_BLUETOOTH_PLACES 2         // a machine's channel and the listener's, when they differ
#define LINK_BLUETOOTH_MOST 64          // machines whose Bluetooth address is kept
#define LINK_BLUETOOTH_FAMILY 31        // AF_BLUETOOTH
#define LINK_BLUETOOTH_RFCOMM 3         // BTPROTO_RFCOMM
#define LINK_BLUETOOTH_SOCKADDR 10      // struct sockaddr_rc: family, the device least significant first, channel
#define LINK_BLUETOOTH_RETRY 10000000ull // between tries at a listener that could not be had
#define LINK_BLUETOOTH_HELPER "waterlink-bluetooth"

//      What /root/link.transport says of Bluetooth.
#define LINK_BLUETOOTH_NONE 0
#define LINK_BLUETOOTH_ALONE 1 // bluetooth
#define LINK_BLUETOOTH_LAST 2  // auto

#if defined(MACOS)
#define LINK_BLUETOOTH_PATH link_state_path(LINK_LEAF_BLUETOOTH)
#else
#define LINK_BLUETOOTH_PATH "/root/link.bluetooth"
#endif

/*      A machine's Bluetooth address, by its key: the device most significant
        first, as a person writes it, and the channel its listener takes. */
struct link_bluetooth_record {
        p8 key[32];
        p8 device[6];
        p8 channel;
        p8 reserved; // zero
};

_Static_assert(sizeof(struct link_bluetooth_record) == 40,
               "a link bluetooth record is 40 bytes");

typedef struct
{
        struct link_bluetooth_record record[LINK_BLUETOOTH_MOST];
        positive count;
} link_bluetooth_records;

static struct
{
        bipolar listener; // its descriptor + 1: zero is none
        p8 listener_quiet;
        p8 carrier;
        p64 carrier_read;
        p64 tried; // when a listener was last tried, 0 for never
        bipolar why; // what the last try said, 0 when it was had
        p64 looked; // when the records were last read for the listener, under auto
        positive kept; // how many there were
        positive taken;
        positive refused;
} link_bluetooth_self;

static const p8 link_bluetooth_prefix[10] = {0x01, 0, 0, 0, 0, 0, 0, 0, 'b', 't'};

// The places ------------------------------------------------------------------

static p8 link_bluetooth_place(p8 address_to address)
{
        return !memory_compare(address, (p8 address_to)link_bluetooth_prefix, 10);
}

static fn link_bluetooth_place_make(p8 address_to into, const p8 address_to device)
{
        memory_copy(into, (p8 address_to)link_bluetooth_prefix, 10);
        memory_copy(into + 10, (p8 address_to)device, 6);
}

//      AA:BB:CC:DD:EE:FF, eighteen bytes with its end.
static fn link_bluetooth_address_text(p8 address_to text, const p8 address_to device)
{
        static const char digits[] = "0123456789ABCDEF";

        for (positive at = 0; at < 6; at++)
        {
                text[at * 3] = (p8)digits[device[at] >> 4];
                text[at * 3 + 1] = (p8)digits[device[at] & 15];
                text[at * 3 + 2] = at < 5 ? ':' : end;
        }
}

static b32 link_bluetooth_nibble(p8 digit)
{
        p8 low = digit | 32;

        return byte_is_digit(digit) ? digit - '0' : low >= 'a' && low <= 'f' ? low - 'a' + 10 : -1;
}

/*      Six pairs of hex digits, a colon or a dash between each: the device,
        most significant first. Not 00:00:00:00:00:00 (any device) or
        FF:FF:FF:FF:FF:FF, which are nobody's. */
static p8 link_bluetooth_address_parse(string_address text, p8 address_to device)
{
        if (string_length(text) != 17)
                return false;
        for (positive at = 0; at < 6; at++)
        {
                b32 high = link_bluetooth_nibble((p8)text[at * 3]);
                b32 low = link_bluetooth_nibble((p8)text[at * 3 + 1]);

                if (high < 0 || low < 0 ||
                    (at < 5 && text[at * 3 + 2] != ':' && text[at * 3 + 2] != '-'))
                        return false;
                device[at] = (p8)(high << 4 | low);
        }
        return memory_span_byte(device, 0, 6) != 6 && memory_span_byte(device, 0xff, 6) != 6;
}

//      What a person reads for a place of Bluetooth's (link_place_text): under 48 bytes.
static fn link_bluetooth_place_text(p8 address_to address, p16 port, p8 address_to text)
{
        positive used = 10;

        memory_copy(text, "bluetooth ", 10);
        link_bluetooth_address_text(text + used, address + 10);
        used += 17;
        memory_copy(text + used, " channel ", 9);
        used += 9;
        used += positive_into(text + used, port);
        text[used] = end;
}

/*      What /root/link.transport says of Bluetooth, read at most once a
        second: bluetooth alone, auto with it last, or nothing. */
static p8 link_bluetooth_carrier(p64 now)
{
        p8 word[16];

        if (now && link_bluetooth_self.carrier_read &&
            difference_or_zero(now, link_bluetooth_self.carrier_read) < 1000000)
                return link_bluetooth_self.carrier;
        link_bluetooth_self.carrier_read = now;
        host_read_word(LINK_TRANSPORT_PATH, word, sizeof word);
        link_bluetooth_self.carrier = string_equals((string_address)word, "bluetooth") ? LINK_BLUETOOTH_ALONE
                                      : string_equals((string_address)word, "auto")    ? LINK_BLUETOOTH_LAST
                                                                                       : LINK_BLUETOOTH_NONE;
        return link_bluetooth_self.carrier;
}

// The records -----------------------------------------------------------------

static bipolar link_bluetooth_read(link_bluetooth_records address_to records)
{
        positive got = 0;
        bipolar read;

        memory_zero(records, sizeof(address_to records));
        read = link_read_private_records(LINK_BLUETOOTH_PATH, (p8 address_to)records->record,
                                         sizeof records->record,
                                         sizeof(struct link_bluetooth_record), address_of got);
        if (read < 0)
                return read;
        records->count = got / sizeof(struct link_bluetooth_record);
        return 0;
}

static struct link_bluetooth_record address_to link_bluetooth_keyed(link_bluetooth_records address_to records,
                                                                    p8 address_to key)
{
        for (positive at = 0; at < records->count; at++)
                if (crypto_same(records->record[at].key, key, 32))
                        return records->record + at;
        return null;
}

/*
        The places a client tries, as the transport says. into holds the
        network's as link_places_for made them. Under bluetooth they are
        replaced by the machine's Bluetooth places, which are then its direct
        route: the count is theirs, 0 when it has none. Under auto the
        network's stay, with any of Bluetooth's taken out, and the machine's
        Bluetooth places go in last (*last_count of them, LINK_BLUETOOTH_PLACES
        at the most), for after every route the network has. Under anything
        else the network's alone. A machine's Bluetooth places are its channel
        and the listener's, when the two differ, each initiation to both.
*/
static positive link_bluetooth_record_places(p8 address_to key, struct link_place address_to into)
{
        link_bluetooth_records records;
        struct link_bluetooth_record address_to record;
        positive made = 0;

        if (link_bluetooth_read(address_of records) < 0 ||
            !(record = link_bluetooth_keyed(address_of records, key)))
                return 0;
        for (positive turn = 0; turn < LINK_BLUETOOTH_PLACES; turn++)
        {
                if (turn && record->channel == LINK_BLUETOOTH_CHANNEL)
                        break;
                memory_zero(into + made, sizeof(struct link_place));
                memory_copy(into[made].key, key, 32);
                link_bluetooth_place_make(into[made].address, record->device);
                into[made++].port = turn ? LINK_BLUETOOTH_CHANNEL : record->channel;
        }
        return made;
}

static positive link_bluetooth_places(p8 address_to key, struct link_place address_to into,
                                      positive count, struct link_place address_to last,
                                      positive address_to last_count)
{
        p8 carrier = link_bluetooth_carrier(0);
        positive kept = 0;

        address_to last_count = 0;
        if (carrier == LINK_BLUETOOTH_ALONE)
                return link_bluetooth_record_places(key, into);
        for (positive at = 0; at < count; at++)
                if (!link_bluetooth_place(into[at].address))
                        into[kept++] = into[at];
        if (carrier == LINK_BLUETOOTH_LAST)
                address_to last_count = link_bluetooth_record_places(key, last);
        return kept;
}

/*      Whether a client whose every route went unanswered turns to its
        Bluetooth places now: once, when it has any. */
static p8 link_bluetooth_last(struct link_place address_to last, positive count, p8 address_to on)
{
        (void)last;
        if (!count || address_to on)
                return false;
        address_to on = true;
        return true;
}

//      What a client says when its link came up over Bluetooth.
static fn link_bluetooth_answered(string_address name, p8 address_to address, p16 port)
{
        p8 place[64];

        link_place_text(address, port, place);
        host_say(log, host_label "%s answered at %s: linked over bluetooth\n", name,
                 (string_address)place);
}

// Linux: RFCOMM sockets ------------------------------------------------------------

#if !defined(MACOS)
//      struct sockaddr_rc for a device (most significant first) and a channel: the kernel's bytes are the other way.
static fn link_bluetooth_sockaddr(p8 address_to into, const p8 address_to device, p16 channel)
{
        memory_zero(into, LINK_BLUETOOTH_SOCKADDR);
        into[0] = LINK_BLUETOOTH_FAMILY;
        for (positive at = 0; at < 6; at++)
                into[2 + at] = device[5 - at];
        into[8] = (p8)channel;
}

static bipolar link_bluetooth_socket(void)
{
        return socket_new(LINK_BLUETOOTH_FAMILY, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC,
                          LINK_BLUETOOTH_RFCOMM);
}
#endif

/*
        Why Bluetooth cannot carry the link here, in words, or null when it
        can: on Linux a kernel with no Bluetooth or no RFCOMM, on a Mac no
        helper to run. A radio that is off is not a reason: it is said, and
        a dial waits for it.
*/
#if defined(MACOS)
extern int access(const char *path, int mode);
extern int socketpair(int domain, int type, int protocol, int pair[2]);

static string_address link_bluetooth_helper(void)
{
        static p8 path[1100];
        string_address named = file_environment((string_address) "WATERLINK_BLUETOOTH_HELPER");
        string_address self;
        positive cut = 0;

        if (named && named[0])
                return named;
        self = link_executable();
        for (positive at = 0; self[at]; at++)
                if (self[at] == '/')
                        cut = at + 1;
        path[0] = end;
        if (cut && cut + sizeof LINK_BLUETOOTH_HELPER <= sizeof path)
        {
                memory_copy(path, self, cut);
                memory_copy(path + cut, LINK_BLUETOOTH_HELPER, sizeof LINK_BLUETOOTH_HELPER);
        }
        return (string_address)path;
}

static string_address link_bluetooth_why(void)
{
        string_address helper = link_bluetooth_helper();

        if (!helper[0] || access((const char *)helper, 1) != 0)
                return (string_address) "no " LINK_BLUETOOTH_HELPER " beside this binary to open the channel "
                                        "(build src/waterlink/bluetooth_darwin.m, or name it in WATERLINK_BLUETOOTH_HELPER)";
        return null;
}
#else
static string_address link_bluetooth_why(void)
{
        bipolar handle = link_bluetooth_socket();

        if (handle >= 0)
        {
                socket_close((b32)handle);
                return null;
        }
        if (handle == -EPROTONOSUPPORT)
                return (string_address) "this kernel has no RFCOMM (CONFIG_BT_RFCOMM)";
        if (handle == -EAFNOSUPPORT)
                return (string_address) "this kernel has no Bluetooth";
        return file_reason(handle);
}
#endif

// The dial ---------------------------------------------------------------------------

#if defined(MACOS)
/*      The helper on the other end of a socket pair, as a process of its own
        (host_detach: forked twice, so nothing here waits for it): our end,
        or the error. */
static bipolar link_bluetooth_spawn(const p8 address_to device, p16 channel)
{
        b32 pair[2];
        p8 address[18];
        p8 channel_text[8];
        string_address helper = link_bluetooth_helper();
        b32 one = 1;

        if (!helper[0])
                return -ENOENT;
        if (socketpair(AF_UNIX, SOCK_STREAM, 0, pair) != 0)
                return -darwin_errno();
        link_bluetooth_address_text(address, device);
        channel_text[positive_into(channel_text, channel)] = end;
        if (host_detach((p32)pair[1], descriptors_none))
        {
                string_address words[] = {helper, (string_address) "connect", (string_address)address,
                                          (string_address)channel_text, null};

                if (pair[1] != 3)
                {
                        (void)dup2(pair[1], 3);
                        (void)close(pair[1]);
                }
                (void)fcntl(3, F_SETFD, 0);
                (void)execve((const char *)helper, (char *const *)words, (char *const *)environ);
                _exit(127);
        }
        (void)close(pair[1]);
        (void)fcntl(pair[0], F_SETFD, FD_CLOEXEC);
        (void)fcntl(pair[0], F_SETFL, fcntl(pair[0], F_GETFL) | O_NONBLOCK);
        (void)socket_option_set((b32)pair[0], SOL_SOCKET, 0x1022 /* SO_NOSIGPIPE */, address_of one,
                                sizeof one);
        return pair[0];
}
#endif

/*
        A connection to a place of Bluetooth's, made now and not waited on: the
        one there already when there is one. Null when every place is held or
        none can be made. On Linux the connect finishes in the poll: until the
        socket is writable it is stream.c's connecting one, and it is not
        looked at before then (quiet), since an RFCOMM socket answers
        getpeername while it is still connecting. On a Mac the pair is open at
        once and the helper holds what is sent until the channel is.
*/
static struct link_tcp address_to link_bluetooth_dial(p8 address_to place, p16 channel, p64 now)
{
        struct link_tcp address_to c = link_tcp_for(place, channel);
        bipolar fd;
        bipolar status = 0;

        if (c)
                return c;
        if (!link_tcp_slot() || !link_bluetooth_place(place))
                return null;
#if defined(MACOS)
        fd = link_bluetooth_spawn(place + 10, channel);
        if (fd < 0)
                return null;
#else
        {
                p8 to[LINK_BLUETOOTH_SOCKADDR];

                fd = link_bluetooth_socket();
                if (fd < 0)
                        return null;
                link_bluetooth_sockaddr(to, place + 10,
                                        channel ? channel : LINK_BLUETOOTH_CHANNEL);
                status = socket_connect((b32)fd, to, sizeof to);
                if (status < 0 && status != -EINPROGRESS && status != -EINTR && status != -EAGAIN)
                {
                        socket_close((b32)fd);
                        return null;
                }
        }
#endif
        c = link_tcp_adopt(fd, place, channel, true, now);
        if (!c)
        {
                socket_close((b32)fd);
                return null;
        }
        if (status < 0)
        {
                c->state = LINK_TCP_CONNECTING;
                c->quiet = true;
        }
        return c;
}

/*
        A datagram to a place of Bluetooth's: on its connection, dialled first
        by a client while Bluetooth carries; with none, nowhere, and the error
        says there is no route. Never on UDP: a place of Bluetooth's is no
        network's.
*/
static bipolar link_bluetooth_send(p8 address_to bytes, positive length, p8 address_to place, p16 channel)
{
        struct link_tcp address_to stream = link_tcp_carrying(place, channel);

        if (!stream && link_tcp_self.client && link_bluetooth_carrier(link_self.now))
                stream = link_bluetooth_dial(place, channel, link_self.now);
        if (!stream)
                return -ENETUNREACH;
        return link_tcp_send(stream, bytes, length, link_self.now) ? (bipolar)length : -EAGAIN;
}

// The listener (Linux) ------------------------------------------------------------------

static fn link_bluetooth_close(void)
{
        if (link_bluetooth_self.listener)
                socket_close((b32)(link_bluetooth_self.listener - 1));
        link_bluetooth_self.listener = 0;
}

#if !defined(MACOS)
//      An RFCOMM listener on the fixed channel, of any of this machine's radios: 0, or what the kernel said.
static bipolar link_bluetooth_listen(void)
{
        static const p8 anywhere[6] = {0};
        p8 self[LINK_BLUETOOTH_SOCKADDR];
        bipolar fd = link_bluetooth_socket();
        bipolar status;

        if (fd < 0)
                return fd;
        link_bluetooth_sockaddr(self, anywhere, LINK_BLUETOOTH_CHANNEL);
        status = socket_bind((b32)fd, self, sizeof self);
        if (status >= 0)
                status = socket_listen((b32)fd, LINK_TCP_MOST);
        if (status < 0)
        {
                socket_close((b32)fd);
                return status;
        }
        link_bluetooth_self.listener = fd + 1;
        link_bluetooth_self.listener_quiet = false;
        return 0;
}

/*      Every connection the listener has waiting, taken while a place is
        free, as stream.c takes TCP's: twice the places a turn at the most,
        no more than two not yet heard from one device, and no more than half
        the places not yet heard from in all. A device has one place on a
        channel, so a second connection from it while the first is open is
        refused. */
static fn link_bluetooth_accept(p64 now)
{
        for (positive turn = 0; link_bluetooth_self.listener && turn < 2 * LINK_TCP_MOST; turn++)
        {
                p8 from[16];
                b32 size = sizeof from;
                p8 device[6];
                p8 place[16];
                p16 channel;
                positive strangers = 0;
                positive strangers_here = 0;
                bipolar fd;

                memory_zero(from, sizeof from);
                fd = socket_accept((b32)(link_bluetooth_self.listener - 1), from, address_of size,
                                   SOCK_NONBLOCK | SOCK_CLOEXEC);
                if (fd < 0)
                        return;
                for (positive at = 0; at < 6; at++)
                        device[at] = from[7 - at];
                channel = from[8];
                link_bluetooth_place_make(place, device);
                for (positive at = 0; at < LINK_TCP_MOST; at++)
                {
                        struct link_tcp address_to c = link_tcp_self.conn + at;

                        if (c->state != LINK_TCP_FREE && !c->outgoing && !c->frames)
                        {
                                strangers++;
                                strangers_here += !memory_compare(c->address, place, 16);
                        }
                }
                if (size < LINK_BLUETOOTH_SOCKADDR || from[0] != LINK_BLUETOOTH_FAMILY ||
                    strangers_here >= 2 || strangers >= LINK_TCP_MOST / 2 ||
                    link_tcp_for(place, channel) || !link_tcp_adopt(fd, place, channel, false, now))
                {
                        link_bluetooth_self.refused++;
                        socket_close((b32)fd);
                        continue;
                }
                link_bluetooth_self.taken++;
        }
}
#endif

/*
        The listener's turn: its RFCOMM listener opened while Bluetooth
        carries (under auto, while any machine's Bluetooth address is kept),
        tried again every LINK_BLUETOOTH_RETRY when it could not be had, and
        closed when Bluetooth no longer carries; then the connections it has
        waiting. A Mac has no listener on Bluetooth.
*/
static fn link_bluetooth_turn(p64 now)
{
#if defined(MACOS)
        (void)now;
#else
        p8 carrier = link_self.server ? link_bluetooth_carrier(now) : LINK_BLUETOOTH_NONE;

        //      Under auto the records say whether to listen: read again every LINK_BLUETOOTH_RETRY.
        if (carrier == LINK_BLUETOOTH_LAST &&
            (!link_bluetooth_self.looked || difference_or_zero(now, link_bluetooth_self.looked) >= LINK_BLUETOOTH_RETRY))
        {
                link_bluetooth_records records;

                link_bluetooth_self.looked = now ? now : 1;
                link_bluetooth_self.kept = link_bluetooth_read(address_of records) < 0 ? 0 : records.count;
        }
        if (carrier == LINK_BLUETOOTH_LAST && !link_bluetooth_self.kept)
                carrier = LINK_BLUETOOTH_NONE;
        if (!carrier)
        {
                link_bluetooth_close();
                link_bluetooth_self.tried = 0;
                return;
        }
        if (!link_bluetooth_self.listener &&
            (!link_bluetooth_self.tried || difference_or_zero(now, link_bluetooth_self.tried) >= LINK_BLUETOOTH_RETRY))
        {
                link_bluetooth_self.tried = now ? now : 1;
                link_bluetooth_self.why = link_bluetooth_listen();
        }
        if (link_bluetooth_self.listener && !link_bluetooth_self.listener_quiet)
        {
                link_bluetooth_accept(now);
                link_bluetooth_self.listener_quiet = true;
        }
#endif
}

static fn link_bluetooth_watch(system_poll_descriptor address_to watch,
                               p8 address_to address_to quiet, positive address_to count)
{
        if (link_bluetooth_self.listener)
                link_watch(watch, quiet, count, link_bluetooth_self.listener - 1, SYSTEM_POLL_READ,
                           address_of link_bluetooth_self.listener_quiet);
}

// The verbs ------------------------------------------------------------------------------

//      The lock every change to the machines is made under (nearby.c).
static bipolar link_peers_lock(void);
static fn link_peers_unlock(bipolar handle);

/*      The transport's word, as the transport verb says it: bluetooth when
        /root/link.transport says so, or null. */
static string_address link_bluetooth_said(void)
{
        return link_bluetooth_carrier(0) == LINK_BLUETOOTH_ALONE ? (string_address) "bluetooth" : null;
}

/*      link transport bluetooth, refused with the reason where Bluetooth
        cannot carry here: true when it was. */
static p8 link_bluetooth_refused(void)
{
        string_address why = link_bluetooth_why();

        if (!why)
                return false;
        (void)host_refuse("Bluetooth cannot carry the link here: %s, so the transport stays as it was\n", why);
        return true;
}

static fn link_bluetooth_say(link_peers address_to peers, struct link_bluetooth_record address_to record)
{
        struct waterlink_peer address_to peer = link_peer_keyed(peers, record->key);
        p8 address[18];

        if (!peer)
                return;
        link_bluetooth_address_text(address, record->device);
        host_say(log, "  %s  %s  channel %p\n", peer->name, (string_address)address,
                 (positive)record->channel);
}

/*
        moonwater link bluetooth [NAME [ADDRESS [CHANNEL] | forget]]: the
        machines whose Bluetooth address is kept, one machine's, or one kept or
        forgotten. ADDRESS is AA:BB:CC:DD:EE:FF; CHANNEL is the RFCOMM channel
        its listener takes, LINK_BLUETOOTH_CHANNEL when none is said, and 0 on
        a Mac asks the device's Serial Port service for it. The file is
        changed under the lock every change to the machines is made under.
*/
static b32 link_bluetooth_dispatch(string_address address_to arguments, positive count)
{
        link_peers peers;
        link_bluetooth_records records;
        struct waterlink_peer address_to peer;
        struct link_bluetooth_record address_to record;
        p8 device[6];
        bipolar channel = LINK_BLUETOOTH_CHANNEL;
        p8 forget = count == 5 && string_equals(arguments[4], "forget");
        bipolar lock;
        bipolar read;
        bipolar saved;

        link_peers_load(address_of peers);
        if (count == 3)
        {
                string_address why = link_bluetooth_why();

                read = link_bluetooth_read(address_of records);
                if (read < 0 && read != -ENOENT)
                        return host_refuse("%s could not be read: %s\n", LINK_BLUETOOTH_PATH, link_unread_why());
                host_say(log, host_label "bluetooth: %s, the listener's channel %p\n",
                         link_bluetooth_said()                           ? (string_address) "the transport"
                         : link_bluetooth_carrier(0) == LINK_BLUETOOTH_LAST ? (string_address) "last, after udp and tcp (auto)"
                                                                         : (string_address) "not used (moonwater link transport bluetooth or auto)",
                         (positive)LINK_BLUETOOTH_CHANNEL);
                if (why)
                        host_say(log, host_label "bluetooth cannot carry here: %s\n", why);
                for (positive at = 0; at < records.count; at++)
                        link_bluetooth_say(address_of peers, records.record + at);
                return 0;
        }
        peer = link_peer_named(address_of peers, arguments[3]);
        if (!peer)
                return host_refuse("no peer is called %s\n", arguments[3]);
        if (count >= 5 && !forget && !link_bluetooth_address_parse(arguments[4], device))
                return host_refuse("%s is not a Bluetooth address: six pairs of hex digits, AA:BB:CC:DD:EE:FF\n",
                                   arguments[4]);
        if (count == 6)
        {
                channel = link_decimal(arguments[5]);
                if (channel < 0 || channel > LINK_BLUETOOTH_CHANNEL_MOST)
                        return host_refuse("%s is not an RFCOMM channel: 1 to %p, or 0 for the one its Serial "
                                           "Port service names\n",
                                           arguments[5], (positive)LINK_BLUETOOTH_CHANNEL_MOST);
        }
        if (count == 4)
        {
                read = link_bluetooth_read(address_of records);
                record = read < 0 ? null : link_bluetooth_keyed(address_of records, peer->key);
                if (!record)
                        return host_refuse("%s has no Bluetooth address: moonwater link bluetooth %s "
                                           "AA:BB:CC:DD:EE:FF\n",
                                           arguments[3], arguments[3]);
                link_bluetooth_say(address_of peers, record);
                return 0;
        }

        lock = link_peers_lock();
        if (lock < 0)
                return host_refuse("%s could not be locked\n", LINK_PEERS_LOCK);
        read = link_bluetooth_read(address_of records);
        if (read < 0 && read != -ENOENT)
        {
                link_peers_unlock(lock);
                return host_refuse("%s could not be read: %s\n", LINK_BLUETOOTH_PATH, link_unread_why());
        }
        //      A record of a machine no longer known goes with this change.
        for (positive at = 0; at < records.count;)
                if (!link_peer_keyed(address_of peers, records.record[at].key))
                        records.record[at] = records.record[--records.count];
                else
                        at++;
        record = link_bluetooth_keyed(address_of records, peer->key);
        if (forget && record)
                *record = records.record[--records.count];
        else if (!forget)
        {
                if (!record && records.count == LINK_BLUETOOTH_MOST)
                {
                        link_peers_unlock(lock);
                        return host_refuse("%p machines have a Bluetooth address already\n",
                                           (positive)LINK_BLUETOOTH_MOST);
                }
                if (!record)
                        record = records.record + records.count++;
                memory_zero(record, sizeof(address_to record));
                memory_copy(record->key, peer->key, 32);
                memory_copy(record->device, device, 6);
                record->channel = (p8)channel;
        }
        saved = link_file_replace(LINK_BLUETOOTH_PATH, records.record,
                                  records.count * sizeof(struct link_bluetooth_record), true);
        link_peers_unlock(lock);
        return_if(saved < 0, host_fail(LINK_BLUETOOTH_PATH, saved));
        if (forget)
                host_say(log, host_label "%s has no Bluetooth address now\n", arguments[3]);
        else
        {
                p8 address[18];

                link_bluetooth_address_text(address, device);
                host_say(log, host_label "%s is at %s, channel %p, over Bluetooth%s\n", arguments[3],
                         (string_address)address, (positive)channel,
                         link_bluetooth_carrier(0) ? (string_address) ""
                                                   : (string_address) " (used once the transport is bluetooth or auto)");
        }
        return 0;
}

/*      The doctor's line for Bluetooth, among the carriers: said, not counted
        among the checks. */
static fn link_bluetooth_doctor(void)
{
        p8 carrier = link_bluetooth_carrier(0);
        string_address why = link_bluetooth_why();
        link_bluetooth_records records;

        if (link_bluetooth_read(address_of records) < 0)
                records.count = 0;
        if (!carrier)
                string_format(log, "        bluetooth: no; moonwater link transport bluetooth, or auto with a "
                                   "machine's address (moonwater link bluetooth NAME ADDRESS), carries it over "
                                   "RFCOMM\n");
        else
                string_format(log, "        bluetooth rfcomm channel %p: %s; %p machine%s with an address, %s\n",
                              (positive)LINK_BLUETOOTH_CHANNEL,
#if defined(MACOS)
                              (string_address) "a Mac dials and does not listen",
#else
                              (string_address) "the listener takes connections",
#endif
                              records.count, records.count == 1 ? (string_address) "" : (string_address) "s",
                              carrier == LINK_BLUETOOTH_ALONE
                                      ? (string_address) "and a client dials over Bluetooth alone"
                                      : (string_address) "and a client dials over it when udp and tcp are not answered");
        if (why)
                string_format(log, "        bluetooth cannot carry here: %s\n", why);
#if !defined(MACOS)
        else if (carrier && radio_kept(NET_BLUETOOTH_POWER) == 0)
                string_format(log, "        bluetooth is off: moonwater bluetooth on raises it\n");
#endif
}

#endif // WATERLINK_BLUETOOTH_INCLUDED
