/*
        The reducer of a Settings switch that starts something (src/canvas/ui/settings_state.h), on its own with any C compiler: the
        table of what a row shows and says for each turn and each reading its verb gives, against the logic it replaced, which showed
        the word after the key (ssh on, not running: WHY read as on) and said nothing. And the mix router's camera across a listing of its
        nodes (settings_graph_fresh), against the rule before, which framed the nodes again at every page the sound server wrote.

        Build & run (after: exit 0 when every row holds; before: the old logic against the same table, exit 1 when a row fails):
          cc -O2 -Wall -Wextra -Werror test/settings_state.c -o /tmp/mw_settings_state && /tmp/mw_settings_state
          cc -O2 -Wall -Wextra -Werror -DSETTINGS_STATE_BEFORE test/settings_state.c -o /tmp/mw_settings_state_before && /tmp/mw_settings_state_before
          cc -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror test/settings_state.c -o /tmp/mw_settings_state_asan && /tmp/mw_settings_state_asan
*/
#include <stdio.h>
#include <string.h>

#include "../src/canvas/ui/settings_state.h"

// The word after the key on the first line that says it, as settings.c's settings_parse takes it: up to a blank, a comma, a
// semicolon or a bracket. The line the key is on is copied to line.
static int parse_word(const char *said, const char *key, char *word, size_t room, char *line, size_t line_room)
{
        const char *at = said;

        word[0] = line[0] = 0;
        while (*at)
        {
                const char *stop = strchr(at, '\n');
                size_t length = stop ? (size_t)(stop - at) : strlen(at), size = strlen(key);

                for (size_t k = 0; k + size <= length; k++)
                {
                        size_t from, to, made = 0;

                        if ((k && at[k - 1] != ' ' && at[k - 1] != ';') || memcmp(at + k, key, size))
                                continue;
                        for (from = k + size; from < length && at[from] == ' '; from++)
                                ;
                        for (to = from; to < length && at[to] != ' ' && at[to] != ',' && at[to] != ';' && at[to] != '('; to++)
                                ;
                        while (from < to && made + 1 < room)
                                word[made++] = at[from++];
                        word[made] = 0;
                        snprintf(line, line_room, "%.*s", (int)length, at);
                        return made != 0;
                }
                at += length + (stop != 0);
        }
        return 0;
}

struct reading
{
        const char *word; // what the row shows: on, off, or the verb's word as it is (WORD)
        int working;      // at work (the kit's working switch)
        unsigned int say;
        char why[160];
};

// After: settings_state.h, as settings.c's settings_switch_word and settings_runs call it.
static struct reading after(unsigned int asked, int in_flight, const char *said, int read, const char *key, const char *down, int was_down, int refused)
{
        struct reading r = {0};
        char word[64], line[256];
        int has = parse_word(said, key, word, sizeof(word), line, sizeof(line));
        int says = has && settings_state_down(line, strlen(line), down, r.why, sizeof(r.why));
        unsigned int ran = in_flight ? SETTINGS_RAN_UNREAD
                           : !read || !has ? SETTINGS_RAN_UNKNOWN
                           : !strcmp(word, "off") ? SETTINGS_RAN_OFF
                           : strcmp(word, "on") ? SETTINGS_RAN_UNKNOWN
                           : says ? SETTINGS_RAN_DOWN : SETTINGS_RAN_ON;
        struct settings_ran out = settings_state_reduce(asked, ran, was_down, refused);
        static char kept[64];

        snprintf(kept, sizeof(kept), "%s", read && has ? word : "unknown");
        r.word = settings_state_on(out.shown) ? "on" : out.shown == SETTINGS_SHOWN_WORD ? kept : "off";
        r.working = out.shown == SETTINGS_SHOWN_STARTING || out.shown == SETTINGS_SHOWN_STOPPING;
        r.say = out.say;
        if (!out.say)
                r.why[0] = 0;
        return r;
}

// Before (settings.c at 052b3dbe0): where the turn goes while it waits, else the word after the key; nothing said of it.
static struct reading before(unsigned int asked, int in_flight, const char *said, int read, const char *key, const char *down, int was_down, int refused)
{
        struct reading r = {0};
        char word[64], line[256];
        int has = parse_word(said, key, word, sizeof(word), line, sizeof(line));
        static char kept[64];

        (void)down, (void)was_down, (void)refused;
        snprintf(kept, sizeof(kept), "%s", read && has ? word : "unknown");
        r.word = in_flight ? (asked == SETTINGS_ASKED_ON ? "on" : "off") : kept;
        r.working = in_flight;
        r.say = SETTINGS_SAY_NOTHING;
        return r;
}

struct row
{
        const char *name;
        unsigned int asked;
        int in_flight;   // the turn waits: nothing read back yet
        const char *said; // what the read verb said (its label taken off)
        int read;        // the reading was understood (settings_read said READ)
        const char *key, *down;
        int was_down, refused;
        // What the row is to show and say.
        const char *word;
        int working;
        unsigned int say;
        const char *why;
};

#define SSH_REFUSED "refused: this file of the Alpine bowl is not the one the profile recorded: /usr/lib/libcrypto.so.3"
#define LINK_NEXT "udp 4433  next: moonwater link on, which says why it did not start"

static const struct row rows[] = {
    // The SSH server (registry.c: key "ssh ", down "not running").
    {"ssh on and running", 0, 0, "ssh on, running\n  port 22\n", 1, "ssh ", "not running", 0, 0, "on", 0, SETTINGS_SAY_NOTHING, ""},
    {"ssh off", 0, 0, "ssh off\n  port 22\n", 1, "ssh ", "not running", 0, 0, "off", 0, SETTINGS_SAY_NOTHING, ""},
    {"ssh turned on, waiting", SETTINGS_ASKED_ON, 1, "", 0, "ssh ", "not running", 0, 0, "on", 1, SETTINGS_SAY_NOTHING, ""},
    {"ssh turned off, waiting", SETTINGS_ASKED_OFF, 1, "", 0, "ssh ", "not running", 0, 0, "off", 1, SETTINGS_SAY_NOTHING, ""},
    {"ssh on read back, its verb failed (its line stands)", SETTINGS_ASKED_ON, 0, "ssh on, not running: " SSH_REFUSED "\n  root off\n", 1, "ssh ",
     "not running", 0, 1, "off", 0, SETTINGS_SAY_NOTHING, ""},
    {"ssh on read back, its verb said on, it died", SETTINGS_ASKED_ON, 0, "ssh on, not running: the server ended, status 255\n", 1, "ssh ",
     "not running", 0, 0, "off", 0, SETTINGS_SAY_DID_NOT_START, "the server ended, status 255"},
    {"ssh running stops by itself (periodic read)", 0, 0, "ssh on, not running: " SSH_REFUSED "\n", 1, "ssh ", "not running", 0, 0, "off", 0,
     SETTINGS_SAY_NOT_RUNNING, SSH_REFUSED},
    {"ssh still down at the next read: said once", 0, 0, "ssh on, not running: " SSH_REFUSED "\n", 1, "ssh ", "not running", 1, 0, "off", 0,
     SETTINGS_SAY_NOTHING, ""},
    {"ssh down, running again", 0, 0, "ssh on, running\n", 1, "ssh ", "not running", 1, 0, "on", 0, SETTINGS_SAY_NOTHING, ""},
    {"ssh turned off, read back on and not running", SETTINGS_ASKED_OFF, 0, "ssh on, not running: moonwater ssh log says why\n", 1, "ssh ",
     "not running", 0, 1, "off", 0, SETTINGS_SAY_NOTHING, ""},
    {"ssh turned on, refused, nothing kept", SETTINGS_ASKED_ON, 0, "ssh off\n", 1, "ssh ", "not running", 0, 1, "off", 0, SETTINGS_SAY_NOTHING, ""},
    {"ssh status unreadable", 0, 0, "moonwater ssh needs the machine's root\n", 0, "ssh ", "not running", 0, 0, "unknown", 0, SETTINGS_SAY_NOTHING, ""},
    // Waterlink's listener (key "link ", down "not running"): its five states.
    {"link on, running", 0, 0, "link on, running, udp 4433  next: moonwater link pair\n", 1, "link ", "not running", 0, 0, "on", 0,
     SETTINGS_SAY_NOTHING, ""},
    {"link on, running by hand", 0, 0, "link on, running by hand, udp 4433  next: moonwater link on, to keep it across boots\n", 1, "link ",
     "not running", 0, 0, "on", 0, SETTINGS_SAY_NOTHING, ""},
    {"link off, still running", 0, 0, "link off, still running, udp 4433  next: moonwater link off\n", 1, "link ", "not running", 0, 0, "off", 0,
     SETTINGS_SAY_NOTHING, ""},
    {"link on, not running (first read)", 0, 0, "link on, not running, " LINK_NEXT "\n", 1, "link ", "not running", 0, 0, "off", 0,
     SETTINGS_SAY_NOT_RUNNING, LINK_NEXT},
    {"link turned on, link on refused (its line stands)", SETTINGS_ASKED_ON, 0, "link on, not running, " LINK_NEXT "\n", 1, "link ", "not running", 0, 1,
     "off", 0, SETTINGS_SAY_NOTHING, ""},
    {"link off", 0, 0, "link off, udp 4433  next: moonwater link on\n", 1, "link ", "not running", 0, 0, "off", 0, SETTINGS_SAY_NOTHING, ""},
    // Internet sharing over Bluetooth (key "share ", down "not running").
    {"share on", 0, 0, "bluetooth share on\n", 1, "share ", "not running", 0, 0, "on", 0, SETTINGS_SAY_NOTHING, ""},
    {"share on, not running", 0, 0, "bluetooth share on; not running: moonwater bluetooth share on starts it\n", 1, "share ", "not running", 0, 0,
     "off", 0, SETTINGS_SAY_NOT_RUNNING, "moonwater bluetooth share on starts it"},
    // A switch that starts nothing (no down words): its word is all it is, as before.
    {"plain switch on", 0, 0, "canvas gpu on\n", 1, "gpu ", 0, 0, 0, "on", 0, SETTINGS_SAY_NOTHING, ""},
    {"plain switch with another word", 0, 0, "wifi busy\n", 1, "wifi ", 0, 0, 0, "busy", 0, SETTINGS_SAY_NOTHING, ""},
};

static int run(const char *title, struct reading (*rule)(unsigned int, int, const char *, int, const char *, const char *, int, int), int quiet)
{
        int failed = 0;

        printf("%s\n", title);
        for (size_t at = 0; at < sizeof(rows) / sizeof(rows[0]); at++)
        {
                const struct row *t = &rows[at];
                struct reading r = rule(t->asked, t->in_flight, t->said, t->read, t->key, t->down, t->was_down, t->refused);
                int good = !strcmp(r.word, t->word) && r.working == t->working && r.say == t->say && !strcmp(r.why, t->why);
                static const char *const says[] = {"-", "did not start", "is not running"};

                char shows[32];

                failed += !good;
                snprintf(shows, sizeof(shows), "%s%s", r.word, r.working ? ", at work" : "");
                if (!quiet || !good)
                        printf("  %s  %-52s shows %-12s says %-14s %s%s\n", good ? "ok  " : "FAIL", t->name, shows, says[r.say], r.why[0] ? "why: " : "", r.why);
                if (!good)
                        printf("        wanted %s%s, %s, why: %s\n", t->word, t->working ? " (at work)" : "", says[t->say], t->why);
        }
        printf("  %d of %d rows hold\n", (int)(sizeof(rows) / sizeof(rows[0])) - failed, (int)(sizeof(rows) / sizeof(rows[0])));
        return failed;
}

// The words and why of a line: past the stops, cut to the room, and only where they start a word.
static int down_rows(void)
{
        char why[16];
        int failed = 0;

        failed += !(settings_state_down("ssh on, not running", 19, "not running", why, sizeof(why)) && !why[0]);
        failed += !(settings_state_down("x on; not running: abcdefghijklmnopqrstuvwxyz", 46, "not running", why, sizeof(why)) && !strcmp(why, "abcdefghijklmno"));
        failed += settings_state_down("link on, notrunning", 19, "not running", why, sizeof(why));
        failed += settings_state_down("link on, cannot running", 23, "not running", why, sizeof(why));
        failed += settings_state_down("ssh on, running", 15, (const char *)0, why, sizeof(why));
        printf("settings_state_down: %s\n", failed ? "FAIL" : "ok");
        return failed;
}

/*
        The banner (settings_state.h's alarms) and the lines the command line marks: a reading says again what stands, what it does not
        say clears, a dismissal holds while it stands and a refresh shows it again, the worst of a row is its badge; and a line is a
        warning by its tag (NET-SUBNET:, EXPIRED: at its start) or a status's refusal, never by a name, a lowercase word or the person's
        own end of a wait. Before, the page had no banner: every one of these said nothing.
*/
static int warns_rows(void)
{
        static const struct { const char *line; int warns; } lines[] = {
            {"not heard since boot, last address 10.0.1.5:4433, on no subnet of this machine's (NET-SUBNET: multicast does not reach it)", 1},
            {"warn  NET-SUBNET: lab was last heard at 10.0.1.5:4433", 1},
            {"GROUP-KEY: group home had another key here (fingerprint 0a1b2c3d) and has this one now (9f8e7d6c)", 1},
            {"EXPIRED: expired: nobody used the code in 300 seconds", 1},
            {"HOST-REJECTED: not an address: lab.local is not an IPv4 address", 1},
            {"binaries refused: /usr/lib/libcrypto.so.3 is not the file the profile recorded", 1},
            {"CANCELLED: no answer: moonwater link cancel ended the wait", 0},
            {"STOPPED: no answer: stopped before the other machine answered", 0},
            {"NO-ROUTE  last heard 10.0.0.2:4433", 0},
            {"ssh on, not running: refused: this file of the Alpine bowl is not the one the profile recorded", 0},
            {"link on, running, udp 4433  next: moonwater link pair", 0},
            {"net-subnet: lowercase is no tag", 0},
            {"A-B: two capitals", 0},
            {"key refused ssh-ed25519 SHA256:abc", 0},
            {"session root from 10.0.0.9 since 12:00", 0},
        };
        int failed = 0;

        for (size_t at = 0; at < sizeof(lines) / sizeof(lines[0]); at++)
                if (settings_state_warns(lines[at].line, strlen(lines[at].line)) != lines[at].warns)
                        printf("  FAIL  warns %d: %s\n", !lines[at].warns, lines[at].line), failed++;
        printf("settings_state_warns: %d of %d lines\n", (int)(sizeof(lines) / sizeof(lines[0])) - failed, (int)(sizeof(lines) / sizeof(lines[0])));
        return failed;
}

static int banner_rows(void)
{
        struct settings_alarm list[8];
        unsigned long count = 0;
        int changed = 0, failed = 0;
        const int ssh = 7, files = 9, link = 3;
        const char *down = "SSH server is not running: refused: this file of the Alpine bowl is not the one the profile recorded";
        const char *files_line = "binaries refused: /usr/lib/libcrypto.so.3 is not the file the profile recorded";

#define BANNER_CHECK(what, holds)                                                     \
        do                                                                            \
        {                                                                             \
                int held = (holds);                                                   \
                failed += !held, printf("  %s  %s\n", held ? "ok  " : "FAIL", what); \
        } while (0)
        printf("the banner:\n");
        // The SSH server's reading: down (blocking) and its refusal line, on Server files' row.
        settings_alarms_begin(list, count, ssh, SETTINGS_FROM_READING);
        count = settings_alarms_put(list, count, ssh, ssh, SETTINGS_FROM_READING, SETTINGS_ALARM_BLOCKING, down, 100, &changed);
        count = settings_alarms_put(list, count, files, ssh, SETTINGS_FROM_READING, SETTINGS_ALARM_WARNING, files_line, 100, &changed);
        count = settings_alarms_end(list, count, ssh, SETTINGS_FROM_READING, &changed);
        BANNER_CHECK("a reading's down and its refusal stand, on their rows", count == 2 && changed && settings_alarms_worst(list, count, ssh) == SETTINGS_ALARM_BLOCKING + 1u &&
                                                                                  settings_alarms_worst(list, count, files) == SETTINGS_ALARM_WARNING + 1u);
        changed = 0, list[0].dismissed = 1;
        settings_alarms_begin(list, count, ssh, SETTINGS_FROM_READING);
        count = settings_alarms_put(list, count, ssh, ssh, SETTINGS_FROM_READING, SETTINGS_ALARM_BLOCKING, down, 200, &changed);
        count = settings_alarms_put(list, count, files, ssh, SETTINGS_FROM_READING, SETTINGS_ALARM_WARNING, files_line, 200, &changed);
        count = settings_alarms_end(list, count, ssh, SETTINGS_FROM_READING, &changed);
        BANNER_CHECK("read again, they stand as they were: no change, the dismissal kept, the start kept",
                     count == 2 && !changed && list[0].dismissed && list[0].since == 100 && settings_alarms_worst(list, count, ssh));
        BANNER_CHECK("a refresh shows the dismissed one again", settings_alarms_refresh(list, count) && !list[0].dismissed);
        // A verb the window ran: a pairing that failed, then one that did not.
        settings_alarms_begin(list, count, link, SETTINGS_FROM_VERB);
        count = settings_alarms_put(list, count, link, link, SETTINGS_FROM_VERB, SETTINGS_ALARM_ERROR, "EXPIRED: expired: nobody used the code in 300 seconds", 300, &changed);
        count = settings_alarms_end(list, count, link, SETTINGS_FROM_VERB, &changed);
        BANNER_CHECK("a verb that failed stands on its row, apart from the readings", count == 3 && settings_alarms_worst(list, count, link) == SETTINGS_ALARM_ERROR + 1u);
        changed = 0;
        settings_alarms_begin(list, count, ssh, SETTINGS_FROM_READING);
        count = settings_alarms_put(list, count, ssh, ssh, SETTINGS_FROM_READING, SETTINGS_ALARM_BLOCKING, "", 400, &changed);
        count = settings_alarms_end(list, count, ssh, SETTINGS_FROM_READING, &changed);
        BANNER_CHECK("the server running again: the reading's lines clear, the verb's stands", count == 1 && changed && !settings_alarms_worst(list, count, ssh) &&
                                                                                                   settings_alarms_worst(list, count, link));
        settings_alarms_begin(list, count, link, SETTINGS_FROM_VERB);
        count = settings_alarms_end(list, count, link, SETTINGS_FROM_VERB, &changed);
        BANNER_CHECK("the next verb of the row that says nothing wrong clears it", count == 0);
        // A line that counts is one line: its numbers move, its dismissal and its start stay; other words are another line.
        changed = 0;
        settings_alarms_begin(list, count, link, SETTINGS_FROM_READING);
        count = settings_alarms_put(list, count, link, link, SETTINGS_FROM_READING, SETTINGS_ALARM_WARNING,
                                    "GROUP-KEY: 10.0.0.5:4433 has not answered group home's greeting in 12 seconds", 500, &changed);
        count = settings_alarms_end(list, count, link, SETTINGS_FROM_READING, &changed);
        list[0].dismissed = 1, changed = 0;
        settings_alarms_begin(list, count, link, SETTINGS_FROM_READING);
        count = settings_alarms_put(list, count, link, link, SETTINGS_FROM_READING, SETTINGS_ALARM_WARNING,
                                    "GROUP-KEY: 10.0.0.5:4433 has not answered group home's greeting in 130 seconds", 600, &changed);
        count = settings_alarms_end(list, count, link, SETTINGS_FROM_READING, &changed);
        BANNER_CHECK("a line that counts stands as one: its number now, no change, dismissed still, its start kept",
                     count == 1 && !changed && list[0].dismissed && list[0].since == 500 && strstr(list[0].text, "130 seconds") != 0);
        BANNER_CHECK("other words are another line", !settings_state_same("GROUP-KEY: group home", "GROUP-KEY: group work") &&
                                                       !settings_state_same("in 12 seconds", "in 12 minutes") && settings_state_same("a 1 b 22", "a 333 b 4") &&
                                                       !settings_state_same("GROUP-KEY: 10.0.0.5:4433 has not", "GROUP-KEY: 10.0.0.6:4433 has not") &&
                                                       !settings_state_same("fingerprint 0a1b2c3d", "fingerprint 9f8e7d6c"));
#undef BANNER_CHECK
        return failed;
}

/*
        A press of a switch that is down (it shows off, its word is on, and the machine starts it again whenever it can). The rule
        before turned every switch from what it shows (settings.c's settings_next: on above 1, off below -1, else the other of the word
        shown), so a press of a row shown off sent on, and the row had no way to take the word back. Now it is the person's off, and
        the turn after it is read back off with nothing down.
*/
static int press_before(int way) { return way > 1 ? 1 : way < -1 ? 0 : 1; } // shown off: the other of off is on

static int press_rows(int (*rule)(int), int quiet)
{
        static const struct { const char *name; int way, on; } presses[] = {
            {"a press of a switch that is down takes its word back: off", 1, 0},
            {"so does a turn the other way", -1, 0},
            {"and a press that says off", -2, 0},
            {"a press that says on by itself asks again", 2, 1},
        };
        struct settings_ran down = settings_state_reduce(SETTINGS_ASKED_NONE, SETTINGS_RAN_DOWN, 0, 0);
        struct settings_ran stopping = settings_state_reduce(SETTINGS_ASKED_OFF, SETTINGS_RAN_UNREAD, 1, 0);
        struct settings_ran off = settings_state_reduce(SETTINGS_ASKED_OFF, SETTINGS_RAN_OFF, 1, 0);
        int failed = 0, held;

        if (!quiet)
                printf("a press of a switch that is down:\n");
        for (size_t at = 0; at < sizeof(presses) / sizeof(presses[0]); at++)
        {
                held = rule(presses[at].way) == presses[at].on;
                failed += !held;
                if (!quiet || !held)
                        printf("  %s  %s\n", held ? "ok  " : "FAIL", presses[at].name);
        }
        held = down.shown == SETTINGS_SHOWN_OFF && down.down && stopping.shown == SETTINGS_SHOWN_STOPPING && !stopping.down &&
               off.shown == SETTINGS_SHOWN_OFF && !off.down && off.say == SETTINGS_SAY_NOTHING;
        failed += !held;
        if (!quiet || !held)
                printf("  %s  down shows off; its off is stopping, then off with nothing down and nothing said\n", held ? "ok  " : "FAIL");
        return failed;
}

/*
        The mix router's camera across a listing of its nodes (settings.c's settings_router_list, as settings_graph_fresh decides): the
        person panned and zoomed, the sound server wrote its page again, and the next picture draws with the camera they left unless the
        listing took it back (the kit's ui_graph homed, its ui_graph_home on the next draw). The rule before took it back for any node the
        person had not moved, which is every node of a graph nobody arranged, at every page: twice a second, sixty while anything plays.
*/
struct camera { int homed; long zoom, pan_x, pan_y; };

static void camera_draw(struct camera *c)
{
        if (!c->homed)
                c->homed = 1, c->zoom = 256, c->pan_x = c->pan_y = 0; // ui_graph_home: every node framed
}

static int graph_before(const unsigned long *was, long count, unsigned long id, int placed) { return (void)was, (void)count, (void)id, !placed; }

static int graph_rows(int (*rule)(const unsigned long *, long, unsigned long, int), int quiet)
{
        enum { A = 11, B = 22, C = 33, D = 44 };
        static const struct
        {
                const char *name;
                long was_count, now_count;
                unsigned long was[4], now[4];
                int placed[4], kept;
        } rows[] = {
            {"the same nodes listed again, none moved by the hand: the camera stays", 3, 3, {A, B, C}, {A, B, C}, {0, 0, 0}, 1},
            {"the same nodes, one the person put somewhere", 3, 3, {A, B, C}, {A, B, C}, {0, 1, 0}, 1},
            {"the same nodes, every one put somewhere", 3, 3, {A, B, C}, {A, B, C}, {1, 1, 1}, 1},
            {"the same nodes in another order", 3, 3, {A, B, C}, {C, A, B}, {0, 0, 0}, 1},
            {"a node gone (a program stopped playing)", 3, 2, {A, B, C}, {A, C}, {0, 0}, 1},
            {"a new node, set in its column: the nodes framed again", 3, 4, {A, B, C}, {A, B, C, D}, {0, 0, 0, 0}, 0},
            {"a new node where the person put one of its name before", 3, 4, {A, B, C}, {A, B, C, D}, {0, 0, 0, 1}, 1},
            {"the first listing: the nodes framed", 0, 3, {0}, {A, B, C}, {0, 0, 0}, 0},
        };
        int failed = 0;

        printf(quiet ? "the camera's rule before, for comparison (rows it fails are listed):\n" : "the mix router's camera across a listing:\n");
        for (size_t at = 0; at < sizeof(rows) / sizeof(rows[0]); at++)
        {
                struct camera c = {0, 256, 0, 0};
                int fresh = 0, held;

                camera_draw(&c);
                c.zoom = 512, c.pan_x = 4000, c.pan_y = -900; // the person zoomed in and panned
                if (rows[at].was_count == 0)
                        c.homed = 0; // a graph never listed: its camera is not set (ui_graph_start)
                for (long k = 0; k < rows[at].now_count; k++)
                        fresh = fresh || rule(rows[at].was, rows[at].was_count, rows[at].now[k], rows[at].placed[k]);
                if (fresh)
                        c.homed = 0;
                camera_draw(&c);
                held = (c.zoom == 512 && c.pan_x == 4000 && c.pan_y == -900) == rows[at].kept;
                failed += !held;
                if (!quiet || !held)
                        printf("  %s  %s (%s)\n", held ? "ok  " : "FAIL", rows[at].name, rows[at].kept ? "kept" : "framed again");
        }
        return failed;
}

int main(void)
{
#ifdef SETTINGS_STATE_BEFORE
        // The old logic against the table: the rows it cannot hold are the desync (a switch on that does not run, said nowhere).
        (void)after, (void)down_rows, (void)warns_rows, (void)banner_rows;
        return (run("before (the word after the key, nothing said):", before, 0) + press_rows(press_before, 0) + graph_rows(graph_before, 0)) ? 1 : 0;
#else
        int failed = down_rows() + warns_rows() + banner_rows();

        failed += run("after (settings_state.h):", after, 0);
        failed += press_rows(settings_state_down_press_on, 0);
        if (!press_rows(press_before, 1))
                printf("the old press holds every row: the rows prove nothing\n"), failed++;
        failed += graph_rows(settings_graph_fresh, 0);
        if (!graph_rows(graph_before, 1))
                printf("the old camera rule holds every row: the rows prove nothing\n"), failed++;
        // And the old logic against the same table, which is to fail it: a table the old logic held would prove nothing.
        if (!run("before, for comparison (rows it fails are listed):", before, 1))
                printf("the old logic holds every row: the table proves nothing\n"), failed++;
        return failed ? 1 : 0;
#endif
}
