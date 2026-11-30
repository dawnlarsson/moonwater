/*
        test/link_security.c: the link's security regressions that need no
        second machine and no network (src/waterlink): what a stranger's
        stream connection may carry, what a cookie proves, where a greeting
        may move a record, how often a session may write the places file, and
        a key line that fills its room.

        Built on a Mac as the Mac's link is (src/waterlink/mac.c), from the
        repository root, and run with HOME a scratch home, never the user's
        own: the rows that keep records write them under
        $HOME/Library/Application Support/moonwater. It refuses to start
        unless $HOME/.moonwater-test-scratch is there, which only the driver
        makes. test/link_security.py builds it, makes the scratch home and
        runs it:

            python3 test/link_security.py --scratch DIR

        It answers 0 when every row holds.

        Dawn Larsson - Apache-2.0 license
        github.com/dawnlarsson/moonwater
*/

#if !defined(__APPLE__)
#error "built as the Mac's link is; on Linux the link is a verb of the shell"
#endif

#include "../src/lib.util.c"
#include "../src/net/net.c"
#include "../src/waterlink/command.c"

//      The audio modem's names the link calls, as mac.c has them: it never carries here.
static p8 link_modem_carrying(void) { return 0; }
static p8 link_modem_put(p8 address_to bytes, positive length, p64 when)
{
        (void)bytes;
        (void)length;
        (void)when;
        return 0;
}
static p64 link_modem_turn(p64 now)
{
        (void)now;
        return ~0ull;
}
static void link_modem_stop(void) {}
static p64 link_modem_floor(void) { return 0; }
static p64 link_modem_ceiling(void) { return 0; }
static p64 link_modem_queued_from(void) { return ~0ull; }
static positive link_modem_free(void) { return 0; }
static void link_modem_streams_say(void) {}
static b32 modem_send_file(string_address path)
{
        (void)path;
        return 1;
}

//      A tree from before the bound has no name for it: the rows are built
//      against one to be seen failing (test/link_security.py --tree).
#ifndef LINK_PUBLICS_MOST
#define LINK_PUBLICS_MOST 4
#endif

static positive security_rows;
static positive security_failed;

static fn security_check(string_address what, p8 held)
{
        security_rows++;
        string_format(held ? log : log_error, "%s  %s\n", held ? "ok   " : "FAIL ", what);
        if (!held)
                security_failed++;
}

//      Whether HOME is a scratch home the driver made: its marker is there.
static p8 security_scratch_home(void)
{
        string_address home = file_environment((string_address) "HOME");
        p8 marker[1024];
        file_facts facts;

        if (!home || home[0] != '/' || string_length(home) > sizeof marker - 64)
                return false;
        string_copy_bounded((string_address)marker, home, sizeof marker);
        string_append_bounded((string_address)marker, "/.moonwater-test-scratch", sizeof marker);
        return file_look_at((string_address)marker, address_of facts);
}

//      192.0.2.N, a documentation address no machine has, as the link holds one.
static fn security_place(p8 address_to into, p8 host)
{
        memory_zero(into, 16);
        into[10] = 0xff;
        into[11] = 0xff;
        into[12] = 192;
        into[13] = 0;
        into[14] = 2;
        into[15] = host;
}

//      What waits at the far end of a pair now: its bytes, 0 for none.
static positive security_waiting(b32 end_fd, p8 address_to into, positive room)
{
        bipolar got = socket_receive(end_fd, into, room, MSG_DONTWAIT, null, null);

        return got > 0 ? (positive)got : 0;
}

/*
        A connection the listener took is its place's carrier only once it
        has carried a datagram the link kept. Before, link_send_to found it by
        the place alone: a stranger who connected from a peer's address and
        port was sent that peer's session.
*/
static fn security_carrier(void)
{
        static p8 datagram[WATERLINK_DATAGRAM];
        static p8 got[4 * (2 + WATERLINK_DATAGRAM)];
        int pair[2];
        struct link_tcp address_to c;
        p8 place[16];
        p64 now = 1000000000ull;

        security_place(place, 7);
        link_tcp_close_all();
        memory_zero(address_of link_tcp_self, sizeof link_tcp_self);
        link_self.socket = -1; // no UDP socket: what does not go on the stream goes nowhere
        link_self.now = now;
        if (socketpair(1, 1, 0, pair) != 0)
        {
                security_check("stream: a socket pair for the connection", false);
                return;
        }
        c = link_tcp_adopt(pair[0], place, 22348, false, now);
        if (!c)
        {
                security_check("stream: the pair is taken as a connection", false);
                return;
        }
        memory_fill(datagram, 0x5a, sizeof datagram);

        (void)link_send_to(datagram, sizeof datagram, place, 22348);
        security_check("stream: a connection taken and not yet heard is sent none of its place's datagrams",
                       security_waiting((b32)pair[1], got, sizeof got) == 0 && c->out_used == 0);
        security_check("stream: and is no bound on what its place's session may fill",
                       link_tcp_room(place, 22348) == ~(positive)0);
        security_check("stream: and its place's carrier is still said to be udp",
                       string_equals(link_tcp_carrier_word(place, 22348), "udp"));

        //      (That the datagram being taken from it is answered on it is the
        //      cookie's first row, below.)
        c->frames = 1;
        (void)link_send_to(datagram, sizeof datagram, place, 22348);
        security_check("stream: once it has carried a peer's datagram it is its place's carrier",
                       security_waiting((b32)pair[1], got, sizeof got) == 2 + sizeof datagram &&
                               link_tcp_room(place, 22348) != ~(positive)0 &&
                               string_equals(link_tcp_carrier_word(place, 22348), "tcp"));

        c->frames = 0;
        c->outgoing = true;
        (void)link_send_to(datagram, sizeof datagram, place, 22348);
        security_check("stream: a connection this machine dialled is its place's carrier from the first",
                       security_waiting((b32)pair[1], got, sizeof got) == 2 + sizeof datagram);

        link_tcp_close_all();
        (void)system_close(pair[1]);

        //      A place dialled while a connection taken from it sits there unheard: that one is closed and the dial is this
        //      machine's own, where the dial was handed the stranger's. The place is loopback's, at a port nothing listens on,
        //      so the connect goes nowhere and nothing leaves the machine.
        {
                struct link_tcp address_to stranger, address_to dialled;
                p8 near[16];
                p8 byte;
                bipolar ended;

                link_address_v4(near, 0x7f000001u);
                if (socketpair(1, 1, 0, pair) != 0)
                {
                        security_check("stream: a socket pair for the stranger", false);
                        return;
                }
                stranger = link_tcp_adopt(pair[0], near, 9, false, now);
                dialled = link_tcp_dial(near, 9, now);
                ended = socket_receive((b32)pair[1], address_of byte, 1, MSG_DONTWAIT, null, null);
                security_check("stream: a place dialled while a stranger's connection sits at it is dialled anew, and the stranger's closed",
                               stranger && (!dialled || dialled->outgoing) && ended == 0);
                link_tcp_close_all();
                (void)system_close(pair[1]);
        }
}

/*
        Under load an initiation that passes the gate is answered with a
        cookie: anybody with the listener's public key gets one. It was
        counted as a datagram the connection carried, which made a stranger's
        connection a heard one.
*/
static fn security_cookie(void)
{
        static p8 datagram[WATERLINK_DATAGRAM];
        static p8 got[4 * (2 + WATERLINK_DATAGRAM)];
        int pair[2];
        struct link_tcp address_to c;
        struct waterlink_datagram head = {WATERLINK_KIND_INITIATE, 0, 0};
        p8 secret[32];
        p8 place[16];
        p64 now = 2000000000ull;
        positive answered;

        security_place(place, 9);
        link_tcp_close_all();
        memory_zero(address_of link_tcp_self, sizeof link_tcp_self);
        link_self.socket = -1;
        link_self.now = now;
        if (socketpair(1, 1, 0, pair) != 0 || system_random_fill(secret, sizeof secret, 0) < 0)
        {
                security_check("cookie: a socket pair and a key for the listener", false);
                return;
        }
        waterlink_identity_from(address_of link_self.me, secret);
        link_self.server = true;
        link_nearby.groups.count = 0;

        //      Under load: the arrivals bucket is dry, and the cookies' secret is fresh.
        memory_zero(address_of link_self.admission, sizeof link_self.admission);
        (void)system_random_fill(link_self.admission.secret, 32, 0);
        link_self.admission.secret_made = now;
        link_self.admission.arrivals.at = now;
        link_self.admission.arrivals.tokens = 0;

        //      An initiation that passes the gate and says nothing else: mac1
        //      for the listener's key over a body of noise.
        memory_zero(datagram, sizeof datagram);
        memory_copy(datagram, address_of head, 16);
        (void)system_random_fill(datagram + 16, WATERLINK_INITIATE_BYTES - 16, 0);
        waterlink_mac1(link_self.me.gate, datagram, WATERLINK_INITIATE_BYTES,
                       datagram + WATERLINK_INITIATE_BYTES);

        c = link_tcp_adopt(pair[0], place, 40000, false, now);
        if (!c || !waterlink_gate_passes(address_of link_self.me, datagram, sizeof datagram))
        {
                security_check("cookie: a stranger's initiation that passes the gate", false);
                return;
        }
        link_tcp_heard(c, datagram, sizeof datagram);
        answered = security_waiting((b32)pair[1], got, sizeof got);
        security_check("cookie: under load the stranger is answered with a cookie, on its connection",
                       answered == 2 + WATERLINK_COOKIE_DATAGRAM && !c->broken &&
                               c->state == LINK_TCP_OPEN);
        security_check("cookie: and its connection has carried no datagram of a peer's",
                       c->frames == 0);
        (void)link_send_to(datagram, sizeof datagram, place, 40000);
        security_check("cookie: so it is sent none of its place's datagrams after",
                       security_waiting((b32)pair[1], got, sizeof got) == 0);
        link_self.now = now + LINK_TCP_FIRST + 1;
        for (positive at = 0; at < LINK_TCP_MOST; at++)
                link_tcp_self.conn[at].quiet = true;
        link_tcp_turn(link_self.now);
        security_check("cookie: and is closed at LINK_TCP_FIRST as any stranger's is",
                       c->state == LINK_TCP_FREE);

        link_self.server = false;
        link_tcp_close_all();
        (void)system_close(pair[1]);
        crypto_forget(address_of link_self.me, sizeof link_self.me);
}

//      The record of a key as the peers file has it now: false when it has none.
static p8 security_record(p8 address_to key, struct waterlink_peer address_to into)
{
        link_peers peers;
        struct waterlink_peer address_to peer;

        link_peers_load(address_of peers);
        peer = link_peer_keyed(address_of peers, key);
        if (peer)
                address_to into = address_to peer;
        return peer != null;
}

/*
        A greeting moves the record of a member its group paired to where it
        came from. Over Bluetooth, back through a relay and off the modem that
        is no place a network has, and it was written into the record all the
        same.
*/
static fn security_greeting_place(void)
{
        p8 group_key[32];
        p8 member[32];
        p8 offered[WATERLINK_NAME_MAX];
        p8 network[16];
        p8 bluetooth[16];
        p8 relayed[16];
        p8 nowhere[16];
        p16 relayed_port;
        p8 replaced;
        p8 accepted = false;
        positive old = 0;
        struct waterlink_peer record;
        static const p8 device[6] = {0x66, 0x55, 0x44, 0x33, 0x22, 0x11};

        if (system_random_fill(group_key, 32, 0) < 0 || system_random_fill(member, 32, 0) < 0 ||
            link_group_store((string_address) "seclab", group_key, WATERLINK_MAY_FILES, address_of replaced,
                             null, null) != 0)
        {
                security_check("greeting: a group in the scratch home's groups file", false);
                return;
        }
        //      The listener's copy of the groups, with no socket opened for it.
        memory_zero(address_of link_nearby, sizeof link_nearby);
        link_nearby.lan.socket = -1;
        if (link_groups_read(address_of link_nearby.groups, address_of old) < 0 ||
            link_nearby.groups.count != 1)
        {
                security_check("greeting: the group read back", false);
                return;
        }
        waterlink_group_keys_from(link_nearby.keys, link_nearby.groups.record[0].key,
                                  link_nearby.groups.record[0].namespace);
        security_place(network, 21);
        link_bluetooth_place_make(bluetooth, device);
        link_relay_place(3, relayed, address_of relayed_port);
        memory_zero(nowhere, sizeof nowhere);

        memory_zero(offered, sizeof offered);
        string_copy_bounded((string_address)offered, "secmember", sizeof offered);
        (void)link_pair_keep(0, member, offered, 1000, network, 22348, address_of accepted);
        security_check("greeting: a member's greeting from a network address keeps it there",
                       accepted && security_record(member, address_of record) &&
                               link_place_same(record.address, record.port, network, 22348) &&
                               record.seen == 1000);

        (void)link_pair_keep(0, member, offered, 1001, bluetooth, LINK_BLUETOOTH_CHANNEL, address_of accepted);
        security_check("greeting: one that came on Bluetooth leaves the record's place a network's",
                       accepted && security_record(member, address_of record) &&
                               link_place_same(record.address, record.port, network, 22348));
        security_check("greeting: and is stamped, so it is not taken twice", record.seen == 1001);

        (void)link_pair_keep(0, member, offered, 1002, relayed, relayed_port, address_of accepted);
        security_check("greeting: one that came back through a relay leaves it too",
                       accepted && security_record(member, address_of record) &&
                               link_place_same(record.address, record.port, network, 22348) &&
                               record.seen == 1002);

        (void)link_pair_keep(0, member, offered, 1003, nowhere, 0, address_of accepted);
        security_check("greeting: and one off the modem, which has no place",
                       accepted && security_record(member, address_of record) &&
                               link_place_same(record.address, record.port, network, 22348) &&
                               record.seen == 1003);

        security_place(network, 22);
        (void)link_pair_keep(0, member, offered, 1004, network, 22348, address_of accepted);
        security_check("greeting: a later one from another network address still moves it",
                       accepted && security_record(member, address_of record) &&
                               link_place_same(record.address, record.port, network, 22348));
        crypto_forget(group_key, sizeof group_key);
}

/*
        A machine says its public address once a session, and each one kept
        is the places file written whole. A session that said another with
        every frame wrote it every time.
*/
static fn security_public(void)
{
        struct link_session address_to s = link_self.session + 2;
        struct link_place kept[2];
        p8 payload[19];
        p8 last[16];
        positive count;

        memory_zero(s, sizeof(address_to s));
        if (system_random_fill(s->peer, 32, 0) < 0)
        {
                security_check("public: a key for the session's far end", false);
                return;
        }
        payload[0] = 'P';
        network_store_16(payload + 17, 22348);
        for (p8 said = 0; said < LINK_PUBLICS_MOST + 4; said++)
        {
                security_place(payload + 1, (p8)(100 + said));
                link_public_heard(s, payload, sizeof payload);
        }
        security_place(last, (p8)(100 + LINK_PUBLICS_MOST - 1));
        count = link_public_places(s->peer, kept, array_count(kept));
        security_check("public: a session's public address is kept, one record a machine",
                       count == 1 && kept[0].port == 22348);
        security_check("public: and a session changes it LINK_PUBLICS_MOST times and no more",
                       count == 1 && !memory_compare(kept[0].address, last, 16));

        //      Refused whatever the count: no port, no machine's address, a
        //      relay's stand-in, a place of Bluetooth's, a wrong length or type.
        memory_zero(s, sizeof(address_to s));
        (void)system_random_fill(s->peer, 32, 0);
        network_store_16(payload + 17, 0);
        security_place(payload + 1, 50);
        link_public_heard(s, payload, sizeof payload);
        network_store_16(payload + 17, 22348);
        memory_zero(payload + 1, 16);
        link_public_heard(s, payload, sizeof payload);
        {
                p16 port;
                static const p8 device[6] = {1, 2, 3, 4, 5, 6};

                link_relay_place(1, payload + 1, address_of port);
                link_public_heard(s, payload, sizeof payload);
                link_bluetooth_place_make(payload + 1, device);
                link_public_heard(s, payload, sizeof payload);
        }
        memory_fill(payload + 1, 0xff, 16);
        link_public_heard(s, payload, sizeof payload);
        security_place(payload + 1, 51);
        link_public_heard(s, payload, sizeof payload - 1);
        payload[0] = 'Q';
        link_public_heard(s, payload, sizeof payload);
        security_check("public: what is no machine's address, has no port or is no announcement is not kept",
                       link_public_places(s->peer, kept, array_count(kept)) == 0);
}

/*
        link group add - reads one line of standard input into a room of
        LINK_GROUP_LINE. A line that filled it was copied with no end, and
        read as text past the room.
*/
static fn security_key_line(void)
{
        static p8 line[2 * LINK_GROUP_LINE + 1];
        p8 made[LINK_GROUP_LINE];
        b32 ends[2];
        b32 refused;

        //      The last row: standard input is the pipe's from here on.
        memory_fill(line, 'a', sizeof line - 1);
        line[sizeof line - 1] = '\n';
        if (system_pipe(ends, 0) < 0)
        {
                security_check("key line: a pipe for standard input", false);
                return;
        }
        (void)system_write_all((positive)ends[1], line, sizeof line);
        (void)system_close((bipolar)ends[1]);
        (void)dup2(ends[0], 0);
        (void)system_close((bipolar)ends[0]);
        refused = link_group_text_take((string_address) "-", made);
        security_check("key line: a line that fills its room is refused, or ends inside it",
                       refused || memory_first_of(made, 0, sizeof made) != null);
}

b32 main(void)
{
        if (!security_scratch_home())
        {
                string_format(log_error, "link_security: HOME is not a scratch home (no "
                                         ".moonwater-test-scratch in it): run it through "
                                         "test/link_security.py, never against a real home\n");
                log_flush();
                return 2;
        }
        security_carrier();
        security_cookie();
        security_greeting_place();
        security_public();
        security_key_line();
        string_format(security_failed ? log_error : log, "link_security: %p of %p rows hold\n",
                      security_rows - security_failed, security_rows);
        log_flush();
        return security_failed ? 1 : 0;
}
