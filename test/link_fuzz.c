/*
        test/link_fuzz.c: every reader of the link that takes bytes another
        machine sent, or a file a person may have been handed, run over
        random and mutated inputs for a bounded time, under AddressSanitizer
        and UndefinedBehaviorSanitizer.

                frames      link_tcp_take, the frame reader of the TCP and
                            the Bluetooth (RFCOMM) streams: a stream of
                            frames cut by reads of any size
                body        waterlink_judge and waterlink_apply, the judge of
                            a datagram's body and what it hands on: bodies
                            the link itself filled, then mutated, each way
                            between two links
                relay       link_relay_heard, at the relay and at the asker:
                            RELAY datagrams sealed under a session's keys
                            with a box of anything, forwarded to a target on
                            loopback and answered from there with anything
                datagram    link_datagram, the listener's first look: any
                            kind and length, and initiations that pass the
                            gate with a body of noise, with and without load
                public      link_public_heard, the public address a machine
                            says
                places      link.places as a file of anything: the places,
                            the route records and the public ones read back
                records     link.groups, link.peers and link.bluetooth as
                            files of anything
                mdns        discovery_mdns_read, the local link's packet
                            reader: announcements and questions it made
                            itself, mutated, and noise
                gate        link_key_gate_step and link_key_gate_line, the
                            typed lines before a group's key changes, and
                            link_group_text_parse, the key's own text
                proxy       link_proxy_reply, a proxy's answer to CONNECT

        lib.c's copies, fills and compares are assembly the sanitizer does
        not see into, so here each is asked of the sanitizer before it runs
        (the macros below, for everything after lib.util.c); the judge, the
        apply, the seal and the mDNS name reader are assembly too, so what
        they are handed ends at a page nothing may touch, and what they hand
        on is held to its bounds here.

        Built as the Mac's link is, with the sanitizers, and run with HOME a
        scratch home that test/link_security.py makes (it refuses any other:
        the records targets write $HOME/Library/Application Support/moonwater):

            python3 test/link_security.py --scratch DIR --fuzz SECONDS [--seed N]

        Nothing leaves the machine: the link's own socket is closed (-1), and
        the relay's target is a socket of this process on 127.0.0.1. It
        answers 0 when the time ran out with nothing found, and prints the
        seed, which finds a failure again.

        Dawn Larsson - Apache-2.0 license
        github.com/dawnlarsson/moonwater
*/

#if !defined(__APPLE__)
#error "built as the Mac's link is; on Linux the link is a verb of the shell"
#endif

#include "../src/lib.util.c"

// The sanitizer's word on a span, before lib.c's assembly touches it.
extern void *__asan_region_is_poisoned(void *from, unsigned long size);

static inline void fuzz_span(const void *at, positive size)
{
        void *bad = size ? __asan_region_is_poisoned((void *)at, size) : (void *)0;

        if (bad)
                (void)*(volatile char *)bad; // the sanitizer says where, and stops
}

static inline void fuzz_copy(void *into, const void *from, positive size)
{
        fuzz_span(into, size);
        fuzz_span(from, size);
        memory_copy(into, from, size);
}

static inline void fuzz_zero(void *into, positive size)
{
        fuzz_span(into, size);
        memory_zero(into, size);
}

static inline void fuzz_fill(void *into, p8 value, positive size)
{
        fuzz_span(into, size);
        memory_fill(into, value, size);
}

static inline bipolar fuzz_compare(const void *first, const void *second, positive size)
{
        fuzz_span(first, size);
        fuzz_span(second, size);
        return (bipolar)memory_compare(first, second, size);
}

#undef memory_copy
#undef memory_zero
#undef memory_fill
#undef memory_compare
#define memory_copy(into, from, size) fuzz_copy((void *)(into), (const void *)(from), (positive)(size))
#define memory_zero(into, size) fuzz_zero((void *)(into), (positive)(size))
#define memory_fill(into, value, size) fuzz_fill((void *)(into), (p8)(value), (positive)(size))
#define memory_compare(first, second, size) fuzz_compare((const void *)(first), (const void *)(second), (positive)(size))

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

// The loop's own ---------------------------------------------------------------

static p64 fuzz_state;
//      How far the inputs got, said at the end: a target whose inputs all stop at the door proves nothing.
enum { REACH_FRAMES, REACH_BODIES, REACH_APPLIED, REACH_BOXES, REACH_FORWARDED, REACH_ANSWERED, REACH_PUBLIC, REACH_PLACES,
       REACH_RECORDS, REACH_MDNS, REACH_INSTANCES, REACH_CONFIRMED, REACH_LINES, REACH_HEADS, REACH_COUNT };
static const string_address fuzz_reach_names[REACH_COUNT] = {
    (string_address) "frames handed on whole", (string_address) "bodies the judge took", (string_address) "frames handed to the application",
    (string_address) "relay boxes opened", (string_address) "datagrams the relay forwarded to its target", (string_address) "answers the target sent a pair",
    (string_address) "public addresses kept", (string_address) "places read from files", (string_address) "records read from files",
    (string_address) "mDNS packets read as well formed", (string_address) "instances found in them", (string_address) "key changes confirmed",
    (string_address) "typed lines read", (string_address) "proxy heads taken"};
static positive fuzz_reach[REACH_COUNT];
static string_address fuzz_target = (string_address) "start";
static positive fuzz_round;

static p64 fuzz_next(void)
{
        fuzz_state ^= fuzz_state >> 12;
        fuzz_state ^= fuzz_state << 25;
        fuzz_state ^= fuzz_state >> 27;
        return fuzz_state * 0x2545f4914f6cdd1dull;
}

static positive fuzz_below(positive bound) { return bound ? (positive)(fuzz_next() % bound) : 0; }
static p8 fuzz_chance(positive in) { return fuzz_below(in) == 0; }

static fn fuzz_bytes(p8 address_to into, positive length)
{
        for (positive at = 0; at < length; at++)
                into[at] = (p8)fuzz_next();
}

//      A reader handed on something it should not have: said, and the run ends as a sanitizer's would.
static fn fuzz_fail(string_address what)
{
        string_format(log_error, "link_fuzz: FOUND in %s at round %p: %s\n", fuzz_target, fuzz_round, what);
        log_flush();
        __builtin_trap();
}

//      Some bytes changed as a careless or a hostile sender would: a few bits, a byte, a run, a length's bytes.
static fn fuzz_mutate(p8 address_to bytes, positive length)
{
        positive times = 1 + fuzz_below(4);

        while (length && times--)
        {
                positive at = fuzz_below(length);

                switch (fuzz_below(6))
                {
                case 0: bytes[at] ^= (p8)(1u << fuzz_below(8)); break;
                case 1: bytes[at] = (p8)fuzz_next(); break;
                case 2: bytes[at] = fuzz_chance(2) ? 0xff : 0; break;
                case 3: bytes[at] = (p8)(bytes[at] + (fuzz_chance(2) ? 1 : -1)); break;
                case 4:
                        for (positive run = fuzz_below(8); at < length && run--; at++)
                                bytes[at] = (p8)fuzz_next();
                        break;
                default:
                        if (at + 1 < length)
                                bytes[at] = 0xc0 | (p8)fuzz_below(64), bytes[at + 1] = (p8)fuzz_next(); // a DNS pointer, a big length
                }
        }
}

/*      Room of size bytes whose last byte is the last of its pages, the page
        after it one nothing may touch: what assembly reads or writes past the
        end stops the run. The same room every time for one slot. */
#define FUZZ_ROOMS 8
static struct
{
        p8 address_to base;
        positive mapped;
} fuzz_rooms[FUZZ_ROOMS];

static p8 address_to fuzz_room(positive slot, positive size)
{
        positive page = 16384, whole = (size + page - 1) / page * page;

        if (fuzz_rooms[slot].mapped < whole + page)
        {
                bipolar mapped = system_call_6(syscall(mmap), 0, whole + page, FILE_PROTECT_READ | FILE_PROTECT_WRITE,
                                               FILE_MAP_PRIVATE | FILE_MAP_ANONYMOUS, (positive)(bipolar)-1, 0);

                if (mapped < 0 && mapped > -4096)
                        fuzz_fail((string_address) "no memory for a guarded room");
                if (system_call_3(syscall(mprotect), (positive)mapped + whole, page, 0) < 0)
                        fuzz_fail((string_address) "a page could not be closed");
                fuzz_rooms[slot].base = (p8 address_to)mapped;
                fuzz_rooms[slot].mapped = whole + page;
        }
        return fuzz_rooms[slot].base + (fuzz_rooms[slot].mapped - page) - size;
}

//      A file of the scratch state written whole, 0600: what a reader finds there next.
static fn fuzz_file(string_address path, const p8 address_to bytes, positive length)
{
        bipolar handle = system_open_at_mode(AT_FDCWD, path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);

        if (handle < 0)
                fuzz_fail((string_address) "a scratch file could not be written");
        if (length)
                (void)system_write_all((positive)handle, (p8 address_to)bytes, length);
        system_close(handle);
}

// frames -----------------------------------------------------------------------

static struct
{
        const p8 address_to chunk;
        positive chunk_length;
        const p8 address_to hold;
        const p8 address_to stream; // the frames as they were made, a length before each
        positive expect;            // where the next frame's length is in it
        positive frames;
} fuzz_take;

static fn fuzz_take_sink(address_any context, p8 address_to datagram, positive length)
{
        const p8 address_to made = fuzz_take.stream + fuzz_take.expect;
        positive said = (positive)made[0] << 8 | made[1];
        p8 in_chunk = datagram >= fuzz_take.chunk && datagram + length <= fuzz_take.chunk + fuzz_take.chunk_length;
        p8 in_hold = datagram == fuzz_take.hold + 2;

        (void)context;
        if (!length || length > LINK_TCP_FRAME_MOST || !(in_chunk || in_hold))
                fuzz_fail((string_address) "a frame handed on outside the bytes read or the hold");
        if (length != said)
                fuzz_fail((string_address) "a frame handed on with another length than was sent");
        for (positive at = 0; at < length; at++)
                if (datagram[at] != made[2 + at])
                        fuzz_fail((string_address) "a frame handed on with other bytes than were sent");
        fuzz_take.expect += 2 + said;
        fuzz_take.frames++;
        fuzz_reach[REACH_FRAMES]++;
}

static fn fuzz_frames(void)
{
        static p8 stream[6 * (2 + LINK_TCP_FRAME_MOST) + 16];
        p8 hold[2 + LINK_TCP_FRAME_MOST];
        positive held = 0, used = 0, good = 0, sent = 0;
        p8 bad = false;

        //      Up to five frames, the last perhaps a length the link never sends (0, or past a datagram).
        for (positive frames = 1 + fuzz_below(5); frames--;)
        {
                positive length = fuzz_chance(6) ? 1 + fuzz_below(8) : 1 + fuzz_below(LINK_TCP_FRAME_MOST);

                if (fuzz_chance(12))
                {
                        length = fuzz_chance(2) ? 0 : LINK_TCP_FRAME_MOST + 1 + fuzz_below(64000);
                        bad = true;
                }
                stream[used] = (p8)(length >> 8), stream[used + 1] = (p8)length;
                used += 2;
                if (bad)
                        break;
                fuzz_bytes(stream + used, length);
                used += length;
                good++;
        }
        used += bad ? fuzz_below(8) : 0; // what follows a bad length is never looked at
        fuzz_take.stream = stream, fuzz_take.expect = 0, fuzz_take.frames = 0, fuzz_take.hold = hold;
        while (sent < used)
        {
                positive left = used - sent;
                positive length = 1 + fuzz_below(fuzz_chance(3) && left > 4 ? 4 : left);
                p8 chunk[length]; // its own bytes and no more: a read past them is seen
                bipolar took;

                memory_copy(chunk, stream + sent, length);
                fuzz_take.chunk = chunk, fuzz_take.chunk_length = length;
                took = link_tcp_take(hold, address_of held, chunk, length, fuzz_take_sink, null);
                sent += length;
                if (held > sizeof hold)
                        fuzz_fail((string_address) "more held than the hold has");
                if (took < 0)
                {
                        if (!bad || fuzz_take.frames != good)
                                fuzz_fail((string_address) "a stream of the link's own frames refused");
                        return;
                }
        }
        if (fuzz_take.frames != good || (bad && sent >= fuzz_take.expect + 2))
                fuzz_fail((string_address) "frames lost, or a length the link never sends taken");
}

// body -------------------------------------------------------------------------

static struct waterlink_link address_to fuzz_links[2];
static struct
{
        const p8 address_to body;
        positive length;
        const struct waterlink_link address_to link;
        positive frames;
} fuzz_judged;

static p8 fuzz_body_sink(address_any context, struct waterlink_frame address_to head, p8 address_to payload)
{
        const p8 address_to link = (const p8 address_to)fuzz_judged.link;
        p8 in_body = payload >= fuzz_judged.body && payload + head->length <= fuzz_judged.body + fuzz_judged.length;
        p8 in_link = payload >= link && payload + head->length <= link + sizeof(struct waterlink_link);
        positive sum = 0;

        (void)context;
        if (head->length > WATERLINK_FRAME_MAX || head->key >= WATERLINK_KEYS || !(in_body || in_link))
                fuzz_fail((string_address) "a frame handed to the application outside the body and the link");
        for (positive at = 0; at < head->length; at++)
                sum += payload[at];
        fuzz_judged.frames += 1 + (sum & 0);
        fuzz_reach[REACH_APPLIED]++;
        return !fuzz_chance(16); // now and then the application takes no more for now
}

static fn fuzz_body(void)
{
        static p8 payload[WATERLINK_FRAME_MAX];
        static p64 now = 1000000;
        positive from = fuzz_below(2);
        struct waterlink_link address_to sender, address_to receiver;
        p8 made[WATERLINK_PAYLOAD];
        p8 alone = false;
        positive used, length;
        p8 address_to body;
        struct waterlink_part address_to parts;
        bipolar count;

        for (positive at = 0; at < 2; at++)
                if (!fuzz_links[at])
                {
                        fuzz_links[at] = (struct waterlink_link address_to)fuzz_room(at, sizeof(struct waterlink_link));
                        waterlink_link_reset(fuzz_links[at]);
                }
        if (fuzz_chance(4000))
                waterlink_link_reset(fuzz_links[fuzz_below(2)]);
        sender = fuzz_links[from], receiver = fuzz_links[!from];
        now += fuzz_below(200000);

        //      What the link fills: a few frames posted, and whatever it owes the other way.
        for (positive posts = fuzz_below(4); posts--;)
        {
                p16 size = (p16)(fuzz_chance(3) ? fuzz_below(WATERLINK_FRAME_MAX + 1) : fuzz_below(64));
                p8 flags = (fuzz_chance(2) ? WATERLINK_FRAME_DURABLE : WATERLINK_FRAME_REPLACEABLE) |
                           (fuzz_chance(4) ? WATERLINK_FRAME_URGENT : 0) | (fuzz_chance(40) ? WATERLINK_FRAME_LAST : 0);

                fuzz_bytes(payload, size);
                (void)waterlink_post(sender, (p8)fuzz_below(fuzz_chance(8) ? 256 : 6), flags, payload, size, now);
        }
        memory_zero(made, sizeof made);
        used = waterlink_fill(sender, made, now, address_of alone);
        if (used > WATERLINK_PAYLOAD)
                fuzz_fail((string_address) "fill wrote more than a body holds");
        length = waterlink_box(used);

        //      As it was, changed a little, another length, or noise.
        switch (fuzz_below(8))
        {
        case 0: case 1: break;
        case 2: case 3: case 4: fuzz_mutate(made, length); break;
        case 5: length = 16 * (1 + fuzz_below(WATERLINK_PAYLOAD / 16)), fuzz_mutate(made, length); break;
        case 6: length = 16 * (1 + fuzz_below(WATERLINK_PAYLOAD / 16)), fuzz_bytes(made, length); break;
        default: length = fuzz_below(WATERLINK_PAYLOAD + 1); // not a box's length: the judge is handed it all the same
        }
        body = fuzz_room(2, length ? length : 1) + (length ? 0 : 1);
        memory_copy(body, made, length);
        parts = (struct waterlink_part address_to)fuzz_room(3, sizeof(struct waterlink_part) * WATERLINK_PARTS);
        count = waterlink_judge(body, length, parts);
        if (count > (bipolar)WATERLINK_PARTS)
                fuzz_fail((string_address) "the judge counted more parts than a body holds");
        if (count < 0)
                return;
        fuzz_reach[REACH_BODIES]++;
        for (bipolar at = 0; at < count; at++)
                if (parts[at].key >= WATERLINK_KEYS ||
                    (!(parts[at].flags & WATERLINK_FRAME_ACK) && (positive)parts[at].at + parts[at].more > length))
                        fuzz_fail((string_address) "the judge passed a part past the body's end");
        fuzz_judged.body = body, fuzz_judged.length = length, fuzz_judged.link = receiver;
        waterlink_apply(receiver, body, parts, (positive)count, now, fuzz_body_sink, null);
        for (positive key = 0; key < 4 && fuzz_chance(3); key++)
                waterlink_resume(receiver, (p8)fuzz_below(fuzz_chance(8) ? 256 : 8), fuzz_body_sink, null);
}

// relay, datagram ---------------------------------------------------------------

static struct link_keys fuzz_far;       // the far end's half of the session's keys
static p8 fuzz_target_key[32];          // a machine linked here: the relay's target
static p8 fuzz_target_place[16];
static p16 fuzz_target_port;
static bipolar fuzz_target_socket = -1; // where it listens, on 127.0.0.1
static p8 fuzz_place[16];

//      A session with a machine linked here, its keys known to both ends, and the peers file that has it and the target.
static struct link_session address_to fuzz_session(void)
{
        struct link_session address_to s = link_self.session;
        p8 send[16], receive[16];
        link_peers peers;

        if (s->used && !s->finished && s->now.live)
                return s;
        if (s->used)
                link_session_close(s);
        if (!link_session_open(s))
                fuzz_fail((string_address) "no memory for a session");
        fuzz_bytes(s->peer, 32);
        fuzz_bytes(send, sizeof send), fuzz_bytes(receive, sizeof receive);
        link_keys_install(address_of s->now, send, receive, 0x1111, 0x2222);
        link_keys_install(address_of fuzz_far, receive, send, 0x2222, 0x1111);
        fuzz_far.counter = 0;
        memory_copy(s->address, fuzz_place, 16);
        s->port = 22348;

        memory_zero(address_of peers, sizeof peers);
        memory_copy(peers.peer[0].key, s->peer, 32);
        string_copy_bounded((string_address)peers.peer[0].name, "asker", WATERLINK_NAME_MAX);
        memory_copy(peers.peer[0].address, fuzz_place, 16);
        peers.peer[0].port = 22348;
        memory_copy(peers.peer[1].key, fuzz_target_key, 32);
        string_copy_bounded((string_address)peers.peer[1].name, "target", WATERLINK_NAME_MAX);
        memory_copy(peers.peer[1].address, fuzz_target_place, 16);
        peers.peer[1].port = fuzz_target_port;
        peers.count = 2; // neither may do anything here: no request of theirs is ever run
        (void)link_peers_save(address_of peers);
        //      The asker's own slots, as if it had asked through this session's machine.
        for (positive at = 0; at < LINK_RELAY_SLOTS; at++)
        {
                link_relay_slots[at].used = at % 2 == 0;
                link_relay_slots[at].refused = 0;
                memory_copy(link_relay_slots[at].via, s->peer, 32);
                memory_copy(link_relay_slots[at].target, fuzz_target_key, 32);
        }
        return s;
}

static fn fuzz_setup_network(void)
{
        socket_address_internet6 self;
        b32 size = sizeof self;
        b32 zero = 0;
        p8 anywhere[16] = {0};
        p8 heard[16];

        link_self.socket = -1; // the link's own socket: nothing is sent from it
        link_address_v4(fuzz_place, 0xc0000207u);          // 192.0.2.7, a documentation address
        link_address_v4(fuzz_target_place, 0x7f000001u);   // the target: this process, on loopback
        fuzz_bytes(fuzz_target_key, 32);
        fuzz_target_port = 9;
        fuzz_target_socket = link_datagram_socket(AF_INET6);
        if (fuzz_target_socket < 0)
                return;
        (void)socket_option_set((b32)fuzz_target_socket, SOL_IPV6, IPV6_V6ONLY, address_of zero, sizeof zero);
        if (socket_bind((b32)fuzz_target_socket, address_of self, link_destination(address_of self, anywhere, 0)) < 0 ||
            socket_name((b32)fuzz_target_socket, address_of self, address_of size) < 0 ||
            !link_address_from_sockaddr(address_of self, heard, address_of fuzz_target_port) || !fuzz_target_port)
        {
                socket_close((b32)fuzz_target_socket);
                fuzz_target_socket = -1;
                fuzz_target_port = 9;
        }
}

//      A datagram of some kind of the link's, of a size it could be, with noise in it.
static positive fuzz_inner(p8 address_to into, positive room)
{
        struct waterlink_datagram head = {(p32)fuzz_below(8), fuzz_chance(2) ? 0x1111u : (p32)fuzz_next(), fuzz_below(4)};
        positive length = fuzz_chance(3) ? WATERLINK_DATAGRAM : fuzz_chance(2) ? 16 * fuzz_below(77) : fuzz_below(room + 1);

        if (length > room)
                length = room;
        fuzz_bytes(into, length);
        if (length >= 16 && !fuzz_chance(8))
                memory_copy(into, address_of head, 16);
        return length;
}

/*      What the last boxes held past their heads, before they were sealed: a
        datagram the relay forwards is some bytes of one of them, from its
        start. Loopback hands a datagram on a moment after it is sent (a
        Mac's does it from a thread of its own), so the one that comes now
        may be an earlier round's. */
#define FUZZ_RELAY_KEPT 512
static p8 fuzz_relay_plain[FUZZ_RELAY_KEPT][WATERLINK_DATAGRAM + 16];
static positive fuzz_relay_held[FUZZ_RELAY_KEPT];
static positive fuzz_relay_next;

static p8 fuzz_relay_was_boxed(const p8 address_to got, positive length)
{
        for (positive at = 0; at < FUZZ_RELAY_KEPT; at++)
                if (length <= fuzz_relay_held[at] && !memory_compare(got, fuzz_relay_plain[at], length))
                        return true;
        return false;
}

static fn fuzz_relay(void)
{
        struct link_session address_to s = fuzz_session();
        p64 now = link_self.now = link_now();
        p8 datagram[LINK_RELAY_DATAGRAM + 64];
        struct waterlink_datagram head = {LINK_KIND_RELAY, s->now.ours, fuzz_far.counter++};
        p8 address_to box = datagram + 16;
        positive inner = fuzz_inner(box + LINK_RELAY_HEAD, WATERLINK_DATAGRAM);
        positive said = fuzz_chance(6) ? fuzz_below(65536) : inner;
        positive used = LINK_RELAY_HEAD + inner, boxed = (used + 15) & ~(positive)15, length = 16 + boxed + 16;
        static const p8 ops[] = {LINK_RELAY_FORWARD, LINK_RELAY_FORWARD, LINK_RELAY_BACK, LINK_RELAY_BACK, LINK_RELAY_REFUSE, 0, 'X'};

        memory_copy(datagram, address_of head, 16);
        fuzz_bytes(box, LINK_RELAY_HEAD);
        box[0] = ops[fuzz_below(sizeof ops)];
        box[1] = (p8)(fuzz_chance(8) ? fuzz_next() : fuzz_below(LINK_RELAY_SLOTS + 1));
        network_store_16(box + 2, (p16)said);
        switch (fuzz_below(5))
        {
        case 0: case 1: memory_copy(box + 16, fuzz_target_key, 32); break; // a machine linked at the relay
        case 2: memory_copy(box + 16, s->peer, 32); break;                 // the asker itself
        case 3: memory_copy(box + 16, link_self.me.public, 32); break;     // the relay
        default: break;                                                    // nobody
        }
        memory_zero(box + used, boxed - used);
        memory_copy(fuzz_relay_plain[fuzz_relay_next], box + LINK_RELAY_HEAD, boxed - LINK_RELAY_HEAD);
        fuzz_relay_held[fuzz_relay_next] = boxed - LINK_RELAY_HEAD;
        fuzz_relay_next = (fuzz_relay_next + 1) % FUZZ_RELAY_KEPT;
        waterlink_seal_box(address_of fuzz_far.send, datagram, used, boxed);
        if (fuzz_chance(10))
                fuzz_mutate(datagram, length); // the tag no longer holds, or the head names no session
        if (fuzz_chance(20))
                length = fuzz_chance(2) ? 16 * fuzz_below(sizeof datagram / 16 + 1) : fuzz_below(sizeof datagram + 1);
        link_self.server = !fuzz_chance(3); // the relay's half, or the asker's
        {
                //      Its own bytes and no more. At the asker the datagram ends at a page nothing may touch, so the assembly that
                //      reads the inner datagram cannot read past it; at the relay it is on the stack, so a forward of more than the
                //      box held arrives at the target, below, and is seen there (a send past a closed page only fails).
                p8 on_stack[link_self.server && length ? length : 1];
                p8 address_to handed = link_self.server ? on_stack : fuzz_room(5, length ? length : 1) + (length ? 0 : 1);
                p64 opened = s->rx_packets;

                memory_copy(handed, datagram, length);
                (void)link_datagram(handed, length, fuzz_place, 22348, now);
                fuzz_reach[REACH_BOXES] += s->used && s->rx_packets > opened;
        }

        //      The target's answers: whatever came to it is what the relay may send (a kind of the link's, a datagram at most, and
        //      bytes a box held and no others), and it says anything back to each pair's socket, which the relay's turn reads.
        for (positive turn = 0; fuzz_target_socket >= 0 && turn < 4; turn++)
        {
                p8 got[WATERLINK_DATAGRAM + 64];
                bipolar came = socket_receive((b32)fuzz_target_socket, got, sizeof got, MSG_DONTWAIT, null, null);

                if (came < 0)
                        break;
                if (!link_relay_inner_good(got, (positive)came))
                        fuzz_fail((string_address) "the relay forwarded what is no datagram of the link's");
                if (!fuzz_relay_was_boxed(got, (positive)came))
                        fuzz_fail((string_address) "the relay forwarded bytes its asker's box did not hold");
                fuzz_reach[REACH_FORWARDED]++;
        }
        for (positive at = 0; fuzz_target_socket >= 0 && at < LINK_RELAYS_MOST; at++)
                if (link_relays[at].used && fuzz_chance(2))
                {
                        socket_address_internet6 pair, to;
                        b32 size = sizeof pair;
                        p8 pair_address[16], back[WATERLINK_DATAGRAM + 16];
                        p16 pair_port = 0;
                        positive back_length = fuzz_inner(back, sizeof back);

                        if (socket_name((b32)link_relays[at].socket, address_of pair, address_of size) < 0 ||
                            !link_address_from_sockaddr(address_of pair, pair_address, address_of pair_port) || !pair_port)
                                continue;
                        (void)socket_send((b32)fuzz_target_socket, back, back_length, MSG_NOSIGNAL, address_of to,
                                          link_destination(address_of to, fuzz_target_place, pair_port));
                        link_relays[at].quiet = false;
                        fuzz_reach[REACH_ANSWERED]++;
                }
        link_relays_turn(link_self.now = link_now());
        for (positive at = 0; at < LINK_RELAYS_MOST; at++)
                if (link_relays[at].used && fuzz_chance(200))
                        link_relay_let_go(link_relays + at);
        link_self.server = false;
}

static fn fuzz_datagram(void)
{
        p8 made[WATERLINK_DATAGRAM + 128];
        positive length = fuzz_inner(made, sizeof made);
        p64 now = link_self.now = link_now();

        (void)fuzz_session();
        link_self.server = !fuzz_chance(4);
        //      An initiation that passes the gate, its body noise: on to the admission, the cookie under load, and the handshake's reader.
        if (fuzz_chance(3))
        {
                struct waterlink_datagram head = {WATERLINK_KIND_INITIATE, 0, 0};

                length = WATERLINK_DATAGRAM;
                memory_zero(made, sizeof made);
                memory_copy(made, address_of head, 16);
                fuzz_bytes(made + 16, WATERLINK_INITIATE_BYTES - 16);
                waterlink_mac1(link_self.me.gate, made, WATERLINK_INITIATE_BYTES, made + WATERLINK_INITIATE_BYTES);
                if (fuzz_chance(2))
                        fuzz_bytes(made + WATERLINK_INITIATE_BYTES + 16, 16); // a mac2 of nothing
                if (fuzz_chance(2))
                {
                        link_self.admission.secret_made = now;
                        link_self.admission.arrivals.at = now, link_self.admission.arrivals.tokens = 0; // under load
                }
                else
                        memory_zero(address_of link_self.admission, sizeof link_self.admission);
                if (fuzz_chance(6))
                        fuzz_mutate(made, length);
        }
        {
                p8 handed[length ? length : 1];

                memory_copy(handed, made, length);
                (void)link_datagram(handed, length, fuzz_place, (p16)(fuzz_chance(2) ? 22348 : fuzz_next()), now);
        }
        link_self.server = false;
}

// public -----------------------------------------------------------------------

static fn fuzz_public(void)
{
        struct link_session address_to s = fuzz_session();
        positive length = fuzz_chance(3) ? 19 : fuzz_below(40);
        p8 payload[length ? length : 1];

        fuzz_bytes(payload, length);
        if (length && !fuzz_chance(4))
                payload[0] = 'P';
        if (length == 19 && fuzz_chance(2))
                link_address_v4(payload + 1, (p32)fuzz_next()); // a v4 address of any kind: 0, loopback, multicast, a machine's
        if (length == 19 && fuzz_chance(8))
                memory_copy(payload + 1, link_relay_prefix, sizeof link_relay_prefix);
        if (fuzz_chance(2000))
                s->publics = 0; // a new session's count
        {
                p8 kept = s->publics;

                link_public_heard(s, payload, length);
                fuzz_reach[REACH_PUBLIC] += s->publics != kept;
        }
}

// places, records ----------------------------------------------------------------

static fn fuzz_places(void)
{
        static p8 file[(LINK_PLACES_MAX + 12) * sizeof(struct link_place)];
        positive records = fuzz_below(fuzz_chance(8) ? LINK_PLACES_MAX + 12 : 24);
        positive length = records * sizeof(struct link_place) + (fuzz_chance(10) ? fuzz_below(sizeof(struct link_place)) : 0);
        static const p16 marks[] = {0, 0, 0, LINK_PLACE_ROUTE, LINK_PLACE_PUBLIC, 1, 0xffff};
        struct link_place into[LINK_PLACES_PER_PEER];
        struct link_place told[2];
        link_places places;
        p8 key[32];
        p8 first[16];
        positive count;

        if (length > sizeof file)
                length = sizeof file;
        fuzz_bytes(file, length);
        fuzz_bytes(key, sizeof key);
        for (positive at = 0; at < records && (at + 1) * sizeof(struct link_place) <= length; at++)
        {
                struct link_place place;

                memory_copy(address_of place, file + at * sizeof place, sizeof place);
                if (!fuzz_chance(4))
                        memory_copy(place.key, key, 32); // one machine's, mostly, so its reads find some
                if (!fuzz_chance(6))
                        place.reserved = marks[fuzz_below(array_count(marks))];
                if (fuzz_chance(2))
                        place.port = fuzz_chance(2) ? 22348 : (p16)fuzz_below(32768);
                memory_copy(file + at * sizeof place, address_of place, sizeof place);
        }
        fuzz_file(LINK_PLACES_PATH, file, length);

        link_places_load(address_of places);
        if (places.count > LINK_PLACES_MAX)
                fuzz_fail((string_address) "more places read than the file may hold");
        fuzz_reach[REACH_PLACES] += places.count;
        link_address_v4(first, 0xc0000209u);
        count = link_places_for(key, first, (p16)fuzz_next(), into);
        if (!count || count > LINK_PLACES_PER_PEER)
                fuzz_fail((string_address) "more places to try than there is room for");
        for (positive at = 0; at < count; at++)
                if (link_place_apart(into + at))
                        fuzz_fail((string_address) "a route or a public record handed on as a place to dial");
        if (link_public_places(key, told, array_count(told)) > array_count(told))
                fuzz_fail((string_address) "more public places than asked for");
        link_routes_known = false;
        {
                struct link_route address_to route = link_route_for(key, fuzz_chance(2));

                if (route)
                {
                        if (route->via >= LINK_ROUTES)
                                fuzz_fail((string_address) "a route record read as a route there is none of");
                        for (positive kind = 1; kind < LINK_ROUTES; kind++)
                                if (route->why[kind] >= LINK_WHYS || route->fails[kind] > LINK_ROUTE_FAILS_MOST)
                                        fuzz_fail((string_address) "a route record read past its tags or its count");
                        (void)link_route_left(route, (p8)(1 + fuzz_below(LINK_ROUTES - 1)), link_route_clock());
                        if (fuzz_chance(8))
                                (void)link_route_save(route);
                }
        }
        if (fuzz_chance(8))
        {
                p8 address[16];

                link_address_v4(address, (p32)fuzz_next());
                link_place_learn(key, address, (p16)fuzz_next());
                link_places_load(address_of places);
                if (places.count > LINK_PLACES_MAX)
                        fuzz_fail((string_address) "more places kept than the file may hold");
        }
}

static fn fuzz_records(void)
{
        static p8 file[(LINK_PEERS_MAX + 4) * sizeof(struct waterlink_peer)];
        positive which = fuzz_below(3);
        positive record = which == 0 ? sizeof(struct link_group_record) : which == 1 ? sizeof(struct waterlink_peer)
                                                                                    : sizeof(struct link_bluetooth_record);
        positive most = which == 0 ? LINK_GROUPS_MAX : which == 1 ? LINK_PEERS_MAX : LINK_BLUETOOTH_MOST;
        positive records = fuzz_below(fuzz_chance(8) ? most + 3 : 6);
        positive length = records * record + (fuzz_chance(10) ? fuzz_below(record) : 0);

        if (length > sizeof file)
                length = sizeof file;
        fuzz_bytes(file, length);
        //      Names that are names, now and then, so the readers keep some.
        for (positive at = 0; which < 2 && at < records && (at + 1) * record <= length; at++)
                if (!fuzz_chance(3))
                {
                        p8 address_to name = file + at * record + (which == 0 ? 0 : 32);

                        memory_zero(name, 32);
                        for (positive k = 0, size = 1 + fuzz_below(31); k < size; k++)
                                name[k] = (p8)('a' + fuzz_below(26));
                        if (fuzz_chance(6))
                                name[fuzz_below(32)] = (p8)fuzz_next();
                }
        if (which == 0)
        {
                link_groups groups;
                positive old = 0;

                fuzz_file(LINK_GROUPS_PATH, file, length);
                (void)link_groups_read(address_of groups, address_of old);
                if (groups.count > LINK_GROUPS_MAX || old > LINK_GROUPS_MAX)
                        fuzz_fail((string_address) "more groups read than a machine is in");
                for (positive at = 0; at < groups.count; at++)
                        if (!memory_first_of(groups.record[at].namespace, 0, sizeof groups.record[at].namespace))
                                fuzz_fail((string_address) "a group's name read with no end");
                fuzz_reach[REACH_RECORDS] += groups.count;
                (void)link_group_named(address_of groups, (string_address) "lab");
                if (link_groups_for_show(address_of groups) && groups.count > LINK_GROUPS_MAX)
                        fuzz_fail((string_address) "more groups shown than a machine is in");
        }
        else if (which == 1)
        {
                link_peers peers;

                fuzz_file(LINK_PEERS_PATH, file, length);
                link_peers_load(address_of peers);
                if (peers.count > LINK_PEERS_MAX)
                        fuzz_fail((string_address) "more machines read than are kept");
                for (positive at = 0; at < peers.count; at++)
                        if (!memory_first_of(peers.peer[at].name, 0, sizeof peers.peer[at].name))
                                fuzz_fail((string_address) "a machine's name read with no end");
                fuzz_reach[REACH_RECORDS] += peers.count;
                (void)link_peer_named(address_of peers, (string_address) "target");
                link_self.session[0].finished = true; // the peers file is no longer the session's: made again when next wanted
        }
        else
        {
                link_bluetooth_records kept;

                fuzz_file(LINK_BLUETOOTH_PATH, file, length);
                if (link_bluetooth_read(address_of kept) >= 0 && kept.count > LINK_BLUETOOTH_MOST)
                        fuzz_fail((string_address) "more Bluetooth addresses read than are kept");
        }
}

// mdns -------------------------------------------------------------------------

static fn fuzz_mdns(void)
{
        static struct discovery_mdns_found found;
        p8 made[1600];
        p8 instance[10], host[6];
        positive length = 0;
        p8 address_to packet;

        fuzz_bytes(instance, sizeof instance), fuzz_bytes(host, sizeof host);
        switch (fuzz_below(4))
        {
        case 0:
                length = discovery_mdns_query(address_of waterlink_mdns_service, made, sizeof made);
                break;
        case 1: case 2:
                length = discovery_mdns_announce(address_of waterlink_mdns_service, made, 512, instance, host, (p16)fuzz_next(),
                                                 fuzz_chance(2) ? (p32)fuzz_next() : 0, fuzz_chance(4) ? 0 : 120, (p16)fuzz_next(), null, 0);
                break;
        default:
                length = fuzz_below(fuzz_chance(4) ? sizeof made : 96);
                fuzz_bytes(made, length);
        }
        if (length > sizeof made)
                fuzz_fail((string_address) "an announcement longer than its room");
        if (length && !fuzz_chance(4))
                fuzz_mutate(made, length);
        if (length > 12 && fuzz_chance(6))
                made[4 + 2 * fuzz_below(4)] = 0xff, made[5 + 2 * fuzz_below(4)] = 0xff; // a count of everything
        if (fuzz_chance(8))
                length = fuzz_below(length + 1);
        packet = fuzz_room(4, length ? length : 1) + (length ? 0 : 1);
        memory_copy(packet, made, length);
        memory_zero(address_of found, sizeof found);
        fuzz_reach[REACH_MDNS] += discovery_mdns_read(address_of waterlink_mdns_service, packet, length, address_of found) != 0;
        fuzz_reach[REACH_INSTANCES] += found.count;
        if (found.count > DISCOVERY_MDNS_FOUND_MAX || found.question_length > sizeof found.question)
                fuzz_fail((string_address) "more found in a packet than there is room for");
        for (positive at = 0; at < found.count; at++)
                if (found.instance[at].label_length > sizeof found.instance[at].label)
                        fuzz_fail((string_address) "an instance's label longer than a label");
}

// gate, proxy --------------------------------------------------------------------

static fn fuzz_typed(p8 address_to into, positive room)
{
        static const char phrase[] = LINK_KEY_GATE_PHRASE;
        positive length = fuzz_chance(2) ? sizeof phrase - 1 : fuzz_below(room);

        if (length >= room)
                length = room - 1;
        fuzz_bytes(into, length);
        for (positive at = 0; at < length; at++)
                if (!into[at])
                        into[at] = ' ';
        if (!fuzz_chance(3) && length >= sizeof phrase - 1)
                memory_copy(into, phrase, sizeof phrase - 1);
        if (fuzz_chance(4) && length)
                into[fuzz_below(length)] ^= (p8)(1u << fuzz_below(7));
        into[length] = 0;
        for (positive at = 0; at < length; at++)
                if (!into[at])
                        into[at] = ' ';
}

static fn fuzz_gate(void)
{
        link_key_gate gate;
        p8 typed[2][96];
        p64 at[2] = {1000 + fuzz_below(130), 1000 + fuzz_below(130)};
        p8 right[2];
        p8 joined;

        link_key_gate_open(address_of gate, 1000, LINK_KEY_GATE_SECONDS);
        for (positive step = 0; step < 2; step++)
        {
                fuzz_typed(typed[step], sizeof typed[step]);
                right[step] = string_equals((string_address)typed[step], LINK_KEY_GATE_PHRASE) && at[step] < 1000 + LINK_KEY_GATE_SECONDS;
        }
        joined = link_key_gate_step(address_of gate, fuzz_chance(20) ? null : (string_address)typed[0], at[0]);
        if (joined)
                fuzz_fail((string_address) "one answer changed a group's key");
        if (gate.state == LINK_KEY_GATE_SECOND && !right[0])
                fuzz_fail((string_address) "a wrong or late first answer was taken");
        joined = link_key_gate_step(address_of gate, (string_address)typed[1], at[1]);
        if (joined != (gate.state == LINK_KEY_GATE_CONFIRMED) || (joined && !(right[0] && right[1])))
                fuzz_fail((string_address) "a key changed without both answers right and in time");
        fuzz_reach[REACH_CONFIRMED] += joined;

        //      The terminal's half, a pipe standing for it: a line of anything, cut by its end, a newline, or the room.
        if (fuzz_chance(4))
        {
                b32 ends[2];
                p8 line[LINK_KEY_GATE_LINE];
                p8 said[200];
                positive length = fuzz_below(sizeof said);
                bipolar got;

                if (system_pipe(ends, 0) < 0)
                        return;
                fuzz_bytes(said, length);
                if (length && fuzz_chance(2))
                        said[fuzz_below(length)] = '\n';
                (void)system_write_all((positive)ends[1], said, length);
                (void)system_close((bipolar)ends[1]);
                memory_fill(line, 0x7e, sizeof line);
                got = link_key_gate_line((bipolar)ends[0], line, sizeof line, link_boot_seconds() + 5);
                (void)system_close((bipolar)ends[0]);
                if (got >= (bipolar)sizeof line || (got >= 0 && line[got] != 0))
                        fuzz_fail((string_address) "a typed line kept past its room, or with no end");
                fuzz_reach[REACH_LINES] += got >= 0;
        }
        //      A group's key as text, and a machine's.
        {
                p8 text[LINK_GROUP_LINE + 1];
                p8 name[WATERLINK_NAMESPACE_MAX], key[32];
                positive length = fuzz_below(sizeof text);

                fuzz_typed(text, length + 1);
                if (length > 4 && fuzz_chance(2))
                        text[fuzz_below(length)] = ':';
                (void)link_group_text_parse((string_address)text, name, key);
                (void)link_key_parse((string_address)text, key);
        }
}

static fn fuzz_proxy(void)
{
        static const char good[] = "HTTP/1.1 200 Connection established\r\nProxy-agent: x\r\n\r\n";
        p8 made[LINK_PROXY_HEAD_MOST + 64];
        positive length = fuzz_chance(2) ? sizeof good - 1 : fuzz_below(sizeof made);
        bipolar head;

        fuzz_bytes(made, length);
        if (!fuzz_chance(3))
                memory_copy(made, good, length < sizeof good - 1 ? length : sizeof good - 1);
        if (fuzz_chance(2))
                fuzz_mutate(made, length);
        {
                p8 handed[length ? length : 1];

                memory_copy(handed, made, length);
                head = link_proxy_reply(handed, length);
        }
        if (head > (bipolar)length)
                fuzz_fail((string_address) "a proxy's head longer than what it sent");
        fuzz_reach[REACH_HEADS] += head > 0;
}

// The run ------------------------------------------------------------------------

static p8 fuzz_scratch_home(void)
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

//      A number as the driver writes one: its digits, whatever their count (a seed is any 64 bits).
static p64 fuzz_number(string_address text)
{
        p64 value = 0;

        for (; text && *text >= '0' && *text <= '9'; text++)
                value = value * 10 + (p64)(*text - '0');
        return value;
}

b32 main(void)
{
        static const struct
        {
                string_address name;
                fn (address_to run)(void);
                positive each; // how many of it a round has: the cheap ones more
        } targets[] = {
            {(string_address) "frames", fuzz_frames, 8},   {(string_address) "body", fuzz_body, 16},
            {(string_address) "relay", fuzz_relay, 4},     {(string_address) "datagram", fuzz_datagram, 4},
            {(string_address) "public", fuzz_public, 4},   {(string_address) "places", fuzz_places, 1},
            {(string_address) "records", fuzz_records, 1}, {(string_address) "mdns", fuzz_mdns, 16},
            {(string_address) "gate", fuzz_gate, 4},       {(string_address) "proxy", fuzz_proxy, 8},
        };
        string_address address_to words = program_argument_list();
        positive count = (positive)program_argument_count();
        positive seconds = count > 1 ? (positive)fuzz_number(words[1]) : 10;
        p64 seed = count > 2 ? fuzz_number(words[2]) : 0;
        positive runs[array_count(targets)] = {0};
        p64 started, until;
        p8 secret[32];

        if (!fuzz_scratch_home())
        {
                string_format(log_error, "link_fuzz: HOME is not a scratch home (no .moonwater-test-scratch in it): run it "
                                         "through test/link_security.py --fuzz, never against a real home\n");
                log_flush();
                return 2;
        }
        (void)system_signal_install(SIGSYS, (positive)SIG_IGN, 0, 0, null);
        (void)system_signal_install(SIGPIPE, (positive)SIG_IGN, 0, 0, null);
        if (!seed)
                seed = system_clock_ns(0) | 1;
        fuzz_state = seed;
        string_format(log, "link_fuzz: %p seconds, seed %p\n", seconds, (positive)seed);
        log_flush();
        fuzz_bytes(secret, sizeof secret);
        waterlink_identity_from(address_of link_self.me, secret);
        link_nearby.lan.socket = -1;
        fuzz_setup_network();

        started = link_now();
        until = started + (p64)seconds * 1000000;
        while (link_now() < until)
        {
                fuzz_round++;
                for (positive at = 0; at < array_count(targets); at++)
                        for (positive each = 0; each < targets[at].each; each++)
                        {
                                fuzz_target = targets[at].name;
                                targets[at].run();
                                runs[at]++;
                        }
        }
        for (positive at = 0; at < array_count(targets); at++)
                string_format(log, "  %s  %p runs\n", targets[at].name, runs[at]);
        for (positive at = 0; at < REACH_COUNT; at++)
                string_format(log, "  reached: %p %s\n", fuzz_reach[at], fuzz_reach_names[at]);
        for (positive at = 0; at < LINK_DROPS; at++)
                string_format(log, "  reached: %p initiations and datagrams dropped as %s\n", (positive)link_self.state.drops.count[at], link_drop_tags[at]);
        string_format(log, "link_fuzz: nothing found in %p rounds (seed %p)\n", fuzz_round, (positive)seed);
        log_flush();
        return 0;
}
