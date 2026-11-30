/*
        The reducer of a Settings switch that starts something (src/canvas/ui/settings_state.h), on its own with any C compiler: the
        table of what a row shows and says for each turn and each reading its verb gives, against the logic it replaced, which showed
        the word after the key (ssh on, not running: WHY read as on) and said nothing.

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

int main(void)
{
#ifdef SETTINGS_STATE_BEFORE
        // The old logic against the table: the rows it cannot hold are the desync (a switch on that does not run, said nowhere).
        (void)after, (void)down_rows;
        return run("before (the word after the key, nothing said):", before, 0) ? 1 : 0;
#else
        int failed = down_rows();

        failed += run("after (settings_state.h):", after, 0);
        // And the old logic against the same table, which is to fail it: a table the old logic held would prove nothing.
        if (!run("before, for comparison (rows it fails are listed):", before, 1))
                printf("the old logic holds every row: the table proves nothing\n"), failed++;
        return failed ? 1 : 0;
#endif
}
