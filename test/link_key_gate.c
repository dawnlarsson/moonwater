/*
        test/link_key_gate.c: the asking before a group's key changes
        (src/waterlink/command.c, link_key_gate_step and link_key_gate_needed),
        with no terminal: every way the two answers can go, against the
        boot-second clock it is given.

        Built on a Mac as the Mac's link is (src/waterlink/mac.c), from the
        repository root, and run; it answers 0 when every row holds:

            /opt/homebrew/opt/llvm/bin/clang -isysroot "$(xcrun --show-sdk-path)" \
                -O2 -w -fdefer-ts -fno-stack-protector -e _start \
                -o OUT test/link_key_gate.c && OUT

        test/link_key_gate.py builds it, and drives the command itself at a
        pseudo-terminal in a scratch HOME.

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

static positive gate_rows;
static positive gate_failed;

static fn gate_check(string_address what, p8 held)
{
        gate_rows++;
        if (held)
                return;
        gate_failed++;
        string_format(log_error, "FAIL: %s\n", what);
}

//      A gate opened at second 1000 for 120 seconds, then the answers in
//      turn, each at its second: the state it ends in, and whether any step
//      said join before the last one.
static p8 gate_run(string_address const address_to typed, const p64 address_to at,
                   positive count, p8 address_to joined_last, p8 address_to joined_early)
{
        link_key_gate gate;

        link_key_gate_open(address_of gate, 1000, LINK_KEY_GATE_SECONDS);
        address_to joined_early = false;
        address_to joined_last = false;
        for (positive step = 0; step < count; step++)
        {
                p8 join = link_key_gate_step(address_of gate, typed[step], at[step]);

                if (step + 1 < count)
                        address_to joined_early |= join;
                else
                        address_to joined_last = join;
        }
        return gate.state;
}

#define GATE_PHRASE (string_address)LINK_KEY_GATE_PHRASE

static fn gate_steps(void)
{
        static const struct
        {
                string_address what;
                string_address typed[3];
                p64 at[3];
                positive count;
                p8 state;
                p8 join;
        } rows[] = {
            {"both answers right and in time: confirmed, and the key changes",
             {GATE_PHRASE, GATE_PHRASE}, {1001, 1002}, 2, LINK_KEY_GATE_CONFIRMED, true},
            {"the first answer right: the second is awaited, nothing changes yet",
             {GATE_PHRASE}, {1001}, 1, LINK_KEY_GATE_SECOND, false},
            {"a wrong first answer refuses",
             {(string_address) "yes"}, {1001}, 1, LINK_KEY_GATE_NONE, false},
            {"a wrong first answer refuses, and the right one after it asks nothing back",
             {(string_address) "yes", GATE_PHRASE, GATE_PHRASE}, {1001, 1002, 1003}, 3,
             LINK_KEY_GATE_NONE, false},
            {"a wrong second answer refuses",
             {GATE_PHRASE, (string_address) "no"}, {1001, 1002}, 2, LINK_KEY_GATE_NONE, false},
            {"a wrong second answer refuses, and a third right one does not reopen it",
             {GATE_PHRASE, (string_address) "no", GATE_PHRASE}, {1001, 1002, 1003}, 3,
             LINK_KEY_GATE_NONE, false},
            {"the phrase is exact: capitals refuse",
             {(string_address) "Join anyway"}, {1001}, 1, LINK_KEY_GATE_NONE, false},
            {"the phrase is exact: a space after it refuses",
             {GATE_PHRASE, (string_address) "join anyway "}, {1001, 1002}, 2,
             LINK_KEY_GATE_NONE, false},
            {"the phrase is exact: a part of it refuses",
             {(string_address) "join"}, {1001}, 1, LINK_KEY_GATE_NONE, false},
            {"an empty first line refuses",
             {(string_address) ""}, {1001}, 1, LINK_KEY_GATE_NONE, false},
            {"an empty second line refuses",
             {GATE_PHRASE, (string_address) ""}, {1001, 1002}, 2, LINK_KEY_GATE_NONE, false},
            {"the end of input first refuses",
             {null}, {1001}, 1, LINK_KEY_GATE_NONE, false},
            {"the end of input second refuses",
             {GATE_PHRASE, null}, {1001, 1002}, 2, LINK_KEY_GATE_NONE, false},
            {"an answer the second the banner was said counts",
             {GATE_PHRASE, GATE_PHRASE}, {1000, 1000}, 2, LINK_KEY_GATE_CONFIRMED, true},
            {"the second answer at 119 seconds counts",
             {GATE_PHRASE, GATE_PHRASE}, {1001, 1119}, 2, LINK_KEY_GATE_CONFIRMED, true},
            {"the second answer at 120 seconds is void",
             {GATE_PHRASE, GATE_PHRASE}, {1001, 1120}, 2, LINK_KEY_GATE_NONE, false},
            {"the first answer at 120 seconds is void",
             {GATE_PHRASE}, {1120}, 1, LINK_KEY_GATE_NONE, false},
            {"an answer an hour later is void",
             {GATE_PHRASE, GATE_PHRASE}, {1001, 4600}, 2, LINK_KEY_GATE_NONE, false},
            {"a timed-out attempt stays void when answered right after",
             {GATE_PHRASE, GATE_PHRASE, GATE_PHRASE}, {1130, 1131, 1132}, 3,
             LINK_KEY_GATE_NONE, false},
        };

        for (positive at = 0; at < array_count(rows); at++)
        {
                p8 joined_last;
                p8 joined_early;
                p8 state = gate_run(rows[at].typed, rows[at].at, rows[at].count,
                                    address_of joined_last, address_of joined_early);

                gate_check(rows[at].what, state == rows[at].state &&
                                              joined_last == rows[at].join &&
                                              !joined_early);
        }

        //      Nothing moves from NONE or CONFIRMED.
        {
                link_key_gate gate = {LINK_KEY_GATE_NONE, 2000};

                gate_check("a gate never opened says no join to the right phrase",
                           !link_key_gate_step(address_of gate, GATE_PHRASE, 1000) &&
                               gate.state == LINK_KEY_GATE_NONE);
                link_key_gate_open(address_of gate, 1000, LINK_KEY_GATE_SECONDS);
                (void)link_key_gate_step(address_of gate, GATE_PHRASE, 1001);
                (void)link_key_gate_step(address_of gate, GATE_PHRASE, 1002);
                gate_check("a confirmed gate stays confirmed",
                           link_key_gate_step(address_of gate, (string_address) "no", 1003) &&
                               gate.state == LINK_KEY_GATE_CONFIRMED);
                link_key_gate_open(address_of gate, 1000, LINK_KEY_GATE_SECONDS);
                gate_check("a gate opened again asks the first answer again",
                           gate.state == LINK_KEY_GATE_FIRST && gate.until == 1120);
        }
        gate_check("the time to answer is 120 seconds", LINK_KEY_GATE_SECONDS == 120);
}

//      Which keys ask at all: only another key for a group that is here.
static fn gate_needed(void)
{
        p8 one[32];
        p8 same[32];
        p8 other[32];

        for (positive at = 0; at < 32; at++)
        {
                one[at] = (p8)(at * 7 + 1);
                same[at] = one[at];
                other[at] = (p8)(at * 7 + 1);
        }
        other[31] ^= 1;
        gate_check("a group this machine is not in is not asked",
                   !link_key_gate_needed(null, one));
        gate_check("the same key again is not asked", !link_key_gate_needed(one, same));
        gate_check("another key is asked", link_key_gate_needed(one, other));
        gate_check("another key is asked either way round", link_key_gate_needed(other, one));
        {
                p8 a[WATERLINK_GROUP_FINGERPRINT_TEXT];
                p8 b[WATERLINK_GROUP_FINGERPRINT_TEXT];

                waterlink_group_fingerprint(one, a);
                waterlink_group_fingerprint(other, b);
                gate_check("the two keys' fingerprints, which the banner says, differ",
                           !string_equals((string_address)a, (string_address)b));
        }
}

b32 main(void)
{
        gate_steps();
        gate_needed();
        string_format(gate_failed ? log_error : log, "link_key_gate: %p of %p rows hold\n",
                      gate_rows - gate_failed, gate_rows);
        log_flush();
        return gate_failed ? 1 : 0;
}
