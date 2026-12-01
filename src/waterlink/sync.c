/*
        The sessions that move a lot of bytes: `link bench` and `link sync`.

                link bench NAME [--size MB] [--keys N]
                        random bytes and zeros pushed each way, and what the
                        link did with them: the round trip idle and under
                        load, what was sent again and lost, how long each of
                        the limits held the sender back, the slots in use,
                        and the time spent sealing and opening

        Both are sessions of their own kind beside push and pull, asked for
        with one request ('B', 'Y') and then carried as messages: an op byte
        and the body's length, four bytes little endian, then the body, cut
        into frames on a key of the session's (LINK_KEY_APP_UP from the
        client, LINK_KEY_APP_DOWN back), as the Files sessions' are. A
        message is read only once it is whole, and judged before it is used;
        no message is longer than LINK_FS_MSG_MAX.

        Data that is not a message rides the lanes, keys of their own each
        way (LINK_KEY_APP_DATA, LINK_KEY_APP_BACK): the bench's bytes as
        they are, so what it measures is the link and nothing above it.

        Included by service.c after the push's packing and before the
        request is read, so both ends are the same code: s->app is the
        session's, made when the request is taken at the machine and when
        the client asks.

        Dawn Larsson - Apache-2.0 license
        github.com/dawnlarsson/moonwater
*/

#ifndef WATERLINK_SYNC_INCLUDED
#define WATERLINK_SYNC_INCLUDED

#define LINK_KEY_APP_UP 20   // client to machine, durable: the session's messages
#define LINK_KEY_APP_DOWN 21 // machine to client, durable: the answers
#define LINK_KEY_APP_PING 22 // client to machine, urgent: a stamp, echoed
#define LINK_KEY_APP_PONG 23 // machine to client, urgent: the stamp back
#define LINK_KEY_APP_DATA 24 // the first lane, client to machine
#define LINK_KEY_APP_BACK 32 // the first lane, machine to client
#define LINK_APP_LANES 8     // lanes each way
#define LINK_KEY_APP_LAST (LINK_KEY_APP_BACK + LINK_APP_LANES - 1)
#define LINK_APP_HEAD 5      // a message's op and its body's length
#define LINK_APP_BACKLOG (1u << 20) // queued and not yet posted, before a producer waits

_Static_assert(LINK_KEY_APP_LAST < WATERLINK_KEYS, "the lanes are keys");

struct link_bench;
struct link_sync;

/*      A session's own state, at either end. The messages read are kept per
        key they come on, since two keys' frames have no order between them;
        what is said waits in out until the link has room for it. */
struct link_app {
        p8 kind;   // LINK_KIND_BENCH or LINK_KIND_SYNC
        p8 done;   // the client's work is over, and the session ends with status
        b32 status;
        p64 paused; // the keys whose frames were not taken, a bit each
        struct link_fs_buf in[LINK_APP_LANES + 1]; // the message key's, then each lane's
        struct link_fs_buf out;
        struct link_fs_buf lane_out[LINK_APP_LANES];
        struct link_bench address_to bench;
        struct link_sync address_to sync;
};

static p8 link_hear(address_any context, struct waterlink_frame address_to head,
                    p8 address_to payload);

static address_any link_app_map(positive bytes)
{
        bipolar mapped = system_call_6(syscall(mmap), 0, bytes,
                                       FILE_PROTECT_READ | FILE_PROTECT_WRITE,
                                       FILE_MAP_PRIVATE | FILE_MAP_ANONYMOUS,
                                       (positive)(bipolar)-1, 0);

        if (mapped < 0 && mapped > -4096)
                return null;
        memory_zero((address_any)mapped, bytes);
        return (address_any)mapped;
}

static fn link_app_unmap(address_any at, positive bytes)
{
        if (at)
                system_call_2(syscall(munmap), (positive)at, bytes);
}

/*      A message on the end of out: its head, then its body. */
static p8 link_app_say(struct link_fs_buf address_to out, p8 op,
                       const p8 address_to body, positive length)
{
        p8 head[LINK_APP_HEAD];

        if (length > LINK_FS_MSG_MAX)
                return false;
        head[0] = op;
        memory_store_unaligned(p32, head + 1, (p32)length);
        return link_fs_buf_append(out, head, LINK_APP_HEAD) &&
               (!length || link_fs_buf_append(out, body, length));
}

/*      What is waiting to be posted on one buffer. */
static positive link_app_backlog(struct link_fs_buf address_to out)
{
        return out->len - out->pos;
}

static b32 link_app_take(struct link_session address_to s, p8 key,
                         p8 op, const p8 address_to body, positive length);

/*      Every whole message in one key's buffer, in order. A message the
        session cannot use ends it: s->finished at the machine, a failed
        sync at the client. Answers false while what was said back is more
        than LINK_APP_BACKLOG: the frame is then held, and offered again. */
static p8 link_app_messages(struct link_session address_to s, p8 key,
                            struct link_fs_buf address_to in,
                            p8 address_to payload, positive length)
{
        struct link_app address_to app = s->app;

        if (link_app_backlog(address_of app->out) > 2 * LINK_APP_BACKLOG)
                return false;
        if (!link_fs_buf_append(in, payload, length))
        {
                s->finished = true;
                return true;
        }
        while (in->len - in->pos >= LINK_APP_HEAD && !s->finished && !app->done)
        {
                const p8 address_to at = in->data + in->pos;
                p32 body = memory_load_unaligned(p32, at + 1);

                if (body > LINK_FS_MSG_MAX)
                {
                        s->finished = true;
                        break;
                }
                if (in->len - in->pos < LINK_APP_HEAD + (positive)body)
                        break;
                in->pos += LINK_APP_HEAD + (positive)body;
                if (link_app_take(s, key, at[0], at + LINK_APP_HEAD, body) < 0)
                        s->finished |= link_self.server;
        }
        if (in->pos == in->len)
                in->pos = in->len = 0;
        return true;
}

/*      A number with places, as text: 569 with two places is 5.69. */
static positive link_app_fixed(p8 address_to into, p64 value, p32 places)
{
        p64 scale = 1;
        positive used;

        for (p32 at = 0; at < places; at++)
                scale *= 10;
        used = positive_into(into, (positive)(value / scale));
        if (places)
        {
                p64 rest = value % scale;

                into[used++] = '.';
                for (p64 digit = scale / 10; digit; digit /= 10)
                        into[used++] = (p8)('0' + rest / digit % 10);
        }
        into[used] = 0;
        return used;
}

/*      Bytes as megabytes (2^20) with one place, or kilobytes below one. */
static string_address link_app_size(p8 address_to into, p64 bytes)
{
        positive used;

        if (bytes < (1ull << 20))
        {
                used = link_app_fixed(into, bytes * 10 / 1024, 1);
                memory_copy(into + used, " KB", 4);
        }
        else
        {
                used = link_app_fixed(into, bytes * 10 / (1ull << 20), 1);
                memory_copy(into + used, " MB", 4);
        }
        return (string_address)into;
}

// The bench ------------------------------------------------------------------

/*
        What one end did over one phase: its counters at the end less its
        counters at the start, and the time each of the sender's limits held
        it, sampled at every turn and charged with the time until the next.
        The far side sends its own as a report, the same bytes.

        The limits are the three a sender waits on: every slot taken (the
        application can post nothing until an acknowledgement frees one), the
        window full (the path is said to carry no more), and a key's window
        (it may run only WATERLINK_KEY_WINDOW frames past its oldest frame
        the far side has not taken). Whichever held it most is where the
        time goes.
*/
struct link_bench_side {
        p64 bytes;      // data posted (sender) or taken (receiver)
        p64 elapsed;    // microseconds, as this end timed the phase
        p64 datagrams_out, datagrams_in;
        p64 sent, resent, lost, timeouts; // frames
        p64 seal_ns, sealed, open_ns, opened;
        p64 sampled;    // microseconds the samples cover
        p64 slots_time; // slots in use, times microseconds
        p64 slots_most;
        p64 flight_time; // bytes in flight, times microseconds
        p64 send_ns, sends; // in the socket's send calls
        p64 full_slots, full_window; // microseconds
        p64 full_key[LINK_APP_LANES];
        p64 rtt;    // the link's smoothed round trip at the end, microseconds
        p64 window; // and its window, bytes
};

#define LINK_BENCH_PINGS 20         // round trips asked for idle
#define LINK_BENCH_PING_EVERY 10000 // microseconds between round trips under load
#define LINK_BENCH_RTTS 4096
#define LINK_BENCH_RANDOM 65536

enum {
        LINK_BENCH_WAITING = 0, // for the yes
        LINK_BENCH_IDLE,        // the round trips with nothing else going
        LINK_BENCH_NEXT,        // a phase to begin
        LINK_BENCH_RUNNING,
        LINK_BENCH_QUITTING,
};

struct link_bench {
        p8 stage;
        p8 phase;   // 0 up random, 1 up zeros, 2 down random, 3 down zeros
        p8 lanes;
        p8 sending; // this end posts the phase's bytes
        p8 random_content;
        p8 reported; // the far side's report of the phase came
        p8 finished; // the machine: every byte posted, waiting on the acknowledgements
        p64 size;    // bytes a phase
        p64 posted, taken;
        p64 started, ended;
        p64 sampled_at; // the last sample, 0 for none
        p64 held_used;  // the slots in use it saw
        p64 held_flight; // and the bytes in flight
        p32 held;       // and what held the sender: 1 the slots, 2 the window, 4 << lane a key's window
        p64 ping_sent;  // the round trip out, 0 for none
        p64 ping_next;  // when the next may go
        p32 rtt[LINK_BENCH_RTTS];
        positive rtts;
        struct link_bench_side start, there;
        p8 random[LINK_BENCH_RANDOM];
};

//      Its counters as they stand: what a phase's start and end are.
static fn link_bench_snapshot(struct link_session address_to s,
                              struct link_bench_side address_to into)
{
        struct waterlink_link address_to link = s->link;

        into->datagrams_out = s->tx_packets;
        into->datagrams_in = s->rx_packets;
        into->sent = link->sent;
        into->resent = link->retransmitted;
        into->lost = link->lost;
        into->timeouts = link->timeouts;
        into->seal_ns = link_bench_seal_ns;
        into->sealed = link_bench_sealed;
        into->send_ns = link_bench_send_ns;
        into->sends = link_bench_sends;
        into->open_ns = link_bench_open_ns;
        into->opened = link_bench_opened;
}

//      The end less the start, the samples kept, and the link as it ends.
static fn link_bench_close_side(struct link_session address_to s,
                                struct link_bench address_to b,
                                struct link_bench_side address_to into, p64 now)
{
        struct link_bench_side last = b->start;

        link_bench_snapshot(s, address_of last);
        into->datagrams_out = last.datagrams_out - b->start.datagrams_out;
        into->datagrams_in = last.datagrams_in - b->start.datagrams_in;
        into->sent = last.sent - b->start.sent;
        into->resent = last.resent - b->start.resent;
        into->lost = last.lost - b->start.lost;
        into->timeouts = last.timeouts - b->start.timeouts;
        into->seal_ns = last.seal_ns - b->start.seal_ns;
        into->sealed = last.sealed - b->start.sealed;
        into->send_ns = last.send_ns - b->start.send_ns;
        into->sends = last.sends - b->start.sends;
        into->open_ns = last.open_ns - b->start.open_ns;
        into->opened = last.opened - b->start.opened;
        into->bytes = b->sending ? b->posted : b->taken;
        into->elapsed = link_age(now, b->started);
        into->sampled = b->start.sampled;
        into->slots_time = b->start.slots_time;
        into->slots_most = b->start.slots_most;
        into->flight_time = b->start.flight_time;
        into->full_slots = b->start.full_slots;
        into->full_window = b->start.full_window;
        memory_copy(into->full_key, b->start.full_key, sizeof into->full_key);
        into->rtt = s->link->smoothed;
        into->window = s->link->window;
}

//      Whether a key has a frame waiting that its window holds back.
static p8 link_bench_key_held(struct waterlink_link address_to link, p8 key)
{
        p32 at = link->sending[key].first;

        if (!link->queued[key])
                return false;
        for (positive guard = 0; at != WATERLINK_NONE && guard < WATERLINK_SLOTS; guard++)
        {
                if (link->slot[at].state == WATERLINK_SLOT_QUEUED)
                        return waterlink_key_blocked(link, link->slot + at);
                at = link->slot[at].chain;
        }
        return false;
}

/*      The sender's limits as a turn leaves them, after its flush: what holds
        it while it waits. The time since the last look is charged to what was
        seen then, and what is seen now waits for the next. The phase's totals
        live in b->start's sample fields, which a snapshot does not touch. */
static fn link_bench_sample(struct link_session address_to s,
                            struct link_bench address_to b, p8 first_key, p64 now)
{
        struct waterlink_link address_to link = s->link;
        p64 span = b->sampled_at ? link_age(now, b->sampled_at) : 0;

        if (!b->sending || b->stage != LINK_BENCH_RUNNING)
        {
                b->sampled_at = 0;
                return;
        }
        if (span)
        {
                b->start.sampled += span;
                b->start.slots_time += b->held_used * span;
                b->start.flight_time += b->held_flight * span;
                if (b->held & 1)
                        b->start.full_slots += span;
                if (b->held & 2)
                        b->start.full_window += span;
                for (p8 lane = 0; lane < b->lanes; lane++)
                        if (b->held & (4u << lane))
                                b->start.full_key[lane] += span;
        }
        b->sampled_at = now;
        b->held_used = WATERLINK_SLOTS - link->free_count;
        b->held_flight = link->in_flight;
        if (b->held_used > b->start.slots_most)
                b->start.slots_most = b->held_used;
        b->held = (link->free_count <= 4 ? 1u : 0) | (link->in_flight >= link->window ? 2u : 0);
        for (p8 lane = 0; lane < b->lanes; lane++)
                if (link_bench_key_held(link, (p8)(first_key + lane)))
                        b->held |= 4u << lane;
}

static fn link_bench_phase_begin(struct link_session address_to s,
                                 struct link_bench address_to b, p8 sending,
                                 p8 random_content, p64 size, p8 lanes, p64 now)
{
        memory_zero(address_of b->start, sizeof b->start);
        link_bench_snapshot(s, address_of b->start);
        b->sending = sending;
        b->random_content = random_content;
        b->size = size;
        b->lanes = lanes;
        //      The machine's count of what came is not begun again here: a
        //      lane's frames and the message that asked for them have no order
        //      between them, so the first bytes may come before it. It is the
        //      phase's report that takes them off (link_bench_turn).
        b->posted = 0;
        if (!link_self.server)
                b->taken = 0;
        b->started = now;
        b->sampled_at = 0;
        b->held = 0;
        b->held_used = 0;
        b->reported = b->finished = false;
}

/*      Frames of the phase's bytes on the lanes, in turn, while the link has
        room, keeping a few slots back for the round trips and the messages. */
static fn link_bench_post(struct link_session address_to s,
                          struct link_bench address_to b, p8 first_key)
{
        static p8 zeros[WATERLINK_FRAME_MAX]; // in the bss: a constant would be read only data, in the hot set

        while (b->posted < b->size && waterlink_room(s->link) > 4)
        {
                positive length = b->size - b->posted < WATERLINK_FRAME_MAX
                                          ? (positive)(b->size - b->posted)
                                          : WATERLINK_FRAME_MAX;
                positive frame = (positive)(b->posted / WATERLINK_FRAME_MAX);
                const p8 address_to from = b->random_content
                                                   ? b->random + frame * 1031 % (LINK_BENCH_RANDOM - WATERLINK_FRAME_MAX)
                                                   : zeros;
                p8 key = (p8)(first_key + frame % b->lanes);

                if (!waterlink_post(s->link, key, WATERLINK_FRAME_DURABLE,
                                    (address_any)from, (p16)length, link_self.now))
                        break;
                b->posted += length;
        }
}

//      Every lane of the phase taken by the far side: the sender's phase is over.
static p8 link_bench_acknowledged(struct link_session address_to s,
                                  struct link_bench address_to b, p8 first_key)
{
        for (p8 lane = 0; lane < b->lanes; lane++)
                if (s->link->sending[first_key + lane].first != WATERLINK_NONE)
                        return false;
        return true;
}

/*      The machine's half: a phase asked for ('u' up, 'd' down: content, size
        and lanes), its report when it is over ('U', 'D': the machine's side),
        and the end ('q', answered 'Q'). */
static b32 link_bench_take(struct link_session address_to s, p8 op,
                           const p8 address_to body, positive length)
{
        struct link_app address_to app = s->app;
        struct link_bench address_to b = app->bench;

        if (link_self.server)
        {
                if ((op == 'u' || op == 'd') && length == 10)
                {
                        p64 size = memory_load_unaligned(p64, body + 1);
                        p8 lanes = body[9];

                        if (!lanes || lanes > LINK_APP_LANES || !size || size > (64ull << 30) ||
                            b->stage == LINK_BENCH_RUNNING)
                                return -1;
                        link_bench_phase_begin(s, b, op == 'd', body[0] != 0, size, lanes, link_self.now);
                        b->stage = LINK_BENCH_RUNNING;
                        return 0;
                }
                if (op == 'q' && !length)
                {
                        (void)link_app_say(address_of app->out, 'Q', null, 0);
                        b->stage = LINK_BENCH_QUITTING;
                        return 0;
                }
                return -1;
        }
        if ((op == 'U' || op == 'D') && length == sizeof(struct link_bench_side) &&
            b->stage == LINK_BENCH_RUNNING)
        {
                memory_copy(address_of b->there, body, length);
                b->reported = true;
                return 0;
        }
        if (op == 'Q' && !length && b->stage == LINK_BENCH_QUITTING)
        {
                app->done = true;
                app->status = 0;
                return 0;
        }
        return -1;
}

//      A lane's bytes, counted and dropped; a round trip's stamp, echoed.
static p8 link_bench_hear(struct link_session address_to s, p8 key,
                          p8 address_to payload, positive length)
{
        struct link_bench address_to b = s->app->bench;
        p8 first = link_self.server ? LINK_KEY_APP_DATA : LINK_KEY_APP_BACK;

        if (key >= first && key < first + LINK_APP_LANES)
        {
                b->taken += length;
                return true;
        }
        if (link_self.server && key == LINK_KEY_APP_PING && length == 9 && payload[0] == 'p')
        {
                //      Not now when there is no room: held, and taken again.
                return waterlink_post(s->link, LINK_KEY_APP_PONG,
                                      WATERLINK_FRAME_DURABLE | WATERLINK_FRAME_URGENT,
                                      payload, (p16)length, link_self.now);
        }
        if (!link_self.server && key == LINK_KEY_APP_PONG && length == 9 && payload[0] == 'p' &&
            b->ping_sent && memory_load_unaligned(p64, payload + 1) == b->ping_sent)
        {
                p64 now = link_now();

                if (b->rtts < LINK_BENCH_RTTS)
                        b->rtt[b->rtts++] = (p32)link_age(now, b->ping_sent);
                b->ping_sent = 0;
                //      Idle, the next at once; under load, one every so often.
                b->ping_next = b->stage == LINK_BENCH_RUNNING ? now + LINK_BENCH_PING_EVERY : now;
                return true;
        }
        return true;
}

static fn link_bench_ping(struct link_session address_to s,
                          struct link_bench address_to b, p64 now)
{
        p8 payload[9];

        if (b->ping_sent || now < b->ping_next || waterlink_room(s->link) < 2)
                return;
        payload[0] = 'p';
        memory_store_unaligned(p64, payload + 1, now);
        if (waterlink_post(s->link, LINK_KEY_APP_PING,
                           WATERLINK_FRAME_DURABLE | WATERLINK_FRAME_URGENT,
                           payload, 9, now))
                b->ping_sent = now;
}

//      The round trips measured, as a line: median, least and most.
static fn link_bench_rtts_say(struct link_bench address_to b, string_address what)
{
        p8 median[32], least[32], most[32];

        if (!b->rtts)
        {
                host_say(log, "%s: no round trip came back\n", what);
                return;
        }
        //      An insertion sort: a few thousand at the most, once a phase.
        for (positive at = 1; at < b->rtts; at++)
        {
                p32 value = b->rtt[at];
                positive to = at;

                for (; to && b->rtt[to - 1] > value; to--)
                        b->rtt[to] = b->rtt[to - 1];
                b->rtt[to] = value;
        }
        (void)link_app_fixed(median, b->rtt[b->rtts / 2] / 10, 2);
        (void)link_app_fixed(least, b->rtt[0] / 10, 2);
        (void)link_app_fixed(most, b->rtt[b->rtts - 1] / 10, 2);
        host_say(log, "%s %s ms (%s to %s, %p round trips)\n", what,
                 (string_address)median, (string_address)least, (string_address)most,
                 (positive)b->rtts);
}

//      A share of the phase as a percentage, whole.
static positive link_bench_share(p64 part, p64 whole)
{
        return whole ? (positive)((part * 100 + whole / 2) / whole) : 0;
}

static fn link_bench_side_say(string_address who, struct link_bench_side address_to side,
                              p8 sender, p8 lanes, p8 first_key)
{
        p8 seal[32], open[32], seal_each[32], open_each[32], rtt[32], window[32];
        p8 send[32], send_each[32], flight[32];

        (void)link_app_fixed(seal, side->seal_ns / 1000000, 3);
        (void)link_app_fixed(open, side->open_ns / 1000000, 3);
        (void)link_app_fixed(seal_each, side->sealed ? side->seal_ns / side->sealed / 100 : 0, 1);
        (void)link_app_fixed(open_each, side->opened ? side->open_ns / side->opened / 100 : 0, 1);
        (void)link_app_fixed(rtt, side->rtt / 10, 2);
        (void)link_app_size(window, side->window);
        (void)link_app_fixed(send, side->send_ns / 1000000, 3);
        (void)link_app_fixed(send_each, side->datagrams_out ? side->send_ns / side->datagrams_out / 100 : 0, 1);
        (void)link_app_size(flight, side->sampled ? side->flight_time / side->sampled : 0);
        host_say(log, "  %s: %p datagrams out, %p in; %p frames, %p sent again, %p lost, %p timeouts; window %s, rtt %s ms\n",
                 who, (positive)side->datagrams_out, (positive)side->datagrams_in,
                 (positive)side->sent, (positive)side->resent, (positive)side->lost,
                 (positive)side->timeouts, (string_address)window, (string_address)rtt);
        host_say(log, "    sealing %s s (%s us a datagram), opening %s s (%s us), sending %s s (%s us a datagram)\n",
                 (string_address)seal, (string_address)seal_each,
                 (string_address)open, (string_address)open_each,
                 (string_address)send, (string_address)send_each);
        if (!sender)
                return;
        host_say(log, "    slots in use %p on average, %p at most, %s in flight; held back by: every slot taken %p%%, the window %p%%",
                 (positive)(side->sampled ? side->slots_time / side->sampled : 0),
                 (positive)side->slots_most, (string_address)flight,
                 link_bench_share(side->full_slots, side->sampled),
                 link_bench_share(side->full_window, side->sampled));
        for (p8 lane = 0; lane < lanes; lane++)
                string_format(log, ", key %p's window %p%%", (positive)(first_key + lane),
                              link_bench_share(side->full_key[lane], side->sampled));
        host_say(log, "\n");
}

static fn link_bench_phase_say(struct link_session address_to s,
                               struct link_bench address_to b, p64 now)
{
        static const string_address names[] = {"up random", "up zeros", "down random", "down zeros"};
        struct link_bench_side here;
        p8 size[32], seconds[32], rate[32], what[64];
        p64 elapsed;

        memory_zero(address_of here, sizeof here);
        link_bench_close_side(s, b, address_of here, now);
        elapsed = here.elapsed ? here.elapsed : 1;
        (void)link_app_size(size, b->size);
        (void)link_app_fixed(seconds, elapsed / 10000, 2);
        (void)link_app_fixed(rate, b->size * 100 / elapsed * 1000000 / (1ull << 20), 2);
        host_say(log, "%s: %s in %s s, %s MB/s\n", names[b->phase], (string_address)size,
                 (string_address)seconds, (string_address)rate);
        string_copy_bounded((string_address)what, "  rtt under load", sizeof what);
        link_bench_rtts_say(b, (string_address)what);
        link_bench_side_say("here", address_of here, b->sending, b->lanes,
                            b->sending ? LINK_KEY_APP_DATA : LINK_KEY_APP_BACK);
        link_bench_side_say("there", address_of b->there, !b->sending, b->lanes,
                            b->sending ? LINK_KEY_APP_DATA : LINK_KEY_APP_BACK);
}

//      One turn of either end's bench.
static fn link_bench_turn(struct link_session address_to s, p64 now)
{
        struct link_app address_to app = s->app;
        struct link_bench address_to b = app->bench;

        if (link_self.server)
        {
                if (b->stage != LINK_BENCH_RUNNING)
                        return;
                if (!b->sending && b->taken >= b->size)
                {
                        struct link_bench_side side;

                        memory_zero(address_of side, sizeof side);
                        link_bench_close_side(s, b, address_of side, now);
                        (void)link_app_say(address_of app->out, 'U', (p8 address_to)address_of side, sizeof side);
                        b->taken -= b->size;
                        b->stage = LINK_BENCH_NEXT;
                        return;
                }
                if (b->sending)
                {
                        link_bench_post(s, b, LINK_KEY_APP_BACK);
                        if (b->posted >= b->size && link_bench_acknowledged(s, b, LINK_KEY_APP_BACK))
                        {
                                struct link_bench_side side;

                                memory_zero(address_of side, sizeof side);
                                link_bench_close_side(s, b, address_of side, now);
                                (void)link_app_say(address_of app->out, 'D', (p8 address_to)address_of side, sizeof side);
                                b->stage = LINK_BENCH_NEXT;
                        }
                }
                return;
        }

        if (!s->answered || s->refused)
                return;
        if (b->stage == LINK_BENCH_WAITING)
        {
                b->stage = LINK_BENCH_IDLE;
                b->rtts = 0;
                b->ping_next = now;
        }
        if (b->stage == LINK_BENCH_IDLE)
        {
                link_bench_ping(s, b, now);
                if (b->rtts < LINK_BENCH_PINGS)
                        return;
                link_bench_rtts_say(b, "rtt idle");
                b->stage = LINK_BENCH_NEXT;
                b->phase = 0;
        }
        if (b->stage == LINK_BENCH_NEXT)
        {
                p8 ask[10];

                if (b->phase == 4)
                {
                        (void)link_app_say(address_of app->out, 'q', null, 0);
                        b->stage = LINK_BENCH_QUITTING;
                        return;
                }
                link_bench_phase_begin(s, b, b->phase < 2, !(b->phase & 1), b->size, b->lanes, now);
                ask[0] = b->random_content;
                memory_store_unaligned(p64, ask + 1, b->size);
                ask[9] = b->lanes;
                (void)link_app_say(address_of app->out, b->sending ? 'u' : 'd', ask, sizeof ask);
                link_fs_flush_buf(s, LINK_KEY_APP_UP, address_of app->out);
                b->rtts = 0;
                b->ping_next = now + LINK_BENCH_PING_EVERY;
                b->stage = LINK_BENCH_RUNNING;
        }
        if (b->stage != LINK_BENCH_RUNNING)
                return;
        if (b->sending)
                link_bench_post(s, b, LINK_KEY_APP_DATA);
        link_bench_ping(s, b, now);
        if (b->reported && (b->sending || b->taken >= b->size))
        {
                link_bench_phase_say(s, b, now);
                b->phase++;
                b->stage = LINK_BENCH_NEXT;
                b->ping_sent = 0;
        }
}

static p8 link_bench_open(struct link_app address_to app, p64 size, p8 lanes)
{
        app->bench = link_app_map(sizeof(struct link_bench));
        if (!app->bench)
                return false;
        app->bench->size = size;
        app->bench->lanes = lanes;
        if (system_random_fill(app->bench->random, LINK_BENCH_RANDOM, 0) < 0)
                return false;
        link_bench_timing++;
        return true;
}

// Either kind's -----------------------------------------------------------------

static fn link_app_close(struct link_session address_to s)
{
        struct link_app address_to app = s->app;

        if (!app)
                return;
        if (app->bench)
        {
                link_bench_timing--;
                link_app_unmap(app->bench, sizeof(struct link_bench));
        }
        for (positive at = 0; at <= LINK_APP_LANES; at++)
                link_fs_buf_free(app->in + at);
        for (positive at = 0; at < LINK_APP_LANES; at++)
                link_fs_buf_free(app->lane_out + at);
        link_fs_buf_free(address_of app->out);
        link_app_unmap(app, sizeof(struct link_app));
        s->app = null;
}

static struct link_app address_to link_app_new(struct link_session address_to s, p8 kind)
{
        struct link_app address_to app = link_app_map(sizeof(struct link_app));

        if (app)
                app->kind = kind;
        s->app = app;
        return app;
}

//      A message, to whichever kind the session is.
static b32 link_app_take(struct link_session address_to s, p8 key,
                         p8 op, const p8 address_to body, positive length)
{
        (void)key;
        if (s->app->kind == LINK_KIND_BENCH)
                return link_bench_take(s, op, body, length);
        return -1;
}

/*      A frame on one of the session's keys. Message keys are read whole
        message by message; the rest are the kind's own. */
static p8 link_app_hear(struct link_session address_to s, p8 key,
                        p8 address_to payload, positive length)
{
        struct link_app address_to app = s->app;
        p8 messages = link_self.server ? LINK_KEY_APP_UP : LINK_KEY_APP_DOWN;
        p8 taken;

        if (key == messages)
                taken = link_app_messages(s, key, app->in, payload, length);
        else if (app->kind == LINK_KIND_BENCH)
                taken = link_bench_hear(s, key, payload, length);
        else
                taken = true;
        if (!taken)
                app->paused |= 1ull << key;
        return taken;
}

//      One turn: what was held offered again, the kind's turn, and what was said posted.
static fn link_app_turn(struct link_session address_to s, p64 now)
{
        struct link_app address_to app = s->app;

        for (p8 key = 0; app->paused && key < WATERLINK_KEYS; key++)
                if (app->paused & (1ull << key) &&
                    link_app_backlog(address_of app->out) <= LINK_APP_BACKLOG &&
                    waterlink_paused(s->link, key))
                {
                        app->paused &= ~(1ull << key);
                        waterlink_resume(s->link, key, link_hear, s);
                }
        //      What was said goes before what the turn posts, and after.
        link_fs_flush_buf(s, link_self.server ? LINK_KEY_APP_DOWN : LINK_KEY_APP_UP,
                          address_of app->out);
        if (app->kind == LINK_KIND_BENCH)
                link_bench_turn(s, now);
        link_fs_flush_buf(s, link_self.server ? LINK_KEY_APP_DOWN : LINK_KEY_APP_UP,
                          address_of app->out);
}

//      After the turn's flush: what holds a bench's sender as it waits.
static fn link_app_flushed(struct link_session address_to s, p64 now)
{
        struct link_bench address_to b = s->app ? s->app->bench : null;

        if (b)
                link_bench_sample(s, b, link_self.server ? LINK_KEY_APP_BACK : LINK_KEY_APP_DATA, now);
}

//      When the session next has something to do of its own: now, while it has bytes to post.
static p64 link_app_due(struct link_session address_to s, p64 due, p64 now)
{
        struct link_app address_to app = s->app;

        if (!app)
                return due;
        if (app->bench && app->bench->stage == LINK_BENCH_RUNNING && app->bench->sending &&
            app->bench->posted < app->bench->size && waterlink_room(s->link) > 4)
                return now;
        if (app->bench && !link_self.server && app->bench->ping_next > now &&
            app->bench->ping_next < due)
                due = app->bench->ping_next;
        if (link_app_backlog(address_of app->out) && waterlink_room(s->link))
                return now;
        return due;
}

// The machine's end of a bench: a session with nothing behind it but the link.
static p8 link_app_start_bench(struct link_session address_to s)
{
        struct link_app address_to app = link_app_new(s, LINK_KIND_BENCH);

        return app && link_bench_open(app, 0, 1);
}

/*      The client's: `link bench NAME [--size MB] [--keys N]`, the words after
        the name. A refusal is said, and answers false. */
static p8 link_app_client_bench(struct link_session address_to s,
                                string_address address_to words, positive count)
{
        positive size = 16;
        positive lanes = 1;
        struct link_app address_to app;

        for (positive at = 0; at < count; at++)
        {
                positive value;

                if (at + 1 < count && string_equals(words[at], "--size") &&
                    string_digits_checked_exact(words[at + 1], 10, address_of value) &&
                    value >= 1 && value <= 65536)
                        size = value, at++;
                else if (at + 1 < count && string_equals(words[at], "--keys") &&
                         string_digits_checked_exact(words[at + 1], 10, address_of value) &&
                         value >= 1 && value <= LINK_APP_LANES)
                        lanes = value, at++;
                else
                {
                        (void)host_refuse("link bench NAME [--size MB] [--keys N]: MB 1 to 65536 [16], N 1 to %p [1]\n",
                                          (positive)LINK_APP_LANES);
                        return false;
                }
        }
        app = link_app_new(s, LINK_KIND_BENCH);
        if (!app || !link_bench_open(app, (p64)size << 20, (p8)lanes))
        {
                (void)host_fail("memory", -ENOMEM);
                return false;
        }
        {
                p8 shown[32];

                host_say(log, "link bench %s: %s each way, %p key%s\n", (string_address)s->name,
                         link_app_size(shown, (p64)size << 20), lanes, lanes == 1 ? "" : "s");
        }
        return true;
}

#endif // WATERLINK_SYNC_INCLUDED
