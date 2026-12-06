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
static struct link_app address_to link_app_new(struct link_session address_to s, p8 kind);
static fn link_watch(system_poll_descriptor address_to watch, p8 address_to address_to quiet,
                     positive address_to count, bipolar handle, p16 events, p8 address_to flag);
struct link_sync;
static p8 sync_watch_open(struct link_sync address_to y);
static fn sync_watch_close(struct link_sync address_to y);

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

        if (bytes < 1024)
        {
                used = positive_into(into, (positive)bytes);
                memory_copy(into + used, " B", 3);
        }
        else if (bytes < (1ull << 20))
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

// The sync ---------------------------------------------------------------------

/*
        `link sync NAME DIR PATH`: PATH on NAME made the same as DIR, every
        file's bytes, mode and modification time, and what the sync put there
        before and DIR no longer has removed. docs/waterlink_sync.md is the
        design; what is here is how it is kept.

        A round is five steps, each a message and its answer:

                OPEN 'O'      DIR's tree hash, the generation the client
                              believes the far side holds, its excludes'
                              hash; answered 'o': in sync (the round is
                              over), or which manifest to send
                MANIFEST 'M'  the entries, whole or only those that differ
                              from that generation, and 'm' to end them;
                              answered 'n': the contents the far side lacks
                CHUNKS 'C'    a needed file's content-defined chunks, by
                              hash; answered 'w': the ones it lacks
                DATA 'D'      a chunk, one zstd frame with the push's
                              dictionary or as it is
                COMMIT 'K'    answered 'k', the new generation, once every
                              file is built in .waterlink/stage and renamed
                              into place; 'x' at any step is why not

        The hash is SHA-256, lib.c's (SHA-NI, the ARMv8 SHA-2 instructions):
        the content's name, never a secret. The tree hash is the hash of the
        manifest itself, its entries in the order of their paths, so either
        end makes it from the same entries.

        PATH's own state is PATH/.waterlink: the manifest (every entry the
        sync owns, with the far side's inode and change time as it left the
        file, and each file's chunks), the generation (a count, an id drawn
        when it was made, the tree hash and the excludes' hash), the lock, and
        stage/, where a round builds what it will rename into place. A file
        whose inode, size, modification or change time is not what the
        manifest says was changed there, and is sent again. The chunks are
        the files themselves: a chunk is found by its hash in the chunk lists
        of the files the manifest owns and read from there, its hash checked
        again as it is read, so no second copy of the tree is kept and
        nothing needs evicting.

        At the client the cache is $HOME/.cache/waterlink/sync, a pair of
        files a (machine, DIR, PATH): .hashes, each file's content hash by its
        device, inode, size and modification time, so an unchanged file is
        never read again, and .state, the manifest and generation the far
        side last confirmed, which a delta is made against.
*/

#define SYNC_HASH 32
#define SYNC_FILE 1
#define SYNC_LINK 2
#define SYNC_GONE 0xff // in a delta: the path is removed

#define SYNC_NAME_MOST 255           // a component
#define SYNC_PATH_MOST 4095
#define SYNC_DEPTH_MOST 256
#define SYNC_ENTRIES_MOST (1u << 20)
#define SYNC_NAMES_MOST (256u << 20) // a list's paths and targets, together
#define SYNC_CHUNK_LEAST 4096
#define SYNC_CHUNK_NORMAL 16384
#define SYNC_CHUNK_MOST 65536
#define SYNC_PART (1u << 20)        // a manifest message is cut here
#define SYNC_LOCK_WAIT 60000000ull  // the most a sync waits for another's lock
#define SYNC_BYTES_MOST (1ull << 40)

#define SYNC_OPEN_FULL 1   // every cache ignored: rehash, and the far side reads what it holds
#define SYNC_OPEN_DRY 2    // say what would go and be removed, change nothing
#define SYNC_OPEN_WAIT 4   // wait for a sync of the same PATH, not refuse

#define SYNC_STATE_DIRTY 1    // the far file is not what the manifest says
#define SYNC_STATE_GONE 2     // removed in this round
#define SYNC_STATE_BUILD 4    // made in stage: new bytes, a copy, or a link
#define SYNC_STATE_TOUCH 8    // the same bytes in place, its mode or time changed
#define SYNC_STATE_ADOPT 16   // a file there already, with the same bytes, taken as the sync's
#define SYNC_STATE_CHANGED 32 // new or different from the last generation

struct sync_grow {
        p8 address_to data;
        positive len, cap;
};

struct sync_entry {
        p64 size;
        p64 mtime;  // nanoseconds since 1970
        p64 device; // the client: where the file was (the cache's key); the far side: as committed
        p64 inode;
        p64 ctime;  // the far side: its change and modification times as committed
        p64 far_mtime;
        p32 mode;
        p32 name;   // the path in the names, at this offset, with a NUL after it
        p32 target; // a link's target in the names
        p32 chunk;  // its chunks' first in the chunk list
        p32 chunks;
        p16 name_length;
        p16 target_length;
        p8 kind;
        p8 state;
        p8 hash[SYNC_HASH];
};

struct sync_chunk {
        p8 hash[SYNC_HASH];
        p32 length;
        p64 offset; // where it starts in its file
};

struct sync_list {
        struct sync_grow entries; // struct sync_entry
        struct sync_grow names;
        struct sync_grow chunks;  // struct sync_chunk
        positive count;
};

//      A table from a hash to a number, open addressed: no deletion, a list per round.
struct sync_table {
        p8 address_to slots; // SYNC_HASH bytes of key, then the value and a mark, each p32
        positive capacity, count;
};

#define SYNC_SLOT (SYNC_HASH + 8)

enum {
        SYNC_IDLE = 0,
        SYNC_WAITING,    // the client, for the yes
        SYNC_OPENING,    // for 'o'; the far side, for its lock
        SYNC_MANIFEST,   // the far side: entries coming
        SYNC_NEEDING,    // the client, for 'n'
        SYNC_DATA,       // chunks going
        SYNC_COMMITTING, // the client, for 'k'
        SYNC_ABORTING,   // the client, for 'a'
        SYNC_WATCHING,   // the client, between rounds
        SYNC_RUNNING,    // the command after the sync
};

//      A needed file, at the client: its entry, its chunks, the ones the far side wants.
struct sync_need {
        p32 entry;
        p32 chunk, chunks;
        p32 wanted, wants; // in the wanted list
        p8 asked;          // its 'w' came
        p8 raw;            // its first chunk did not pack: the rest go as they are
};

struct link_sync {
        p8 stage;
        p8 flags;     // SYNC_OPEN_*
        p8 watch;
        p8 again;     // the client: something changed during a round, or the lock was busy
        p8 run;       // a command follows the sync
        p8 failed;
        p8 lanes;     // data keys at once (1: the message key itself)
        p32 may;      // the far side: the grants the asker had
        p64 began;    // the round's start
        p64 sent;     // bytes said this round
        p64 total;    // the tree's bytes
        p32 changed, removed;
        b32 status;

        //      The client's.
        p8 dir[SYNC_PATH_MOST + 1];
        p8 path[SYNC_PATH_MOST + 1]; // the far side's too
        struct sync_grow excludes;   // patterns, each NUL ended
        positive exclude_count;
        p8 excludes_hash[SYNC_HASH];
        p8 command[LINK_REQUEST_MAX + 1];
        positive command_length;
        p8 cache[SYNC_PATH_MOST + 64];
        struct sync_list now, before; // the walk, and what the far side confirmed
        struct sync_table cached;     // (device, inode, size, mtime) to its hash, from .hashes
        struct sync_list hashes;
        struct sync_table by_hash;    // a content hash to the walk's entry
        p64 generation;
        p8 generation_id[16];
        p8 root[SYNC_HASH];
        struct sync_grow needs;  // struct sync_need
        positive need_count, asked;
        struct sync_grow cut;    // struct sync_chunk, the needed files' chunks
        struct sync_grow wanted; // p32 chunk indexes the far side wants
        positive sending, sending_at; // the need and its wanted index being sent
        bipolar reading;              // the file being sent
        positive reading_need;
        bipolar watch_fd;             // readable when DIR changed (FSEvents, inotify)
        bipolar watch_write_fd;       // write end of FSEvents wakeup pipe on macOS
        p8 watch_quiet;               // read to its end, and no wait has heard it since
        p64 changed_at;               // the first change not yet synced, 0 for none
        address_any watcher;
        address_any watch_queue;

        //      The far side's.
        bipolar root_fd, state_fd, lock_fd, stage_fd, pack_fd;
        p64 pack_size;
        p64 need_bytes; // the needed files' bytes: what the pack may grow to
        p64 lock_until;
        p8 asked_root[SYNC_HASH];
        p8 asked_excludes[SYNC_HASH];
        p64 asked_generation;
        p8 asked_id[16];
        p8 delta;
        struct sync_list old, next;
        struct sync_table have;   // a content hash to an old entry it can be copied from
        struct sync_table chunk_at; // a chunk's hash to its place: an old entry's chunk, or the pack's
        struct sync_table need_at;  // a needed content hash to its need
        struct sync_table by_path;  // a path's hash to its entry in next
        struct sync_table old_path; // a path's hash to its entry in old
        struct sync_grow chunk_owner; // p32: the old entry each old chunk is of
        struct sync_grow far_needs; // p32 next entry indexes, needed
        struct sync_grow pack;      // struct sync_chunk: what came, in the pack
        p8 received[SYNC_CHUNK_MOST];
        p8 block[(1u << 20) + SYNC_CHUNK_MOST]; // a file read through, to hash or to cut
        p8 listing[65536];                      // a folder's records
        p8 packed[SYNC_HASH + 5 + PUSH_FRAME_MAX];
};

// The pieces -------------------------------------------------------------------

static p8 sync_grow_reserve(struct sync_grow address_to g, positive need)
{
        positive cap;
        p8 address_to data;

        if (need <= g->cap)
                return true;
        if (need > SYNC_BYTES_MOST)
                return false;
        cap = g->cap ? g->cap : 4096;
        while (cap < need)
                cap <<= 1;
        data = link_app_map(cap);
        if (!data)
                return false;
        if (g->len)
                memory_copy(data, g->data, g->len);
        link_app_unmap(g->data, g->cap);
        g->data = data;
        g->cap = cap;
        return true;
}

static p8 sync_grow_put(struct sync_grow address_to g, const address_any bytes, positive length)
{
        if (!sync_grow_reserve(g, g->len + length))
                return false;
        if (length)
                memory_copy(g->data + g->len, bytes, length);
        g->len += length;
        return true;
}

static fn sync_grow_free(struct sync_grow address_to g)
{
        link_app_unmap(g->data, g->cap);
        g->data = null;
        g->len = g->cap = 0;
}

static fn sync_list_free(struct sync_list address_to list)
{
        sync_grow_free(address_of list->entries);
        sync_grow_free(address_of list->names);
        sync_grow_free(address_of list->chunks);
        list->count = 0;
}

static fn sync_list_clear(struct sync_list address_to list)
{
        list->entries.len = list->names.len = list->chunks.len = 0;
        list->count = 0;
}

static struct sync_entry address_to sync_at(struct sync_list address_to list, positive at)
{
        return (struct sync_entry address_to)list->entries.data + at;
}

static p8 address_to sync_name(struct sync_list address_to list, struct sync_entry address_to e)
{
        return list->names.data + e->name;
}

static p8 address_to sync_target(struct sync_list address_to list, struct sync_entry address_to e)
{
        return list->names.data + e->target;
}

static struct sync_chunk address_to sync_chunks(struct sync_list address_to list, struct sync_entry address_to e)
{
        return (struct sync_chunk address_to)list->chunks.data + e->chunk;
}

//      An entry on the end of a list, its path and target copied into its names.
static struct sync_entry address_to sync_add(struct sync_list address_to list,
                                             const struct sync_entry address_to from,
                                             const p8 address_to name, positive name_length,
                                             const p8 address_to target, positive target_length)
{
        struct sync_entry e = *from;
        p8 zero = 0;

        if (list->count >= SYNC_ENTRIES_MOST || name_length > SYNC_PATH_MOST ||
            target_length > SYNC_PATH_MOST || list->names.len + name_length + target_length + 2 > SYNC_NAMES_MOST)
                return null;
        e.name = (p32)list->names.len;
        e.name_length = (p16)name_length;
        if (!sync_grow_put(address_of list->names, name, name_length) ||
            !sync_grow_put(address_of list->names, address_of zero, 1))
                return null;
        e.target = (p32)list->names.len;
        e.target_length = (p16)target_length;
        if (!sync_grow_put(address_of list->names, target, target_length) ||
            !sync_grow_put(address_of list->names, address_of zero, 1) ||
            !sync_grow_put(address_of list->entries, address_of e, sizeof e))
                return null;
        return sync_at(list, list->count++);
}

static b32 sync_compare_names(const p8 address_to one, positive one_length,
                              const p8 address_to two, positive two_length)
{
        positive least = one_length < two_length ? one_length : two_length;
        b32 order = least ? memory_compare(one, two, least) : 0;

        if (order)
                return order;
        return one_length < two_length ? -1 : one_length > two_length ? 1 : 0;
}

/*      The entries in the order of their paths, byte by byte: a merge sort,
        through a second array as long as the first. */
static p8 sync_sort(struct sync_list address_to list)
{
        positive count = list->count;
        positive bytes = count * sizeof(struct sync_entry);
        struct sync_entry address_to from = (struct sync_entry address_to)list->entries.data;
        struct sync_entry address_to into;
        struct sync_entry address_to spare;

        if (count < 2)
                return true;
        spare = link_app_map(bytes);
        if (!spare)
                return false;
        into = spare;
        for (positive width = 1; width < count; width *= 2)
        {
                for (positive left = 0; left < count; left += 2 * width)
                {
                        positive middle = left + width < count ? left + width : count;
                        positive right = left + 2 * width < count ? left + 2 * width : count;
                        positive a = left, b = middle, to = left;

                        while (a < middle || b < right)
                        {
                                p8 take_a = b >= right ||
                                            (a < middle &&
                                             sync_compare_names(list->names.data + from[a].name, from[a].name_length,
                                                                list->names.data + from[b].name, from[b].name_length) <= 0);

                                into[to++] = take_a ? from[a++] : from[b++];
                        }
                }
                {
                        struct sync_entry address_to swap = from;

                        from = into;
                        into = swap;
                }
        }
        if (from != (struct sync_entry address_to)list->entries.data)
                memory_copy(list->entries.data, from, bytes);
        link_app_unmap(spare, bytes);
        return true;
}

//      The tree hash: the manifest's entries in path order, as each end has them.
static fn sync_root(struct sync_list address_to list, p8 address_to out)
{
        crypto_sha256 hash;

        crypto_sha256_open(address_of hash);
        for (positive at = 0; at < list->count; at++)
        {
                struct sync_entry address_to e = sync_at(list, at);
                p8 head[1 + 4 + 8 + 8 + SYNC_HASH + 2 + 2];

                if (e->state & SYNC_STATE_GONE)
                        continue;
                head[0] = e->kind;
                memory_store_unaligned(p32, head + 1, e->mode);
                memory_store_unaligned(p64, head + 5, e->size);
                memory_store_unaligned(p64, head + 13, e->mtime);
                //      A far file changed there is not the bytes the manifest names.
                if (e->state & SYNC_STATE_DIRTY)
                        memory_zero(head + 21, SYNC_HASH);
                else
                        memory_copy(head + 21, e->hash, SYNC_HASH);
                memory_store_unaligned(p16, head + 53, e->name_length);
                memory_store_unaligned(p16, head + 55, e->target_length);
                crypto_sha256_write(address_of hash, head, sizeof head);
                crypto_sha256_write(address_of hash, sync_name(list, e), e->name_length);
                crypto_sha256_write(address_of hash, sync_target(list, e), e->target_length);
        }
        crypto_sha256_close(address_of hash, out);
}

static fn sync_table_free(struct sync_table address_to t)
{
        link_app_unmap(t->slots, t->capacity * SYNC_SLOT);
        t->slots = null;
        t->capacity = t->count = 0;
}

static p32 address_to sync_table_slot(struct sync_table address_to t, const p8 address_to key)
{
        positive mask = t->capacity - 1;
        positive at = memory_load_unaligned(p64, key) & mask;

        for (;;)
        {
                p8 address_to slot = t->slots + at * SYNC_SLOT;

                if (!memory_load_unaligned(p32, slot + SYNC_HASH + 4) ||
                    !memory_compare(slot, key, SYNC_HASH))
                        return (p32 address_to)(slot + SYNC_HASH);
                at = (at + 1) & mask;
        }
}

//      The value a key has, or ~0.
static p32 sync_table_get(struct sync_table address_to t, const p8 address_to key)
{
        p32 address_to found;

        if (!t->count)
                return ~0u;
        found = sync_table_slot(t, key);
        return found[1] ? found[0] : ~0u;
}

//      A key given a value, unless it has one: false when there is no memory.
static p8 sync_table_put(struct sync_table address_to t, const p8 address_to key, p32 value)
{
        p32 address_to found;

        if ((t->count + 1) * 2 > t->capacity)
        {
                struct sync_table grown = {0};

                grown.capacity = t->capacity ? t->capacity * 2 : 256;
                grown.slots = link_app_map(grown.capacity * SYNC_SLOT);
                if (!grown.slots)
                        return false;
                for (positive at = 0; at < t->capacity; at++)
                {
                        p8 address_to slot = t->slots + at * SYNC_SLOT;

                        if (memory_load_unaligned(p32, slot + SYNC_HASH + 4))
                        {
                                p32 address_to to = sync_table_slot(address_of grown, slot);

                                memory_copy((p8 address_to)to - SYNC_HASH, slot, SYNC_SLOT);
                                grown.count++;
                        }
                }
                sync_table_free(t);
                *t = grown;
        }
        found = sync_table_slot(t, key);
        if (found[1])
                return true;
        memory_copy((p8 address_to)found - SYNC_HASH, key, SYNC_HASH);
        found[0] = value;
        found[1] = 1;
        t->count++;
        return true;
}

static fn sync_table_clear(struct sync_table address_to t)
{
        if (t->slots)
                memory_zero(t->slots, t->capacity * SYNC_SLOT);
        t->count = 0;
}

static fn sync_path_key(const p8 address_to path, positive length, p8 address_to key)
{
        crypto_sha256_of((p8 address_to)path, length, key);
}

/*      A path a manifest may name: relative, its components neither empty nor
        . nor .., none longer than a directory entry, no NUL, and not the
        sync's own state. */
static p8 sync_path_good(const p8 address_to path, positive length)
{
        positive start = 0;

        if (!length || length > SYNC_PATH_MOST || path[0] == '/' || path[length - 1] == '/' ||
            memory_first_of((p8 address_to)path, 0, length))
                return false;
        if (length >= 10 && !memory_compare(path, ".waterlink", 10) &&
            (length == 10 || path[10] == '/'))
                return false;
        for (positive at = 0; at <= length; at++)
                if (at == length || path[at] == '/')
                {
                        positive part = at - start;

                        if (!part || part > SYNC_NAME_MOST ||
                            (part == 1 && path[start] == '.') ||
                            (part == 2 && path[start] == '.' && path[start + 1] == '.'))
                                return false;
                        start = at + 1;
                }
        return true;
}

/*      A link's target stays inside the tree: relative, and never climbing
        above the top from the link's own directory. */
static p8 sync_target_good(const p8 address_to path, positive path_length,
                           const p8 address_to target, positive length)
{
        bipolar depth = 0;
        positive start = 0;

        if (!length || length > SYNC_PATH_MOST || target[0] == '/' ||
            memory_first_of((p8 address_to)target, 0, length))
                return false;
        for (positive at = 0; at < path_length; at++)
                depth += path[at] == '/';
        for (positive at = 0; at <= length; at++)
                if (at == length || target[at] == '/')
                {
                        positive part = at - start;

                        if (part == 2 && target[start] == '.' && target[start + 1] == '.')
                        {
                                if (--depth < 0)
                                        return false;
                        }
                        else if (part && !(part == 1 && target[start] == '.'))
                                depth++;
                        start = at + 1;
                }
        return true;
}

static p64 sync_moment(const file_facts address_to facts, p8 change)
{
        const file_moment address_to m = change ? address_of facts->changed : address_of facts->modified;

        return (p64)m->seconds * 1000000000ull + m->nanoseconds;
}

static p64 sync_device(const file_facts address_to facts)
{
#if defined(MACOS)
        return facts->device;
#else
        return (p64)facts->device_major << 32 | facts->device_minor;
#endif
}

/*      A file's modification time set, and its access time left: on its
        descriptor, or by name in a folder for a link. */
static bipolar sync_set_time(bipolar fd, bipolar folder, const p8 address_to name, p64 mtime)
{
#if defined(MACOS)
        struct timespec times[2] = {{0, UTIME_OMIT}, {(long)(mtime / 1000000000ull), (long)(mtime % 1000000000ull)}};

        if (fd >= 0)
                return futimens((int)fd, times) == 0 ? 0 : -darwin_errno();
        return utimensat((int)folder, (const char *)name, times, AT_SYMLINK_NOFOLLOW) == 0 ? 0 : -darwin_errno();
#else
        p64 times[4] = {0, (1ull << 30) - 2, mtime / 1000000000ull, mtime % 1000000000ull};

        if (fd >= 0)
                return system_update_times_at(fd, 0, times, 0);
        return system_update_times_at(folder, name, times, AT_SYMLINK_NOFOLLOW);
#endif
}

/*      Each name a folder holds, but . and .., to see: the way Darwin's
        readdir reads them (getdirentries64), or Linux's (getdents64). False
        when the folder cannot be read or see said stop. */
typedef p8 (address_to sync_seen)(address_any context, const p8 address_to name, positive length);

static p8 sync_folder_names(bipolar folder, p8 address_to block, positive room, sync_seen see,
                             address_any context)
{
#if defined(MACOS)
        b64 position = 0;
#endif

        for (;;)
        {
#if defined(MACOS)
                bipolar got = system_call_4(syscall(getdirentries64), (positive)folder,
                                            (positive)block, room, (positive)address_of position);
#else
                bipolar got = system_call_3(syscall(getdents64), (positive)folder,
                                            (positive)block, room);
#endif

                if (got < 0)
                        return false;
                if (!got)
                        return true;
                for (positive at = 0; at < (positive)got;)
                {
#if defined(MACOS)
                        struct link_darwin_entry address_to e = (struct link_darwin_entry address_to)(block + at);
                        positive record = e->reclen;
                        const p8 address_to name = (const p8 address_to)e->name;
                        positive length = e->namlen;

                        if (record < sizeof(struct link_darwin_entry) + 1 || at + record > (positive)got ||
                            sizeof(struct link_darwin_entry) + length >= record)
                                return false;
#else
                        positive record = memory_load_unaligned(p16, block + at + 16);
                        const p8 address_to name = block + at + 19;
                        positive length;

                        if (record < 20 || at + record > (positive)got)
                                return false;
                        length = string_length((string_address)name);
                        if (19 + length >= record)
                                return false;
#endif
                        at += record;
                        if ((length == 1 && name[0] == '.') || (length == 2 && name[0] == '.' && name[1] == '.'))
                                continue;
                        if (!see(context, name, length))
                                return false;
                }
        }
}

static fn sync_close(bipolar address_to fd)
{
        if (address_to fd >= 0)
                system_close(address_to fd);
        address_to fd = -1;
}

/*      The folder under top that holds path, walked a component at a time and
        never through a link, made where it is missing when make says so; the
        last component goes to leaf. Answers the folder (top itself for a name
        at the top, which the caller does not close) or a negative error. */
static bipolar sync_folder_of(bipolar top, const p8 address_to path, positive length,
                              p8 address_to leaf, p8 make)
{
        bipolar at = top;
        positive start = 0;

        for (positive end_at = 0; end_at <= length; end_at++)
        {
                p8 part[SYNC_NAME_MOST + 1];
                positive size;
                bipolar next;

                if (end_at < length && path[end_at] != '/')
                        continue;
                size = end_at - start;
                if (!size || size > SYNC_NAME_MOST)
                {
                        if (at != top)
                                system_close(at);
                        return -EINVAL;
                }
                memory_copy(part, path + start, size);
                part[size] = 0;
                start = end_at + 1;
                if (end_at == length)
                {
                        memory_copy(leaf, part, size + 1);
                        return at;
                }
                next = system_open_at(at, part, FILE_READ | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
                if (next == -ENOENT && make)
                {
                        bipolar made = system_make_directory_at(at, part, 0755);

                        if (made < 0 && made != -EEXIST)
                                next = made;
                        else
                                next = system_open_at(at, part, FILE_READ | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
                }
                if (at != top)
                        system_close(at);
                if (next < 0)
                        return next;
                at = next;
        }
        return -EINVAL;
}

/*      FastCDC's gear: 256 words drawn once from a fixed seed (SplitMix64),
        the same at every client, in the bss and not the read only data. */
static p64 sync_gear[256];

static fn sync_gear_make(void)
{
        p64 state = 0x77617465726c696eull; // "waterlin"

        if (sync_gear[0])
                return;
        for (positive at = 0; at < 256; at++)
        {
                p64 z = (state += 0x9e3779b97f4a7c15ull);

                z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
                z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
                sync_gear[at] = z ^ (z >> 31);
        }
}

/*      Where FastCDC cuts the bytes from: the length of the chunk that starts
        there, between the least and the most, a stricter mask before the
        normal size and a looser one after it (normalized chunking), so the
        sizes gather round sixteen kilobytes. */
static positive sync_cut(const p8 address_to bytes, positive length)
{
        const p64 strict = 0xffffull << 48; // sixteen bits: two past the normal's fourteen
        const p64 loose = 0xfffull << 52;   // twelve: two short of them
        positive normal = length < SYNC_CHUNK_NORMAL ? length : SYNC_CHUNK_NORMAL;
        positive most = length < SYNC_CHUNK_MOST ? length : SYNC_CHUNK_MOST;
        positive at = SYNC_CHUNK_LEAST;
        p64 print = 0;

        if (length <= SYNC_CHUNK_LEAST)
                return length;
        for (; at < normal; at++)
        {
                print = (print << 1) + sync_gear[bytes[at]];
                if (!(print & strict))
                        return at + 1;
        }
        for (; at < most; at++)
        {
                print = (print << 1) + sync_gear[bytes[at]];
                if (!(print & loose))
                        return at + 1;
        }
        return most;
}

//      A message's numbers, read from the front of what is left; false past its end.
struct sync_reader {
        const p8 address_to at;
        positive left;
};

static p8 sync_read(struct sync_reader address_to r, address_any into, positive length)
{
        if (r->left < length)
                return false;
        memory_copy(into, r->at, length);
        r->at += length;
        r->left -= length;
        return true;
}

//      An entry as it goes in a manifest message: kind, mode, size, time, hash, path, target.
static p8 sync_entry_say(struct sync_grow address_to into, struct sync_list address_to list,
                         struct sync_entry address_to e)
{
        p8 head[1 + 4 + 8 + 8 + SYNC_HASH + 2];

        head[0] = e->kind;
        memory_store_unaligned(p32, head + 1, e->mode);
        memory_store_unaligned(p64, head + 5, e->size);
        memory_store_unaligned(p64, head + 13, e->mtime);
        memory_copy(head + 21, e->hash, SYNC_HASH);
        memory_store_unaligned(p16, head + 53, e->name_length);
        if (!sync_grow_put(into, head, sizeof head) ||
            !sync_grow_put(into, sync_name(list, e), e->name_length))
                return false;
        if (e->kind != SYNC_LINK)
                return true;
        memory_store_unaligned(p16, head, e->target_length);
        return sync_grow_put(into, head, 2) && sync_grow_put(into, sync_target(list, e), e->target_length);
}

//      And read back, judged: a path and target a manifest may name, a mode of its own bits.
static p8 sync_entry_hear(struct sync_reader address_to r, struct sync_entry address_to e,
                          p8 address_to name, p8 address_to target)
{
        p8 head[1 + 4 + 8 + 8 + SYNC_HASH + 2];
        p16 length;

        memory_zero(e, sizeof address_to e);
        if (!sync_read(r, head, 1))
                return false;
        e->kind = head[0];
        if (e->kind == SYNC_GONE)
        {
                if (!sync_read(r, address_of length, 2) || length > SYNC_PATH_MOST ||
                    !sync_read(r, name, length))
                        return false;
                e->name_length = length;
                return sync_path_good(name, length);
        }
        if ((e->kind != SYNC_FILE && e->kind != SYNC_LINK) || !sync_read(r, head + 1, sizeof head - 1))
                return false;
        e->mode = memory_load_unaligned(p32, head + 1) & 0777;
        e->size = memory_load_unaligned(p64, head + 5);
        e->mtime = memory_load_unaligned(p64, head + 13);
        memory_copy(e->hash, head + 21, SYNC_HASH);
        length = memory_load_unaligned(p16, head + 53);
        if (length > SYNC_PATH_MOST || !sync_read(r, name, length) || !sync_path_good(name, length) ||
            e->size > SYNC_BYTES_MOST)
                return false;
        e->name_length = length;
        if (e->kind == SYNC_FILE)
                return true;
        if (!sync_read(r, address_of length, 2) || length > SYNC_PATH_MOST || !sync_read(r, target, length) ||
            !sync_target_good(name, e->name_length, target, length) || e->size != length)
                return false;
        e->target_length = length;
        {
                p8 hash[SYNC_HASH];

                crypto_sha256_of(target, length, hash);
                return !memory_compare(hash, e->hash, SYNC_HASH);
        }
}

/*      A list as a file: a magic, the generation, the hashes, the count, and
        each entry whole with its chunks. The same at either end; the far
        side's carries its facts and chunks, the client's its device and inode. */
#define SYNC_FILE_MAGIC "waterlink sync 1"

static p8 sync_list_write(struct sync_grow address_to out, struct sync_list address_to list,
                          p64 generation, const p8 address_to id, const p8 address_to root,
                          const p8 address_to excludes)
{
        p8 head[16 + 8 + 16 + 2 * SYNC_HASH + 8];

        memory_copy(head, SYNC_FILE_MAGIC, 16);
        memory_store_unaligned(p64, head + 16, generation);
        memory_copy(head + 24, id, 16);
        memory_copy(head + 40, root, SYNC_HASH);
        memory_copy(head + 72, excludes, SYNC_HASH);
        memory_store_unaligned(p64, head + 104, list->count);
        out->len = 0;
        if (!sync_grow_put(out, head, sizeof head))
                return false;
        for (positive at = 0; at < list->count; at++)
        {
                struct sync_entry address_to e = sync_at(list, at);
                struct sync_entry plain = *e;

                if (e->state & SYNC_STATE_GONE)
                        continue;
                plain.state = 0;
                plain.chunk = 0;
                if (!sync_grow_put(out, address_of plain, sizeof plain) ||
                    !sync_grow_put(out, sync_name(list, e), e->name_length) ||
                    !sync_grow_put(out, sync_target(list, e), e->target_length) ||
                    !sync_grow_put(out, sync_chunks(list, e), (positive)e->chunks * sizeof(struct sync_chunk)))
                        return false;
        }
        //      The count is of what was written.
        {
                positive written = 0;

                for (positive at = 0; at < list->count; at++)
                        written += !(sync_at(list, at)->state & SYNC_STATE_GONE);
                memory_store_unaligned(p64, out->data + 104, written);
        }
        return true;
}

//      Read back, judged as a far side judges a manifest message: the file may be anyone's on that machine.
static p8 sync_list_read(struct sync_grow address_to in, struct sync_list address_to list,
                         p64 address_to generation, p8 address_to id, p8 address_to root,
                         p8 address_to excludes)
{
        struct sync_reader r = {in->data, in->len};
        p8 head[16 + 8 + 16 + 2 * SYNC_HASH + 8];
        p64 count;

        sync_list_clear(list);
        if (!sync_read(address_of r, head, sizeof head) || memory_compare(head, SYNC_FILE_MAGIC, 16))
                return false;
        address_to generation = memory_load_unaligned(p64, head + 16);
        memory_copy(id, head + 24, 16);
        memory_copy(root, head + 40, SYNC_HASH);
        memory_copy(excludes, head + 72, SYNC_HASH);
        count = memory_load_unaligned(p64, head + 104);
        if (count > SYNC_ENTRIES_MOST)
                return false;
        for (p64 at = 0; at < count; at++)
        {
                struct sync_entry e;
                p8 name[SYNC_PATH_MOST + 1], target[SYNC_PATH_MOST + 1];
                struct sync_entry address_to added;

                if (!sync_read(address_of r, address_of e, sizeof e) ||
                    e.name_length > SYNC_PATH_MOST || e.target_length > SYNC_PATH_MOST ||
                    !sync_read(address_of r, name, e.name_length) ||
                    !sync_read(address_of r, target, e.target_length) ||
                    !sync_path_good(name, e.name_length) ||
                    (e.kind != SYNC_FILE && e.kind != SYNC_LINK) ||
                    e.chunks > e.size || r.left < (positive)e.chunks * sizeof(struct sync_chunk))
                        return false;
                e.chunk = (p32)(list->chunks.len / sizeof(struct sync_chunk));
                if (!sync_grow_put(address_of list->chunks, r.at, (positive)e.chunks * sizeof(struct sync_chunk)))
                        return false;
                r.at += (positive)e.chunks * sizeof(struct sync_chunk);
                r.left -= (positive)e.chunks * sizeof(struct sync_chunk);
                e.state = 0;
                added = sync_add(list, address_of e, name, e.name_length, target, e.target_length);
                if (!added)
                        return false;
        }
        return !r.left;
}

//      A whole file into a buffer, as large as it is up to SYNC_BYTES_MOST: false when there is none.
static p8 sync_slurp(bipolar folder, string_address name, struct sync_grow address_to into)
{
        bipolar fd = system_open_at(folder, name, FILE_READ | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
        file_facts facts;
        p8 good;

        into->len = 0;
        if (fd < 0)
                return false;
        good = file_look(fd, (string_address) "", AT_EMPTY_PATH, address_of facts) &&
               (facts.mode & MODE_FORMAT) == MODE_FILE && facts.size < SYNC_BYTES_MOST &&
               sync_grow_reserve(into, (positive)facts.size + 1);
        while (good)
        {
                bipolar got = system_read_retry((positive)fd, into->data + into->len, into->cap - into->len);

                if (got < 0)
                        good = false;
                if (got <= 0)
                        break;
                into->len += (positive)got;
                if (into->len == into->cap)
                        good = sync_grow_reserve(into, into->cap * 2);
        }
        system_close(fd);
        return good;
}

//      A whole file, written beside its name and renamed over it.
static p8 sync_publish(bipolar folder, string_address name, struct sync_grow address_to bytes)
{
        p8 part[64];
        bipolar fd;
        p8 good;
        p8 random[8];

        if (system_random_fill(random, sizeof random, 0) < 0)
                return false;
        memory_copy(part, name, string_length(name));
        memory_copy(part + string_length(name), ".new.", 5);
        memory_into_hex(part + string_length(name) + 5, random, 8);
        part[string_length(name) + 21] = 0;
        fd = system_open_at_mode(folder, part, FILE_READ_WRITE | FILE_CREATE | FILE_EXCLUSIVE | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd < 0)
                return false;
        good = system_write_all((positive)fd, bytes->data, bytes->len) == (bipolar)bytes->len &&
               system_call_1(syscall(fsync), (positive)fd) >= 0;
        system_close(fd);
        if (good)
                good = system_rename_at(folder, part, folder, name, 0) >= 0;
        if (!good)
                (void)system_remove_at(folder, part, 0);
        return good;
}

//      A file's content hash, read whole: false when it cannot be read.
static p8 sync_hash_file(struct link_sync address_to y, bipolar folder, const p8 address_to name,
                         p8 address_to out, p64 address_to size)
{
        p8 address_to block = y->block;
        positive room = sizeof y->block;
        bipolar fd = system_open_at(folder, (string_address)name, FILE_READ | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
        crypto_sha256 hash;
        p64 total = 0;

        if (fd < 0)
                return false;
        crypto_sha256_open(address_of hash);
        for (;;)
        {
                bipolar got = system_read_retry((positive)fd, block, room);

                if (got < 0)
                {
                        system_close(fd);
                        return false;
                }
                if (!got)
                        break;
                crypto_sha256_write(address_of hash, block, (positive)got);
                total += (positive)got;
        }
        system_close(fd);
        crypto_sha256_close(address_of hash, out);
        if (size)
                address_to size = total;
        return true;
}

// The far side -----------------------------------------------------------------

static fn sync_far_say_error(struct link_session address_to s, string_address why, const p8 address_to path,
                             positive length)
{
        p8 text[512];

        string_copy_bounded((string_address)text, why, sizeof text);
        if (path && length && length < 400)
        {
                positive at = string_length((string_address)text);

                memory_copy(text + at, ": ", 2);
                memory_copy(text + at + 2, path, length);
                text[at + 2 + length] = 0;
        }
        (void)link_app_say(address_of s->app->out, 'x', text, string_length((string_address)text));
}

//      The round's end at the far side: the lock let go, the stage emptied, the tables cleared.
static fn sync_far_end(struct link_sync address_to y)
{
        if (y->stage_fd >= 0)
        {
                (void)system_remove_at(y->stage_fd, "pack", 0);
                for (positive at = 0; at < y->next.count; at++)
                {
                        p8 name[16];
                        positive used = positive_into(name, at);

                        name[used] = 0;
                        (void)system_remove_at(y->stage_fd, name, 0);
                }
        }
        sync_close(address_of y->pack_fd);
        sync_close(address_of y->stage_fd);
        sync_close(address_of y->lock_fd);
        sync_close(address_of y->state_fd);
        sync_close(address_of y->root_fd);
        sync_list_clear(address_of y->old);
        sync_list_clear(address_of y->next);
        sync_table_clear(address_of y->have);
        sync_table_clear(address_of y->chunk_at);
        sync_table_clear(address_of y->need_at);
        sync_table_clear(address_of y->by_path);
        sync_table_clear(address_of y->old_path);
        y->far_needs.len = y->pack.len = y->chunk_owner.len = 0;
        y->pack_size = 0;
        y->stage = SYNC_IDLE;
}

static fn sync_far_fail(struct link_session address_to s, string_address why,
                        const p8 address_to path, positive length)
{
        s->app->sync->failed = true;
        sync_far_say_error(s, why, path, length);
        sync_far_end(s->app->sync);
}

//      Whatever is in a folder, removed: the stage a sync that was cut off left.
static p8 sync_far_empty_one(address_any context, const p8 address_to name, positive length)
{
        p8 copy[SYNC_NAME_MOST + 1];

        if (length > SYNC_NAME_MOST)
                return true;
        memory_copy(copy, name, length);
        copy[length] = 0;
        (void)system_remove_at(*(bipolar address_to)context, copy, 0);
        return true;
}

/*      PATH and its state opened, made where they are not, and the lock
        taken: 1 held, 0 another sync holds it, negative an error. */
static bipolar sync_far_take(struct link_sync address_to y)
{
        positive length = string_length((string_address)y->path);
        bipolar made;

        if (y->root_fd < 0)
        {
                //      PATH itself is followed as it is named, as push's target is: it is
                //      the asker's to name. What is under it never is.
                y->root_fd = system_open_at(AT_FDCWD, y->path, FILE_READ | O_DIRECTORY | O_CLOEXEC);
                if (y->root_fd == -ENOENT)
                {
                        p8 walk[SYNC_PATH_MOST + 1];

                        for (positive at = 1; at <= length; at++)
                                if (at == length || y->path[at] == '/')
                                {
                                        memory_copy(walk, y->path, at);
                                        walk[at] = 0;
                                        made = system_make_directory_at(AT_FDCWD, walk, 0755);
                                        if (made < 0 && made != -EEXIST)
                                                return made;
                                }
                        y->root_fd = system_open_at(AT_FDCWD, y->path, FILE_READ | O_DIRECTORY | O_CLOEXEC);
                }
                if (y->root_fd < 0)
                        return y->root_fd;
        }
        if (y->state_fd < 0)
        {
                made = system_make_directory_at(y->root_fd, ".waterlink", 0700);
                if (made < 0 && made != -EEXIST)
                        return made;
                y->state_fd = system_open_at(y->root_fd, ".waterlink", FILE_READ | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
                if (y->state_fd < 0)
                        return y->state_fd;
        }
        if (y->lock_fd < 0)
        {
                y->lock_fd = system_open_at_mode(y->state_fd, "lock",
                                                 FILE_READ_WRITE | FILE_CREATE | O_NOFOLLOW | O_CLOEXEC, 0600);
                if (y->lock_fd < 0)
                        return y->lock_fd;
        }
        //      flock, not a record lock: one per open file, so two syncs in the one listener exclude each other.
        if (system_call_2(syscall(flock), (positive)y->lock_fd, 2 | 4) < 0)
                return 0;
        made = system_make_directory_at(y->state_fd, "stage", 0700);
        if (made < 0 && made != -EEXIST)
                return made;
        y->stage_fd = system_open_at(y->state_fd, "stage", FILE_READ | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (y->stage_fd < 0)
                return y->stage_fd;
        (void)sync_folder_names(y->stage_fd, y->listing, sizeof y->listing, sync_far_empty_one, address_of y->stage_fd);
        return 1;
}

//      What the far side holds of an entry now: its facts, by its path under PATH.
static p8 sync_far_look(struct link_sync address_to y, const p8 address_to path, positive length,
                        file_facts address_to facts)
{
        p8 leaf[SYNC_NAME_MOST + 1];
        bipolar folder = sync_folder_of(y->root_fd, path, length, leaf, false);
        p8 found;

        if (folder < 0)
                return false;
        found = file_look(folder, leaf, AT_SYMLINK_NOFOLLOW, facts);
        if (folder != y->root_fd)
                system_close(folder);
        return found;
}

//      A far entry still what the manifest says: the same inode, size and times, or with full the same bytes.
static p8 sync_far_intact(struct link_sync address_to y, struct sync_list address_to list,
                          struct sync_entry address_to e, p8 full)
{
        file_facts facts;
        p32 format = e->kind == SYNC_FILE ? MODE_FILE : MODE_LINK;

        if (!sync_far_look(y, sync_name(list, e), e->name_length, address_of facts) ||
            (facts.mode & MODE_FORMAT) != format || facts.size != e->size ||
            facts.inode != e->inode || sync_device(address_of facts) != e->device ||
            sync_moment(address_of facts, 0) != e->far_mtime || sync_moment(address_of facts, 1) != e->ctime)
                return false;
        if (full && e->kind == SYNC_FILE)
        {
                p8 leaf[SYNC_NAME_MOST + 1];
                bipolar folder = sync_folder_of(y->root_fd, sync_name(list, e), e->name_length, leaf, false);
                p8 hash[SYNC_HASH];
                p8 same;

                if (folder < 0)
                        return false;
                same = sync_hash_file(y, folder, leaf, hash, null) && !memory_compare(hash, e->hash, SYNC_HASH);
                if (folder != y->root_fd)
                        system_close(folder);
                return same;
        }
        return true;
}

/*      OPEN: the lock, the last generation read and its files looked at, and
        the answer. 'o' says 0, in sync; 1, send what differs from the
        generation you named; 2, send the whole manifest. */
static fn sync_far_open(struct link_session address_to s, p64 now)
{
        struct link_sync address_to y = s->app->sync;
        struct sync_grow file = {0};
        p8 root[SYNC_HASH], excludes[SYNC_HASH], id[16];
        p64 generation = 0;
        bipolar taken = sync_far_take(y);
        p8 answer[1 + 8 + 16 + SYNC_HASH];
        p8 dirty = false;

        if (taken < 0)
        {
                sync_far_fail(s, "PATH cannot be opened there", y->path, string_length((string_address)y->path));
                return;
        }
        if (!taken)
        {
                /*      The session that holds it, in this listener. One of the same
                        machine's that has heard nothing for a second is a client
                        that was killed mid-round (a client that ends otherwise says
                        so): it is let go, and its round with it, which it had not
                        committed. One that is alive is waited for, as is any with
                        wait; anything else is refused. */
                struct link_session address_to holder = null;

                for (positive at = 0; at < LINK_SESSIONS && !holder; at++)
                {
                        struct link_session address_to t = link_self.session + at;

                        if (t != s && t->used && t->app && t->app->sync && t->app->sync->lock_fd >= 0 &&
                            t->app->sync->stage != SYNC_IDLE &&
                            string_equals((string_address)t->app->sync->path, (string_address)y->path))
                                holder = t;
                }
                if (holder && crypto_same(holder->peer, s->peer, 32) && link_age(now, holder->heard) > 1000000)
                {
                        sync_far_end(holder->app->sync);
                        holder->finished = true;
                        taken = sync_far_take(y);
                }
                else if (((holder && crypto_same(holder->peer, s->peer, 32)) || (y->flags & SYNC_OPEN_WAIT)) &&
                         now < y->lock_until)
                        return; // asked again next turn
                if (taken <= 0)
                {
                        sync_far_fail(s, "EXISTS: another sync of PATH holds its lock", y->path,
                                      string_length((string_address)y->path));
                        return;
                }
        }
        memory_zero(id, sizeof id);
        memory_zero(root, sizeof root);
        memory_zero(excludes, sizeof excludes);
        sync_list_clear(address_of y->old);
        if (sync_slurp(y->state_fd, "manifest", address_of file) &&
            !sync_list_read(address_of file, address_of y->old, address_of generation, id, root, excludes))
        {
                //      A manifest that does not read is no generation: everything is sent.
                sync_list_clear(address_of y->old);
                generation = 0;
        }
        sync_grow_free(address_of file);
        y->chunk_owner.len = 0;
        for (positive at = 0; at < y->old.count; at++)
        {
                struct sync_entry address_to e = sync_at(address_of y->old, at);
                p8 key[SYNC_HASH];
                p32 index = (p32)at;

                if (!sync_far_intact(y, address_of y->old, e, (y->flags & SYNC_OPEN_FULL) != 0))
                        e->state |= SYNC_STATE_DIRTY, dirty = true;
                sync_path_key(sync_name(address_of y->old, e), e->name_length, key);
                if (!sync_table_put(address_of y->old_path, key, index))
                        goto memory;
                for (p32 c = 0; c < e->chunks; c++)
                        if (!sync_grow_put(address_of y->chunk_owner, address_of index, 4))
                                goto memory;
        }
        sync_root(address_of y->old, root);
        y->delta = generation && generation == y->asked_generation &&
                   !memory_compare(id, y->asked_id, 16) && !(y->flags & SYNC_OPEN_FULL);
        answer[0] = !dirty && generation && !memory_compare(root, y->asked_root, SYNC_HASH) &&
                                    !memory_compare(excludes, y->asked_excludes, SYNC_HASH) &&
                                    !(y->flags & SYNC_OPEN_FULL)
                            ? 0
                    : y->delta ? 1
                               : 2;
        memory_store_unaligned(p64, answer + 1, generation);
        memory_copy(answer + 9, id, 16);
        memory_copy(answer + 25, root, SYNC_HASH);
        (void)link_app_say(address_of s->app->out, 'o', answer, sizeof answer);
        y->generation = generation;
        memory_copy(y->generation_id, id, 16);
        if (!answer[0])
        {
                sync_far_end(y);
                return;
        }
        //      What it holds that a new entry may be built from: each intact file by its
        //      bytes, and each of its chunks by its own.
        for (positive at = 0; at < y->old.count; at++)
        {
                struct sync_entry address_to e = sync_at(address_of y->old, at);
                struct sync_chunk address_to chunks = sync_chunks(address_of y->old, e);

                if (e->kind != SYNC_FILE || (e->state & SYNC_STATE_DIRTY))
                        continue;
                if (!sync_table_put(address_of y->have, e->hash, (p32)at))
                        goto memory;
                for (p32 c = 0; c < e->chunks; c++)
                        if (!sync_table_put(address_of y->chunk_at, chunks[c].hash,
                                            (p32)(chunks + c - (struct sync_chunk address_to)y->old.chunks.data)))
                                goto memory;
        }
        sync_list_clear(address_of y->next);
        if (y->delta)
        {
                //      The delta is made on the generation, as it was.
                for (positive at = 0; at < y->old.count; at++)
                {
                        struct sync_entry address_to e = sync_at(address_of y->old, at);
                        struct sync_entry copy = *e;
                        p8 key[SYNC_HASH];

                        copy.state = e->state & SYNC_STATE_DIRTY;
                        if (!sync_add(address_of y->next, address_of copy, sync_name(address_of y->old, e),
                                      e->name_length, sync_target(address_of y->old, e), e->target_length))
                                goto memory;
                        sync_path_key(sync_name(address_of y->old, e), e->name_length, key);
                        if (!sync_table_put(address_of y->by_path, key, (p32)at))
                                goto memory;
                }
        }
        y->stage = SYNC_MANIFEST;
        return;
memory:
        sync_far_fail(s, "the far side has no memory for the manifest", null, 0);
}

static b32 sync_far_manifest(struct link_session address_to s, const p8 address_to body, positive length)
{
        struct link_sync address_to y = s->app->sync;
        struct sync_reader r = {body, length};

        if (y->stage != SYNC_MANIFEST)
                return -1;
        while (r.left)
        {
                struct sync_entry e;
                p8 name[SYNC_PATH_MOST + 1], target[SYNC_PATH_MOST + 1];
                p8 key[SYNC_HASH];
                p32 at;

                if (!sync_entry_hear(address_of r, address_of e, name, target))
                {
                        sync_far_fail(s, "a manifest entry is malformed", null, 0);
                        return 0;
                }
                sync_path_key(name, e.name_length, key);
                at = sync_table_get(address_of y->by_path, key);
                if (e.kind == SYNC_GONE)
                {
                        if (at != ~0u)
                                sync_at(address_of y->next, at)->state |= SYNC_STATE_GONE;
                        continue;
                }
                e.state = SYNC_STATE_CHANGED;
                if (at != ~0u)
                {
                        //      A path named again in a round, or changed from the generation:
                        //      the old entry goes, this one takes its place at the end.
                        struct sync_entry address_to was = sync_at(address_of y->next, at);

                        if (!(was->state & SYNC_STATE_GONE) && !y->delta)
                        {
                                sync_far_fail(s, "a manifest names a path twice", name, e.name_length);
                                return 0;
                        }
                        was->state |= SYNC_STATE_GONE;
                }
                if (!sync_add(address_of y->next, address_of e, name, e.name_length, target, e.target_length))
                {
                        sync_far_fail(s, "the far side has no memory for the manifest", null, 0);
                        return 0;
                }
                //      Put again: the newest entry for a path is the one a later one replaces.
                {
                        positive size = y->by_path.capacity;

                        (void)size;
                        if (at != ~0u)
                        {
                                p32 address_to slot = sync_table_slot(address_of y->by_path, key);

                                slot[0] = (p32)(y->next.count - 1);
                        }
                        else if (!sync_table_put(address_of y->by_path, key, (p32)(y->next.count - 1)))
                        {
                                sync_far_fail(s, "the far side has no memory for the manifest", null, 0);
                                return 0;
                        }
                }
        }
        return 0;
}

//      Whether a file there that the sync does not own holds what an entry names: then it is taken as the sync's.
static p8 sync_far_adoptable(struct link_sync address_to y, struct sync_list address_to list,
                             struct sync_entry address_to e, file_facts address_to facts)
{
        p8 leaf[SYNC_NAME_MOST + 1];
        bipolar folder;
        p8 hash[SYNC_HASH];
        p8 same = false;

        if (e->kind == SYNC_FILE && (facts->mode & MODE_FORMAT) != MODE_FILE)
                return false;
        if (e->kind == SYNC_LINK && (facts->mode & MODE_FORMAT) != MODE_LINK)
                return false;
        if (facts->size != e->size)
                return false;
        folder = sync_folder_of(y->root_fd, sync_name(list, e), e->name_length, leaf, false);
        if (folder < 0)
                return false;
        if (e->kind == SYNC_FILE)
                same = sync_hash_file(y, folder, leaf, hash, null) && !memory_compare(hash, e->hash, SYNC_HASH);
        else
        {
                p8 target[SYNC_PATH_MOST + 1];
                bipolar got = system_read_link_at(folder, leaf, (string_address)target, sizeof target);

                same = got == (bipolar)e->target_length &&
                       !memory_compare(target, sync_target(list, e), e->target_length);
        }
        if (folder != y->root_fd)
                system_close(folder);
        return same;
}

static p8 sync_far_chunks_copy(struct link_sync address_to y, struct sync_entry address_to into,
                               struct sync_entry address_to from)
{
        into->chunk = (p32)(y->next.chunks.len / sizeof(struct sync_chunk));
        into->chunks = from->chunks;
        return sync_grow_put(address_of y->next.chunks, sync_chunks(address_of y->old, from),
                             (positive)from->chunks * sizeof(struct sync_chunk));
}

/*      The manifest's end: the next generation's entries in order and judged,
        each one's fate decided against the last (the same, touched in place,
        built in the stage, or taken as it is there), and the answer: the
        contents the far side lacks, how many entries change and go, and with
        a dry run the paths that would go. */
static fn sync_far_manifest_end(struct link_session address_to s)
{
        struct link_sync address_to y = s->app->sync;
        struct sync_list address_to next = address_of y->next;
        struct sync_grow answer = {0};
        struct sync_grow gone = {0};
        struct sync_table seen = {0};
        p32 kept = 0, needs = 0;

        //      The live entries together, then in order.
        for (positive at = 0; at < next->count; at++)
                if (!(sync_at(next, at)->state & SYNC_STATE_GONE))
                        *sync_at(next, kept++) = *sync_at(next, at);
        next->count = kept;
        next->entries.len = kept * sizeof(struct sync_entry);
        sync_table_clear(address_of y->by_path);
        if (!sync_sort(next))
                goto memory;
        y->changed = y->removed = 0;
        y->total = 0;
        y->far_needs.len = 0;
        y->need_bytes = 0;
        for (positive at = 0; at < next->count; at++)
        {
                struct sync_entry address_to e = sync_at(next, at);
                p8 address_to name = sync_name(next, e);
                p8 key[SYNC_HASH];
                p32 was;

                y->total += e->size;
                if (at && !sync_compare_names(sync_name(next, e - 1), (e - 1)->name_length, name, e->name_length))
                {
                        sync_far_fail(s, "a manifest names a path twice", name, e->name_length);
                        goto done;
                }
#if defined(MACOS)
                //      A Mac's disk folds case: two names that differ only in it would be one file.
                {
                        p8 folded[SYNC_PATH_MOST];

                        for (positive c = 0; c < e->name_length; c++)
                                folded[c] = byte_to_lower(name[c]);
                        sync_path_key(folded, e->name_length, key);
                        if (sync_table_get(address_of seen, key) != ~0u)
                        {
                                sync_far_fail(s, "two names differ only in case, and this disk would fold them", name,
                                              e->name_length);
                                goto done;
                        }
                        if (!sync_table_put(address_of seen, key, (p32)at))
                                goto memory;
                }
#endif
                //      Each folder a path passes through, which no entry may also be.
                for (positive c = 0; c < e->name_length; c++)
                        if (name[c] == '/')
                        {
                                sync_path_key(name, c, key);
                                if (!sync_table_put(address_of y->by_path, key, (p32)at))
                                        goto memory;
                        }
                sync_path_key(name, e->name_length, key);
                was = sync_table_get(address_of y->old_path, key);
                e->state = 0;
                e->chunk = e->chunks = 0;
                if (was != ~0u)
                {
                        struct sync_entry address_to o = sync_at(address_of y->old, was);
                        p8 bytes = o->kind == e->kind && !memory_compare(o->hash, e->hash, SYNC_HASH) &&
                                   o->size == e->size && !(o->state & SYNC_STATE_DIRTY) &&
                                   o->target_length == e->target_length &&
                                   !memory_compare(sync_target(address_of y->old, o), sync_target(next, e), e->target_length);

                        o->state |= SYNC_STATE_GONE; // seen: not removed
                        if (bytes)
                        {
                                e->device = o->device;
                                e->inode = o->inode;
                                e->ctime = o->ctime;
                                e->far_mtime = o->far_mtime;
                                if (!sync_far_chunks_copy(y, e, o))
                                        goto memory;
                                if (o->mode != e->mode || o->mtime != e->mtime)
                                        e->state = SYNC_STATE_TOUCH | SYNC_STATE_CHANGED;
                                y->changed += e->state != 0;
                                continue;
                        }
                }
                else
                {
                        file_facts facts;

                        //      Not the sync's: a file there is taken only when it is these bytes.
                        if (sync_far_look(y, name, e->name_length, address_of facts))
                        {
                                if ((facts.mode & MODE_FORMAT) == MODE_DIRECTORY ||
                                    !sync_far_adoptable(y, next, e, address_of facts))
                                {
                                        sync_far_fail(s, "a file is there that the sync did not put there (remove it there, or exclude it)",
                                                      name, e->name_length);
                                        goto done;
                                }
                                e->state = SYNC_STATE_ADOPT | SYNC_STATE_CHANGED;
                                y->changed++;
                                continue;
                        }
                }
                e->state = SYNC_STATE_BUILD | SYNC_STATE_CHANGED;
                y->changed++;
                if (e->kind != SYNC_FILE || !e->size)
                        continue;
                {
                        p32 source = sync_table_get(address_of y->have, e->hash);

                        if (source != ~0u)
                        {
                                if (!sync_far_chunks_copy(y, e, sync_at(address_of y->old, source)))
                                        goto memory;
                                continue;
                        }
                }
                //      Bytes it lacks: asked for once however many entries hold them.
                if (sync_table_get(address_of y->need_at, e->hash) == ~0u)
                {
                        p32 index = (p32)at;

                        if (!sync_table_put(address_of y->need_at, e->hash, (p32)(y->far_needs.len / 4)) ||
                            !sync_grow_put(address_of y->far_needs, address_of index, 4) ||
                            !sync_grow_put(address_of answer, e->hash, SYNC_HASH))
                                goto memory;
                        needs++;
                        y->need_bytes += e->size;
                }
        }
        //      No entry is a folder another passes through.
        for (positive at = 0; at < next->count; at++)
        {
                struct sync_entry address_to e = sync_at(next, at);
                p8 key[SYNC_HASH];

                sync_path_key(sync_name(next, e), e->name_length, key);
                if (sync_table_get(address_of y->by_path, key) != ~0u)
                {
                        sync_far_fail(s, "a path is a file and a folder at once", sync_name(next, e), e->name_length);
                        goto done;
                }
        }
        //      What the last generation had that this one does not is removed.
        for (positive at = 0; at < y->old.count; at++)
        {
                struct sync_entry address_to o = sync_at(address_of y->old, at);

                if (o->state & SYNC_STATE_GONE)
                {
                        o->state &= ~SYNC_STATE_GONE;
                        continue;
                }
                o->state |= SYNC_STATE_GONE | SYNC_STATE_CHANGED; // to remove
                y->removed++;
                if (y->flags & SYNC_OPEN_DRY)
                {
                        p16 length = o->name_length;

                        if (!sync_grow_put(address_of gone, address_of length, 2) ||
                            !sync_grow_put(address_of gone, sync_name(address_of y->old, o), length))
                                goto memory;
                }
        }
        {
                p8 head[16];
                struct sync_grow whole = {0};

                memory_store_unaligned(p32, head, needs);
                memory_store_unaligned(p32, head + 4, y->changed);
                memory_store_unaligned(p32, head + 8, y->removed);
                memory_store_unaligned(p32, head + 12, (p32)gone.len);
                if (!sync_grow_put(address_of whole, head, sizeof head) ||
                    !sync_grow_put(address_of whole, answer.data, answer.len) ||
                    !sync_grow_put(address_of whole, gone.data, gone.len) ||
                    whole.len > LINK_FS_MSG_MAX)
                {
                        sync_grow_free(address_of whole);
                        goto memory;
                }
                (void)link_app_say(address_of s->app->out, 'n', whole.data, whole.len);
                sync_grow_free(address_of whole);
        }
        y->stage = SYNC_DATA;
        goto done;
memory:
        sync_far_fail(s, "the far side has no memory for the manifest", null, 0);
done:
        sync_grow_free(address_of answer);
        sync_grow_free(address_of gone);
        sync_table_free(address_of seen);
}

//      A needed file's chunks: kept as its chunk list, and answered with the ones the far side lacks.
static b32 sync_far_chunks(struct link_session address_to s, const p8 address_to body, positive length)
{
        struct link_sync address_to y = s->app->sync;
        struct sync_reader r = {body, length};
        p8 hash[SYNC_HASH];
        p32 count, need;
        struct sync_entry address_to e;
        struct sync_grow answer = {0};
        p64 offset = 0;
        p32 lacking = 0;

        if (y->stage != SYNC_DATA || !sync_read(address_of r, hash, SYNC_HASH) ||
            !sync_read(address_of r, address_of count, 4))
                return -1;
        need = sync_table_get(address_of y->need_at, hash);
        if (need == ~0u)
                return -1;
        e = sync_at(address_of y->next, ((p32 address_to)y->far_needs.data)[need]);
        if (e->chunks || !count || count > e->size || r.left != (positive)count * (SYNC_HASH + 4))
                return -1;
        e->chunk = (p32)(y->next.chunks.len / sizeof(struct sync_chunk));
        if (!sync_grow_put(address_of answer, hash, SYNC_HASH) || !sync_grow_put(address_of answer, address_of lacking, 4))
                goto memory;
        for (p32 at = 0; at < count; at++)
        {
                struct sync_chunk c;

                (void)sync_read(address_of r, c.hash, SYNC_HASH);
                (void)sync_read(address_of r, address_of c.length, 4);
                c.offset = offset;
                if (!c.length || c.length > SYNC_CHUNK_MOST || offset + c.length > e->size)
                {
                        sync_grow_free(address_of answer);
                        return -1;
                }
                offset += c.length;
                if (!sync_grow_put(address_of y->next.chunks, address_of c, sizeof c))
                        goto memory;
                if (sync_table_get(address_of y->chunk_at, c.hash) == ~0u)
                {
                        if (!sync_grow_put(address_of answer, address_of at, 4))
                                goto memory;
                        lacking++;
                }
        }
        if (offset != e->size)
        {
                sync_grow_free(address_of answer);
                return -1;
        }
        e->chunks = count;
        memory_store_unaligned(p32, answer.data + SYNC_HASH, lacking);
        (void)link_app_say(address_of s->app->out, 'w', answer.data, answer.len);
        sync_grow_free(address_of answer);
        return 0;
memory:
        sync_grow_free(address_of answer);
        sync_far_fail(s, "the far side has no memory for the chunks", null, 0);
        return 0;
}

/*      A chunk: unpacked, its hash held to what it claims, and kept in the
        stage's pack, where the building finds it by that hash. The chunk
        index of a pack chunk is past every old one's: the old chunks are
        the first y->old.chunks.len / sizeof of them. */
static b32 sync_far_data(struct link_session address_to s, const p8 address_to body, positive length)
{
        struct link_sync address_to y = s->app->sync;
        struct sync_reader r = {body, length};
        struct sync_chunk c;
        p8 format;
        p8 check[SYNC_HASH];
        bipolar plain;

        if (y->stage != SYNC_DATA || !sync_read(address_of r, c.hash, SYNC_HASH) ||
            !sync_read(address_of r, address_of c.length, 4) || !sync_read(address_of r, address_of format, 1) ||
            !c.length || c.length > SYNC_CHUNK_MOST || r.left > PUSH_FRAME_MAX)
                return -1;
        if (format == PUSH_FORMAT_RAW)
        {
                if (r.left != c.length)
                        return -1;
                memory_copy(y->received, r.at, c.length);
                plain = c.length;
        }
        else if (format == PUSH_FORMAT_DICTIONARY)
                plain = zstd_inflate((p8 address_to)r.at, r.left, y->received, SYNC_CHUNK_MOST);
        else
                return -1;
        crypto_sha256_of(y->received, c.length, check);
        if (plain != (bipolar)c.length || memory_compare(check, c.hash, SYNC_HASH))
        {
                sync_far_fail(s, "a chunk is not the bytes its hash names", null, 0);
                return 0;
        }
        if (sync_table_get(address_of y->chunk_at, c.hash) != ~0u)
                return 0;
        //      No more than the files that were asked for hold: a peer cannot fill the disk past them.
        if (y->pack_size + c.length > y->need_bytes)
                return -1;
        if (y->pack_fd < 0)
        {
                y->pack_fd = system_open_at_mode(y->stage_fd, "pack",
                                                 FILE_READ_WRITE | FILE_CREATE | FILE_EXCLUSIVE | O_NOFOLLOW | O_CLOEXEC, 0600);
                if (y->pack_fd < 0)
                {
                        sync_far_fail(s, "the stage cannot be written there", null, 0);
                        return 0;
                }
        }
        if (system_write_all((positive)y->pack_fd, y->received, c.length) != (bipolar)c.length)
        {
                sync_far_fail(s, "the stage cannot be written there (is the disk full?)", null, 0);
                return 0;
        }
        c.offset = y->pack_size;
        y->pack_size += c.length;
        if (!sync_table_put(address_of y->chunk_at, c.hash,
                            (p32)(y->old.chunks.len / sizeof(struct sync_chunk) + y->pack.len / sizeof c)) ||
            !sync_grow_put(address_of y->pack, address_of c, sizeof c))
                sync_far_fail(s, "the far side has no memory for the chunks", null, 0);
        y->sent += length;
        return 0;
}

//      A chunk's bytes from wherever the far side holds them, its hash held to its name.
static p8 sync_far_chunk_read(struct link_sync address_to y, const struct sync_chunk address_to want,
                              p8 address_to into)
{
        p32 at = sync_table_get(address_of y->chunk_at, want->hash);
        positive olds = y->old.chunks.len / sizeof(struct sync_chunk);
        p8 check[SYNC_HASH];

        if (at == ~0u)
                return false;
        if (at >= olds)
        {
                struct sync_chunk address_to c = (struct sync_chunk address_to)y->pack.data + (at - olds);

                if (c->length != want->length ||
                    system_call_4(syscall(pread64), (positive)y->pack_fd, (positive)into, c->length, c->offset) !=
                            (bipolar)c->length)
                        return false;
                return true;
        }
        {
                struct sync_chunk address_to c = (struct sync_chunk address_to)y->old.chunks.data + at;
                struct sync_entry address_to owner = null;
                p8 leaf[SYNC_NAME_MOST + 1];
                bipolar folder, fd;
                bipolar got;

                //      The old entry whose chunk list holds it: the lists are in the entries' order.
                if (at < y->chunk_owner.len / 4)
                        owner = sync_at(address_of y->old, ((p32 address_to)y->chunk_owner.data)[at]);
                if (!owner || c->length != want->length)
                        return false;
                folder = sync_folder_of(y->root_fd, sync_name(address_of y->old, owner), owner->name_length, leaf, false);
                if (folder < 0)
                        return false;
                fd = system_open_at(folder, leaf, FILE_READ | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
                if (folder != y->root_fd)
                        system_close(folder);
                if (fd < 0)
                        return false;
                got = system_call_4(syscall(pread64), (positive)fd, (positive)into, c->length, c->offset);
                system_close(fd);
                if (got != (bipolar)c->length)
                        return false;
        }
        //      Read from a file the far side keeps: it may have changed since it was looked at.
        crypto_sha256_of(into, want->length, check);
        return !memory_compare(check, want->hash, SYNC_HASH);
}

//      One entry built in the stage, under its index: a link, or a file from its chunks, its whole hash checked.
static p8 sync_far_build(struct link_sync address_to y, positive at)
{
        struct sync_entry address_to e = sync_at(address_of y->next, at);
        p8 name[16];
        positive used = positive_into(name, at);
        bipolar fd;
        crypto_sha256 hash;
        p8 whole[SYNC_HASH];
        struct sync_chunk address_to chunks = sync_chunks(address_of y->next, e);

        name[used] = 0;
        if (e->kind == SYNC_LINK)
                return system_symbolic_link_at(sync_target(address_of y->next, e), y->stage_fd, name) >= 0 &&
                       sync_set_time(-1, y->stage_fd, name, e->mtime) >= 0;
        if (e->size && e->chunks == 0)
                return false;
        fd = system_open_at_mode(y->stage_fd, name, 1 | FILE_CREATE | FILE_EXCLUSIVE | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd < 0)
                return false;
        crypto_sha256_open(address_of hash);
        for (p32 c = 0; c < e->chunks; c++)
                if (!sync_far_chunk_read(y, chunks + c, y->received) ||
                    system_write_all((positive)fd, y->received, chunks[c].length) != (bipolar)chunks[c].length)
                {
                        system_close(fd);
                        return false;
                }
                else
                        crypto_sha256_write(address_of hash, y->received, chunks[c].length);
        crypto_sha256_close(address_of hash, whole);
        if (memory_compare(whole, e->hash, SYNC_HASH) ||
            system_call_2(syscall(fchmod), (positive)fd, e->mode) < 0 ||
            sync_set_time(fd, -1, null, e->mtime) < 0)
        {
                system_close(fd);
                return false;
        }
        system_close(fd);
        return true;
}

//      The folder an entry goes in, made: an old entry the round removes may stand where one of its folders goes.
static bipolar sync_far_folder_for(struct link_sync address_to y, struct sync_entry address_to e, p8 address_to leaf)
{
        bipolar folder = sync_folder_of(y->root_fd, sync_name(address_of y->next, e), e->name_length, leaf, true);

        if (folder != -ENOTDIR && folder != -EEXIST && folder != -ELOOP)
                return folder;
        for (positive at = 0; at < y->old.count; at++)
        {
                struct sync_entry address_to o = sync_at(address_of y->old, at);
                p8 address_to path = sync_name(address_of y->old, o);
                p8 old_leaf[SYNC_NAME_MOST + 1];

                if ((o->state & SYNC_STATE_GONE) && o->name_length < e->name_length &&
                    !memory_compare(path, sync_name(address_of y->next, e), o->name_length) &&
                    sync_name(address_of y->next, e)[o->name_length] == '/')
                {
                        bipolar above = sync_folder_of(y->root_fd, path, o->name_length, old_leaf, false);

                        if (above >= 0)
                        {
                                (void)system_remove_at(above, old_leaf, 0);
                                if (above != y->root_fd)
                                        system_close(above);
                        }
                }
        }
        return sync_folder_of(y->root_fd, sync_name(address_of y->next, e), e->name_length, leaf, true);
}

//      A full path under PATH, for the link's own-file check.
static p8 sync_far_whole(struct link_sync address_to y, const p8 address_to path, positive length,
                         p8 address_to into, positive room)
{
        positive top = string_length((string_address)y->path);

        if (top + 1 + length + 1 > room)
                return false;
        memory_copy(into, y->path, top);
        into[top] = '/';
        memory_copy(into + top + 1, path, length);
        into[top + 1 + length] = 0;
        return true;
}

/*      COMMIT: every entry that is built, built in the stage; then renamed
        into place, touched in place, taken as it is; what is gone removed,
        and its emptied folders with it; and the new manifest and generation
        written. Up to the first rename nothing of PATH has changed. */
static fn sync_far_commit(struct link_session address_to s)
{
        struct link_sync address_to y = s->app->sync;
        struct sync_list address_to next = address_of y->next;
        struct sync_grow file = {0};
        p8 root[SYNC_HASH];
        p8 answer[8 + 16 + SYNC_HASH + 4 + 4 + 8 + 8];
        p64 generation = y->generation + 1;

        //      Entries of the same bytes share the chunk list of the one that was asked for.
        for (positive at = 0; at < next->count; at++)
        {
                struct sync_entry address_to e = sync_at(next, at);
                p32 need;

                if (!(e->state & SYNC_STATE_BUILD) || e->kind != SYNC_FILE || !e->size || e->chunks)
                        continue;
                need = sync_table_get(address_of y->need_at, e->hash);
                if (need != ~0u)
                {
                        struct sync_entry address_to asked = sync_at(next, ((p32 address_to)y->far_needs.data)[need]);

                        e->chunk = asked->chunk;
                        e->chunks = asked->chunks;
                }
        }
        for (positive at = 0; at < next->count; at++)
        {
                struct sync_entry address_to e = sync_at(next, at);

                if ((e->state & SYNC_STATE_BUILD) && !sync_far_build(y, at))
                {
                        sync_far_fail(s, "a file could not be built there (the data is missing, or the disk refused)",
                                      sync_name(next, e), e->name_length);
                        return;
                }
        }
        for (positive at = 0; at < next->count; at++)
        {
                struct sync_entry address_to e = sync_at(next, at);
                p8 leaf[SYNC_NAME_MOST + 1];
                p8 whole[SYNC_PATH_MOST * 2 + 2];
                bipolar folder;
                file_facts facts;

                if (!(e->state & (SYNC_STATE_BUILD | SYNC_STATE_TOUCH | SYNC_STATE_ADOPT)))
                        continue;
                if (!sync_far_whole(y, sync_name(next, e), e->name_length, whole, sizeof whole) ||
                    link_path_is_own((string_address)whole))
                {
                        sync_far_fail(s, "that file is part of the link itself", sync_name(next, e), e->name_length);
                        return;
                }
                folder = sync_far_folder_for(y, e, leaf);
                if (folder < 0)
                {
                        sync_far_fail(s, "a folder cannot be made there", sync_name(next, e), e->name_length);
                        return;
                }
                if (e->state & SYNC_STATE_BUILD)
                {
                        p8 name[16];
                        positive used = positive_into(name, at);

                        name[used] = 0;
                        if (system_rename_at(y->stage_fd, name, folder, leaf, 0) < 0)
                        {
                                if (folder != y->root_fd)
                                        system_close(folder);
                                sync_far_fail(s, "a file cannot be put in its place there", sync_name(next, e),
                                              e->name_length);
                                return;
                        }
                }
                else if (e->kind == SYNC_FILE)
                {
                        bipolar fd = system_open_at(folder, leaf, FILE_READ | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);

                        if (fd >= 0)
                        {
                                (void)system_call_2(syscall(fchmod), (positive)fd, e->mode);
                                (void)sync_set_time(fd, -1, null, e->mtime);
                                system_close(fd);
                        }
                }
                else
                        (void)sync_set_time(-1, folder, leaf, e->mtime);
                if (file_look(folder, leaf, AT_SYMLINK_NOFOLLOW, address_of facts))
                {
                        e->device = sync_device(address_of facts);
                        e->inode = facts.inode;
                        e->ctime = sync_moment(address_of facts, 1);
                        e->far_mtime = sync_moment(address_of facts, 0);
                }
                if (folder != y->root_fd)
                        system_close(folder);
        }
        //      What is gone: only what the last generation owned, and only while it is still a file or a link.
        for (positive at = 0; at < y->old.count; at++)
        {
                struct sync_entry address_to o = sync_at(address_of y->old, at);
                p8 address_to path = sync_name(address_of y->old, o);
                p8 leaf[SYNC_NAME_MOST + 1];
                bipolar folder;
                file_facts facts;

                if (!(o->state & SYNC_STATE_GONE))
                        continue;
                folder = sync_folder_of(y->root_fd, path, o->name_length, leaf, false);
                if (folder < 0)
                        continue;
                if (file_look(folder, leaf, AT_SYMLINK_NOFOLLOW, address_of facts) &&
                    (facts.mode & MODE_FORMAT) != MODE_DIRECTORY)
                        (void)system_remove_at(folder, leaf, 0);
                if (folder != y->root_fd)
                        system_close(folder);
                //      Its folders, from the deepest, while each is empty.
                for (positive c = o->name_length; c-- > 0;)
                        if (path[c] == '/')
                        {
                                bipolar above = sync_folder_of(y->root_fd, path, c, leaf, false);

                                if (above < 0)
                                        break;
                                if (system_remove_at(above, leaf, AT_REMOVEDIR) < 0)
                                {
                                        if (above != y->root_fd)
                                                system_close(above);
                                        break;
                                }
                                if (above != y->root_fd)
                                        system_close(above);
                        }
        }
        sync_root(next, root);
        if (!y->generation)
                (void)system_random_fill(y->generation_id, 16, 0);
        if (!sync_list_write(address_of file, next, generation, y->generation_id, root, y->asked_excludes) ||
            !sync_publish(y->state_fd, "manifest", address_of file))
        {
                sync_grow_free(address_of file);
                sync_far_fail(s, "the manifest cannot be written there", null, 0);
                return;
        }
        sync_grow_free(address_of file);
        memory_store_unaligned(p64, answer, generation);
        memory_copy(answer + 8, y->generation_id, 16);
        memory_copy(answer + 24, root, SYNC_HASH);
        memory_store_unaligned(p32, answer + 56, y->changed);
        memory_store_unaligned(p32, answer + 60, y->removed);
        memory_store_unaligned(p64, answer + 64, y->sent);
        memory_store_unaligned(p64, answer + 72, y->total);
        (void)link_app_say(address_of s->app->out, 'k', answer, sizeof answer);
        sync_far_end(y);
}

static fn sync_far_run(struct link_session address_to s);

//      A message to the far side's sync.
static b32 sync_far_take_message(struct link_session address_to s, p8 op, const p8 address_to body,
                                 positive length)
{
        struct link_sync address_to y = s->app->sync;

        switch (op)
        {
        case 'O':
                if (length != 1 + SYNC_HASH + 8 + 16 + SYNC_HASH || y->stage != SYNC_IDLE)
                        return -1;
                y->flags = body[0];
                memory_copy(y->asked_root, body + 1, SYNC_HASH);
                y->asked_generation = memory_load_unaligned(p64, body + 33);
                memory_copy(y->asked_id, body + 41, 16);
                memory_copy(y->asked_excludes, body + 57, SYNC_HASH);
                y->lock_until = link_self.now + SYNC_LOCK_WAIT;
                y->sent = 0;
                y->failed = false;
                y->stage = SYNC_OPENING;
                sync_far_open(s, link_self.now);
                return 0;
        case 'M':
                return sync_far_manifest(s, body, length);
        case 'm':
                if (y->stage != SYNC_MANIFEST || length)
                        return -1;
                sync_far_manifest_end(s);
                return 0;
        case 'C':
                return sync_far_chunks(s, body, length);
        case 'D':
                return sync_far_data(s, body, length);
        case 'K':
                if (y->stage != SYNC_DATA || (y->flags & SYNC_OPEN_DRY) || length < 3)
                        return -1;
                y->command_length = memory_load_unaligned(p16, body + 1);
                if (y->command_length != length - 3 || y->command_length > LINK_REQUEST_MAX ||
                    memory_first_of((p8 address_to)body + 3, 0, y->command_length))
                        return -1;
                memory_copy(y->command, body + 3, y->command_length);
                y->command[y->command_length] = 0;
                sync_far_commit(s);
                if (y->command_length && !y->failed)
                        sync_far_run(s);
                return 0;
        case 'R':
                //      In sync already: the command alone.
                if (y->stage != SYNC_IDLE || length < 3)
                        return -1;
                y->command_length = memory_load_unaligned(p16, body + 1);
                if (!y->command_length || y->command_length != length - 3 || y->command_length > LINK_REQUEST_MAX ||
                    memory_first_of((p8 address_to)body + 3, 0, y->command_length))
                        return -1;
                memory_copy(y->command, body + 3, y->command_length);
                y->command[y->command_length] = 0;
                sync_far_run(s);
                return 0;
        case 'A':
                if (y->stage == SYNC_IDLE || length)
                        return -1;
                sync_far_end(y);
                (void)link_app_say(address_of s->app->out, 'a', null, 0);
                return 0;
        default:
                return -1;
        }
}

//      A turn at the far side: a lock that was busy, asked for again.
static fn sync_far_turn(struct link_session address_to s, p64 now)
{
        struct link_sync address_to y = s->app->sync;

        if (y->stage == SYNC_OPENING)
                sync_far_open(s, now);
}

// The client -------------------------------------------------------------------

/*      A pattern of gitignore's: * and ? within a component, [..] a class,
        ** across components. */
static p8 sync_glob(const p8 address_to pattern, positive plength, const p8 address_to text, positive tlength)
{
        positive p = 0, t = 0;
        positive star_p = ~(positive)0, star_t = 0;

        while (t < tlength || p < plength)
        {
                if (p + 1 < plength && pattern[p] == '*' && pattern[p + 1] == '*')
                {
                        //      ** with what follows anywhere after, a slash after it optional.
                        positive rest = p + 2;

                        if (rest < plength && pattern[rest] == '/')
                                rest++;
                        for (positive at = t; at <= tlength; at++)
                                if ((at == t || text[at - 1] == '/' || rest == plength) &&
                                    sync_glob(pattern + rest, plength - rest, text + at, tlength - at))
                                        return true;
                        return false;
                }
                if (p < plength && pattern[p] == '*')
                {
                        star_p = p++;
                        star_t = t;
                        continue;
                }
                if (p < plength && t < tlength && text[t] != '/')
                {
                        p8 c = pattern[p];

                        if (c == '?')
                        {
                                p++, t++;
                                continue;
                        }
                        if (c == '[')
                        {
                                positive at = p + 1;
                                p8 negate = at < plength && (pattern[at] == '!' || pattern[at] == '^');
                                p8 matched = false;

                                at += negate;
                                for (p8 first = true; at < plength && (first || pattern[at] != ']'); first = false)
                                {
                                        p8 low = pattern[at], high = low;

                                        if (at + 2 < plength && pattern[at + 1] == '-' && pattern[at + 2] != ']')
                                                high = pattern[at + 2], at += 2;
                                        matched |= text[t] >= low && text[t] <= high;
                                        at++;
                                }
                                if (at < plength && matched != negate)
                                {
                                        p = at + 1, t++;
                                        continue;
                                }
                        }
                        else if (c == '\\' && p + 1 < plength && pattern[p + 1] == text[t])
                        {
                                p += 2, t++;
                                continue;
                        }
                        else if (c == text[t])
                        {
                                p++, t++;
                                continue;
                        }
                }
                else if (p < plength && t < tlength && pattern[p] == '/' && text[t] == '/')
                {
                        p++, t++;
                        continue;
                }
                //      Back to the last star, which takes one more byte of this component.
                if (star_p != ~(positive)0 && star_t < tlength && text[star_t] != '/')
                {
                        p = star_p + 1;
                        t = ++star_t;
                        continue;
                }
                return false;
        }
        return true;
}

/*      Whether DIR's entry at rel (name its last component) is left out: the
        last pattern that matches it says, ! taking it back. A pattern with a
        slash before its end is anchored at DIR, one without matches the
        name at any depth, and one that ends in a slash only a folder. */
static p8 sync_excluded(struct link_sync address_to y, const p8 address_to rel, positive length,
                        const p8 address_to name, positive name_length, p8 folder)
{
        p8 out = false;
        const p8 address_to at = y->excludes.data;

        for (positive n = 0; n < y->exclude_count; n++)
        {
                positive plength = string_length((string_address)at);
                const p8 address_to pattern = at;
                p8 negate = false, only_folders = false, anchored = false;

                at += plength + 1;
                if (plength && pattern[0] == '!')
                        negate = true, pattern++, plength--;
                if (plength && pattern[plength - 1] == '/')
                        only_folders = true, plength--;
                if (plength && memory_first_of((p8 address_to)pattern, '/', plength))
                        anchored = true;
                if (plength && pattern[0] == '/')
                        pattern++, plength--;
                if (!plength || (only_folders && !folder))
                        continue;
                if (anchored ? sync_glob(pattern, plength, rel, length) : sync_glob(pattern, plength, name, name_length))
                        out = !negate;
        }
        return out;
}

static p8 sync_exclude_add(struct link_sync address_to y, const p8 address_to pattern, positive length)
{
        p8 zero = 0;

        while (length && (pattern[length - 1] == ' ' || pattern[length - 1] == '\r' || pattern[length - 1] == '\t'))
                length--;
        if (!length || pattern[0] == '#')
                return true;
        if (memory_first_of((p8 address_to)pattern, 0, length))
                return false;
        y->exclude_count++;
        return sync_grow_put(address_of y->excludes, pattern, length) && sync_grow_put(address_of y->excludes, address_of zero, 1);
}

//      The names a folder holds, each with a NUL after it: listed whole before any is looked at, so a walk can go down.
static p8 sync_folder_list_one(address_any context, const p8 address_to name, positive length)
{
        p8 zero = 0;

        return sync_grow_put((struct sync_grow address_to)context, name, length) &&
               sync_grow_put((struct sync_grow address_to)context, address_of zero, 1);
}

struct sync_walk_state {
        struct link_sync address_to y;
        p8 path[SYNC_PATH_MOST + 2];
        p8 why[SYNC_PATH_MOST + 128];
        p8 full; // every file hashed again
        positive hashed; // files read this walk
};

#if !defined(MACOS)
static fn sync_watch_folder(struct link_sync address_to y, bipolar folder);
#endif

static p8 sync_walk(struct sync_walk_state address_to w, bipolar folder, positive length, positive depth)
{
        struct link_sync address_to y = w->y;
#if !defined(MACOS)
        sync_watch_folder(y, folder);
#endif
        struct sync_grow names = {0};
        p8 good = depth < SYNC_DEPTH_MOST &&
                  sync_folder_names(folder, y->listing, sizeof y->listing, sync_folder_list_one, address_of names);

        if (!good && !w->why[0])
        {
                string_copy_bounded((string_address)w->why, "a folder cannot be read: ", sizeof w->why);
                string_append_bounded((string_address)w->why, length ? (string_address)w->path : (string_address)y->dir,
                                      sizeof w->why);
        }
        for (positive at = 0; good && at < names.len;)
        {
                const p8 address_to name = names.data + at;
                positive name_length = string_length((string_address)name);
                positive rel = length ? length + 1 + name_length : name_length;
                file_facts facts;
                p32 format;
                struct sync_entry e;

                at += name_length + 1;
                if (rel > SYNC_PATH_MOST || name_length > SYNC_NAME_MOST)
                {
                        string_copy_bounded((string_address)w->why, "a path is longer than a far side takes: ", sizeof w->why);
                        string_append_bounded((string_address)w->why, (string_address)name, sizeof w->why);
                        good = false;
                        break;
                }
                if (length)
                        w->path[length] = '/';
                memory_copy(w->path + (length ? length + 1 : 0), name, name_length);
                w->path[rel] = 0;
                if (!file_look(folder, (string_address)name, AT_SYMLINK_NOFOLLOW, address_of facts))
                        continue; // gone since it was listed
                format = facts.mode & MODE_FORMAT;
                if (format != MODE_DIRECTORY && format != MODE_FILE && format != MODE_LINK)
                        continue; // a socket, a pipe, a device: not a file to send
                if (sync_excluded(y, w->path, rel, name, name_length, format == MODE_DIRECTORY))
                        continue;
                if (format == MODE_DIRECTORY)
                {
                        bipolar below = system_open_at(folder, (string_address)name,
                                                       FILE_READ | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);

                        if (below < 0)
                        {
                                string_copy_bounded((string_address)w->why, "a folder cannot be opened: ", sizeof w->why);
                                string_append_bounded((string_address)w->why, (string_address)w->path, sizeof w->why);
                                good = false;
                                break;
                        }
                        good = sync_walk(w, below, rel, depth + 1);
                        system_close(below);
                        continue;
                }
                memory_zero(address_of e, sizeof e);
                e.kind = format == MODE_LINK ? SYNC_LINK : SYNC_FILE;
                e.mode = format == MODE_LINK ? 0 : facts.mode & 0777;
                e.size = facts.size;
                e.mtime = sync_moment(address_of facts, 0);
                e.device = sync_device(address_of facts);
                e.inode = facts.inode;
                if (e.kind == SYNC_LINK)
                {
                        p8 target[SYNC_PATH_MOST + 1];
                        bipolar got = system_read_link_at(folder, (string_address)name, (string_address)target, sizeof target);

                        if (got <= 0 || (positive)got > SYNC_PATH_MOST ||
                            !sync_target_good(w->path, rel, target, (positive)got))
                        {
                                string_copy_bounded((string_address)w->why,
                                                    "a link points outside DIR, which a sync refuses (exclude it): ",
                                                    sizeof w->why);
                                string_append_bounded((string_address)w->why, (string_address)w->path, sizeof w->why);
                                good = false;
                                break;
                        }
                        e.size = (p64)got;
                        crypto_sha256_of(target, (positive)got, e.hash);
                        if (!sync_add(address_of y->now, address_of e, w->path, rel, target, (positive)got))
                                good = false;
                        continue;
                }
                {
                        p8 key[SYNC_HASH];
                        p32 known;

                        memory_store_unaligned(p64, key, e.device);
                        memory_store_unaligned(p64, key + 8, e.inode);
                        memory_store_unaligned(p64, key + 16, e.size);
                        memory_store_unaligned(p64, key + 24, e.mtime);
                        known = w->full ? ~0u : sync_table_get(address_of y->cached, key);
                        if (known != ~0u)
                                memory_copy(e.hash, sync_at(address_of y->hashes, known)->hash, SYNC_HASH);
                        else
                        {
                                p64 size;

                                if (!sync_hash_file(y, folder, name, e.hash, address_of size))
                                {
                                        string_copy_bounded((string_address)w->why, "a file cannot be read: ", sizeof w->why);
                                        string_append_bounded((string_address)w->why, (string_address)w->path, sizeof w->why);
                                        good = false;
                                        break;
                                }
                                //      Changed while it was read: the size it has now, and a hash that will not hold.
                                e.size = size;
                                w->hashed++;
                        }
                }
                y->total += e.size;
                if (!sync_add(address_of y->now, address_of e, w->path, rel, null, 0))
                        good = false;
        }
        sync_grow_free(address_of names);
        if (length)
                w->path[length] = 0;
        return good;
}

static fn sync_say_line(struct link_sync address_to y, p64 now)
{
        p8 sent[32], total[32], seconds[32];

        (void)link_app_size(sent, y->sent);
        (void)link_app_size(total, y->total);
        (void)link_app_fixed(seconds, link_age(now, y->began) / 10000, 2);
        host_say(log, "sync: %p file%s changed, %s sent of %s, %p removed, %s s\n", (positive)y->changed,
                 y->changed == 1 ? "" : "s", (string_address)sent, (string_address)total,
                 (positive)y->removed, (string_address)seconds);
}

//      The round's message, counted as sent.
static p8 sync_say(struct link_session address_to s, p8 op, const p8 address_to body, positive length)
{
        s->app->sync->sent += LINK_APP_HEAD + length;
        return link_app_say(address_of s->app->out, op, body, length);
}

//      The cache's files, (machine, DIR, PATH)'s: under $HOME/.cache/waterlink/sync, made 0700.
static p8 sync_cache_path(struct link_session address_to s, string_address leaf, p8 address_to into, positive room)
{
        struct link_sync address_to y = s->app->sync;
        string_address home = file_environment((string_address) "HOME");
        crypto_sha256 hash;
        p8 id[SYNC_HASH];
        positive used;
        static const string_address parts[] = {"/.cache", "/.cache/waterlink", "/.cache/waterlink/sync"};

        if (!home || home[0] != '/' || string_length(home) + 80 > room)
                return false;
        crypto_sha256_open(address_of hash);
        crypto_sha256_write(address_of hash, s->peer, 32);
        crypto_sha256_write(address_of hash, y->dir, string_length((string_address)y->dir) + 1);
        crypto_sha256_write(address_of hash, y->path, string_length((string_address)y->path) + 1);
        crypto_sha256_close(address_of hash, id);
        for (positive at = 0; at < array_count(parts); at++)
        {
                string_copy_bounded((string_address)into, home, room);
                string_append_bounded((string_address)into, parts[at], room);
                (void)system_make_directory_at(AT_FDCWD, into, 0700);
        }
        used = string_length((string_address)into);
        into[used++] = '/';
        memory_into_hex(into + used, id, 16);
        used += 32;
        into[used] = 0;
        string_append_bounded((string_address)into, leaf, room);
        return true;
}

static fn sync_cache_load(struct link_session address_to s)
{
        struct link_sync address_to y = s->app->sync;
        struct sync_grow file = {0};
        p8 path[SYNC_PATH_MOST + 128];
        p8 root[SYNC_HASH], excludes[SYNC_HASH], id[16];
        p64 generation;

        sync_table_clear(address_of y->cached);
        sync_list_clear(address_of y->hashes);
        sync_list_clear(address_of y->before);
        y->generation = 0;
        if (sync_cache_path(s, ".hashes", path, sizeof path) && sync_slurp(AT_FDCWD, path, address_of file) &&
            sync_list_read(address_of file, address_of y->hashes, address_of generation, id, root, excludes))
                for (positive at = 0; at < y->hashes.count; at++)
                {
                        struct sync_entry address_to e = sync_at(address_of y->hashes, at);
                        p8 key[SYNC_HASH];

                        memory_store_unaligned(p64, key, e->device);
                        memory_store_unaligned(p64, key + 8, e->inode);
                        memory_store_unaligned(p64, key + 16, e->size);
                        memory_store_unaligned(p64, key + 24, e->mtime);
                        if (e->kind == SYNC_FILE && !sync_table_put(address_of y->cached, key, (p32)at))
                                break;
                }
        if (sync_cache_path(s, ".state", path, sizeof path) && sync_slurp(AT_FDCWD, path, address_of file) &&
            sync_list_read(address_of file, address_of y->before, address_of generation, id, root, excludes))
        {
                y->generation = generation;
                memory_copy(y->generation_id, id, 16);
        }
        else
                sync_list_clear(address_of y->before);
        sync_grow_free(address_of file);
}

static fn sync_cache_save(struct link_session address_to s, p8 state)
{
        struct link_sync address_to y = s->app->sync;
        struct sync_grow file = {0};
        p8 path[SYNC_PATH_MOST + 128];
        p8 folder[SYNC_PATH_MOST + 128];
        positive leaf;

        if (!sync_cache_path(s, state ? ".state" : ".hashes", path, sizeof path) ||
            !sync_list_write(address_of file, address_of y->now, y->generation, y->generation_id, y->root,
                             y->excludes_hash))
        {
                sync_grow_free(address_of file);
                return;
        }
        string_copy_bounded((string_address)folder, (string_address)path, sizeof folder);
        leaf = memory_after_last(folder, '/', string_length((string_address)folder));
        folder[leaf - 1] = 0;
        {
                bipolar fd = system_open_at(AT_FDCWD, folder, FILE_READ | O_DIRECTORY | O_CLOEXEC);

                if (fd >= 0)
                {
                        (void)sync_publish(fd, (string_address)path + leaf, address_of file);
                        system_close(fd);
                }
        }
        sync_grow_free(address_of file);
}

static fn sync_client_failed(struct link_session address_to s, string_address why)
{
        struct link_sync address_to y = s->app->sync;

        host_say(log_error, "sync: %s\n", why);
        sync_close(address_of y->reading);
        if (y->watch)
        {
                y->stage = SYNC_WATCHING;
                return;
        }
        s->app->done = true;
        s->app->status = 1;
}

/*      A round begun: DIR walked with the cache, its tree hash made, and OPEN
        said. The excludes are read again each round: .waterlinkignore is a
        file of DIR. */
static fn sync_client_begin(struct link_session address_to s, p64 now)
{
        struct link_sync address_to y = s->app->sync;
        struct sync_walk_state w;
        p8 open[1 + SYNC_HASH + 8 + 16 + SYNC_HASH];
        bipolar top = system_open_at(AT_FDCWD, y->dir, FILE_READ | O_DIRECTORY | O_CLOEXEC);
        p8 good;

        y->began = now;
        y->sent = y->total = 0;
        y->changed = y->removed = 0;
        y->need_count = y->asked = 0;
        y->needs.len = y->cut.len = y->wanted.len = 0;
        y->sending = y->sending_at = 0;
        y->again = false;
        if (top < 0)
        {
                sync_client_failed(s, "DIR cannot be opened");
                return;
        }
        sync_cache_load(s);
        sync_list_clear(address_of y->now);
        memory_zero(address_of w, sizeof w);
        w.y = y;
        w.full = (y->flags & SYNC_OPEN_FULL) != 0;
        good = sync_walk(address_of w, top, 0, 0) && sync_sort(address_of y->now);
        system_close(top);
        if (!good)
        {
                sync_client_failed(s, w.why[0] ? (string_address)w.why : (string_address) "DIR cannot be walked (no memory?)");
                return;
        }
        sync_root(address_of y->now, y->root);
        sync_cache_save(s, false);
        sync_table_clear(address_of y->by_hash);
        for (positive at = 0; at < y->now.count; at++)
                if (!sync_table_put(address_of y->by_hash, sync_at(address_of y->now, at)->hash, (p32)at))
                {
                        sync_client_failed(s, "no memory for DIR's manifest");
                        return;
                }
        open[0] = y->flags;
        memory_copy(open + 1, y->root, SYNC_HASH);
        memory_store_unaligned(p64, open + 33, y->before.count || y->generation ? y->generation : 0);
        memory_copy(open + 41, y->generation_id, 16);
        memory_copy(open + 57, y->excludes_hash, SYNC_HASH);
        (void)sync_say(s, 'O', open, sizeof open);
        y->stage = SYNC_OPENING;
}

//      The manifest, whole or as what differs from the one the far side confirmed, in messages of SYNC_PART.
static fn sync_client_manifest(struct link_session address_to s, p8 delta)
{
        struct link_sync address_to y = s->app->sync;
        struct sync_grow part = {0};
        positive a = 0, b = 0;
        p8 good = true;

        while (good && (a < y->now.count || (delta && b < y->before.count)))
        {
                struct sync_entry address_to e = a < y->now.count ? sync_at(address_of y->now, a) : null;
                struct sync_entry address_to o = delta && b < y->before.count ? sync_at(address_of y->before, b) : null;
                b32 order = !e ? 1 : !o ? -1
                                     : sync_compare_names(sync_name(address_of y->now, e), e->name_length,
                                                          sync_name(address_of y->before, o), o->name_length);

                if (order > 0)
                {
                        //      In the generation and not in DIR: gone.
                        p8 kind = SYNC_GONE;
                        p16 length = o->name_length;

                        good = sync_grow_put(address_of part, address_of kind, 1) &&
                               sync_grow_put(address_of part, address_of length, 2) &&
                               sync_grow_put(address_of part, sync_name(address_of y->before, o), length);
                        b++;
                }
                else
                {
                        p8 same = order == 0 && e->kind == o->kind && e->mode == o->mode && e->size == o->size &&
                                  e->mtime == o->mtime && !memory_compare(e->hash, o->hash, SYNC_HASH);

                        if (!same)
                                good = sync_entry_say(address_of part, address_of y->now, e);
                        a++;
                        b += order == 0;
                }
                if (good && part.len >= SYNC_PART)
                {
                        good = sync_say(s, 'M', part.data, part.len);
                        part.len = 0;
                }
        }
        if (good && part.len)
                good = sync_say(s, 'M', part.data, part.len);
        if (good)
                good = sync_say(s, 'm', null, 0);
        sync_grow_free(address_of part);
        if (!good)
        {
                sync_client_failed(s, "no memory for the manifest");
                return;
        }
        y->stage = SYNC_NEEDING;
}

/*      A needed file cut into its chunks, by FastCDC over the file read a
        megabyte at a time, and its CHUNKS said. False when it cannot be read
        or is not the size it was walked at. */
static p8 sync_client_cut(struct link_session address_to s, struct sync_need address_to need)
{
        struct link_sync address_to y = s->app->sync;
        p8 address_to block = y->block;
        positive room = sizeof y->block;
        struct sync_entry address_to e = sync_at(address_of y->now, need->entry);
        p8 whole[SYNC_PATH_MOST * 2 + 2];
        bipolar fd;
        positive have = 0, at = 0;
        p64 offset = 0;
        p8 ended = false;
        struct sync_grow message = {0};
        p32 count = 0;
        p8 good = true;

        string_copy_bounded((string_address)whole, (string_address)y->dir, sizeof whole);
        string_append_bounded((string_address)whole, "/", sizeof whole);
        string_append_bounded((string_address)whole, (string_address)sync_name(address_of y->now, e), sizeof whole);
        fd = system_open_at(AT_FDCWD, whole, FILE_READ | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
                return false;
        sync_gear_make();
        need->chunk = (p32)(y->cut.len / sizeof(struct sync_chunk));
        good = sync_grow_put(address_of message, e->hash, SYNC_HASH) && sync_grow_put(address_of message, address_of count, 4);
        while (good)
        {
                if (!ended && have - at < SYNC_CHUNK_MOST)
                {
                        bipolar got;

                        memory_copy(block, block + at, have - at);
                        have -= at;
                        at = 0;
                        got = system_read_retry((positive)fd, block + have, room - have);
                        if (got < 0)
                        {
                                good = false;
                                break;
                        }
                        ended = got == 0;
                        have += (positive)got;
                        if (!ended)
                                continue;
                }
                if (at == have)
                        break;
                {
                        struct sync_chunk c;
                        positive length = sync_cut(block + at, have - at);

                        crypto_sha256_of(block + at, length, c.hash);
                        c.length = (p32)length;
                        c.offset = offset;
                        good = sync_grow_put(address_of y->cut, address_of c, sizeof c) &&
                               sync_grow_put(address_of message, c.hash, SYNC_HASH) &&
                               sync_grow_put(address_of message, address_of c.length, 4) &&
                               message.len <= LINK_FS_MSG_MAX;
                        at += length;
                        offset += length;
                        count++;
                }
        }
        system_close(fd);
        need->chunks = count;
        good = good && offset == e->size && count;
        if (good)
        {
                memory_store_unaligned(p32, message.data + SYNC_HASH, count);
                good = sync_say(s, 'C', message.data, message.len);
        }
        sync_grow_free(address_of message);
        return good;
}

/*      The chunks the far side wants, packed with the push's dictionary when
        that makes them smaller, while what is said is short of the backlog.
        A chunk read again is held to the hash it was cut with: a file that
        changed under the sync fails the round, and the far side is as it was. */
static fn sync_client_data(struct link_session address_to s)
{
        struct link_sync address_to y = s->app->sync;
        struct sync_need address_to needs = (struct sync_need address_to)y->needs.data;
        p8 address_to chunk = y->received;
        p8 address_to packed = y->packed;

        while (y->sending < y->need_count && link_app_backlog(address_of s->app->out) < LINK_APP_BACKLOG)
        {
                struct sync_need address_to need = needs + y->sending;
                struct sync_chunk address_to c;
                p32 index;
                bipolar frame;
                p8 check[SYNC_HASH];

                if (!need->asked)
                        return;
                if (y->sending_at >= need->wants)
                {
                        sync_close(address_of y->reading);
                        y->sending++;
                        y->sending_at = 0;
                        continue;
                }
                if (y->reading < 0 || y->reading_need != y->sending)
                {
                        struct sync_entry address_to e = sync_at(address_of y->now, need->entry);
                        p8 whole[SYNC_PATH_MOST * 2 + 2];

                        sync_close(address_of y->reading);
                        string_copy_bounded((string_address)whole, (string_address)y->dir, sizeof whole);
                        string_append_bounded((string_address)whole, "/", sizeof whole);
                        string_append_bounded((string_address)whole, (string_address)sync_name(address_of y->now, e), sizeof whole);
                        y->reading = system_open_at(AT_FDCWD, whole, FILE_READ | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
                        y->reading_need = y->sending;
                        if (y->reading < 0)
                        {
                                sync_client_failed(s, "a file went while it was sent: sync again");
                                return;
                        }
                }
                index = ((p32 address_to)y->wanted.data)[need->wanted + y->sending_at];
                c = (struct sync_chunk address_to)y->cut.data + need->chunk + index;
                if (system_call_4(syscall(pread64), (positive)y->reading, (positive)chunk, c->length, c->offset) !=
                    (bipolar)c->length)
                {
                        sync_client_failed(s, "a file changed while it was sent: sync again");
                        return;
                }
                crypto_sha256_of(chunk, c->length, check);
                if (memory_compare(check, c->hash, SYNC_HASH))
                {
                        sync_client_failed(s, "a file changed while it was sent: sync again");
                        return;
                }
                memory_copy(packed, c->hash, SYNC_HASH);
                memory_store_unaligned(p32, packed + SYNC_HASH, c->length);
                //      A file whose first chunk does not pack is packed already or
                //      random, and the rest of it is not tried, as a push's is not
                //      (push_pack): the encoder over 192 MB of random bytes was 28%
                //      of the client, for nothing.
                frame = need->raw ? 0 : zstd_deflate_mem(chunk, c->length, packed + SYNC_HASH + 5, PUSH_FRAME_MAX);
                if (frame > 0 && (positive)frame < c->length)
                        packed[SYNC_HASH + 4] = PUSH_FORMAT_DICTIONARY;
                else
                {
                        need->raw = true;
                        packed[SYNC_HASH + 4] = PUSH_FORMAT_RAW;
                        memory_copy(packed + SYNC_HASH + 5, chunk, c->length);
                        frame = c->length;
                }
                if (!sync_say(s, 'D', packed, SYNC_HASH + 5 + (positive)frame))
                {
                        sync_client_failed(s, "no memory for the data");
                        return;
                }
                y->sending_at++;
        }
        if (y->sending >= y->need_count && y->asked >= y->need_count)
        {
                p8 commit[3 + LINK_REQUEST_MAX];

                sync_close(address_of y->reading);
                commit[0] = y->lanes;
                memory_store_unaligned(p16, commit + 1, (p16)(y->run ? y->command_length : 0));
                if (y->run)
                        memory_copy(commit + 3, y->command, y->command_length);
                (void)sync_say(s, 'K', commit, 3 + (y->run ? y->command_length : 0));
                y->stage = SYNC_COMMITTING;
        }
}

//      The far side's NEED: each content it lacks cut and offered; with a dry run, what would go said instead.
static b32 sync_client_needs(struct link_session address_to s, const p8 address_to body, positive length)
{
        struct link_sync address_to y = s->app->sync;
        struct sync_reader r = {body, length};
        p32 count, gone;
        struct sync_table asked = {0};

        if (!sync_read(address_of r, address_of count, 4) || !sync_read(address_of r, address_of y->changed, 4) ||
            !sync_read(address_of r, address_of y->removed, 4) || !sync_read(address_of r, address_of gone, 4) ||
            r.left != (positive)count * SYNC_HASH + gone)
                return -1;
        if (y->flags & SYNC_OPEN_DRY)
        {
                p64 bytes = 0;

                for (p32 at = 0; at < count; at++)
                {
                        p32 entry = sync_table_get(address_of y->by_hash, r.at + at * SYNC_HASH);

                        if (entry == ~0u)
                                return -1;
                        if (!sync_table_put(address_of asked, r.at + at * SYNC_HASH, entry))
                                break;
                }
                for (positive at = 0; at < y->now.count; at++)
                {
                        struct sync_entry address_to e = sync_at(address_of y->now, at);

                        if (sync_table_get(address_of asked, e->hash) == ~0u || e->kind != SYNC_FILE)
                                continue;
                        bytes += e->size;
                        host_say(log, "send %s\n", (string_address)sync_name(address_of y->now, e));
                }
                r.at += (positive)count * SYNC_HASH;
                while (r.left >= 2)
                {
                        p16 n = memory_load_unaligned(p16, r.at);
                        p8 path[SYNC_PATH_MOST + 1];

                        if (r.left < 2u + n || n > SYNC_PATH_MOST)
                                break;
                        memory_copy(path, r.at + 2, n);
                        path[n] = 0;
                        //      Printed to a terminal: printable bytes only.
                        for (p16 c = 0; c < n; c++)
                                if (!byte_is_printable(path[c]))
                                        path[c] = '?';
                        host_say(log, "remove %s\n", (string_address)path);
                        r.at += 2u + n;
                        r.left -= 2u + n;
                }
                {
                        p8 shown[32];

                        host_say(log, "sync --dry-run: %p file%s would change, %p sent at most (%s before packing), %p removed\n",
                                 (positive)y->changed, y->changed == 1 ? "" : "s", (positive)asked.count,
                                 link_app_size(shown, bytes), (positive)y->removed);
                }
                sync_table_free(address_of asked);
                (void)sync_say(s, 'A', null, 0);
                y->stage = SYNC_ABORTING;
                return 0;
        }
        for (p32 at = 0; at < count; at++)
        {
                struct sync_need need;
                p32 entry = sync_table_get(address_of y->by_hash, r.at + at * SYNC_HASH);

                if (entry == ~0u)
                        return -1;
                memory_zero(address_of need, sizeof need);
                need.entry = entry;
                if (!sync_grow_put(address_of y->needs, address_of need, sizeof need))
                {
                        sync_client_failed(s, "no memory for the data");
                        return 0;
                }
        }
        y->need_count = count;
        for (p32 at = 0; at < count; at++)
                if (!sync_client_cut(s, (struct sync_need address_to)y->needs.data + at))
                {
                        sync_client_failed(s, "a file changed or went while it was cut: sync again");
                        return 0;
                }
        y->stage = SYNC_DATA;
        sync_client_data(s);
        return 0;
}

//      WANT: the chunks of a needed file the far side lacks.
static b32 sync_client_wants(struct link_session address_to s, const p8 address_to body, positive length)
{
        struct link_sync address_to y = s->app->sync;
        struct sync_need address_to needs = (struct sync_need address_to)y->needs.data;
        struct sync_reader r = {body, length};
        p8 hash[SYNC_HASH];
        p32 count;
        struct sync_need address_to need = null;

        if (y->stage != SYNC_DATA || !sync_read(address_of r, hash, SYNC_HASH) ||
            !sync_read(address_of r, address_of count, 4) || r.left != (positive)count * 4)
                return -1;
        //      The answers come in the order the files were asked about.
        for (positive at = y->asked; at < y->need_count && !need; at++)
                if (!memory_compare(sync_at(address_of y->now, needs[at].entry)->hash, hash, SYNC_HASH) && !needs[at].asked)
                        need = needs + at;
        if (!need || count > need->chunks)
                return -1;
        need->wanted = (p32)(y->wanted.len / 4);
        need->wants = count;
        for (p32 at = 0; at < count; at++)
        {
                p32 index = memory_load_unaligned(p32, r.at + at * 4);

                if (index >= need->chunks || !sync_grow_put(address_of y->wanted, address_of index, 4))
                        return -1;
        }
        need->asked = true;
        y->asked++;
        sync_client_data(s);
        return 0;
}

static fn sync_watch_start(struct link_session address_to s);

//      A message to the client's sync.
static b32 sync_client_take(struct link_session address_to s, p8 op, const p8 address_to body, positive length)
{
        struct link_sync address_to y = s->app->sync;

        switch (op)
        {
        case 'o':
                if (y->stage != SYNC_OPENING || length != 1 + 8 + 16 + SYNC_HASH)
                        return -1;
                if (!body[0])
                {
                        y->generation = memory_load_unaligned(p64, body + 1);
                        memory_copy(y->generation_id, body + 9, 16);
                        sync_cache_save(s, true);
                        sync_say_line(y, link_now());
                        goto round_done;
                }
                sync_client_manifest(s, body[0] == 1 && y->before.count &&
                                                y->generation == memory_load_unaligned(p64, body + 1) &&
                                                !memory_compare(y->generation_id, body + 9, 16));
                return 0;
        case 'n':
                if (y->stage != SYNC_NEEDING)
                        return -1;
                return sync_client_needs(s, body, length);
        case 'w':
                return sync_client_wants(s, body, length);
        case 'k':
                if (y->stage != SYNC_COMMITTING || length != 80)
                        return -1;
                y->generation = memory_load_unaligned(p64, body);
                memory_copy(y->generation_id, body + 8, 16);
                if (memory_compare(body + 24, y->root, SYNC_HASH))
                {
                        sync_client_failed(s, "the far side's tree is not DIR's after the sync: sync --full");
                        return 0;
                }
                y->changed = memory_load_unaligned(p32, body + 56);
                y->removed = memory_load_unaligned(p32, body + 60);
                sync_cache_save(s, true);
                sync_say_line(y, link_now());
                if (y->run)
                {
                        y->stage = SYNC_RUNNING;
                        return 0;
                }
                goto round_done;
        case 'a':
                if (y->stage != SYNC_ABORTING || length)
                        return -1;
                s->app->done = true;
                s->app->status = 0;
                return 0;
        case 'x':
        {
                p8 why[256];
                positive keep = length < sizeof why - 1 ? length : sizeof why - 1;

                for (positive at = 0; at < keep; at++)
                        why[at] = byte_is_printable(body[at]) ? body[at] : '?';
                why[keep] = 0;
                sync_client_failed(s, (string_address)why);
                return 0;
        }
        default:
                return -1;
        }
round_done:
        if (y->run)
        {
                //      In sync already: the command is asked for on its own.
                p8 commit[3 + LINK_REQUEST_MAX];

                commit[0] = 0;
                memory_store_unaligned(p16, commit + 1, (p16)y->command_length);
                memory_copy(commit + 3, y->command, y->command_length);
                (void)sync_say(s, 'R', commit, 3 + y->command_length);
                y->stage = SYNC_RUNNING;
                return 0;
        }
        if (y->watch)
        {
                y->stage = SYNC_WATCHING;
                sync_watch_start(s);
                return 0;
        }
        s->app->done = true;
        s->app->status = 0;
        return 0;
}

static p8 sync_watch_changed(struct link_session address_to s);

//      A turn of the client's sync.
static fn sync_client_turn(struct link_session address_to s, p64 now)
{
        struct link_sync address_to y = s->app->sync;

        if (!s->answered || s->refused)
                return;
        if (y->stage == SYNC_WAITING)
                sync_client_begin(s, now);
        else if (y->stage == SYNC_DATA)
                sync_client_data(s);
        else if (y->stage == SYNC_WATCHING && sync_watch_changed(s))
                sync_client_begin(s, now);
}

static p8 link_sync_open(struct link_app address_to app)
{
        struct link_sync address_to y = link_app_map(sizeof(struct link_sync));

        if (!y)
                return false;
        y->root_fd = y->state_fd = y->lock_fd = y->stage_fd = y->pack_fd = -1;
        y->reading = y->watch_fd = y->watch_write_fd = -1;
        y->lanes = 1;
        app->sync = y;
        return true;
}

static fn link_sync_close(struct link_app address_to app)
{
        struct link_sync address_to y = app->sync;

        if (!y)
                return;
        sync_far_end(y);
        sync_watch_close(y);
        sync_close(address_of y->reading);
        sync_close(address_of y->watch_fd);
        sync_list_free(address_of y->now);
        sync_list_free(address_of y->before);
        sync_list_free(address_of y->hashes);
        sync_list_free(address_of y->old);
        sync_list_free(address_of y->next);
        sync_table_free(address_of y->cached);
        sync_table_free(address_of y->by_hash);
        sync_table_free(address_of y->have);
        sync_table_free(address_of y->chunk_at);
        sync_table_free(address_of y->need_at);
        sync_table_free(address_of y->by_path);
        sync_table_free(address_of y->old_path);
        sync_grow_free(address_of y->chunk_owner);
        sync_grow_free(address_of y->excludes);
        sync_grow_free(address_of y->needs);
        sync_grow_free(address_of y->cut);
        sync_grow_free(address_of y->wanted);
        sync_grow_free(address_of y->far_needs);
        sync_grow_free(address_of y->pack);
        link_app_unmap(y, sizeof(struct link_sync));
        app->sync = null;
}

/*      The machine's end of a sync: PATH, named by the request, judged as a
        push's target is (link_request), opened when a round begins. may is
        the asker's grants, for a command after the sync. */
static p8 link_app_start_sync(struct link_session address_to s, p8 address_to path, positive length, p32 may)
{
        struct link_app address_to app = link_app_new(s, LINK_KIND_SYNC);

        if (!app || !link_sync_open(app) || !length || length > SYNC_PATH_MOST)
                return false;
        memory_copy(app->sync->path, path, length);
        app->sync->path[length] = 0;
        app->sync->may = may;
        //      The dictionary chunks are packed with, as a push's are.
        return (p8)zstd_dictionary_load(push_dictionary, PUSH_DICTIONARY_SIZE);
}

/*      The client's: `link sync NAME DIR PATH [--exclude PATTERN]... [--watch]
        [--dry-run] [--full]`, or `link NAME --sync DIR:PATH COMMAND...` with
        --sync first. Fills the request ('Y' and PATH); a refusal is said,
        and answers false. */
static p8 link_app_client_sync(struct link_session address_to s, string_address address_to words, positive count,
                               p8 address_to request, positive address_to request_length)
{
        struct link_app address_to app = link_app_new(s, LINK_KIND_SYNC);
        struct link_sync address_to y;
        string_address dir = null, path = null;
        positive at = 0;
        static const string_address always[] = {".git/", ".DS_Store", "._*", "/.waterlink/"};

        if (!app || !link_sync_open(app))
        {
                (void)host_fail("memory", -ENOMEM);
                return false;
        }
        y = app->sync;
        if (count && string_equals(words[0], "--sync"))
        {
                //      DIR:PATH, then the command, as link NAME COMMAND takes it.
                string_address both = count > 2 ? words[1] : null;
                positive colon;

                for (colon = 0; both && both[colon] && both[colon] != ':'; colon++)
                        ;
                if (!both || !both[colon] || !colon || !both[colon + 1])
                        return host_refuse("link NAME --sync DIR:PATH COMMAND...\n"), false;
                both[colon] = 0;
                dir = both;
                path = both + colon + 1;
                for (positive word = 2; word < count; word++)
                {
                        positive length = string_length(words[word]);

                        if (y->command_length + length + 1 > LINK_REQUEST_MAX)
                                return host_refuse("the command is longer than 1024 bytes\n"), false;
                        if (y->command_length)
                                y->command[y->command_length++] = ' ';
                        memory_copy(y->command + y->command_length, words[word], length);
                        y->command_length += length;
                }
                y->run = true;
                y->flags |= SYNC_OPEN_WAIT;
                at = count;
        }
        else if (count >= 2)
        {
                dir = words[0];
                path = words[1];
                at = 2;
        }
        for (; at < count; at++)
        {
                if (string_equals(words[at], "--watch"))
                        y->watch = true;
                else if (string_equals(words[at], "--dry-run"))
                        y->flags |= SYNC_OPEN_DRY;
                else if (string_equals(words[at], "--full"))
                        y->flags |= SYNC_OPEN_FULL;
                else if (string_equals(words[at], "--exclude") && at + 1 < count)
                        at++;
                else
                        return host_refuse("link sync NAME DIR PATH [--exclude PATTERN]... [--watch] [--dry-run] [--full]\n"), false;
        }
        if (!dir || !path || !path[0] || string_length(path) > SYNC_PATH_MOST ||
            string_length(path) > LINK_REQUEST_MAX - 8 || memory_first_of(path, '\n', string_length(path)))
                return host_refuse("link sync NAME DIR PATH [--exclude PATTERN]... [--watch] [--dry-run] [--full]\n"), false;
        if ((y->flags & SYNC_OPEN_DRY) && y->watch)
                return host_refuse("--dry-run says what one sync would do; --watch keeps syncing: one or the other\n"), false;
        //      DIR as an absolute path: the cache is kept by it.
        if (dir[0] == '/')
                string_copy_bounded((string_address)y->dir, dir, sizeof y->dir);
        else
        {
#if defined(MACOS)
                extern char *getcwd(char *into, unsigned long room);

                if (!getcwd((char *)y->dir, sizeof y->dir))
                        return host_fail("the working directory", -darwin_errno()), false;
#else
                bipolar got = system_call_2(syscall(getcwd), (positive)y->dir, sizeof y->dir);

                if (got < 0)
                        return host_fail("the working directory", got), false;
#endif
                if (string_length((string_address)y->dir) + 1 + string_length(dir) > SYNC_PATH_MOST)
                        return host_refuse("%s is too long a name\n", dir), false;
                if (!(dir[0] == '.' && !dir[1]))
                {
                        string_append_bounded((string_address)y->dir, "/", sizeof y->dir);
                        string_append_bounded((string_address)y->dir, dir, sizeof y->dir);
                }
        }
        {
                positive length = string_length((string_address)y->dir);

                while (length > 1 && y->dir[length - 1] == '/')
                        y->dir[--length] = 0;
        }
        string_copy_bounded((string_address)y->path, path, sizeof y->path);
        //      The excludes: what is never sent, DIR's .waterlinkignore, then --exclude.
        for (positive n = 0; n < array_count(always); n++)
                (void)sync_exclude_add(y, always[n], string_length(always[n]));
        {
                struct sync_grow ignore = {0};
                bipolar top = system_open_at(AT_FDCWD, y->dir, FILE_READ | O_DIRECTORY | O_CLOEXEC);

                if (top < 0)
                        return host_fail((string_address)y->dir, top), false;
                if (sync_slurp(top, ".waterlinkignore", address_of ignore))
                        for (positive start = 0, n = 0; n <= ignore.len; n++)
                                if (n == ignore.len || ignore.data[n] == '\n')
                                {
                                        if (!sync_exclude_add(y, ignore.data + start, n - start))
                                        {
                                                system_close(top);
                                                sync_grow_free(address_of ignore);
                                                return host_refuse("%s/.waterlinkignore has a NUL in it\n", y->dir), false;
                                        }
                                        start = n + 1;
                                }
                system_close(top);
                sync_grow_free(address_of ignore);
        }
        for (at = 0; at + 1 < count; at++)
                if (string_equals(words[at], "--exclude") &&
                    !sync_exclude_add(y, words[at + 1], string_length(words[at + 1])))
                        return host_refuse("an exclude pattern is empty\n"), false;
        crypto_sha256_of(y->excludes.data, y->excludes.len, y->excludes_hash);
        sync_gear_make();
        if (!zstd_dictionary_load(push_dictionary, PUSH_DICTIONARY_SIZE))
                return host_fail("the dictionary", -EIO), false;
        //      Watched before the first walk, so what changes during it is a round of its own.
        if (y->watch && !sync_watch_open(y))
                return host_refuse("%s cannot be watched here\n", y->dir), false;
        request[0] = LINK_ASK_SYNC;
        memory_copy(request + 1, y->path, string_length((string_address)y->path));
        address_to request_length = 1 + string_length((string_address)y->path);
        y->stage = SYNC_WAITING;
        return true;
}

/*      `link NAME --sync DIR:PATH COMMAND`: once PATH is DIR's, COMMAND runs in
        PATH in the same session, as `link NAME COMMAND` runs one, its output,
        errors and status the session's from then on. It reads no input. The
        run grant is asked of it as of any command. */
static fn sync_far_run(struct link_session address_to s)
{
        struct link_sync address_to y = s->app->sync;
        string_address words[] = {"sh", "-c", "cd -- \"$1\" || exit 126; eval \"$2\"", "link-sync",
                                  (string_address)y->path, (string_address)y->command, null};

        if (!(link_policy_load() & WATERLINK_MAY_RUN) || !(y->may & WATERLINK_MAY_RUN))
        {
                sync_far_say_error(s, "PATH is synced, and run is not granted to this machine there", null, 0);
                return;
        }
        if (!link_start_command(s, words, 6))
        {
                sync_far_say_error(s, "PATH is synced, and the command could not be started there", null, 0);
                return;
        }
        link_stream_close(s, s->writes);
        y->stage = SYNC_RUNNING;
        link_self.state_dirty = true;
}

/*
        --watch: the session kept, and a round each time DIR changes. A change
        is coalesced over SYNC_COALESCE, so a save that is many writes is one
        round, and the far tree is current before a build asks for it.

        On a Mac the changes are FSEvents', a stream on DIR delivered on a
        dispatch queue of its own with SYNC_COALESCE as its latency; the
        callback writes a byte to a pipe the client's wait watches, and does
        nothing else, since it runs on a thread of libdispatch's. CoreServices
        is opened at the first watch (dlopen), so the link is built as it
        always was, with no framework named. On Linux they are inotify's, a
        watch on each folder a walk opens, added again each round (a folder
        already watched keeps its watch), and the coalescing is the client's
        timer.
*/
#define SYNC_COALESCE 50000ull // microseconds

#if defined(MACOS)
extern void *dlopen(const char *path, int mode);
extern void *dlsym(void *handle, const char *name);
extern void *dispatch_queue_create(const char *label, void *attributes);
extern void dispatch_release(void *object);

typedef void (*sync_fsevents_seen)(const void *stream, void *info, unsigned long count, void *paths,
                                   const unsigned int *flags, const unsigned long long *ids);

struct sync_fsevents_context {
        long version;
        void *info;
        void *retain, *release, *describe;
};

static void sync_fsevents_changed(const void *stream, void *info, unsigned long count, void *paths,
                                  const unsigned int *flags, const unsigned long long *ids)
{
        p8 byte = 1;

        (void)stream, (void)count, (void)paths, (void)flags, (void)ids;
        (void)write((int)(long)info, &byte, 1);
}

static p8 sync_watch_open(struct link_sync address_to y)
{
        void *core = dlopen("/System/Library/Frameworks/CoreServices.framework/CoreServices", 1);
        void *found = core ? dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", 1) : null;
        void *(*string_make)(void *, const char *, unsigned int) =
                found ? (void *(*)(void *, const char *, unsigned int))dlsym(found, "CFStringCreateWithCString") : null;
        void *(*array_make)(void *, const void **, long, const void *) =
                found ? (void *(*)(void *, const void **, long, const void *))dlsym(found, "CFArrayCreate") : null;
        const void *callbacks = found ? dlsym(found, "kCFTypeArrayCallBacks") : null;
        void *(*stream_make)(void *, sync_fsevents_seen, struct sync_fsevents_context *, void *, unsigned long long,
                             double, unsigned int) =
                core ? (void *(*)(void *, sync_fsevents_seen, struct sync_fsevents_context *, void *, unsigned long long,
                                  double, unsigned int))dlsym(core, "FSEventStreamCreate")
                     : null;
        void (*stream_queue)(void *, void *) = core ? (void (*)(void *, void *))dlsym(core, "FSEventStreamSetDispatchQueue") : null;
        unsigned char (*stream_start)(void *) = core ? (unsigned char (*)(void *))dlsym(core, "FSEventStreamStart") : null;
        void (*cf_release)(const void *) = found ? (void (*)(const void *))dlsym(found, "CFRelease") : null;
        void (*stream_stop)(void *) = core ? (void (*)(void *))dlsym(core, "FSEventStreamStop") : null;
        void (*stream_inval)(void *) = core ? (void (*)(void *))dlsym(core, "FSEventStreamInvalidate") : null;
        void (*stream_release)(void *) = core ? (void (*)(void *))dlsym(core, "FSEventStreamRelease") : null;
        struct sync_fsevents_context context = {0, null, null, null, null};
        int ends[2];
        void *folder, *paths, *stream, *queue;

        if (!string_make || !array_make || !callbacks || !stream_make || !stream_queue || !stream_start ||
            pipe(ends) != 0)
                return false;
        (void)fcntl(ends[0], F_SETFL, O_NONBLOCK);
        (void)fcntl(ends[1], F_SETFL, O_NONBLOCK);
        (void)fcntl(ends[0], F_SETFD, FD_CLOEXEC);
        (void)fcntl(ends[1], F_SETFD, FD_CLOEXEC);
        context.info = (void *)(long)ends[1];
        folder = string_make(null, (const char *)y->dir, 0x08000100u); // kCFStringEncodingUTF8
        paths = folder ? array_make(null, (const void **)&folder, 1, callbacks) : null;
        //      Since now, with the file events, its latency the coalescing.
        stream = paths ? stream_make(null, sync_fsevents_changed, &context, paths, ~0ull,
                                     (double)SYNC_COALESCE / 1000000.0, 0x10u)
                       : null;
        if (paths && cf_release)
                cf_release(paths);
        if (folder && cf_release)
                cf_release(folder);
        if (!stream)
        {
                (void)close(ends[0]);
                (void)close(ends[1]);
                return false;
        }
        queue = dispatch_queue_create("waterlink.sync", null);
        stream_queue(stream, queue);
        if (!stream_start(stream))
        {
                if (stream_stop)
                        stream_stop(stream);
                if (stream_inval)
                        stream_inval(stream);
                if (stream_release)
                        stream_release(stream);
                if (queue)
                        dispatch_release(queue);
                (void)close(ends[0]);
                (void)close(ends[1]);
                return false;
        }
        y->watch_fd = ends[0];
        y->watch_write_fd = ends[1];
        y->watcher = stream;
        y->watch_queue = queue;
        return true;
}

static fn sync_watch_close(struct link_sync address_to y)
{
        if (y->watcher)
        {
                void *core = dlopen("/System/Library/Frameworks/CoreServices.framework/CoreServices", 1);
                void (*stream_stop)(void *) = core ? (void (*)(void *))dlsym(core, "FSEventStreamStop") : null;
                void (*stream_inval)(void *) = core ? (void (*)(void *))dlsym(core, "FSEventStreamInvalidate") : null;
                void (*stream_release)(void *) = core ? (void (*)(void *))dlsym(core, "FSEventStreamRelease") : null;
                if (stream_stop)
                        stream_stop(y->watcher);
                if (stream_inval)
                        stream_inval(y->watcher);
                if (stream_release)
                        stream_release(y->watcher);
                y->watcher = null;
        }
        if (y->watch_queue)
        {
                dispatch_release(y->watch_queue);
                y->watch_queue = null;
        }
        sync_close(address_of y->watch_write_fd);
}
#else
#define SYNC_IN_CHANGES (0x002u | 0x004u | 0x008u | 0x040u | 0x080u | 0x100u | 0x200u) // modify attrib close_write moved create delete

static fn sync_watch_close(struct link_sync address_to y)
{
        (void)y;
}

static p8 sync_watch_open(struct link_sync address_to y)
{
        y->watch_fd = system_call_1(syscall(inotify_init1), O_NONBLOCK | O_CLOEXEC);
        return y->watch_fd >= 0;
}

//      A folder the walk opened, watched by its descriptor's name.
static fn sync_watch_folder(struct link_sync address_to y, bipolar folder)
{
        p8 path[32];
        positive used = 14;

        if (y->watch_fd < 0)
                return;
        memory_copy(path, "/proc/self/fd/", 14);
        used += positive_into(path + used, (positive)folder);
        path[used] = 0;
        (void)system_call_3(syscall(inotify_add_watch), (positive)y->watch_fd, (positive)path, SYNC_IN_CHANGES);
}
#endif

static fn sync_watch_start(struct link_session address_to s)
{
        struct link_sync address_to y = s->app->sync;

        if (y->watch_fd >= 0)
                return;
        if (!sync_watch_open(y))
        {
                sync_client_failed(s, "DIR cannot be watched here");
                s->app->done = true;
                s->app->status = 1;
        }
}

/*      Whether DIR changed and the change has settled: the pipe or the
        inotify descriptor read to its end, and SYNC_COALESCE since the first
        change of the run. */
static p8 sync_watch_changed(struct link_session address_to s)
{
        struct link_sync address_to y = s->app->sync;
        p8 drained[512];
        p64 now = link_now();

        if (y->watch_fd < 0)
                return false;
        while (!y->watch_quiet)
        {
                bipolar got = system_read_once(y->watch_fd, drained, sizeof drained);

                if (got <= 0)
                {
                        y->watch_quiet = true;
                        break;
                }
                if (!y->changed_at)
                        y->changed_at = now;
        }
#if defined(MACOS)
        //      FSEvents coalesced already.
        if (y->changed_at)
        {
                y->changed_at = 0;
                return true;
        }
        return false;
#else
        if (y->changed_at && link_age(now, y->changed_at) >= SYNC_COALESCE)
        {
                y->changed_at = 0;
                return true;
        }
        return false;
#endif
}

//      What the client's wait watches for the watch: its descriptor while it watches.
static fn link_app_watch(struct link_session address_to s, system_poll_descriptor address_to watch,
                         p8 address_to address_to quiet, positive address_to count)
{
        struct link_sync address_to y = s->app->sync;

        if (link_self.server || !y || y->watch_fd < 0)
                return;
        link_watch(watch, quiet, count, y->watch_fd, SYSTEM_POLL_READ, address_of y->watch_quiet);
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
        link_sync_close(app);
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
        b32 taken;

        (void)key;
        if (s->app->kind == LINK_KIND_BENCH)
                taken = link_bench_take(s, op, body, length);
        else if (link_self.server)
                taken = sync_far_take_message(s, op, body, length);
        else
                taken = sync_client_take(s, op, body, length);
        //      At the client, a message it does not know ends what it was doing.
        if (taken < 0 && !link_self.server && !s->app->done)
        {
                host_say(log_error, host_label "%s said something this %s does not know: both ends must run the same moonwater\n",
                         (string_address)s->name, s->app->kind == LINK_KIND_BENCH ? "bench" : "sync");
                s->app->done = true;
                s->app->status = 1;
        }
        return taken;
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
        else if (link_self.server)
                sync_far_turn(s, now);
        else
                sync_client_turn(s, now);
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
        if (app->sync)
        {
                struct link_sync address_to y = app->sync;

                //      The client: chunks to send while there is room for them.
                if (!link_self.server && y->stage == SYNC_DATA && y->sending < y->need_count &&
                    link_app_backlog(address_of app->out) < LINK_APP_BACKLOG &&
                    ((struct sync_need address_to)y->needs.data)[y->sending].asked)
                        return now;
                //      The client before its first round, or the far side asking again for a lock.
                if (!link_self.server && y->stage == SYNC_WAITING && s->answered)
                        return now;
                if (!link_self.server && y->stage == SYNC_WATCHING && y->changed_at)
                {
                        p64 settled = y->changed_at + SYNC_COALESCE;

                        if (settled <= now)
                                return now;
                        if (settled < due)
                                due = settled;
                }
                if (link_self.server && y->stage == SYNC_OPENING && now + 10000 < due)
                        due = now + 10000;
        }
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
