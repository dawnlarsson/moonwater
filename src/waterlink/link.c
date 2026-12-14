/*
        Waterlink's core, as a transform.

        Frames in, datagram bodies out, and the same in reverse. Nothing here
        opens a socket, reads a clock, takes memory or touches a key: the
        caller passes the time it already read and the buffer it already owns,
        and gets bytes back. That is not tidiness. It is what lets the same
        code be the kernel's datapath on Moonwater and a userspace socket loop
        on a machine that is not Moonwater, and it is what lets the scheduler,
        the retransmission and the replay window be tested to the end without
        a network.

        The rules this file implements are stated in waterlink.c and are not
        restated here. What is here is how they are kept.

        Time is microseconds, from whatever clock the caller keeps, as long as
        it never goes backwards. Deadlines on the wire stay milliseconds.

        Dawn Larsson - Apache-2.0 license
        github.com/dawnlarsson/moonwater
*/

#ifndef WATERLINK_LINK_INCLUDED
#define WATERLINK_LINK_INCLUDED

#include "waterlink.c"

// The largest frame that can share a datagram with nothing else.
#define WATERLINK_FRAME_MAX (WATERLINK_PAYLOAD - WATERLINK_HEADER_MOST)

/*
        Where a link starts, not where it stops. A link is made with SLOTS
        slots and HELD places in its hold-back, inside the link itself, and
        a key may run KEY_WINDOW frames past its oldest one not yet taken:
        256 frames of 1149 bytes is 294 KB, which is a round trip of 23 MB/s
        at 13 ms, and one key's 64 frames were 5.6 MB/s on that path.

        From there the link grows with the path it measures. A key's window
        is twice the frames the congestion window holds, so a stream keeps
        sending through the round trip a loss takes to repair. The slots
        are what may be queued, in flight or held by the far side, so the
        link asks for twice a key's window of them (waterlink_slots_wanted)
        and the congestion window may be no more than the slots hold. A
        receiver asks for a bigger hold-back once half of it is taken
        (waterlink_held_wanted). Nothing here takes memory: the caller
        gives each bigger array (waterlink_slots_give, waterlink_held_give),
        and the link copies what it had into it. The caller decides how
        much it will give; that is its memory, and the link only says what
        the path would use.
*/
#define WATERLINK_SLOTS 256
#define WATERLINK_HELD 128
#define WATERLINK_KEY_WINDOW 64

#define WATERLINK_NONE 0xffffffffu

/*
        Two queues, because urgency is a band and not a sort. Within a band
        post order is already the order a receiver will want, so a band is a
        list, a frame joins the end of its band's list, and supersession
        replaces a frame where it stands rather than moving it.
*/
#define WATERLINK_BAND_URGENT 0
#define WATERLINK_BAND_NORMAL 1
#define WATERLINK_BANDS 2

#define WATERLINK_SLOT_FREE 0
#define WATERLINK_SLOT_QUEUED 1 // in its band, waiting to be sent
#define WATERLINK_SLOT_FLIGHT 2 // sent, waiting for its acknowledgement
#define WATERLINK_SLOT_HELD 3   // arrived, and the far side holds it

struct waterlink_slot {
        p64 sent;   // the last transmission
        p64 serial; // the last transmission's place in the link's order
        p32 sequence;
        p32 next;  // the next slot in its band or in the flight
        p32 prior; // the one before it in the flight
        p32 chain; // the next slot on the same key, by sequence
        p16 length;
        p8 key;
        p8 flags;
        p8 state;
        p8 tries;
        p8 payload[WATERLINK_FRAME_MAX];
        p8 probed; // times asked about since the far side began to hold it
};

/*
        One key, each way. A key is a number below WATERLINK_KEYS, so these
        are tables indexed by it: no hashing, and nothing to evict.

        Sending: the next sequence, the class its first frame gave it, and
        the chain of its slots from oldest to newest -- the newest is the only
        one supersession ever asks about.

        Receiving: how far the key has been taken, the frames held back for
        it, and whether the application said "not now".
*/
struct waterlink_sending {
        p32 sequence;
        p32 first;
        p32 last;
        p16 flying;
        p8 class;   // WATERLINK_FRAME_REPLACEABLE or _DURABLE, 0 until posted
        p8 closing; // its last frame is posted
};

struct waterlink_receiving {
        p32 delivered;
        p32 first;
        p8 over;   // its last frame was taken
        p8 paused; // the application would not take the next one
};

// A frame that arrived ahead of what was taken, kept until it can be.
struct waterlink_held {
        struct waterlink_frame head;
        p32 next;
        p8 payload[WATERLINK_FRAME_MAX];
};

/*
        The replay window: the highest counter seen, and a bitmap of which of
        the WATERLINK_REPLAY_WINDOW counters below it have already arrived.
        A datagram above the top slides the window; one below it is checked
        and marked; one below the bottom is too old to judge and is refused.
*/
struct waterlink_replay {
        p64 top;
        p64 seen[WATERLINK_REPLAY_WINDOW / 64 + 1];
};

_Static_assert(WATERLINK_KEYS <= 64, "the keys owing an acknowledgement are one word");

/*
        What the path carries, as the sender measures it (waterlink_model):
        the bytes acknowledged, a round's start, the rate of each of the
        last RATE_ROUNDS rounds and the most of them, the least round trip
        and when it was seen, and where the model is in its cycle.
*/
#define WATERLINK_RATE_ROUNDS 10

struct waterlink_model {
        p64 delivered;
        p64 round_end;       // the transmission whose arrival ends the round
        p64 round_delivered; // delivered when the round began
        p64 round_start;
        p64 prior_delivered; // the same for the round before
        p64 prior_start;
        p64 rate[WATERLINK_RATE_ROUNDS];
        p64 rounds;
        p64 bandwidth; // bytes a second, the most of rate
        p64 least;     // microseconds
        p64 least_at;
        p64 full;      // the bandwidth that last grew by a quarter
        p64 phase_at;
        p64 probe_until;
        p64 kept;      // the window before the round trip was probed
        p64 round_sent; // delivered and in flight when the round began
        p64 sending;    // the rate the last round was sent at
        p64 bound;      // the most the window may be after heavy loss, 0 for none
        p64 mend;       // transmissions up to this were sent before the bound
        p8 congested;   // a loss of something sent after the last one was seen
        p64 lost;      // the link's lost when the round began
        p8 lossy;      // the round or the one before lost a frame
        p8 full_rounds;
        p8 mode;
        p8 phase;
        p8 limited;
        p8 started;
        p8 filled;
        p8 streamed;
};

struct waterlink_link {
        //      The arrays a link starts with; slot and held below say where
        //      the ones in use are.
        struct waterlink_slot slot_seed[WATERLINK_SLOTS];
        struct waterlink_held held_seed[WATERLINK_HELD];
        struct waterlink_sending sending[WATERLINK_KEYS];
        struct waterlink_receiving receiving[WATERLINK_KEYS];
        struct waterlink_replay replay;
        p64 acking; // the keys owed an acknowledgement, a bit each

        p32 head[WATERLINK_BANDS];
        p32 tail[WATERLINK_BANDS];
        p32 requeue[WATERLINK_BANDS]; // where the next lost frame goes back in
        p32 free;
        p32 free_count;
        p32 held_free;
        p32 flight_head;
        p32 flight_tail;

        /*      How much the path carries, as far as this side can tell. The
                window and what is in flight are frame bytes; an estimate of
                the round trip in microseconds, zero until the first sample. */
        p64 clock;
        p64 serial;        // transmissions so far
        p64 largest;       // the latest transmission known to have arrived
        p64 recovery;      // transmissions before this were sent pre-loss
        p64 in_flight;
        p64 window;
        p64 threshold;
        p64 smoothed;
        p64 variance;
        p64 pace;          // when the next paced datagram may leave
        p64 recent;        // the last round trip sampled
        p64 owed;          // when the oldest unacknowledged arrival came
        p32 owed_count;    // datagrams with frames since the last ack
        p8 owed_now;       // an arrival that should be answered at once
        p32 backoff;
        p32 probes;        // datagrams the probe timer lets past the window

        // What the caller may want to know without instrumenting the caller.
        p64 posted;
        p64 superseded;
        p64 refused;
        p64 delivered;
        p64 stale;
        p64 sent;
        p64 retransmitted;
        p64 lost;
        p64 timeouts;
        p64 acked;
        p64 kept;    // frames held back
        p64 spilled; // frames dropped because the hold-back was full

        p64 looked;  // when held keys are next looked over

        /*      The normal band's frames by key, and a bit for every key it
                has any of (and perhaps for some it no longer has): a walk
                past streams whose window is out stops once no other key
                is left in the band. */
        p64 banded;
        p16 queued[WATERLINK_KEYS];

        /*      What hold asks of every frame that arrives ahead, answered
                without a walk of the key's chain: where the chain ends (only
                to be read while the key holds anything), and a bit, by the low
                six bits of its sequence, for each stream frame it holds --
                the sixty four after what was taken, so no two share one. */
        p32 held_last[WATERLINK_KEYS];
        p64 held_mask[WATERLINK_KEYS];

        /*      What the transport is, as the caller last said it
                (waterlink_transport). The rto_floor is the least the timer may
                be, zero over the network; the window_ceiling is the most the
                window may be; and queued_from is the send time of the oldest datagram the
                transport may still hold. A frame sent at or after it may still
                be in that queue, so it is neither given up on nor sent again;
                ~0 when the transport holds nothing. */
        p64 rto_floor;
        p64 window_ceiling;
        p64 queued_from;

        /*      The arrays in use and how many places each has: the seeds
                until the caller gives bigger ones. held_taken is how many
                of the hold-back's places hold a frame. key_window is how
                far a key may run past its oldest frame not taken, from the
                congestion window (waterlink_key_window). */
        struct waterlink_slot address_to slot;
        struct waterlink_held address_to held;
        p32 slots;
        p32 held_count;
        p32 key_window;
        p32 held_taken;

        /*      What the pacer spreads over a smoothed round trip, at a
                quarter more: the model's rate times the round trip, four
                fifths of it (waterlink_model), or the window before the
                model has a rate. */
        p64 paced;

        /*      held_mask grown: each key's bits, held_ring of them, a stream
                frame's at its sequence's place in the ring, so a key may
                hold frames up to held_ring past what was taken and no two
                share one. held_short says a frame was dropped for want of
                room or reach since the hold-back last grew. */
        p64 address_to held_bits;
        p32 held_ring;
        p8 held_short;

        /*      When an acknowledgement last told of an arrival: the latest
                transmission known to have arrived, as waterlink_losses last
                saw it, and the time it saw it move. */
        p64 progress_largest;
        p64 progress;

        struct waterlink_model model;
};

/*
        How the path is estimated. Not part of the contract, which only says a
        sender must not put more in flight than the path carries: this is a
        model of the path (waterlink_model), its rate the most delivered in a
        round of the last ten and its round trip the least seen in ten
        seconds. The pacer sends at the rate, a quarter over it one round in
        eight and a quarter under the next, and the window is twice what the
        path holds, the rate times the round trip, so a loss that is noise
        (Wi-Fi) costs the frame sent again and not half the window. A window
        starts at ten datagrams and doubles per round trip until the rate
        stops growing by a quarter for three rounds; the queue that built is
        drained at a third of the rate. The retransmission timer is the usual
        smoothed round trip plus four deviations, doubled on each expiry.
*/
#define WATERLINK_WINDOW_FIRST (10 * WATERLINK_DATAGRAM)
#define WATERLINK_WINDOW_LEAST (2 * WATERLINK_DATAGRAM)
#define WATERLINK_WINDOW_MOST ((p64)WATERLINK_SLOTS * WATERLINK_DATAGRAM)
#define WATERLINK_REORDER 3             // transmissions after, then lost
#define WATERLINK_RTT_FIRST 100000ull   // before any sample
#define WATERLINK_GRANULE 1000ull       // the least a timer means
#define WATERLINK_RTO_MOST 2000000ull   // over the network; the modem's ceiling is its floor doubled
#define WATERLINK_QUEUE_POLL 20000ull   // the wait while a flight's datagram is still in the transport
#define WATERLINK_PERSISTENT 3          // probe expiries, then the path is gone
#define WATERLINK_HELD_MOST 60000000ull // the longest a held frame waits to be asked about

/*      Acknowledgements are owed every second datagram that carried frames,
        and never later than this: at once when a frame arrived out of
        order, was a copy, was urgent or ended its key, since each of those
        is something the sender is waiting to hear. Otherwise an
        acknowledgement rides free in whatever datagram goes the other way
        first. */
#define WATERLINK_ACK_EVERY 2
#define WATERLINK_ACK_DELAY 1000ull
/*      The pacer lets a run go at once that is 16 datagrams' time or a
        timer's granule, whichever is longer. Sixteen alone was 190 us at 100
        MB/s: a wake that came a millisecond late, as one may, found the
        credit spent and the send loop charged the lateness to the link, so a
        GSO send carried 16 of the 54 segments it could. */
#define WATERLINK_PACE_BURST 16

/*      Elapsed monotonic time, including a timestamp made after the caller's
        snapshot.  The receive loop can install keys while draining one batch;
        a later datagram in that batch must not turn the small ordering gap
        into nearly 2^64 microseconds through unsigned subtraction. */
fn waterlink_link_reset(struct waterlink_link address_to link)
{
        memory_zero(link, sizeof(address_to link));

        link->slot = link->slot_seed;
        link->held = link->held_seed;
        link->held_bits = link->held_mask;
        link->held_ring = 64;
        link->slots = WATERLINK_SLOTS;
        link->held_count = WATERLINK_HELD;
        link->key_window = WATERLINK_KEY_WINDOW;
        for (p32 at = 0; at < WATERLINK_SLOTS; at++)
                link->slot[at].next = at + 1 < WATERLINK_SLOTS
                                              ? at + 1
                                              : WATERLINK_NONE;
        for (p32 at = 0; at < WATERLINK_HELD; at++)
                link->held[at].next = at + 1 < WATERLINK_HELD
                                              ? at + 1
                                              : WATERLINK_NONE;
        for (p32 key = 0; key < WATERLINK_KEYS; key++)
        {
                link->sending[key].sequence = 1;
                link->sending[key].first = WATERLINK_NONE;
                link->sending[key].last = WATERLINK_NONE;
                link->receiving[key].first = WATERLINK_NONE;
        }
        for (p32 band = 0; band < WATERLINK_BANDS; band++)
        {
                link->head[band] = WATERLINK_NONE;
                link->tail[band] = WATERLINK_NONE;
                link->requeue[band] = WATERLINK_NONE;
        }

        link->free_count = WATERLINK_SLOTS;
        link->flight_head = WATERLINK_NONE;
        link->flight_tail = WATERLINK_NONE;
        link->window = WATERLINK_WINDOW_FIRST;
        link->paced = WATERLINK_WINDOW_FIRST;
        link->threshold = ~0ull;
        link->window_ceiling = WATERLINK_WINDOW_MOST;
        link->queued_from = ~0ull;
}

//      The most the congestion window may be: what the slots hold.
p64 waterlink_window_most(struct waterlink_link address_to link)
{
        return (p64)link->slots * WATERLINK_DATAGRAM;
}

/*      A key's window, from the congestion window: twice the datagrams it
        holds, so while a lost frame is sent again and its round trip goes
        by, the key still has a window's worth to send; never under
        KEY_WINDOW, and never past what one sequence number can say.

        It only grows. A frame that went out was inside the key's window then,
        and the key's oldest frame only moves on, so a frame sent again is
        never one the window holds back: the blocked frames of a key are the
        ones never sent, at the back of the band in the order they were
        posted, and fill takes a key's first blocked frame for the key. Were the window to shrink
        after a loss, a frame sent under the wider one and lost would wait at
        the front of the band blocked, with frames of its key it holds back
        behind it that the window lets go. The congestion window still says
        how much is in flight; this says only how far one key may spread. */
static fn waterlink_key_window(struct waterlink_link address_to link)
{
        p64 frames = 2 * (link->window / WATERLINK_DATAGRAM);

        if (frames > (1u << 30))
                frames = 1u << 30;
        if (frames > link->key_window)
                link->key_window = (p32)frames;
}

/*      The slots this link would use, as a count the caller may give, or
        zero when it has what it would use: twice a key's window, so a key
        that runs its window out still leaves the queue room, doubled from
        what it has. */
p32 waterlink_slots_wanted(struct waterlink_link address_to link)
{
        /*      Over a stream the window is the slots' most, and a key window
                from it is twice the slots: asked from that, every fill would
                ask for four times the slots until the link held all it may.
                There it is what is in flight that asks, which the stream's
                own send buffer bounds. */
        p64 want = link->model.streamed ? 2 * (link->in_flight / WATERLINK_DATAGRAM + 1)
                                        : 2 * (p64)link->key_window;
        p64 have = link->slots;

        if (want <= have || have >= (1u << 30))
                return 0;
        while (have < want && have < (1u << 30))
                have *= 2;
        return (p32)have;
}

/*      Bigger slots, given by the caller: count places at room, each what
        a struct waterlink_slot is. What the link had is copied in, the new
        places go on the free list, and the window may grow into them. The
        array it had is the caller's again once this returns, unless it was
        the seed. A count no bigger than what it has changes nothing. */
fn waterlink_slots_give(struct waterlink_link address_to link,
                        struct waterlink_slot address_to room, p32 count)
{
        if (!room || count <= link->slots)
                return;
        memory_copy(room, link->slot, (positive)link->slots * sizeof(struct waterlink_slot));
        for (p32 at = link->slots; at < count; at++)
                room[at].next = at + 1 < count ? at + 1 : link->free;
        link->free = link->slots;
        link->free_count += count - link->slots;
        link->slot = room;
        link->slots = count;
}

/*      The hold-back a receiver would use, or zero: twice what it has
        once half of it is taken, or once a frame found it full or too far
        ahead to keep. */
p32 waterlink_held_wanted(struct waterlink_link address_to link)
{
        if ((link->held_taken * 2 <= link->held_count && !link->held_short) ||
            link->held_count >= (1u << 28))
                return 0;
        return link->held_count * 2;
}

//      The ring a hold-back of count places keys its bits by.
static p32 waterlink_held_ring_for(p32 count)
{
        p32 ring = 64;

        while (ring < 2 * count)
                ring *= 2;
        return ring;
}

/*      The bytes a hold-back of count places takes: its places, then each
        key's bits. */
positive waterlink_held_room(p32 count)
{
        return (positive)count * sizeof(struct waterlink_held) +
               (positive)WATERLINK_KEYS * (waterlink_held_ring_for(count) / 64) * sizeof(p64);
}

//      The word of a key's bits a sequence's bit is in.
static p64 address_to waterlink_held_word(struct waterlink_link address_to link,
                                          p8 key, p32 sequence)
{
        return link->held_bits + (positive)key * (link->held_ring / 64) +
               ((sequence & (link->held_ring - 1)) >> 6);
}

/*      A bigger hold-back, given by the caller as the slots are, in
        waterlink_held_room(count) bytes. The places are copied, and each
        key's bits made again from its chain in the wider ring. */
fn waterlink_held_give(struct waterlink_link address_to link,
                       address_any room, p32 count)
{
        struct waterlink_held address_to held = (struct waterlink_held address_to)room;
        p64 address_to bits;

        if (!room || count <= link->held_count)
                return;
        bits = (p64 address_to)(held + count);
        memory_copy(held, link->held, (positive)link->held_count * sizeof(struct waterlink_held));
        for (p32 at = link->held_count; at < count; at++)
                held[at].next = at + 1 < count ? at + 1 : link->held_free;
        link->held_free = link->held_count;
        link->held = held;
        link->held_count = count;
        link->held_ring = waterlink_held_ring_for(count);
        link->held_bits = bits;
        link->held_short = 0;
        memory_zero(bits, (positive)WATERLINK_KEYS * (link->held_ring / 64) * sizeof(p64));
        for (p32 key = 0; key < WATERLINK_KEYS; key++)
                for (p32 at = link->receiving[key].first; at != WATERLINK_NONE; at = held[at].next)
                        if (held[at].head.flags & WATERLINK_FRAME_DURABLE)
                                address_to waterlink_held_word(link, (p8)key, held[at].head.sequence) |=
                                        1ull << (held[at].head.sequence & 63);
}

static p32 waterlink_band_of(p8 flags)
{
        return flags & WATERLINK_FRAME_URGENT ? WATERLINK_BAND_URGENT
                                              : WATERLINK_BAND_NORMAL;
}

// What a slot's frame costs the window.
static p64 waterlink_bytes(struct waterlink_slot address_to slot)
{
        return 2 + memory_vli_size(slot->sequence) +
               memory_vli_size(slot->length) + slot->length;
}

/*
        Whether a frame's flags are ones this link will carry at all: one
        class, since a frame that is both replaceable and durable has no
        answer to "may this be dropped", and no bit it does not know. The
        acknowledgement flag is the link's own and no caller may set it.
*/
static p8 waterlink_frame_sane(p8 flags)
{
        p8 replaceable = (flags & WATERLINK_FRAME_REPLACEABLE) != 0;
        p8 durable = (flags & WATERLINK_FRAME_DURABLE) != 0;

        return replaceable != durable && !(flags & ~WATERLINK_FRAME_WIRE);
}

// The flight is a list in the order things were sent.
static fn waterlink_flight_remove(struct waterlink_link address_to link,
                                  p32 at)
{
        struct waterlink_slot address_to slot = link->slot + at;

        if (slot->prior == WATERLINK_NONE)
                link->flight_head = slot->next;
        else
                link->slot[slot->prior].next = slot->next;
        if (slot->next == WATERLINK_NONE)
                link->flight_tail = slot->prior;
        else
                link->slot[slot->next].prior = slot->prior;

        link->in_flight -= waterlink_bytes(slot);
        link->sending[slot->key].flying--;
        slot->next = WATERLINK_NONE;
        slot->prior = WATERLINK_NONE;
}

/*      A frame joins or leaves the normal band. Everything a stream key
        has there past a frame its window holds back is held back as well --
        what went out and came back was inside the window and still is, and
        what follows it was posted later -- so a walk that finds a stream
        blocked need not look at another of its frames. Not a register's: a
        value replaced where it stands takes the newest sequence, and may
        stand ahead of an older frame of its key that the window lets by.

        A key's bit in banded stays set after its last frame leaves -- fill
        would otherwise pay for clearing it on every frame it takes -- and
        is cleared when a walk asks whether it can end. */
static fn waterlink_band_joined(struct waterlink_link address_to link, p32 band,
                                p8 key)
{
        if (band == WATERLINK_BAND_NORMAL)
        {
                link->queued[key]++;
                link->banded |= 1ull << key;
        }
}

static fn waterlink_band_left(struct waterlink_link address_to link, p32 band,
                              p32 at)
{
        if (band == WATERLINK_BAND_NORMAL)
                link->queued[link->slot[at].key]--;
}

//      Whether a walk that found these streams blocked is over: no other
//      key has a frame left in the normal band.
static p8 waterlink_band_done(struct waterlink_link address_to link,
                                p64 blocked)
{
        for (p64 left = link->banded & ~blocked; left; left &= left - 1)
        {
                p8 key = (p8)bits_trailing_zeros(left);

                if (link->queued[key])
                        return false;
                link->banded &= ~(1ull << key);
        }
        return true;
}

static fn waterlink_band_append(struct waterlink_link address_to link, p32 at)
{
        p32 band = waterlink_band_of(link->slot[at].flags);

        link->slot[at].state = WATERLINK_SLOT_QUEUED;
        link->slot[at].next = WATERLINK_NONE;
        if (link->tail[band] == WATERLINK_NONE)
                link->head[band] = at;
        else
                link->slot[link->tail[band]].next = at;
        link->tail[band] = at;
        waterlink_band_joined(link, band, link->slot[at].key);
}

// Unlink one slot from its band, given the slot before it or NONE.
static fn waterlink_band_unlink(struct waterlink_link address_to link,
                                p32 band, p32 at, p32 prior)
{
        p32 next = link->slot[at].next;

        if (prior == WATERLINK_NONE)
                link->head[band] = next;
        else
                link->slot[prior].next = next;
        if (link->tail[band] == at)
                link->tail[band] = prior;
        if (link->requeue[band] == at)
                link->requeue[band] = prior;
        link->slot[at].next = WATERLINK_NONE;
        waterlink_band_left(link, band, at);
}

static KEEP fn waterlink_band_remove(struct waterlink_link address_to link, p32 at) ASM_C_NAME(waterlink_band_remove);
static KEEP fn waterlink_band_remove(struct waterlink_link address_to link, p32 at)
{
        p32 band = waterlink_band_of(link->slot[at].flags);
        p32 prior = WATERLINK_NONE;

        for (p32 look = link->head[band]; look != WATERLINK_NONE;
             look = link->slot[look].next)
        {
                if (look == at)
                {
                        waterlink_band_unlink(link, band, at, prior);
                        return;
                }
                prior = look;
        }
}

// Off the band or the flight, whichever it is on.
static fn waterlink_slot_unqueue(struct waterlink_link address_to link, p32 at)
{
        if (link->slot[at].state == WATERLINK_SLOT_FLIGHT)
                waterlink_flight_remove(link, at);
        else if (link->slot[at].state == WATERLINK_SLOT_QUEUED)
                waterlink_band_remove(link, at);
}

/*
        A lost frame goes back ahead of everything posted since and behind
        every frame lost before it that has not gone out again yet: the front
        of a band is a queue of retransmissions in the order they were found.
        Putting the newest loss first instead starves the oldest -- which is
        the one the far side is holding everything else back for.

        Except the oldest itself: a key's first frame not yet taken goes in
        front of every other retransmission. The far side's hold-back is one
        pool for every key, so frames later on a key can fill it, be refused,
        time out and come back first forever, with the window full of them
        and the one frame that would empty the pool never reaching the front
        -- a bulk transfer on a clean path stalled six seconds that way.
*/
static fn waterlink_band_requeue(struct waterlink_link address_to link, p32 at)
{
        p32 band = waterlink_band_of(link->slot[at].flags);
        p32 after = link->requeue[band];

        link->slot[at].state = WATERLINK_SLOT_QUEUED;
        waterlink_band_joined(link, band, link->slot[at].key);
        if (link->sending[link->slot[at].key].first == at)
        {
                link->slot[at].next = link->head[band];
                link->head[band] = at;
                if (link->tail[band] == WATERLINK_NONE)
                        link->tail[band] = at;
                if (after == WATERLINK_NONE)
                        link->requeue[band] = at;
                return;
        }
        if (after == WATERLINK_NONE)
        {
                link->slot[at].next = link->head[band];
                link->head[band] = at;
                if (link->tail[band] == WATERLINK_NONE)
                        link->tail[band] = at;
        }
        else
        {
                link->slot[at].next = link->slot[after].next;
                link->slot[after].next = at;
                if (link->tail[band] == after)
                        link->tail[band] = at;
        }
        link->requeue[band] = at;
}

// A slot leaves its key's chain, already off the band and the flight.
static KEEP fn waterlink_slot_free(struct waterlink_link address_to link, p32 at) ASM_C_NAME(waterlink_slot_free);
static KEEP fn waterlink_slot_free(struct waterlink_link address_to link, p32 at)
{
        struct waterlink_slot address_to slot = link->slot + at;
        struct waterlink_sending address_to live = link->sending + slot->key;
        p32 prior = WATERLINK_NONE;

        for (p32 look = live->first; look != WATERLINK_NONE;
             look = link->slot[look].chain)
        {
                if (look == at)
                {
                        if (prior == WATERLINK_NONE)
                                live->first = slot->chain;
                        else
                                link->slot[prior].chain = slot->chain;
                        if (live->last == at)
                                live->last = prior;
                        break;
                }
                prior = look;
        }

        slot->state = WATERLINK_SLOT_FREE;
        slot->chain = WATERLINK_NONE;
        slot->next = link->free;
        link->free = at;
        link->free_count++;
}

/*
        Queue a frame for sending.

        A key's class is the class of its first frame, and a frame of the
        other class on it is refused: a stream key carries every frame once
        and in order, a register key only its newest value. That one rule is
        what lets a frame name no other frame. The supersession rule lives
        here: a frame on a register key whose newest frame is still in the
        same band takes that frame's slot under the next sequence -- replaced
        where it stands if queued, sent again in its place if it had already
        gone. The far side takes any value newer than the one it has.

        Returns false and counts a refusal when the frame is malformed, the
        queue is full, the key ran out of sequence numbers, or the key's last
        frame was already posted. A full queue is the caller's signal to stop
        producing, not this file's to start choosing.
*/
p8 waterlink_post(struct waterlink_link address_to link, p8 key, p8 flags,
                    address_any payload, p16 length, p64 now)
{
        struct waterlink_sending address_to live;
        p8 class = flags & (WATERLINK_FRAME_REPLACEABLE | WATERLINK_FRAME_DURABLE);
        struct waterlink_slot address_to slot;
        p8 queued;
        p32 at;

        /*      Form no pointer from an application key until its bound is
                proved.  Merely computing sending + key outside the array is
                undefined in C, even when the short-circuit below keeps it
                from being dereferenced. */
        if (key >= WATERLINK_KEYS || !waterlink_frame_sane(flags) ||
            length > WATERLINK_FRAME_MAX || (length && !payload))
        {
                link->refused++;
                return false;
        }
        live = link->sending + key;
        if ((live->class && live->class != class) || live->closing ||
            live->sequence == WATERLINK_NONE)
        {
                link->refused++;
                return false;
        }
        if (now > link->clock)
                link->clock = now;
        live->class = class;

        at = live->last;
        if (class == WATERLINK_FRAME_REPLACEABLE && at != WATERLINK_NONE &&
            waterlink_band_of(link->slot[at].flags) == waterlink_band_of(flags))
                link->superseded++;
        else
        {
                at = link->free;
                if (at == WATERLINK_NONE)
                {
                        link->refused++;
                        return false;
                }
                link->free = link->slot[at].next;
                link->free_count--;
                link->slot[at].state = WATERLINK_SLOT_FREE;
                link->slot[at].chain = WATERLINK_NONE;
                if (live->last == WATERLINK_NONE)
                        live->first = at;
                else
                        link->slot[live->last].chain = at;
                live->last = at;
                link->posted++;
        }

        slot = link->slot + at;
        queued = slot->state == WATERLINK_SLOT_QUEUED;
        if (!queued)
                waterlink_slot_unqueue(link, at);
        slot->key = key;
        slot->sequence = live->sequence++;
        slot->sent = 0;
        slot->serial = 0;
        slot->prior = WATERLINK_NONE;
        slot->tries = 0;
        slot->probed = 0;
        slot->length = length;
        slot->flags = flags;
        //      Queued before the copy, while its key and flags are in hand.
        if (!queued)
                waterlink_band_append(link, at);
        if (length)
                memory_copy(slot->payload, payload, length);
        if (flags & WATERLINK_FRAME_LAST)
                live->closing = 1;
        return true;
}

// Slots free now, which is how much a caller may read before it posts.
p32 waterlink_room(struct waterlink_link address_to link)
{
        return link->free_count;
}

/*
        The caller says what the transport is before each send: rto_floor, the
        least the probe timer may be (zero over the network); window_ceiling,
        the most the window may be; and queued_from, the send time of the oldest
        datagram the transport may still hold (~0 when it holds none). Over
        the audio modem the window is cut to what its queue holds, so the
        link never sends more datagrams than the queue has room for; over the
        network all three are what they always were.
*/
fn waterlink_transport(struct waterlink_link address_to link, p64 rto_floor,
                       p64 window_ceiling, p64 queued_from)
{
        link->rto_floor = rto_floor;
        link->window_ceiling = window_ceiling;
        link->queued_from = queued_from;
        link->model.streamed = false;
        if (link->window > window_ceiling)
                link->window = window_ceiling;
        waterlink_key_window(link);
}

/*
        Over a stream (TCP), which delivers what it took in order or breaks:
        a frame sent at or after `from`, when the stream was opened, is in
        its queue until it arrives, so none is lost or sent again (the
        caller's queued_from), and the window is the most there is, since the
        stream's own congestion control is the one that paces it. A frame
        sent before, on another path, is still the link's to resend.
*/
fn waterlink_transport_stream(struct waterlink_link address_to link, p64 from)
{
        waterlink_transport(link, 0, waterlink_window_most(link), from);
        link->window = link->window_ceiling;
        link->paced = link->window;
        link->model.streamed = true;
        waterlink_key_window(link);
}

/*
        The probe timer, from the estimate: before any sample, the first
        guess; after, the smoothed round trip, four deviations (a millisecond
        at least) and the longest the far side may hold an acknowledgement,
        doubled for each expiry since the last acknowledgement. Leave the
        acknowledgement delay out and a sender that stops -- at the end of a
        burst, or waiting on the far side -- times out on every last datagram
        the far side is still entitled to sit on: 223 expiries in a 100 MB
        stream over loopback, at 71 MB/s.

        The deviations are never less than a quarter of the round trip. On a
        path whose delay hardly varies (a 13 ms path in the VM: 30 us of
        deviation) the timer was the round trip and 2 ms, and a far side that
        took 2 ms longer to answer while it worked through a burst -- a
        window of a megabyte is a thousand datagrams to open -- had the
        oldest frame sent again and the window cut though nothing was lost:
        twelve expiries in a 64 MB pull at 13 ms, 11.7 MB/s; with the quarter,
        one, and 71.7 MB/s.

        Over the modem the timer is never less than the floor, which is what a
        datagram needs to be played behind the queue ahead of it, played itself
        and acknowledged, so an expiry is never a copy of a datagram that is
        still waiting. A ceiling of twice the floor leaves the doubling room.
*/
static p64 waterlink_timeout(struct waterlink_link address_to link)
{
        p64 spread = 4 * link->variance;
        p64 base;
        p64 most = WATERLINK_RTO_MOST;
        p32 doubling = link->backoff < 10 ? link->backoff : 10;

        if (spread < WATERLINK_GRANULE)
                spread = WATERLINK_GRANULE;
        if (spread < link->smoothed / 4)
                spread = link->smoothed / 4;
        base = link->smoothed ? link->smoothed + spread + WATERLINK_ACK_DELAY
                              : 3 * WATERLINK_RTT_FIRST;
        if (base < link->rto_floor)
                base = link->rto_floor;
        if (2 * link->rto_floor > most)
                most = 2 * link->rto_floor;
        if (base >= (most >> doubling))
                return most;
        return base << doubling;
}

/*      A loss is not taken as the path's word that it is full: the model's
        rate already says what it carries, and a frame lost to noise would
        otherwise halve the window. 0.5% loss at 13 ms held Reno to 2.7 MB/s
        in the VM. */
static fn waterlink_congested(struct waterlink_link address_to link)
{
        link->recovery = link->serial;
        link->model.congested = true;
}

#define WATERLINK_MODEL_STARTUP 0
#define WATERLINK_MODEL_DRAIN 1
#define WATERLINK_MODEL_CRUISE 2
#define WATERLINK_MODEL_PROBE 3      // the round trip: the window at its least
#define WATERLINK_GAIN_HIGH 739ull   // 2.89 in 256ths: 2 / ln 2, a doubling a round
#define WATERLINK_GAIN_DRAIN 89ull   // its inverse
#define WATERLINK_LEAST_KEPT 10000000ull
#define WATERLINK_PROBE_HOLD 200000ull
#define WATERLINK_MODEL_WINDOW (4 * WATERLINK_DATAGRAM)

/*
        Each acknowledgement that delivered something, from apply. A round
        ends when a transmission sent after it began arrives, and no sooner
        than the least round trip and a timer's granule after it began, so a
        round trip of a tenth of a millisecond is not measured by one
        acknowledgement's bytes. A rate is never more than the faster of
        this round's and the last one's sending: acknowledgements that come
        in a burst (a far side that read late, a loss mended) once read as
        536 MB/s at 13 ms in the VM, the window ran to 19 MB, and the far
        side dropped what it had no room for. Its rate is the bytes
        delivered over it, and
        over it and the round before when either lost a frame: an
        acknowledgement speaks of 64 frames past a key's oldest one not
        taken, so the frames past a loss are heard of all at once when it is
        mended, and a rate over the one round that hears of them was up to
        30 times the path's (two flows at 25 MB/s, 13 ms, 0.5% loss in the
        VM). Over two rounds always, a round sent a quarter over the rate
        and the next a quarter under came to the rate, so the model never
        saw more than it sent at and a pull held 80% of a bottleneck. A round in which the sender had
        nothing queued says only what the sender had, so it counts only when
        it is the most. The window is twice the rate times the least round
        trip and two granules of the rate more, for the acknowledgements the
        far side may hold back (ACK_DELAY) and the run the pacer lets go at
        once, and never under the ten datagrams a link starts with; until
        the rate stops growing it only grows, by what was delivered, and the
        pacer spreads no less than the window. A start measured while losses
        are mended (after the path was given up, CHECK_waterlink's shallow
        queues) read a few hundred kilobytes a second, wanted a window of
        four datagrams, paced under it, saw no growth and ended there. A round that lost more than one datagram in ten is
        congestion and not noise: the queue it was sent into was full. The
        window is then held to seven tenths of what it was and no less than
        ten datagrams, and a start ends there; a bound that grows an eighth a round with no new
        loss of that kind and goes once it is twice
        what the model wants. It is cut once for a run of losses, as the
        window was halved: a loss of something sent before the cut is the
        same congestion, and the rounds that mend it say what was lost and
        not what the path carries, so they count only when they read more,
        as a sender with nothing queued does. Without it a shallow queue (eight to a hundred
        datagrams, CHECK_waterlink's bulk paths) dropped a third of what was
        sent, and one path took 44 s where it allows 25 ms. Every ten seconds without a new least round trip the
        window falls to four datagrams for 200 ms, so a queue this side built
        drains and the round trip is seen without it; those rounds say only
        what four datagrams carry, so they count as a sender with nothing
        queued does, and the window comes back to what it was. Counted, they
        emptied the rate's ten rounds, and at a 25 MB/s bottleneck at 30 ms
        the pull took two seconds to climb back from 6 MB/s (256 MB went at
        18.3 MB/s, where it delivers 23.5 between probes).
*/
static KEEP fn waterlink_model(struct waterlink_link address_to link, p64 newly) ASM_C_NAME(waterlink_model);
static KEEP fn waterlink_model(struct waterlink_link address_to link, p64 newly)
{
        struct waterlink_model address_to model = address_of link->model;
        p64 now = link->clock;
        p64 pacing_gain = 256, window_gain = 512;
        p64 holds, target, window;

        if (model->streamed)
                return;
        model->delivered += newly;
        if (model->mode == WATERLINK_MODEL_PROBE ||
            (link->head[WATERLINK_BAND_NORMAL] == WATERLINK_NONE &&
             link->head[WATERLINK_BAND_URGENT] == WATERLINK_NONE &&
             link->in_flight < link->window))
                model->limited = true;
        if (model->mend)
        {
                if (link->flight_head != WATERLINK_NONE &&
                    link->slot[link->flight_head].serial <= model->mend)
                        model->limited = true;
                else
                        model->mend = 0;
        }
        if (link->recent && (!model->least || link->recent <= model->least))
        {
                model->least = link->recent;
                model->least_at = now;
        }

        if (link->largest >= model->round_end &&
            difference_or_zero(now, model->round_start) >= WATERLINK_GRANULE &&
            difference_or_zero(now, model->round_start) >= model->least)
        {
                p8 lossy = link->lost != model->lost;

                if (model->started && now > model->prior_start)
                {
                        p64 from = lossy || model->lossy ? model->prior_start
                                                         : model->round_start;
                        p64 rate = (model->delivered -
                                    (lossy || model->lossy ? model->prior_delivered
                                                           : model->round_delivered)) *
                                   1000000 / (now > from ? now - from : 1);
                        p64 put = model->delivered + link->in_flight;
                        p64 sending = (put > model->round_sent ? put - model->round_sent : 0) *
                                      1000000 / (now > model->round_start ? now - model->round_start : 1);
                        p64 most = sending > model->sending ? sending : model->sending;

                        model->sending = sending;
                        if (rate > most)
                                rate = most;

                        if (!model->limited || rate > model->bandwidth)
                        {
                                model->rate[model->rounds++ % WATERLINK_RATE_ROUNDS] = rate;
                                model->bandwidth = 0;
                                for (p32 at = 0; at < WATERLINK_RATE_ROUNDS; at++)
                                        if (model->rate[at] > model->bandwidth)
                                                model->bandwidth = model->rate[at];
                        }
                        if (!model->filled && !model->limited)
                        {
                                if (model->bandwidth >= model->full + model->full / 4)
                                {
                                        model->full = model->bandwidth;
                                        model->full_rounds = 0;
                                }
                                else if (++model->full_rounds >= 3)
                                {
                                        model->filled = true;
                                        model->mode = WATERLINK_MODEL_DRAIN;
                                }
                        }
                }
                if (!model->started)
                {
                        model->round_start = now;
                        model->round_delivered = model->delivered;
                }
                if (model->started)
                {
                        p64 frames = (model->delivered - model->round_delivered) /
                                             WATERLINK_DATAGRAM + 1;
                        p64 gone = link->lost - model->lost;

                        if (gone >= 2 && gone * 10 > frames && model->congested)
                        {
                                p64 from = model->bound && model->bound < link->window
                                                   ? model->bound
                                                   : link->window;

                                model->bound = from * 7 / 10;
                                if (model->bound < WATERLINK_WINDOW_FIRST)
                                        model->bound = WATERLINK_WINDOW_FIRST;
                                model->mend = link->serial;
                                if (!model->filled)
                                {
                                        model->filled = true;
                                        model->mode = WATERLINK_MODEL_DRAIN;
                                }
                        }
                        else if (model->bound)
                                model->bound += model->bound / 8 + WATERLINK_DATAGRAM;
                }
                model->congested = false;
                model->lossy = lossy;
                model->lost = link->lost;
                model->round_sent = model->delivered + link->in_flight;
                model->started = true;
                model->prior_start = model->round_start;
                model->prior_delivered = model->round_delivered;
                model->round_end = link->serial;
                model->round_delivered = model->delivered;
                model->round_start = now;
                model->limited = false;
        }

        if (!model->bandwidth)
        {
                window = link->window + newly;
                if (window > link->window_ceiling)
                        window = link->window_ceiling;
                link->window = window;
                link->paced = window;
                return;
        }

        holds = model->bandwidth * model->least / 1000000;
        if (model->mode != WATERLINK_MODEL_PROBE && model->least &&
            difference_or_zero(now, model->least_at) > WATERLINK_LEAST_KEPT)
        {
                model->mode = WATERLINK_MODEL_PROBE;
                model->probe_until = 0;
                model->least = 0;
                model->kept = link->window;
        }
        if (model->mode == WATERLINK_MODEL_STARTUP)
                pacing_gain = window_gain = WATERLINK_GAIN_HIGH;
        else if (model->mode == WATERLINK_MODEL_DRAIN)
        {
                pacing_gain = WATERLINK_GAIN_DRAIN;
                window_gain = WATERLINK_GAIN_HIGH;
                if (link->in_flight <= holds)
                {
                        model->mode = WATERLINK_MODEL_CRUISE;
                        model->phase = (p8)(2 + link->serial % 6);
                        model->phase_at = now;
                }
        }
        else if (model->mode == WATERLINK_MODEL_CRUISE)
        {
                if (difference_or_zero(now, model->phase_at) > model->least ||
                    (model->phase == 1 && link->in_flight <= holds))
                {
                        model->phase = (p8)((model->phase + 1) % 8);
                        model->phase_at = now;
                }
                pacing_gain = model->phase == 0 ? 320 : model->phase == 1 ? 192 : 256;
        }
        else
        {
                if (!model->probe_until && link->in_flight <= WATERLINK_MODEL_WINDOW)
                        model->probe_until = now + WATERLINK_PROBE_HOLD;
                if (model->probe_until && now >= model->probe_until && model->least)
                {
                        model->least_at = now;
                        link->window = model->kept;
                        model->mode = model->filled ? WATERLINK_MODEL_CRUISE
                                                    : WATERLINK_MODEL_STARTUP;
                        model->phase = 2;
                        model->phase_at = now;
                }
        }

        target = holds * window_gain / 256 +
                 model->bandwidth * (2 * WATERLINK_GRANULE) / 1000000;
        if (target < WATERLINK_WINDOW_FIRST)
                target = WATERLINK_WINDOW_FIRST;
        if (model->mode == WATERLINK_MODEL_PROBE)
                window = WATERLINK_MODEL_WINDOW;
        else if (model->filled)
                window = link->window + newly < target ? link->window + newly
                                                       : target;
        else
                window = link->window < target ? link->window + newly
                                               : link->window;
        if (model->bound && model->bound > 2 * target)
                model->bound = 0;
        if (model->bound && window > model->bound)
                window = model->bound;
        if (window > link->window_ceiling)
                window = link->window_ceiling;
        if (window < WATERLINK_WINDOW_LEAST)
                window = WATERLINK_WINDOW_LEAST;
        link->window = window;

        /*      The pacer spreads paced over the smoothed round trip at five
                fourths: the rate times the gain, times four fifths of it. */
        link->paced = model->bandwidth * pacing_gain / 256 * link->smoothed /
                      1000000 * 4 / 5;
        if (model->mode == WATERLINK_MODEL_STARTUP && link->paced < window)
                link->paced = window;
        if (!link->paced)
                link->paced = 1;
}

static fn waterlink_lose(struct waterlink_link address_to link, p32 at)
{
        waterlink_flight_remove(link, at);
        link->lost++;
        waterlink_band_requeue(link, at);
}

/*
        What is in flight and cannot have arrived: sent three transmissions
        or more before one that did, or sent before one that did and older
        than an eighth over the round trip. Lost frames go back to the front
        of their bands. One halving per round of loss, found by the
        transmission number: a loss of something sent before the last halving
        is the same congestion the halving already answered.

        When nothing sent later has arrived there is no evidence either way
        -- the last frames of a burst, or all of them -- and the probe timer
        answers that: it sends the oldest frame again, past the window, to
        make the far side say what it has. Only when it has expired three
        times with no answer is the path taken to be gone, everything in
        flight counted lost and the window brought to its least.

        An acknowledgement speaks of a key's ACK_MASK sequences after what
        was taken, so a stream frame further on than that, which a key's
        window larger than the mask sends, is neither known to have arrived
        nor known not to until its key is taken up to it. It is not counted
        lost for what arrived after it until it has waited three times the
        time threshold: a loss behind it holds the key for a round trip and a
        little more after the loss was seen, and when that is mended the key
        is taken past every such frame that arrived. One still unanswered
        then did not arrive -- a run the far side's socket or its hold-back
        had no room for -- and is sent again at once, where waiting for the
        key to be taken up to it mended a run of them sixty four frames a
        round trip (a 64 MB pull at 30 ms took 181 s in the VM). The walk
        stops at the first such frame younger than that: the flight is in
        the order it was sent, so everything after it is younger too. A loss
        behind it is what holds the key, and the frames past the mask go on
        arriving and are held, so its timer runs from the later of when it
        was sent and when an acknowledgement last told of an arrival, and
        what the timer sends again is the oldest frame in flight an
        acknowledgement can speak of.
*/
#define WATERLINK_ACK_MASK 64

static p8 waterlink_beyond(struct waterlink_link address_to link,
                           struct waterlink_slot address_to slot)
{
        p32 first = link->sending[slot->key].first;

        return (slot->flags & WATERLINK_FRAME_DURABLE) && first != WATERLINK_NONE &&
               slot->sequence - link->slot[first].sequence >= WATERLINK_ACK_MASK;
}

//      When the flight's oldest frame is due to time out.
static p64 waterlink_timer_from(struct waterlink_link address_to link)
{
        struct waterlink_slot address_to head = link->slot + link->flight_head;

        if (waterlink_beyond(link, head) && link->progress > head->sent)
                return link->progress;
        return head->sent;
}

static KEEP fn waterlink_losses(struct waterlink_link address_to link, p64 now) ASM_C_NAME(waterlink_losses);
static KEEP fn waterlink_losses(struct waterlink_link address_to link, p64 now)
{
        p64 trip = link->smoothed > link->recent ? link->smoothed
                                                 : link->recent;
        p64 threshold = trip + trip / 8;
        p32 at = link->flight_head;

        if (threshold < WATERLINK_GRANULE)
                threshold = WATERLINK_GRANULE;
        if (threshold < link->rto_floor)
                threshold = link->rto_floor;
        if (link->largest != link->progress_largest)
        {
                link->progress_largest = link->largest;
                link->progress = now;
        }
        waterlink_key_window(link);

        while (at != WATERLINK_NONE)
        {
                struct waterlink_slot address_to slot = link->slot + at;
                p32 next = slot->next;

                if (slot->serial >= link->largest ||
                    (waterlink_beyond(link, slot) &&
                     difference_or_zero(now, slot->sent) < 3 * threshold))
                        break;
                /*      The flight is in the order it was sent, and the
                        transport's queue is too: this frame and every one
                        after it may still be waiting there, so none is lost
                        or sent again yet. */
                if (slot->sent >= link->queued_from)
                        break;
                if (slot->serial + WATERLINK_REORDER <= link->largest ||
                    difference_or_zero(now, slot->sent) >= threshold)
                {
                        if (slot->serial > link->recovery)
                                waterlink_congested(link);
                        waterlink_lose(link, at);
                }
                at = next;
        }

        at = link->flight_head;
        if (at == WATERLINK_NONE ||
            difference_or_zero(now, waterlink_timer_from(link)) < waterlink_timeout(link))
                return;
        //      Still in the transport's queue: its timer waits for the queue.
        if (link->slot[at].sent >= link->queued_from)
                return;

        link->timeouts++;
        if (link->backoff < 16)
                link->backoff++;

        if (link->backoff >= WATERLINK_PERSISTENT)
        {
                p32 first = link->sending[link->slot[at].key].first;

                while (link->flight_head != WATERLINK_NONE)
                        waterlink_lose(link, link->flight_head);
                /*      The probes carry the band's front, and what was in
                        flight is there now: frames past the mask, which the
                        far side holds without a word, while the frame it
                        waits for may never have left. It goes first, as it
                        does below; in CHECK_waterlink a bulk path probed past
                        it every two seconds for 30 s. */
                if (first != WATERLINK_NONE &&
                    link->slot[first].state == WATERLINK_SLOT_QUEUED)
                {
                        waterlink_band_remove(link, first);
                        waterlink_band_requeue(link, first);
                }
                link->threshold = link->window / 2 > WATERLINK_WINDOW_LEAST
                                          ? link->window / 2
                                          : WATERLINK_WINDOW_LEAST;
                link->window = WATERLINK_WINDOW_LEAST;
                link->paced = WATERLINK_WINDOW_LEAST;
                link->recovery = link->serial;
                //      What the model knew is of a path that is gone: it
                //      starts over, as a new link does, where its rate
                //      fell through ten rounds of nothing delivered to a
                //      few kilobytes a second and grew a quarter each eight
                //      rounds from there.
                memory_zero(address_of link->model, sizeof link->model);
        }
        else
        {
                p32 asked = at;
                p32 first = link->sending[link->slot[at].key].first;

                while (asked != WATERLINK_NONE && waterlink_beyond(link, link->slot + asked))
                        asked = link->slot[asked].next;
                /*      Everything in flight past the mask, and what holds the
                        key, its first frame, waiting in the band behind the
                        frames lost before it: those fill the window and go
                        out again only to be held, and the first never would.
                        It goes to the front for the probes to carry (a pull
                        into a socket of 208 KiB stood still at 9.5 of 64 MB,
                        the timer doubled to two seconds, sending past the
                        mask each time). */
                if (asked == WATERLINK_NONE && first != WATERLINK_NONE &&
                    link->slot[first].state == WATERLINK_SLOT_QUEUED)
                {
                        waterlink_band_remove(link, first);
                        waterlink_band_requeue(link, first);
                }
                else
                        waterlink_lose(link, asked != WATERLINK_NONE ? asked : at);
        }

        link->probes = 2;
}

/*
        A key may run no more than its window ahead of its oldest frame the
        far side has not taken -- counting what it holds as well as what is
        on the path, since held frames are what fill its pool, and what an
        application that is not reading keeps held is how it slows the
        sender: the acknowledgement is the credit.
*/
static p8 waterlink_key_blocked(struct waterlink_link address_to link,
                                  struct waterlink_slot address_to slot)
{
        p32 first = link->sending[slot->key].first;

        return first != WATERLINK_NONE &&
               slot->sequence - link->slot[first].sequence >=
                       link->key_window;
}

/*
        The acknowledgement a receiver owes, as one frame per key: how far
        the key has been taken, and which of the sixty four sequences after
        that it holds. The first frees everything up to it at the sender. The
        second tells the sender those frames arrived and are only waiting --
        out of order, or for an application that said "not now" -- so they
        leave the flight and are not sent again, and what is left in flight
        on that key is what really went missing.
*/

static fn waterlink_ack_owe(struct waterlink_link address_to link, p8 key)
{
        if (!link->acking)
                link->owed = link->clock;
        link->acking |= 1ull << key;
}

static p8 waterlink_ack_due(struct waterlink_link address_to link, p64 now)
{
        return link->acking &&
               (link->owed_now || link->owed_count >= WATERLINK_ACK_EVERY ||
                difference_or_zero(now, link->owed) >= WATERLINK_ACK_DELAY);
}

/*
        Fill one datagram body: as many whole frames as the path allows and
        the body fits, then what acknowledgements are owed.

        Sets alone when the body holds an urgent frame. An urgent frame cannot
        wait in a segment run for the forty frames behind it -- a run is built
        by waiting, and waiting is the thing this link exists to refuse -- so
        the caller sends that datagram by itself and pays the unbatched price
        on purpose. For the same reason an urgent frame is not held for the
        window or the pacer: it is a few bytes, and the person typing it is
        the one who notices. Frames already queued still ride along behind
        it when the path allows; they were not going to leave sooner.

        Acknowledgements are not held by the window either: they are what
        opens it. Room is kept for a few, so a full run of frames still
        carries them.

        Returns the bytes written, or zero when there is nothing to send now.

        In each machine's registers: a slot's fields are read once, at the
        widths post wrote them, before anything is written, so no read waits
        on a store; a frame's size is spelled once and is what the window is
        charged; a frame's head is built in a register and stored whole; and
        a call that has no frame to send touches only the acknowledgements.
        Nothing is written past the bytes returned.
*/
positive waterlink_fill(struct waterlink_link address_to link,
                        address_any out, p64 now, p8 address_to alone);

_Static_assert(sizeof(struct waterlink_slot) == 1200 &&
                       offset_of(struct waterlink_slot, serial) == 8 &&
                       offset_of(struct waterlink_slot, sequence) == 16 &&
                       offset_of(struct waterlink_slot, next) == 20 &&
                       offset_of(struct waterlink_slot, prior) == 24 &&
                       offset_of(struct waterlink_slot, length) == 32 &&
                       offset_of(struct waterlink_slot, key) == 34 &&
                       offset_of(struct waterlink_slot, flags) == 35 &&
                       offset_of(struct waterlink_slot, state) == 36 &&
                       offset_of(struct waterlink_slot, tries) == 37 &&
                       offset_of(struct waterlink_slot, payload) == 38 &&
                       offset_of(struct waterlink_slot, probed) == 1197,
               "fill reads a slot at these places");
_Static_assert(sizeof(struct waterlink_held) == 1172 &&
                       offset_of(struct waterlink_held, next) == 8 &&
                       sizeof(struct waterlink_sending) == 16 &&
                       offset_of(struct waterlink_sending, first) == 4 &&
                       offset_of(struct waterlink_sending, flying) == 12 &&
                       sizeof(struct waterlink_receiving) == 12 &&
                       offset_of(struct waterlink_receiving, first) == 4,
               "fill reads the key tables at these places");
_Static_assert(offset_of(struct waterlink_link, held_seed) == 0x4b000 &&
                       offset_of(struct waterlink_link, window_ceiling) == 0x706b0 &&
                       offset_of(struct waterlink_link, slot) == 0x706c0 &&
                       offset_of(struct waterlink_link, held) == 0x706c8 &&
                       offset_of(struct waterlink_link, key_window) == 0x706d8 &&
                       offset_of(struct waterlink_link, paced) == 0x706e0 &&
                       offset_of(struct waterlink_link, sending) == 0x6fa00 &&
                       offset_of(struct waterlink_link, receiving) == 0x6fe00 &&
                       offset_of(struct waterlink_link, acking) == 0x70210 &&
                       offset_of(struct waterlink_link, head) == 0x70218 &&
                       offset_of(struct waterlink_link, tail) == 0x70220 &&
                       offset_of(struct waterlink_link, requeue) == 0x70228 &&
                       offset_of(struct waterlink_link, flight_head) == 0x7023c &&
                       offset_of(struct waterlink_link, flight_tail) == 0x70240 &&
                       offset_of(struct waterlink_link, clock) == 0x70248 &&
                       offset_of(struct waterlink_link, serial) == 0x70250 &&
                       offset_of(struct waterlink_link, in_flight) == 0x70268 &&
                       offset_of(struct waterlink_link, window) == 0x70270 &&
                       offset_of(struct waterlink_link, smoothed) == 0x70280 &&
                       offset_of(struct waterlink_link, pace) == 0x70290 &&
                       offset_of(struct waterlink_link, owed) == 0x702a0 &&
                       offset_of(struct waterlink_link, owed_count) == 0x702a8 &&
                       offset_of(struct waterlink_link, owed_now) == 0x702ac &&
                       offset_of(struct waterlink_link, probes) == 0x702b4 &&
                       offset_of(struct waterlink_link, sent) == 0x702e0 &&
                       offset_of(struct waterlink_link, retransmitted) == 0x702e8 &&
                       offset_of(struct waterlink_link, banded) == 0x70320 &&
                       offset_of(struct waterlink_link, queued) == 0x70328,
               "fill reads the link at these places");
_Static_assert(WATERLINK_PAYLOAD == 1168 && WATERLINK_ACK_MOST == 17 &&
                       WATERLINK_FRAME_MAX < 16384 && WATERLINK_BANDS == 2 &&
                       WATERLINK_ACK_MASK == 64 &&
                       WATERLINK_ACK_EVERY == 2 && WATERLINK_ACK_DELAY == 1000 &&
                       WATERLINK_DATAGRAM * 4 == 4800 &&
                       WATERLINK_PACE_BURST == 16 && WATERLINK_GRANULE == 1000 &&
                       WATERLINK_SLOT_FLIGHT == 2,
               "fill's bounds are these");

#define WATERLINK_LINK_FILL_ASM_IMPLEMENTATION
#include "link.asm.c"

/*
        A key whose frames the far side holds, with none of its own in
        flight, has no timer to ask again: the acknowledgement that frees
        them -- sent when the far side took them, or when its reader came
        back -- may be the one the network lost, and then the key waits for
        ever, with everything queued behind it on its window. So its oldest
        held frame goes back to its band once the probe timer, doubled for
        each time it was asked about already and at most a minute, runs out,
        and the far side answers the copy with what it has taken: a reader
        that is only slow costs a copy now and then, as TCP's persist timer
        does. Doubled per question and not per transmission: a frame sent
        eight times on a lossy path before it was held would otherwise wait
        the whole minute for its first.
        Looking over the keys is sixty four steps, so it is done when one of
        them is due, and at least every RTO_MOST while any slot is taken,
        never on every wake. Answers when to look next.
*/
static p64 waterlink_held_probes(struct waterlink_link address_to link,
                                 p64 now)
{
        p64 due = now + WATERLINK_RTO_MOST;

        if (link->free_count == link->slots)
                return ~0ull;
        if (now < link->looked)
                return link->looked;
        for (p32 key = 0; key < WATERLINK_KEYS; key++)
        {
                p32 at = link->sending[key].first;
                struct waterlink_slot address_to slot;
                p64 wait;

                if (at == WATERLINK_NONE || link->sending[key].flying ||
                    link->slot[at].state != WATERLINK_SLOT_HELD)
                        continue;
                slot = link->slot + at;
                wait = waterlink_timeout(link)
                       << (slot->probed < 15 ? slot->probed : 15);
                if (wait > WATERLINK_HELD_MOST)
                        wait = WATERLINK_HELD_MOST;
                if (difference_or_zero(now, slot->sent) >= wait)
                {
                        slot->probed += slot->probed < 255;
                        waterlink_band_requeue(link, at);
                        due = now;
                }
                else if (slot->sent + wait < due)
                        due = slot->sent + wait;
        }
        link->looked = due;
        return due;
}

/*
        Whether the normal band has a frame its key's window lets go. The
        walk ends at the first, or when every key left in the band is a
        stream it found blocked.
*/
static p8 waterlink_sendable(struct waterlink_link address_to link)
{
        p64 blocked = 0;

        for (p32 at = link->head[WATERLINK_BAND_NORMAL]; at != WATERLINK_NONE;
             at = link->slot[at].next)
        {
                if (!waterlink_key_blocked(link, link->slot + at))
                        return true;
                if (!(link->slot[at].flags & WATERLINK_FRAME_DURABLE))
                        continue;
                blocked |= 1ull << link->slot[at].key;
                if (waterlink_band_done(link, blocked))
                        break;
        }
        return false;
}

/*
        When the caller should next call fill if nothing arrives first: now,
        when acknowledgements are owed or something may be sent; when the
        pacer next lets a datagram go; when the oldest frame in flight would
        time out, or a held one is due to be asked about. ~0 when there is
        nothing to wait for.
*/
p64 waterlink_wake(struct waterlink_link address_to link, p64 now)
{
        p64 wake = waterlink_held_probes(link, now);

        if (wake <= now || waterlink_ack_due(link, now) ||
            link->head[WATERLINK_BAND_URGENT] != WATERLINK_NONE)
                return now;

        if (link->acking && link->owed + WATERLINK_ACK_DELAY < wake)
                wake = link->owed + WATERLINK_ACK_DELAY;

        //      A frame waiting on its key's window is waiting for an
        //      acknowledgement or the timer, and both of those wake the
        //      caller already; answering now for it would spin.
        if ((link->probes || link->in_flight < link->window) &&
            waterlink_sendable(link))
        {
                if (link->probes || !link->smoothed || link->pace <= now)
                        return now;
                if (link->pace < wake)
                        wake = link->pace;
        }

        if (link->flight_head != WATERLINK_NONE)
        {
                struct waterlink_slot address_to head =
                        link->slot + link->flight_head;
                p64 due = waterlink_timer_from(link) + waterlink_timeout(link);

                //      Expired while still queued: the queue moves on its own,
                //      so look again soon, not now, or the caller spins.
                if (due <= now && head->sent >= link->queued_from)
                        due = now + WATERLINK_QUEUE_POLL;
                if (due < wake)
                        wake = due;
        }
        return wake;
}

/*
        Every frame taken by the far side's application and nothing owed: the
        link can close. Not only nothing queued or in flight -- a frame the
        far side holds for a reader that is behind is not delivered yet, and
        closing then would drop it there.
*/
p8 waterlink_idle(struct waterlink_link address_to link)
{
        return link->free_count == link->slots && !link->acking;
}

/*
        Hold a frame for its key: in the key's chain by sequence, once. This
        is where a peer's frames that are of no use to anyone land, so none
        costs a walk of the chain it can avoid: a stream frame more than a
        window past what was taken is one no honest sender makes, and a copy
        of one held is a bit; a register frame no newer than one held is
        never handed on, since only the newest is; and what goes at the end
        of the chain, which is most of what arrives, is not looked for. With
        the pool full it is dropped unheld, and the sender, which never heard
        of it arriving, sends it again.

        The bit is in the key's ring (held_bits), which is as wide as a key
        may hold ahead, so no two frames held share one. A frame too far
        ahead, or one the pool has no place for, says the hold-back is
        short, and the caller grows it (waterlink_held_wanted).
*/
static KEEP fn waterlink_hold(struct waterlink_link address_to link,
                              struct waterlink_receiving address_to live,
                              struct waterlink_frame address_to head,
                              p8 address_to payload) ASM_C_NAME(waterlink_hold);
static KEEP fn waterlink_hold(struct waterlink_link address_to link,
                              struct waterlink_receiving address_to live,
                              struct waterlink_frame address_to head,
                              p8 address_to payload)
{
        p8 key = head->key;
        p64 bit = 1ull << (head->sequence & 63);
        p8 durable = (head->flags & WATERLINK_FRAME_DURABLE) != 0;
        p64 address_to word = waterlink_held_word(link, key, head->sequence);
        p32 prior = WATERLINK_NONE;
        p32 look = live->first;
        p32 at;

        if (durable)
        {
                if (head->sequence - live->delivered > link->held_ring)
                {
                        link->spilled++;
                        link->held_short = 1;
                        return;
                }
                if (address_to word & bit)
                        return;
        }
        else if (look != WATERLINK_NONE &&
                 head->sequence <= link->held[link->held_last[key]].head.sequence)
        {
                link->stale++;
                return;
        }

        at = link->held_free;
        if (at == WATERLINK_NONE)
        {
                link->spilled++;
                link->held_short = 1;
                return;
        }
        if (look != WATERLINK_NONE &&
            head->sequence > link->held[link->held_last[key]].head.sequence)
        {
                prior = link->held_last[key];
                look = WATERLINK_NONE;
        }
        while (look != WATERLINK_NONE &&
               link->held[look].head.sequence < head->sequence)
        {
                prior = look;
                look = link->held[look].next;
        }
        if (look != WATERLINK_NONE &&
            link->held[look].head.sequence == head->sequence)
                return;

        link->held_free = link->held[at].next;
        link->held[at].head = address_to head;
        if (head->length)
                memory_copy(link->held[at].payload, payload, head->length);
        link->held[at].next = look;
        if (prior == WATERLINK_NONE)
                live->first = at;
        else
                link->held[prior].next = at;
        if (look == WATERLINK_NONE)
                link->held_last[key] = at;
        if (durable)
                address_to word |= bit;
        link->held_taken++;
        link->kept++;
}

typedef p8 (address_to waterlink_sink)(address_any context,
                                         struct waterlink_frame address_to head,
                                         p8 address_to payload);

// Hand one frame to the application; false when it would not take it.
static p8 waterlink_hand(struct waterlink_link address_to link,
                           struct waterlink_receiving address_to live,
                           struct waterlink_frame address_to head,
                           p8 address_to payload, waterlink_sink sink,
                           address_any context)
{
        if (sink && !sink(context, head, payload))
                return false;
        live->delivered = head->sequence;
        link->delivered++;
        if (head->flags & WATERLINK_FRAME_LAST)
                live->over = 1;
        return true;
}

static fn waterlink_held_drop(struct waterlink_link address_to link,
                              struct waterlink_receiving address_to live)
{
        p32 at = live->first;
        struct waterlink_frame address_to head = address_of link->held[at].head;

        if (head->flags & WATERLINK_FRAME_DURABLE)
                address_to waterlink_held_word(link, head->key, head->sequence) &=
                        ~(1ull << (head->sequence & 63));
        live->first = link->held[at].next;
        link->held[at].next = link->held_free;
        link->held_free = at;
        link->held_taken--;
}

/*
        What a key holds, handed on while it can be: a stream's frames while
        each is the next, a register's newest value only. When the
        application will not take one the key pauses there, held, until
        waterlink_resume. An ended key keeps nothing.
*/
static KEEP fn waterlink_release(struct waterlink_link address_to link, p8 key,
                                 waterlink_sink sink, address_any context) ASM_C_NAME(waterlink_release);
static KEEP fn waterlink_release(struct waterlink_link address_to link, p8 key,
                                 waterlink_sink sink, address_any context)
{
        struct waterlink_receiving address_to live = link->receiving + key;

        while (live->first != WATERLINK_NONE && !live->over)
        {
                struct waterlink_held address_to held = link->held + live->first;
                p8 newer = held->next != WATERLINK_NONE;

                if (held->head.sequence <= live->delivered ||
                    ((held->head.flags & WATERLINK_FRAME_REPLACEABLE) && newer))
                {
                        link->stale++;
                        waterlink_held_drop(link, live);
                        continue;
                }
                if ((held->head.flags & WATERLINK_FRAME_DURABLE) &&
                    held->head.sequence != live->delivered + 1)
                        break;
                if (!waterlink_hand(link, live, address_of held->head,
                                    held->payload, sink, context))
                {
                        live->paused = 1;
                        return;
                }
                waterlink_held_drop(link, live);
        }
        live->paused = 0;
        while (live->over && live->first != WATERLINK_NONE)
                waterlink_held_drop(link, live);
}

/*
        The application will take a paused key's frames again: what it holds
        goes on now, and the sender hears at once, since what it hears is
        what lets it send more.
*/
fn waterlink_resume(struct waterlink_link address_to link, p8 key,
                    waterlink_sink sink, address_any context)
{
        /*      Keys also arrive from the application side of the link.  The
                wire judge confines its byte before it reaches this API, but
                a confused or compromised service must not turn an invalid
                channel number into an out-of-bounds receiving-table access. */
        if (key >= WATERLINK_KEYS)
                return;

        p32 before = link->receiving[key].delivered;

        waterlink_release(link, key, sink, context);
        if (link->receiving[key].delivered != before)
        {
                waterlink_ack_owe(link, key);
                link->owed_now = 1;
        }
}

p8 waterlink_paused(struct waterlink_link address_to link, p8 key)
{
        return key < WATERLINK_KEYS && link->receiving[key].paused;
}

/*
        What a judged body holds, one part to each frame or acknowledgement
        in the order they came: its flags and key, a frame's sequence or
        what an acknowledgement says was delivered, a frame's length or an
        acknowledgement's mask, and where a frame's payload starts. The
        smallest part is four bytes, so a body holds at most a quarter of
        its bytes of them.
*/
struct waterlink_part
{
        p8 flags;
        p8 key;
        p16 at;
        p32 number;
        p64 more;
};

#define WATERLINK_PARTS (WATERLINK_PAYLOAD / 4)

/*
        Judge an authenticated body whole, and say what it holds: the number
        of parts written, or -1 when the link would not take it.

        A tag proves who sent the bytes, not that they are a body, and a body
        is taken whole or not at all -- a request followed by a malformed
        frame must not reach the application while the datagram as a whole
        is refused. So every frame and acknowledgement is read and checked
        here, and nothing but zeros may follow the last: a zero flags byte is
        where the frames stop, and the padding is inside the tag, so this is
        the sender's statement and not a guess. A key is acknowledged once a
        body, as fill writes it: each acknowledgement walks its key's slots,
        and a body of one key's, over and over, was a peer buying the
        listener's time at hundreds of times what it spent. What is read is
        kept, so the body is read once and applied from the parts.

        One pass, in each machine's registers: a part is two stores, a number
        of one byte never leaves the line, and the zeros after the last part
        are lib.c's memory_span_byte.
*/
bipolar waterlink_judge(address_any body, positive length,
                        struct waterlink_part address_to parts);

_Static_assert(sizeof(struct waterlink_part) == 16 &&
                       offset_of(struct waterlink_part, at) == 2 &&
                       offset_of(struct waterlink_part, number) == 4 &&
                       offset_of(struct waterlink_part, more) == 8,
               "the judge writes a part as two words");
_Static_assert(WATERLINK_PAYLOAD == 1168 && WATERLINK_FRAME_MAX == 1159 &&
                       WATERLINK_KEYS == 64 && WATERLINK_FRAME_ACK == 8 &&
                       WATERLINK_FRAME_WIRE == 0x17 &&
                       WATERLINK_NONE == 0xffffffffu,
               "the judge's bounds are these");

#define WATERLINK_LINK_JUDGE_ASM_IMPLEMENTATION
#include "link.asm.c"

/*
        Apply a judged body: acknowledgements to the sending half, frames to
        the application.

        A stream frame is taken when it is the next on its key and held when
        it is ahead; a register frame is taken when it is newer than what the
        key has. A frame at or behind what the key has taken was already
        taken, or is an older value, and is dropped -- what makes a copy the
        sender sent again arrive only once. Every frame that arrives, new or
        not, is owed an acknowledgement, because a copy arriving is the
        sender saying it never heard the first one was acknowledged.

        Every part comes from waterlink_judge, which has checked each bound
        against what the body says it is; nothing here reads the body but a
        frame's payload where the judge found it.

        An acknowledgement is taken at the sender here: everything on the
        key up to what was taken is done and freed, and a frame the mask
        says is held has arrived and is waiting, which moves the latest
        known arrival forward without freeing anything -- the far side still
        has to take it, and the slot stays until it does. What a body's
        acknowledgements add up to is applied once, after its last part: the
        latest arrival and a round trip from it, the window grown by what was
        newly delivered, and the losses that makes visible.

        In each machine's registers: a part is read once, a frame taken in
        order with nothing held behind it touches no function, and nothing
        of the link is kept in a register across a call, since the sink may
        post into it. The held pool, a key's release once it holds
        something, a slot freed from the middle of its key's chain and a
        queued slot's unlinking are the C beside this.
*/
fn waterlink_apply(struct waterlink_link address_to link, address_any body,
                   struct waterlink_part address_to parts, positive count,
                   p64 now, waterlink_sink sink, address_any context);

_Static_assert(offset_of(struct waterlink_slot, chain) == 28 &&
                       offset_of(struct waterlink_receiving, over) == 8 &&
                       offset_of(struct waterlink_receiving, paused) == 9 &&
                       offset_of(struct waterlink_sending, last) == 8 &&
                       sizeof(struct waterlink_frame) == 8 &&
                       offset_of(struct waterlink_frame, length) == 4 &&
                       offset_of(struct waterlink_frame, key) == 6 &&
                       offset_of(struct waterlink_frame, flags) == 7,
               "apply reads these at these places");
_Static_assert(offset_of(struct waterlink_link, free) == 0x70230 &&
                       offset_of(struct waterlink_link, free_count) == 0x70234 &&
                       offset_of(struct waterlink_link, largest) == 0x70258 &&
                       offset_of(struct waterlink_link, recovery) == 0x70260 &&
                       offset_of(struct waterlink_link, threshold) == 0x70278 &&
                       offset_of(struct waterlink_link, variance) == 0x70288 &&
                       offset_of(struct waterlink_link, recent) == 0x70298 &&
                       offset_of(struct waterlink_link, backoff) == 0x702b0 &&
                       offset_of(struct waterlink_link, delivered) == 0x702d0 &&
                       offset_of(struct waterlink_link, stale) == 0x702d8 &&
                       offset_of(struct waterlink_link, acked) == 0x70300 &&
                       WATERLINK_SLOT_QUEUED == 1 && WATERLINK_SLOT_HELD == 3 &&
                       WATERLINK_SLOT_FREE == 0 && WATERLINK_FRAME_LAST == 4 &&
                       WATERLINK_FRAME_URGENT == 0x10,
               "apply's link is laid out so");

#define WATERLINK_LINK_APPLY_ASM_IMPLEMENTATION
#include "link.asm.c"

// A body judged and then applied: what every caller without a judge wants.
p8 waterlink_deliver(struct waterlink_link address_to link,
                          address_any body, positive length, p64 now,
                          waterlink_sink sink, address_any context)
{
        struct waterlink_part parts[WATERLINK_PARTS];
        bipolar count = waterlink_judge(body, length, parts);

        if (count < 0)
                return false;
        waterlink_apply(link, body, parts, (positive)count, now, sink, context);
        return true;
}

/*
        Whether a datagram's counter is one this session has not seen.

        Accepting marks it, so this is asked once per datagram and only after
        the tag has verified -- a counter taken from an unauthenticated header
        would let anyone at all slide the window forward and lock the session
        out of its own traffic.

        RFC 6479's window: a ring of 64-bit blocks, each counter's bit in the
        block its high bits name. The top moving forward clears whole blocks
        between the old top's and the new one's -- one spare block past the
        window's width is what lets clearing be whole blocks and still keep
        every counter the window promises. Nothing shifts, so an arrival in
        order costs one word.
*/
#define WATERLINK_REPLAY_BLOCKS (WATERLINK_REPLAY_WINDOW / 64 + 1)

_Static_assert(WATERLINK_REPLAY_WINDOW % 64 == 0,
               "the replay window is whole blocks");

p8 waterlink_replay_new(struct waterlink_replay address_to window, p64 counter)
{
        p64 block = counter >> 6;
        p64 bit = 1ull << (counter & 63);
        p64 address_to word = window->seen + block % WATERLINK_REPLAY_BLOCKS;

        if (counter > window->top)
        {
                p64 top = window->top >> 6;
                p64 steps = block - top < WATERLINK_REPLAY_BLOCKS
                                    ? block - top
                                    : WATERLINK_REPLAY_BLOCKS;

                for (p64 step = 1; step <= steps; step++)
                        window->seen[(top + step) % WATERLINK_REPLAY_BLOCKS] = 0;
                window->top = counter;
        }
        else if (window->top - counter >= WATERLINK_REPLAY_WINDOW ||
                 (address_to word & bit))
                return false;

        address_to word |= bit;
        return true;
}

#endif // WATERLINK_LINK_INCLUDED
