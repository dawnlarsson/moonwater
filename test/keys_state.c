/*
        test/keys_state.c: the keys' table with no files under it. A key's id
        (src/waterlink/command.c, link_keys_id: the first ten hexadecimal
        digits of the SHA-256 of its bytes) against known digests; a link
        key's state from its record's flags (link_keys_state) and what the
        table offers in each state (link_keys_offers), as the last column
        says it; and a line of the table read back as Settings reads it
        (src/canvas/ui/settings_state.h, settings_keys_line and
        settings_keys_offered), a remove asked at a terminal not offered.

        Built on a Mac as the Mac's link is (src/waterlink/mac.c), from the
        repository root, and run; it answers 0 when every row holds:

            /opt/homebrew/opt/llvm/bin/clang -isysroot "$(xcrun --show-sdk-path)" \
                -O2 -w -fdefer-ts -fno-stack-protector -e _start \
                -o OUT test/keys_state.c && OUT

        test/keys_waterlink.py builds it and runs it first, then the verbs
        themselves in a scratch HOME.

        Dawn Larsson - Apache-2.0 license
        github.com/dawnlarsson/moonwater
*/

#if !defined(__APPLE__)
#error "built as the Mac's link is; on Linux the link is a verb of the shell"
#endif

#include "../src/lib.util.c"
#include "../src/net/net.c"
#include "../src/waterlink/command.c"
#include "../src/canvas/ui/settings_state.h"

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

static positive keys_rows;
static positive keys_failed;

static fn keys_check(string_address what, p8 held)
{
        keys_rows++;
        if (held)
                return;
        keys_failed++;
        string_format(log_error, "FAIL: %s\n", what);
}

//      The id: SHA-256's own vectors, ten digits of each.
static fn keys_ids(void)
{
        p8 zeros[32] = {0};
        p8 counting[32];
        p8 id[LINK_KEYS_ID_TEXT];
        p8 other[LINK_KEYS_ID_TEXT];

        for (positive at = 0; at < 32; at++)
                counting[at] = (p8)(at + 1);
        link_keys_id(zeros, 32, id);
        keys_check("the id of 32 zero bytes is 66687aadf8, the start of their SHA-256",
                   string_equals((string_address)id, "66687aadf8"));
        link_keys_id((p8 address_to) "abc", 3, id);
        keys_check("the id of abc is ba7816bf8f, the start of FIPS 180-2's first digest",
                   string_equals((string_address)id, "ba7816bf8f"));
        link_keys_id(counting, 32, id);
        keys_check("the id of the bytes 1 to 32 is ae216c2ef5", string_equals((string_address)id, "ae216c2ef5"));
        counting[31] ^= 1;
        link_keys_id(counting, 32, other);
        keys_check("one bit of a key changed is another id", !string_equals((string_address)id, (string_address)other));
        keys_check("an id is ten lower case hexadecimal digits",
                   string_length((string_address)id) == LINK_KEYS_ID &&
                       string_span_of_set((string_address)id, "0123456789abcdef") == LINK_KEYS_ID);
        {
                p8 fingerprint[WATERLINK_GROUP_FINGERPRINT_TEXT];

                waterlink_group_fingerprint(zeros, fingerprint);
                link_keys_id(zeros, 32, id);
                keys_check("a group's id is not its fingerprint: the fingerprint is labelled, the id is the bare digest",
                           memory_compare(id, fingerprint, 8) != 0);
        }
}

//      A record's flags as the state the table says.
static fn keys_states(void)
{
        static const struct
        {
                string_address what;
                p8 kind;
                p32 flags;
                p8 live;
                p8 state;
        } rows[] = {
            {"a machine with no flags is on", LINK_KEYS_MACHINE, 0, false, LINK_KEYS_ON},
            {"a machine labelled by hand is on", LINK_KEYS_MACHINE, WATERLINK_PEER_LABELLED, false, LINK_KEYS_ON},
            {"a machine switched off is off", LINK_KEYS_MACHINE, WATERLINK_PEER_OFF, false, LINK_KEYS_OFF},
            {"a machine denied every grant is blocked", LINK_KEYS_MACHINE, WATERLINK_PEER_BLOCKED, false, LINK_KEYS_BLOCKED},
            {"a machine blocked by its key is blocked", LINK_KEYS_MACHINE, WATERLINK_PEER_BLOCKED | LINK_PEER_KEY_BLOCKED,
             false, LINK_KEYS_BLOCKED},
            {"a machine blocked and switched off says blocked", LINK_KEYS_MACHINE,
             WATERLINK_PEER_BLOCKED | WATERLINK_PEER_OFF, false, LINK_KEYS_BLOCKED},
            {"this machine with its listener switched on is on", LINK_KEYS_THIS, 0, true, LINK_KEYS_ON},
            {"this machine with its listener switched off is off", LINK_KEYS_THIS, 0, false, LINK_KEYS_OFF},
            {"a group is on", LINK_KEYS_GROUP, 0, false, LINK_KEYS_ON},
            {"a code with time left waits", LINK_KEYS_CODE, LINK_GROUP_ONCE, true, LINK_KEYS_WAITING},
            {"a code that took its machine is spent", LINK_KEYS_CODE, LINK_GROUP_ONCE | LINK_GROUP_DONE, true, LINK_KEYS_SPENT},
            {"a code run out is spent", LINK_KEYS_CODE, LINK_GROUP_ONCE, false, LINK_KEYS_SPENT},
            {"a hardware id blocked is blocked", LINK_KEYS_HARDWARE, WATERLINK_PEER_BLOCKED, false, LINK_KEYS_BLOCKED},
            {"a hardware id not blocked is kept", LINK_KEYS_HARDWARE, 0, false, LINK_KEYS_KEPT},
            {"a Bluetooth address is kept", LINK_KEYS_BLUETOOTH, 0, false, LINK_KEYS_KEPT},
            {"the modem's key is kept", LINK_KEYS_MODEM, 0, false, LINK_KEYS_KEPT},
        };

        for (positive at = 0; at < array_count(rows); at++)
                keys_check(rows[at].what, link_keys_state(rows[at].kind, rows[at].flags, rows[at].live) == rows[at].state);
}

//      What the table offers, as its last column says it.
static fn keys_offers(void)
{
        static const struct
        {
                string_address what;
                p8 kind;
                p8 state;
                string_address said;
        } rows[] = {
            {"a machine on: off, block, remove, export", LINK_KEYS_MACHINE, LINK_KEYS_ON, "disable,block,remove,export"},
            {"a machine off: on, block, remove, export", LINK_KEYS_MACHINE, LINK_KEYS_OFF, "enable,block,remove,export"},
            {"a machine blocked: unblock and export, and no remove", LINK_KEYS_MACHINE, LINK_KEYS_BLOCKED, "unblock,export"},
            {"this machine with the listener on: off, a remove asked at the terminal, export", LINK_KEYS_THIS, LINK_KEYS_ON,
             "disable,remove!,export"},
            {"this machine with the listener off: on", LINK_KEYS_THIS, LINK_KEYS_OFF, "enable,remove!,export"},
            {"a group: remove and export, no switch and no block", LINK_KEYS_GROUP, LINK_KEYS_ON, "remove,export"},
            {"a code: remove", LINK_KEYS_CODE, LINK_KEYS_WAITING, "remove"},
            {"a Bluetooth address: remove", LINK_KEYS_BLUETOOTH, LINK_KEYS_KEPT, "remove"},
            {"a hardware id blocked: unblock, remove", LINK_KEYS_HARDWARE, LINK_KEYS_BLOCKED, "unblock,remove"},
            {"a hardware id kept: block, remove", LINK_KEYS_HARDWARE, LINK_KEYS_KEPT, "block,remove"},
            {"the modem's key: a remove asked at the terminal", LINK_KEYS_MODEM, LINK_KEYS_KEPT, "remove!"},
        };

        for (positive at = 0; at < array_count(rows); at++)
        {
                p8 said[64];

                keys_actions_text(link_keys_offers(rows[at].kind, rows[at].state), said, sizeof said);
                keys_check(rows[at].what, string_equals((string_address)said, rows[at].said));
        }
        {
                p8 said[64];

                keys_actions_text(0, said, sizeof said);
                keys_check("nothing to do is said -", string_equals((string_address)said, "-"));
        }
}

//      A line as the command says it, read back as Settings reads it.
static fn keys_lines(void)
{
        keys_area area = {0};
        p8 line[384];
        struct settings_key_line key;

        keys_row_put(address_of area, "ae216c2ef5", "this-machine", "space-wizard", "on", "",
                     link_keys_offers(LINK_KEYS_THIS, LINK_KEYS_ON));
        keys_row_put(address_of area, "66687aadf8", "group", "lab", "on", "65b3eace",
                     link_keys_offers(LINK_KEYS_GROUP, LINK_KEYS_ON));
        keys_row_put(address_of area, "ba7816bf8f", "authorized", "laptop", "on",
                     "SHA256:47DEQpj8HBSa+/TImW+5JCeuQeRkm5NMpJWZG3hSuFU", KEYS_REMOVE);
        keys_row_put(address_of area, "0123456789", "machine", "", "blocked", "", 0);

        keys_row_line(area.row + 0, line, sizeof line);
        keys_check("this machine's line reads back: its id, kind, name, state and no fingerprint",
                   settings_keys_line((const char address_to)line, string_length((string_address)line), &key) &&
                       string_equals((string_address)key.id, "ae216c2ef5") &&
                       string_equals((string_address)key.kind, "this-machine") &&
                       string_equals((string_address)key.name, "space-wizard") && string_equals((string_address)key.state, "on") &&
                       string_equals((string_address)key.fingerprint, "-"));
        keys_check("this machine's line says disable, a remove asked at the terminal and export",
                   key.actions == (1u << SETTINGS_KEY_DISABLE | 1u << SETTINGS_KEY_REMOVE | 1u << SETTINGS_KEY_EXPORT) &&
                       key.gated == 1u << SETTINGS_KEY_REMOVE);
        keys_check("Settings offers this machine's off and export, and not the remove it cannot ask at a terminal",
                   settings_keys_offered(&key) == (1u << SETTINGS_KEY_DISABLE | 1u << SETTINGS_KEY_EXPORT));

        keys_row_line(area.row + 1, line, sizeof line);
        keys_check("a group's line reads back with its fingerprint, and offers remove and export",
                   settings_keys_line((const char address_to)line, string_length((string_address)line), &key) &&
                       string_equals((string_address)key.fingerprint, "65b3eace") &&
                       settings_keys_offered(&key) == (1u << SETTINGS_KEY_REMOVE | 1u << SETTINGS_KEY_EXPORT));

        keys_row_line(area.row + 2, line, sizeof line);
        keys_check("an ssh key's line keeps its fingerprint whole, and offers remove",
                   settings_keys_line((const char address_to)line, string_length((string_address)line), &key) &&
                       string_equals((string_address)key.fingerprint, "SHA256:47DEQpj8HBSa+/TImW+5JCeuQeRkm5NMpJWZG3hSuFU") &&
                       settings_keys_offered(&key) == 1u << SETTINGS_KEY_REMOVE);

        keys_row_line(area.row + 3, line, sizeof line);
        keys_check("a key with no name says -, and nothing to do is no action",
                   settings_keys_line((const char address_to)line, string_length((string_address)line), &key) &&
                       string_equals((string_address)key.name, "-") && !key.actions);

        keys_check("an area's line starts its area", settings_keys_area("waterlink: 4 keys", 17) == SETTINGS_KEYS_WATERLINK &&
                                                          settings_keys_area("trust: 0 keys", 13) == SETTINGS_KEYS_TRUST &&
                                                          settings_keys_area("other: no paired devices", 24) == SETTINGS_KEYS_OTHER);
        keys_check("the summary and a key's line start none",
                   settings_keys_area("keys 4: waterlink 4", 19) < 0 && settings_keys_area("  ae216c2ef5  group", 19) < 0);
        {
                static const char *const not_keys[] = {
                    "  ID          KIND          NAME               STATE    FINGERPRINT  ACTIONS",
                    "waterlink: 4 keys",
                    "      not heard since boot",
                    "  ae216c2ef5  group  lab  on  65b3eace",
                    "  ae216c2ef5  group  lab  on  65b3eace  remove  more",
                    "  xyz1234567  group  lab  on  65b3eace  remove",
                };

                for (positive at = 0; at < array_count(not_keys); at++)
                        keys_check("a line that is not a key's is not read as one",
                                   !settings_keys_line(not_keys[at], string_length((string_address)not_keys[at]), &key));
        }
        keys_area_free(address_of area);
}

b32 main(void)
{
        keys_ids();
        keys_states();
        keys_offers();
        keys_lines();
        string_format(keys_failed ? log_error : log, "keys_state: %p of %p rows hold\n", keys_rows - keys_failed, keys_rows);
        log_flush();
        return keys_failed ? 1 : 0;
}
