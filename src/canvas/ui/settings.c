/*
        The settings window on the compositor (a ui.c page front-end to /moonwater).
        Rows come from src/sh/registry.c; All commands is parsed from `moonwater help`;
        live feeds poll Wi-Fi, Bluetooth, Devices, Waterlink, Power, Time and Network.

            settings [-f FONT.ttf] [-b BOLD.ttf] [-m MOONWATER]

        Dawn Larsson - Apache-2.0 license
        github.com/dawnlarsson/moonwater
*/
#ifndef MOONWATER_CANVAS_SETTINGS
#define MOONWATER_CANVAS_SETTINGS

#include "../../sh/splash_mark.c"
#include "../../audio/state.c"
#include "../../audio/control.c"
#include "settings_state.h"

enum { SETTINGS_UNREAD = 0u, SETTINGS_READ = 1u, SETTINGS_ABSENT = 2u, SETTINGS_FAILED = 3u };
#define SETTINGS_VALUE 128
#define SETTINGS_TYPED 256
#define SETTINGS_SAID 262144
#define SETTINGS_STATUS 160
#define SETTINGS_WORDS 40
#define SETTINGS_WAIT_NS 20000000000ll
#define SETTINGS_FILTER 64
#define SETTINGS_GENERATED 128
#define SETTINGS_POOL 16384
#define SETTINGS_CARD 12288
#define SETTINGS_CARD_LINES 256
#define SETTINGS_PROBE 512
#define SETTINGS_LABEL_CUT 128
#define SETTINGS_TRY_SPAN 192
#define SETTINGS_LOGO_X0 14
#define SETTINGS_LOGO_Y0 74
#define SETTINGS_LOGO_SRC_W 292
#define SETTINGS_LOGO_SRC_H 44
#define SETTINGS_LOGO_W 172
#define SETTINGS_LOGO_ROW_H 44
#define SETTINGS_LOGO_MAX_W 576
#define SETTINGS_LOGO_MAX_H 96
#define SETTINGS_NONE 0xffffu
#define SETTINGS_WIDTH 700
#define SETTINGS_HEIGHT 520
#define SETTINGS_NAME_ROW 0
#define SETTINGS_NAME_MOST 31
#define SETTINGS_JOB_HELP -2
#define SETTINGS_JOB_FEED -3
#define SETTINGS_JOB_ACT -4
#define SETTINGS_JOB_IDENTIFY -5
#define SETTINGS_JOB_STARTUP -6 // the next of the person's changes to desktop startup (settings_startup_ask)
#define SETTINGS_ANY ((int)SETTINGS_ROWS)
#define SETTINGS_ALL_HEADER "All commands"
#define SETTINGS_EXTERNAL_HEADER "External devices"

enum { SETTINGS_FEED_ROWS = 1u, SETTINGS_FEED_WIFI, SETTINGS_FEED_DEVICES, SETTINGS_FEED_HARDWARE, SETTINGS_FEED_LINKS, SETTINGS_FEED_STARTUP,
       SETTINGS_FEED_KEYS, SETTINGS_FEED_AI };
#define SETTINGS_LISTS 7
#define SETTINGS_STARTUP_LIST 4  // the Boot group's: what the desktop starts with it (desktop startup), the person's to order
#define SETTINGS_KEYS_LIST 5     // the Security group's: every key the machine keeps, an area a section (moonwater keys)
#define SETTINGS_AI_LIST 6       // the AI group's: local AI servers, installed models, and AI apps discovered on this machine
#define SETTINGS_AI 18u          // an entry discovered for the AI group's list: name, kind, status and location
#define SETTINGS_AI_COLUMNS 4    // name, type, status, location
enum { SETTINGS_AI_ROUTE = 0, SETTINGS_AI_SERVERS = 1, SETTINGS_AI_PEERS = 2, SETTINGS_AI_EXTERNALS = 3, SETTINGS_AI_MODELS = 4, SETTINGS_AI_APPS = 5 };
#define SETTINGS_AI_MAX_ITEMS 128
#define SETTINGS_KEYS_COLUMNS 5  // a key's name, its kind, its id, its state and its fingerprint
#define SETTINGS_STARTUP_ORDER 1 // and its entries are one ordered group of the kit's (ui_row.order)
#define SETTINGS_STARTUP_COLUMNS 3   // a table as Waterlink's is: the program (or the command), its command, and a check that starts it
#define SETTINGS_STARTUP_ON_COLUMN 2
#define SETTINGS_LIST_STEP 0x040000 // sparse ID stride per dynamic live list (262,144 items/list)
#define SETTINGS_ITEM_LABEL 96
#define SETTINGS_FEED_WAIT_NS 8000000000ll
#define SETTINGS_ACT_WAIT_NS 60000000000ll
#define SETTINGS_WAIT_PAIR_NS 330000000000ll
#define SETTINGS_LIST 0x100000
#define SETTINGS_LIST_ID(list, at) (SETTINGS_LIST + (list) * SETTINGS_LIST_STEP + (at))
#define SETTINGS_SUB_BASE (SETTINGS_LIST + SETTINGS_LISTS * SETTINGS_LIST_STEP)
#define SETTINGS_ALL SETTINGS_SUB_BASE
enum {
        SETTINGS_ITEM_JOINED = 1u, SETTINGS_ITEM_SAVED = 2u, SETTINGS_ITEM_HEARD = 4u, SETTINGS_ITEM_OPEN = 8u,
        SETTINGS_ITEM_CANNOT = 16u, SETTINGS_ITEM_DRIVE = 32u, SETTINGS_ITEM_USB = 64u, SETTINGS_ITEM_DISK = 128u,
};
enum { SETTINGS_WHERE_INTERNAL = 0, SETTINGS_WHERE_EXTERNAL = 1, SETTINGS_WHERE_SD = 2, SETTINGS_WHERE_NONE = 3 };
#define SETTINGS_SEGMENTS 33
#define SETTINGS_STATE 24
#define SETTINGS_PORT_ROOM 24
#define SETTINGS_SIZE_TEXT 16
#define SETTINGS_SEGMENT_NAME 40
#define SETTINGS_ALIGNMENT 1048576ull

struct settings_change { int row; char value[SETTINGS_TYPED]; };

struct settings_feed
{
        const char address_to group, address_to owner, address_to read[3], address_to heading;
        unsigned short every;
        unsigned char kind;
};

static const struct settings_feed settings_feeds[] = {
    {"Wi-Fi", "Wi-Fi", {"wifi"}, "In range and saved", 2000, SETTINGS_FEED_WIFI},
    {"Bluetooth", "Bluetooth", {"bluetooth"}, "Remembered devices", 3000, SETTINGS_FEED_DEVICES},
    {"Devices", null, {"device", "list"}, "Internal storage", 3000, SETTINGS_FEED_HARDWARE},
    {"Waterlink", "Waterlink", {"link"}, "Linked machines", 500, SETTINGS_FEED_LINKS},
    {"Boot", null, {"desktop", "startup"}, "Programs started with the desktop", 3000, SETTINGS_FEED_STARTUP},
    {"Security", "Keys", {"keys"}, "Keys", 3000, SETTINGS_FEED_KEYS},
    {"AI", null, {null}, "Local AI servers", 5000, SETTINGS_FEED_AI},
    {"Power", null, {null}, null, 2000, SETTINGS_FEED_ROWS},
    {"Time", null, {null}, null, 1000, SETTINGS_FEED_ROWS},
    {"Network", null, {null}, null, 2000, SETTINGS_FEED_ROWS},
    {"SSH", null, {null}, null, 3000, SETTINGS_FEED_ROWS}, // the server's switch read again: whether it still runs (registry.c's down)
};
#define SETTINGS_FEEDS (sizeof(settings_feeds) / sizeof(settings_feeds[0]))

struct settings_drive
{
        unsigned char role[SETTINGS_SEGMENTS];
        unsigned long long bytes[SETTINGS_SEGMENTS];
        char name[SETTINGS_SEGMENTS][SETTINGS_SEGMENT_NAME];
};

struct settings_item
{
        char label[SETTINGS_ITEM_LABEL], security[12], state[SETTINGS_STATE], port[SETTINGS_PORT_ROOM], size[SETTINGS_SIZE_TEXT], access[48], detail[SETTINGS_ITEM_LABEL];
        char link_addr[64], link_rtt[24], link_up[24], link_down[24], link_group[32];
        signed short dbm;
        unsigned char bars, flags, kind, where, segment_count, link_state;
        unsigned short grants, segment_more;
        int drive_idx;
        // A startup entry's (SETTINGS_STARTUP): where its line is in settings.startup_text, whole and ended by a 0, and the registry's
        // entry its app's id names (ui_apps, -1 none: a command, or an app that is not installed now).
        positive line_at;
        int app;
        unsigned char address_to segment_role;
        unsigned long long address_to segment_bytes, total;
        char (address_to segment_name)[SETTINGS_SEGMENT_NAME];
};

struct settings_ink { const char address_to name, address_to colour; };

static const struct settings_ink settings_inks[] = {
    {"default", "1e1e1e"}, {"black", "000000"}, {"dark-grey", "3a3a3c"}, {"slate", "334155"}, {"midnight-blue", "101935"},
    {"forest", "163a26"}, {"plum", "3b1f4a"}, {"light-grey", "d4d4d8"}, {"white", "ffffff"},
};
static const struct settings_ink settings_accents[] = {
    {"white", "ffffff"}, {"amber", "ff8800"}, {"blue", "2563eb"}, {"green", "16a34a"}, {"violet", "7c3aed"}, {"rose", "e11d48"}, {"graphite", "52525b"},
};

static const struct settings_ink address_to settings_ink_find(const struct settings_row address_to row, const char address_to text, b32 by_colour)
{
        b32 accent = row->path && string_equals((string_address)row->path, (string_address)SETTING_ACCENT_PATH);
        const struct settings_ink address_to table = accent ? settings_accents : settings_inks;
        positive count = accent ? sizeof(settings_accents) / sizeof(settings_accents[0]) : sizeof(settings_inks) / sizeof(settings_inks[0]);
        for (positive at = 0; at < count; at++)
                if (string_equals((string_address)text, (string_address)(by_colour ? table[at].colour : table[at].name)))
                        return &table[at];
        return null;
}

#define SETTINGS_UNREAD_WORDS ((sizeof(settings_rows) / sizeof(settings_rows[0]) + 63) / 64)
_Static_assert(sizeof(settings_rows) / sizeof(settings_rows[0]) <= 64 * SETTINGS_UNREAD_WORDS, "the rows to ask fit their words");

static const char address_to const settings_asks[][3] = {
    {"wipe"}, {"install"}, {"setup", "install"}, {"setup", "update"}, {"setup", "use"}, {"setup", "rollback"}, {"sleep"},
    {"hibernate"}, {"bios", "reboot"}, {"desktop", "start"}, {"desktop", "rest"}, {"desktop", "off"}, {"link", "remove"},
    {"link", "group", "leave"}, {"wifi", "remove"}, {"bluetooth", "remove"}, {"cpu", "offline"}, {"init", "remove"}, {"exit", "remove"},
    {"keys", "waterlink", "remove"}, {"keys", "ssh", "remove"}, {"keys", "trust", "remove"}, {"keys", "other", "remove"},
};

/* ---- model & string helpers ---- */

static fn settings_slice(char address_to into, positive room, const char address_to text, positive size) { positive t = size >= room ? room - 1 : size; memory_copy(into, text, t); into[t] = 0; }
static positive settings_cat(char address_to into, positive room, positive at, const char address_to text) { for (positive n = 0; text[n] && at + 1 < room; n++) into[at++] = text[n]; into[at] = 0; return at; }
static positive settings_cat_sep(char address_to into, positive room, positive at, const char address_to sep, const char address_to part) { return !part || !part[0] ? at : settings_cat(into, room, at ? settings_cat(into, room, at, sep) : 0, part); }

static positive settings_cat_num(char address_to into, positive room, positive at, long value)
{
        char digits[24];
        unsigned long mag = value < 0 ? (unsigned long)(-(value + 1)) + 1 : (unsigned long)value;
        if (value < 0) at = settings_cat(into, room, at, "-");
        digits[positive_into((p8 address_to)digits, (positive)mag)] = 0;
        return settings_cat(into, room, at, digits);
}

static positive settings_keep(const char address_to said, positive length, positive address_to at, char address_to into, positive room)
{
        positive made = 0;
        while (*at < length && said[*at] != '\n')
        {
                char c = said[(*at)++];
                if (c == '\t') c = ' ';
                if (c == 0x1b)
                {
                        if (*at < length && said[*at] == '[')
                                for ((*at)++; *at < length && said[*at] != '\n' && (said[*at] < 0x40 || said[*at] > 0x7e); (*at)++) ;
                        *at += *at < length && said[*at] != '\n';
                        continue;
                }
                if ((unsigned char)c >= ' ' && c != 0x7f && made + 1 < room) into[made++] = c;
        }
        *at += *at < length, into[made] = 0;
        return made;
}

static positive settings_label_length(const char address_to line, positive length) { positive rest = length; return (positive)(ui_strip_verb_prefix(line, &rest) - line); }

static positive settings_line(const char address_to said, positive length, positive address_to at, char address_to into, positive room)
{
        positive made = settings_keep(said, length, at, into, room), skip = settings_label_length(into, made);
        while (skip < made && into[skip] == ' ') skip++;
        if (skip) memory_copy(into, into + skip, made - skip + 1);
        return made - skip;
}

static positive settings_find(const char address_to line, positive length, const char address_to key)
{
        positive size = string_length((string_address)key);
        for (positive at = 0; at + size <= length; at++)
                if ((!at || line[at - 1] == ' ' || line[at - 1] == ';') && !memory_compare(line + at, key, size)) return at;
        return length;
}

static positive settings_unquoted(const char address_to line, positive length)
{
        for (positive at = 0; at + 2 < length; at++)
                if (line[at] == ';' && line[at + 1] == ' ' && line[at + 2] == '"') return at;
        return length;
}

static b32 settings_lacks(const char address_to line, positive length, const struct settings_row address_to row)
{
        return settings_find(line, length, "this machine has no") < length || settings_find(line, length, "no wireless hardware") < length ||
               (settings_find(line, length, "this battery has no") < length && !(row->key && row->key[0] && settings_find(line, length, row->key) < length));
}

static unsigned int settings_parse(const struct settings_row address_to row, const char address_to said, positive length, char address_to value, positive room)
{
        char line[SETTINGS_STATUS];
        positive at = 0, found = 0;
        b32 absent = false;
        value[0] = 0;
        while (at < length)
        {
                positive size = settings_line(said, length, &at, line, sizeof(line));
                if (!size) continue;
                absent |= settings_lacks(line, settings_unquoted(line, size), row);
                for (positive which = 0; which < 2 && !found; which++)
                {
                        const char address_to key = which ? row->also : row->key;
                        positive where, start, stop;
                        if (!key || (where = key[0] ? settings_find(line, size, key) : 0) >= size) continue;
                        for (start = where + string_length((string_address)key); start < size && line[start] == ' '; start++) ;
                        for (stop = start; stop < size && (!row->stop || line[stop] != row->stop) &&
                                           ((row->flags & SETTINGS_LINE) || (line[stop] != ' ' && line[stop] != ',' && line[stop] != ';' && line[stop] != '(')); stop++) ;
                        while (stop > start && line[stop - 1] == ' ') stop--;
                        if (stop > start) settings_slice(value, room, line + start, stop - start), found = 1;
                }
        }
        if (found && row->kind == SETTINGS_SWITCH && row->lacks && !string_equals((string_address)value, (string_address) "on") && !string_equals((string_address)value, (string_address) "off"))
                absent = true;
        return absent ? SETTINGS_ABSENT : found ? SETTINGS_READ : row->lacks ? SETTINGS_ABSENT : SETTINGS_FAILED;
}

static unsigned int settings_battery(string_address chosen, char address_to value, positive room)
{
        static const struct { unsigned char state; unsigned int text; } charge_words[] = {
            {BATTERY_CHARGING, LANGUAGE_settings_battery_charging}, {BATTERY_DISCHARGING, LANGUAGE_settings_battery_discharging},
            {BATTERY_FULL, LANGUAGE_settings_battery_full}, {BATTERY_NOT_CHARGING, LANGUAGE_settings_battery_idle},
        };
        struct battery_state battery;
        value[0] = 0;
        if (chosen && string_equals(chosen, (string_address) "none")) return SETTINGS_ABSENT;
        if (!chosen || !chosen[0] || string_equals(chosen, (string_address) "auto") || !battery_read(chosen, &battery)) battery_read(null, &battery);
        if (!battery.present) return SETTINGS_ABSENT;
        if (battery.percent < 0) string_copy_bounded((string_address)value, (string_address)WORDS(settings_unknown), room);
        else language_format(value, room, WORDS(settings_percent), (long)battery.percent);
        for (positive k = 0; k < sizeof(charge_words) / sizeof(charge_words[0]); k++)
                if (battery.charging == charge_words[k].state) string_append_bounded((string_address)value, (string_address)language_text(charge_words[k].text), room);
        return SETTINGS_READ;
}

static const char address_to settings_battery_choice(void);

// The battery the Battery row reads, picked the way that row picks it: the chosen one, else the first present; false when there is none.
static b32 settings_battery_pick(struct battery_state address_to battery)
{
        string_address chosen = (string_address)settings_battery_choice();

        if (chosen && string_equals(chosen, (string_address) "none"))
                return false;
        if (!chosen || !chosen[0] || string_equals(chosen, (string_address) "auto") || !battery_read(chosen, battery))
                battery_read(null, battery);
        return battery->present;
}

// The battery's time left, or the time to full while it charges, from the kernel's energy and power.
static unsigned int settings_battery_time(char address_to value, positive room)
{
        struct battery_state battery;
        int minutes;
        value[0] = 0;
        if (!settings_battery_pick(&battery))
                return SETTINGS_ABSENT;
        minutes = battery.charging == BATTERY_CHARGING ? battery_minutes_full((string_address)battery.name) : battery_minutes((string_address)battery.name);
        if (minutes < 0)
                return string_copy_bounded((string_address)value, (string_address)WORDS(settings_unknown), room), SETTINGS_READ;
        if (battery.charging == BATTERY_CHARGING)
                language_format(value, room, WORDS(settings_battery_to_full), (long)(minutes / 60), (long)(minutes % 60));
        else
                language_format(value, room, WORDS(settings_battery_left), (long)(minutes / 60), (long)(minutes % 60));
        return SETTINGS_READ;
}

// The health the kernel reports, and the full charge as a share of the design's.
static unsigned int settings_battery_health(char address_to value, positive room)
{
        struct battery_state battery;
        p8 word[32];
        char percent[64];
        bipolar got;
        int share;
        value[0] = 0;
        if (!settings_battery_pick(&battery))
                return SETTINGS_ABSENT;
        got = battery_word((string_address)battery.name, "/health", word, sizeof(word));
        if (got > 0)
                string_copy_bounded((string_address)value, (string_address)word, room);
        share = battery_health_percent((string_address)battery.name);
        if (share >= 0)
        {
                language_format(percent, sizeof(percent), WORDS(settings_battery_design), (long)share);
                string_append_bounded((string_address)value, (string_address)(got > 0 ? ", " : ""), room);
                string_append_bounded((string_address)value, (string_address)percent, room);
        }
        return value[0] ? SETTINGS_READ : (string_copy_bounded((string_address)value, (string_address)WORDS(settings_unknown), room), SETTINGS_READ);
}

// A row a machine has no thing for is not listed at all: a PC has no vibration motor, no notification LED and no battery to read.
static b32 settings_row_absent(int row)
{
        const char address_to label;
        if (row < 0 || row >= SETTINGS_ROWS || !settings_rows[row].label)
                return false;
        label = settings_rows[row].label;
        if (string_equals((string_address)label, (string_address) "Touch vibration"))
                return !feedback_vibrate_present();
        if (string_equals((string_address)label, (string_address) "Notification light"))
                return !feedback_light_present();
        if (string_equals((string_address)label, (string_address) "Battery time") || string_equals((string_address)label, (string_address) "Battery health") ||
            string_equals((string_address)label, (string_address) "Low battery notice") || string_equals((string_address)label, (string_address) "Very low battery notice"))
        {
                struct battery_state battery;
                return !battery_read(null, &battery) || !battery.present;
        }
        return false;
}

static unsigned int settings_read(const struct settings_row address_to row, const char address_to said, positive length, char address_to value, positive room, b32 failed)
{
        unsigned int state;
        if (row->label && string_equals((string_address)row->label, (string_address) "Battery"))
                return settings_battery((string_address)settings_battery_choice(), value, room);
        if (row->label && string_equals((string_address)row->label, (string_address) "Battery time"))
                return settings_battery_time(value, room);
        if (row->label && string_equals((string_address)row->label, (string_address) "Battery health"))
                return settings_battery_health(value, room);
        state = settings_parse(row, said, length, value, room);
        if (state == SETTINGS_READ && (row->flags & SETTINGS_INK) && value[0] == '#')
        {
                const struct settings_ink address_to ink = settings_ink_find(row, value + 1, true);
                if (ink) string_copy_bounded((string_address)value, (string_address)ink->name, room);
        }
        return state == SETTINGS_ABSENT && failed && !length ? SETTINGS_FAILED : state;
}

static b32 settings_word(const char address_to words, positive index, char address_to into, positive room)
{
        while (words && *words)
        {
                positive size = (positive)(string_first_of_or_end((string_address)words, ' ') - (string_address)words);
                if (!index--) return settings_slice(into, room, words, size), true;
                words += size + (words[size] == ' ');
        }
        return false;
}

static int settings_slider_step(const struct settings_row address_to row) { return row->high - row->low >= 100 ? 5 : 1; }

static fn settings_next(const struct settings_row address_to row, const char address_to value, int way, char address_to into, positive room)
{
        into[0] = 0;
        if (row->kind == SETTINGS_SWITCH)
                string_copy_bounded((string_address)into, (string_address)(way > 1 ? "on" : way < -1 ? "off" : string_equals((string_address)value, (string_address) "on") ? "off" : "on"), room);
        else if (row->kind == SETTINGS_STEP)
                settings_word(row->choices, way > 0 ? 1 : 0, into, room);
}

static positive settings_tokens(const char address_to text, char address_to buffer, positive size, string_address address_to words, positive count, positive room)
{
        positive used = 0;
        while (*text)
        {
                char quote = 0;
                while (*text == ' ') text++;
                if (!*text) break;
                if (*text == '"' || *text == '\'') quote = *text++;
                if (count + 1 >= room) return 0;
                words[count++] = (string_address)buffer + used;
                while (*text && (quote ? *text != quote : *text != ' '))
                {
                        if (used + 1 >= size) return 0;
                        buffer[used++] = *text++;
                }
                text += quote && *text == quote;
                if (used + 1 >= size) return 0;
                buffer[used++] = 0;
        }
        words[count] = null;
        return count;
}

/* ---- program state ---- */

struct settings_generic { unsigned short command, text; unsigned char verb; };

struct settings_map
{
        int display, sent_x[WINDOWS_OUTPUTS], sent_y[WINDOWS_OUTPUTS], shown_x[WINDOWS_OUTPUTS], shown_y[WINDOWS_OUTPUTS], wall_w[WINDOWS_OUTPUTS], wall_h[WINDOWS_OUTPUTS];
        b32 keys, sent;
        positive sent_at;
        unsigned int sent_count, shown, wall_key[WINDOWS_OUTPUTS];
        struct ui_graph graph;
        struct ui_graph_node node[WINDOWS_OUTPUTS];
        char number[WINDOWS_OUTPUTS][4], size[WINDOWS_OUTPUTS][32], shown_name[WINDOWS_OUTPUTS][WINDOWS_OUTPUT_NAME];
        struct ui_rect panel;
        struct ui_control identify, fit;
};

#define SETTINGS_WALL_W 192
#define SETTINGS_WALL_H 192
#define SETTINGS_WALL_BYTES ((positive)SETTINGS_WALL_W * SETTINGS_WALL_H * sizeof(unsigned int))
static unsigned int address_to settings_wall_pixels[WINDOWS_OUTPUTS];

static struct
{
        struct window_row own;
        struct ui ui;
        string_address moonwater;
        char value[SETTINGS_ROWS][SETTINGS_VALUE];
        unsigned char state[SETTINGS_ROWS];
        struct settings_generic generic[SETTINGS_GENERATED];
        positive generic_count, pool_used, feed_due, battery_menu_count, unread[SETTINGS_UNREAD_WORDS], queue_room, queued;
        // The switches turned and not read back yet (settings_turning): a bit a row, as unread is, and where each goes (its turning_on bit).
        // A switch that starts something read on and not running (down: shown off, settings_runs), and one whose turn's verb failed.
        positive turning[SETTINGS_UNREAD_WORDS], turning_on[SETTINGS_UNREAD_WORDS], down[SETTINGS_UNREAD_WORDS], refused[SETTINGS_UNREAD_WORDS];
        unsigned int last_text, least_key, ground;
        b32 truncated, filter_open, focused, hand, job_sets, told;
        int help, feed_list, width, height, least_w, least_h, job;
        int item_count[SETTINGS_LISTS];
        struct settings_item address_to item[SETTINGS_LISTS];
        positive item_room[SETTINGS_LISTS];
        struct settings_drive address_to drive;
        positive drive_room, drive_count;
        char forget[SETTINGS_ITEM_LABEL], joining[SETTINGS_ITEM_LABEL], head[SETTINGS_VALUE], accents[SETTINGS_VALUE], edit_from[SETTINGS_VALUE], status[SETTINGS_STATUS], card_title[SETTINGS_STATUS], job_value[SETTINGS_TYPED];
        struct ui_page page;
        struct ui_list list;
        struct ui_scroll card;
        struct battery_name battery_menu[BATTERY_LIST];
        struct ui_text filter_edit, edit;
        struct ui_popup popup;
        struct ui_lines card_text;
        struct ui_confirm confirm;
        struct ui_job runner;
        struct settings_change address_to queue;
        struct settings_map map;
        // The startup list's lines (settings_feed_startup) and the person's changes to it that wait for the runner (settings_startup_ask),
        // each grown as it fills: nothing cuts an entry or a command line typed.
        char address_to startup_text, address_to startup_jobs;
        positive startup_used, startup_room, startup_jobs_used, startup_jobs_room;
        int ways; // the add row (plus one) whose ways are the menu open (ui_list_ways), 0 none
        // The program picker (launcher -p) while it is up: its pid, the read end of its output and the line it says, grown as it comes.
        bipolar picker;
        int picker_out;
        char address_to picked;
        positive picked_used, picked_room;
        // What the picker is up for (SETTINGS_PICK_*), and for a key's export its area and id.
        int pick_purpose;
        char pick_area[16], pick_id[16];
} settings;

static struct settings_large
{
        char said[SETTINGS_SAID], pool[SETTINGS_POOL], card[SETTINGS_CARD], split[SETTINGS_TYPED * 2], label_cut[SETTINGS_ROWS][SETTINGS_LABEL_CUT];
        unsigned short card_at[SETTINGS_CARD_LINES], card_size[SETTINGS_CARD_LINES];
        struct ui_columns columns[SETTINGS_LISTS];
        struct ui_view view;
        unsigned char try_cover[2][SETTINGS_TRY_SPAN * SETTINGS_TRY_SPAN], logo_cover[SETTINGS_LOGO_MAX_W * SETTINGS_LOGO_MAX_H];
} address_to settings_large;

static void address_to settings_alloc_pages(positive bytes) { long m = ui_map((bytes + 4095) & ~(positive)4095); return m < 0 && m > -4096 ? null : (void address_to)m; }
static b32 settings_map(void) { return settings_large || (settings_large = (struct settings_large address_to)settings_alloc_pages(sizeof(struct settings_large))) != null; }
static fn settings_changed(int top, int bottom) { ui_page_damage(&settings.page, top, bottom); }

/* ---- issue board, GPU sample, fold springs & sub-rows ---- */

static int settings_section_start(int row);
static fn settings_rebuild(void);
static fn settings_sort_runs(void);
static fn settings_say(string_address text);
static unsigned int settings_copy_serial; // the table's clipboard serial when a row's menu opened: a copy that took moves it
// A copy's word: copied when the clipboard took it, and that it could not be copied when it did not (the window has no clipboard to put it on).
static fn settings_offered(b32 taken)
{
        settings_say(taken ? (string_address)WORDS(settings_copied) : (string_address)WORDS(settings_copy_failed));
}
static struct settings_item address_to settings_item(int row);

enum { SETTINGS_TRY_REPEAT = 0, SETTINGS_TRY_CLICK = 1, SETTINGS_TRY_POINTER = 2, SETTINGS_TRIES = 3 };
#define SETTINGS_TRY 0x300000
enum { SETTINGS_ABOUT_BRAND = 0, SETTINGS_ABOUT_DISCORD = 1, SETTINGS_ABOUT_GITHUB = 2, SETTINGS_ABOUT_COUNT = 3 };
#define SETTINGS_ABOUT (SETTINGS_TRY + SETTINGS_TRIES)
#define SETTINGS_LIST_IDS (SETTINGS_ABOUT + SETTINGS_ABOUT_COUNT)
#define SETTINGS_SUB_TEXT 240
#define SETTINGS_BOARD_NS 1000000000ll
#define SETTINGS_REAP_NS 10000000ll
#define SETTINGS_LEFT_NS 2000000000ll
#define SETTINGS_LEFT 8
#define SETTINGS_GPU_SAMPLES 10
#define SETTINGS_METRIC_NS 10000000000ll
enum { SETTINGS_SUB_COPY = 0u, SETTINGS_SUB_DISMISS_ALL = 1u, SETTINGS_SUB_PARTITIONS = 2u, SETTINGS_SUB_PARTITION = 3u, SETTINGS_SUB_LINK_GRANT = 4u, SETTINGS_SUB_LINK_INFO = 5u,
       SETTINGS_SUB_ALARM = 6u }; // a line of the banner at the page's top (settings_state.h's alarms): its code the alarm's place
#define SETTINGS_ALARM_SECTION -2 // the banner's lines are a section of their own, with no header
// The banner (settings_state.h): what stands, grown as it fills; laid again when what it shows changed (settings_alarm_end).
static struct settings_alarm address_to settings_alarm_list;
static positive settings_alarm_count, settings_alarm_room;
static int settings_alarm_changed;
static const char address_to settings_label_shown(int row);
static fn settings_alarm_board(void);
static positive settings_said_line(char address_to line, positive room, b32 last);
static int settings_feed_of_group(void);
// The cast engine's three (src/waterlink/cast.c) come last: each is off for every machine until it is turned on here or with
// `moonwater link allow NAME screen` (mic, speakers). The masks of them are a byte: eight grants at most.
// Each has its column's title in the table of machines linked (column), so a grant added has its title with it.
#define SETTINGS_LINK_GRANTS 9
static const struct { const char address_to word; unsigned int label, note, column; } settings_link_grants[SETTINGS_LINK_GRANTS] = {
    {"files",    LANGUAGE_settings_link_files,    LANGUAGE_settings_link_files_about,    LANGUAGE_settings_column_files},
    {"run",      LANGUAGE_settings_link_run,      LANGUAGE_settings_link_run_about,      LANGUAGE_settings_column_run},
    {"shell",    LANGUAGE_settings_link_shell,    LANGUAGE_settings_link_shell_about,    LANGUAGE_settings_column_shell},
    {"log",      LANGUAGE_settings_link_log,      LANGUAGE_settings_link_log_about,      LANGUAGE_settings_column_log},
    {"input",    LANGUAGE_settings_link_input,    LANGUAGE_settings_link_input_about,    LANGUAGE_settings_column_input},
    {"screen",   LANGUAGE_settings_link_screen,   LANGUAGE_settings_link_screen_about,   LANGUAGE_settings_column_screen},
    {"mic",      LANGUAGE_settings_link_mic,      LANGUAGE_settings_link_mic_about,      LANGUAGE_settings_column_mic},
    {"speakers", LANGUAGE_settings_link_speakers, LANGUAGE_settings_link_speakers_about, LANGUAGE_settings_column_speakers},
    {"ai",       0,                               0,                                     0},
};
#define SETTINGS_LINK_GRANT_W 52 // logical pixels a grant's column is given while its words are not measured yet
_Static_assert(SETTINGS_LINK_GRANTS <= 16, "a machine's grants fit in an unsigned short");
// A machine linked is a row of columns: its name, its address, latency, the packets sent (Up) and received (Down) and its group, and from
// SETTINGS_LINK_GRANT_COLUMN a check of each grant in the order above. No fold: all it says is in its row, and its state is its dot
// (online) and its words (an offline one dim).
#define SETTINGS_LINK_UP_COLUMN 3
#define SETTINGS_LINK_DOWN_COLUMN 4
#define SETTINGS_LINK_GROUP_COLUMN 5
#define SETTINGS_LINK_ON_COLUMN 6 // the machine switched on or off (moonwater link on|off NAME), a check before its grants
#define SETTINGS_LINK_GRANT_COLUMN 7
#define SETTINGS_LINK_COLUMNS (SETTINGS_LINK_GRANT_COLUMN + SETTINGS_LINK_GRANTS)
_Static_assert(SETTINGS_LINK_COLUMNS <= UI_COLUMNS_MOST, "a machine linked's columns are the kit's at most");
// What a linked machine's state says, by the item's link_state (0 says none): the words of the language taken, said when the row is drawn.
enum { SETTINGS_LINK_ONLINE = 1, SETTINGS_LINK_OFFLINE = 2, SETTINGS_LINK_MISMATCH = 3, SETTINGS_LINK_SWITCHED_OFF = 4 };
static const unsigned int settings_link_states[] = {0, LANGUAGE_settings_link_online, LANGUAGE_settings_link_offline, LANGUAGE_settings_link_mismatch,
                                                     LANGUAGE_settings_link_switched_off};
#define SETTINGS_PART_FREE -1
#define SETTINGS_PART_MORE -2

struct settings_sub
{
        int section, owner, part;
        b32 detail;
        const char address_to words;
        unsigned int code, action;
        char text[SETTINGS_SUB_TEXT];
};
static fn settings_part_describe(const struct settings_sub address_to sub, struct ui_row address_to row);

static struct settings_sub address_to settings_sub;
static positive settings_sub_room;
static int settings_sub_count, settings_sub_owner, settings_sub_cut;
static struct windows_issues settings_board;
static positive settings_board_due, settings_metric_at;
static char settings_status[SETTINGS_SUB_TEXT], settings_metric_line[SETTINGS_SUB_TEXT], settings_metric_shown[SETTINGS_SUB_TEXT], settings_notices_text[SETTINGS_SUB_TEXT];
static unsigned int settings_gpu_status = WINDOWS_GPU_STATUS_NOT, settings_gpu_at, settings_gpu_drawn, settings_gpu_processor, settings_gpu_shown_total, settings_gpu_key = 0xffffffffu;
static unsigned int settings_gpu_ring_drawn[SETTINGS_GPU_SAMPLES], settings_gpu_ring_processor[SETTINGS_GPU_SAMPLES];
static char (address_to settings_drives_open)[SETTINGS_ITEM_LABEL];
static positive settings_drives_open_room;
static char (address_to settings_links_open)[SETTINGS_ITEM_LABEL];
static positive settings_links_open_room;
static unsigned short settings_link_global_grants = (1u << SETTINGS_LINK_GRANTS) - 1;

/* The folds are the kit's (ui_list_fold): it keeps a key's open state and share, below UI_LIST_FOLD_MOST. A fold's share is applied by the
   kit to the row whose id is the key, so Settings' folds are keys that no row has: the lines under a row (its children) fold on the key of the
   row, and the row keeps its own height. A row's key is SETTINGS_FOLD_ROW_AT + its id, a drive's SETTINGS_FOLD_DRIVE_AT + its index, a link's
   SETTINGS_FOLD_LINK_AT + its index (the first 64 of each). */
static int settings_domain_of(int id, int address_to offset);
#define SETTINGS_FOLD_ROW_AT 600
#define SETTINGS_FOLD_DRIVE_AT (SETTINGS_FOLD_ROW_AT + SETTINGS_ANY)
#define SETTINGS_FOLD_LINK_AT (SETTINGS_FOLD_DRIVE_AT + 64)
_Static_assert(SETTINGS_ANY + 128 <= SETTINGS_FOLD_ROW_AT, "the command rows' ids stay below the fold keys");
_Static_assert(SETTINGS_FOLD_LINK_AT + 64 <= UI_LIST_FOLD_MOST, "the fold keys fit the list's folds");

static int settings_fold_key(int row);
static b32 settings_exp_get(int row) { int key = settings_fold_key(row); return key >= 0 && ui_list_folded(&settings.list, key); }
// A row's share of its fold (the kit's, which animates it), or its open state where the kit has no share yet.
static b64 settings_fold_reveal(int row)
{
        int key = settings_fold_key(row);
        b64 share = key >= 0 ? ui_list_fold_share(&settings.list, key) : -1;
        return share >= 0 ? share : settings_exp_get(row) ? UI_ONE : 0;
}
// The chevron's turn while the fold moves (ui_row.turn), or -1 where the kit does not fold the row.
static b64 settings_fold_turn(int row)
{
        int key = settings_fold_key(row);
        return key >= 0 ? ui_list_fold_share(&settings.list, key) : -1;
}
// The lines under a row are listed while the row is open or its lines are still folding shut.
static b32 settings_lines_listed(int row) { return settings_exp_get(row) || settings_fold_reveal(row) > 0; }

static b32 settings_key_of(int row, char address_to key, positive room)
{
        const struct settings_row address_to which = row >= 0 && row < SETTINGS_ANY ? &settings_rows[row] : null;
        positive at = 0;
        key[0] = 0;
        if (which && which->output == SETTINGS_OUT_NOTICES)
                return string_copy_bounded((string_address)key, (string_address)WINDOWS_KEY_NOTICES, room), true;
        if (!which || !which->read[0])
                return false;
        for (positive k = 0; k < SETTING_WORDS && which->read[k]; k++)
                at = settings_cat_sep(key, room, at, " ", which->read[k]);
        return true;
}

static b32 settings_always_open(int row) { return row >= 0 && row < SETTINGS_ANY && settings_rows[row].output == SETTINGS_OUT_NOTICES; }

static int settings_expander(int row)
{
        char key[WINDOWS_ISSUE_KEY];
        if (settings_always_open(row) || row < 0 || row >= SETTINGS_ANY || !settings_key_of(row, key, sizeof(key)))
                return 0;
        if (!windows_issues_worst(&settings_board, key, null) && !string_equals((string_address)key, (string_address)WINDOWS_KEY_GPU))
                return 0;
        return settings_exp_get(row) ? UI_ROW_EXPANDER_OPEN : UI_ROW_EXPANDER_SHUT;
}

/* One set of names that are open (a drive's or a link's, by name), kept in a grown array. */
static b32 settings_name_open(char (address_to set)[SETTINGS_ITEM_LABEL], positive room, const char address_to name)
{
        for (positive at = 0; at < room; at++)
                if (set[at][0] && string_equals((string_address)set[at], (string_address)name)) return true;
        return false;
}

static fn settings_name_keep(char (address_to address_to set)[SETTINGS_ITEM_LABEL], positive address_to room, const char address_to name, b32 open)
{
        positive free = *room;
        for (positive at = 0; at < *room; at++)
                if ((*set)[at][0] && string_equals((string_address)(*set)[at], (string_address)name)) (*set)[at][0] = 0;
        if (!open) return;
        for (positive at = *room; at-- > 0;) free = (*set)[at][0] ? free : at;
        if (free >= *room)
        {
                positive was = *room;
                if (!array_store_reserve(*set, *room, was, was + 1, 16))
                        return;
                memory_zero(*set + was, (*room - was) * sizeof((*set)[0]));
                free = was;
        }
        string_copy_bounded((string_address)(*set)[free], (string_address)name, sizeof((*set)[free]));
}

static b32 settings_drive_is_open(const char address_to name) { return settings_name_open(settings_drives_open, settings_drives_open_room, name); }
static fn settings_drive_keep(const char address_to name, b32 open) { settings_name_keep(&settings_drives_open, &settings_drives_open_room, name, open); }
static fn settings_link_keep(const char address_to name, b32 open) { settings_name_keep(&settings_links_open, &settings_links_open_room, name, open); }

static fn settings_toggle(int row)
{
        const struct settings_item address_to item = settings_item(row);
        int key = settings_fold_key(row);
        b32 open;
        if (key < 0 || (row >= SETTINGS_ANY && !(item && ((item->flags & (SETTINGS_ITEM_DRIVE | SETTINGS_ITEM_DISK)) || item->kind == SETTINGS_LINK))))
                return;
        open = !ui_list_folded(&settings.list, key);
        ui_list_fold(&settings.list, key, open);
        if (item && item->kind == SETTINGS_LINK)
                settings_link_keep(item->where == 0 ? "__this_machine__" : item->label, open);
        else if (item)
                settings_drive_keep(item->flags & SETTINGS_ITEM_DISK ? item->port : item->label, open);
        settings_rebuild();
}

static void settings_copy(int at) { if (at >= 0 && at < settings_sub_count) settings_offered(windows_clip_offer(&settings.own, WINDOWS_CLIP_CLIPBOARD, settings_sub[at].text, string_length((string_address)settings_sub[at].text)) == 0); }

static void settings_badge(int row, struct ui_row address_to out)
{
        char key[WINDOWS_ISSUE_KEY];
        unsigned int w;
        if (settings_key_of(row, key, sizeof(key)) && (w = windows_issues_worst(&settings_board, key, null)))
                out->badge = w == WINDOWS_ISSUE_ERROR ? UI_ROW_BADGE_ERROR : UI_ROW_BADGE_WARNING,
                out->badge_words = w == WINDOWS_ISSUE_ERROR ? WORDS(settings_badge_error) : WORDS(settings_badge_warning);
        // What the banner says of the row while it stands, dismissed or not: an error over a warning, as the board's.
        if ((w = settings_alarms_worst(settings_alarm_list, settings_alarm_count, row)) && out->badge != UI_ROW_BADGE_ERROR)
                out->badge = w > SETTINGS_ALARM_WARNING + 1u ? UI_ROW_BADGE_ERROR : UI_ROW_BADGE_WARNING,
                out->badge_words = out->badge == UI_ROW_BADGE_ERROR ? WORDS(settings_badge_error) : WORDS(settings_badge_warning);
}

static void settings_gpu_sample(void)
{
        struct windows address_to table = settings.own.table;
        unsigned int drawn = 0, processor = 0;
        if (!table)
                return;
        settings_gpu_ring_drawn[settings_gpu_at] = table->gpu_drawn >= settings_gpu_drawn ? table->gpu_drawn - settings_gpu_drawn : 0;
        settings_gpu_ring_processor[settings_gpu_at] = table->gpu_processor >= settings_gpu_processor ? table->gpu_processor - settings_gpu_processor : 0;
        settings_gpu_drawn = table->gpu_drawn, settings_gpu_processor = table->gpu_processor;
        settings_gpu_at = (settings_gpu_at + 1) % SETTINGS_GPU_SAMPLES;
        for (positive k = 0; k < SETTINGS_GPU_SAMPLES; k++)
                drawn += settings_gpu_ring_drawn[k], processor += settings_gpu_ring_processor[k];
        settings_gpu_status = windows_gpu_judge(table, settings_gpu_status, drawn, processor);
        settings_gpu_shown_total = drawn + processor;
        language_format(settings_metric_line, sizeof(settings_metric_line), WORDS(settings_metrics), (long)table->metric_card_mean, (long)table->metric_card_worst,
                        (long)table->metric_processor_mean, (long)table->metric_processor_worst, (long)table->metric_maps, (long)table->metric_wakes,
                        (long)table->metric_presents, (long)table->metric_lists);
        if (settings_gpu_status == WINDOWS_GPU_STATUS_OFF || settings_gpu_status == WINDOWS_GPU_STATUS_NONE)
                language_format(settings_status, sizeof(settings_status), settings_gpu_status == WINDOWS_GPU_STATUS_OFF ? WORDS(settings_status_off) : WORDS(settings_status_none));
        else if (!settings_gpu_shown_total)
                language_format(settings_status, sizeof(settings_status), WORDS(settings_status_waiting));
        else
                language_format(settings_status, sizeof(settings_status),
                                settings_gpu_status == WINDOWS_GPU_STATUS_IN_USE ? WORDS(settings_status_in_use)
                                : settings_gpu_status == WINDOWS_GPU_STATUS_PARTLY ? WORDS(settings_status_partly) : WORDS(settings_status_not),
                                (long)drawn, (long)settings_gpu_shown_total, (long)((unsigned long long)drawn * 100 / settings_gpu_shown_total));
        settings_gpu_key = settings_gpu_status;
        if (settings_gpu_status != WINDOWS_GPU_STATUS_OFF && settings_gpu_status != WINDOWS_GPU_STATUS_NONE && settings_gpu_shown_total)
                settings_gpu_key |= 1u << 8 | (unsigned int)((unsigned long long)drawn * 100 / settings_gpu_shown_total) << 9;
}

static int settings_sub_put(int section, b32 detail, const char address_to words, const char address_to text, int count)
{
        struct settings_sub address_to sub;
        if ((positive)settings_sub_count >= settings_sub_room)
                if (!array_store_reserve(settings_sub, settings_sub_room, (positive)settings_sub_count, (positive)settings_sub_count + 1, 32))
                        return count;
        if (!ui_list_add(&settings.list, SETTINGS_SUB_BASE + settings_sub_count))
                return count;
        sub = &settings_sub[settings_sub_count++];
        memory_zero(sub, sizeof(*sub));
        sub->section = section, sub->owner = settings_sub_owner;
        sub->detail = detail, sub->words = words;
        string_copy_bounded((string_address)sub->text, (string_address)text, sizeof(sub->text));
        return count + 1;
}

static int settings_sub_add(int section, b32 detail, const char address_to words, const char address_to text, unsigned int code, unsigned int action, int part, int count)
{
        int next = settings_sub_put(section, detail, words, text, count);
        if (next != count)
                settings_sub[settings_sub_count - 1].code = code, settings_sub[settings_sub_count - 1].action = action, settings_sub[settings_sub_count - 1].part = part;
        return next;
}

static const unsigned int settings_req_ids[] = {
    0, LANGUAGE_settings_req_node, LANGUAGE_settings_req_driver, LANGUAGE_settings_req_family, LANGUAGE_settings_issue_gpu_userptr,
    LANGUAGE_settings_req_context, LANGUAGE_settings_req_ring, LANGUAGE_settings_req_selftest, LANGUAGE_settings_req_udmabuf, LANGUAGE_settings_req_prime,
};

static const struct { unsigned int code, text; unsigned char fmt; } settings_issue_specs[] = {
    {WINDOWS_ISSUE_GPU_MAP, LANGUAGE_settings_issue_gpu_map, 2}, {WINDOWS_ISSUE_GPU_USERPTR, LANGUAGE_settings_issue_gpu_userptr, 0},
    {WINDOWS_ISSUE_GPU_REFUSED, LANGUAGE_settings_issue_gpu_refused, 4}, {WINDOWS_ISSUE_GPU_LISTS, LANGUAGE_settings_issue_gpu_lists, 0},
    {WINDOWS_ISSUE_GPU_COOLING, LANGUAGE_settings_issue_gpu_cooling, 1}, {WINDOWS_ISSUE_GPU_UNTRUSTED, LANGUAGE_settings_issue_gpu_untrusted, 1},
    {WINDOWS_ISSUE_GPU_FAMILY, LANGUAGE_settings_issue_gpu_family, 1}, {WINDOWS_ISSUE_GPU_FAULT, LANGUAGE_settings_issue_gpu_fault, 3},
    {WINDOWS_ISSUE_GPU_HUNG, LANGUAGE_settings_issue_gpu_hung, 0}, {WINDOWS_ISSUE_GPU_LOST, LANGUAGE_settings_issue_gpu_lost, 2},
    {WINDOWS_ISSUE_GPU_SCANOUT, LANGUAGE_settings_issue_gpu_scanout, 1}, {WINDOWS_ISSUE_AUDIO_OPEN, LANGUAGE_settings_issue_audio_open, 1},
    {WINDOWS_ISSUE_AUDIO_RATE, LANGUAGE_settings_issue_audio_rate, 2},
};

static void settings_issue_text(const struct windows_issue address_to issue, char address_to into, positive room)
{
        if (issue->code == WINDOWS_ISSUE_GPU_REQUIRES)
        {
                if (issue->a > 0 && issue->a < sizeof(settings_req_ids) / sizeof(settings_req_ids[0]))
                        language_format(into, room, language_text(settings_req_ids[issue->a]), issue->detail);
                else
                        language_format(into, room, WORDS(settings_issue_unknown), (long)issue->code);
                return;
        }
        if (issue->code == WINDOWS_ISSUE_PORTAL) // its detail the network's name, which the portal's prober says (taskbar_portal_look)
                return (void)language_format(into, room, issue->detail[0] ? language_of("%s asks you to sign in before the internet")
                                                                     : language_of("The network asks you to sign in before the internet"),
                                       issue->detail);
        if (windows_issue_kernel(issue->code) || issue->code == WINDOWS_ISSUE_RADIO || issue->code == WINDOWS_ISSUE_NOTIFICATION)
                return (void)string_copy_bounded((string_address)into, (string_address)issue->detail, room);
        for (positive at = 0; at < sizeof(settings_issue_specs) / sizeof(settings_issue_specs[0]); at++)
                if (settings_issue_specs[at].code == issue->code)
                {
                        const char address_to t = language_text(settings_issue_specs[at].text);
                        switch (settings_issue_specs[at].fmt)
                        {
                        case 0: language_format(into, room, t); return;
                        case 1: language_format(into, room, t, (long)issue->a); return;
                        case 2: language_format(into, room, t, (long)issue->a, (long)issue->b); return;
                        case 3: language_format(into, room, t, issue->detail); return;
                        case 4: language_format(into, room, t, (long)issue->a, issue->detail); return;
                        }
                }
        language_format(into, room, WORDS(settings_issue_unknown), (long)issue->code);
}

static int settings_sub_rows(int row, int count)
{
        char key[WINDOWS_ISSUE_KEY], text[SETTINGS_SUB_TEXT];
        const struct settings_row address_to which = row < SETTINGS_ANY ? &settings_rows[row] : null;
        int section;
        if (!settings_key_of(row, key, sizeof(key)) || (!settings_always_open(row) && (!settings_lines_listed(row) || !settings_expander(row))))
                return count;
        settings_sub_owner = row, section = settings_section_start(row);
        if (string_equals((string_address)key, (string_address)WINDOWS_KEY_GPU) && which && which->kind == SETTINGS_SWITCH)
                count = settings_sub_put(section, true, null, settings_metric_line, settings_sub_put(section, false, null, settings_status, count));
        for (int i = 0; i < WINDOWS_ISSUES; i++)
        {
                const struct windows_issue address_to issue = &settings_board.issue[i];
                if (!issue->used || !windows_issue_same(issue->key, key) || issue->code == WINDOWS_ISSUE_NOTIFICATION)
                        continue;
                settings_issue_text(issue, text, sizeof(text));
                count = settings_sub_add(section, false, issue->severity == WINDOWS_ISSUE_ERROR ? WORDS(settings_badge_error) : WORDS(settings_badge_warning),
                                         text, issue->code, SETTINGS_SUB_COPY, 0, count);
                if (issue->detail[0] && issue->code != WINDOWS_ISSUE_GPU_REQUIRES && (issue->code < WINDOWS_ISSUE_KERNEL_GPU || issue->code > WINDOWS_ISSUE_NOTIFICATION))
                        count = settings_sub_put(section, true, null, issue->detail, count);
        }
        if (which && which->output == SETTINGS_OUT_NOTICES && count > 0 && settings_sub_count > 0)
                count = settings_sub_add(section, false, null, WORDS(settings_notices_dismiss), 0, SETTINGS_SUB_DISMISS_ALL, 0, count);
        return count;
}

static fn settings_sub_describe(int at, struct ui_row address_to row)
{
        const struct settings_sub address_to sub = &settings_sub[at];
        if (sub->action == SETTINGS_SUB_PARTITIONS || sub->action == SETTINGS_SUB_PARTITION)
                return settings_part_describe(sub, row);
        // A line of the banner: the row it concerns, what stands in the verb's words under it, loud (the kit's alarm), and Dismiss. One
        // that blocks what the person turned on is ringed, the ring breathing while the window has the keys.
        if (sub->action == SETTINGS_SUB_ALARM)
        {
                const struct settings_alarm address_to a = sub->code < settings_alarm_count ? &settings_alarm_list[sub->code] : null;
                row->section = sub->section, row->label = a ? settings_label_shown(a->row) : sub->text, row->about = sub->text, row->reveal = UI_ONE;
                row->kind = UI_ROW_BUTTON, row->words = WORDS(settings_alarm_dismiss);
                row->alarm = !a || a->kind != SETTINGS_ALARM_BLOCKING ? UI_ROW_ALARM : settings.focused ? UI_ROW_ALARM_PULSE : UI_ROW_ALARM_RING;
                return;
        }
        if (sub->action == SETTINGS_SUB_LINK_INFO)
        {
                row->sub = 1, row->section = sub->section, row->label = sub->words, row->value = sub->text, row->dim = true;
                row->reveal = settings_fold_reveal(sub->owner);
                return;
        }
        if (sub->action == SETTINGS_SUB_LINK_GRANT && sub->part >= 0 && sub->part < SETTINGS_LINK_GRANTS)
        {
                const struct settings_item address_to item = settings_item(sub->owner);
                unsigned short bit = (unsigned short)(1u << sub->part);
                b32 global_on = (settings_link_global_grants & bit) != 0;
                const char address_to note = settings_link_grants[sub->part].note ? language_text(settings_link_grants[sub->part].note) : language_of("Route AI inference over Waterlink");
                row->sub = 1, row->section = sub->section, row->kind = UI_ROW_SWITCH;
                row->label = settings_link_grants[sub->part].label ? language_text(settings_link_grants[sub->part].label) : language_of("AI");
                if (item && item->where == 0)
                        row->note = note, row->on = global_on;
                else if (!global_on)
                        row->note = WORDS(settings_link_disabled), row->on = false, row->dim = true;
                else
                        row->note = note, row->on = item && (item->grants & bit) != 0;
                row->reveal = settings_fold_reveal(sub->owner);
                return;
        }
        row->sub = 1, row->section = sub->section, row->label = sub->text, row->value = sub->words, row->dim = sub->detail;
        row->reveal = sub->owner >= 0 && !settings_always_open(sub->owner) ? settings_fold_reveal(sub->owner) : UI_ONE;
}

static long settings_board_tick(void)
{
        positive now = (positive)ui_kit.now;
        struct windows_issues copy;
        unsigned int was = settings_gpu_key;
        if (!settings.own.table)
                return -1;
        if (settings_board_due && now < settings_board_due)
                return (long)(settings_board_due - now);
        settings_board_due = now + (positive)SETTINGS_BOARD_NS;
        if (!windows_issues_read(settings.own.table, &copy))
                return (long)SETTINGS_BOARD_NS;
        settings_gpu_sample();
        if (memory_compare(&copy, &settings_board, sizeof(copy)) || settings_gpu_key != was ||
            (!string_equals((string_address)settings_metric_shown, (string_address)settings_metric_line) && now - settings_metric_at >= (positive)SETTINGS_METRIC_NS))
                settings_board = copy, settings_metric_at = now, settings_rebuild();
        settings_alarm_board();
        return (long)SETTINGS_BOARD_NS;
}

/* ---- rows, domains, groups & filtering ---- */

enum settings_domain_kind { SETTINGS_DOM_NONE = -1, SETTINGS_DOM_ROW = 0, SETTINGS_DOM_COMMAND = 1, SETTINGS_DOM_LIST = 2, SETTINGS_DOM_SUB = 3, SETTINGS_DOM_TRY = 4, SETTINGS_DOM_ABOUT = 5 };

static int settings_domain_of(int id, int address_to offset)
{
        static const int stops[7] = {0, SETTINGS_ANY, SETTINGS_LIST, SETTINGS_SUB_BASE, SETTINGS_TRY, SETTINGS_ABOUT, SETTINGS_LIST_IDS};
        for (int k = 0; k < 6; k++)
                if (id >= stops[k] && id < stops[k + 1])
                        return offset ? (*offset = id - stops[k], k) : k;
        return offset ? (*offset = -1, SETTINGS_DOM_NONE) : SETTINGS_DOM_NONE;
}

static int settings_fold_key(int row)
{
        int offset, list, at;
        if (row >= 0 && row < SETTINGS_ANY)
                return SETTINGS_FOLD_ROW_AT + row;
        if (settings_domain_of(row, &offset) != SETTINGS_DOM_LIST)
                return -1;
        list = offset / SETTINGS_LIST_STEP, at = offset % SETTINGS_LIST_STEP;
        if (at >= 64)
                return -1;
        return list == 2 ? SETTINGS_FOLD_DRIVE_AT + at : list == 3 ? SETTINGS_FOLD_LINK_AT + at : -1;
}

static positive settings_rows_count(void) { return (positive)SETTINGS_ANY + 1 + settings.generic_count; }
static const struct settings_generic address_to settings_generic_of(int row) { int at; return settings_domain_of(row, &at) == SETTINGS_DOM_COMMAND && at > 0 ? &settings.generic[at - 1] : null; }
static int settings_list_of(int row) { int at; return settings_domain_of(row, &at) == SETTINGS_DOM_LIST ? at / SETTINGS_LIST_STEP : -1; }
static int settings_device_section(const struct settings_item address_to item) { return item->where == SETTINGS_WHERE_INTERNAL ? 0 : item->where == SETTINGS_WHERE_NONE ? 2 : 1; }
static int settings_link_section(const struct settings_item address_to item) { return item->kind != SETTINGS_LIST_ACTION && item->where == 0 ? 0 : 1; }
// A keys' area as its section is headed: the link's and ssh's by their groups' names, which the language says, the others' in its words.
static const char address_to settings_ai_section_name(unsigned char where)
{
        return where == SETTINGS_AI_ROUTE ? "Active AI route & policy"
               : where == SETTINGS_AI_SERVERS ? "Local AI servers"
               : where == SETTINGS_AI_EXTERNALS ? "External providers"
               : where == SETTINGS_AI_MODELS ? "Models"
                                             : "Installed AI apps";
}

static const char address_to settings_keys_area_name(unsigned char where)
{
        return where == SETTINGS_KEYS_WATERLINK ? "Waterlink" : where == SETTINGS_KEYS_SSH ? "SSH"
               : where == SETTINGS_KEYS_TRUST   ? WORDS(settings_keys_trust)
                                                : WORDS(settings_role_other);
}
static int settings_pos(int row) { return ui_list_at(&settings.list, row); }
static int settings_editing(void) { return settings.edit.open ? settings.edit.owner : -1; }

static int settings_about_of(int id);
static const char address_to settings_about_label(int which);
static b32 settings_about_matches_word(int which, const char address_to word, positive size);
static int settings_system_group(void);
static int settings_groups(void);
static const char address_to settings_group_name(int group);

static struct settings_item address_to settings_item(int row)
{
        int offset, list, at;
        if (settings_domain_of(row, &offset) != SETTINGS_DOM_LIST)
                return null;
        list = offset / SETTINGS_LIST_STEP, at = offset % SETTINGS_LIST_STEP;
        return list >= 0 && list < SETTINGS_LISTS && at >= 0 && at < settings.item_count[list] ? &settings.item[list][at] : null;
}

// A startup entry taken apart from its line (registry.c's setting_startup_entry); its command runs to the line's end, which is a 0.
static b32 settings_startup_entry(const struct settings_item address_to it, struct setting_startup address_to e)
{
        const char address_to line = it && it->kind == SETTINGS_STARTUP && settings.startup_text ? settings.startup_text + it->line_at : "";
        return setting_startup_entry(line, string_length((string_address)line), e);
}

// What a startup entry is called: an app by its name (the item's label, made when the feed was read), a command by itself, whole.
static const char address_to settings_startup_label(const struct settings_item address_to it)
{
        struct setting_startup e;
        return !settings_startup_entry(it, &e) ? "" : e.app ? it->label : e.command;
}

static const char address_to settings_label_get(int row, b32 shown)
{
        int at;
        switch (settings_domain_of(row, &at))
        {
        case SETTINGS_DOM_ROW:     return shown ? language_of(settings_rows[at].label) : settings_rows[at].label;
        case SETTINGS_DOM_COMMAND: return at > 0 ? settings_large->pool + settings.generic[at - 1].command : WORDS(settings_run_any);
        case SETTINGS_DOM_LIST:
        {
                const struct settings_item address_to it = settings_item(row);
                return !it ? WORDS(settings_run_any) : it->kind == SETTINGS_STARTUP ? settings_startup_label(it)
                       : shown && (it->kind == SETTINGS_ADD || it->kind == SETTINGS_LIST_ACTION) ? language_of(it->label) : it->label;
        }
        case SETTINGS_DOM_ABOUT:   return shown ? settings_about_label(at) : WORDS(settings_run_any);
        default:                   return WORDS(settings_run_any);
        }
}

static const char address_to settings_label(int row) { return settings_label_get(row, false); }
static const char address_to settings_label_shown(int row) { return settings_label_get(row, true); }

static const char address_to settings_label_window(int row)
{
        const char address_to shown = settings_label_shown(row);
        positive length, open;
        if (row < 0 || row >= SETTINGS_ANY || !settings_rows[row].unit || !settings_large)
                return shown;
        length = string_length((string_address)shown);
        if (length < 2 || shown[length - 1] != ')')
                return shown;
        for (open = length - 1; open > 0 && shown[open] != '('; open--)
                ;
        if (!open || shown[open] != '(' || shown[open - 1] != ' ')
                return shown;
        while (open > 0 && shown[open - 1] == ' ')
                open--;
        if (!open || open >= sizeof(settings_large->label_cut[0]))
                return shown;
        settings_slice(settings_large->label_cut[row], sizeof(settings_large->label_cut[0]), shown, open);
        return settings_large->label_cut[row];
}

// Whether an item is the list's (its rows, its add row): the startup list's, settings_item_startup.
static b32 settings_item_in(const struct settings_item address_to item, int list)
{
        const struct settings_item address_to first = settings.item[list];
        return first && item >= first && item < first + settings.item_count[list];
}

static b32 settings_item_startup(const struct settings_item address_to item) { return settings_item_in(item, SETTINGS_STARTUP_LIST); }

static int settings_way_row(unsigned char way);

static const char address_to settings_item_text(const struct settings_item address_to item)
{
        if (item->kind == SETTINGS_AI)
                return item->detail;
        if (item->kind == SETTINGS_KEY)
                return WORDS(settings_keys_keys);
        if (item->kind == SETTINGS_ADD && settings_item_in(item, SETTINGS_KEYS_LIST))
                return WORDS(settings_keys_add_keys);
        if (item->kind == SETTINGS_STARTUP)
                return WORDS(settings_startup_keys);
        if (item->kind == SETTINGS_ADD && settings_item_startup(item))
                return WORDS(settings_startup_add_keys);
        if (item->kind == SETTINGS_ADD && settings_item_in(item, 3))
                return WORDS(settings_link_add_keys);
        if (item->kind == SETTINGS_LIST_ACTION && settings_way_row(item->where) >= 0)
                return language_of(settings_rows[settings_way_row(item->where)].help);
        if (item->kind == SETTINGS_NETWORK)
                return item->flags & SETTINGS_ITEM_JOINED ? WORDS(settings_item_joined)
                       : item->flags & SETTINGS_ITEM_CANNOT ? WORDS(settings_item_cannot)
                       : item->flags & SETTINGS_ITEM_OPEN ? WORDS(settings_item_open)
                       : item->flags & SETTINGS_ITEM_SAVED ? WORDS(settings_item_saved) : WORDS(settings_item_ask);
        if (item->kind == SETTINGS_DEVICE && item->port[0])
                return item->flags & SETTINGS_ITEM_SAVED ? WORDS(settings_bt_paired_keys) : WORDS(settings_bt_near_keys);
        if (item->kind == SETTINGS_ADD && settings_item_in(item, 1))
                return WORDS(settings_bt_find_keys);
        return item->flags & SETTINGS_ITEM_DRIVE ? WORDS(settings_item_drive)
               : item->kind == SETTINGS_DEVICE ? WORDS(settings_item_kept)
               : item->kind == SETTINGS_LINK ? WORDS(settings_item_link)
               : item->kind == SETTINGS_ADD ? WORDS(settings_item_add) : "";
}

static const char address_to settings_text(int row)
{
        const struct settings_generic address_to g = settings_generic_of(row);
        const struct settings_item address_to it = settings_item(row);
        return it ? settings_item_text(it) : g ? settings_large->pool + g->text : WORDS(settings_any_text);
}

static b32 settings_takes(int row) { const struct settings_generic address_to g = settings_generic_of(row); return !g || settings_large->pool[g->command + g->verb] != 0; }

static int settings_section_start(int row)
{
        int offset;
        switch (settings_domain_of(row, &offset))
        {
        case SETTINGS_DOM_ROW:
                while (row > 0 && !settings_rows[row].section && !settings_rows[row].part)
                        row--;
                return row;
        case SETTINGS_DOM_COMMAND: return SETTINGS_ANY;
        case SETTINGS_DOM_LIST:
        {
                int list = offset / SETTINGS_LIST_STEP, at = offset % SETTINGS_LIST_STEP;
                const struct settings_item address_to item = settings_item(row);
                if (list == 2 && item)
                {
                        int sec = settings_device_section(item);
                        while (at > 0 && settings_device_section(&settings.item[2][at - 1]) == sec)
                                at--;
                        return SETTINGS_LIST_ID(2, at);
                }
                if (list == 3 && item)
                {
                        int sec = settings_link_section(item);
                        while (at > 0 && settings_link_section(&settings.item[3][at - 1]) == sec)
                                at--;
                        return SETTINGS_LIST_ID(3, at);
                }
                // The keys' areas, a section each (where): the link's, with its add row last, then ssh's, trust's and the others'.
                if ((list == SETTINGS_KEYS_LIST || list == SETTINGS_AI_LIST) && item)
                {
                        while (at > 0 && settings.item[list][at - 1].where == item->where)
                                at--;
                        return SETTINGS_LIST_ID(list, at);
                }
                return SETTINGS_LIST_ID(list, 0);
        }
        default: return row;
        }
}

static const char address_to settings_section(int row)
{
        int offset;
        switch (settings_domain_of(row, &offset))
        {
        case SETTINGS_DOM_ROW:
                while (row > 0 && !settings_rows[row].section)
                        row--;
                return settings_rows[row].section;
        case SETTINGS_DOM_COMMAND: return SETTINGS_ALL_HEADER;
        case SETTINGS_DOM_LIST:
        {
                int list = offset / SETTINGS_LIST_STEP;
                const struct settings_item address_to it = settings_item(row);
                if (list == 2 && it && settings_device_section(it))
                        return settings_device_section(it) == 1 ? SETTINGS_EXTERNAL_HEADER : "";
                if (list == 3 && it && settings_link_section(it) == 0)
                        return "This machine";
                if (list == SETTINGS_KEYS_LIST && it)
                        return settings_keys_area_name(it->where);
                if (list == SETTINGS_AI_LIST && it)
                        return settings_ai_section_name(it->where);
                return settings_feeds[list].heading;
        }
        default: return "";
        }
}

static const char address_to settings_header(int row) { int s = settings_section_start(row); return s < SETTINGS_ANY && settings_rows[s].part ? settings_rows[s].part : settings_section(row); }

static int settings_groups(void)
{
        int count = 2;
        for (positive at = 0; at < SETTINGS_ROWS; at++)
                count += settings_rows[at].section != null;
        return count;
}

static const char address_to settings_group_name(int group)
{
        positive seen = 0;
        for (positive at = 0; at < SETTINGS_ROWS; at++)
                if (settings_rows[at].section && (int)seen++ == group)
                        return settings_rows[at].section;
        return (int)seen == group ? "AI" : SETTINGS_ALL_HEADER;
}

static const char address_to settings_group_text(int group) { return language_of(settings_group_name(group)); }

static int settings_group_of(int row)
{
        int offset;
        switch (settings_domain_of(row, &offset))
        {
        case SETTINGS_DOM_ROW:     { int g = -1; for (int at = 0; at <= offset; at++) g += settings_rows[at].section != null; return g; }
        case SETTINGS_DOM_COMMAND: return settings_groups() - 1;
        case SETTINGS_DOM_LIST:
                for (int at = 0; at < settings_groups(); at++)
                        if (string_equals((string_address)settings_group_name(at), (string_address)settings_feeds[offset / SETTINGS_LIST_STEP].group))
                                return at;
                return 0;
        case SETTINGS_DOM_ABOUT:   return settings_system_group();
        default:                   return 0;
        }
}

static b32 settings_has(const char address_to text, const char address_to wanted, positive size)
{
        positive length = text ? string_length((string_address)text) : 0;
        return length >= size && (memory_search_ascii_case)((address_any)text, length, (address_any)wanted, size) != null;
}

static b32 settings_matches_name(const char address_to label, const char address_to section, const char address_to word, positive size)
{
        return settings_has(label, word, size) || settings_has(section, word, size) ||
               (language.loaded && (settings_has(language_of(label), word, size) || settings_has(language_of(section), word, size)));
}

static b32 settings_matches_word(int row, const char address_to word, positive size)
{
        int offset;
        switch (settings_domain_of(row, &offset))
        {
        case SETTINGS_DOM_ROW:
        {
                const struct settings_row address_to w = &settings_rows[offset];
                for (positive at = 0; at < SETTING_WORDS; at++)
                        if (settings_has(w->read[at], word, size) || settings_has(w->set[at], word, size))
                                return true;
                return settings_has(settings.value[offset], word, size) || settings_matches_name(w->label, settings_section(row), word, size) ||
                       settings_matches_name(w->about, settings_rows[settings_section_start(row)].part, word, size);
        }
        case SETTINGS_DOM_LIST:
        {
                // Waterlink's add row is found by the words of its ways' rows too (Pair a machine, Name and code of another machine).
                const struct settings_item address_to it = settings_item(row);
                for (unsigned char way = 1; it && it->kind == SETTINGS_ADD && settings_item_in(it, 3) && way <= 2; way++)
                        if (settings_way_row(way) >= 0 && settings_matches_name(settings_rows[settings_way_row(way)].label, "", word, size))
                                return true;
                return settings_matches_name(settings_label(row), settings_section(row), word, size);
        }
        case SETTINGS_DOM_ABOUT:   return settings_about_matches_word(offset, word, size);
        case SETTINGS_DOM_COMMAND: case SETTINGS_DOM_SUB: case SETTINGS_DOM_TRY:
                return settings_has(settings_label(row), word, size) || settings_has(settings_text(row), word, size) || (row == SETTINGS_ANY && settings_has("anything", word, size));
        default:                   return false;
        }
}

static positive settings_filter_text(p8 address_to into, positive room) { return !room ? 0 : (into[0] = 0, settings.filter_open ? ui_text_search(&settings.filter_edit, into, room) : 0); }
static positive settings_filter_length(void) { p8 key[SETTINGS_FILTER]; return settings_filter_text(key, sizeof(key)); }

static b32 settings_matches(int row)
{
        p8 key[SETTINGS_FILTER];
        const char address_to text = (const char address_to)key;
        positive at = 0, length = settings_filter_text(key, sizeof(key));
        while (at < length)
        {
                positive start;
                while (at < length && text[at] == ' ')
                        at++;
                for (start = at; at < length && text[at] != ' '; at++)
                        ;
                if (at > start && !settings_matches_word(row, text + start, at - start))
                        return false;
        }
        return true;
}

/* ---- display screen map, wallpaper thumbnails & layout ---- */

#define SETTINGS_MAP_STRIP 36
#define SETTINGS_MAP_PANEL 150
#define SETTINGS_MAP_TALL 360
#define SETTINGS_MAP_BUTTON_W 168
#define SETTINGS_MAP_BUTTON_H 28
#define SETTINGS_MAP_HOLD_NS 4000000000ull
#define SETTINGS_SHOWN 64
#define SETTINGS_KEEP_NS 15000000000ull
#define SETTINGS_SIZES_SHOWN (UI_MENU_ITEMS - 1)

static char settings_shown_screen[SETTINGS_SHOWN], settings_shown_rate[SETTINGS_SHOWN], settings_noted[2 * SETTINGS_SHOWN];
static struct
{
        b32 on, seen;
        char name[WINDOWS_OUTPUT_NAME];
        unsigned int width, height, old_w, old_h;
        positive due;
} settings_resize;

static int settings_output_row(unsigned char output)
{
        for (positive at = 0; at < SETTINGS_ROWS; at++)
                if (settings_rows[at].output == output)
                        return (int)at;
        return -1;
}

static fn settings_map_follow(unsigned int count)
{
        struct windows address_to table = settings.own.table;
        int dx[WINDOWS_OUTPUTS], dy[WINDOWS_OUTPUTS], best = -1;
        unsigned int moves = 0, most = 0, still = 0;
        for (unsigned int at = 0; at < count; at++)
                for (unsigned int was = 0; was < settings.map.shown; was++)
                        if (string_equals((string_address)settings.map.shown_name[was], (string_address)table->output_name[at]))
                        {
                                dx[moves] = settings.map.node[at].x - settings.map.shown_x[was], dy[moves++] = settings.map.node[at].y - settings.map.shown_y[was];
                                break;
                        }
        for (unsigned int at = 0; at < moves; at++)
        {
                unsigned int same = 0;
                for (unsigned int o = 0; o < moves; o++)
                        same += dx[o] == dx[at] && dy[o] == dy[at];
                if (!dx[at] && !dy[at])
                        still = same;
                else if (same > most)
                        most = same, best = (int)at;
        }
        if (best >= 0 && most > still)
                ui_graph_shift(&settings.map.graph, dx[best], dy[best]);
        settings.map.shown = count;
        for (unsigned int at = 0; at < count; at++)
                memory_copy(settings.map.shown_name[at], table->output_name[at], WINDOWS_OUTPUT_NAME),
                settings.map.shown_x[at] = settings.map.node[at].x, settings.map.shown_y[at] = settings.map.node[at].y;
}

static unsigned int settings_wall_look(const char address_to path, unsigned int address_to stamp)
{
        p8 info[256] = {0};
        if (system_call_5(syscall(statx), (positive)AT_FDCWD, (positive)path, 0x100, 0x41, (positive)info) < 0)
                return 0;
        if (stamp)
                *stamp = (unsigned int)(memory_load_unaligned(b64, info + 112) * 1000003) ^ memory_load_unaligned(p32, info + 120);
        return memory_load_unaligned(p16, info + 28) & 0170000u;
}

// The word of a screen's first Scene (registry.c's SETTING_WALLPAPER_SCENES_PATH, which the compositor writes): auto when it has none.
static fn settings_wall_word(const char address_to screen, char address_to word)
{
        positive size = 0, mapped = compositor_map_file((string_address)SETTING_WALLPAPER_SCENES_PATH, &size), at = 0;
        char name[WINDOWS_OUTPUT_NAME], got[SETTING_WALLPAPER_WORD];
        unsigned int scene;

        string_copy((string_address)word, (string_address) "auto");
        while (mapped && setting_wallpaper_line((const char address_to)mapped, size, &at, name, &scene, got))
                if (scene == 1 && string_equals((string_address)name, (string_address)screen))
                        string_copy((string_address)word, (string_address)got);
        if (mapped)
                compositor_call(syscall(munmap), mapped, size, 0, 0, 0, 0);
}

// A picture's miniature (NAME.mini, never the picture) into w by h, cut at its long sides to their shape.
static b32 settings_wall_picture(const char address_to word, unsigned int address_to into, int w, int h)
{
        char path[sizeof(SETTING_WALLPAPER_DIR "/curated/") + SETTING_WALLPAPER_WORD + 8];
        int width = 0, height = 0;
        positive bytes = 0, vis_w, vis_h, ox, oy;
        unsigned int address_to mini;

        if (!setting_wallpaper_file(word, ".mini", path, sizeof(path)) || !(mini = setting_wallpaper_mini_read(path, &width, &height, &bytes)))
                return false;
        if ((positive)width * (positive)h > (positive)height * (positive)w)
                vis_h = (positive)height, vis_w = (positive)height * (positive)w / (positive)h, ox = ((positive)width - vis_w) / 2, oy = 0;
        else
                vis_w = (positive)width, vis_h = (positive)width * (positive)h / (positive)w, ox = 0, oy = ((positive)height - vis_h) / 2;
        vis_w = vis_w ? vis_w : 1, vis_h = vis_h ? vis_h : 1;
        memory_resample_u32_rect(into, (positive)w, (positive)w, (positive)h, mini + oy * (positive)width + ox, (positive)width, vis_w, vis_h,
                                 (positive)w, (positive)h, 0, 0);
        memory_free(mini, bytes);
        return true;
}

static fn settings_wall_free(void)
{
        for (unsigned int at = 0; at < WINDOWS_OUTPUTS; at++)
                if (settings_wall_pixels[at])
                        compositor_call(syscall(munmap), (positive)settings_wall_pixels[at], (SETTINGS_WALL_BYTES + 4095) & ~(positive)4095, 0, 0, 0, 0),
                        settings_wall_pixels[at] = null, settings.map.wall_key[at] = 0, settings.map.wall_w[at] = settings.map.wall_h[at] = 0;
}

static unsigned int settings_fnv32_str(unsigned int h, const char address_to s) { return hash_fnv1a(h, s, string_length((string_address)s)); }

static fn settings_map_wall(struct windows address_to table, unsigned int at, struct ui_graph_node address_to n, int width, int height)
{
        char word[SETTING_WALLPAPER_WORD], path[sizeof(SETTING_WALLPAPER_DIR "/curated/") + SETTING_WALLPAPER_WORD + 8];
        unsigned int key = 2166136261u, stamp = 0, dark = !(table->themed && table->theme == UI_THEME_LIGHT), accent = table->themed ? table->accent & 0xffffffu : 0;
        int ar = (int)(accent >> 16 & 255), ag = (int)(accent >> 8 & 255), ab = (int)(accent & 255);
        int most = ar > ag ? (ar > ab ? ar : ab) : (ag > ab ? ag : ab), least = ar < ag ? (ar < ab ? ar : ab) : (ag < ab ? ag : ab);
        int w = SETTINGS_WALL_W, h = width > 0 ? SETTINGS_WALL_W * height / width : 1;
        unsigned int address_to into = at < WINDOWS_OUTPUTS ? (settings_wall_pixels[at] ? settings_wall_pixels[at] : (settings_wall_pixels[at] = (unsigned int address_to)settings_alloc_pages(SETTINGS_WALL_BYTES))) : null;
        b32 picture;

        if (!into)
                return (void)(n->picture = null, n->picture_w = n->picture_h = 0);
        if (h > SETTINGS_WALL_H)
                h = SETTINGS_WALL_H, w = height > 0 ? SETTINGS_WALL_H * width / height : 1;
        w = w < 1 ? 1 : w, h = h < 1 ? 1 : h;
        // The screen's first Scene's wallpaper: the map is of the screens, and the Scene shown on each is the compositor's to know.
        settings_wall_word(table->output_name[at], word);
        picture = setting_wallpaper_file(word, ".mini", path, sizeof(path));
        if (picture)
                settings_wall_look(path, &stamp);
        key = settings_fnv32_str(key, word);
        key = (((key ^ stamp) * 16777619u ^ dark) * 16777619u ^ ((unsigned int)w << 12 ^ (unsigned int)h)) * 16777619u;
        accent = most - least < 40 ? 0x5b7fa6u : accent;
        key = (key ^ accent) * 16777619u;
        if (key != settings.map.wall_key[at] || settings.map.wall_w[at] != w || settings.map.wall_h[at] != h)
        {
                settings.map.wall_key[at] = key, settings.map.wall_w[at] = w, settings.map.wall_h[at] = h;
                if (!picture || !settings_wall_picture(word, into, w, h))
                {
                        int rect[4] = {0};
                        memory_fill_u32_rect(into, (positive)w, (positive)w, (positive)h, 0xff000000u);
                        taskbar_wall_draw(into, w, w, h, (int)setting_wallpaper_dark(word, dark != 0), 1, 45, 1, accent, 0, 0, rect);
                        memory_or_u32(into, into, (positive)((long)w * (long)h), 0xff000000u);
                }
        }
        n->picture = into, n->picture_w = settings.map.wall_w[at], n->picture_h = settings.map.wall_h[at];
}

static unsigned int settings_map_load(unsigned int address_to number)
{
        struct windows address_to table = settings.own.table;
        struct ui_graph address_to g = &settings.map.graph;
        unsigned int count;
        b32 caught = true;
        g->node = settings.map.node, g->nodes = 0;
        if (!table || !(count = __atomic_load_n(&table->outputs, __ATOMIC_ACQUIRE)) || count > WINDOWS_OUTPUTS)
                return 0;
        windows_screen_numbers(table, number);
        for (unsigned int at = 0; at < count; at++)
        {
                struct ui_graph_node address_to n = &settings.map.node[at];
                int x, y, width, height;
                windows_output(table, at, &x, &y, &width, &height);
                caught = caught && settings.map.sent && settings.map.sent_x[at] == x && settings.map.sent_y[at] == y;
                n->x = x, n->y = y, n->w = width, n->h = height, n->flags = count > 1 && !at ? UI_GRAPH_MARKED : 0;
                settings_cat_num(settings.map.number[at], sizeof(settings.map.number[at]), 0, (long)number[at]);
                language_format(settings.map.size[at], sizeof(settings.map.size[at]), n->flags ? WORDS(settings_map_primary) : WORDS(settings_map_size), (long)width, (long)height);
                n->label = settings.map.number[at], n->line[0] = table->output_model[at][0] ? table->output_model[at] : table->output_name[at], n->line[1] = settings.map.size[at];
                settings_map_wall(table, at, n, width, height);
        }
        if (settings.map.sent && (caught || settings.map.sent_count != count || (positive)ui_kit.now - settings.map.sent_at > SETTINGS_MAP_HOLD_NS))
                settings.map.sent = false;
        for (unsigned int at = 0; settings.map.sent && at < count; at++)
                settings.map.node[at].x = settings.map.sent_x[at], settings.map.node[at].y = settings.map.sent_y[at];
        g->nodes = (int)count;
        if (g->held >= (int)count)
                ui_graph_let_go(g);
        g->chosen = settings.map.display < (int)count ? settings.map.display : -1, g->keys = settings.map.keys;
        if (count != settings.map.shown)
                g->homed = 0;
        settings_map_follow(count);
        return count;
}

static int settings_map_numbered(const unsigned int address_to number, unsigned int count, unsigned int wanted)
{
        for (unsigned int at = 0; at < count; at++)
                if (number[at] == wanted)
                        return (int)at;
        return -1;
}

static int settings_map_chosen(void)
{
        unsigned int number[WINDOWS_OUTPUTS] = {0}, count = settings_map_load(number);
        if (!count)
                return -1;
        if (settings.map.display < 0 || settings.map.display >= (int)count)
                settings.map.display = settings_map_numbered(number, count, 1);
        return settings.map.display;
}

static fn settings_router_below(void);
static b32 settings_router_on(void);
static b32 settings_router_event(const struct window_event address_to event);
static fn settings_router_paint(struct ui address_to ui);
static long settings_router_tick(long timeout);
static b32 settings_map_on(void) { int r = settings_output_row(SETTINGS_OUT_SCREEN); return r >= 0 && !settings.page.card && !settings_filter_length() && settings_group_of(r) == settings.page.chosen; }

static const struct settings_turn { const char address_to label; int degrees; } settings_turns[] = {
    {"Normal", 0}, {"Turned right", 90}, {"Upside down", 180}, {"Turned left", 270},
};
static const unsigned int settings_scales[] = {50, 75, 100, 125, 150, 200, 250, 300, 350, 400};

static const char address_to settings_turn_label(unsigned int turn)
{
        for (positive at = 0; at < sizeof(settings_turns) / sizeof(settings_turns[0]); at++)
                if (settings_turns[at].degrees == (int)turn)
                        return language_of(settings_turns[at].label);
        return language_of(settings_turns[0].label);
}

static positive settings_screen_label(unsigned int number, const char address_to name, const char address_to model, char address_to into, positive room)
{
        return !model[0] ? language_format(into, room, WORDS(settings_screen_bare), (long)number, name)
                         : language_format(into, room, WORDS(settings_screen_named), (long)number, model, name);
}

static unsigned int settings_scale_suggested(const struct windows address_to table, int chosen) { unsigned int w = table->output_w[chosen]; return w >= 5120 ? 200 : w >= 3840 ? 150 : 100; }
static positive settings_scale_label(unsigned int percent, b32 recommended, char address_to into, positive room) { return language_format(into, room, recommended ? WORDS(settings_scale_best) : WORDS(settings_scale_plain), (long)percent); }
static positive settings_rate_label(unsigned int hz, b32 recommended, char address_to into, positive room) { return language_format(into, room, recommended ? WORDS(settings_rate_best) : WORDS(settings_rate_plain), (long)hz); }
static unsigned int settings_rates_of(int chosen) { unsigned int r = settings.own.table->output_rates[chosen]; return r > WINDOWS_OUTPUT_HZ ? WINDOWS_OUTPUT_HZ : r; }
static unsigned int settings_sizes_of(int chosen) { unsigned int s = settings.own.table->output_sizes[chosen]; s = s > WINDOWS_OUTPUT_SIZES ? WINDOWS_OUTPUT_SIZES : s; return s > SETTINGS_SIZES_SHOWN ? SETTINGS_SIZES_SHOWN : s; }
static positive settings_size_label(const struct windows address_to t, int c, unsigned int i, char address_to into, positive room) { return language_format(into, room, i == t->output_size_preferred[c] ? WORDS(settings_size_best) : WORDS(settings_size_plain), (long)t->output_size[c][i][0], (long)t->output_size[c][i][1]); }
static positive settings_keep_left(void) { positive now = (positive)ui_kit.now; return settings_resize.due > now ? (settings_resize.due - now + 999999999ull) / 1000000000ull : 0; }

static fn settings_change(int row, const char address_to value);
static fn settings_dialog_open(int kind, int row);
static fn settings_dialog_close_keep(void);
static fn settings_say_redraw(const char address_to line) { settings_say((string_address)line); ui_page_redraw(&settings.page); }

static positive settings_mode_cmd(char address_to value, positive room, const char address_to name, const char address_to verb, unsigned int w, unsigned int h, char address_to back, positive back_room)
{
        positive length = settings_cat(value, room, settings_cat(value, room, 0, name), verb);
        if (w)
                settings_cat_num(back, back_room, settings_cat(back, back_room, settings_cat_num(back, back_room, 0, (long)w), "x"), (long)h);
        else
                settings_cat(back, back_room, 0, "preferred");
        return settings_cat(value, room, length, back);
}

static fn settings_keep_back(b32 refused)
{
        char value[SETTINGS_TYPED], back[32], line[SETTINGS_STATUS];
        int row = settings_output_row(SETTINGS_OUT_SIZE);
        settings_resize.on = false;
        settings_dialog_close_keep();
        if (row < 0)
                return;
        settings_mode_cmd(value, sizeof(value), settings_resize.name, " mode ", settings_resize.old_w, settings_resize.old_h, back, sizeof(back));
        settings_change(row, value);
        if (refused)
                language_format(line, sizeof(line), WORDS(settings_size_refused), (long)settings_resize.width, (long)settings_resize.height, settings_resize.old_w ? back : WORDS(settings_size_own));
        else
                language_format(line, sizeof(line), WORDS(settings_size_back), settings_resize.old_w ? back : WORDS(settings_size_own));
        settings_say_redraw(line);
}

static long settings_keep_tick(void)
{
        struct windows address_to table = settings.own.table;
        positive now = (positive)ui_kit.now, left;
        if (!settings_resize.on || !table)
                return -1;
        for (unsigned int at = 0; at < table->outputs && at < WINDOWS_OUTPUTS; at++)
        {
                if (!string_equals((string_address)table->output_name[at], (string_address)settings_resize.name))
                        continue;
                if (table->output_mode_w[at] == settings_resize.width && table->output_mode_h[at] == settings_resize.height)
                        settings_resize.seen = true;
                else if (table->output_asked_w[at] == settings_resize.width && table->output_asked_h[at] == settings_resize.height && (table->output_refused[at] & WINDOWS_REFUSED_SIZE))
                        return settings_keep_back(true), -1;
        }
        if (now >= settings_resize.due)
                return settings_keep_back(false), -1;
        ui_page_redraw(&settings.page);
        left = (settings_resize.due - now) % 1000000000ull;
        return (long)(left ? left : 1000000000ull);
}

static const struct settings_out_spec
{
        unsigned int refused_bit, refused_text, empty_text, pair_text[2];
        const char address_to verb;
        b32 plain_when_one;
} settings_out_specs[10] = {
    [SETTINGS_OUT_SCREEN]    = {WINDOWS_REFUSED_PLACE, LANGUAGE_settings_refused_place, 0, {0, 0}, null, true},
    [SETTINGS_OUT_TURN]      = {WINDOWS_REFUSED_TURN, LANGUAGE_settings_refused_turn, 0, {0, 0}, " rotation ", false},
    [SETTINGS_OUT_REFRESH]   = {WINDOWS_REFUSED_RATE, LANGUAGE_settings_refused_rate, LANGUAGE_settings_no_rates, {0, 0}, " refresh ", true},
    [SETTINGS_OUT_NOTE]      = {0, 0, 0, {0, 0}, null, false},
    [SETTINGS_OUT_SCALE]     = {0, 0, 0, {0, 0}, " scale ", false},
    [SETTINGS_OUT_NOTICES]   = {0, 0, 0, {0, 0}, null, false},
    [SETTINGS_OUT_SIZE]      = {WINDOWS_REFUSED_SIZE, LANGUAGE_settings_refused_size, LANGUAGE_settings_no_sizes, {0, 0}, " mode ", true},
    [SETTINGS_OUT_PRIMARY]   = {0, 0, 0, {LANGUAGE_settings_primary_yes, LANGUAGE_settings_primary_no}, " primary", true},
};

static const char address_to settings_output_text(int row, int chosen)
{
        struct windows address_to t = settings.own.table;
        unsigned int number[WINDOWS_OUTPUTS] = {0};
        if (chosen < 0)
                return "";
        switch (settings_rows[row].output)
        {
        case SETTINGS_OUT_TURN:      return settings_turn_label(t->output_turn[chosen]);
        case SETTINGS_OUT_SCALE:     return settings_scale_label(t->output_asked_scale[chosen], t->output_asked_scale[chosen] == settings_scale_suggested(t, chosen), settings_shown_rate, sizeof(settings_shown_rate)), settings_shown_rate;
        case SETTINGS_OUT_PRIMARY:   return language_text(settings_out_specs[SETTINGS_OUT_PRIMARY].pair_text[chosen != 0]);
        case SETTINGS_OUT_SIZE:
                for (unsigned int at = 0; at < settings_sizes_of(chosen); at++)
                        if (t->output_size[chosen][at][0] == t->output_mode_w[chosen] && t->output_size[chosen][at][1] == t->output_mode_h[chosen])
                                return settings_size_label(t, chosen, at, settings_shown_rate, sizeof(settings_shown_rate)), settings_shown_rate;
                return language_format(settings_shown_rate, sizeof(settings_shown_rate), WORDS(settings_size_plain), (long)t->output_mode_w[chosen], (long)t->output_mode_h[chosen]), settings_shown_rate;
        case SETTINGS_OUT_REFRESH:
                for (unsigned int at = 0; at < settings_rates_of(chosen); at++)
                        if (t->output_hz[chosen][at] == t->output_now[chosen])
                                return settings_rate_label(t->output_hz[chosen][at], at == 0, settings_shown_rate, sizeof(settings_shown_rate)), settings_shown_rate;
                return settings_cat_num(settings_shown_rate, sizeof(settings_shown_rate), 0, (long)t->output_now[chosen]), settings_shown_rate;
        default:
                windows_screen_numbers(t, number);
                settings_screen_label(number[chosen], t->output_name[chosen], t->output_model[chosen], settings_shown_screen, sizeof(settings_shown_screen));
                return settings_shown_screen;
        }
}

static const char address_to settings_row_text(int row, int chosen)
{
        struct windows address_to t = settings.own.table;
        const char address_to shown = settings_output_text(row, chosen), address_to fmt;
        unsigned char out = settings_rows[row].output;
        const struct settings_out_spec address_to spec = out < 10 ? &settings_out_specs[out] : null;
        if (chosen < 0 || !spec || !spec->refused_bit || !(t->output_refused[chosen] & spec->refused_bit))
                return shown;
        fmt = language_text(spec->refused_text);
        if (out == SETTINGS_OUT_REFRESH)
                language_format(settings_noted, sizeof(settings_noted), fmt, shown, (long)t->output_asked_hz[chosen]);
        else if (out == SETTINGS_OUT_TURN)
                language_format(settings_noted, sizeof(settings_noted), fmt, shown, settings_turn_label(t->output_asked_turn[chosen]));
        else if (out == SETTINGS_OUT_SIZE)
                language_format(settings_noted, sizeof(settings_noted), fmt, shown, (long)t->output_asked_w[chosen], (long)t->output_asked_h[chosen]);
        else
                language_format(settings_noted, sizeof(settings_noted), fmt, shown);
        return settings_noted;
}

static fn settings_map_frame(void)
{
        struct ui_graph address_to g = &settings.map.graph;
        g->x = settings.map.panel.x, g->y = settings.map.panel.y, g->w = settings.map.panel.w, g->h = settings.map.panel.h;
        g->top = ui_px(&settings.ui, SETTINGS_MAP_STRIP + UI_GAP2);
        g->rules = UI_GRAPH_SIDES | UI_GRAPH_APART | UI_GRAPH_TOUCH, g->grid = g->nodes ? 10 : -1, g->least = UI_GRAPH_ONE / 1024, g->most = UI_GRAPH_ONE;
}

static const char address_to settings_map_hint(unsigned int count)
{
        return settings.map.graph.held >= 0 && settings.map.graph.moving ? WORDS(settings_map_drag)
               : settings.map.keys && count > 1 ? WORDS(settings_map_keys)
               : !count ? WORDS(settings_map_none) : count == 1 ? WORDS(settings_map_one) : WORDS(settings_map_hint);
}

static fn settings_map_above(void)
{
        unsigned int number[WINDOWS_OUTPUTS] = {0};
        struct ui_control address_to identify = &settings.map.identify, address_to fit = &settings.map.fit;
        int tall = settings.ui.scale > 0 ? settings.height * 100 / settings.ui.scale * 2 / 5 : 0;
        if (!settings_map_on())
                return;
        tall = tall < SETTINGS_MAP_PANEL ? SETTINGS_MAP_PANEL : tall > SETTINGS_MAP_TALL ? SETTINGS_MAP_TALL : tall;
        identify->kind = fit->kind = UI_BUTTON, identify->variant = fit->variant = UI_BUTTON_DEFAULT;
        identify->label = (string_address)WORDS(settings_identify_screens), fit->label = (string_address)WORDS(settings_map_fit);
        ui_col(.host = &settings.map.panel, .class = "map", .h = tall)
                ui_row(.class = "foot", .h = SETTINGS_MAP_STRIP)
                {
                        ui_control(fit, .w = SETTINGS_MAP_BUTTON_W, .h = SETTINGS_MAP_BUTTON_H, .shrink = 1);
                        ui_control(identify, .w = SETTINGS_MAP_BUTTON_W, .h = SETTINGS_MAP_BUTTON_H, .shrink = 1);
                }
        ui_text(settings_map_hint(settings_map_load(number)), .class = "caption");
}

static fn settings_describe(int id, struct ui_row address_to row);
static fn settings_size(unsigned int width, unsigned int height);
static const struct ui_list_menu settings_list_menu;
static fn settings_columns_sorted(struct ui_columns address_to hit);

static fn settings_refilter(void);
static b32 settings_least_busy;
static unsigned int settings_least_key_of(const struct ui address_to ui)
{
        unsigned int key = 2166136261u;

        key = (((((key ^ (unsigned int)ui->scale) * 16777619u ^ ui_text_percent) * 16777619u ^ (unsigned int)ui_rtl()) * 16777619u ^ language.code) * 16777619u ^ settings.list.revision) * 16777619u;
        return key;
}

// The window's least width is the widest of the groups: each group is laid out in turn (its rows, its title and column), so the window
// fits the widest one and switching groups at the least size squeezes nothing. The layout a group makes inside this is not a new least.
static int settings_least(void)
{
        struct ui address_to ui = &settings.ui;
        unsigned int key;
        b32 column;
        const char address_to shown;
        int chosen, most = 0;
        if (gallery.on || !ui->regular || !settings.list.ids || !settings.page.view || ui->scale <= 0 || settings_least_busy)
                return 0;
        key = settings_least_key_of(ui);
        if (key == settings.least_key && settings.least_w > 0)
                return 1;
        settings_least_busy = true;
        chosen = settings.page.chosen, column = settings.page.column_on, shown = settings.page.title;
        // The row the keys are on and where the rows are scrolled to are the person's: the groups laid out in turn moved both (each
        // rebuild put the keys on its group's first row, and each reveal scrolled to it), so they are kept and put back.
        {
                int focus = settings.list.focus;
                struct ui_scroll scrolled = settings.list.scroll;
                for (int group = 0; group < settings_groups(); group++)
                {
                        int w;
                        settings.page.chosen = group;
                        settings_refilter();
                        settings.page.column_on = true, settings.page.title = language_of("Settings");
                        w = ui_page_least(ui, &settings.page, &settings.list, settings.page.title);
                        most = w > most ? w : most;
                }
                settings.page.chosen = chosen, settings.page.column_on = column, settings.page.title = shown;
                settings.list.focus = focus;
                settings_rebuild();
                settings.list.scroll = scrolled;
        }
        settings_least_busy = false;
        settings.least_w = most;
        settings.least_key = settings_least_key_of(ui); // the key after the layout above: the rebuilds moved the list's revision
        settings.least_h = ui_px(ui, UI_PAGE_TOP + SETTINGS_MAP_PANEL + 2 * UI_GAP2 + 2 * ui_types[UI_LABEL_MEDIUM].line) + ui_dev(ui, UI_ROW);
        if (settings.own.table && settings.own.row < WINDOWS)
                settings.own.table->least_width[settings.own.row] = (unsigned int)((settings.least_w * 100 + ui->scale - 1) / ui->scale),
                settings.own.table->least_height[settings.own.row] = (unsigned int)((settings.least_h * 100 + ui->scale - 1) / ui->scale);
        return 2;
}

static fn settings_layout(void)
{
        struct ui address_to ui = &settings.ui;
        if (!settings_map())
                return;
        if (!settings.list.ids)
        {
                positive at = 0;
                settings.list.ids = SETTINGS_LIST_IDS, settings.list.describe = settings_describe, settings.list.damaged = settings_changed;
                settings.list.menu = &settings_list_menu, settings.list.sorted = settings_columns_sorted;
                settings.list.hover = settings.list.down = -1, settings.list.wrap = true, settings.map.display = -1;
                settings.list.shut = settings_rebuild;
                ui_graph_start(&settings.map.graph);
                for (positive k = 0; k < sizeof(settings_accents) / sizeof(settings_accents[0]); k++)
                        at = settings_cat_sep(settings.accents, sizeof(settings.accents), at, " ", settings_accents[k].colour);
        }
        settings.page.column_on = !settings.page.card, settings.page.body = settings.page.card ? &settings.card : &settings.list.scroll;
        settings.page.column.count = settings_groups() < UI_ITEMS ? settings_groups() : UI_ITEMS;
        settings.page.view = &settings_large->view, settings.page.above = settings_map_above, settings.page.below = settings_router_below, settings.page.popup = &settings.popup, settings.page.own = &settings.own;
        settings_least();
        ui_page_fit(ui, &settings.page, &settings.list, settings.width, settings.height, &settings.card, ui_lines_height(ui, settings.card_text.count));
}

static fn settings_edit_end(void);
static int settings_drive_rows(int row, int count);
static int settings_link_rows(int row, int count);
static fn settings_edit_begin(int row, const char address_to text, b32 masked);
static b32 settings_row_is(int at, const char address_to path);

/* ---- interactive preview ("try") rows, About section & rebuild ---- */

static const struct settings_try
{
        const char address_to path;
        b32 before;
        const char address_to shows[6];
        unsigned int label_id, about_id;
} settings_tries[SETTINGS_TRIES] = {
    [SETTINGS_TRY_REPEAT]  = {SETTING_REPEAT_HZ_PATH, false, {null}, LANGUAGE_settings_try_repeat, LANGUAGE_settings_try_repeat_about},
    [SETTINGS_TRY_CLICK]   = {SETTING_DOUBLE_CLICK_PATH, false, {SETTING_DOUBLE_CLICK_PATH}, LANGUAGE_settings_try_click, LANGUAGE_settings_try_click_about},
    [SETTINGS_TRY_POINTER] = {SETTING_CURSOR_STYLE_PATH, true, {SETTING_CURSOR_STYLE_PATH, SETTING_CURSOR_SIZE_PATH, SETTING_CURSOR_LOOK_PATH, SETTING_SQUEEZE_PATH, SETTING_CURSOR_CLICK_PATH}, LANGUAGE_settings_try_pointer, 0},
};
static struct { positive at; int x, y, apart; } settings_click_try;

static int settings_row_of(const char address_to path) { const struct settings_row address_to r = setting_by_path((string_address)path); return r ? (int)(r - settings_rows) : -1; }
// The row whose verb is the way-th way of a list's add row (registry.c's .way: Waterlink's code shown, 1, and code typed, 2), -1 none.
static int settings_way_row(unsigned char way)
{
        for (positive at = 0; at < SETTINGS_ROWS; at++)
                if (settings_rows[at].way == way)
                        return (int)at;
        return -1;
}
static long settings_number_of(const char address_to path, long fallback) { int r = settings_row_of(path); long n = 0; return r >= 0 && settings.state[r] == SETTINGS_READ && setting_typed_number(&settings_rows[r], (string_address)settings.value[r], &n) ? n : fallback; }
static b32 settings_value_is(const char address_to path, const char address_to word) { int r = settings_row_of(path); return r >= 0 && settings.state[r] == SETTINGS_READ && string_equals((string_address)settings.value[r], (string_address)word); }
static int settings_try_of(int id) { int at; return settings_domain_of(id, &at) == SETTINGS_DOM_TRY ? at : -1; }

static int settings_try_cell(int scale, b32 pressed, b32 dynamic)
{
        long percent = settings_number_of(SETTING_CURSOR_SIZE_PATH, 100), squeeze = settings_number_of(SETTING_SQUEEZE_PATH, 25);
        int cell = (int)((compositor_px1(scale) * 256 * percent + 50) / 100), most = (SETTINGS_TRY_SPAN << 8) / (dynamic ? CP_DYN_CELL : CP_CELL);
        if (pressed && !settings_value_is(SETTING_CURSOR_CLICK_PATH, "off"))
                cell = (int)(cell * (100 - (squeeze < 0 ? 0 : squeeze > 50 ? 50 : squeeze)) / 100);
        return cell < 64 ? 64 : cell > most ? most : cell;
}

#define SETTINGS_TRY_ACROSS 24
#define SETTINGS_TRY_DOWN 21

static fn settings_try_pointer_one(struct ui address_to ui, const struct compositor_pointer address_to p, int x, int y)
{
        int hot_x, hot_y, span = compositor_pointer_span(p, &hot_x, &hot_y);
        b32 dark = settings_value_is(SETTING_CURSOR_LOOK_PATH, "dark");
        span = span < SETTINGS_TRY_SPAN ? span : SETTINGS_TRY_SPAN;
        for (int row = 0; row < span; row++)
                compositor_pointer_row(p, row, span, hot_x, hot_y, settings_large->try_cover[0] + row * span, settings_large->try_cover[1] + row * span);
        ui_kit_covers(ui, x - hot_x, y - hot_y, span, span, settings_large->try_cover[0], span, dark ? 0x000000u : 0xffffffu);
        ui_kit_covers(ui, x - hot_x, y - hot_y, span, span, settings_large->try_cover[1], span, dark ? 0xffffffu : 0x000000u);
}

static fn settings_try_pointer_paint(struct ui address_to ui, int id, int x, int y, int w, int h)
{
        b32 dynamic = !settings_value_is(SETTING_CURSOR_STYLE_PATH, "classic");
        int cell = settings_try_cell(ui->scale, settings.list.down == id, dynamic), gap = ui_px(ui, UI_GAP4), mid = y + h / 2;
        int first = (dynamic ? 16 : 12) * cell / 256, second = (dynamic ? 8 : 9) * cell / 256, across = first + gap + second;
        int start = ui_rtl() ? x + across : x + w - across;
        int rx = ui_rtl() ? start - first / 2 : start + first / 2, tx = ui_rtl() ? start - first - gap - second / 2 : start + first + gap + second / 2;
        struct compositor_pointer at_rest = {.dyn = dynamic, .scale = cell, .shape = CP_ARROW};
        struct compositor_pointer on_text = {.dyn = dynamic, .scale = cell, .shape = CP_TEXT};
        if (dynamic)
                at_rest.hw = at_rest.hh = at_rest.c = 256 * CP_DYN_RADIUS,
                on_text.hw = 256 * CP_DYN_TEXT_W, on_text.hh = 256 * CP_DYN_TEXT_H, on_text.c = 256 * CP_DYN_TEXT_R;
        settings_try_pointer_one(ui, &at_rest, dynamic ? rx : rx - first / 2, dynamic ? mid : mid - 21 * cell / 512);
        settings_try_pointer_one(ui, &on_text, tx, mid);
}

static fn settings_try_click_paint(struct ui address_to ui, int id, int x, int y, int w, int h)
{
        int high = ui_px(ui, 32), top = y + (h - high) / 2, wide;
        char said[32];
        struct ui_box pill = {x * 256, top * 256, (x + w) * 256, (top + high) * 256, high * 128, high * 128};
        (void)id;
        language_format(said, sizeof(said), WORDS(settings_try_ms), (long)settings_click_try.apart);
        wide = ui_kit_measure(ui, (string_address)said, UI_LABEL_LARGE);
        ui_kit_fill(ui, &pill, ui_role(UI_PRIMARY), null);
        ui_kit_text(ui, x + (w - wide) / 2, ui_kit_baseline(ui, top + (high - ui_px(ui, ui_types[UI_LABEL_LARGE].line)) / 2, UI_LABEL_LARGE), (string_address)said, UI_LABEL_LARGE, ui_text_colour(ui, UI_ON_PRIMARY), 0);
}

static fn settings_try_describe(int id, struct ui_row address_to row)
{
        static char apart[32];
        int which = settings_try_of(id), beside = which >= 0 ? settings_row_of(settings_tries[which].path) : -1, scale = settings.ui.scale > 0 ? settings.ui.scale : 100;
        row->section = beside >= 0 ? settings_section_start(beside) : 0, row->header = beside >= 0 ? language_of(settings_header(beside)) : null;
        if (which < 0)
                return;
        row->label = language_text(settings_tries[which].label_id);
        if (settings_tries[which].about_id)
                row->about = language_text(settings_tries[which].about_id);
        if (which == SETTINGS_TRY_REPEAT)
        {
                if (settings_editing() == id)
                        row->kind = UI_ROW_FIELD, row->edit = &settings.edit, row->placeholder = WORDS(settings_try_repeat_hint);
                else
                        row->value = WORDS(settings_try_repeat_value);
        }
        else if (which == SETTINGS_TRY_CLICK)
        {
                language_format(apart, sizeof(apart), WORDS(settings_try_ms), (long)settings_click_try.apart);
                if (settings_click_try.apart > 0 && settings_click_try.apart < settings_number_of(SETTING_DOUBLE_CLICK_PATH, 450) && settings.ui.regular)
                        row->picture_w = (ui_kit_measure(&settings.ui, (string_address)apart, UI_LABEL_LARGE) * 100 + scale - 1) / scale + 2 * UI_GAP4, row->paint = settings_try_click_paint;
                else
                        row->value = settings_click_try.apart > 0 ? apart : WORDS(settings_try_click_value);
        }
        else if (which == SETTINGS_TRY_POINTER)
        {
                int cell = settings_try_cell(scale, false, true);
                row->paint = settings_try_pointer_paint;
                row->picture_w = (SETTINGS_TRY_ACROSS * cell / 256 * 100 + scale - 1) / scale + UI_GAP4;
                row->picture = (SETTINGS_TRY_DOWN * cell / 256 * 100 + scale - 1) / scale + 2 * UI_GAP3;
        }
}

static fn settings_try_press(int id, int x, int y)
{
        int which = settings_try_of(id);
        positive now = ui_press_now();
        long dx = (long)x - settings_click_try.x, dy = (long)y - settings_click_try.y, reach = UI_CLICK_PX * (long)settings.ui.scale / 100;
        if (which == SETTINGS_TRY_REPEAT)
                settings_edit_begin(id, "", false);
        if (which != SETTINGS_TRY_CLICK)
                return;
        if (settings_click_try.at && now - settings_click_try.at < 2000000000ull && dx * dx + dy * dy <= reach * reach)
                settings_click_try.apart = (int)((now - settings_click_try.at) / 1000000ull), settings_click_try.apart += !settings_click_try.apart, settings_click_try.at = 0;
        else
                settings_click_try.at = now, settings_click_try.x = x, settings_click_try.y = y;
        ui_list_row_changed(&settings.ui, &settings.list, id);
}

static fn settings_try_changed(int row)
{
        for (int w = 0; w < SETTINGS_TRIES; w++)
                for (int k = 0; k < 6 && settings_tries[w].shows[k]; k++)
                        if (settings_row_is(row, settings_tries[w].shows[k]))
                                ui_list_row_changed(&settings.ui, &settings.list, SETTINGS_TRY + w);
}

static const struct { const char address_to url, address_to label, address_to target; unsigned int label_id, sub_id; } settings_about_specs[SETTINGS_ABOUT_COUNT] = {
    [SETTINGS_ABOUT_BRAND]   = {"https://dawning.dev", null, "dawning.dev", LANGUAGE_settings_about_made_by, 0},
    [SETTINGS_ABOUT_DISCORD] = {"https://discord.gg/nwvFVGYJhR", "Discord", "discord.gg/nwvFVGYJhR", 0, LANGUAGE_settings_about_discord},
    [SETTINGS_ABOUT_GITHUB]  = {"https://github.com/dawnlarsson/moonwater/issues", "GitHub", "github.com/dawnlarsson/moonwater/issues", 0, LANGUAGE_settings_about_github},
};

static int settings_about_of(int id) { int at; return settings_domain_of(id, &at) == SETTINGS_DOM_ABOUT ? at : -1; }
static const char address_to settings_about_url(int w) { return w >= 0 && w < SETTINGS_ABOUT_COUNT ? settings_about_specs[w].url : ""; }
static const char address_to settings_about_label(int w) { return w < 0 || w >= SETTINGS_ABOUT_COUNT ? "" : settings_about_specs[w].label ? settings_about_specs[w].label : language_text(settings_about_specs[w].label_id); }

static const char address_to settings_about_sub(int w, char address_to into, positive room)
{
        if (!room)
                return into;
        if (w < 0 || w >= SETTINGS_ABOUT_COUNT)
                into[0] = 0;
        else if (settings_about_specs[w].sub_id)
                language_format(into, room, language_text(settings_about_specs[w].sub_id), settings_about_specs[w].target);
        else
                string_copy_bounded((string_address)into, (string_address)settings_about_specs[w].target, room);
        return into;
}

static b32 settings_about_matches_word(int w, const char address_to word, positive size)
{
        char sub[SETTINGS_SUB_TEXT];
        return settings_has(WORDS(settings_about_header), word, size) || settings_has(settings_about_label(w), word, size) ||
               settings_has(settings_about_sub(w, sub, sizeof(sub)), word, size) || settings_has(settings_about_url(w), word, size);
}

static inline unsigned int settings_logo_sample(int sx, int sy)
{
        positive at = (positive)(SETTINGS_LOGO_Y0 + (sy < 0 ? 0 : sy >= SETTINGS_LOGO_SRC_H ? SETTINGS_LOGO_SRC_H - 1 : sy)) * SPLASH_MARK_W +
                      (positive)(SETTINGS_LOGO_X0 + (sx < 0 ? 0 : sx >= SETTINGS_LOGO_SRC_W ? SETTINGS_LOGO_SRC_W - 1 : sx));
        return ((unsigned int)(splash_mark[at >> 2] >> (6 - 2 * (at & 3))) & 3u) * 85u;
}

static fn settings_about_logo_paint(struct ui address_to ui, int id, int x, int y, int w, int h)
{
        int max_h = h - 4 < SETTINGS_LOGO_MAX_H ? h - 4 : SETTINGS_LOGO_MAX_H, draw_w = w < SETTINGS_LOGO_MAX_W ? w : SETTINGS_LOGO_MAX_W, draw_h, dx, dy;
        (void)id;
        if (!settings_large || draw_w <= 0 || max_h <= 0)
                return;
        draw_h = draw_w * SETTINGS_LOGO_SRC_H / SETTINGS_LOGO_SRC_W;
        if (draw_h > max_h)
                draw_h = max_h, draw_w = draw_h * SETTINGS_LOGO_SRC_W / SETTINGS_LOGO_SRC_H;
        if (draw_w <= 0 || draw_h <= 0)
                return;
        for (int py = 0; py < draw_h; py++)
        {
                int fy = ((2 * py + 1) * (SETTINGS_LOGO_SRC_H << 8)) / (2 * draw_h) - 128, y0, y1, wy;
                fy = fy < 0 ? 0 : fy > ((SETTINGS_LOGO_SRC_H - 1) << 8) ? ((SETTINGS_LOGO_SRC_H - 1) << 8) : fy;
                y0 = fy >> 8, y1 = y0 + (y0 + 1 < SETTINGS_LOGO_SRC_H), wy = fy & 255;
                for (int px = 0; px < draw_w; px++)
                {
                        int fx = ((2 * px + 1) * (SETTINGS_LOGO_SRC_W << 8)) / (2 * draw_w) - 128, x0, x1, wx;
                        unsigned int top, bot;
                        fx = fx < 0 ? 0 : fx > ((SETTINGS_LOGO_SRC_W - 1) << 8) ? ((SETTINGS_LOGO_SRC_W - 1) << 8) : fx;
                        x0 = fx >> 8, x1 = x0 + (x0 + 1 < SETTINGS_LOGO_SRC_W), wx = fx & 255;
                        top = settings_logo_sample(x0, y0) * (unsigned int)(256 - wx) + settings_logo_sample(x1, y0) * (unsigned int)wx;
                        bot = settings_logo_sample(x0, y1) * (unsigned int)(256 - wx) + settings_logo_sample(x1, y1) * (unsigned int)wx;
                        settings_large->logo_cover[(positive)py * (positive)draw_w + (positive)px] = (unsigned char)((top * (unsigned int)(256 - wy) + bot * (unsigned int)wy + 32768u) >> 16);
                }
        }
        dx = ui_rtl() ? x : x + w - draw_w, dy = y + (h - draw_h) / 2;
        UI_KEEP(dx, dy, draw_w, draw_h);
        ui_kit_covers(ui, dx, dy, draw_w, draw_h, settings_large->logo_cover, draw_w, ui_text_colour(ui, UI_ON_SURFACE));
}

static fn settings_about_describe(int id, struct ui_row address_to row)
{
        static char about_text[SETTINGS_ABOUT_COUNT][SETTINGS_SUB_TEXT];
        int w = settings_about_of(id);
        if (w < 0 || w >= SETTINGS_ABOUT_COUNT)
                return;
        row->section = SETTINGS_ABOUT, row->header = WORDS(settings_about_header), row->label = settings_about_label(w);
        row->about = settings_about_sub(w, about_text[w], sizeof(about_text[w]));
        if (w == SETTINGS_ABOUT_BRAND)
                row->picture_w = SETTINGS_LOGO_W, row->picture = SETTINGS_LOGO_ROW_H, row->paint = settings_about_logo_paint;
        else
                row->kind = UI_ROW_BUTTON, row->words = WORDS(settings_button_open);
}

static fn settings_about_press(int id)
{
        int w = settings_about_of(id);
        const char address_to url = settings_about_url(w);
        if (w < 0)
                return;
        if (ui_browser_open(url))
                return settings_say((string_address)WORDS(settings_opened));
        settings_offered(windows_clip_offer(&settings.own, WINDOWS_CLIP_CLIPBOARD, url, string_length((string_address)url)) == 0);
}

#define SETTINGS_FNV64_SEED 1469598103934665603ull
#define SETTINGS_FNV64_STEP(h, v) (((h) ^ (positive)(v)) * 1099511628211ull)
static positive settings_layout_seen;

static positive settings_fnv64_bytes(positive hash, const void address_to data, positive size)
{
        const unsigned char address_to b = (const unsigned char address_to)data;
        for (positive at = 0; at < size; at++)
                hash = SETTINGS_FNV64_STEP(hash, b[at]);
        return hash;
}

static fn settings_layout_check(void)
{
        positive key = SETTINGS_FNV64_SEED;
        for (int at = 0; at < settings.list.count; at++)
                key = SETTINGS_FNV64_STEP(key, settings.list.id[at]);
        for (int list = 0; list < SETTINGS_LISTS; list++)
        {
                key = SETTINGS_FNV64_STEP(key, settings.item_count[list]);
                for (int at = 0; at < settings.item_count[list]; at++)
                        key = settings_fnv64_bytes(key, settings.item[list][at].label, string_length((string_address)settings.item[list][at].label));
        }
        if (key != settings_layout_seen && settings.page.press.down)
                ui_page_let_go(&settings.ui, &settings.page, &settings.list);
        settings_layout_seen = key;
}

static int settings_try_emit(int row, b32 before, int count)
{
        for (int w = 0; w < SETTINGS_TRIES && !settings_filter_length(); w++)
                if (settings_tries[w].before == before && settings_row_is(row, settings_tries[w].path) && ui_list_add(&settings.list, SETTINGS_TRY + w))
                        count++;
        return count;
}

static fn settings_rebuild(void)
{
        int count = 0;
        b32 filtered = settings_filter_length() != 0;
        string_copy_bounded((string_address)settings_metric_shown, (string_address)settings_metric_line, sizeof(settings_metric_shown));
        settings_sub_count = 0, settings_sub_cut = 0;
        ui_list_begin(&settings.list);
        // The banner first, sorted by severity (blocking, error, warning): only critical (blocking) or unowned alarms
        // appear globally; warnings and errors stay on the tab of the row they concern.
        for (int sev = SETTINGS_ALARM_BLOCKING; sev >= SETTINGS_ALARM_WARNING; sev--)
                for (positive at = 0; at < settings_alarm_count; at++)
                {
                        const struct settings_alarm address_to a = &settings_alarm_list[at];
                        int concerned = a->row >= 0 ? a->row : a->owner;

                        if (a->dismissed || a->kind != (unsigned char)sev)
                                continue;
                        if (a->kind != SETTINGS_ALARM_BLOCKING && concerned >= 0 &&
                            (filtered ? !settings_matches(concerned) : settings_group_of(concerned) != settings.page.chosen))
                                continue;
                        settings_sub_owner = -1, count = settings_sub_add(SETTINGS_ALARM_SECTION, false, null, a->text, (unsigned int)at, SETTINGS_SUB_ALARM, 0, count);
                }
        for (positive row = 0; row < settings_rows_count(); row++)
                // A row that is a way of a list's add row (.way) is no row of its own, and an unlisted one is the command's alone.
                if ((row >= SETTINGS_ROWS || (!settings_rows[row].way && !settings_rows[row].unlisted)) && !settings_row_absent((int)row) &&
                    (filtered ? settings_matches((int)row) : settings_group_of((int)row) == settings.page.chosen))
                {
                        count = settings_try_emit((int)row, true, count);
                        if (ui_list_add(&settings.list, (int)row))
                                count++;
                        count = settings_try_emit((int)row, false, settings_sub_rows((int)row, count));
                }
        for (int list = 0; list < SETTINGS_LISTS; list++)
        {
                int group = settings_group_of(SETTINGS_LIST_ID(list, 0));
                for (int at = 0; at < settings.item_count[list]; at++)
                {
                        int row = SETTINGS_LIST_ID(list, at);
                        if ((filtered ? settings_matches(row) : group == settings.page.chosen) && ui_list_add(&settings.list, row))
                                count = settings_link_rows(row, settings_drive_rows(row, count + 1));
                }
        }
        for (int w = 0; w < SETTINGS_ABOUT_COUNT; w++)
                if ((filtered ? settings_matches(SETTINGS_ABOUT + w) : settings.page.chosen == settings_system_group()) && ui_list_add(&settings.list, SETTINGS_ABOUT + w))
                        count++;
        settings_sort_runs();
        ui_list_end(&settings.list);
        if (settings_editing() >= 0 && settings_pos(settings_editing()) < 0)
                settings_edit_end();
        if (settings.page.menu_row >= 0 && settings_pos(settings.page.menu_row) < 0)
                settings.page.menu_row = -1, ui_popmenu_close(&settings.popup);
        settings_layout();
        settings_layout_check();
        ui_page_redraw(&settings.page);
}

static fn settings_refilter(void) { settings_rebuild(); ui_page_reveal(&settings.ui, &settings.page, &settings.list); }

/* ---- help parser, command builder, card & verb job runner ---- */

static positive settings_verb_length(const char address_to command)
{
        positive at = 0, last = 0, word;
        for (;;)
        {
                for (word = 0; command[at + word] >= 'a' && command[at + word] <= 'z'; word++)
                        ;
                if (!word || (command[at + word] && command[at + word] != ' '))
                        break;
                last = at + word, at = last + (command[last] == ' ');
                if (!command[last])
                        break;
        }
        return last;
}

static unsigned int settings_pool_put(const char address_to text, positive size)
{
        unsigned int at = (unsigned int)settings.pool_used;
        if (settings.pool_used + size + 1 > sizeof(settings_large->pool))
                return SETTINGS_NONE;
        memory_copy(settings_large->pool + at, text, size), settings_large->pool[at + size] = 0, settings.pool_used += size + 1;
        return at;
}

static fn settings_help(const char address_to said, positive length)
{
        char line[SETTINGS_PROBE];
        positive at = 0;
        settings.generic_count = 0, settings.pool_used = 0, settings.truncated = false, settings.last_text = SETTINGS_NONE;
        while (at < length)
        {
                positive size = settings_keep(said, length, &at, line, sizeof(line)), indent = 0;
                while (indent < size && line[indent] == ' ')
                        indent++;
                while (size > indent && line[size - 1] == ' ')
                        size--;
                if (size == indent)
                        continue;
                if (indent == 2)
                {
                        const char address_to apart = (const char address_to)(memory_search)((address_any)(line + 2), size - 2, (address_any) "  ", 2);
                        positive cmd_len = apart ? (positive)(apart - (line + 2)) : size - 2, text_at = cmd_len, text_len;
                        const char address_to bar;
                        unsigned int first, second = SETTINGS_NONE, desc;
                        positive rows;
                        while (apart && 2 + text_at < size && line[2 + text_at] == ' ')
                                text_at++;
                        text_len = size - 2 - text_at;
                        bar = cmd_len >= 3 ? (const char address_to)(memory_search)((address_any)(line + 2), cmd_len, (address_any) " | ", 3) : null;
                        rows = bar ? 2 : 1;
                        if (settings.generic_count + rows > SETTINGS_GENERATED || settings.pool_used + cmd_len + text_len + 8 > sizeof(settings_large->pool) || cmd_len > 120)
                                settings.truncated = true, settings.last_text = SETTINGS_NONE;
                        else
                        {
                                first = settings_pool_put(line + 2, bar ? (positive)(bar - (line + 2)) : cmd_len);
                                if (bar)
                                        second = settings_pool_put(bar + 3, cmd_len - (positive)(bar - (line + 2)) - 3);
                                desc = settings_pool_put(line + 2 + text_at, text_len);
                                for (positive e = 0; e < rows; e++)
                                {
                                        struct settings_generic address_to g = &settings.generic[settings.generic_count++];
                                        g->command = (unsigned short)(e ? second : first), g->text = (unsigned short)desc;
                                        g->verb = (unsigned char)settings_verb_length(settings_large->pool + g->command);
                                }
                                settings.last_text = desc;
                        }
                }
                else if (indent >= 8 && settings.last_text != SETTINGS_NONE && settings.pool_used + (size - indent) + 2 <= sizeof(settings_large->pool))
                {
                        positive dst = settings.pool_used - 1, add = size - indent;
                        if (settings_large->pool[settings.last_text])
                                settings_large->pool[dst++] = ' ';
                        memory_copy(settings_large->pool + dst, line + indent, add), settings_large->pool[dst + add] = 0, settings.pool_used = dst + add + 1;
                }
        }
}

static positive settings_command(const struct settings_row address_to row, string_address command, const char address_to value, string_address address_to words, positive room, b32 asking)
{
        positive count = 0;
        const char address_to const address_to verb = asking ? row->read : row->set;
        if (room < SETTING_WORDS + 3)
                return 0;
        words[count++] = command;
        for (positive at = 0; at < SETTING_WORDS && verb[at]; at++)
                words[count++] = (string_address)verb[at];
        if (!asking && row->kind != SETTINGS_ACTION)
        {
                if (row->flags & SETTINGS_SPLIT)
                        return settings_tokens(value, settings_large->split, sizeof(settings_large->split), words, count, room);
                words[count++] = (string_address)value;
                if (row->flags & SETTINGS_INK)
                {
                        const struct settings_ink address_to ink = settings_ink_find(row, value, false);
                        if (ink)
                                words[count - 1] = (string_address)ink->colour;
                }
        }
        words[count] = null;
        return count;
}

static positive settings_generic_words(int row, const char address_to args, string_address address_to words, positive room)
{
        char joined[SETTINGS_VALUE + SETTINGS_TYPED + 2] = {0};
        const struct settings_generic address_to g = settings_generic_of(row);
        positive used = 0;
        if (room < 4)
                return 0;
        if (g)
                used = g->verb, memory_copy(joined, settings_large->pool + g->command, used), joined[used++] = ' ';
        string_copy_bounded((string_address)joined + used, (string_address)args, sizeof(joined) - used);
        words[0] = settings.moonwater;
        return settings_tokens(joined, settings_large->split, sizeof(settings_large->split), words, 1, room);
}

static b32 settings_asks_for(string_address address_to words, positive count)
{
        for (positive e = 0; e < sizeof(settings_asks) / sizeof(settings_asks[0]); e++)
        {
                positive at = 0;
                while (at < 3 && settings_asks[e][at] && at < count && string_equals(words[at], (string_address)settings_asks[e][at]))
                        at++;
                if (at == 3 || !settings_asks[e][at])
                        return true;
        }
        return false;
}

static b32 settings_row_asks(int row)
{
        const struct settings_generic address_to g = settings_generic_of(row);
        char head[SETTINGS_VALUE];
        string_address words[SETTINGS_WORDS];
        positive count;
        if (!g)
                return false;
        settings_slice(head, sizeof(head), settings_large->pool + g->command, g->verb);
        count = settings_tokens(head, settings_large->split, sizeof(settings_large->split), words, 0, SETTINGS_WORDS);
        return count && settings_asks_for(words, count);
}

static fn settings_card_fill(void)
{
        char line[SETTINGS_PROBE];
        positive at = 0, made = 0;
        while (at < settings.runner.length)
        {
                positive size = settings_keep(settings_large->said, settings.runner.length, &at, line, sizeof(line)), skip = settings_label_length(line, size);
                while (size > skip && line[size - 1] == ' ')
                        size--;
                if (made + (size - skip) + 1 >= sizeof(settings_large->card))
                        break;
                memory_copy(settings_large->card + made, line + skip, size - skip), made += size - skip, settings_large->card[made++] = '\n';
        }
        while (made && settings_large->card[made - 1] == '\n')
                made--;
        if (settings.runner.cut_lines && made + SETTINGS_ITEM_LABEL < sizeof(settings_large->card))
        {
                char note[SETTINGS_ITEM_LABEL];
                positive sz;
                language_format(note, sizeof(note), WORDS(settings_not_shown), (long)settings.runner.cut_lines);
                sz = string_length((string_address)note);
                if (made)
                        settings_large->card[made++] = '\n';
                memory_copy(settings_large->card + made, note, sz), made += sz;
        }
        ui_lines_set(&settings.card_text, settings_large->card, made, settings_large->card_at, settings_large->card_size, SETTINGS_CARD_LINES);
}

static fn settings_card_open(const char address_to title)
{
        settings_card_fill();
        string_copy_bounded((string_address)settings.card_title, (string_address)title, sizeof(settings.card_title));
        settings.page.card = true, settings.card.scroll = 0;
        ui_lines_wrap(&settings.ui, &settings.card_text, settings.width);
        settings_layout(), ui_page_redraw(&settings.page);
}

static fn settings_card_leave(void) { settings.page.card = false, settings.status[0] = 0; settings_layout(); ui_page_redraw(&settings.page); }
static fn settings_say(string_address text) { string_copy_bounded((string_address)settings.status, text, sizeof(settings.status)); }
static fn settings_complete(b32 killed, positive status);
static fn settings_waiting_say(void);
static b32 settings_waits(int row);
static fn settings_feed_drop(void);
static fn settings_job_done(struct ui_job address_to j, b32 killed, positive status) { (void)j; settings_complete(killed, status); }
static fn settings_job_data(struct ui_job address_to j) { (void)j; settings_waiting_say(); }
static fn settings_runner_ready(void) { settings.runner.done = settings_job_done, settings.runner.data = settings_job_data; }

static b32 settings_start(string_address address_to words, positive count, const char address_to input)
{
        positive limit = settings.job_sets && settings.job >= SETTINGS_ANY ? 0
                         : settings.job == SETTINGS_JOB_FEED ? (positive)SETTINGS_FEED_WAIT_NS
                         : settings.job == SETTINGS_JOB_ACT ? (positive)SETTINGS_ACT_WAIT_NS
                         : settings_waits(settings.job) ? (positive)SETTINGS_WAIT_PAIR_NS : (positive)SETTINGS_WAIT_NS;
        settings_runner_ready();
        return ui_job_start(&settings.runner, words, count, input, settings_large->said, sizeof(settings_large->said), limit);
}

static fn settings_join(string_address address_to words, positive count, char address_to text, positive room)
{
        positive at = settings_cat(text, room, 0, "moonwater");
        for (positive i = 1; i < count; i++)
                at = settings_cat_sep(text, room, at, " ", (const char address_to)words[i]);
}

static const struct settings_act_spec { char code; b32 takes_pass, takes_arg; const char address_to radio, address_to how; } settings_act_specs[] = {
    {'j', true, false, "wifi", "add"}, {'f', false, false, "wifi", "remove"}, {'a', false, false, "bluetooth", "add"}, {'d', false, false, "bluetooth", "remove"},
    {'s', false, false, "bluetooth", "scan"}, {'p', false, false, "bluetooth", "pair"}, {'g', false, false, "bluetooth", "forget"},
    {'v', false, false, "device", "allow"}, {'x', false, false, "device", "deny"}, {'r', false, false, "link", "remove"},
    {'l', false, true, "link", "allow"}, {'n', false, true, "link", "deny"},
    {'L', false, false, "link", "allow-all"}, {'N', false, false, "link", "deny-all"},
    {'o', false, false, "link", "on"}, {'O', false, false, "link", "off"},
};

static const char address_to settings_act_words(string_address address_to words)
{
        char address_to what = settings.job_value, address_to name, address_to pass = null;
        const struct settings_act_spec address_to spec = null;
        words[0] = null;
        if (!what[0] || what[1] != '\n')
                return null;
        // A key's action (settings_keys_act): moonwater keys and its words, a line each of the value after its code.
        if (what[0] == 'K')
        {
                positive count = 2;
                words[0] = settings.moonwater, words[1] = (string_address) "keys";
                for (char address_to at = what + 2; *at && count < 8;)
                {
                        words[count++] = (string_address)at;
                        while (*at && *at != '\n')
                                at++;
                        if (*at)
                                *at++ = 0;
                }
                words[count] = null;
                return null;
        }
        for (positive at = 0; at < sizeof(settings_act_specs) / sizeof(settings_act_specs[0]); at++)
                if (settings_act_specs[at].code == what[0]) { spec = &settings_act_specs[at]; break; }
        if (!spec || !(name = what + 2)[0])
                return null;
        for (char address_to at = name; *at; at++)
                if (*at == '\n') { *at = 0, pass = at + 1; break; }
        words[0] = settings.moonwater, words[1] = (string_address)spec->radio, words[2] = (string_address)spec->how;
        words[3] = (string_address)name, words[4] = null, words[5] = null;
        if (spec->takes_arg)
        {
                if (!pass || !pass[0])
                        return words[0] = null, null;
                words[4] = (string_address)pass;
                return null;
        }
        pass = spec->takes_pass && pass && pass[0] ? pass : null;
        words[4] = pass ? (string_address) "-" : null;
        return pass;
}

static b32 settings_same_verb(const struct settings_row address_to a, const struct settings_row address_to b)
{
        for (positive at = 0; at < SETTING_WORDS; at++)
                if (a->read[at] != b->read[at] && (!a->read[at] || !b->read[at] || !string_equals((string_address)a->read[at], (string_address)b->read[at])))
                        return false;
        return true;
}

static void settings_unread_set(positive row, int on) { positive b = (positive)1 << (row % 64); if (on) settings.unread[row / 64] |= b; else settings.unread[row / 64] &= ~b; }
static int settings_unread_is(positive row) { return (int)((settings.unread[row / 64] >> (row % 64)) & 1); }
static int settings_unread_any(void) { for (positive w = 0; w < SETTINGS_UNREAD_WORDS; w++) if (settings.unread[w]) return 1; return 0; }

/*
        A switch turned is shown where it goes, at work (the kit's ui_row.working: its fill quiet and a spinner in it), from the press until
        its row is read back after the verb: a change is followed by a read of every row (settings_ask_all), from the first, and a switch's
        own row was read a hundred and more rows on, a second or more after the press, so the switch stood as it was and a second press,
        which saw nothing done, turned it back. Its row is read first now (settings_next_job), and until then it says what was asked.
*/
// It turns while its change waits or runs, or its row waits to be read back: a turn whose change went any other way (dropped, or
// its read never asked) is over, so no switch is left at work.
static b32 settings_turning_is(int row)
{
        positive at = 0;
        if (row < 0 || row >= SETTINGS_ANY || !((settings.turning[row / 64] >> (row % 64)) & 1))
                return false;
        while (at < settings.queued && settings.queue[at].row != row)
                at++;
        return at < settings.queued || (settings.runner.child > 0 && settings.job == row && settings.job_sets) || settings_unread_is((positive)row);
}
static fn settings_turning(int row, b32 asked, b32 on)
{
        positive bit;
        if (row < 0 || row >= SETTINGS_ANY)
                return;
        bit = (positive)1 << (row % 64);
        settings.turning[row / 64] = asked ? settings.turning[row / 64] | bit : settings.turning[row / 64] & ~bit;
        settings.turning_on[row / 64] = on ? settings.turning_on[row / 64] | bit : settings.turning_on[row / 64] & ~bit;
}
// The row read next: a switch turned first, before the rows of the read that follows every change; else the first unread (one is).
static positive settings_unread_first(void)
{
        positive first = 0;
        while (first < SETTINGS_ROWS && !(settings_unread_is(first) && settings_turning_is((int)first)))
                first++;
        if (first == SETTINGS_ROWS)
                for (first = 0; first < SETTINGS_ROWS && !settings_unread_is(first);)
                        first++;
        return first;
}

static b32 settings_bit(const positive address_to bits, int row) { return (bits[row / 64] >> (row % 64)) & 1; }
static fn settings_bit_set(positive address_to bits, int row, b32 on) { bits[row / 64] = on ? bits[row / 64] | (positive)1 << (row % 64) : bits[row / 64] & ~((positive)1 << (row % 64)); }

// What a switch's reading said (settings_state.h): nothing a switch says, off, on, or on and not running (down).
static unsigned int settings_ran(int row, b32 down)
{
        return settings.state[row] != SETTINGS_READ ? SETTINGS_RAN_UNKNOWN
               : string_equals((string_address)settings.value[row], (string_address) "off") ? SETTINGS_RAN_OFF
               : !string_equals((string_address)settings.value[row], (string_address) "on") ? SETTINGS_RAN_UNKNOWN
               : down ? SETTINGS_RAN_DOWN : SETTINGS_RAN_ON;
}

// What a switch row says: where it goes while it turns, else what was read, and off for one on whose verb says it does not run.
static const char address_to settings_switch_word(int row)
{
        b32 turning = settings_turning_is(row);
        unsigned int shown = settings_state_reduce(!turning ? SETTINGS_ASKED_NONE : settings_bit(settings.turning_on, row) ? SETTINGS_ASKED_ON : SETTINGS_ASKED_OFF,
                                                   turning ? SETTINGS_RAN_UNREAD : settings_ran(row, settings_bit(settings.down, row)), false, false).shown;
        return settings_state_on(shown) ? "on" : shown == SETTINGS_SHOWN_WORD ? settings.value[row] : "off";
}

/*
        The banner (settings_state.h's alarms). A reading of a row, a verb the window ran, or the compositor's issue board says again
        what stands (begin, say, end), what it does not say again clears, and the list is laid again when what it shows changed.
*/
static fn settings_alarm_begin(int owner, unsigned int from) { settings_alarms_begin(settings_alarm_list, settings_alarm_count, owner, from); }
static fn settings_alarm_say(int row, int owner, unsigned int from, unsigned int kind, const char address_to text)
{
        if (array_store_reserve(settings_alarm_list, settings_alarm_room, settings_alarm_count, settings_alarm_count + 1, 8))
                settings_alarm_count = settings_alarms_put(settings_alarm_list, settings_alarm_count, row, owner, from, kind, text, (unsigned long long)ui_kit.now, &settings_alarm_changed);
}
static fn settings_alarm_end(int owner, unsigned int from)
{
        settings_alarm_count = settings_alarms_end(settings_alarm_list, settings_alarm_count, owner, from, &settings_alarm_changed);
        if (settings_alarm_changed)
                settings_alarm_changed = 0, settings_rebuild();
}
// Every line of what a verb said that the command line marks a warning (settings_state_warns): on the row of the same verb whose key
// starts the line (binaries refused: is Server files'), else on row.
static fn settings_alarm_lines(int row, int owner, unsigned int from, const char address_to said, positive length)
{
        char line[SETTINGS_ALARM_TEXT];
        positive at = 0, size;
        while (at < length)
                if ((size = settings_line(said, length, &at, line, sizeof(line))) && settings_state_warns(line, size))
                {
                        int concerned = row;
                        for (positive r = 0; row >= 0 && row < SETTINGS_ANY && r < SETTINGS_ROWS; r++)
                                if (settings_rows[r].key && settings_rows[r].key[0] && settings_same_verb(&settings_rows[row], &settings_rows[r]) && settings_find(line, size, settings_rows[r].key) == 0)
                                        concerned = (int)r;
                        settings_alarm_say(concerned, owner, from, SETTINGS_ALARM_WARNING, line);
                }
}

// Whether a row's verb is waterlink's, whose tags the command line marks its warnings with.
static b32 settings_link_verb(int row)
{
        return row >= 0 && row < SETTINGS_ANY &&
               ((settings_rows[row].read[0] && (string_equals((string_address)settings_rows[row].read[0], (string_address) "link") ||
                                                string_equals((string_address)settings_rows[row].read[0], (string_address) "keys"))) ||
                (settings_rows[row].set[0] && (string_equals((string_address)settings_rows[row].set[0], (string_address) "link") ||
                                               string_equals((string_address)settings_rows[row].set[0], (string_address) "keys"))));
}

/*
        A switch that starts something read (registry.c's down): down when its verb says it on and its line says it does not run, shown off
        so, and said once, with the verb's own why, as settings_state.h decides: back from the person's turn (asked), or read again by
        itself (none). Down stands in the banner, ringed, with what else the reading marks a warning. Whether its row is to be drawn again.
*/
static b32 settings_runs(int row, unsigned int asked, const char address_to said, positive length)
{
        const struct settings_row address_to w = &settings_rows[row];
        char line[SETTINGS_STATUS], why[SETTINGS_STATUS], text[SETTINGS_ALARM_TEXT];
        positive at = 0, size;
        b32 was = settings_bit(settings.down, row), found = false, says = false;
        struct settings_ran ran;
        if (!w->down || w->kind != SETTINGS_SWITCH)
                return false;
        why[0] = 0;
        // The line the switch's word is on: the first that says its key, as settings_parse reads the word from.
        while (!found && at < length)
                if ((size = settings_line(said, length, &at, line, sizeof(line))) && (!w->key || !w->key[0] || settings_find(line, size, w->key) < size))
                        found = true, says = settings_state_down(line, size, w->down, why, sizeof(why));
        ran = settings_state_reduce(asked, settings_ran(row, says), was, settings_bit(settings.refused, row));
        settings_bit_set(settings.down, row, ran.down);
        if (asked != SETTINGS_ASKED_NONE)
                settings_bit_set(settings.refused, row, false);
        settings_alarm_begin(row, SETTINGS_FROM_READING);
        if (ran.down)
                language_format(text, sizeof(text), WORDS(settings_not_running), language_of(w->label), why[0] ? why : WORDS(settings_unknown)),
                settings_alarm_say(row, row, SETTINGS_FROM_READING, SETTINGS_ALARM_BLOCKING, text);
        if (settings.state[row] == SETTINGS_READ)
                settings_alarm_lines(row, row, SETTINGS_FROM_READING, said, length);
        settings_alarm_end(row, SETTINGS_FROM_READING);
        if (ran.say)
                language_format(line, sizeof(line), ran.say == SETTINGS_SAY_DID_NOT_START ? WORDS(settings_did_not_start) : WORDS(settings_not_running),
                                language_of(w->label), why[0] ? why : WORDS(settings_unknown)), settings_say_redraw(line);
        return was != (b32)ran.down || ran.say;
}

/*
        A verb the window ran ended (a change of a row, an act of a list's, a command typed in All commands): the row it concerns says its
        failure, an error (its line the command line marks a warning, else its first), and a waterlink verb's marked lines besides, as
        warnings, until the next verb of that row ends; a verb the person stopped says nothing. A command typed concerns the row whose
        verb it is (the longest of the registry's that starts it), else its own row; an act, the row of the group shown that its list is
        of. Nothing a verb says is lost to a status line the next change writes over.
*/
static fn settings_alarm_verb(int row, b32 killed, positive status)
{
        string_address words[SETTINGS_WORDS];
        char text[SETTINGS_ALARM_TEXT];
        positive count = 0, at = 0, size, best = 0;
        int concerned = row;
        b32 link = false, failed = !killed && wait_status_code(status) != 0;
        if (row >= SETTINGS_ANY && (count = settings_generic_words(row, settings.job_value, words, SETTINGS_WORDS)) >= 2)
        {
                link = string_equals(words[1], (string_address) "link");
                for (positive r = 0; r < SETTINGS_ROWS; r++)
                {
                        positive n = 0;
                        while (n < SETTING_WORDS && settings_rows[r].read[n] && 1 + n < count && string_equals(words[1 + n], (string_address)settings_rows[r].read[n]))
                                n++;
                        if (n > best && (n == SETTING_WORDS || !settings_rows[r].read[n]))
                                best = n, concerned = (int)r;
                }
        }
        else if (row == SETTINGS_JOB_ACT)
        {
                // The list's own row (its feed's owner: Waterlink, Wi-Fi, Bluetooth), else the group's first that reads a verb.
                int feed = settings_feed_of_group();
                concerned = -1;
                for (positive r = 0; r < SETTINGS_ROWS && concerned < 0; r++)
                        if (feed >= 0 && settings_feeds[feed].owner && string_equals((string_address)settings_rows[r].label, (string_address)settings_feeds[feed].owner))
                                concerned = (int)r;
                for (positive r = 0; r < SETTINGS_ROWS && concerned < 0; r++)
                        if (settings_group_of((int)r) == settings.page.chosen && settings_rows[r].read[0])
                                concerned = (int)r;
        }
        else if (row < 0)
                return;
        if (concerned < 0)
                return;
        link |= settings_link_verb(concerned);
        settings_alarm_begin(concerned, SETTINGS_FROM_VERB);
        if (failed)
        {
                text[0] = 0;
                while (at < settings.runner.length && !text[0])
                        if ((size = settings_line(settings_large->said, settings.runner.length, &at, text, sizeof(text))) && !settings_state_warns(text, size))
                                text[0] = 0;
                if (!text[0] && !settings_said_line(text, sizeof(text), false))
                        string_copy_bounded((string_address)text, (string_address)WORDS(settings_refused), sizeof(text));
                settings_alarm_say(concerned, concerned, SETTINGS_FROM_VERB, SETTINGS_ALARM_ERROR, text);
        }
        if (link)
                settings_alarm_lines(concerned, concerned, SETTINGS_FROM_VERB, settings_large->said, settings.runner.length);
        settings_alarm_end(concerned, SETTINGS_FROM_VERB);
}

// A radio the compositor's board says is blocked though it is switched on (WINDOWS_ISSUE_RADIO): blocking, on its switch's row.
static fn settings_alarm_board(void)
{
        char key[WINDOWS_ISSUE_KEY], text[SETTINGS_ALARM_TEXT];
        settings_alarm_begin(-1, SETTINGS_FROM_BOARD);
        for (int i = 0; i < WINDOWS_ISSUES; i++)
        {
                const struct windows_issue address_to issue = &settings_board.issue[i];
                if (!issue->used || issue->code != WINDOWS_ISSUE_RADIO)
                        continue;
                for (positive r = 0; r < SETTINGS_ROWS; r++)
                        if (settings_rows[r].kind == SETTINGS_SWITCH && settings_key_of((int)r, key, sizeof(key)) && windows_issue_same(issue->key, key) &&
                            string_equals((string_address)settings_switch_word((int)r), (string_address) "on"))
                        {
                                language_format(text, sizeof(text), WORDS(settings_not_running), language_of(settings_rows[r].label), issue->detail);
                                settings_alarm_say((int)r, -1, SETTINGS_FROM_BOARD, SETTINGS_ALARM_BLOCKING, text);
                                break;
                        }
        }
        settings_alarm_end(-1, SETTINGS_FROM_BOARD);
}
static b32 settings_action_row(int row) { return row >= 0 && row < SETTINGS_ANY && settings_rows[row].kind == SETTINGS_ACTION; }

static positive settings_not_understood(void)
{
        positive failed = 0;
        for (positive at = 0; at < SETTINGS_ROWS; at++)
                if (settings_rows[at].output == SETTINGS_OUT_NONE)
                        failed += settings.state[at] == SETTINGS_FAILED || settings.state[at] == SETTINGS_UNREAD;
        return failed;
}

static b32 settings_startup_start(void);
static fn settings_dialog_unrun(int row);
static fn settings_next_job(void)
{
        string_address words[SETTINGS_WORDS];
        positive count;
        while (settings.runner.child <= 0)
        {
                if (settings.queued)
                {
                        settings.job = settings.queue[0].row, settings.job_sets = true;
                        memory_copy(settings.job_value, settings.queue[0].value, sizeof(settings.job_value));
                        memory_copy(settings.queue, settings.queue + 1, (--settings.queued) * sizeof(settings.queue[0]));
                        memory_wipe(&settings.queue[settings.queued], sizeof(settings.queue[0]));
                }
                else if (settings.startup_jobs_used)
                        settings.job = SETTINGS_JOB_STARTUP, settings.job_sets = true;
                else if (settings_unread_any())
                {
                        positive first = settings_unread_first();
                        settings.job = (int)first, settings.job_sets = false, settings_unread_set(first, 0);
                }
                else if (settings.help == 1)
                        settings.job = SETTINGS_JOB_HELP, settings.job_sets = false, settings.help = 2;
                else
                        return;

                if (settings.job == SETTINGS_JOB_HELP)
                        words[0] = settings.moonwater, words[1] = (string_address) "help", words[2] = null, count = 2;
                else if (settings.job == SETTINGS_JOB_IDENTIFY)
                        words[0] = settings.moonwater, words[1] = (string_address) "canvas", words[2] = (string_address) "identify", words[3] = null, count = 3;
                else if (settings.job == SETTINGS_JOB_ACT)
                {
                        const char address_to pass = settings_act_words(words);
                        positive said = 0;
                        b32 started;
                        while (said < SETTINGS_WORDS && words[said])
                                said++;
                        started = words[0] && settings_start(words, said, pass);
                        memory_wipe(settings.job_value, sizeof(settings.job_value));
                        if (started) return;
                        count = 0;
                }
                else if (settings.job == SETTINGS_JOB_STARTUP)
                {
                        if (settings_startup_start())
                                return;
                        count = 0;
                }
                else if (settings.job >= SETTINGS_ANY)
                        count = settings_generic_words(settings.job, settings.job_value, words, SETTINGS_WORDS);
                else
                        count = settings_command(&settings_rows[settings.job], settings.moonwater, settings.job_value, words, SETTINGS_WORDS, !settings.job_sets);
                if (count && settings_start(words, count, null))
                {
                        memory_wipe(settings_large->split, sizeof(settings_large->split));
                        if (settings.job >= SETTINGS_ANY)
                        {
                                char text[SETTINGS_STATUS - 24], line[SETTINGS_STATUS];
                                settings_join(words, count, text, sizeof(text)), language_format(line, sizeof(line), WORDS(settings_running), text), settings_say((string_address)line);
                        }
                        return;
                }
                memory_wipe(settings.job_value, sizeof(settings.job_value));
                memory_wipe(settings_large->split, sizeof(settings_large->split));
                if (settings.job_sets) settings_say((string_address)(count || settings.job < SETTINGS_ANY ? WORDS(settings_cannot_run) : WORDS(settings_too_many))), settings_dialog_unrun(settings.job);
                else if (settings.job >= 0) settings.state[settings.job] = SETTINGS_FAILED;
                settings_turning(settings.job, false, false); // a switch whose verb could not run is what it was
                ui_page_redraw(&settings.page);
        }
}

static fn settings_ask_all(void)
{
        // A refresh: what the person dismissed shows again where it still stands (laid with the next reading's end).
        if (settings_alarms_refresh(settings_alarm_list, settings_alarm_count))
                settings_alarm_changed = 1;
        memory_zero(settings.unread, sizeof(settings.unread));
        for (positive r = 0; r < SETTINGS_ROWS; r++)
                if (settings_rows[r].output == SETTINGS_OUT_NONE) { if (settings_rows[r].read[0]) settings_unread_set(r, 1); else settings.state[r] = SETTINGS_READ; }
}

static positive settings_slot(int row) { positive at = 0; while (at < settings.queued && settings.queue[at].row != row) at++; return at; }
static b32 settings_action_busy(int row) { return settings_slot(row) < settings.queued || (settings.runner.child > 0 && settings.job == row && settings.job_sets); }

// A key's action that lets something in or writes a secret out (switched on, unblocked, exported): the hand of a person's, as allowing is.
static b32 settings_keys_deliberate(const char address_to value)
{
        const char address_to action = value[0] == 'K' && value[1] == '\n' ? string_first_of((string_address)value + 2, '\n') : null;
        static const char address_to const words[] = {"enable\n", "unblock\n", "export\n"};
        for (positive at = 0; action && at < sizeof(words) / sizeof(words[0]); at++)
                if (!string_compare_max((string_address)action + 1, (string_address)words[at], string_length((string_address)words[at])))
                        return true;
        return false;
}

static b32 settings_refused(int row, const char address_to value)
{
        b32 delib = false;
        if (settings.hand) return false;
        if (row == SETTINGS_JOB_ACT)
                delib = value && (value[0] == 'v' || value[0] == 'l' || value[0] == 'L' || value[0] == 'o' || settings_keys_deliberate(value));
        else if (row >= 0 && row < SETTINGS_ANY)
                delib = settings_rows[row].deliberate && (settings_rows[row].kind != SETTINGS_SWITCH || string_equals((string_address)value, (string_address) "on"));
        else if (row >= SETTINGS_ANY && row < (int)SETTINGS_LIST)
        {
                string_address words[SETTINGS_WORDS];
                positive count = settings_generic_words(row, value, words, SETTINGS_WORDS);
                if (count >= 2 &&
                    (string_equals(words[1], (string_address) "install") || string_equals(words[1], (string_address) "setup") ||
                     string_equals(words[1], (string_address) "wipe")))
                        delib = true;
                if (count >= 3 &&
                    ((string_equals(words[1], (string_address) "device") && string_equals(words[2], (string_address) "allow")) ||
                     (string_equals(words[1], (string_address) "link") &&
                      (string_equals(words[2], (string_address) "allow") || string_equals(words[2], (string_address) "allow-all") ||
                       string_equals(words[2], (string_address) "on")))))
                        delib = true;
                for (positive at = 0; at < SETTINGS_ROWS && !delib; at++)
                {
                        const struct settings_row address_to w = &settings_rows[at];
                        positive n = 0;
                        b32 same = w->deliberate;
                        while (same && n < SETTING_WORDS && w->set[n])
                                same = 1 + n < count && string_equals(words[1 + n], (string_address)w->set[n]), n++;
                        delib = same && n && (w->kind != SETTINGS_SWITCH || (count >= 2 + n && string_equals(words[1 + n], (string_address) "on")));
                }
                memory_wipe(settings_large->split, sizeof(settings_large->split));
        }
        if (delib) settings_say((string_address)WORDS(settings_virtual_refused));
        return delib;
}

static fn settings_change(int row, const char address_to value)
{
        positive at = 0;
        if (settings_refused(row, value)) return;
        settings_feed_drop();
        if (row >= 0 && row < SETTINGS_ANY) at = settings_slot(row);
        else while (at < settings.queued && !(settings.queue[at].row == row && string_equals((string_address)settings.queue[at].value, (string_address)value))) at++;
        if (at == settings.queued)
        {
                if (!array_store_reserve(settings.queue, settings.queue_room, settings.queued, settings.queued + 1, 8)) return settings_say((string_address)WORDS(settings_busy));
                settings.queue[at].row = row, settings.queued++;
        }
        string_copy_bounded((string_address)settings.queue[at].value, (string_address)value, sizeof(settings.queue[at].value));
        // A switch is where it was asked to go, at work, until its row is read back (settings_turning_is).
        if (row >= 0 && row < SETTINGS_ANY && settings_rows[row].kind == SETTINGS_SWITCH)
                settings_turning(row, true, string_equals((string_address)value, (string_address) "on")), ui_list_damage(&settings.ui, &settings.list, row);
        settings_say((string_address) "..."), settings_next_job();
        if (settings_action_row(row)) ui_page_redraw(&settings.page);
}

static fn settings_report(b32 killed, positive status)
{
        char first[SETTINGS_STATUS], other[SETTINGS_STATUS], title[SETTINGS_STATUS];
        string_address words[SETTINGS_WORDS];
        positive at = 0, lines = 0;
        while (at < settings.runner.length) lines += settings_line(settings_large->said, settings.runner.length, &at, lines ? other : first, SETTINGS_STATUS) != 0;
        if (!lines) settings_say((string_address)(killed ? WORDS(settings_stopped) : wait_status_code(status) ? WORDS(settings_refused) : WORDS(settings_done)));
        else if (lines == 1) settings_say((string_address)first);
        else settings_join(words, settings_generic_words(settings.job, settings.job_value, words, SETTINGS_WORDS), title, sizeof(title)), settings_card_open(title), settings_say((string_address)(killed ? WORDS(settings_card_stopped) : WORDS(settings_card_back)));
}

/* ---- live feeds, drives, partitions & sortable columns ---- */

struct settings_cursor { const char address_to s; positive n; };
static inline b32 sc_eat(struct settings_cursor address_to c, const char address_to p) { positive l = string_length((string_address)p); return c->n >= l && !memory_compare(c->s, p, l) ? (c->s += l, c->n -= l, true) : false; }
static inline fn sc_spaces(struct settings_cursor address_to c) { while (c->n && c->s[0] == ' ') c->s++, c->n--; }
static inline unsigned long long sc_u64(struct settings_cursor address_to c, unsigned long long cap) { unsigned long long v = 0; for (; c->n && c->s[0] >= '0' && c->s[0] <= '9'; c->s++, c->n--) if (v <= cap) v = v * 10 + (unsigned long long)(c->s[0] - '0'); return v; }
static inline const char address_to sc_word(struct settings_cursor address_to c, positive address_to len) { const char address_to st = c->s; positive n = 0; while (n < c->n && c->s[n] != ' ') n++; c->s += n, c->n -= n; if (len) *len = n; return st; }

static positive settings_find_last(const char address_to line, positive length, const char address_to key)
{
        positive size = string_length((string_address)key), found = length;
        for (positive at = 0; at + size <= length; at++)
                if (!memory_compare(line + at, key, size))
                        found = at;
        return found;
}

static inline fn sc_trim_at(struct settings_cursor address_to c, const char address_to needle)
{
        positive at = settings_find_last(c->s, c->n, needle);
        if (at < c->n)
                c->n = at;
        while (c->n && c->s[c->n - 1] == ' ')
                c->n--;
}

static fn settings_item_label(struct settings_item address_to item, const char address_to name, positive size) { settings_slice(item->label, sizeof(item->label), name, size); }
static fn settings_item_swap(struct settings_item address_to a, struct settings_item address_to b) { struct settings_item tmp = *a; *a = *b, *b = tmp; }

static struct settings_item address_to settings_item_slot(int list, positive at)
{
        if (list < 0 || list >= SETTINGS_LISTS || at >= (positive)SETTINGS_LIST_STEP)
                return null;
        if (at >= settings.item_room[list])
                if (!array_store_reserve(settings.item[list], settings.item_room[list], at, at + 1, 32))
                        return null;
        memory_zero(&settings.item[list][at], sizeof(settings.item[list][at]));
        settings.item[list][at].drive_idx = -1, settings.item[list][at].app = -1;
        return &settings.item[list][at];
}

static fn settings_note_add(int list, positive address_to count, unsigned char where, const char address_to text, positive size)
{
        struct settings_item address_to it = settings_item_slot(list, *count);
        if (it)
                it->kind = SETTINGS_NOTE, it->where = where, settings_item_label(it, text, size), (*count)++;
}

static b32 settings_joinable(const char address_to security)
{
        static const char address_to const ok[] = {"open", "WPA2", "WPA2/3", "WPA3", "PMF"};
        for (positive k = 0; k < sizeof(ok) / sizeof(ok[0]); k++)
                if (string_equals((string_address)security, (string_address)ok[k]))
                        return true;
        return false;
}

static b32 settings_feed_line(positive address_to at, char address_to line, positive room, char address_to address_to text, positive address_to size)
{
        positive length, skip;
        if (*at >= settings.runner.length)
                return false;
        length = settings_keep(settings_large->said, settings.runner.length, at, line, room), skip = settings_label_length(line, length);
        while (length > skip && line[length - 1] == ' ')
                length--;
        line[length] = 0, *text = line + skip, *size = length - skip;
        return true;
}

static fn settings_feed_wifi(void)
{
        enum { WIFI_CAP = 256 };
        positive nets_bytes = ((positive)WIFI_CAP * sizeof(struct ui_wifi_net) + 4095) & ~(positive)4095;
        struct ui_wifi_net address_to nets = (struct ui_wifi_net address_to)settings_alloc_pages(nets_bytes);
        char note[SETTINGS_ITEM_LABEL] = {0};
        int n = nets ? ui_wifi_parse(settings_large->said, settings.runner.length, nets, WIFI_CAP, null, note, sizeof(note)) : 0;
        positive count = 0;
        for (int i = 0; i < n; i++)
        {
                struct settings_item address_to it = settings_item_slot(0, count);
                if (!it) break;
                count++;
                it->kind = SETTINGS_NETWORK, it->dbm = nets[i].dbm, it->bars = nets[i].bars;
                string_copy_bounded((string_address)it->label, (string_address)nets[i].name, sizeof(it->label));
                string_copy_bounded((string_address)it->security, (string_address)nets[i].security, sizeof(it->security));
                it->flags = (nets[i].flags & UI_WIFI_HEARD ? SETTINGS_ITEM_HEARD : 0) | (nets[i].flags & UI_WIFI_JOINED ? SETTINGS_ITEM_JOINED : 0) |
                            (nets[i].flags & UI_WIFI_SAVED ? SETTINGS_ITEM_SAVED : 0) | (nets[i].flags & UI_WIFI_OPEN ? SETTINGS_ITEM_OPEN : 0) |
                            ((nets[i].flags & UI_WIFI_HEARD) && !settings_joinable(it->security) ? SETTINGS_ITEM_CANNOT : 0);
        }
        if (nets)
                system_call_2(syscall(munmap), (positive)nets, nets_bytes);
        // What wifi says is wrong with the radio is a line of the verb's, with a keyed line of its own where it is a text the window knows.
        if (note[0])
        {
                const char address_to said = language_of(note);
                settings_note_add(0, &count, 0, said, string_length((string_address)said));
        }
        settings.item_count[0] = (int)count;
}

// Whether a line of moonwater bluetooth starts with a device's address and two spaces (AA:BB:CC:DD:EE:FF, as the verb says it).
static b32 settings_bluetooth_address(const char address_to text, positive size)
{
        if (size < 19 || text[17] != ' ' || text[18] != ' ')
                return false;
        for (positive at = 0; at < 17; at++)
                if (at % 3 == 2 ? text[at] != ':' : !((text[at] >= '0' && text[at] <= '9') || (text[at] >= 'A' && text[at] <= 'F')))
                        return false;
        return true;
}

/*
        moonwater bluetooth's devices: a paired one is its address, connected or paired, and its name; one the last scan heard and
        nothing paired is its address, near and what it is, and its name; a name kept (bluetooth add) is its name alone. The address
        is the item's port, which pair and forget are given; the add row after them scans.
*/
static fn settings_feed_devices(void)
{
        char line[SETTINGS_PROBE], address_to text;
        const char address_to find = language_of("Find devices nearby");
        positive at, size, count = 0;
        for (at = 0; settings_feed_line(&at, line, sizeof(line), &text, &size);)
        {
                struct settings_cursor c = {text, size};
                struct settings_item address_to it;
                if (!sc_eat(&c, "  ") || !c.n || c.s[0] == ' ')
                        continue;
                if (!(it = settings_item_slot(1, count)))
                        break;
                count++, it->kind = SETTINGS_DEVICE, it->flags = SETTINGS_ITEM_SAVED;
                if (!settings_bluetooth_address(c.s, c.n))
                {
                        settings_item_label(it, c.s, c.n);
                        continue;
                }
                settings_slice(it->port, sizeof(it->port), c.s, 17);
                {
                        positive state = 19, name;
                        while (state < c.n && c.s[state] == ' ')
                                state++;
                        for (name = state; name + 1 < c.n && !(c.s[name] == ' ' && c.s[name + 1] == ' '); name++)
                                ;
                        if (name + 1 >= c.n)
                                name = c.n;
                        settings_slice(it->state, sizeof(it->state), c.s + state, name - state);
                        while (name < c.n && c.s[name] == ' ')
                                name++;
                        settings_item_label(it, name < c.n ? c.s + name : it->port, name < c.n ? c.n - name : 17);
                }
                if (string_has_prefix((string_address)it->state, "near"))
                        it->flags = SETTINGS_ITEM_HEARD;
                else if (string_equals((string_address)it->state, (string_address) "connected"))
                        it->flags |= SETTINGS_ITEM_JOINED;
        }
        {
                struct settings_item address_to add = settings_item_slot(1, count);
                if (add)
                        add->kind = SETTINGS_ADD, settings_item_label(add, find, string_length((string_address)find)), count++;
        }
        settings.item_count[1] = (int)count;
}

static int settings_role_code(const char address_to text, positive length)
{
        static const char address_to const words[] = {"efi", "linux", "swap", "other", "free", "unpartitioned"};
        for (int at = 0; at < 6; at++)
                if (length == string_length((string_address)words[at]) && !memory_compare(text, words[at], length))
                        return at;
        return -1;
}

static const char address_to settings_role_word(unsigned int role)
{
        static const unsigned int ids[] = {LANGUAGE_settings_role_efi, LANGUAGE_settings_role_linux, LANGUAGE_settings_role_swap, LANGUAGE_settings_role_other, LANGUAGE_settings_role_free, LANGUAGE_settings_role_unpartitioned};
        return language_text(ids[role < 5 ? role : 5]);
}

static b32 settings_name_says(const char address_to name, const char address_to word)
{
        positive len = string_length((string_address)word), nlen = string_length((string_address)name);
        for (positive at = 0; len && at + len <= nlen; at++)
                if (!memory_compare_ascii_case(name + at, word, len))
                        return true;
        return false;
}

static char settings_device_note[SETTINGS_ITEM_LABEL], settings_device_port_cell[SETTINGS_ITEM_LABEL], settings_drive_share[SETTINGS_ITEM_LABEL], settings_drive_amount[2 * SETTINGS_SIZE_TEXT + 16];
static char settings_part_size[SETTINGS_SIZE_TEXT], settings_part_share[SETTINGS_ITEM_LABEL], settings_part_label[SETTINGS_ITEM_LABEL];

static long settings_share_of(unsigned long long part, unsigned long long whole, unsigned long long scale)
{
        while (whole >= 1ull << 40)
                whole >>= 1, part >>= 1;
        return whole ? (long)((part * scale + whole / 2) / whole) : 0;
}

static unsigned long long settings_drive_free(const struct settings_item address_to it)
{
        unsigned long long f = 0;
        for (positive at = 0; at < it->segment_count; at++)
                f += it->segment_role[at] == UI_STRIP_FREE ? it->segment_bytes[at] : 0;
        return f;
}

static fn settings_drive_strip(const struct settings_item address_to item, struct ui_row address_to row)
{
        char used_text[SETTINGS_SIZE_TEXT], total_text[SETTINGS_SIZE_TEXT];
        unsigned long long free, used;
        if (!item->segment_count || !item->segment_role)
                return;
        row->tall = true, row->strip_bytes = item->segment_bytes, row->strip_roles = item->segment_role, row->strip_count = item->segment_count;
        free = settings_drive_free(item), used = item->total > free ? item->total - free : 0;
        ui_size_decimal(item->total, total_text, sizeof(total_text)), ui_size_decimal(used, used_text, sizeof(used_text));
        if (item->segment_count == 1 && item->segment_role[0] == UI_STRIP_UNPARTITIONED)
                string_copy_bounded((string_address)settings_drive_share, (string_address)WORDS(settings_role_unpartitioned), sizeof(settings_drive_share)),
                string_copy_bounded((string_address)settings_drive_amount, (string_address)total_text, sizeof(settings_drive_amount));
        else
        {
                long pct = settings_share_of(used, item->total, 100);
                language_format(settings_drive_share, sizeof(settings_drive_share), WORDS(settings_partitioned), free && pct > 99 ? 99l : pct);
                language_format(settings_drive_amount, sizeof(settings_drive_amount), WORDS(settings_used_of), used_text, total_text);
        }
        row->share = settings_drive_share, row->amount = settings_drive_amount;
}

static b32 settings_item_storage(const struct settings_item address_to item) { return item && (item->flags & (SETTINGS_ITEM_DRIVE | SETTINGS_ITEM_DISK)); }
static const char address_to settings_drive_name(const struct settings_item address_to item) { return item->flags & SETTINGS_ITEM_DISK ? item->port : item->label; }
static int settings_partitions_of(const struct settings_item address_to it) { int c = 0; for (positive at = 0; at < it->segment_count; at++) c += it->segment_role[at] < UI_STRIP_FREE; return c; }
static int settings_partitions_owner(int row) { int at; return settings_domain_of(row, &at) == SETTINGS_DOM_SUB && at < settings_sub_count && settings_sub[at].action == SETTINGS_SUB_PARTITIONS ? settings_sub[at].owner : -1; }

static int settings_drive_rows(int row, int count)
{
        const struct settings_item address_to item = settings_item(row);
        int section = settings_section_start(row), next;
        b32 free = false;
        if (!settings_item_storage(item) || !(settings_partitions_of(item) || item->segment_more))
                return count;
        settings_sub_owner = row;
        if ((next = settings_sub_add(section, false, null, "", 0, SETTINGS_SUB_PARTITIONS, 0, count)) == count)
                return count;
        count = next;
        if (!settings_lines_listed(row))
                return count;
        for (int at = 0; at <= (int)item->segment_count + 1; at++)
        {
                int part = at < (int)item->segment_count ? at : at == (int)item->segment_count ? SETTINGS_PART_MORE : SETTINGS_PART_FREE;
                if (part >= 0 && item->segment_role[part] >= UI_STRIP_FREE) { free |= item->segment_role[part] == UI_STRIP_FREE; continue; }
                if ((part == SETTINGS_PART_MORE && !item->segment_more) || (part == SETTINGS_PART_FREE && !free))
                        continue;
                if ((next = settings_sub_add(section, false, null, "", 0, SETTINGS_SUB_PARTITION, part, count)) == count)
                        break;
                count = next;
        }
        return count;
}

static fn settings_part_describe(const struct settings_sub address_to sub, struct ui_row address_to row)
{
        const struct settings_item address_to item = settings_item(sub->owner);
        unsigned long long bytes = 0;
        long tenths;
        row->section = sub->section, row->kind = UI_ROW_SHARE;
        if (!item)
                return;
        if (sub->action == SETTINGS_SUB_PARTITIONS)
        {
                row->label = WORDS(settings_partitions), row->expander = settings_exp_get(sub->owner) ? UI_ROW_EXPANDER_OPEN : UI_ROW_EXPANDER_SHUT;
                settings_part_share[positive_into_string((p8 address_to)settings_part_share, (positive)settings_partitions_of(item))] = 0, row->share = settings_part_share;
                return;
        }
        row->reveal = settings_fold_reveal(sub->owner);
        if (sub->part >= 0 && sub->part < (int)item->segment_count)
        {
                const char address_to name = item->segment_name[sub->part], address_to role = settings_role_word(item->segment_role[sub->part]);
                bytes = item->segment_bytes[sub->part], row->swatch = item->segment_role[sub->part] + 1;
                row->label = name[0] ? name : role, row->aside = name[0] && !settings_name_says(name, role) ? role : null;
        }
        else if (sub->part == SETTINGS_PART_FREE)
                bytes = settings_drive_free(item), row->swatch = UI_STRIP_FREE + 1, row->label = WORDS(settings_role_free);
        else
        {
                unsigned long long shown = 0;
                for (positive at = 0; at < item->segment_count; at++)
                        shown += item->segment_bytes[at];
                bytes = item->total > shown ? item->total - shown : 0;
                language_format(settings_part_label, sizeof(settings_part_label), WORDS(settings_not_shown), (long)item->segment_more);
                row->label = settings_part_label, row->dim = true;
                if (bytes <= SETTINGS_ALIGNMENT)
                        return;
        }
        ui_size_decimal(bytes, settings_part_size, sizeof(settings_part_size));
        tenths = settings_share_of(bytes, item->total, 1000);
        language_format(settings_part_share, sizeof(settings_part_share), WORDS(settings_share), tenths / 10, tenths % 10);
        row->amount = settings_part_size, row->share = settings_part_share;
}

static fn settings_drive_follow(void)
{
        for (int at = 0; at < settings.item_count[2]; at++)
        {
                int key = settings_fold_key(SETTINGS_LIST_ID(2, at));
                struct settings_item address_to it = &settings.item[2][at];
                b32 open = settings_item_storage(it) && settings_drive_is_open(settings_drive_name(it));
                if (key >= 0 && ui_list_folded(&settings.list, key) != open)
                        ui_list_fold(&settings.list, key, open);
        }
}

// A machine linked has no fold: its address, latency, traffic and grants are its row's columns, so it adds no rows under it.
static int settings_link_rows(int row, int count)
{
        (void)row;
        return count;
}


static unsigned short settings_link_parse_grants(const char address_to text, positive size)
{
        unsigned short mask = 0;
        positive at = 0;
        while (at < size && text[at] != ',')
        {
                while (at < size && text[at] == ' ') at++;
                positive start = at;
                while (at < size && text[at] != ' ' && text[at] != ',') at++;
                positive len = at - start;
                for (int k = 0; len && k < SETTINGS_LINK_GRANTS; k++)
                        if (string_length((string_address)settings_link_grants[k].word) == len &&
                            !memory_compare(text + start, settings_link_grants[k].word, len))
                                mask |= (unsigned short)(1u << k);
        }
        return mask;
}

static const char address_to settings_state_word(const char address_to state)
{
        static const struct { const char address_to key; unsigned int text; } table[] = {
            {"allowed", LANGUAGE_settings_state_allowed}, {"blocked", LANGUAGE_settings_state_blocked},
            {"waiting", LANGUAGE_settings_state_waiting}, {"view only", LANGUAGE_settings_state_view_only},
        };
        for (positive at = 0; at < sizeof(table) / sizeof(table[0]); at++)
                if (string_equals((string_address)state, (string_address)table[at].key))
                        return language_text(table[at].text);
        return state;
}

static fn settings_item_port(struct settings_item address_to item, const char address_to text, positive size)
{
        positive state = size, stop, first = 0, from, name;
        while (state > 0 && text[state - 1] != ' ')
                state--;
        for (stop = state; stop > 0 && text[stop - 1] == ' '; stop--)
                ;
        while (first < size && text[first] != ' ')
                first++;
        settings_slice(item->port, sizeof(item->port), text, first);
        if (!state || !stop)
                return settings_item_label(item, text, size);
        settings_slice(item->state, sizeof(item->state), text + state, size - state);
        if (first + 5 > stop || memory_compare(text + first, " usb ", 5))
                return settings_item_label(item, text, stop);
        item->flags |= SETTINGS_ITEM_USB;
        for (from = first + 5; from < stop && text[from] != ' '; from++)
                ;
        for (name = from; name < stop && text[name] == ' '; name++)
                ;
        settings_item_label(item, name < stop ? text + name : text + first + 5, name < stop ? stop - name : from - first - 5);
}

static fn settings_segment_name(char address_to into, const char address_to text, positive size)
{
        positive took = 0;
        into[0] = 0;
        if (!size || (size == 1 && text[0] == '-'))
                return;
        for (positive at = 0; at < size;)
        {
                unsigned char lead = (unsigned char)text[at];
                positive span = lead < 0x80 ? 1 : lead >= 0xf0 ? 4 : lead >= 0xe0 ? 3 : lead >= 0xc0 ? 2 : 1;
                if (took + span >= SETTINGS_SEGMENT_NAME || at + span > size)
                        break;
                for (positive k = 0; k < span; k++)
                        into[took + k] = text[at + k] == '_' ? ' ' : text[at + k];
                took += span, at += span;
        }
        into[took] = 0;
}

static fn settings_item_drive(struct settings_item address_to item, const char address_to name, positive name_len, struct settings_cursor c)
{
        unsigned long long mb = sc_u64(&c, 1000000000000ull);
        settings_item_label(item, name, name_len);
        sc_spaces(&c), sc_eat(&c, "MB"), sc_spaces(&c);
        item->total = mb * 1000000ull;
        ui_size_decimal(item->total, item->size, sizeof(item->size));
        settings_slice(item->state, sizeof(item->state), c.s, c.n);
}

static b32 settings_drive_bind(struct settings_item address_to item, positive address_to used)
{
        if (*used >= settings.drive_room)
                if (!array_store_reserve(settings.drive, settings.drive_room, *used, *used + 1, 8))
                        return false;
        memory_zero(&settings.drive[*used], sizeof(settings.drive[*used]));
        item->drive_idx = (int)(*used)++;
        return true;
}

static fn settings_feed_hardware(void)
{
        char line[SETTINGS_PROBE], address_to text;
        positive at, size, count = 0, hidden = 0, drives = 0;
        b32 open = false;
        int last_idx = -1;
        unsigned long long spanned = 0;

        for (at = 0; settings_feed_line(&at, line, sizeof(line), &text, &size);)
        {
                struct settings_cursor c = {text, size};
                if (sc_eat(&c, "    "))
                {
                        struct settings_item address_to last = last_idx >= 0 ? &settings.item[2][last_idx] : null;
                        if (sc_eat(&c, "part "))
                        {
                                struct settings_item address_to d = open && count ? &settings.item[2][count - 1] : null;
                                struct settings_drive address_to drv = d && d->drive_idx >= 0 ? &settings.drive[d->drive_idx] : null;
                                unsigned long long bytes;
                                positive rlen, nlen;
                                int code;
                                sc_word(&c, null), sc_spaces(&c), bytes = sc_u64(&c, 1844674407370955160ull), sc_spaces(&c);
                                const char address_to role = sc_word(&c, &rlen); // the word first: its length is what it sets, and the call below reads it
                                code = settings_role_code(role, rlen), sc_spaces(&c);
                                const char address_to named = sc_word(&c, &nlen); // the name is one word: what the line says after it (fs ...) is not the strip's
                                if (d) spanned = spanned + bytes < spanned ? ~0ull : spanned + bytes, d->total = spanned > d->total ? spanned : d->total;
                                if (d && drv && code >= 0 && d->segment_count < SETTINGS_SEGMENTS && (code != 4 || bytes > SETTINGS_ALIGNMENT))
                                        drv->bytes[d->segment_count] = bytes, settings_segment_name(drv->name[d->segment_count], named, nlen),
                                        drv->role[d->segment_count++] = (unsigned char)code;
                        }
                        else if (open && count && sc_eat(&c, "more "))
                        {
                                unsigned long long more = sc_u64(&c, 65535);
                                settings.item[2][count - 1].segment_more = more > 65535 ? 65535 : (unsigned short)more;
                        }
                        else if (sc_eat(&c, "drive "))
                        {
                                struct settings_item address_to port = last;
                                unsigned long long mb;
                                open = port && port->kind == SETTINGS_PORT && !(port->flags & SETTINGS_ITEM_DISK);
                                sc_word(&c, null), sc_spaces(&c), mb = sc_u64(&c, 1000000000000ull), spanned = 0;
                                if (open)
                                        port->flags |= SETTINGS_ITEM_DISK, port->total = mb * 1000000ull, ui_size_decimal(port->total, port->size, sizeof(port->size)),
                                        open = settings_drive_bind(port, &drives);
                        }
                        else
                        {
                                if (sc_eat(&c, "where ") && last && (last->flags & SETTINGS_ITEM_DRIVE))
                                        last->where = sc_eat(&c, "external")
                                                          ? (c.n >= 3 && !memory_compare(c.s + c.n - 3, " sd", 3) ? SETTINGS_WHERE_SD : SETTINGS_WHERE_EXTERNAL)
                                                          : SETTINGS_WHERE_INTERNAL;
                                open = false;
                        }
                        continue;
                }
                open = false;
                if (sc_eat(&c, "  ") && c.n && c.s[0] != ' ')
                {
                        struct settings_cursor whole = c;
                        positive nlen;
                        const char address_to name;
                        struct settings_item address_to it = settings_item_slot(2, count);
                        if (!it) { hidden++, last_idx = -1; continue; }
                        name = sc_word(&c, &nlen), open = sc_eat(&c, " drive ");
                        it->kind = open ? SETTINGS_NOTE : SETTINGS_PORT, it->where = open ? SETTINGS_WHERE_INTERNAL : SETTINGS_WHERE_EXTERNAL;
                        it->flags = (whole.n > 8 && !memory_compare(whole.s + whole.n - 8, " allowed", 8) ? SETTINGS_ITEM_JOINED : 0) | (open ? SETTINGS_ITEM_DRIVE : 0);
                        spanned = 0, last_idx = (int)count;
                        if (open) settings_item_drive(it, name, nlen, c), open = settings_drive_bind(it, &drives);
                        else settings_item_port(it, whole.s, whole.n);
                        count++;
                }
        }
        settings.drive_count = drives;
        for (positive i = 0; i < count; i++)
                if (settings.item[2][i].drive_idx >= 0)
                {
                        struct settings_drive address_to drv = &settings.drive[settings.item[2][i].drive_idx];
                        settings.item[2][i].segment_role = drv->role, settings.item[2][i].segment_bytes = drv->bytes, settings.item[2][i].segment_name = drv->name;
                }
        for (positive a = 1; a < count; a++)
                for (positive b = a; b > 0 && settings_device_section(&settings.item[2][b]) < settings_device_section(&settings.item[2][b - 1]); b--)
                        settings_item_swap(&settings.item[2][b], &settings.item[2][b - 1]);
        if ((hidden += settings.runner.cut_rows))
        {
                char note[SETTINGS_ITEM_LABEL];
                language_format(note, sizeof(note), WORDS(settings_not_shown), (long)hidden);
                settings_note_add(2, &count, count ? settings.item[2][count - 1].where : SETTINGS_WHERE_NONE, note, string_length((string_address)note));
        }
        if (!count) settings_note_add(2, &count, SETTINGS_WHERE_NONE, WORDS(settings_device_none), string_length((string_address)WORDS(settings_device_none)));
        settings.item_count[2] = (int)count, settings_drive_follow();
}

static fn settings_feed_links(void)
{
        char line[SETTINGS_PROBE], address_to text;
        char self_state[48] = {0};
        b32 self_on = false;
        positive at, size, count = 0;
        for (at = 0; settings_feed_line(&at, line, sizeof(line), &text, &size);)
        {
                struct settings_cursor c = {text, size};
                if (!self_state[0] && sc_eat(&c, "link ") && c.n)
                {
                        sc_trim_at(&c, "  next:");
                        settings_slice(self_state, sizeof(self_state), c.s, c.n);
                        self_on = (c.n >= 2 && !memory_compare(c.s, "on", 2)) || (c.n >= 7 && !memory_compare(c.s, "running", 7));
                }
                else if (sc_eat(&c, "  this machine  ") && c.n)
                {
                        struct settings_item address_to it = settings_item_slot(3, count);
                        positive allow_at;
                        if (!it) continue;
                        sc_trim_at(&c, "  next:");
                        it->kind = SETTINGS_LINK, it->where = 0, it->flags = self_on ? SETTINGS_ITEM_JOINED : 0;
                        it->grants = (1u << SETTINGS_LINK_GRANTS) - 1;
                        if ((allow_at = settings_find_last(c.s, c.n, "  allow ")) < c.n)
                        {
                                it->grants = settings_link_parse_grants(c.s + allow_at + 8, c.n - allow_at - 8);
                                c.n = allow_at;
                        }
                        settings_link_global_grants = it->grants;
                        settings_slice(it->access, sizeof(it->access), self_state, string_length((string_address)self_state));
                        if (sc_eat(&c, "no key yet"))
                        {
                                string_copy_bounded((string_address)it->label, (string_address)WORDS(settings_link_self), sizeof(it->label));
                                string_copy_bounded((string_address)it->detail, (string_address)WORDS(settings_link_no_key), sizeof(it->detail));
                        }
                        else
                        {
                                positive name_len = 0;
                                while (name_len + 1 < c.n && (c.s[name_len] != ' ' || c.s[name_len + 1] != ' '))
                                        name_len++;
                                settings_item_label(it, c.s, name_len);
                                c.s += name_len, c.n -= name_len;
                                while (c.n && c.s[0] == ' ') c.s++, c.n--;
                                if (c.n)
                                {
                                        positive key_len = 0;
                                        while (key_len < c.n && c.s[key_len] != ' ')
                                                key_len++;
                                        positive show = key_len > 8 ? 8 : key_len;
                                        settings_slice(it->detail, sizeof(it->detail), c.s, show);
                                        if (key_len > 8)
                                                settings_cat(it->detail, sizeof(it->detail), string_length((string_address)it->detail), "...");
                                        c.s += key_len, c.n -= key_len;
                                        while (c.n && c.s[0] == ' ') c.s++, c.n--;
                                        if (c.n)
                                        {
                                                char rest[SETTINGS_ITEM_LABEL];
                                                settings_slice(rest, sizeof(rest), c.s, c.n);
                                                settings_cat_sep(it->detail, sizeof(it->detail), string_length((string_address)it->detail), "  ", rest);
                                        }
                                }
                        }
                        count++;
                }
                else if (sc_eat(&c, "      ") && c.n && c.s[0] != ' ')
                {
                        if (count && settings.item[3][count - 1].kind == SETTINGS_LINK && settings.item[3][count - 1].where == 1 && (sc_trim_at(&c, "  next:"), c.n))
                        {
                                struct settings_item address_to it = &settings.item[3][count - 1];
                                char piece[SETTINGS_ITEM_LABEL];
                                positive pos;
                                settings_slice(piece, sizeof(piece), c.s, c.n);
                                if (it->link_state == SETTINGS_LINK_SWITCHED_OFF)
                                        ;
                                else if (c.n >= 8 && !memory_compare(c.s, "open now", 8))
                                {
                                        it->flags |= SETTINGS_ITEM_JOINED, it->state[0] = 0, it->link_state = SETTINGS_LINK_ONLINE;
                                }
                                else if (c.n >= 20 && !memory_compare(c.s, "not heard since boot", 20))
                                {
                                        if (!it->state[0] && !it->link_state)
                                                it->link_state = SETTINGS_LINK_OFFLINE;
                                }
                                else if (c.n >= 22 && !memory_compare(c.s, "its key does not match", 22))
                                {
                                        it->state[0] = 0, it->link_state = SETTINGS_LINK_MISMATCH;
                                        if (c.n > 24 && c.s[22] == ':' && c.s[23] == ' ')
                                        {
                                                positive s1 = 24;
                                                while (s1 < c.n && c.s[s1] != ' ') s1++;
                                                settings_slice(it->link_addr, sizeof(it->link_addr), c.s + 24, s1 - 24);
                                        }
                                }
                                else if (c.n >= 6 && !memory_compare(c.s, "heard ", 6) && !it->state[0] && !it->link_state)
                                {
                                        struct settings_cursor hc = {c.s, c.n};
                                        sc_trim_at(&hc, " from ");
                                        settings_slice(it->state, sizeof(it->state), hc.s, hc.n);
                                        if (it->state[0] == 'h') it->state[0] = 'H';
                                }
                                if ((pos = settings_find_last(c.s, c.n, "from ")) < c.n)
                                {
                                        positive s0 = pos + 5, s1 = s0;
                                        while (s1 < c.n && c.s[s1] != ' ' && c.s[s1] != ';') s1++;
                                        if (s1 > s0)
                                                settings_slice(it->link_addr, sizeof(it->link_addr), c.s + s0, s1 - s0);
                                }
                                else if ((pos = settings_find_last(c.s, c.n, "last address ")) < c.n && !it->link_addr[0])
                                {
                                        positive s0 = pos + 13, s1 = s0;
                                        while (s1 < c.n && c.s[s1] != ' ' && c.s[s1] != ';') s1++;
                                        if (s1 > s0)
                                                settings_slice(it->link_addr, sizeof(it->link_addr), c.s + s0, s1 - s0);
                                }
                                if ((pos = settings_find_last(c.s, c.n, "rtt ")) < c.n)
                                {
                                        positive s0 = pos + 4, s1 = s0;
                                        while (s1 < c.n && !(c.s[s1] == ' ' && s1 + 1 < c.n && c.s[s1 + 1] == ' ')) s1++;
                                        if (s1 > s0)
                                                settings_slice(it->link_rtt, sizeof(it->link_rtt), c.s + s0, s1 - s0);
                                }
                                // The packets sent and received (open now, an up arrow and N, a down arrow and M, pkts): each its column's number.
                                for (int way = 0; way < 2; way++)
                                        if ((pos = settings_find_last(c.s, c.n, way ? "\xe2\x86\x93" : "\xe2\x86\x91")) < c.n)
                                        {
                                                positive s0 = pos + 3, s1 = s0;
                                                while (s1 < c.n && c.s[s1] >= '0' && c.s[s1] <= '9') s1++;
                                                if (s1 > s0)
                                                        settings_slice(way ? it->link_down : it->link_up, sizeof(it->link_up), c.s + s0, s1 - s0);
                                        }
                                settings_cat_sep(it->detail, sizeof(it->detail), string_length((string_address)it->detail), "; ", piece);
                        }
                }
                else if (sc_eat(&c, "  ") && c.n > 2 && c.s[0] != ' ')
                {
                        positive may_at = settings_find_last(c.s, c.n, "...  may ");
                        if (may_at < c.n)
                        {
                                positive cut = 0, grp_at;
                                struct settings_cursor grants = {c.s + may_at + 9, c.n - may_at - 9};
                                struct settings_item address_to it = settings_item_slot(3, count);
                                if (!it) continue;
                                while (cut + 1 < c.n && (c.s[cut] != ' ' || c.s[cut + 1] != ' ')) cut++;
                                sc_trim_at(&grants, "  next:");
                                it->kind = SETTINGS_LINK, it->where = 1, it->flags = SETTINGS_ITEM_SAVED, it->link_state = 0;
                                // A machine switched off says so last (", off"): it is kept, with its grants, and no link opens to it.
                                if (grants.n >= 5 && !memory_compare(grants.s + grants.n - 5, ", off", 5))
                                        grants.n -= 5, it->link_state = SETTINGS_LINK_SWITCHED_OFF;
                                it->grants = settings_link_parse_grants(grants.s, grants.n);
                                if ((grp_at = settings_find_last(grants.s, grants.n, ", in group ")) < grants.n)
                                {
                                        settings_slice(it->link_group, sizeof(it->link_group), grants.s + grp_at + 11, grants.n - grp_at - 11);
                                        grants.n = grp_at;
                                }
                                settings_slice(it->access, sizeof(it->access), grants.s, grants.n);
                                settings_item_label(it, c.s, cut);
                                count++;
                        }
                        else if (sc_eat(&c, "nobody")) settings_note_add(3, &count, 1, text + 2, size - 2);
                }
        }
        // After the machines linked, the add row: its ways a code shown for another machine and another's code typed (settings_link_way).
        {
                struct settings_item address_to add = settings_item_slot(3, count);
                if (add)
                        add->kind = SETTINGS_ADD, add->where = 1, settings_item_label(add, WORDS(settings_link_add), string_length((string_address)WORDS(settings_link_add))), count++;
        }
        // And beside it, the purge of the machines not connected: the registry's row of it (.way 3), a row of the list (SETTINGS_LIST_ACTION).
        {
                int purge = settings_way_row(3);
                struct settings_item address_to it = purge >= 0 ? settings_item_slot(3, count) : null;
                if (it)
                        it->kind = SETTINGS_LIST_ACTION, it->where = 3,
                        settings_item_label(it, settings_rows[purge].label, string_length((string_address)settings_rows[purge].label)), count++;
        }
        settings.item_count[3] = (int)count;
}

// A line kept in settings.startup_text as settings_keep keeps one (a terminal's escapes out, a tab a blank, no other control byte), ended
// by a 0: where it starts, or the room's end when it could not grow.
static positive settings_startup_keep(const char address_to text, positive size)
{
        positive at = settings.startup_used, made = at;
        if (!array_store_reserve(settings.startup_text, settings.startup_room, at, at + size + 1, 4096))
                return settings.startup_room;
        for (positive k = 0; k < size;)
        {
                char c = text[k++];
                if (c == 0x1b)
                {
                        if (k < size && text[k] == '[')
                                for (k++; k < size && (text[k] < 0x40 || text[k] > 0x7e); k++)
                                        ;
                        k += k < size;
                        continue;
                }
                if (c == '\t')
                        c = ' ';
                if ((unsigned char)c >= ' ' && c != 0x7f)
                        settings.startup_text[made++] = c;
        }
        settings.startup_text[made] = 0, settings.startup_used = made + 1;
        return at;
}

/*
        The Boot group's list, as desktop startup says it: a line each, "startup N LINE" (N from 1, LINE an entry: registry.c's
        setting_startup_entry) or "startup none", the runner's label before each. An entry is an item in its place, its line kept whole in
        settings.startup_text (no line is cut: it grows as it fills; a control byte in it is a blank, as settings_keep makes one); after
        them a note of the lines the runner did not keep, where it cut its output, and the add row. An app's id is looked up in the
        registry (ui_apps, read again where its directories changed): its name, as a stranger's words are written, is the item's label.
*/
static fn settings_feed_startup(void)
{
        const char address_to said = settings_large->said;
        positive length = settings.runner.length, at = 0, count = 0;

        settings.startup_used = 0;
        ui_apps_fresh(ui_kit_time());
        while (at < length)
        {
                positive start = at, kept, skip;
                struct settings_cursor c;
                struct setting_startup e;
                struct settings_item address_to it;

                while (at < length && said[at] != '\n')
                        at++;
                kept = settings_startup_keep(said + start, at - start), at += at < length;
                if (kept >= settings.startup_room)
                        continue;
                c.s = settings.startup_text + kept, c.n = string_length((string_address)c.s);
                skip = settings_label_length(c.s, c.n), c.s += skip, c.n -= skip;
                sc_spaces(&c);
                if (!sc_eat(&c, "startup") || !c.n || c.s[0] != ' ' || (sc_spaces(&c), !c.n) || c.s[0] < '1' || c.s[0] > '9' ||
                    (sc_u64(&c, 0), sc_spaces(&c), !setting_startup_entry(c.s, c.n, &e)) || !(it = settings_item_slot(SETTINGS_STARTUP_LIST, count)))
                {
                        settings.startup_used = kept;
                        continue;
                }
                it->kind = SETTINGS_STARTUP, it->line_at = (positive)(c.s - settings.startup_text), count++;
                if (e.app)
                {
                        char id[WINDOWS_APP_ID];
                        it->app = e.id_length < sizeof(id) ? (settings_slice(id, sizeof(id), e.id, e.id_length), ui_apps_find(id)) : -1;
                        if (it->app >= 0)
                                ui_label_foreign(it->label, sizeof(it->label), (const p8 address_to)ui_apps_name(it->app), string_length((string_address)ui_apps_name(it->app)));
                        else
                                ui_label_foreign(it->label, sizeof(it->label), (const p8 address_to)e.id, e.id_length);
                }
        }
        if (settings.runner.cut_lines)
        {
                char note[SETTINGS_ITEM_LABEL];
                language_format(note, sizeof(note), WORDS(settings_not_shown), (long)settings.runner.cut_lines);
                settings_note_add(SETTINGS_STARTUP_LIST, &count, 0, note, string_length((string_address)note));
        }
        {
                struct settings_item address_to add = settings_item_slot(SETTINGS_STARTUP_LIST, count);
                if (add)
                        add->kind = SETTINGS_ADD, settings_item_label(add, WORDS(settings_startup_add), string_length((string_address)WORDS(settings_startup_add))), count++;
        }
        settings.item_count[SETTINGS_STARTUP_LIST] = (int)count;
}

/*
        The Security group's list, as moonwater keys says it (settings_state.h reads each line): an area's line starts its section, a key's
        line is an item of it (its name the label, its id in port, its kind in access, its state and its fingerprint in detail, and the
        actions the window offers for it, a bit each, in grants), and after the link's keys comes the add row, whose ways import a key file
        and make a group (the registry's rows of them, .way 4 and 5). The command says what each key takes; the window keeps no rules of its
        own.
*/
static fn settings_feed_keys(void)
{
        char line[SETTINGS_PROBE], address_to text;
        positive at, size, count = 0;
        int area = SETTINGS_KEYS_WATERLINK;
        b32 added[SETTINGS_KEYS_AREAS] = {0};

        for (at = 0; settings_feed_line(&at, line, sizeof(line), &text, &size);)
        {
                struct settings_key_line key;
                struct settings_item address_to it;
                int started = settings_keys_area(text, size);

                if (started >= 0)
                {
                        // Waterlink, SSH, and Trust each end with an Add key row before the next area starts.
                        if (area != started && area >= SETTINGS_KEYS_WATERLINK && area <= SETTINGS_KEYS_TRUST && !added[area] &&
                            (it = settings_item_slot(SETTINGS_KEYS_LIST, count)))
                                it->kind = SETTINGS_ADD, it->where = (unsigned char)area, count++, added[area] = true,
                                settings_item_label(it, WORDS(settings_keys_add), string_length((string_address)WORDS(settings_keys_add)));
                        area = started;
                        continue;
                }
                if (!settings_keys_line(text, size, &key) || !(it = settings_item_slot(SETTINGS_KEYS_LIST, count)))
                        continue;
                it->kind = SETTINGS_KEY, it->where = (unsigned char)area, it->grants = (unsigned char)settings_keys_offered(&key);
                settings_item_label(it, key.name, string_length((string_address)key.name));
                string_copy_bounded((string_address)it->port, (string_address)key.id, sizeof(it->port));
                string_copy_bounded((string_address)it->access, (string_address)key.kind, sizeof(it->access));
                string_copy_bounded((string_address)it->state, (string_address)key.state, sizeof(it->state));
                string_copy_bounded((string_address)it->detail, (string_address)key.fingerprint, sizeof(it->detail));
                count++;
        }
        if (area >= SETTINGS_KEYS_WATERLINK && area <= SETTINGS_KEYS_TRUST && !added[area])
        {
                struct settings_item address_to it = settings_item_slot(SETTINGS_KEYS_LIST, count);
                if (it)
                        it->kind = SETTINGS_ADD, it->where = (unsigned char)area, count++, added[area] = true,
                        settings_item_label(it, WORDS(settings_keys_add), string_length((string_address)WORDS(settings_keys_add)));
        }
        if (settings.runner.cut_lines)
        {
                char note[SETTINGS_ITEM_LABEL];
                language_format(note, sizeof(note), WORDS(settings_not_shown), (long)settings.runner.cut_lines);
                settings_note_add(SETTINGS_KEYS_LIST, &count, SETTINGS_KEYS_OTHER, note, string_length((string_address)note));
        }
        settings.item_count[SETTINGS_KEYS_LIST] = (int)count;
}

static fn settings_ai_add(positive address_to count, unsigned char where, const char address_to label,
                          const char address_to kind, const char address_to state, const char address_to detail)
{
        struct settings_item address_to it;
        if (*count >= SETTINGS_AI_MAX_ITEMS || !(it = settings_item_slot(SETTINGS_AI_LIST, *count)))
                return;
        it->kind = SETTINGS_AI, it->where = where;
        settings_item_label(it, label, string_length((string_address)label));
        string_copy_bounded((string_address)it->access, (string_address)kind, sizeof(it->access));
        string_copy_bounded((string_address)it->state, (string_address)state, sizeof(it->state));
        string_copy_bounded((string_address)it->detail, (string_address)detail, sizeof(it->detail));
        (*count)++;
}

static fn settings_feed_ai(void)
{
        static struct ai_inventory inv;
        struct ai_route rt;
        positive count = 0;

        ai_discover(&inv);
        if (ai_route_pick(&inv, null, AI_TIER_EXTERNAL, &rt))
                settings_ai_add(&count, SETTINGS_AI_ROUTE, rt.server_name[0] ? rt.server_name : "Default",
                                ai_tier_name(rt.tier), ai_tier_name(inv.policy.max_tier),
                                rt.model[0] ? rt.model : rt.endpoint);
        else
                settings_ai_add(&count, SETTINGS_AI_ROUTE, "No active route", "Policy",
                                ai_tier_name(inv.policy.max_tier), "Configure a local, peer, or external provider");

        for (positive s = 0; s < inv.server_count; s++)
                settings_ai_add(&count, SETTINGS_AI_SERVERS, inv.servers[s].name, "Server",
                                inv.servers[s].running ? "running" : "installed", inv.servers[s].bin);
        if (!inv.server_count)
        {
                const char address_to note = "No local AI servers found";
                settings_note_add(SETTINGS_AI_LIST, &count, SETTINGS_AI_SERVERS, note, string_length((string_address)note));
        }
        if (count < SETTINGS_AI_MAX_ITEMS)
        {
                struct settings_item address_to add = settings_item_slot(SETTINGS_AI_LIST, count);
                if (add)
                        add->kind = SETTINGS_ADD, add->where = SETTINGS_AI_SERVERS,
                        settings_item_label(add, "Add server", 10), count++;
        }

        for (positive e = 0; e < inv.external_count; e++)
                settings_ai_add(&count, SETTINGS_AI_EXTERNALS, inv.externals[e].name, ai_dialect_name(inv.externals[e].dialect),
                                inv.externals[e].has_key ? "key" : "nokey", inv.externals[e].endpoint);
        if (!inv.external_count)
        {
                const char address_to note = "No external AI providers configured";
                settings_note_add(SETTINGS_AI_LIST, &count, SETTINGS_AI_EXTERNALS, note, string_length((string_address)note));
        }
        if (count < SETTINGS_AI_MAX_ITEMS)
        {
                struct settings_item address_to add = settings_item_slot(SETTINGS_AI_LIST, count);
                if (add)
                        add->kind = SETTINGS_ADD, add->where = SETTINGS_AI_EXTERNALS,
                        settings_item_label(add, "Add external provider", 21), count++;
        }

        for (positive m = 0; m < inv.model_count; m++)
                settings_ai_add(&count, SETTINGS_AI_MODELS, inv.models[m].name, inv.models[m].source,
                                inv.models[m].state, inv.models[m].path);
        if (!inv.model_count)
        {
                const char address_to note = "No local AI models found";
                settings_note_add(SETTINGS_AI_LIST, &count, SETTINGS_AI_MODELS, note, string_length((string_address)note));
        }

        for (positive a = 0; a < inv.app_count; a++)
                settings_ai_add(&count, SETTINGS_AI_APPS, inv.apps[a].name, inv.apps[a].kind,
                                "installed", inv.apps[a].launch);
        if (!inv.app_count)
        {
                const char address_to note = "No AI apps found";
                settings_note_add(SETTINGS_AI_LIST, &count, SETTINGS_AI_APPS, note, string_length((string_address)note));
        }
        settings.item_count[SETTINGS_AI_LIST] = (int)count;
}

static struct ui_columns address_to settings_columns_for(int list)
{
        // Waterlink's: a machine's name, its address, latency, packets and group, its switch, and from SETTINGS_LINK_GRANT_COLUMN a check
        // of each grant, turned in its cell. A grant's column is titled by its own word in settings_link_grants, not here: the three the
        // cast engine added to that table had no title in this one, and showed the Devices table's fallback below (Port) over their checks.
        static const struct { unsigned char count, at_end; unsigned short w[UI_COLUMNS_MOST]; unsigned int title_id[UI_COLUMNS_MOST]; } specs[SETTINGS_LISTS] = {
            {4, 3, {0, 84, 84, 72},   {LANGUAGE_files_column_name, LANGUAGE_settings_column_status, LANGUAGE_settings_column_security, LANGUAGE_settings_column_signal}},
            {2, 1, {0, 100, 0, 0},    {LANGUAGE_files_column_name, LANGUAGE_settings_column_status, 0, 0}},
            {4, 3, {0, 108, 84, 128}, {LANGUAGE_files_column_name, 0, LANGUAGE_settings_column_status, LANGUAGE_settings_column_access}},
            {SETTINGS_LINK_COLUMNS, 0, {0, 150, 72, 64, 64, 72, 52},
             {LANGUAGE_files_column_name, LANGUAGE_settings_link_address, LANGUAGE_settings_link_latency, LANGUAGE_settings_link_up,
              LANGUAGE_settings_link_down, LANGUAGE_settings_link_group, LANGUAGE_settings_column_on}},
            // The startup list's: a program (or a command), its command, and a check that starts it; its order is the person's (no sort).
            {SETTINGS_STARTUP_COLUMNS, 0, {0, 220, 52}, {LANGUAGE_settings_startup_program, LANGUAGE_settings_startup_command, LANGUAGE_settings_column_on}},
            // The keys': a key's name, its kind, its id, its state and its fingerprint; each area keeps the command's order (no sort).
            {SETTINGS_KEYS_COLUMNS, 0, {0, 96, 96, 64, 150},
             {LANGUAGE_files_column_name, LANGUAGE_files_column_type, LANGUAGE_settings_keys_id, LANGUAGE_settings_column_status,
              LANGUAGE_settings_keys_fingerprint}},
            // The AI group's: name, kind, status and location; sectioned into servers, models and apps.
            {SETTINGS_AI_COLUMNS, 0, {0, 96, 84, 180},
             {LANGUAGE_files_column_name, LANGUAGE_files_column_type, LANGUAGE_settings_column_status, 0}},
        };
        struct ui_columns address_to c;
        if (!settings_large || list < 0 || list >= SETTINGS_LISTS)
                return null;
        // Each table's name, which the columns a person hid in it are kept by (ui_columns.key).
        static const char address_to const keys[SETTINGS_LISTS] = {"settings.wifi", "settings.bluetooth", "settings.devices", "settings.waterlink", "settings.startup",
                                                                   "settings.keys", "settings.ai"};
        c = &settings_large->columns[list];
        if (!c->count)
        {
                c->sorted = c->hover = c->held = -1, c->count = specs[list].count, c->key = keys[list];
                for (int k = 1; k < specs[list].count; k++)
                        c->width[k] = list == 3 && k >= SETTINGS_LINK_GRANT_COLUMN ? SETTINGS_LINK_GRANT_W : specs[list].w[k];
                if (specs[list].at_end)
                        c->at_end[specs[list].at_end] = true;
        }
        for (int k = 0; k < specs[list].count; k++)
        {
                unsigned int id = list == 3 && k >= SETTINGS_LINK_GRANT_COLUMN ? settings_link_grants[k - SETTINGS_LINK_GRANT_COLUMN].column : specs[list].title_id[k];
                c->title[k] = list == 3 && k == SETTINGS_LINK_GRANT_COLUMN + 8 ? language_of("AI")
                              : list == SETTINGS_AI_LIST && k == 3 ? language_of("Location")
                              : id ? language_text(id) : language_of("Port");
        }
        return c;
}

// Two numbers said as words (12, 3.4 ms): the longer run of leading digits is the larger, then digit by digit; none is the least.
static int settings_number_compare(const char address_to a, const char address_to b)
{
        positive da = 0, db = 0;
        while (a[da] >= '0' && a[da] <= '9') da++;
        while (b[db] >= '0' && b[db] <= '9') db++;
        if (da != db)
                return da < db ? -1 : 1;
        return (int)string_compare((string_address)a, (string_address)b);
}

static int settings_list_compare(int list, int col, const struct settings_item address_to a, const struct settings_item address_to b)
{
        int cmp = 0;
        // Waterlink's machines: by their address and group as words, their latency and packets as numbers, or by whether a check is on.
        if (list == 3 && col == SETTINGS_LINK_ON_COLUMN)
                cmp = (a->link_state == SETTINGS_LINK_SWITCHED_OFF) - (b->link_state == SETTINGS_LINK_SWITCHED_OFF);
        else if (list == 3 && (col == 1 || col == SETTINGS_LINK_GROUP_COLUMN))
                cmp = string_compare((string_address)(col == 1 ? a->link_addr : a->link_group), (string_address)(col == 1 ? b->link_addr : b->link_group));
        else if (list == 3 && col >= 2 && col <= SETTINGS_LINK_DOWN_COLUMN)
                cmp = settings_number_compare(col == 2 ? a->link_rtt : col == SETTINGS_LINK_UP_COLUMN ? a->link_up : a->link_down,
                                              col == 2 ? b->link_rtt : col == SETTINGS_LINK_UP_COLUMN ? b->link_up : b->link_down);
        else if (list == 3 && col >= SETTINGS_LINK_GRANT_COLUMN && col < SETTINGS_LINK_COLUMNS)
                cmp = (int)(b->grants >> (col - SETTINGS_LINK_GRANT_COLUMN) & 1u) - (int)(a->grants >> (col - SETTINGS_LINK_GRANT_COLUMN) & 1u);
        else
        switch (list * 4 + col)
        {
        case 1:  cmp = (a->flags & SETTINGS_ITEM_JOINED ? 0 : a->flags & SETTINGS_ITEM_SAVED ? 1 : 2) - (b->flags & SETTINGS_ITEM_JOINED ? 0 : b->flags & SETTINGS_ITEM_SAVED ? 1 : 2); break;
        case 2:  cmp = (int)string_compare_folded((string_address)a->security, (string_address)b->security); break;
        case 3:  { int ha = (a->flags & SETTINGS_ITEM_HEARD) != 0, hb = (b->flags & SETTINGS_ITEM_HEARD) != 0; cmp = ha != hb ? ha - hb : (int)a->dbm - (int)b->dbm; break; }
        case 9:  cmp = (int)string_compare_folded((string_address)a->port, (string_address)b->port); break;
        case 10: cmp = (int)string_compare_folded((string_address)settings_state_word(a->state), (string_address)settings_state_word(b->state)); break;
        case 11: cmp = ((a->flags & SETTINGS_ITEM_JOINED) ? 0 : 1) - ((b->flags & SETTINGS_ITEM_JOINED) ? 0 : 1); break;
        }
        return cmp ? cmp : (int)string_compare_folded((string_address)a->label, (string_address)b->label);
}

static b32 settings_item_sortable(int list, const struct settings_item address_to it) { return it->kind != SETTINGS_NOTE && it->kind != SETTINGS_ADD && it->kind != SETTINGS_LIST_ACTION && list != SETTINGS_STARTUP_LIST && list != SETTINGS_KEYS_LIST && list != SETTINGS_AI_LIST && (list != 2 || settings_device_section(it) == 1) && (list != 3 || it->where == 1); }

/* The sort of a list's column: the kit orders the ids of each run of sortable items of one list (ui_list_order_range); the items
   themselves do not move, so the rows keep their ids and the section adjacency the items keep. */
static int settings_sort_list_now, settings_sort_col_now;
static int settings_sort_by_id(int a, int b)
{
        const struct settings_item address_to x = settings_item(a), address_to y = settings_item(b);
        return x && y ? settings_list_compare(settings_sort_list_now, settings_sort_col_now, x, y) : 0;
}

static fn settings_sort_run(int list, int from, int to)
{
        struct ui_columns address_to c = settings_columns_for(list);
        if (!c || c->sorted < 0)
                return;
        settings_sort_list_now = list, settings_sort_col_now = c->sorted;
        ui_list_order_range(&settings.list, from, to, settings_sort_by_id, c->descending);
}

// Runs of sortable items of one list, in the list's ids as they were added: each run is sorted where it stands.
static fn settings_sort_runs(void)
{
        int run = -1, run_list = -1;
        for (int at = 0; at <= settings.list.count; at++)
        {
                int id = at < settings.list.count ? settings.list.id[at] : 0, list = at < settings.list.count ? settings_list_of(id) : -1;
                const struct settings_item address_to it = list >= 0 ? settings_item(id) : null;
                b32 here = it && settings_item_sortable(list, it);
                if (run >= 0 && (!here || list != run_list))
                        settings_sort_run(run_list, run, at), run = -1;
                if (here && run < 0)
                        run = at, run_list = list;
        }
}

static fn settings_focus_keep(int list, char address_to keep, positive room)
{
        keep[0] = 0;
        // The startup list's entries may name one app twice: the keys stay on the place, which the person's changes keep (settings_startup_apply).
        if (settings_list_of(settings.list.focus) == list && list != SETTINGS_STARTUP_LIST && settings_item(settings.list.focus))
                string_copy_bounded((string_address)keep, (string_address)settings_item(settings.list.focus)->label, room);
}

static fn settings_focus_restore(int list, const char address_to keep, int fallback)
{
        int found = fallback;
        if (!keep[0])
                return;
        for (int e = 0; e < settings.item_count[list]; e++)
                if (string_equals((string_address)settings.item[list][e].label, (string_address)keep)) { found = e; break; }
        if (found >= 0)
                settings.list.focus = SETTINGS_LIST_ID(list, found);
}

static fn settings_columns_sorted(struct ui_columns address_to hit)
{
        (void)hit;
        settings_rebuild();
}

static positive settings_list_sum(int list)
{
        positive sum = SETTINGS_FNV64_SEED;
        if (settings.item[list] && settings.item_count[list] > 0)
                sum = settings_fnv64_bytes(sum, settings.item[list], (positive)settings.item_count[list] * sizeof(settings.item[list][0]));
        if (list == 2 && settings.drive && settings.drive_count > 0)
                sum = settings_fnv64_bytes(sum, settings.drive, settings.drive_count * sizeof(settings.drive[0]));
        if (list == SETTINGS_STARTUP_LIST && settings.startup_text)
                sum = settings_fnv64_bytes(sum, settings.startup_text, settings.startup_used);
        return sum ^ (positive)settings.item_count[list];
}

static int settings_feed_of_group(void)
{
        for (positive feed = 0; feed < SETTINGS_FEEDS; feed++)
                if (string_equals((string_address)settings_feeds[feed].group, (string_address)settings_group_name(settings.page.chosen)))
                        return (int)feed;
        return -1;
}

static fn settings_feed_rows(void); // below
static fn settings_feed_read(b32 killed, b32 failed)
{
        static fn (*const parsers[])(void) = {[SETTINGS_FEED_WIFI] = settings_feed_wifi, [SETTINGS_FEED_DEVICES] = settings_feed_devices, [SETTINGS_FEED_HARDWARE] = settings_feed_hardware,
                                              [SETTINGS_FEED_LINKS] = settings_feed_links, [SETTINGS_FEED_STARTUP] = settings_feed_startup,
                                              [SETTINGS_FEED_KEYS] = settings_feed_keys};
        int feed = settings.feed_list, list = feed, owner = -1, at;
        char keep[SETTINGS_ITEM_LABEL];
        positive before;
        b32 changed = false;

        // The next reading is due a period after this one began (settings_feed_tick set that), so the time the verb took is not added to
        // each period, and a live table (Waterlink's latency and packets, every half second) is read at its period; one that ran past it
        // waits a quarter of one, so the verbs do not run back to back, and one stopped waits a whole one.
        {
                positive now = (positive)ui_kit.now, gap = (positive)settings_feeds[feed].every * 1000000ull;
                if (killed || settings.feed_due < now + gap / 4)
                        settings.feed_due = now + (killed ? gap : gap / 4);
        }
        if (killed || settings_editing() >= (int)SETTINGS_LIST)
                return;
        // The group's rows that change by themselves (SETTINGS_TICK: Waterlink's paths) are asked again with each reading of its list, as a
        // group with no list has its rows asked at its period (settings_feed_rows); the next reading waits for them.
        settings_feed_rows();
        for (positive r = 0; r < SETTINGS_ROWS && settings_feeds[feed].owner; r++)
                if (string_equals((string_address)settings_rows[r].label, (string_address)settings_feeds[feed].owner)) { owner = (int)r; break; }
        if (owner >= 0)
        {
                char value[SETTINGS_VALUE];
                positive was = settings.state[owner];
                string_copy_bounded((string_address)value, (string_address)settings.value[owner], sizeof(value));
                settings.state[owner] = (unsigned char)settings_read(&settings_rows[owner], settings_large->said, settings.runner.length, settings.value[owner], SETTINGS_VALUE, failed);
                changed = settings_runs(owner, SETTINGS_ASKED_NONE, settings_large->said, settings.runner.length) | (was != settings.state[owner]) ||
                          !string_equals((string_address)value, (string_address)settings.value[owner]);
        }
        before = settings_list_sum(list);
        settings_focus_keep(list, keep, sizeof(keep));
        at = settings.list.focus - SETTINGS_LIST_ID(list, 0);
        parsers[settings_feeds[feed].kind]();
        settings_layout_check();
        if (settings_list_sum(list) == before && !changed)
                return;
        at = at < settings.item_count[list] ? at : settings.item_count[list] - 1;
        settings_focus_restore(list, keep, at < 0 ? 0 : at);
        settings_rebuild();
}

static fn settings_feed_rows(void)
{
        for (positive at = 0; at < SETTINGS_ROWS; at++)
                if ((settings_rows[at].flags & SETTINGS_TICK) && settings_group_of((int)at) == settings.page.chosen && settings_editing() != (int)at)
                        settings_unread_set(at, 1);
}

static long settings_feed_tick(void)
{
        int feed = settings_feed_of_group();
        positive now = (positive)ui_kit.now, count = 1;
        string_address words[SETTINGS_WORDS];
        if (feed < 0 || settings.page.card || settings_editing() >= 0 || settings_filter_length() ||
            (settings.own.table && (settings.own.table->state[settings.own.row] & WINDOW_MINIMIZED)) || settings.runner.child > 0 || settings.queued || settings.startup_jobs_used ||
            settings_unread_any() || settings.help == 1)
                return -1;
        if (now < settings.feed_due)
                return (long)(settings.feed_due - now);
        settings.feed_due = now + (positive)settings_feeds[feed].every * 1000000ull;
        if (settings_feeds[feed].kind == SETTINGS_FEED_ROWS)
                return settings_feed_rows(), settings_next_job(), -1;
        if (settings_feeds[feed].kind == SETTINGS_FEED_AI)
        {
                char keep[SETTINGS_ITEM_LABEL];
                positive before = settings_list_sum(SETTINGS_AI_LIST);
                int at = settings.list.focus - SETTINGS_LIST_ID(SETTINGS_AI_LIST, 0);
                settings_focus_keep(SETTINGS_AI_LIST, keep, sizeof(keep));
                settings_feed_ai();
                settings_layout_check();
                if (settings_list_sum(SETTINGS_AI_LIST) != before)
                {
                        at = at < settings.item_count[SETTINGS_AI_LIST] ? at : settings.item_count[SETTINGS_AI_LIST] - 1;
                        settings_focus_restore(SETTINGS_AI_LIST, keep, at < 0 ? 0 : at);
                        settings_rebuild();
                }
                return -1;
        }
        words[0] = settings.moonwater;
        for (positive at = 0; at < 3 && settings_feeds[feed].read[at]; at++)
                words[count++] = (string_address)settings_feeds[feed].read[at];
        words[count] = null, settings.job = SETTINGS_JOB_FEED, settings.job_sets = false, settings.feed_list = feed;
        settings_start(words, count, null);
        return -1;
}


/* ---- pairing, verb completion, choices & Display output apply ---- */

static fn settings_reading_changed(int row)
{
        if (settings.page.menu_row == row)
                ui_page_redraw(&settings.page);
        else if (!settings.page.card)
                ui_list_row_changed(&settings.ui, &settings.list, row), settings_try_changed(row);
}

static b32 settings_waits(int row) { return row >= 0 && row < SETTINGS_ANY && (settings_rows[row].flags & SETTINGS_WAITS) != 0; }

static positive settings_said_line(char address_to line, positive room, b32 last)
{
        positive at = 0, size = 0;
        while (at < settings.runner.length)
        {
                char got[SETTINGS_STATUS];
                positive made = settings_line(settings_large->said, settings.runner.length, &at, got, sizeof(got));
                if (made)
                {
                        string_copy_bounded((string_address)line, (string_address)got, room), size = made;
                        if (!last)
                                break;
                }
        }
        return size;
}

#define SETTINGS_PAIR_SECONDS 300
#define SETTINGS_PAIR_CODE 16
#define SETTINGS_PAIR_TICK_NS 1000000000ull

static b32 settings_pair_row(int row) { return row >= 0 && row < SETTINGS_ANY && settings_rows[row].kind == SETTINGS_ACTION && settings_waits(row); }
static b32 settings_pair_waiting(int row) { return settings.runner.child > 0 && settings.job_sets && settings.job == row && settings_pair_row(row); }

static const char address_to settings_button_words(int row)
{
        static const struct { const char address_to verb; unsigned int text; } table[] = {
            {"sync", LANGUAGE_settings_button_set}, {"refresh", LANGUAGE_settings_button_discover}, {"edit", LANGUAGE_settings_button_edit},
            {"pair", LANGUAGE_settings_button_pair}, {"end", LANGUAGE_settings_button_end},
        };
        const char address_to last = null;
        if (settings_pair_waiting(row))
                return WORDS(settings_button_stop);
        if (settings_action_busy(row))
                return WORDS(settings_button_running);
        for (positive k = 0; k < SETTING_WORDS && settings_rows[row].set[k]; k++)
                last = settings_rows[row].set[k];
        for (positive at = 0; last && at < sizeof(table) / sizeof(table[0]); at++)
                if (string_equals((string_address)last, (string_address)table[at].verb))
                        return language_text(table[at].text);
        return WORDS(settings_button_run);
}

/* ---- Waterlink's pairing pop-ups ---- */

/*
        Waterlink's pairing is two pop-ups over the page: a scrim over it and a panel in the middle, which take every key and press
        while one is up. The add row's first way (Pair a machine, link pair) shows the code the command made, large, with its time
        left and the command's other lines; Cancel or Escape ends the pairing with link cancel and closes it. Its other way (Type
        another machine's code) has two fields, the machine's name and its code (Tab and Shift+Tab move between them), and Enter in
        the code (or Connect) runs link NAME CODE as the registry's row of it (.way 2) always has: the name folded to lowercase, the
        code as abc-def whether its hyphen was typed or not.

        Each pop-up says how it ended in a tag and a line: LINKED and the command's line of it, or the tag a pairing's refusal opens
        with (waterlink's command.c, LINK_TAG: NAME-UNKNOWN, CODE-LENGTH, NO-ANSWER, EXPIRED, CANCELLED, LISTENER-OFF and the rest)
        and the words after it. What this window refuses before it sends anything is said the same way (NAME-EMPTY, CODE-REJECTED,
        NOT-RUN), and so is a refusal with no tag (REFUSED) or a wait the runner stopped (TIMED-OUT); any line of the command's the
        waiting pop-up had not drawn is said under the refusal, so none is lost. The code's pop-up closes itself a moment after the
        code is used or runs out; every other ending stays until it is closed, and a refusal of the connect pop-up leaves its fields
        to be typed again.
*/
enum {
        SETTINGS_DIALOG_NONE = 0,
        SETTINGS_DIALOG_PAIR = 1,
        SETTINGS_DIALOG_CONNECT = 2,
        SETTINGS_DIALOG_KEEP_RES = 3,
        SETTINGS_DIALOG_SSH_KEY = 4,
        SETTINGS_DIALOG_TRUST_KEY = 5,
        SETTINGS_DIALOG_BLOCK_KEY = 6,
        SETTINGS_DIALOG_AI_PROVIDER = 7,
        SETTINGS_DIALOG_AI_SERVER = 8,
};
static b32 settings_dialog_is_key(int kind) { return kind == SETTINGS_DIALOG_SSH_KEY || kind == SETTINGS_DIALOG_TRUST_KEY || kind == SETTINGS_DIALOG_BLOCK_KEY; }
static b32 settings_dialog_is_ai(int kind) { return kind == SETTINGS_DIALOG_AI_PROVIDER || kind == SETTINGS_DIALOG_AI_SERVER; }
static fn settings_trust_browse(void);
enum { SETTINGS_DIALOG_TYPING = 0, SETTINGS_DIALOG_WAITING = 1, SETTINGS_DIALOG_DONE = 2 };
#define SETTINGS_DIALOG_W 440                  // the panel's width at most, logical
#define SETTINGS_DIALOG_PAD 24                 // its padding
#define SETTINGS_DIALOG_CODE_SIZE 40           // the code's size, logical
#define SETTINGS_DIALOG_CODE_ROW 60            // and the row it is drawn in (the tag's, when the pairing is over)
#define SETTINGS_DIALOG_FIELD 78               // a field and its label above it (ui_input_draw: 30 and UI_FIELD_H)
#define SETTINGS_DIALOG_LABEL 30
#define SETTINGS_DIALOG_TAG 24                 // a tag's room
#define SETTINGS_DIALOG_LINE 1024              // a line of the command's, whole (a refusal can be four hundred letters)
#define SETTINGS_DIALOG_TEXT 4096              // the lines the panel says
#define SETTINGS_DIALOG_LINES 32
#define SETTINGS_DIALOG_HOLD_NS 4000000000ull  // a code used or run out: its result is shown this long before the pop-up closes
#define SETTINGS_DIALOG_STOP_NS 3000000000ull  // a cancel's link cancel, given this long before the wait is stopped by a signal
#define SETTINGS_DIALOG_NAME_MOST 31           // a machine's name (waterlink's WATERLINK_NAME_MAX less its end)
#define SETTINGS_DIALOG_CODE_MOST 15           // a code as typed: room for a mistyped one, which is said back as one
#define SETTINGS_DIALOG_SYMBOLS 6              // a code's symbols (waterlink's LINK_CODE_LENGTH)

static struct settings_dialog
{
        int kind, phase, row, focus;           // the pop-up, how far it is, the registry row whose job it waits on, the field with the keys
        positive seconds, due, closes, said, seen; // the code's life, the countdown's next redraw, when it closes itself, the lines said and drawn
        char code[SETTINGS_PAIR_CODE], tag[SETTINGS_DIALOG_TAG], text[SETTINGS_DIALOG_TEXT];
        unsigned short at[SETTINGS_DIALOG_LINES], size[SETTINGS_DIALOG_LINES];
        unsigned int fields;                   // the connect pop-up's fields that are open, a bit each (3: both, which it types in)
        struct ui_lines lines;
        struct ui_text field[2];               // the machine's name and its code
        struct ui_control well[2], spin;       // the fields as the kit draws them, and the spinner while the code is made
        struct ui_buttons buttons;             // Cancel (Close once it is over) and Connect
} settings_dialog;
// A cancelled wait the runner still has: its link cancel was started, and this is when it is stopped by a signal if it is still there.
static positive settings_dialog_stop_due;
static int settings_dialog_stop_row = -1;

static b32 settings_dialog_running(int row) { return settings.runner.child > 0 && settings.job_sets && settings.job == row; }

// A line of the command's into the panel's text, after the lines before it (each ended by a newline); the room it filled.
static positive settings_dialog_add(positive used, const char address_to text, positive length)
{
        if (!length || used + length + 1 >= sizeof(settings_dialog.text))
                return used;
        memory_copy(settings_dialog.text + used, text, length), used += length;
        settings_dialog.text[used++] = '\n';
        return used;
}

static fn settings_dialog_set(positive used)
{
        struct settings_dialog address_to d = &settings_dialog;
        used -= used && d->text[used - 1] == '\n';
        d->text[used] = 0;
        ui_lines_set(&d->lines, d->text, used, d->at, d->size, SETTINGS_DIALOG_LINES);
}

/*
        A line that opens with a tag: capitals, digits and hyphens, a letter first, then a colon and a blank, as waterlink's command.c
        opens a pairing's refusal (LINK_TAG). The tag into tag, and where the words after it start; 0 for a line that has none.
*/
static positive settings_tag_of(const char address_to line, positive length, char address_to tag, positive room)
{
        positive at = 0;
        if (!length || line[0] < 'A' || line[0] > 'Z')
                return 0;
        while (at < length && ((line[at] >= 'A' && line[at] <= 'Z') || (line[at] >= '0' && line[at] <= '9') || line[at] == '-'))
                at++;
        if (at < 2 || at >= room || at + 1 >= length || line[at] != ':' || line[at + 1] != ' ')
                return 0;
        memory_copy(tag, line, at), tag[at] = 0;
        for (at += 2; at < length && line[at] == ' '; at++)
                ;
        return at;
}

// The code's life as the command says it (the code runs out after N seconds), which a test's WATERLINK_PAIR_SECONDS shortens.
static fn settings_dialog_seconds(const char address_to line, positive length)
{
        positive at = settings_find(line, length, "after"), seconds = 0, digits = 0;
        for (at += 5; at < length && line[at] == ' '; at++)
                ;
        while (at < length && line[at] >= '0' && line[at] <= '9' && digits < 6)
                seconds = seconds * 10 + (positive)(line[at++] - '0'), digits++;
        if (digits && seconds)
                settings_dialog.seconds = seconds;
}

/*
        What the command has said while it waits: link pair's code (the word after code in its line, "code abc-def; this machine is
        called NAME") is shown large and the rest of that line with the others; link NAME CODE's lines as they are.
*/
static fn settings_dialog_fill(void)
{
        struct settings_dialog address_to d = &settings_dialog;
        char got[SETTINGS_DIALOG_LINE];
        positive at = 0, used = 0, lines = 0;
        while (at < settings.runner.length)
        {
                positive made = settings_line(settings_large->said, settings.runner.length, &at, got, sizeof(got)), from = 0, kept = 0;
                if (!made)
                        continue;
                lines++;
                if (d->kind == SETTINGS_DIALOG_PAIR && made > 5 && !memory_compare(got, "code ", 5))
                {
                        for (from = 5; from < made && got[from] != ';' && got[from] != ' ' && kept + 1 < sizeof(d->code);)
                                d->code[kept++] = got[from++];
                        d->code[kept] = 0;
                        while (from < made && (got[from] == ';' || got[from] == ' '))
                                from++;
                }
                settings_dialog_seconds(got, made);
                used = settings_dialog_add(used, got + from, made - from);
        }
        memory_wipe(got, sizeof(got));
        d->said = lines;
        settings_dialog_set(used);
}

// An ending of the pop-up's own: its tag and its line, the fields of the connect pop-up typed again (field, the one at fault, or -1).
static fn settings_dialog_result(const char address_to tag, const char address_to reason, int field)
{
        struct settings_dialog address_to d = &settings_dialog;
        string_copy_bounded((string_address)d->tag, (string_address)tag, sizeof(d->tag));
        settings_dialog_set(settings_dialog_add(0, reason, string_length((string_address)reason)));
        d->phase = (d->kind == SETTINGS_DIALOG_CONNECT || settings_dialog_is_ai(d->kind)) ? SETTINGS_DIALOG_TYPING : SETTINGS_DIALOG_DONE, d->closes = 0;
        if (d->kind == SETTINGS_DIALOG_CONNECT)
        {
                d->focus = field >= 0 ? field : d->focus;
                d->field[0].read_only = d->field[1].read_only = false;
        }
        ui_page_redraw(&settings.page);
}

// The job the pop-up waits on was never run (settings_next_job could not start it, or the change was not taken): what was said of it.
static fn settings_dialog_unrun(int row)
{
        if (settings_dialog.kind && settings_dialog.phase == SETTINGS_DIALOG_WAITING && settings_dialog.row == row)
                settings_dialog_result("NOT-RUN", settings.status[0] && settings.status[0] != '.' ? settings.status : WORDS(settings_cannot_run), -1);
}

static fn settings_dialog_started(void)
{
        if (settings_dialog.phase == SETTINGS_DIALOG_WAITING && !settings_action_busy(settings_dialog.row))
                settings_dialog_unrun(settings_dialog.row);
}

/*
        The job the pop-up waited on is over: LINKED and the command's last line when it linked, else the tag and the words of its
        last tagged line, and under them the lines the waiting pop-up had not drawn (the listener's own word when it did not start).
*/
static fn settings_dialog_done(b32 killed, positive status)
{
        struct settings_dialog address_to d = &settings_dialog;
        char got[SETTINGS_DIALOG_LINE], reason[SETTINGS_DIALOG_LINE], last[SETTINGS_DIALOG_LINE], tag[SETTINGS_DIALOG_TAG];
        positive at = 0, index = 0, tagged = ~(positive)0, final = ~(positive)0, used, from, said;
        b32 linked = !killed && !wait_status_code(status);
        reason[0] = last[0] = tag[0] = 0;
        while (at < settings.runner.length)
        {
                positive made = settings_line(settings_large->said, settings.runner.length, &at, got, sizeof(got));
                if (!made)
                        continue;
                if ((from = settings_tag_of(got, made, tag, sizeof(tag))) != 0)
                        tagged = index, string_copy_bounded((string_address)reason, (string_address)got + from, sizeof(reason)),
                        string_copy_bounded((string_address)d->tag, (string_address)tag, sizeof(d->tag));
                final = index++, string_copy_bounded((string_address)last, (string_address)got, sizeof(last));
        }
        if (linked)
                string_copy_bounded((string_address)d->tag, (string_address) "LINKED", sizeof(d->tag)),
                string_copy_bounded((string_address)reason, (string_address)last, sizeof(reason)), tagged = final;
        else if (tagged == ~(positive)0)
        {
                string_copy_bounded((string_address)d->tag, (string_address)(killed ? "TIMED-OUT" : "REFUSED"), sizeof(d->tag));
                string_copy_bounded((string_address)reason, (string_address)(killed ? WORDS(settings_too_long) : last[0] ? last : WORDS(settings_refused)), sizeof(reason));
                tagged = killed ? ~(positive)0 : final;
        }
        used = settings_dialog_add(0, reason, string_length((string_address)reason));
        // The lines the waiting pop-up had not drawn, but the code's line and the one said above.
        for (at = 0, index = 0, said = d->seen; at < settings.runner.length;)
        {
                positive made = settings_line(settings_large->said, settings.runner.length, &at, got, sizeof(got));
                if (!made)
                        continue;
                if (index >= said && index != tagged && !(d->kind == SETTINGS_DIALOG_PAIR && made > 5 && !memory_compare(got, "code ", 5)))
                        used = settings_dialog_add(used, got, made);
                index++;
        }
        memory_wipe(got, sizeof(got)), memory_wipe(last, sizeof(last));
        memory_wipe(d->code, sizeof(d->code));
        settings_dialog_set(used);
        d->closes = 0;
        // A connect refused: its fields typed again, the keys on the one the tag names (NAME-..., CODE-...).
        if (d->kind == SETTINGS_DIALOG_CONNECT && !linked)
        {
                d->phase = SETTINGS_DIALOG_TYPING, d->field[0].read_only = d->field[1].read_only = false;
                d->focus = !memory_compare(d->tag, "NAME", 4) ? 0 : !memory_compare(d->tag, "CODE", 4) ? 1 : d->focus;
                return ui_page_redraw(&settings.page);
        }
        d->phase = SETTINGS_DIALOG_DONE;
        // Used (linked, or by a machine that was linked already) or run out: the pop-up closes itself once its result has been read.
        if (linked || string_equals((string_address)d->tag, (string_address) "EXPIRED") || string_equals((string_address)d->tag, (string_address) "ALREADY-LINKED"))
                d->closes = (positive)ui_kit.now + SETTINGS_DIALOG_HOLD_NS;
        ui_page_redraw(&settings.page);
}

// A machine's name as it is typed: letters, digits, dot, hyphen and underscore (waterlink's LINK_NAME_CHARACTERS).
static const char address_to settings_link_name_accepts(p32 code)
{
        return (code >= '0' && code <= '9') || ((code | 32) >= 'a' && (code | 32) <= 'z') || code == '.' || code == '-' || code == '_' ? null
                                                                                                                                  : WORDS(settings_link_name_rule);
}

// A code as it is typed: letters, digits and its hyphen; one that is not six of a code's symbols is said so when it is sent.
static const char address_to settings_link_code_accepts(p32 code)
{
        return (code >= '0' && code <= '9') || ((code | 32) >= 'a' && (code | 32) <= 'z') || code == '-' ? null : WORDS(settings_link_code_rule);
}

// Every secret the pop-up held wiped, its fields let go: the window keeps none of a code after the pop-up is gone.
static fn settings_dialog_wipe(void)
{
        struct settings_dialog address_to d = &settings_dialog;
        for (int k = 0; k < 2; k++)
                if (d->fields & (1u << k))
                        d->field[k].masked = true, ui_text_close(&d->field[k]), d->field[k].masked = false; // masked: what was typed is wiped as it closes
        memory_wipe(d->code, sizeof(d->code)), memory_wipe(d->text, sizeof(d->text));
        d->fields = 0, d->kind = SETTINGS_DIALOG_NONE, d->closes = 0, d->tag[0] = 0;
}

static fn settings_dialog_close(void) { settings_dialog_wipe(), ui_page_redraw(&settings.page); }
static fn settings_dialog_close_keep(void) { if (settings_dialog.kind == SETTINGS_DIALOG_KEEP_RES) settings_dialog_close(); }

static fn settings_dialog_key_body(int kind)
{
        positive used = 0;
        if (kind == SETTINGS_DIALOG_SSH_KEY)
        {
                const char address_to l1 = "Authorize an SSH public key to sign in to this machine.";
                const char address_to l2 = "Paste a single key line (ed25519, rsa, or ecdsa):";
                const char address_to l3 = "Example: ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAI... user@host";
                const char address_to l4 = "CLI / Docs: moonwater keys ssh add \"<public-key>\"";
                used = settings_dialog_add(used, l1, string_length((string_address)l1));
                used = settings_dialog_add(used, l2, string_length((string_address)l2));
                used = settings_dialog_add(used, l3, string_length((string_address)l3));
                used = settings_dialog_add(used, l4, string_length((string_address)l4));
        }
        else if (kind == SETTINGS_DIALOG_TRUST_KEY)
        {
                const char address_to l1 = "Add a trusted CA certificate system-wide for TLS connections.";
                const char address_to l2 = "Choose a .pem or .crt file with Browse, or enter its full path:";
                const char address_to l3 = "Example: /home/user/certs/internal-ca.pem";
                const char address_to l4 = "CLI / Docs: moonwater keys trust add <path-to-cert.pem>";
                used = settings_dialog_add(used, l1, string_length((string_address)l1));
                used = settings_dialog_add(used, l2, string_length((string_address)l2));
                used = settings_dialog_add(used, l3, string_length((string_address)l3));
                used = settings_dialog_add(used, l4, string_length((string_address)l4));
        }
        else if (kind == SETTINGS_DIALOG_BLOCK_KEY)
        {
                const char address_to l1 = "Block a TLS certificate or public-key fingerprint so connections using it are rejected.";
                const char address_to l2 = "Enter the SHA-256 fingerprint or certificate identifier:";
                const char address_to l3 = "Example: sha256:9f86d081884c7d659a2feaa0c55ad015...";
                const char address_to l4 = "CLI / Docs: moonwater keys trust block <fingerprint>";
                used = settings_dialog_add(used, l1, string_length((string_address)l1));
                used = settings_dialog_add(used, l2, string_length((string_address)l2));
                used = settings_dialog_add(used, l3, string_length((string_address)l3));
                used = settings_dialog_add(used, l4, string_length((string_address)l4));
        }
        settings_dialog_set(used);
}

static fn settings_dialog_open(int kind, int row)
{
        struct settings_dialog address_to d = &settings_dialog;
        settings_dialog_wipe();
        settings_edit_end(), ui_confirm_drop(&settings.confirm);
        memory_zero(&d->buttons, sizeof(d->buttons)), memory_zero(&d->well, sizeof(d->well)), memory_zero(&d->spin, sizeof(d->spin));
        d->kind = kind, d->row = row, d->focus = 0, d->seconds = SETTINGS_PAIR_SECONDS, d->due = d->said = d->seen = 0;
        d->phase = kind == SETTINGS_DIALOG_PAIR ? SETTINGS_DIALOG_WAITING : SETTINGS_DIALOG_TYPING;
        ui_buttons_set(&d->buttons, 0, WORDS(settings_link_cancel), null);
        ui_buttons_set(&d->buttons, 1, WORDS(settings_link_connect), null);
        ui_control_start(&d->buttons.button[0]), ui_control_start(&d->buttons.button[1]);
        if (kind == SETTINGS_DIALOG_PAIR)
                d->buttons.count = 1;
        d->spin.kind = UI_SPINNER, ui_control_start(&d->spin);
        if (kind == SETTINGS_DIALOG_CONNECT)
        {
                d->well[0].kind = d->well[1].kind = UI_INPUT;
                ui_control_start(&d->well[0]), ui_control_start(&d->well[1]);
                d->fields = (unsigned int)ui_field_open(&d->field[0], &settings.own, "") | (unsigned int)ui_field_open(&d->field[1], &settings.own, "") << 1;
                d->field[0].accept = settings_link_name_accepts, d->field[0].most = SETTINGS_DIALOG_NAME_MOST;
                d->field[0].most_said = WORDS(settings_name_long);
                d->field[1].accept = settings_link_code_accepts, d->field[1].most = SETTINGS_DIALOG_CODE_MOST;
                d->field[1].most_said = WORDS(settings_link_code_rule);
                ui_field_focus(&d->field[1], false);
        }
        else if (kind == SETTINGS_DIALOG_KEEP_RES)
        {
                ui_buttons_set(&d->buttons, 0, "Revert", null);
                ui_buttons_set(&d->buttons, 1, "Keep", null);
                ui_control_start(&d->buttons.button[0]), ui_control_start(&d->buttons.button[1]);
        }
        else if (settings_dialog_is_ai(kind))
        {
                d->well[0].kind = d->well[1].kind = UI_INPUT;
                ui_control_start(&d->well[0]), ui_control_start(&d->well[1]);
                d->fields = (unsigned int)ui_field_open(&d->field[0], &settings.own, "") | (unsigned int)ui_field_open(&d->field[1], &settings.own, "") << 1;
                d->field[0].most = AI_ENDPOINT_MAX - 1;
                d->field[1].most = 255;
                ui_field_focus(&d->field[1], false);
                ui_buttons_set(&d->buttons, 0, WORDS(settings_link_cancel), null);
                ui_buttons_set(&d->buttons, 1, "Add", null);
                ui_control_start(&d->buttons.button[0]), ui_control_start(&d->buttons.button[1]);
        }
        else if (settings_dialog_is_key(kind))
        {
                d->well[0].kind = UI_INPUT;
                ui_control_start(&d->well[0]);
                d->fields = (unsigned int)ui_field_open(&d->field[0], &settings.own, "");
                d->field[0].most = SETTINGS_TYPED - 1;
                if (kind == SETTINGS_DIALOG_TRUST_KEY)
                {
                        ui_buttons_set(&d->buttons, 0, WORDS(settings_link_cancel), null);
                        ui_buttons_set(&d->buttons, 1, "Browse...", null);
                        ui_buttons_set(&d->buttons, 2, "Add", null);
                        ui_control_start(&d->buttons.button[0]), ui_control_start(&d->buttons.button[1]), ui_control_start(&d->buttons.button[2]);
                }
                else
                {
                        ui_buttons_set(&d->buttons, 0, WORDS(settings_link_cancel), null);
                        ui_buttons_set(&d->buttons, 1, kind == SETTINGS_DIALOG_BLOCK_KEY ? "Block" : "Add Key", null);
                        ui_control_start(&d->buttons.button[0]), ui_control_start(&d->buttons.button[1]);
                }
                settings_dialog_key_body(kind);
                ui_page_redraw(&settings.page);
                return;
        }
        settings_dialog_set(0);
        ui_page_redraw(&settings.page);
}

// Pair a machine: the pop-up of the code, and link pair run for it (or the pairing that runs already shown in it).
static fn settings_dialog_pair(void)
{
        int pair = settings_way_row(1);
        if (pair < 0)
                return;
        // A pairing whose cancel is still ending: a new one waits for it to be gone.
        if (settings_dialog_stop_due && settings_dialog_stop_row == pair && settings_dialog_running(pair))
                return settings_say_redraw(WORDS(settings_busy));
        if (settings_action_busy(pair))
        {
                settings_dialog_open(SETTINGS_DIALOG_PAIR, pair);
                return settings_dialog_running(pair) ? settings_dialog_fill() : (void)0;
        }
        settings_dialog_open(SETTINGS_DIALOG_PAIR, pair);
        settings_change(pair, "");
        settings_dialog_started();
}

static fn settings_dialog_connect(void)
{
        if (settings_way_row(2) >= 0)
                settings_dialog_open(SETTINGS_DIALOG_CONNECT, settings_way_row(2));
}

static fn settings_dialog_lower(char address_to text, positive length)
{
        for (positive at = 0; at < length; at++)
                text[at] = text[at] >= 'A' && text[at] <= 'Z' ? (char)(text[at] + 32) : text[at];
}

/*
        The name and the code as link NAME CODE takes them, or why not. The name is a machine's (letters, digits, dot, hyphen and
        underscore, a letter or digit first), folded to lowercase; the code is six of the code's symbols, sent as abc-def. Nothing that
        is not both goes out: a code that is not of a code's shape after a machine that is linked is a command run on it, and a name
        that is one of link's own words is that verb (link remove abc-def), so the shell's rule of a name is asked where it is in the
        program (waterlink's link_name_good, which knows link's words).
*/
static fn settings_dialog_submit(void)
{
        struct settings_dialog address_to d = &settings_dialog;
        char name[SETTINGS_DIALOG_NAME_MOST + 2], typed[SETTINGS_DIALOG_CODE_MOST + 2], symbol[SETTINGS_DIALOG_SYMBOLS], value[SETTINGS_TYPED];
        positive length, symbols = 0, at;
        b32 good;
        if (d->kind == SETTINGS_DIALOG_KEEP_RES)
        {
                char line[SETTINGS_STATUS];
                settings_resize.on = false;
                settings_dialog_close();
                language_format(line, sizeof(line), WORDS(settings_size_kept), (long)settings_resize.width, (long)settings_resize.height);
                return settings_say_redraw(line);
        }
        if (settings_dialog_is_key(d->kind))
        {
                positive start = 0;
                int way_row = settings_way_row(d->kind == SETTINGS_DIALOG_SSH_KEY ? 6 : d->kind == SETTINGS_DIALOG_TRUST_KEY ? 7 : 8);
                if (!(d->fields & 1u))
                        return;
                length = ui_text_string(&d->field[0], (p8 address_to)value, sizeof(value));
                while (start < length && value[start] == ' ')
                        start++;
                while (length > start && value[length - 1] == ' ')
                        length--;
                value[length] = 0, length -= start;
                if (!length)
                {
                        memory_wipe(value, sizeof(value));
                        string_copy_bounded((string_address)d->tag, (string_address) "EMPTY", sizeof(d->tag));
                        return ui_page_redraw(&settings.page);
                }
                if (way_row >= 0)
                        settings_change(way_row, value + start);
                memory_wipe(value, sizeof(value));
                return settings_dialog_close();
        }
        if (settings_dialog_is_ai(d->kind))
        {
                char f0[AI_ENDPOINT_MAX], f1[256], name[AI_NAME_MAX], url[AI_ENDPOINT_MAX];
                positive l0 = ui_text_string(&d->field[0], (p8 address_to)f0, sizeof(f0)), s0 = 0;
                positive l1 = ui_text_string(&d->field[1], (p8 address_to)f1, sizeof(f1)), s1 = 0;
                while (s0 < l0 && f0[s0] == ' ') s0++;
                while (l0 > s0 && f0[l0 - 1] == ' ') l0--;
                f0[l0] = 0;
                while (s1 < l1 && f1[s1] == ' ') s1++;
                while (l1 > s1 && f1[l1 - 1] == ' ') l1--;
                f1[l1] = 0;
                if (d->kind == SETTINGS_DIALOG_AI_SERVER)
                {
                        string_copy_bounded((string_address)name, (string_address)(f0 + s0), sizeof(name));
                        string_copy_bounded((string_address)url, (string_address)(f1 + s1), sizeof(url));
                }
                else
                {
                        const char address_to u = f0 + s0;
                        const char address_to host = u;
                        positive ni = 0;
                        string_copy_bounded((string_address)url, (string_address)u, sizeof(url));
                        if (memory_compare_ascii_case(u, "https://", 8) == 0) host = u + 8;
                        else if (memory_compare_ascii_case(u, "http://", 7) == 0) host = u + 7;
                        if (memory_compare_ascii_case(host, "api.", 4) == 0) host += 4;
                        while (host[ni] && host[ni] != '/' && host[ni] != ':' && host[ni] != '.' && ni + 1 < sizeof(name))
                                name[ni] = host[ni], ni++;
                        name[ni] = 0;
                        if (!name[0]) string_copy_bounded((string_address)name, (string_address) "custom", sizeof(name));
                }
                positive ulen = string_length((string_address)url);
                if (!name[0] || !ai_field_clean(name) || ulen < 8 || !ai_field_clean(url) ||
                    (memory_compare_ascii_case(url, "http://", 7) != 0 && memory_compare_ascii_case(url, "https://", 8) != 0))
                {
                        memory_wipe(f1, sizeof(f1));
                        return settings_dialog_result("INVALID", "Enter a valid http:// or https:// endpoint URL", 0);
                }
                {
                        struct ai_provider list[AI_MAX_PROVIDERS];
                        positive n = ai_providers_load_file(AI_PROVIDERS_FILE, AI_TIER_EXTERNAL, list, AI_MAX_PROVIDERS), idx = n;
                        positive nlen = string_length((string_address)name);
                        for (positive i = 0; i < n; i++)
                                if (string_length((string_address)list[i].name) == nlen && memory_compare_ascii_case(list[i].name, name, nlen) == 0)
                                        idx = i;
                        if (idx >= AI_MAX_PROVIDERS)
                        {
                                memory_wipe(f1, sizeof(f1));
                                return settings_dialog_result("FULL", "Too many providers configured", 0);
                        }
                        if (idx == n) n++;
                        memory_zero(&list[idx], sizeof(list[idx]));
                        list[idx].tier = AI_TIER_EXTERNAL;
                        list[idx].dialect = memory_search_ascii_case(url, ulen, "anthropic", 9) ? AI_DIALECT_ANTHROPIC
                                            : memory_search_ascii_case(url, ulen, ":11434", 6) ? AI_DIALECT_OLLAMA : AI_DIALECT_OPENAI;
                        ai_sanitize_copy(list[idx].name, sizeof(list[idx].name), name);
                        ai_sanitize_copy(list[idx].endpoint, sizeof(list[idx].endpoint), url);
                        if (ai_providers_save(list, n))
                        {
                                if (d->kind == SETTINGS_DIALOG_AI_PROVIDER && f1[s1] && ai_field_clean(f1 + s1))
                                        (void)ai_key_set(name, f1 + s1);
                                settings_feed_ai(), settings_rebuild();
                                settings_say((string_address)name);
                        }
                }
                memory_wipe(f1, sizeof(f1));
                return settings_dialog_close();
        }
        if (d->kind != SETTINGS_DIALOG_CONNECT || d->phase != SETTINGS_DIALOG_TYPING || d->fields != 3)
                return;
        length = ui_text_string(&d->field[0], (p8 address_to)name, sizeof(name));
        settings_dialog_lower(name, length);
        good = length && ((name[0] >= 'a' && name[0] <= 'z') || (name[0] >= '0' && name[0] <= '9'));
        for (at = 0; good && at < length; at++)
                good = !settings_link_name_accepts((p32)(p8)name[at]);
#ifdef LINK_NAME_CHARACTERS
        good = good && link_name_good((string_address)name);
#endif
        if (!length)
                return settings_dialog_result("NAME-EMPTY", WORDS(settings_nothing_typed), 0);
        if (!good)
                return settings_dialog_result("NAME-UNKNOWN", WORDS(settings_link_name_rule), 0);
        length = ui_text_string(&d->field[1], (p8 address_to)typed, sizeof(typed));
        settings_dialog_lower(typed, length);
        good = true;
        for (at = 0; at < length; at++)
                if (typed[at] != '-')
                {
                        good = good && ((typed[at] >= '0' && typed[at] <= '9') || (typed[at] >= 'a' && typed[at] <= 'z' && typed[at] != 'u'));
                        if (symbols < SETTINGS_DIALOG_SYMBOLS)
                                symbol[symbols] = typed[at];
                        symbols++;
                }
        memory_wipe(typed, sizeof(typed));
        if (!symbols)
                return memory_wipe(symbol, sizeof(symbol)), settings_dialog_result("CODE-EMPTY", WORDS(settings_nothing_typed), 1);
        if (symbols != SETTINGS_DIALOG_SYMBOLS)
                return memory_wipe(symbol, sizeof(symbol)), settings_dialog_result("CODE-LENGTH", WORDS(settings_link_code_rule), 1);
        if (!good)
                return memory_wipe(symbol, sizeof(symbol)), settings_dialog_result("CODE-REJECTED", WORDS(settings_link_code_rule), 1);
        // A connect of this row's that was cancelled and is still ending: the next waits for it to be gone.
        if (settings_dialog_running(d->row))
                return memory_wipe(symbol, sizeof(symbol)), settings_dialog_result("BUSY", WORDS(settings_busy), -1);
        // NAME abc-def: the name (31 at most) and the code's six symbols with the hyphen after the third, in a change's room.
        length = string_length((string_address)name);
        memory_copy(value, name, length), value[length++] = ' ';
        memory_copy(value + length, symbol, 3), value[length + 3] = '-', memory_copy(value + length + 4, symbol + 3, 3), value[length + 7] = 0;
        memory_wipe(symbol, sizeof(symbol));
        d->tag[0] = 0, d->phase = SETTINGS_DIALOG_WAITING, d->seconds = SETTINGS_PAIR_SECONDS, d->said = d->seen = d->due = 0;
        d->field[0].read_only = d->field[1].read_only = true;
        settings_dialog_set(0);
        settings_change(d->row, value);
        memory_wipe(value, sizeof(value));
        settings_dialog_started();
        ui_page_redraw(&settings.page);
}

/*
        Escape, Cancel or Close: a pairing that waits is ended with link cancel (moonwater link cancel, started apart; a wait it has
        not ended a few seconds on is stopped by a signal, which ends it the same way), one that waits in the queue is taken out of it,
        and the pop-up closes. What the command says as it ends is the page's status line.
*/
static fn settings_dialog_escape(void)
{
        struct settings_dialog address_to d = &settings_dialog;
        if (d->kind == SETTINGS_DIALOG_KEEP_RES)
        {
                settings_keep_back(false);
                return;
        }
        if (d->phase == SETTINGS_DIALOG_WAITING && settings_dialog_running(d->row))
        {
                string_address words[4] = {settings.moonwater, (string_address) "link", (string_address) "cancel", null};
                if (ui_start_apart(words, 3))
                        settings_dialog_stop_due = (positive)ui_kit.now + SETTINGS_DIALOG_STOP_NS, settings_dialog_stop_row = d->row;
                else
                        system_call_2(syscall(kill), (positive)settings.runner.child, SIGTERM);
        }
        else if (d->phase == SETTINGS_DIALOG_WAITING)
        {
                positive slot = settings_slot(d->row);
                if (slot < settings.queued)
                {
                        memory_copy(settings.queue + slot, settings.queue + slot + 1, (settings.queued - slot - 1) * sizeof(settings.queue[0]));
                        memory_wipe(&settings.queue[--settings.queued], sizeof(settings.queue[0]));
                }
        }
        settings_dialog_close();
}

// What a field asked after a key or a press: a refusal of a letter said in the panel, and a redraw.
static fn settings_dialog_asked(struct ui_text address_to t, p32 asks)
{
        if (asks & UI_TEXT_REFUSED)
                settings_dialog.tag[0] = 0, settings_dialog_set(settings_dialog_add(0, t->refused, string_length((string_address)t->refused)));
        if (asks & UI_TEXT_SUBMIT)
                return settings_dialog_submit();
        if (asks & UI_TEXT_CANCEL)
                return settings_dialog_escape();
        if (asks)
                ui_page_redraw(&settings.page);
}

static fn settings_dialog_focus(int field)
{
        struct settings_dialog address_to d = &settings_dialog;
        d->focus = field;
        d->buttons.keys = 0;
        ui_field_focus(&d->field[!field], false), ui_field_focus(&d->field[field], true), ui_text_wake(&d->field[field]);
        ui_page_redraw(&settings.page);
}

static fn settings_dialog_button(void)
{
        struct settings_dialog address_to d = &settings_dialog;
        if (d->kind == SETTINGS_DIALOG_TRUST_KEY)
        {
                if (d->buttons.fired == 2)
                        settings_dialog_submit();
                else if (d->buttons.fired == 1)
                        settings_dialog_close(), settings_trust_browse();
                else if (d->buttons.fired == 0)
                        settings_dialog_escape();
                return;
        }
        if (d->buttons.fired == 1)
                settings_dialog_submit();
        else if (d->buttons.fired == 0)
                settings_dialog_escape();
}

// Every key is the pop-up's while it is up: Escape ends it, Tab and Shift+Tab move between fields and buttons, Enter/Space acts.
static b32 settings_dialog_key(const struct window_event address_to event)
{
        struct settings_dialog address_to d = &settings_dialog;
        b32 typing_connect = (d->kind == SETTINGS_DIALOG_CONNECT || settings_dialog_is_ai(d->kind)) && d->phase == SETTINGS_DIALOG_TYPING && d->fields == 3;
        b32 typing_key = settings_dialog_is_key(d->kind) && (d->fields & 1u);
        b32 typing = typing_connect || typing_key;
        int key = (int)event->a;
        p32 asks;
        if (!(event->flags & WINDOW_KEY_DOWN) || ui_key_modifier(key))
                return true;
        if (key == UI_KEY_ESCAPE)
                return settings_dialog_escape(), true;
        if (d->buttons.keys || !typing)
        {
                if (!d->buttons.keys && d->buttons.count && (key == UI_KEY_TAB || key == UI_KEY_LEFT || key == UI_KEY_RIGHT))
                {
                        ui_kit.keyed = 1;
                        d->buttons.keys = (key == UI_KEY_TAB && (event->flags & WINDOW_KEY_SHIFT)) || key == UI_KEY_LEFT ? d->buttons.count : 1;
                        return ui_page_redraw(&settings.page), true;
                }
                asks = ui_buttons_key(&d->buttons, event);
                if (asks & UI_BUTTONS_DRAW)
                        ui_page_redraw(&settings.page);
                if (asks & UI_BUTTONS_FIRED)
                        return settings_dialog_button(), true;
                if (asks & UI_BUTTONS_TAKEN)
                {
                        if (!d->buttons.keys && typing)
                        {
                                if (typing_connect)
                                        settings_dialog_focus((event->flags & WINDOW_KEY_SHIFT) ? 1 : 0);
                                else
                                        ui_field_focus(&d->field[0], true), ui_text_wake(&d->field[0]);
                        }
                        return true;
                }
        }
        // Tab to the next field and Shift+Tab to the one before it (and into the dialog's buttons past either end).
        if (key == UI_KEY_TAB)
        {
                b32 back = (event->flags & WINDOW_KEY_SHIFT) != 0;
                if (typing_connect)
                {
                        if (!back && d->focus == 0)
                                settings_dialog_focus(1);
                        else if (back && d->focus == 1)
                                settings_dialog_focus(0);
                        else if (d->buttons.count)
                        {
                                ui_kit.keyed = 1;
                                ui_field_focus(&d->field[0], false), ui_field_focus(&d->field[1], false);
                                d->buttons.keys = back ? d->buttons.count : 1;
                                ui_page_redraw(&settings.page);
                        }
                        else
                                settings_dialog_focus((d->focus + (back ? -1 : 1) + 2) % 2);
                }
                else if (typing_key && d->buttons.count)
                {
                        ui_kit.keyed = 1;
                        ui_field_focus(&d->field[0], false);
                        d->buttons.keys = back ? d->buttons.count : 1;
                        ui_page_redraw(&settings.page);
                }
                return true;
        }
        if (key == UI_KEY_ENTER || key == UI_KEY_ENTER_PAD)
        {
                if (d->kind == SETTINGS_DIALOG_KEEP_RES)
                        settings_dialog_submit();
                else if (typing_connect && d->focus == 0 && !doc_length(&d->field[1].doc))
                        settings_dialog_focus(1);
                else if (typing)
                        settings_dialog_submit();
                else if (d->phase == SETTINGS_DIALOG_DONE)
                        settings_dialog_close();
                return true;
        }
        if (!typing)
                return true;
        if (typing_connect)
                ui_field_focus(&d->field[!d->focus], false), ui_field_focus(&d->field[d->focus], true);
        else
                ui_field_focus(&d->field[0], true);
        settings_dialog_asked(&d->field[typing_key ? 0 : d->focus], ui_field_event(&settings.ui, &d->field[typing_key ? 0 : d->focus], &settings.popup, event, ui_kit.pointer_x, ui_kit.pointer_y));
        return true;
}

// The hand: the buttons, and a press in a field gives it the keys; the page under the scrim takes nothing while the pop-up is up.
static b32 settings_dialog_event(const struct window_event address_to event)
{
        struct settings_dialog address_to d = &settings_dialog;
        b32 typing_connect = (d->kind == SETTINGS_DIALOG_CONNECT || settings_dialog_is_ai(d->kind)) && d->phase == SETTINGS_DIALOG_TYPING && d->fields == 3;
        b32 typing_key = settings_dialog_is_key(d->kind) && (d->fields & 1u);
        b32 typing = typing_connect || typing_key;
        int x = event->type == WINDOW_EVENT_MOTION ? (int)event->a : ui_kit.pointer_x, y = event->type == WINDOW_EVENT_MOTION ? (int)event->b : ui_kit.pointer_y;
        p32 asks;
        if (event->type == WINDOW_EVENT_KEY)
                return settings_dialog_key(event);
        // A paste's answer is the field's that asked for it.
        if (event->type == WINDOW_EVENT_CLIP)
        {
                if (d->fields == 3)
                {
                        struct ui_text address_to t = d->field[1].pasting ? &d->field[1] : d->field[0].pasting ? &d->field[0] : &d->field[d->focus];
                        settings_dialog_asked(t, ui_field_event(&settings.ui, t, &settings.popup, event, x, y));
                }
                else if (d->fields & 1u)
                        settings_dialog_asked(&d->field[0], ui_field_event(&settings.ui, &d->field[0], &settings.popup, event, x, y));
                return true;
        }
        if (event->type != WINDOW_EVENT_MOTION && event->type != WINDOW_EVENT_BUTTON)
                return true;
        asks = ui_buttons_pointer(&settings.ui, &d->buttons, event, x, y);
        if (asks & UI_BUTTONS_DRAW)
                ui_page_redraw(&settings.page);
        if (asks & UI_BUTTONS_FIRED)
                return settings_dialog_button(), true;
        if ((asks & UI_BUTTONS_TAKEN) || !typing)
                return true;
        if (typing_connect)
        {
                for (int k = 0; k < 2; k++)
                        if (event->type == WINDOW_EVENT_BUTTON && (event->flags & WINDOW_KEY_DOWN) && k != d->focus && ui_text_reach(&settings.ui, &d->field[k], x, y))
                                settings_dialog_focus(k);
        }
        asks = ui_field_event(&settings.ui, &d->field[typing_key ? 0 : d->focus], &settings.popup, event, x, y);
        // A press outside the field is no commit and no cancel here: the pop-up stays until it is ended.
        settings_dialog_asked(&d->field[typing_key ? 0 : d->focus], asks & ~(p32)(UI_TEXT_COMMIT | UI_TEXT_CANCEL));
        return true;
}

// The pop-up's clock: its countdown each second, its close after a result, a cancelled wait's signal and its field's caret.
static long settings_dialog_tick(long timeout)
{
        struct settings_dialog address_to d = &settings_dialog;
        positive now = (positive)ui_kit.now;
        if (settings_dialog_stop_due)
        {
                if (!settings_dialog_running(settings_dialog_stop_row))
                        settings_dialog_stop_due = 0;
                else if (now >= settings_dialog_stop_due)
                        system_call_2(syscall(kill), (positive)settings.runner.child, SIGTERM), settings_dialog_stop_due = 0;
                else
                        timeout = ui_deadline_wait(timeout, (b64)now, (b64)settings_dialog_stop_due);
        }
        if (!d->kind)
                return timeout;
        if (d->closes)
        {
                if (now >= d->closes)
                        return settings_dialog_close(), timeout;
                timeout = ui_deadline_wait(timeout, (b64)now, (b64)d->closes);
        }
        if (d->phase == SETTINGS_DIALOG_WAITING && settings_dialog_running(d->row))
        {
                if (now >= d->due)
                        d->due = now + (positive)SETTINGS_PAIR_TICK_NS, ui_page_redraw(&settings.page);
                timeout = ui_deadline_wait(timeout, (b64)now, (b64)d->due);
        }
        if ((d->kind == SETTINGS_DIALOG_CONNECT || settings_dialog_is_ai(d->kind)) && d->phase == SETTINGS_DIALOG_TYPING && d->fields == 3)
                timeout = ui_field_tick(&settings.ui, &settings.page, &d->field[d->focus], timeout, settings.focused);
        else if (settings_dialog_is_key(d->kind) && (d->fields & 1u))
                timeout = ui_field_tick(&settings.ui, &settings.page, &d->field[0], timeout, settings.focused);
        return timeout;
}

// A tag drawn as a chip of its role's (LINKED a success, a cancel or a stop a warning, any other an error) with its left at x.
static int settings_dialog_chip(struct ui address_to ui, int x, int top, b32 measure)
{
        const char address_to tag = settings_dialog.tag;
        int role = string_equals((string_address)tag, (string_address) "LINKED") ? UI_SUCCESS
                   : string_equals((string_address)tag, (string_address) "CANCELLED") || string_equals((string_address)tag, (string_address) "STOPPED") ? UI_WARNING
                                                                                                                                   : UI_ERROR;
        int wide = ui_kit_measure(ui, (string_address)tag, UI_LABEL_LARGE) + 2 * ui_dev(ui, 12), high = ui_dev(ui, 28);
        unsigned int fill, ink;
        struct ui_box chip;
        if (measure)
                return wide;
        ui_role_pair(role, &fill, &ink);
        chip = (struct ui_box){x * 256, top * 256, (x + wide) * 256, (top + high) * 256, high * 128, high * 128};
        ui_kit_fill(ui, &chip, fill | 0xff000000u, null);
        ui_kit_text(ui, x + ui_dev(ui, 12), ui_kit_baseline(ui, top + (high - ui_dev(ui, ui_types[UI_LABEL_LARGE].line)) / 2, UI_LABEL_LARGE), (string_address)tag,
                    UI_LABEL_LARGE, ink | 0xff000000u, 0);
        return wide;
}

/*
        The pop-up over the page, drawn after it: the scrim, the panel in the middle (as wide as SETTINGS_DIALOG_W at most, as tall as
        what it says), its title, the code and its time left or the two fields, the tag of how it ended, the lines, and the buttons.
*/
static fn settings_dialog_paint(struct ui address_to ui)
{
        struct settings_dialog address_to d = &settings_dialog;
        int scale = ui->scale > 0 ? ui->scale : 100, wide = settings.width * 100 / scale, tall = settings.height * 100 / scale;
        int w = wide - 2 * UI_PAD < SETTINGS_DIALOG_W ? wide - 2 * UI_PAD : SETTINGS_DIALOG_W, inner = w - 2 * SETTINGS_DIALOG_PAD, x = (wide - w) / 2;
        b32 pair = d->kind == SETTINGS_DIALOG_PAIR, keep_res = d->kind == SETTINGS_DIALOG_KEEP_RES, key_modal = settings_dialog_is_key(d->kind);
        b32 waiting = d->phase == SETTINGS_DIALOG_WAITING && settings_dialog_running(d->row);
        b32 clock = waiting && (!pair || d->code[0]), chip = d->tag[0] && !waiting;
        int lines, shown, h, y, top, left, right, start;
        int buttons = d->kind == SETTINGS_DIALOG_TRUST_KEY ? 3 : keep_res || key_modal ? 2 : d->phase == SETTINGS_DIALOG_DONE ? 1 : pair ? 1 : 2;
        unsigned int ink = ui_role(UI_ON_SURFACE) | 0xff000000u, quiet = ui_text_colour(ui, UI_ON_SURFACE_VARIANT) | 0xff000000u;
        const char address_to title = pair ? language_of(settings_rows[d->row].label)
                                      : keep_res ? "Keep display settings?"
                                      : d->kind == SETTINGS_DIALOG_SSH_KEY ? "Add SSH Public Key"
                                      : d->kind == SETTINGS_DIALOG_TRUST_KEY ? "Add Trusted TLS Certificate"
                                      : d->kind == SETTINGS_DIALOG_BLOCK_KEY ? "Block TLS Key"
                                      : d->kind == SETTINGS_DIALOG_AI_PROVIDER ? "Add External AI Provider"
                                      : d->kind == SETTINGS_DIALOG_AI_SERVER ? "Add Local AI Server"
                                      : WORDS(settings_link_type);
        char line[SETTINGS_DIALOG_LINE], left_text[16];
        struct ui_box panel;
        // The window is never this narrow (its least width is the widest group's): the panel is drawn at its least, cut at the edge.
        if (!d->kind)
                return;
        if (inner < 160)
                inner = 160, w = inner + 2 * SETTINGS_DIALOG_PAD, x = (wide - w) / 2;
        if (keep_res)
        {
                char msg1[128], msg2[128];
                positive used = 0;
                language_format(msg1, sizeof(msg1), "Display resolution changed to %ldx%ld.", (long)settings_resize.width, (long)settings_resize.height);
                language_format(msg2, sizeof(msg2), "Reverting to previous resolution in %ld seconds.", (long)settings_keep_left());
                used = settings_dialog_add(used, msg1, string_length((string_address)msg1));
                used = settings_dialog_add(used, msg2, string_length((string_address)msg2));
                settings_dialog_set(used);
        }
        // The countdown: the code's life less the time since the command started, m:ss.
        {
                positive now = (positive)ui_kit.now, gone = now > settings.runner.began ? (now - settings.runner.began) / 1000000000ull : 0;
                positive rest = gone < d->seconds ? d->seconds - gone : 0, at = positive_into((p8 address_to)left_text, rest / 60);
                left_text[at++] = ':';
                left_text[at + positive_into_pair((p8 address_to)(left_text + at), rest % 60)] = 0;
        }
        if (!d->tag[0] && !d->lines.length && d->kind == SETTINGS_DIALOG_CONNECT && d->phase == SETTINGS_DIALOG_TYPING)
                ui_lines_set(&d->lines, WORDS(settings_link_connect_keys), string_length((string_address)WORDS(settings_link_connect_keys)), d->at, d->size,
                             SETTINGS_DIALOG_LINES);
        ui_lines_wrap(ui, &d->lines, ui_dev(ui, inner) + 2 * ui_px(ui, UI_PAD) + 2 * ui_px(ui, UI_INSET));
        lines = d->lines.count;
        h = SETTINGS_DIALOG_PAD + ui_types[UI_TITLE_LARGE].line + UI_GAP4;
        h += keep_res ? 0
             : key_modal ? (SETTINGS_DIALOG_FIELD + UI_GAP2) + (chip ? 28 + UI_GAP3 : 0)
             : pair ? SETTINGS_DIALOG_CODE_ROW + (clock ? ui_types[UI_TITLE_MEDIUM].line : 0) + UI_GAP3
             : 2 * (SETTINGS_DIALOG_FIELD + UI_GAP2) + (chip || clock ? 28 + UI_GAP3 : 0);
        h += lines * UI_LINE + UI_GAP3 + UI_ROW + SETTINGS_DIALOG_PAD - UI_GAP2;
        // Taller than the window: the lines that do not fit are cut from the end (the status line of the page has the last one too).
        shown = lines;
        if (h > tall - 2 * UI_PAD && shown > 0)
        {
                int over = (h - (tall - 2 * UI_PAD) + UI_LINE - 1) / UI_LINE;
                over = over > shown ? shown : over;
                shown -= over, h -= over * UI_LINE;
        }
        y = (tall - h) / 2, y = y < UI_PAD ? UI_PAD : y;
        left = ui_dev(ui, x + SETTINGS_DIALOG_PAD), right = ui_dev(ui, x + w - SETTINGS_DIALOG_PAD), start = ui_rtl() ? right : left;

        ui->top = 0, ui->bottom = settings.height;
        ui_fill(ui, 0, 0, settings.width, settings.height, 0x88000000u);
        panel = ui_box_of(ui, ui_q(x), ui_q(y), ui_q(w), ui_q(h), ui_q(16));
        ui_kit_fill(ui, &panel, ui_role(UI_SURFACE) | 0xff000000u, null);
        ui_kit_ring(ui, &panel, ui_q8(ui, 1), ui_role(UI_OUTLINE_VARIANT) | 0xff000000u);
        top = y + SETTINGS_DIALOG_PAD;
        ui_kit_start(ui, start, ui_kit_baseline(ui, ui_dev(ui, top), UI_TITLE_LARGE), (string_address)title, UI_TITLE_LARGE, ink, 0, left, right);
        top += ui_types[UI_TITLE_LARGE].line + UI_GAP4;
        if (keep_res)
        {
                for (int at = 0; at < shown; at++)
                        ui_kit_start(ui, start, ui_kit_baseline(ui, ui_dev(ui, top + at * UI_LINE), UI_BODY_MEDIUM), (string_address)ui_lines_copy(&d->lines, at, line, sizeof(line)),
                                     UI_BODY_MEDIUM, at == 0 ? ink : quiet, 0, left, right);
                memory_wipe(line, sizeof(line));
                top += lines * UI_LINE + UI_GAP3 - (lines - shown) * UI_LINE;
        }
        else if (key_modal)
        {
                for (int at = 0; at < shown; at++)
                        ui_kit_start(ui, start, ui_kit_baseline(ui, ui_dev(ui, top + at * UI_LINE), UI_BODY_MEDIUM), (string_address)ui_lines_copy(&d->lines, at, line, sizeof(line)),
                                     UI_BODY_MEDIUM, at >= 2 ? quiet : ink, 0, left, right);
                memory_wipe(line, sizeof(line));
                top += lines * UI_LINE + UI_GAP3 - (lines - shown) * UI_LINE;
                {
                        struct ui_control address_to c = &d->well[0];
                        b32 lit = settings.focused;
                        struct ui_box well = ui_box_of(ui, ui_q(x + SETTINGS_DIALOG_PAD), ui_q(top + SETTINGS_DIALOG_LABEL), ui_q(inner), ui_q(UI_FIELD_H), ui_q(8));
                        c->kind = UI_INPUT, c->variant = 0, c->x = x + SETTINGS_DIALOG_PAD, c->y = top, c->w = inner, c->h = SETTINGS_DIALOG_FIELD;
                        c->label = d->kind == SETTINGS_DIALOG_SSH_KEY ? "SSH public key"
                                   : d->kind == SETTINGS_DIALOG_TRUST_KEY ? "Certificate file path (.pem / .crt)"
                                   : "TLS key fingerprint";
                        c->items[0] = d->kind == SETTINGS_DIALOG_SSH_KEY ? "ssh-ed25519 AAAA... user@host"
                                      : d->kind == SETTINGS_DIALOG_TRUST_KEY ? "/path/to/ca-certificate.pem"
                                      : "sha256:...";
                        c->edit = &d->field[0], c->focused = lit;
                        ui_kit_ring(ui, &well, ui_q8(ui, lit ? 2 : 1), (lit ? ui_role(UI_PRIMARY) : ui_role(UI_OUTLINE)) | 0xff000000u);
                        if (d->fields & 1u)
                                ui_control_draw(ui, c);
                        top += SETTINGS_DIALOG_FIELD + UI_GAP2;
                }
                if (chip)
                {
                        int at_x = ui_rtl() ? right - settings_dialog_chip(ui, 0, 0, true) : left;
                        settings_dialog_chip(ui, at_x, ui_dev(ui, top), false);
                        top += 28 + UI_GAP3;
                }
        }
        else if (pair)
        {
                int middle = ui_dev(ui, x + w / 2);
                if (chip)
                        settings_dialog_chip(ui, middle - settings_dialog_chip(ui, 0, 0, true) / 2, ui_dev(ui, top + (SETTINGS_DIALOG_CODE_ROW - 28) / 2), false);
                else if (d->code[0])
                {
                        int across = ui_kit_measure_at(ui, (string_address)d->code, UI_CODE, SETTINGS_DIALOG_CODE_SIZE);
                        ui_kit_text_in_at(ui, middle - across / 2, ui_dev(ui, top + SETTINGS_DIALOG_CODE_ROW - 14), (string_address)d->code, UI_CODE,
                                          SETTINGS_DIALOG_CODE_SIZE, ink, 0, left, right);
                }
                else
                {
                        d->spin.w = d->spin.h = 28, d->spin.x = x + w / 2 - 14, d->spin.y = top + (SETTINGS_DIALOG_CODE_ROW - 28) / 2;
                        ui_control_draw(ui, &d->spin);
                }
                top += SETTINGS_DIALOG_CODE_ROW;
                if (clock)
                {
                        int across = ui_kit_measure(ui, (string_address)left_text, UI_TITLE_MEDIUM);
                        ui_kit_text(ui, middle - across / 2, ui_kit_baseline(ui, ui_dev(ui, top), UI_TITLE_MEDIUM), (string_address)left_text, UI_TITLE_MEDIUM, quiet, 0);
                        top += ui_types[UI_TITLE_MEDIUM].line;
                }
                top += UI_GAP3;
        }
        else
        {
                for (int k = 0; k < 2; k++)
                {
                        struct ui_control address_to c = &d->well[k];
                        b32 lit = d->focus == k && d->phase == SETTINGS_DIALOG_TYPING && settings.focused;
                        struct ui_box well = ui_box_of(ui, ui_q(x + SETTINGS_DIALOG_PAD), ui_q(top + SETTINGS_DIALOG_LABEL), ui_q(inner), ui_q(UI_FIELD_H), ui_q(8));
                        c->kind = UI_INPUT, c->variant = 0, c->x = x + SETTINGS_DIALOG_PAD, c->y = top, c->w = inner, c->h = SETTINGS_DIALOG_FIELD;
                        c->label = d->kind == SETTINGS_DIALOG_AI_PROVIDER ? (k ? "API key (optional)" : "Endpoint URL")
                                   : d->kind == SETTINGS_DIALOG_AI_SERVER ? (k ? "Endpoint URL" : "Server name")
                                   : k ? WORDS(settings_link_code_field) : WORDS(settings_link_name_field);
                        c->items[0] = d->kind == SETTINGS_DIALOG_AI_PROVIDER ? (k ? "sk-... (leave blank if none)" : "https://api.openai.com/v1")
                                      : d->kind == SETTINGS_DIALOG_AI_SERVER ? (k ? "http://127.0.0.1:8080" : "e.g. Local llama.cpp")
                                      : k ? "abc-def" : null;
                        c->edit = &d->field[k], c->focused = lit;
                        ui_kit_ring(ui, &well, ui_q8(ui, lit ? 2 : 1), (lit ? ui_role(UI_PRIMARY) : ui_role(UI_OUTLINE)) | 0xff000000u);
                        if (d->fields == 3)
                                ui_control_draw(ui, c);
                        top += SETTINGS_DIALOG_FIELD + UI_GAP2;
                }
                if (chip || clock)
                {
                        int at_x = ui_rtl() ? right - settings_dialog_chip(ui, 0, 0, true) : left;
                        if (chip)
                                settings_dialog_chip(ui, at_x, ui_dev(ui, top), false);
                        if (clock)
                        {
                                int across = ui_kit_measure(ui, (string_address)left_text, UI_TITLE_MEDIUM);
                                ui_kit_text(ui, ui_rtl() ? left : right - across, ui_kit_baseline(ui, ui_dev(ui, top + 2), UI_TITLE_MEDIUM), (string_address)left_text,
                                            UI_TITLE_MEDIUM, quiet, 0);
                        }
                        top += 28 + UI_GAP3;
                }
        }
        if (!keep_res && !key_modal)
        {
                for (int at = 0; at < shown; at++)
                        ui_kit_start(ui, start, ui_kit_baseline(ui, ui_dev(ui, top + at * UI_LINE), UI_BODY_MEDIUM), (string_address)ui_lines_copy(&d->lines, at, line, sizeof(line)),
                                     UI_BODY_MEDIUM, waiting ? quiet : ink, 0, left, right);
                memory_wipe(line, sizeof(line));
                // What the person could see of the command's lines while it waited: a line after these is said under its result.
                if (d->phase == SETTINGS_DIALOG_WAITING)
                        d->seen = d->said;
                top += lines * UI_LINE + UI_GAP3 - (lines - shown) * UI_LINE;
        }
        d->buttons.count = buttons;
        if (!keep_res && !key_modal)
                d->buttons.button[0].label = d->phase == SETTINGS_DIALOG_DONE ? WORDS(settings_link_close) : WORDS(settings_link_cancel);
        ui_buttons_place(ui, &d->buttons, left, ui_dev(ui, top), right - left);
        if (buttons > 1)
                d->buttons.button[buttons - 1].variant = UI_BUTTON_PRIMARY, d->buttons.button[buttons - 1].disabled = !keep_res && !key_modal && d->phase != SETTINGS_DIALOG_TYPING;
        ui_buttons_draw(ui, &d->buttons, settings.focused);
}

static fn settings_waiting_say(void)
{
        char line[SETTINGS_STATUS];
        if (settings.runner.child > 0 && settings.job_sets && settings_waits(settings.job) && settings_said_line(line, sizeof(line), false))
        {
                settings_say((string_address)line);
                if (settings_dialog.kind && settings_dialog.phase == SETTINGS_DIALOG_WAITING && settings_dialog.row == settings.job)
                        settings_dialog_fill(), ui_page_redraw(&settings.page);
        }
}

static fn settings_startup_done(b32 killed, positive status);
static fn settings_complete(b32 killed, positive status)
{
        int row = settings.job;
        b32 action = settings.job_sets && settings_action_row(row);
        if (row == SETTINGS_JOB_STARTUP)
                settings_startup_done(killed, status);
        else if (settings.job_sets)
        {
                char line[SETTINGS_STATUS];
                if (row >= SETTINGS_ANY)
                        settings_report(killed, status);
                else
                {
                        positive sz = settings_said_line(line, sizeof(line), settings_waits(row));
                        settings_say((string_address)(killed ? WORDS(settings_too_long) : sz ? line : wait_status_code(status) ? WORDS(settings_refused) : WORDS(settings_done)));
                        // A turn whose verb failed: its line, which says why, stands when its row reads back not running (settings_runs).
                        if (row >= 0)
                                settings_bit_set(settings.refused, row, killed || wait_status_code(status) != 0);
                }
                // And what it said that is wrong stands in the banner (before a pairing's lines are wiped below).
                settings_alarm_verb(row, killed, status);
                // A pairing's pop-up says how it ended (the line above is the page's status line too); its cancel is over with it.
                if (settings_dialog.kind && settings_dialog.row == row && settings_dialog.phase == SETTINGS_DIALOG_WAITING)
                        settings_dialog_done(killed, status);
                if (row == settings_dialog_stop_row)
                        settings_dialog_stop_due = 0, settings_dialog_stop_row = -1;
                // What link pair said holds its code: wiped once the pairing is over.
                if (settings_pair_row(row))
                        memory_wipe(settings_large->said, sizeof(settings_large->said)), ui_page_redraw(&settings.page);
                memory_wipe(settings.job_value, sizeof(settings.job_value));
                memory_wipe(settings_large->split, sizeof(settings_large->split));
                if (row == SETTINGS_JOB_ACT)
                        settings.feed_due = 0;
                else
                        settings_ask_all();
        }
        else if (row == SETTINGS_JOB_FEED)
                settings_feed_read(killed, wait_status_code(status) != 0);
        else if (row == SETTINGS_JOB_HELP)
        {
                if (!killed)
                        settings_help(settings_large->said, settings.runner.length);
                settings_refilter();
                if (settings.truncated)
                        settings_say((string_address)WORDS(settings_help_more));
        }
        else
                for (positive o = 0; o < SETTINGS_ROWS; o++)
                {
                        char before[SETTINGS_VALUE];
                        unsigned char was = settings.state[o];
                        if (((int)o != row && !settings_unread_is(o)) || !settings_same_verb(&settings_rows[row], &settings_rows[o]))
                                continue;
                        // Read back, a switch is done turning, unless the person turned it again and that change waits; one that starts
                        // something is then what its verb says of it (settings_runs).
                        b32 turned = settings_turning_is((int)o), on = settings_bit(settings.turning_on, (int)o), ran = false;
                        settings_unread_set(o, 0);
                        if (settings_slot((int)o) == settings.queued)
                                settings_turning((int)o, false, false);
                        string_copy_bounded((string_address)before, (string_address)settings.value[o], sizeof(before));
                        settings.state[o] = killed ? SETTINGS_FAILED : (unsigned char)settings_read(&settings_rows[o], settings_large->said, settings.runner.length, settings.value[o], SETTINGS_VALUE, wait_status_code(status) != 0);
                        if (!settings_turning_is((int)o))
                                ran = settings_runs((int)o, !turned ? SETTINGS_ASKED_NONE : on ? SETTINGS_ASKED_ON : SETTINGS_ASKED_OFF, settings_large->said, settings.runner.length);
                        if (ran || turned || settings.state[o] != was || !string_equals((string_address)before, (string_address)settings.value[o]))
                                settings_reading_changed((int)o);
                }
        settings_next_job();
        if (action)
                ui_page_redraw(&settings.page);
        if (!settings.told && !settings_unread_any() && settings.runner.child <= 0 && !settings.queued)
        {
                positive failed = settings_not_understood();
                settings.told = true;
                compositor_kmsg((string_address) "settings: rows unread or not understood when first asked: ", failed, failed ? (string_address) "" : (string_address) "0");
        }
}

#define settings_left ui_job_left
static b32 settings_reap(void) { settings_runner_ready(); return ui_job_reap(&settings.runner); }
static fn settings_finished(b32 killed) { settings_runner_ready(); ui_job_finish(&settings.runner, killed); }
static fn settings_feed_drop(void) { if (settings.runner.child > 0 && settings.job == SETTINGS_JOB_FEED) settings_finished(true); }
static fn settings_confirm_say(const char address_to text) { char line[SETTINGS_STATUS]; ui_confirm_line(line, sizeof(line), text); settings_say((string_address)line); }

static b32 settings_run(int row, const char address_to args)
{
        string_address words[SETTINGS_WORDS];
        positive count = settings_generic_words(row, args, words, SETTINGS_WORDS);
        if (count <= 1)
                return settings_say((string_address)(count ? WORDS(settings_type_command) : WORDS(settings_too_many))), false;
        if (settings_asks_for(words + 1, count - 1) && !ui_confirm_ask(&settings.confirm, row + 1, args))
        {
                char text[SETTINGS_STATUS];
                settings_join(words, count, text, sizeof(text)), settings_confirm_say(text);
                return false;
        }
        return settings_refused(row, args) ? false : (settings_change(row, args), true);
}

static b32 settings_stop(void) { return settings.runner.child > 0 && settings.job_sets && settings.job >= SETTINGS_ANY ? (settings_finished(true), true) : false; }

/* ---- the startup list: the person's changes as verbs of desktop startup, and the program picker ---- */

/*
        A change of the person's to the startup list: the words after desktop startup, kept as a job (each word ended by a 0, and an empty
        word after the last) until the runner takes it, after Settings' own changes (settings_next_job). The jobs are kept in order and
        never merged, as the queue merges a row's: each is said of the list as the person saw it then, which is what the items are (each
        change is made to them at once, settings_startup_apply), so the verbs one after another leave the file as the person left the list.
*/
static fn settings_startup_ask(const char address_to const address_to words, positive count)
{
        positive need = settings.startup_jobs_used + 1;
        for (positive w = 0; w < count; w++)
                need += string_length((string_address)words[w]) + 1;
        if (!array_store_reserve(settings.startup_jobs, settings.startup_jobs_room, settings.startup_jobs_used, need, 256))
                return settings_say((string_address)WORDS(settings_busy));
        for (positive w = 0; w < count; w++)
        {
                positive size = string_length((string_address)words[w]) + 1;
                memory_copy(settings.startup_jobs + settings.startup_jobs_used, words[w], size), settings.startup_jobs_used += size;
        }
        settings.startup_jobs[settings.startup_jobs_used++] = 0;
        settings_feed_drop(), settings_say((string_address) ""), settings_next_job();
}

/*
        The first job begun (moonwater desktop startup and its words) and taken off the jobs. Where it could not begin, every job is let
        go and the list is read again (the items say what the person asked for, and the file does not).
*/
#define SETTINGS_STARTUP_WORDS 8 // moonwater desktop startup and a job's words: add app ID COMMAND, four, is the most the verb takes (desktop.c)
static b32 settings_startup_start(void)
{
        string_address words[SETTINGS_STARTUP_WORDS];
        positive count = 3, at = 0;
        b32 started;
        words[0] = settings.moonwater, words[1] = (string_address) "desktop", words[2] = (string_address) "startup";
        for (; settings.startup_jobs[at]; at += string_length((string_address)settings.startup_jobs + at) + 1)
                if (count + 1 < SETTINGS_STARTUP_WORDS)
                        words[count++] = (string_address)settings.startup_jobs + at;
        words[count] = null, at++;
        started = settings_start(words, count, null);
        memory_copy(settings.startup_jobs, settings.startup_jobs + at, settings.startup_jobs_used - at), settings.startup_jobs_used -= at;
        if (!started)
                settings.startup_jobs_used = 0, settings.feed_due = 0;
        return started;
}

// A job done: what the verb says is the list as it is now, taken where no other job waits; a refusal is said, and the list read again.
static fn settings_startup_done(b32 killed, positive status)
{
        char line[SETTINGS_STATUS];
        if (killed || wait_status_code(status))
        {
                positive said = settings_said_line(line, sizeof(line), false);
                settings_say((string_address)(killed ? WORDS(settings_too_long) : said ? line : WORDS(settings_refused)));
                settings.startup_jobs_used = 0, settings.feed_due = 0;
                return ui_page_redraw(&settings.page);
        }
        if (!settings.startup_jobs_used)
                settings.feed_list = SETTINGS_STARTUP_LIST, settings_feed_read(false, false);
}

// The entry (its place in the items, from 0) of the place-th entry the list shows (the kit's places in the ordered group), -1 none.
static int settings_startup_entry_at(int place)
{
        for (int at = 0, seen = 0; at < settings.list.count; at++)
        {
                const struct settings_item address_to it = settings_item(settings.list.id[at]);
                if (it && it->kind == SETTINGS_STARTUP && settings_item_startup(it) && seen++ == place)
                        return (int)(it - settings.item[SETTINGS_STARTUP_LIST]);
        }
        return -1;
}

static int settings_startup_entries(void)
{
        int count = 0;
        while (count < settings.item_count[SETTINGS_STARTUP_LIST] && settings.item[SETTINGS_STARTUP_LIST][count].kind == SETTINGS_STARTUP)
                count++;
        return count;
}

/*
        A change made to the items at once, as the verb will make it to the file: an entry moved from one place to another (the keys stay on
        it), taken out, or turned on or off (its line kept again with its first word turned); then the verb asked, its places from 1.
*/
enum { SETTINGS_STARTUP_MOVE, SETTINGS_STARTUP_REMOVE, SETTINGS_STARTUP_TURN };
static fn settings_startup_apply(int how, int from, int to)
{
        struct settings_item address_to items = settings.item[SETTINGS_STARTUP_LIST], kept;
        int entries = settings_startup_entries();
        char place[24], other[24];
        const char address_to words[3];
        struct setting_startup e;
        if (from < 0 || from >= entries || (how == SETTINGS_STARTUP_MOVE && (to < 0 || to >= entries || to == from)))
                return;
        positive_into_string((p8 address_to)place, (positive)from + 1), positive_into_string((p8 address_to)other, (positive)to + 1);
        if (how == SETTINGS_STARTUP_MOVE)
        {
                kept = items[from];
                if (to > from)
                        memory_copy(items + from, items + from + 1, (positive)(to - from) * sizeof(items[0]));
                else
                        memory_copy(items + to + 1, items + to, (positive)(from - to) * sizeof(items[0]));
                items[to] = kept, settings.list.focus = SETTINGS_LIST_ID(SETTINGS_STARTUP_LIST, to);
                words[0] = "move", words[1] = place, words[2] = other;
        }
        else if (how == SETTINGS_STARTUP_REMOVE)
        {
                memory_copy(items + from, items + from + 1, (positive)(settings.item_count[SETTINGS_STARTUP_LIST] - from - 1) * sizeof(items[0]));
                settings.item_count[SETTINGS_STARTUP_LIST]--;
                words[0] = "remove", words[1] = place;
        }
        else
        {
                const char address_to line = settings.startup_text + items[from].line_at;
                positive length = string_length((string_address)line), skip = line[1] == 'n' ? 3 : 4, at;
                if (!settings_startup_entry(&items[from], &e))
                        return;
                words[0] = e.on ? "off" : "on", words[1] = place;
                // The line again with its first word turned, after the others (startup_text may move as it grows: line is found again).
                if (array_store_reserve(settings.startup_text, settings.startup_room, settings.startup_used, settings.startup_used + length + 2, 4096))
                {
                        positive word = string_length((string_address)words[0]);
                        line = settings.startup_text + items[from].line_at, at = settings.startup_used;
                        memory_copy(settings.startup_text + at, words[0], word), settings.startup_text[at + word] = ' ';
                        memory_copy(settings.startup_text + at + word + 1, line + skip, length - skip + 1);
                        items[from].line_at = at, settings.startup_used = at + word + 1 + length - skip + 1;
                }
        }
        settings_rebuild();
        settings_startup_ask(words, how == SETTINGS_STARTUP_MOVE ? 3 : 2);
}

// What the person did to the list's rows (the kit's ui_list.moved and .removed), done: the startup list's entries are the ones it has now,
// and a saved item's remove button forgets it as Delete does (asking first).
static fn settings_forget_item(const struct settings_item address_to item);
static fn settings_link_grant_flip(struct settings_item address_to item, int part);

static fn settings_act(char what, const char address_to name, const char address_to pass);

// A machine linked switched off or on by its check (moonwater link off|on NAME): off keeps it, with its grants, and opens no link to it;
// on is the link it was, so turning it on is a deliberate act, as allowing a grant is (settings_refused).
static fn settings_link_switch(struct settings_item address_to item)
{
        b32 on;
        if (!item || item->kind != SETTINGS_LINK || item->where == 0)
                return;
        on = item->link_state == SETTINGS_LINK_SWITCHED_OFF;
        if (on && !settings.hand)
                return settings_say((string_address)WORDS(settings_virtual_refused));
        item->link_state = on ? 0 : SETTINGS_LINK_SWITCHED_OFF;
        settings_act(on ? 'o' : 'O', item->label, null);
}

static fn settings_managed(void)
{
        struct ui_list address_to l = &settings.list;
        // A check in a cell turned (the kit's cell_check): a machine linked's grant, by its column.
        if (l->toggled)
        {
                struct settings_item address_to it = settings_item(l->toggled - 1);
                int part = l->toggled_cell - SETTINGS_LINK_GRANT_COLUMN;
                l->toggled = 0;
                if (it && it->kind == SETTINGS_LINK && settings_item_in(it, 3) && l->toggled_cell == SETTINGS_LINK_ON_COLUMN)
                        settings_link_switch(it), ui_list_damage(&settings.ui, l, (int)SETTINGS_LIST_ID(3, it - settings.item[3]));
                else if (it && it->kind == SETTINGS_LINK && settings_item_in(it, 3))
                        settings_link_grant_flip(it, part), ui_list_damage(&settings.ui, l, (int)SETTINGS_LIST_ID(3, it - settings.item[3]));
                else if (it && it->kind == SETTINGS_STARTUP && settings_item_startup(it) && l->toggled_cell == SETTINGS_STARTUP_ON_COLUMN)
                        settings_startup_apply(SETTINGS_STARTUP_TURN, (int)(it - settings.item[SETTINGS_STARTUP_LIST]), 0);
        }
        if (l->moved)
        {
                l->moved = false;
                if (l->moved_order == SETTINGS_STARTUP_ORDER)
                        settings_startup_apply(SETTINGS_STARTUP_MOVE, settings_startup_entry_at(l->moved_from), settings_startup_entry_at(l->moved_to));
        }
        if (l->removed)
        {
                const struct settings_item address_to it = settings_item(l->removed - 1);
                l->removed = 0;
                if (it && it->kind == SETTINGS_STARTUP && settings_item_startup(it))
                        settings_startup_apply(SETTINGS_STARTUP_REMOVE, (int)(it - settings.item[SETTINGS_STARTUP_LIST]), 0);
                else if (it)
                        settings_forget_item(it);
        }
}

// A command typed in the add row: desktop startup add command and the whole of it (the field has no most: nothing cuts it).
static fn settings_startup_typed(void)
{
        positive room = (positive)doc_length(&settings.edit.doc) + 1, length, start = 0;
        char address_to typed = (char address_to)memory_take(room);
        if (!typed)
                return settings_say((string_address)WORDS(settings_busy)), settings_edit_end();
        length = ui_text_string(&settings.edit, (p8 address_to)typed, room);
        while (start < length && typed[start] == ' ')
                start++;
        while (length > start && typed[length - 1] == ' ')
                length--;
        typed[length] = 0;
        if (length == start)
                settings_say((string_address)WORDS(settings_nothing_typed));
        else
        {
                const char address_to words[3] = {"add", "command", typed + start};
                settings_startup_ask(words, 3);
        }
        memory_give(typed);
        settings_edit_end();
}

/*
        The program picker: launcher -p, a process of its own, on a pipe. Its choice is a line, the app's id, a tab and its command, which
        is asked as desktop startup add app ID COMMAND when it ends with 0; nothing chosen, it ends with 1 and nothing is said. Its line is
        read as it comes (settings_picker_read: at each pass, and when its pipe wakes the loop), into a buffer grown as it fills.
*/
/*
        Files in pick mode is a picker too (files -pick open|save, files.c), for a key file: what the person picks is a path ended by a NUL,
        imported (the add row's first way, the registry's row of it, .way 4) or a key exported to it (keys waterlink export ID PATH replace:
        Files asks a second Save before a name that is there, so the replace is the person's). One picker at a time; its purpose says
        which line it says.
*/
enum { SETTINGS_PICK_PROGRAM = 0, SETTINGS_PICK_KEY_FILE = 1, SETTINGS_PICK_KEY_SAVE = 2, SETTINGS_PICK_TRUST_FILE = 3 };

static fn settings_picker_start(string_address address_to words, positive count, int purpose)
{
        if (settings.picker > 0)
                return;
        settings.picked_used = 0, settings.pick_purpose = purpose;
        if (!ui_start_piped(words, count, null, &settings.picker, &settings.picker_out))
                settings.picker = 0, settings.picker_out = -1, settings_say((string_address)WORDS(settings_cannot_run));
}

static fn settings_picker_open(void)
{
        string_address words[3] = {(string_address) "/launcher", (string_address) "-p", null};
        settings_picker_start(words, 2, SETTINGS_PICK_PROGRAM);
}

static fn settings_keys_act(const char address_to const address_to words, positive count);

// A key file picked: its path, up to the NUL Files ends it with; imported, or the key exported to it. False for no path.
static b32 settings_keys_picked(char address_to line, positive length)
{
        positive size = 0;
        while (size < length && line[size] && line[size] != '\n')
                size++;
        if (!size || line[0] != '/' || size >= SETTINGS_TYPED)
                return false;
        line[size] = 0;
        if (settings.pick_purpose == SETTINGS_PICK_KEY_FILE && settings_way_row(4) >= 0)
                settings_change(settings_way_row(4), line);
        else if (settings.pick_purpose == SETTINGS_PICK_TRUST_FILE && settings_way_row(7) >= 0)
                settings_change(settings_way_row(7), line);
        else if (settings.pick_purpose == SETTINGS_PICK_KEY_SAVE)
        {
                const char address_to words[5] = {settings.pick_area, "export", settings.pick_id, line, "replace"};
                settings_keys_act(words, 5);
        }
        return true;
}

// The picker's line taken (length bytes, with room for a 0 after them): its id up to the tab, its command after it to the line's end,
// asked as desktop startup add app ID COMMAND. False for a line that is no choice.
static b32 settings_picker_take(char address_to line, positive length)
{
        positive tab = 0;
        if (settings.pick_purpose != SETTINGS_PICK_PROGRAM)
                return settings_keys_picked(line, length);
        while (tab < length && line[tab] != '\t')
                tab++;
        length -= length && line[length - 1] == '\n';
        if (!tab || tab + 1 >= length)
                return false;
        line[tab] = 0, line[length] = 0;
        {
                const char address_to words[4] = {"add", "app", line, line + tab + 1};
                settings_startup_ask(words, 4);
        }
        return true;
}

static fn settings_picker_end(void)
{
        positive status = 0;
        system_close(settings.picker_out), settings.picker_out = -1;
        system_wait4_retry(settings.picker, address_of status, 0, null), settings.picker = 0;
        if (!wait_status_code(status) && settings.picked_used)
                settings_picker_take(settings.picked, settings.picked_used);
}

static fn settings_picker_read(void)
{
        for (;;)
        {
                bipolar got;
                if (settings.picker <= 0 || settings.picker_out < 0)
                        return;
                if (!array_store_reserve(settings.picked, settings.picked_room, settings.picked_used, settings.picked_used + 1024, 1024))
                        return settings_picker_end();
                got = system_read_once(settings.picker_out, settings.picked + settings.picked_used, settings.picked_room - settings.picked_used - 1);
                if (got > 0)
                        settings.picked_used += (positive)got;
                else
                {
                        if (got == 0 || (got != -11 && got != -4))
                                settings_picker_end();
                        return;
                }
        }
}

// The add row's way taken: 0 a program of the start menu (the picker), 1 a command, typed in the row as a field.
static fn settings_startup_way(int row, int way)
{
        if (way == 0)
                return settings_picker_open();
        settings_edit_begin(row, "", false);
        settings_say((string_address)WORDS(settings_startup_type));
}

/*
        Waterlink's add row, its ways the two rows of the registry that are no rows of their own (.way): 0 a code shown for another machine
        to type (link pair, in its pop-up while it waits), 1 another machine's name and code typed in the pop-up's two fields (link NAME
        CODE). While a pairing waits the row stops it.
*/
static fn settings_link_way(int row, int way)
{
        (void)row;
        if (way == 0)
                return settings_dialog_pair();
        settings_dialog_connect();
}

/*
        The keys' add row, its ways the registry's two rows that are no rows of their own (.way 4 and 5): 0 a key file chosen in Files (or
        dropped on the window, settings_drop_event) and imported, 1 a group's name typed in the row and made a group of a new key. A
        key's own row is its menu of what its line offers (settings_keys_menu), each asked of the command (settings_keys_act).
*/
static fn settings_trust_browse(void)
{
        string_address words[6] = {(string_address) "/files", (string_address) "-pick", (string_address) "open", (string_address) "-title",
                                   (string_address)WORDS(settings_keys_pick_import), null};
        settings_picker_start(words, 5, SETTINGS_PICK_TRUST_FILE);
}

static fn settings_keys_way(int row, int way)
{
        const struct settings_item address_to it = settings_item(row);
        if (it && it->where == SETTINGS_KEYS_SSH)
                return settings_dialog_open(SETTINGS_DIALOG_SSH_KEY, row);
        if (it && it->where == SETTINGS_KEYS_TRUST)
        {
                if (way == 0)
                        return settings_dialog_open(SETTINGS_DIALOG_TRUST_KEY, row);
                return settings_dialog_open(SETTINGS_DIALOG_BLOCK_KEY, row);
        }
        if (way == 0)
        {
                string_address words[6] = {(string_address) "/files", (string_address) "-pick", (string_address) "open", (string_address) "-title",
                                           (string_address)WORDS(settings_keys_pick_import), null};
                return settings_picker_start(words, 5, SETTINGS_PICK_KEY_FILE);
        }
        settings_edit_begin(row, "", false);
}

// A key's action asked of the command: moonwater keys and the words (settings_act_words), a line each after the code K.
static fn settings_keys_act(const char address_to const address_to words, positive count)
{
        char value[SETTINGS_TYPED];
        positive at = settings_cat(value, sizeof(value), 0, "K");
        for (positive w = 0; w < count; w++)
        {
                if (!words[w] || !words[w][0] || string_first_of((string_address)words[w], '\n'))
                        return;
                at = settings_cat(value, sizeof(value), settings_cat(value, sizeof(value), at, "\n"), words[w]);
        }
        if (at + 1 < sizeof(value))
                settings_change(SETTINGS_JOB_ACT, value);
        memory_wipe(value, sizeof(value));
}

// A key exported: Files asks where (a name of the key's own, NAME.key for a group's and NAME.pub for a machine's), then the command writes it.
static fn settings_keys_export(const struct settings_item address_to it)
{
        char name[SETTINGS_ITEM_LABEL + 8];
        string_address words[8] = {(string_address) "/files", (string_address) "-pick", (string_address) "save", (string_address) "-name",
                                   (string_address)name, (string_address) "-title", (string_address)WORDS(settings_keys_pick_export), null};
        settings_cat(name, sizeof(name), settings_cat(name, sizeof(name), 0, it->label),
                     string_equals((string_address)it->access, (string_address) "group") ? ".key" : ".pub");
        string_copy_bounded((string_address)settings.pick_area, (string_address)settings_keys_areas[it->where < SETTINGS_KEYS_AREAS ? it->where : 0],
                            sizeof(settings.pick_area));
        string_copy_bounded((string_address)settings.pick_id, (string_address)it->port, sizeof(settings.pick_id));
        settings_picker_start(words, 7, SETTINGS_PICK_KEY_SAVE);
}

/*
        What may be done with a key, as its line offered it (grants, a bit an action): a menu under its row, each item's id UI_LIST_WAY plus
        the action's number (settings_chose). A remove and a block are pressed twice, the first saying what goes.
*/
static fn settings_keys_menu(int row, const struct settings_item address_to it)
{
        static const unsigned int labels[SETTINGS_KEY_ACTIONS] = {LANGUAGE_settings_keys_enable, LANGUAGE_settings_keys_disable, LANGUAGE_settings_keys_block,
                                                                  LANGUAGE_settings_keys_unblock, LANGUAGE_menu_remove, LANGUAGE_settings_keys_export};
        int x, y, w, h;
        if (!it->grants || !ui_list_row_rect(&settings.list, row, &x, &y, &w, &h))
                return settings_say((string_address)WORDS(settings_keys_keys));
        settings.popup.menu.count = 0;
        for (int action = 0; action < SETTINGS_KEY_ACTIONS; action++)
                if (it->grants & 1u << action)
                        ui_popmenu_add(&settings.popup.menu, language_text(labels[action]), null, 0, UI_LIST_WAY + action);
        settings.popup.field = null, settings.popup.list = null, settings.popup.list_row = -1;
        ui_popmenu_open(&settings.popup, &settings.own, &settings.ui, ui_rtl() ? x + w - ui_dev(&settings.ui, UI_INSET) : x + ui_dev(&settings.ui, UI_INSET), y + h, 0, 0,
                        WINDOW_POPUP_POINT, false);
        settings.ways = row + 1;
}

static fn settings_keys_take(int row, int action)
{
        const struct settings_item address_to it = settings_item(row);
        char text[SETTINGS_STATUS];
        const char address_to words[5];
        positive count = 0;
        if (!it || it->kind != SETTINGS_KEY || action < 0 || action >= SETTINGS_KEY_ACTIONS || !(it->grants & 1u << action))
                return;
        if ((action == SETTINGS_KEY_REMOVE || action == SETTINGS_KEY_BLOCK) && !ui_confirm_ask(&settings.confirm, -100 - action, it->port))
        {
                settings_cat(text, sizeof(text),
                             settings_cat(text, sizeof(text), settings_cat(text, sizeof(text), 0, action == SETTINGS_KEY_REMOVE ? WORDS(menu_remove) : WORDS(settings_keys_block)), " "),
                             it->label);
                return settings_confirm_say(text), ui_page_redraw(&settings.page);
        }
        if (action == SETTINGS_KEY_EXPORT)
                return settings_keys_export(it);
        words[count++] = settings_keys_areas[it->where < SETTINGS_KEYS_AREAS ? it->where : SETTINGS_KEYS_OTHER];
        words[count++] = settings_keys_actions[action];
        // Trust's block is security block add; a group's remove leaves it, its machines kept (keys waterlink remove ID forget is the command's).
        if (it->where == SETTINGS_KEYS_TRUST && action == SETTINGS_KEY_BLOCK)
                words[count++] = "add";
        words[count++] = it->port;
        if (it->where == SETTINGS_KEYS_WATERLINK && action == SETTINGS_KEY_REMOVE && string_equals((string_address)it->access, (string_address) "group"))
                words[count++] = "leave";
        settings_keys_act(words, count);
}

// A way of an add row taken (ui_list_ways' menu, or an add row with one way): the startup list's, Waterlink's, or the keys'.
static fn settings_way_taken(int row, int way)
{
        int list = settings_list_of(row);
        if (list == SETTINGS_STARTUP_LIST)
                settings_startup_way(row, way);
        else if (list == 3)
                settings_link_way(row, way);
        else if (list == SETTINGS_KEYS_LIST)
                settings_keys_way(row, way);
}

static b32 settings_output_choice(const struct settings_row address_to which, positive index, char address_to into, positive room);

static b32 settings_modem_ready(void)
{
        for (positive at = 0; at < SETTINGS_ROWS; at++)
                if (settings_rows[at].kind == SETTINGS_INFO && settings_rows[at].key && string_equals((string_address)settings_rows[at].key, (string_address) "audio modem "))
                        return settings.state[at] == SETTINGS_READ && string_equals((string_address)settings.value[at], (string_address) "ready");
        return false;
}

static b32 settings_choice(const struct settings_row address_to row, positive index, char address_to into, positive room)
{
        positive names = settings.battery_menu_count < BATTERY_LIST ? settings.battery_menu_count : BATTERY_LIST;
        if (row->output != SETTINGS_OUT_NONE)
                return settings_output_choice(row, index, into, room);
        if (row->flags & SETTINGS_TRANSPORT)
                return index == 0 || (index == 1 && settings_modem_ready()) ? settings_word(row->choices, index, into, room) : false;
        if (!(row->flags & SETTINGS_BATTERIES))
                return settings_word(row->choices, index, into, room);
        if (index > names + 1)
                return false;
        string_copy_bounded((string_address)into, (string_address)(!index ? "auto" : index <= names ? settings.battery_menu[index - 1].text : "none"), room);
        return true;
}

static const char address_to settings_battery_choice(void)
{
        for (positive at = 0; at < SETTINGS_ROWS; at++)
                if (settings_rows[at].flags & SETTINGS_BATTERIES)
                        return settings.state[at] == SETTINGS_READ && settings.value[at][0] ? settings.value[at] : "auto";
        return "auto";
}

static unsigned int settings_map_count(void)
{
        unsigned int count = settings.own.table ? __atomic_load_n(&settings.own.table->outputs, __ATOMIC_ACQUIRE) : 0;
        return count > WINDOWS_OUTPUTS ? 0 : count;
}

static b32 settings_is_modes(int row) { return settings_rows[row].set[1] && string_equals((string_address)settings_rows[row].set[1], (string_address) "modes"); }

static const char address_to settings_choice_said(int row, const char address_to word)
{
        if (settings_rows[row].path && string_equals((string_address)settings_rows[row].path, (string_address)SETTING_ONSCREEN_PATH))
                return string_equals((string_address)word, (string_address) "off") ? "Always off"
                       : string_equals((string_address)word, (string_address) "on") ? "Always on" : string_equals((string_address)word, (string_address) "auto") ? "Automatic" : word;
        return string_equals((string_address)word, (string_address) "auto") ? "Automatic" : word;
}

static const char address_to settings_label_of(int row, const char address_to word)
{
        if (settings_rows[row].flags & SETTINGS_LANGUAGE)
                return language_name_of(word);
        if (settings_rows[row].flags & SETTINGS_BATTERIES)
                return language_of(word);
        if (!settings_is_modes(row))
        {
                // The few words a verb says as the value of a field or a line that are state and no data (default, any, off, on, ready): shown in the
                // language, and kept as the verb said them where a field's text, a comparison or what is typed reads them (a person types default
                // and any; the window shows them).
                static const char address_to const states[] = {"default", "any", "off", "on", "ready"};
                if (settings_rows[row].kind == SETTINGS_CHOICE && settings_rows[row].choices && setting_place(settings_rows[row].choices, (string_address)word) >= 0)
                        return language_of(settings_choice_said(row, word));
                if (settings_rows[row].kind == SETTINGS_FIELD || settings_rows[row].kind == SETTINGS_INFO)
                        for (positive at = 0; at < sizeof(states) / sizeof(states[0]); at++)
                                if (string_equals((string_address)word, (string_address)states[at]))
                                        return language_of(states[at]);
                return word;
        }
        return string_equals((string_address)word, (string_address) "largest") ? WORDS(settings_mode_largest) // shown for a key
               : string_equals((string_address)word, (string_address) "preferred") ? WORDS(settings_mode_preferred) : word; // shown for a key
}

static void settings_word_of(int row, const char address_to label, char address_to into, positive room)
{
        const char address_to word = label;
        if (settings_rows[row].flags & SETTINGS_LANGUAGE)
                word = language_code_of(label);
        else if (!settings_is_modes(row) && settings_rows[row].kind == SETTINGS_CHOICE && settings_rows[row].choices)
        {
                char each[SETTINGS_VALUE];
                for (positive k = 0; settings_word(settings_rows[row].choices, k, each, sizeof(each)); k++)
                        if (string_equals((string_address)language_of(settings_choice_said(row, each)), (string_address)label)) // shown against shown
                                return (void)string_copy_bounded((string_address)into, (string_address)each, room);
        }
        else if (settings_rows[row].flags & SETTINGS_BATTERIES)
                word = string_equals((string_address)label, (string_address)language_of("auto")) ? "auto" // shown against shown
                       : string_equals((string_address)label, (string_address)language_of("none")) ? "none" : label; // shown against shown
        else if (settings_is_modes(row))
                word = string_equals((string_address)label, (string_address)WORDS(settings_mode_largest)) ? "largest" // shown against shown
                       : string_equals((string_address)label, (string_address)WORDS(settings_mode_preferred)) ? "preferred" : label; // shown against shown
        string_copy_bounded((string_address)into, (string_address)word, room);
}

static b32 settings_output_choice(const struct settings_row address_to which, positive index, char address_to into, positive room)
{
        struct windows address_to t = settings.own.table;
        int chosen = settings_map_chosen();
        const struct settings_out_spec address_to spec = which->output < 10 ? &settings_out_specs[which->output] : null;
        if (spec && spec->pair_text[0])
                return chosen >= 0 && index < 2 ? (string_copy_bounded((string_address)into, (string_address)language_text(spec->pair_text[index]), room), true) : false;
        switch (which->output)
        {
        case SETTINGS_OUT_SCREEN:
        {
                unsigned int number[WINDOWS_OUTPUTS] = {0}, count = settings_map_count();
                int at;
                if (index >= count)
                        return false;
                windows_screen_numbers(t, number);
                return (at = settings_map_numbered(number, count, (unsigned int)index + 1)) >= 0
                           ? (settings_screen_label((unsigned int)index + 1, t->output_name[at], t->output_model[at], into, room), true) : false;
        }
        case SETTINGS_OUT_TURN:
                return index < sizeof(settings_turns) / sizeof(settings_turns[0]) ? (string_copy_bounded((string_address)into, (string_address)language_of(settings_turns[index].label), room), true) : false;
        case SETTINGS_OUT_SCALE:
                return chosen >= 0 && index < sizeof(settings_scales) / sizeof(settings_scales[0])
                           ? (settings_scale_label(settings_scales[index], settings_scales[index] == settings_scale_suggested(t, chosen), into, room), true) : false;
        case SETTINGS_OUT_REFRESH:
                return chosen >= 0 && index < settings_rates_of(chosen) ? (settings_rate_label(t->output_hz[chosen][index], index == 0, into, room), true) : false;
        case SETTINGS_OUT_SIZE:
                if (chosen < 0)
                        return false;
                return index < settings_sizes_of(chosen) ? (settings_size_label(t, chosen, (unsigned int)index, into, room), true) : false;
        }
        return false;
}

static int settings_choice_index(int row, const char address_to label)
{
        char word[SETTINGS_VALUE];
        for (int at = 0; settings_choice(&settings_rows[row], (positive)at, word, sizeof(word)); at++)
                if (string_equals((string_address)settings_label_of(row, word), (string_address)label))
                        return at;
        return -1;
}

static const char address_to settings_shown_value(int row)
{
        return settings_rows[row].output == SETTINGS_OUT_NONE ? settings_label_of(row, settings.value[row]) : settings_output_text(row, settings_map_chosen());
}

static void settings_describe_output(int id, struct ui_row address_to row)
{
        struct windows address_to t = settings.own.table;
        int chosen = settings_map_chosen();
        unsigned char out = settings_rows[id].output;
        const struct settings_out_spec address_to spec = out < 10 ? &settings_out_specs[out] : null;
        unsigned int choices;

        row->kind = UI_ROW_CHOICE;
        if (out == SETTINGS_OUT_NOTICES)
        {
                unsigned int count = 0;
                for (int at = 0; at < WINDOWS_ISSUES; at++)
                        count += settings_board.issue[at].used && settings_board.issue[at].code >= WINDOWS_ISSUE_KERNEL_SYSTEM && settings_board.issue[at].code <= WINDOWS_ISSUE_KERNEL_PROGRAM;
                row->kind = UI_ROW_PLAIN, row->dim = count == 0;
                if (!count)
                        row->value = WORDS(settings_notices_none);
                else
                        language_format(settings_notices_text, sizeof(settings_notices_text), WORDS(settings_notices_count), (long)count), row->value = settings_notices_text;
                return;
        }
        if (out == SETTINGS_OUT_NOTE)
                return (void)(row->kind = UI_ROW_PLAIN, row->dim = true, row->label = chosen >= 0 && t->output_software[chosen] ? WORDS(settings_turned_software) : language_of(settings_rows[id].label));
        if (chosen < 0)
                return (void)(row->kind = UI_ROW_PLAIN, row->dim = true, row->value = WORDS(settings_no_screen));
        choices = out == SETTINGS_OUT_REFRESH ? settings_rates_of(chosen) : out == SETTINGS_OUT_SIZE ? settings_sizes_of(chosen)
                  : out == SETTINGS_OUT_SCREEN || out == SETTINGS_OUT_PRIMARY ? settings_map_count() : 2;
        if (spec && spec->empty_text && !choices)
                return (void)(row->kind = UI_ROW_PLAIN, row->dim = true, row->value = language_text(spec->empty_text));
        if (spec && spec->plain_when_one && choices == 1)
                row->kind = UI_ROW_PLAIN;
        row->value = settings_row_text(id, chosen);
}

static fn settings_output_apply(int row, const char address_to label)
{
        unsigned char out = settings_rows[row].output;
        const struct settings_out_spec address_to spec = out < 10 ? &settings_out_specs[out] : null;
        struct windows address_to t = settings.own.table;
        int at = settings_choice_index(row, label), chosen = settings_map_chosen();
        char value[SETTINGS_TYPED], back[32], line[SETTINGS_STATUS];
        positive length;
        if (at < 0 || !t) return;
        if (out == SETTINGS_OUT_SCREEN)
        {
                unsigned int number[WINDOWS_OUTPUTS] = {0};
                int screen;
                windows_screen_numbers(t, number), screen = settings_map_numbered(number, settings_map_count(), (unsigned int)at + 1);
                if (screen == chosen) goto same;
                return settings.map.display = screen, ui_page_redraw(&settings.page);
        }
        if (chosen < 0) return settings_say((string_address)WORDS(settings_no_screen));
        if (out == SETTINGS_OUT_SIZE)
        {
                unsigned int w, h;
                if (at < 0 || at >= (int)settings_sizes_of(chosen)) return;
                w = t->output_size[chosen][at][0], h = t->output_size[chosen][at][1];
                if (w == t->output_mode_w[chosen] && h == t->output_mode_h[chosen]) goto same;
                settings_resize.old_w = t->output_asked_w[chosen], settings_resize.old_h = t->output_asked_h[chosen];
                string_copy_bounded((string_address)settings_resize.name, (string_address)t->output_name[chosen], sizeof(settings_resize.name));
                settings_resize.width = w, settings_resize.height = h, settings_resize.due = (positive)ui_kit.now + SETTINGS_KEEP_NS, settings_resize.seen = false, settings_resize.on = true;
                settings_mode_cmd(value, sizeof(value), t->output_name[chosen], spec->verb, w, h, back, sizeof(back)), settings_change(row, value);
                settings_dialog_open(SETTINGS_DIALOG_KEEP_RES, row);
                return language_format(line, sizeof(line), WORDS(settings_size_ask), (long)w, (long)h, (long)(SETTINGS_KEEP_NS / 1000000000ull)), settings_say_redraw(line);
        }
        length = settings_cat(value, sizeof(value), 0, t->output_name[chosen]);
        if (out == SETTINGS_OUT_PRIMARY)
        {
                if ((at == 0) == (chosen == 0)) goto same;
                if (at != 0) return settings_say((string_address)WORDS(settings_primary_other));
                return settings_cat(value, sizeof(value), length, spec->verb), settings_change(row, value);
        }
        {
                long target = 0, current = -1;
                b32 preferred = false;
                if (out == SETTINGS_OUT_TURN && at < (int)(sizeof(settings_turns) / sizeof(settings_turns[0]))) target = settings_turns[at].degrees, current = (long)t->output_turn[chosen];
                else if (out == SETTINGS_OUT_SCALE && at < (int)(sizeof(settings_scales) / sizeof(settings_scales[0]))) target = (long)settings_scales[at], current = (long)t->output_asked_scale[chosen];
                else if (out == SETTINGS_OUT_REFRESH && at < (int)settings_rates_of(chosen)) target = (long)t->output_hz[chosen][at], current = (long)t->output_now[chosen], preferred = at == 0;
                else return;
                if (target == current) goto same;
                length = settings_cat(value, sizeof(value), length, spec->verb);
                if (preferred) settings_cat(value, sizeof(value), length, "preferred"); else settings_cat_num(value, sizeof(value), length, target);
                return settings_change(row, value);
        }
same:
        settings_say((string_address)WORDS(settings_already_set));
}

/* ---- menus, editing, filtering, activation & keyboard ---- */

static fn settings_chose(int id);
static fn settings_field_menu(void);
static fn settings_filter_clear(void);
static b32 settings_filter_typed(void);

static fn settings_menu_answer(int answer)
{
        if (answer == UI_MENU_NOTHING) { if (settings.popup.open) ui_popmenu_present(&settings.popup); return; }
        ui_popmenu_close(&settings.popup), settings_chose(answer);
}

static fn settings_menu_close(void)
{
        if (settings.page.menu_row >= 0)
                ui_page_menu_close(&settings.page, &settings.popup), settings_say_redraw("");
}

static const char address_to settings_menu_label(int row, int k)
{
        static char word[SETTINGS_VALUE];
        return settings_choice(&settings_rows[row], (positive)k, word, sizeof(word)) ? settings_label_of(row, word) : null;
}

static fn settings_menu_open(int row)
{
        if (settings_pos(row) < 0 || settings.ui.scale <= 0)
                return;
        if (settings_rows[row].flags & SETTINGS_BATTERIES)
                settings.battery_menu_count = battery_list(settings.battery_menu, BATTERY_LIST);
        if (ui_page_menu_open(&settings.ui, &settings.page, &settings.list, &settings.popup, &settings.own, row, settings_menu_label, settings_shown_value(row)))
                settings_say_redraw(WORDS(settings_menu_keys));
}

static fn settings_menu_apply(int at)
{
        char word[SETTINGS_VALUE], value[SETTINGS_TYPED];
        int row = settings.page.menu_row;
        if (row < 0 || at < 0 || at >= UI_MENU_ITEMS)
                return settings_menu_close();
        string_copy_bounded((string_address)word, (string_address)ui_page_menu_word(&settings.page, at), sizeof(word));
        settings_menu_close();
        if (settings_rows[row].output != SETTINGS_OUT_NONE)
                settings_output_apply(row, word);
        else if (!string_equals((string_address)word, (string_address)settings_shown_value(row)))
                settings_word_of(row, word, value, sizeof(value)), settings_change(row, value);
        else
                settings_say((string_address)WORDS(settings_already_set));
}

static fn settings_act(char what, const char address_to name, const char address_to pass)
{
        char value[SETTINGS_TYPED];
        positive sz;
        if (!name || !name[0] || string_first_of((string_address)name, '\n') != null)
                return;
        if (pass && string_first_of((string_address)pass, '\n') != null)
                return;
        sz = settings_cat(value, sizeof(value) - 1, 2, name);
        value[0] = what, value[1] = '\n';
        if (pass && pass[0])
                value[sz++] = '\n', sz = settings_cat(value, sizeof(value), sz, pass);
        value[sz] = 0;
        settings_change(SETTINGS_JOB_ACT, value);
        memory_wipe(value, sizeof(value));
}

static const char address_to settings_name_accepts(p32 code) { return (code >= '0' && code <= '9') || ((code | 32) >= 'a' && (code | 32) <= 'z') || code == '-' ? null : WORDS(settings_name_chars); }
static fn settings_edit_end(void) { ui_field_close(&settings.edit); ui_page_redraw(&settings.page); }
static fn settings_port_set(const struct settings_item address_to item, b32 allow) { settings_act(allow ? 'v' : 'x', item->port, null); }
static char settings_forget_code(unsigned char kind) { return kind == SETTINGS_NETWORK ? 'f' : kind == SETTINGS_DEVICE ? 'd' : kind == SETTINGS_LINK ? 'r' : 0; }
static fn settings_dismiss_notice(unsigned int code) { if (windows_issue_kernel(code)) windows_kernel_dismiss(settings.own.table, 1u << (code - WINDOWS_ISSUE_KERNEL_GPU)); }

static fn settings_edit_begin(int row, const char address_to text, b32 masked)
{
        struct ui_text address_to t = &settings.edit;
        int dom = settings_domain_of(row, null);
        string_copy_bounded((string_address)settings.edit_from, (string_address)text, sizeof(settings.edit_from));
        ui_field_begin(t, &settings.own, settings.edit_from, row);
        t->masked = masked, ui_field_focus(t, true), t->cancels = dom != SETTINGS_DOM_ROW;
        t->most = dom == SETTINGS_DOM_LIST || dom == SETTINGS_DOM_TRY ? SETTINGS_ITEM_LABEL - 1
                  : dom == SETTINGS_DOM_COMMAND || (dom == SETTINGS_DOM_ROW && (settings_rows[row].flags & SETTINGS_SPLIT)) ? SETTINGS_TYPED - 1 : SETTINGS_VALUE - 1;
        if (row == SETTINGS_NAME_ROW)
                t->accept = settings_name_accepts, t->most = SETTINGS_NAME_MOST, t->most_said = WORDS(settings_name_long);
        // A command line for desktop startup has no most: the verb keeps any line (settings_startup_typed reads it whole).
        if (settings_list_of(row) == SETTINGS_STARTUP_LIST)
                t->most = 0;
        // Waterlink's add row typed is the row of its way's (a name and a code, split), and a change holds SETTINGS_TYPED of it.
        else if (settings_list_of(row) == 3)
                t->most = SETTINGS_TYPED - 1;
        ui_page_redraw(&settings.page);
}

static b32 settings_edit_shown(void)
{
        int at = settings_pos(settings_editing()), top = at >= 0 ? ui_list_row_y(&settings.list, at) : 0;
        int tall = at >= 0 && settings.list.tall[at] > 0 ? settings.list.tall[at] : ui_px(&settings.ui, UI_ROW);
        return at >= 0 && top + tall > settings.list.y && top < settings.list.y + settings.list.h;
}

static fn settings_item_activate(int row, const struct settings_item address_to item)
{
        char line[SETTINGS_STATUS];
        if (item->kind == SETTINGS_NETWORK)
        {
                if (item->flags & SETTINGS_ITEM_JOINED)
                        language_format(line, sizeof(line), WORDS(settings_already_joined), item->label), settings_say((string_address)line);
                else if (item->flags & SETTINGS_ITEM_CANNOT)
                        settings_say((string_address)WORDS(settings_cannot_join));
                else if (item->flags & SETTINGS_ITEM_OPEN)
                        settings_act('j', item->label, null);
                else
                        settings_edit_begin(row, "", true), string_copy_bounded((string_address)settings.joining, (string_address)item->label, sizeof(settings.joining)), settings_say((string_address)WORDS(settings_type_passphrase));
        }
        else if (item->kind == SETTINGS_PORT)
                settings_port_set(item, !(item->flags & SETTINGS_ITEM_JOINED));
        else if (item->kind == SETTINGS_STARTUP)
                settings_startup_apply(SETTINGS_STARTUP_TURN, (int)(item - settings.item[SETTINGS_STARTUP_LIST]), 0);
        // An add row of ways (the startup list's: a program from the picker or a command typed; Waterlink's: a code shown or one typed): its
        // ways a menu under it, and where the language's words left one, the last. Waterlink's stops a pairing that waits.
        else if (item->kind == SETTINGS_ADD && settings_item_in(item, 3) && settings_pair_waiting(settings_way_row(1)))
                system_call_2(syscall(kill), (positive)settings.runner.child, SIGTERM);
        else if (item->kind == SETTINGS_KEY)
                settings_keys_menu(row, item);
        else if (item->kind == SETTINGS_ADD && (settings_item_startup(item) || settings_item_in(item, 3) || settings_item_in(item, SETTINGS_KEYS_LIST)))
        {
                if (ui_list_ways(&settings.ui, &settings.list, &settings.popup, &settings.own, row))
                        settings.ways = row + 1;
                else
                        settings_way_taken(row, 1);
        }
        // A list's row of a registry row (Waterlink's purge): that row's verb, as its own row's press would run it.
        else if (item->kind == SETTINGS_LIST_ACTION)
        {
                int way = settings_way_row(item->where);
                if (way >= 0 && !settings_action_busy(way))
                        settings_change(way, "");
        }
        // Bluetooth's add row listens for what is near (moonwater bluetooth scan), and a device it heard pairs at Enter.
        else if (item->kind == SETTINGS_ADD && settings_item_in(item, 1))
                settings_act('s', "10", null), settings_say((string_address)WORDS(settings_bt_listening));
        else if (item->kind == SETTINGS_DEVICE && item->port[0] && !(item->flags & SETTINGS_ITEM_SAVED))
                settings_act('p', item->port, null), settings_say((string_address)WORDS(settings_bt_pairing));
        else if (item->kind == SETTINGS_AI && item->where == SETTINGS_AI_ROUTE)
        {
                struct ai_policy p;
                ai_policy_load(&p);
                p.max_tier = p.max_tier == AI_TIER_LOCAL ? AI_TIER_PEER : p.max_tier == AI_TIER_PEER ? AI_TIER_EXTERNAL : AI_TIER_LOCAL;
                ai_policy_save(&p);
                settings_feed_ai(), settings_rebuild();
                settings_say((string_address)ai_tier_name(p.max_tier));
        }
        else if (item->kind == SETTINGS_AI && item->where == SETTINGS_AI_MODELS)
        {
                struct ai_policy p;
                ai_policy_load(&p);
                ai_sanitize_copy(p.default_model, sizeof(p.default_model), item->label);
                ai_policy_save(&p);
                settings_feed_ai(), settings_rebuild();
                settings_say((string_address)item->label);
        }
        else if (item->kind == SETTINGS_AI && item->where == SETTINGS_AI_APPS && item->detail[0])
        {
                string_address words[4] = {(string_address) "/bin/sh", (string_address) "-c", (string_address)item->detail, null};
                bipolar pid = system_fork();
                if (pid == 0)
                {
                        system_call(syscall(setsid));
                        system_call_3(syscall(execve), (positive)words[0], (positive)words, (positive)environ);
                        exit(127);
                }
                settings_say((string_address)item->label);
        }
        else if (item->kind == SETTINGS_ADD && settings_item_in(item, SETTINGS_AI_LIST))
                settings_dialog_open(item->where == SETTINGS_AI_SERVERS ? SETTINGS_DIALOG_AI_SERVER : SETTINGS_DIALOG_AI_PROVIDER, row);
        else if (item->kind == SETTINGS_ADD)
                settings_edit_begin(row, "", false), settings_say((string_address)WORDS(settings_type_device));
        else if (item->kind == SETTINGS_LINK)
                settings_say((string_address)settings_item_text(item)); // a machine has no fold: all it says is in its row
        else if (item->flags & SETTINGS_ITEM_DRIVE)
                settings_say((string_address)WORDS(settings_item_drive));
        else if (item->kind != SETTINGS_NOTE)
                settings_say((string_address)settings_item_text(item));
        ui_page_redraw(&settings.page);
}

// A saved item forgotten (a network, a device kept, a machine linked): the first ask says what goes, and the second, the same, does it.
static fn settings_forget_item(const struct settings_item address_to item)
{
        if (item && item->kind == SETTINGS_AI && item->where == SETTINGS_AI_EXTERNALS)
        {
                struct ai_provider list[AI_MAX_PROVIDERS];
                positive n = ai_providers_load_file(AI_PROVIDERS_FILE, AI_TIER_EXTERNAL, list, AI_MAX_PROVIDERS), out_n = 0;
                for (positive i = 0; i < n; i++)
                {
                        if (string_length((string_address)list[i].name) == string_length((string_address)item->label) &&
                            memory_compare_ascii_case(list[i].name, item->label, string_length((string_address)item->label)) == 0)
                                continue;
                        if (out_n != i)
                                list[out_n] = list[i];
                        out_n++;
                }
                if (out_n != n && ai_providers_save(list, out_n))
                        (void)ai_key_set(item->label, ""), settings_feed_ai(), settings_rebuild();
                return;
        }
        char code = item && (item->flags & SETTINGS_ITEM_SAVED) ? settings_forget_code(item->kind) : 0, text[SETTINGS_STATUS];
        if (!code)
                return;
        if (!ui_confirm_ask(&settings.confirm, -1 - (int)item->kind, item->label))
                return language_format(text, sizeof(text), WORDS(settings_forget), item->label), settings_confirm_say(text), ui_page_redraw(&settings.page);
        // A paired Bluetooth device is forgotten by its address (moonwater bluetooth forget), a name kept by its name.
        if (item->kind == SETTINGS_DEVICE && item->port[0])
                return settings_act('g', item->port, null);
        settings_act(code, item->label, null);
}

// Whether the item's remove asked once and waits for the second (its row says so: settings_describe_item).
static b32 settings_forget_asked(const struct settings_item address_to item)
{
        return item && (item->flags & SETTINGS_ITEM_SAVED) && settings_forget_code(item->kind) && settings.confirm.armed &&
               settings.confirm.what == -1 - (int)item->kind && string_equals((string_address)settings.confirm.text, (string_address)item->label);
}

static fn settings_forget(void) { settings_forget_item(settings_item(settings.list.focus)); }

static fn settings_row_activate(int row, int offset, int way)
{
        const struct settings_row address_to w = &settings_rows[offset];
        char next[SETTINGS_VALUE];
        if (settings_pair_waiting(row))
                return (void)system_call_2(syscall(kill), (positive)settings.runner.child, SIGTERM);
        if (!w->output && settings.state[row] == SETTINGS_ABSENT)
                return settings_say((string_address)WORDS(settings_not_here));
        if (!w->output && settings.state[row] == SETTINGS_UNREAD)
                return;
        switch (w->kind)
        {
        case SETTINGS_FIELD:  return settings_edit_begin(row, settings.value[row], false), settings_say((string_address)WORDS(settings_edit_keys));
        case SETTINGS_INFO:   return;
        case SETTINGS_CHOICE: return settings_menu_open(row);
        case SETTINGS_ACTION: if (settings_pair_row(row)) settings_dialog_pair(); else if (!settings_action_busy(row)) settings_change(row, ""); return;
        case SETTINGS_SLIDER:
        {
                long number = 0, to;
                if (settings.state[row] != SETTINGS_READ || !setting_typed_number(w, (string_address)settings.value[row], &number))
                        return;
                to = number + way * settings_slider_step(w), to = to < w->low ? w->low : to > w->high ? w->high : to;
                if (to != number)
                        positive_into_string((p8 address_to)next, (positive)to), settings_change(row, next);
                return;
        }
        }
        // A switch that is down shows off and its word is on: its press takes the word back (settings_state_down_press_on), where a
        // turn from what it shows sent on again and left no way to turn off what the machine keeps starting.
        if (w->kind == SETTINGS_SWITCH && !settings_turning_is(row) && settings_bit(settings.down, row))
        {
                settings_change(row, settings_state_down_press_on(way) ? "on" : "off");
                return;
        }
        // A switch turns from what it shows: where it goes while it turns (a second press takes the first back), else what was read.
        settings_next(w, w->kind == SETTINGS_SWITCH ? settings_switch_word(row) : settings.value[row], way, next, sizeof(next));
        if (next[0] && !string_equals((string_address)next, (string_address)(w->kind == SETTINGS_SWITCH ? settings_switch_word(row) : settings.value[row])))
                settings_change(row, next);
}

// A grant of a machine linked turned (part, in settings_link_grants' order), by its switch under the fold or its check in the row; this
// machine's own row turns the grant for every machine. Allowing is a deliberate act; a grant this machine allows none of stays off.
static fn settings_link_grant_flip(struct settings_item address_to item, int part)
{
        unsigned short bit;
        b32 allow;
        if (!item || item->kind != SETTINGS_LINK || part < 0 || part >= SETTINGS_LINK_GRANTS)
                return;
        bit = (unsigned short)(1u << part);
        if (item->where == 0)
        {
                allow = (settings_link_global_grants & bit) == 0;
                if (allow && !settings.hand)
                        return settings_say((string_address)WORDS(settings_virtual_refused));
                settings_link_global_grants ^= bit;
                item->grants = settings_link_global_grants;
                settings_act(allow ? 'L' : 'N', settings_link_grants[part].word, null);
                return;
        }
        if (!(settings_link_global_grants & bit))
                return settings_say((string_address)WORDS(settings_link_disabled));
        allow = (item->grants & bit) == 0;
        if (allow && !settings.hand)
                return settings_say((string_address)WORDS(settings_virtual_refused));
        item->grants ^= bit;
        settings_act(allow ? 'l' : 'n', item->label, settings_link_grants[part].word);
}

static fn settings_link_grant_toggle(int at)
{
        if (at >= 0 && at < settings_sub_count && settings_sub[at].action == SETTINGS_SUB_LINK_GRANT)
                settings_link_grant_flip(settings_item(settings_sub[at].owner), settings_sub[at].part);
}

static fn settings_activate(int row, int way)
{
        int offset;
        switch (settings_domain_of(row, &offset))
        {
        case SETTINGS_DOM_ROW:     settings_row_activate(row, offset, way); break;
        case SETTINGS_DOM_COMMAND: if (settings_takes(row)) settings_edit_begin(row, "", false); else settings_run(row, ""); break;
        case SETTINGS_DOM_LIST:    if (settings_item(row)) settings_item_activate(row, settings_item(row)); break;
        case SETTINGS_DOM_SUB:
                if (settings_partitions_owner(row) >= 0) settings_toggle(settings_partitions_owner(row)), ui_page_redraw(&settings.page);
                else if (offset < settings_sub_count && settings_sub[offset].action == SETTINGS_SUB_LINK_GRANT) settings_link_grant_toggle(offset), ui_page_redraw(&settings.page);
                // Dismiss: a line of the banner is hidden while it stands, and shown again at the page's next refresh if it still does.
                else if (offset < settings_sub_count && settings_sub[offset].action == SETTINGS_SUB_ALARM && settings_sub[offset].code < settings_alarm_count)
                        settings_alarm_list[settings_sub[offset].code].dismissed = 1, settings_rebuild(), ui_page_redraw(&settings.page);
                break;
        case SETTINGS_DOM_TRY:     if (offset == SETTINGS_TRY_REPEAT) settings_edit_begin(row, "", false); break;
        case SETTINGS_DOM_ABOUT:   settings_about_press(row), ui_page_redraw(&settings.page); break;
        }
}

static fn settings_said_of(int before)
{
        int dom = settings_domain_of(settings.list.focus, null);
        if (dom == SETTINGS_DOM_COMMAND || dom == SETTINGS_DOM_LIST)
                settings_say((string_address)settings_text(settings.list.focus));
        else if (dom >= SETTINGS_DOM_SUB || settings_domain_of(before, null) > SETTINGS_DOM_ROW)
                settings_say((string_address) "");
}

static fn settings_group_choose(int group)
{
        int last = settings_groups() - 1, before = settings.page.chosen;
        b32 typed = settings_filter_length() != 0 || settings_filter_typed();
        group = group < 0 ? 0 : group > last ? last : group;
        if (group == before && !typed)
                return;
        settings.page.chosen = group, settings.map.keys = false, settings.feed_due = 0;
        settings_filter_clear(), ui_scroll_set(&settings.list.scroll, 0), ui_confirm_drop(&settings.confirm), settings_refilter();
        if (settings.list.count)
                settings.list.focus = settings.list.id[0];
        ui_page_column_show(&settings.ui, &settings.page);
        settings_say_redraw(settings.list.focus >= SETTINGS_ANY ? settings_text(settings.list.focus) : "");
}

static fn settings_edit_commit(void)
{
        char typed[SETTINGS_TYPED];
        positive length, start = 0;
        int row = settings_editing();
        if (settings_list_of(row) == SETTINGS_STARTUP_LIST)
                return settings_startup_typed();
        length = ui_text_string(&settings.edit, (p8 address_to)typed, sizeof(typed));
        while (!settings.edit.masked && start < length && typed[start] == ' ') start++;
        while (!settings.edit.masked && length > start && typed[length - 1] == ' ') length--;
        typed[length] = 0, length -= start;
        switch (settings_domain_of(row, null))
        {
        case SETTINGS_DOM_TRY: break;
        case SETTINGS_DOM_LIST:
        {
                const struct settings_item address_to it = settings_item(row);
                if (!length) settings_say((string_address)WORDS(settings_nothing_typed));
                else if (it && it->kind == SETTINGS_NETWORK) settings_act('j', it->label, typed + start);
                else if (it && it->kind == SETTINGS_ADD && settings_item_in(it, 3) && settings_way_row(2) >= 0) settings_change(settings_way_row(2), typed + start);
                else if (it && it->kind == SETTINGS_ADD && settings_item_in(it, SETTINGS_KEYS_LIST))
                {
                        unsigned char w = it->where == SETTINGS_KEYS_SSH ? 6 : it->where == SETTINGS_KEYS_TRUST ? 8 : 5;
                        if (settings_way_row(w) >= 0)
                                settings_change(settings_way_row(w), typed + start);
                }
                else if (it && it->kind == SETTINGS_ADD && settings_item_in(it, SETTINGS_AI_LIST))
                {
                        char name[AI_NAME_MAX], url[AI_ENDPOINT_MAX], key[256];
                        const char address_to s = typed + start;
                        positive ni = 0, ui = 0, ki = 0;
                        while (*s == ' ') s++;
                        while (*s && *s != ' ' && ni + 1 < sizeof(name)) name[ni++] = *s++;
                        name[ni] = 0;
                        while (*s == ' ') s++;
                        while (*s && *s != ' ' && ui + 1 < sizeof(url)) url[ui++] = *s++;
                        url[ui] = 0;
                        while (*s == ' ') s++;
                        while (*s && *s != ' ' && ki + 1 < sizeof(key)) key[ki++] = *s++;
                        key[ki] = 0;
                        if (!name[0] || !url[0] || !ai_field_clean(name) || !ai_field_clean(url) ||
                            (ui < 8 || (memory_compare_ascii_case(url, "http://", 7) != 0 && memory_compare_ascii_case(url, "https://", 8) != 0)))
                                settings_say((string_address) "Expected: name http(s)://endpoint [api-key]");
                        else
                        {
                                struct ai_provider list[AI_MAX_PROVIDERS];
                                positive n = ai_providers_load_file(AI_PROVIDERS_FILE, AI_TIER_EXTERNAL, list, AI_MAX_PROVIDERS), idx = n;
                                for (positive i = 0; i < n; i++)
                                        if (string_length((string_address)list[i].name) == ni && memory_compare_ascii_case(list[i].name, name, ni) == 0)
                                                idx = i;
                                if (idx < AI_MAX_PROVIDERS)
                                {
                                        if (idx == n) n++;
                                        memory_zero(&list[idx], sizeof(list[idx]));
                                        list[idx].tier = AI_TIER_EXTERNAL;
                                        list[idx].dialect = memory_search_ascii_case(url, ui, "anthropic", 9) ? AI_DIALECT_ANTHROPIC
                                                            : memory_search_ascii_case(url, ui, ":11434", 6) ? AI_DIALECT_OLLAMA : AI_DIALECT_OPENAI;
                                        ai_sanitize_copy(list[idx].name, sizeof(list[idx].name), name);
                                        ai_sanitize_copy(list[idx].endpoint, sizeof(list[idx].endpoint), url);
                                        if (ai_providers_save(list, n))
                                        {
                                                if (key[0] && ai_field_clean(key))
                                                        (void)ai_key_set(name, key);
                                                settings_feed_ai(), settings_rebuild();
                                                settings_say((string_address)name);
                                        }
                                }
                        }
                        memory_wipe(key, sizeof(key));
                }
                else if (it && it->kind == SETTINGS_ADD) settings_act('a', typed + start, null);
                break;
        }
        case SETTINGS_DOM_COMMAND:
                if (!settings_run(row, typed + start))
                {
                        memory_wipe(typed, sizeof(typed));
                        return;
                }
                break;
        case SETTINGS_DOM_ROW:
                if (!length) settings_say((string_address)WORDS(settings_nothing_kept));
                else if (!string_equals((string_address)typed + start, (string_address)settings.edit_from) && !string_equals((string_address)typed + start, (string_address)settings.value[row]))
                        settings_change(row, typed + start);
                break;
        }
        memory_wipe(typed, sizeof(typed));
        settings_edit_end();
}

static fn settings_edit_asked(p32 asks)
{
        if (asks & UI_TEXT_MENU) settings_field_menu();
        if (asks & UI_TEXT_REFUSED) settings_say((string_address)settings.edit.refused);
        if (asks & (UI_TEXT_SUBMIT | UI_TEXT_COMMIT)) settings_edit_commit();
        else if (asks & UI_TEXT_CANCEL) settings_edit_end();
        else if (asks) ui_page_redraw(&settings.page);
}

static struct ui_text address_to settings_filter_field(void)
{
        if (!settings.filter_open)
                ui_field_open(&settings.filter_edit, &settings.own, ""), settings.filter_edit.most = SETTINGS_FILTER - 1, settings.filter_edit.keeps_vertical = true, settings.filter_open = true;
        return &settings.filter_edit;
}

static b32 settings_filter_typed(void) { return settings.filter_open && doc_length(&settings.filter_edit.doc) != 0; }
static fn settings_filter_clear(void) { if (settings.filter_open) ui_text_set(&settings.filter_edit, (const p8 address_to) "", 0), ui_text_search_changed(&settings.filter_edit); }

static fn settings_filter_asked(p32 asks)
{
        if (asks & UI_TEXT_REFUSED)
                settings_say((string_address)settings.filter_edit.refused);
        if (!asks || (asks & (UI_TEXT_SUBMIT | UI_TEXT_CANCEL)))
                return;
        if (!ui_text_search_changed(settings_filter_field()))
                return ui_page_redraw(&settings.page);
        ui_scroll_set(&settings.list.scroll, 0), settings.page.pane = 1, settings_refilter();
        if (settings.list.count)
                settings.list.focus = settings.list.id[0], ui_page_reveal(&settings.ui, &settings.page, &settings.list);
}

static b32 settings_filter_starts(const struct window_event address_to e)
{
        if (e->flags & (WINDOW_KEY_CONTROL | WINDOW_KEY_ALT))
                return false;
        switch (e->a)
        {
        case UI_KEY_ESCAPE: case UI_KEY_TAB: case UI_KEY_ENTER: case UI_KEY_ENTER_PAD: case UI_KEY_SPACE:
        case UI_KEY_HOME: case UI_KEY_UP: case UI_KEY_PAGE_UP: case UI_KEY_LEFT: case UI_KEY_RIGHT:
        case UI_KEY_END: case UI_KEY_DOWN: case UI_KEY_PAGE_DOWN: case UI_KEY_DELETE: case UI_KEY_BACKSPACE: return false;
        }
        return e->b != ' ';
}

static b32 settings_steps(int row) { return row < SETTINGS_ANY && (settings_rows[row].kind == SETTINGS_STEP || settings_rows[row].kind == SETTINGS_SLIDER); }

static positive settings_map_layout(int at, int x, int y, char address_to value, positive room)
{
        int low_x = x, low_y = y, count = settings.map.graph.nodes;
        const struct ui_graph_node address_to node = settings.map.node;
        positive length = 0;
        if (at < 0 || !settings.own.table || at >= count || !room)
                return 0;
        for (int k = 0; k < count; k++)
                low_x = k != at && node[k].x < low_x ? node[k].x : low_x, low_y = k != at && node[k].y < low_y ? node[k].y : low_y;
        for (int k = 0; k < count; k++)
        {
                settings.map.sent_x[k] = (k == at ? x : node[k].x) - low_x, settings.map.sent_y[k] = (k == at ? y : node[k].y) - low_y;
                length = settings_cat(value, room, settings_cat(value, room, settings_cat(value, room, length, k ? " " : ""), settings.own.table->output_name[k]), " place ");
                length = settings_cat_num(value, room, settings_cat(value, room, settings_cat_num(value, room, length, settings.map.sent_x[k]), " "), settings.map.sent_y[k]);
        }
        return length + 1 < room ? length : 0;
}

static void settings_map_place(int at, int x, int y)
{
        int row = settings_output_row(SETTINGS_OUT_TURN);
        char value[SETTINGS_TYPED];
        if (row < 0 || !settings_map_layout(at, x, y, value, sizeof(value)))
                return;
        settings.map.sent = true, settings.map.sent_at = (positive)ui_kit.now, settings.map.sent_count = (unsigned int)settings.map.graph.nodes;
        if (at < (int)settings.map.shown)
                settings.map.shown_x[at] = x, settings.map.shown_y[at] = y;
        settings_change(row, value);
}

#define SETTINGS_MAP_STEP 10

static b32 settings_map_stepped(int dx, int dy, int *x, int *y)
{
        unsigned int number[WINDOWS_OUTPUTS] = {0}, count = settings_map_load(number);
        int at = settings.map.display;
        if (count < 2 || at < 0 || at >= (int)count)
                return false;
        *x = settings.map.node[at].x + dx * SETTINGS_MAP_STEP, *y = settings.map.node[at].y + dy * SETTINGS_MAP_STEP;
        settings_map_frame(), ui_graph_settle(&settings.ui, &settings.map.graph, at, x, y, false);
        return *x != settings.map.node[at].x || *y != settings.map.node[at].y;
}

static fn settings_map_damage(void) { ui_page_damage(&settings.page, settings.map.panel.y, settings.map.panel.y + settings.map.panel.h); }

static b32 settings_map_key(const struct window_event address_to event)
{
        unsigned int number[WINDOWS_OUTPUTS] = {0}, count = settings_map_load(number), did;
        int at = settings.map.display, dx = (event->a == UI_KEY_RIGHT) - (event->a == UI_KEY_LEFT), dy = (event->a == UI_KEY_DOWN) - (event->a == UI_KEY_UP), x, y;
        if (event->a == UI_KEY_ENTER || event->a == UI_KEY_ENTER_PAD)
                return settings_change(SETTINGS_JOB_IDENTIFY, ""), true;
        if (!dx && !dy)
        {
                settings_map_frame(), did = ui_graph_key(&settings.ui, &settings.map.graph, event);
                if (did & UI_GRAPH_DRAW) settings_map_damage();
                if (did & UI_GRAPH_TAKEN) return true;
                return settings.map.keys = false, false;
        }
        if (event->flags & WINDOW_KEY_SHIFT)
        {
                if (settings_map_stepped(dx, dy, &x, &y))
                        settings_map_place(at, x, y);
        }
        else if (dy > 0)
                settings.map.keys = false;
        else if (count && at >= 0 && at < (int)count)
        {
                int wanted = (int)number[at] + (dx < 0 || dy < 0 ? -1 : 1);
                int hit = settings_map_numbered(number, count, (unsigned int)(wanted < 1 ? 1 : wanted > (int)count ? (int)count : wanted));
                if (hit >= 0) settings.map.display = hit;
        }
        return ui_page_redraw(&settings.page), true;
}

static const struct ui_page_keys settings_page_keys = {settings_steps, settings_activate, settings_said_of, settings_group_choose, settings_forget};

static b32 settings_router_keyed(const struct window_event address_to event);
static b32 settings_router_enter(void);
static b32 settings_key(const struct window_event address_to event)
{
        int focus = settings.list.focus;
        if (settings_router_keyed(event))
                return true;
        if (!(event->flags & WINDOW_KEY_DOWN))
                return ui_graph_key(&settings.ui, &settings.map.graph, event), true;
        if (settings.page.menu_row >= 0 || (settings.popup.open && ((settings.popup.list && !settings.popup.field) || settings.ways)))
                return settings_menu_answer(ui_popmenu_event(&settings.ui, &settings.popup.menu, event, 0, 0)), true;
        if (settings_editing() >= 0 && !settings_edit_shown())
        {
                if (settings.edit.cancels) settings_edit_end(); else settings_edit_commit();
                ui_page_redraw(&settings.page);
        }
        if (settings_editing() >= 0)
        {
                if (event->a != UI_KEY_ENTER && event->a != UI_KEY_ENTER_PAD)
                        ui_confirm_drop(&settings.confirm);
                ui_field_focus(&settings.edit, true);
                settings_edit_asked(ui_field_event(&settings.ui, &settings.edit, null, event, 0, 0));
                return true;
        }
        if (settings.page.card)
        {
                b32 moved = false;
                if (ui_lines_key(&settings.ui, &settings.card, (int)event->a, &moved))
                        return moved ? (settings_changed(settings.page.top, settings.page.bottom), true) : true;
                if (event->a == UI_KEY_ESCAPE || event->a == UI_KEY_ENTER || event->a == UI_KEY_ENTER_PAD || event->a == UI_KEY_SPACE || event->a == UI_KEY_BACKSPACE)
                        settings_card_leave();
                return true;
        }
        if (ui_page_context_key(&settings.ui, &settings.page, &settings.list, event))
                return true;
        if (event->a == UI_KEY_DELETE && !settings_filter_typed() && settings.list.focus >= SETTINGS_SUB_BASE && settings.list.focus - SETTINGS_SUB_BASE < settings_sub_count)
                return settings_dismiss_notice(settings_sub[settings.list.focus - SETTINGS_SUB_BASE].code), true;
        if ((event->a == UI_KEY_RIGHT || event->a == UI_KEY_LEFT) && settings.list.focus >= 0 && settings_editing() < 0 && !settings_filter_typed())
        {
                int drive = settings_partitions_owner(settings.list.focus), row = drive >= 0 ? drive : settings.list.focus;
                const struct settings_item address_to lit = drive < 0 && row >= SETTINGS_ANY ? settings_item(row) : null;
                int exp = drive >= 0 ? (settings_exp_get(drive) ? UI_ROW_EXPANDER_OPEN : UI_ROW_EXPANDER_SHUT)
                        : row < SETTINGS_ANY ? settings_expander(row)
                        : (lit && lit->kind == SETTINGS_LINK) ? (settings_exp_get(row) ? UI_ROW_EXPANDER_OPEN : UI_ROW_EXPANDER_SHUT) : 0;
                if (exp && (event->a == UI_KEY_RIGHT) == (exp == UI_ROW_EXPANDER_SHUT))
                        return settings_toggle(row), ui_page_redraw(&settings.page), true;
        }
        if (settings.map.keys)
        {
                if (settings_map_on() && settings.page.pane && settings_map_key(event))
                        return true;
                settings.map.keys = false;
        }
        if (settings.confirm.what < 0 ? event->a != UI_KEY_DELETE : event->a != UI_KEY_ENTER && event->a != UI_KEY_ENTER_PAD && event->a != UI_KEY_SPACE)
                ui_confirm_drop(&settings.confirm);
        if ((event->flags & WINDOW_KEY_CONTROL) && !(event->flags & (WINDOW_KEY_ALT | WINDOW_KEY_SHIFT)) && ui_key_letter(event) == 'f')
        {
                struct ui_text address_to field = settings_filter_field();

                ui_field_focus(field, true), ui_text_wake(field);
                return ui_page_redraw(&settings.page), true;
        }
        if (settings_filter_typed() || settings_filter_starts(event) ||
            (settings.filter_open && settings.filter_edit.focused && (event->flags & WINDOW_KEY_CONTROL) && !(event->flags & WINDOW_KEY_ALT) && ui_key_letter(event) == 'v'))
        {
                struct ui_text address_to field = settings_filter_field();
                p32 asks;
                ui_field_focus(field, true);
                asks = ui_field_event(&settings.ui, field, &settings.popup, event, 0, 0);
                settings_filter_asked(asks);
                if (asks & UI_TEXT_CANCEL)
                        return settings_filter_clear(), settings_refilter(), true;
                if ((asks & UI_TEXT_SUBMIT) && settings_pos(settings.list.focus) >= 0)
                        settings.page.pane = 1, settings_activate(settings.list.focus, 1);
                if (asks)
                        return true;
        }
        // The keys' management of a row the person keeps (an ordered one moved by Alt+Up and Alt+Down, one with a remove button by Delete).
        if (settings.page.pane && ui_list_manage_key(&settings.ui, &settings.list, event))
                return settings_managed(), ui_page_redraw(&settings.page), true;
        if (event->a == UI_KEY_ESCAPE)
                return settings_stop();
        if (settings.page.pane && event->a == UI_KEY_UP && settings_map_on() && settings.list.focus == settings_output_row(SETTINGS_OUT_SCREEN) && settings_map_count())
                return settings.map.keys = true, ui_page_redraw(&settings.page), true;
        ui_page_key(&settings.ui, &settings.page, &settings.list, (int)event->a, &settings_page_keys);
        // Down past the page's last row: the keys go to the mix router under it (its graph, ui.c's wiring keys).
        if (event->a == UI_KEY_DOWN && settings.page.pane && settings.list.focus == focus)
                settings_router_enter();
        return true;
}

/* ---- row description & context menus ---- */

static b32 settings_row_is(int at, const char address_to path) { return at >= 0 && at < (int)SETTINGS_ROWS && settings_rows[at].path && string_equals((string_address)settings_rows[at].path, (string_address)path); }

static b32 settings_is_tabs(int row)
{
        const struct settings_row address_to w = &settings_rows[row];
        char each[SETTINGS_VALUE];
        positive count = 0;
        if (w->kind != SETTINGS_CHOICE || w->output != SETTINGS_OUT_NONE || (w->flags & (SETTINGS_LANGUAGE | SETTINGS_INK | SETTINGS_BATTERIES | SETTINGS_TRANSPORT)))
                return false;
        for (; settings_word(w->choices, count, each, sizeof(each)); count++)
        {
                if (count == 3)
                        return false;
                for (const char address_to p = settings_label_of(row, each); *p; p++)
                        if (*p == ' ')
                                return false;
        }
        return count > 0;
}

static positive settings_word_append(char address_to into, positive room, positive at, const char address_to word)
{
        positive len = string_length((string_address)word);
        if (at + len + 2 >= room)
                return at;
        if (at)
                into[at++] = ' ';
        string_copy_bounded((string_address)into + at, (string_address)word, room - at);
        return at + len;
}

static const char address_to settings_tab_words(int row)
{
        static char shown[SETTINGS_VALUE];
        char each[SETTINGS_VALUE];
        positive at = 0;
        shown[0] = 0;
        for (positive k = 0; settings_word(settings_rows[row].choices, k, each, sizeof(each)); k++)
                at = settings_word_append(shown, sizeof(shown), at, settings_label_of(row, each));
        return shown;
}

static const char address_to settings_port_words(void)
{
        static char shown[SETTINGS_VALUE];
        return settings_word_append(shown, sizeof(shown), settings_word_append(shown, sizeof(shown), 0, language_of("allow")), language_of("deny")), shown;
}

static const char address_to settings_number_shown(int row, const char address_to word)
{
        static char shown[SETTINGS_VALUE];
        const struct settings_row address_to w = &settings_rows[row];
        long number = 0;
        positive len;
        if (w->type != SETTING_NUMBER || w->kind != SETTINGS_FIELD || !setting_typed_number(w, (string_address)word, &number))
                return settings_label_of(row, word);
        len = settings_cat_num(shown, sizeof(shown), 0, number);
        if (setting_percent(w))
                settings_cat(shown, sizeof(shown), len, "%");
        else if (w->unit)
                settings_cat_sep(shown, sizeof(shown), len, " ", language_of(w->unit));
        return shown;
}

static const char address_to settings_state_text(int id, unsigned int state, const char address_to shown)
{
        return state == SETTINGS_UNREAD ? "..." : state == SETTINGS_ABSENT ? WORDS(settings_not_here)
               : state == SETTINGS_FAILED || !shown[0] ? WORDS(settings_unknown) : settings_number_shown(id, shown);
}

static const unsigned int address_to settings_startup_picture(int id, int side)
{
        const struct settings_item address_to it = settings_item(id);
        return it && it->kind == SETTINGS_STARTUP && it->app >= 0 ? ui_apps_picture_kept(it->app, side) : null;
}

// Two ways of an add row in the language, a '|' apart (ui_list_ways): the kit takes a way of UI_ROW_WAY_TEXT at most, so two are this room.
static const char address_to settings_ways_of(char address_to ways, positive room, const char address_to first, const char address_to second)
{
        settings_cat(ways, room, settings_cat(ways, room, settings_cat(ways, room, 0, first), "|"), second);
        return ways;
}

static const char address_to settings_startup_ways(void)
{
        static char ways[2 * UI_ROW_WAY_TEXT + 2];
        return settings_ways_of(ways, sizeof(ways), WORDS(settings_startup_program), WORDS(settings_startup_command));
}

static const char address_to settings_link_ways(void)
{
        static char ways[2 * UI_ROW_WAY_TEXT + 2];
        return settings_ways_of(ways, sizeof(ways), WORDS(settings_link_show), WORDS(settings_link_type));
}

// The keys' add row's ways, by area: Waterlink (.way 4 and 5), Trust (.way 7 and 8), and SSH (one way: inline input).
static const char address_to settings_keys_ways(unsigned char where)
{
        static char ways[2 * UI_ROW_WAY_TEXT + 2];
        int first = settings_way_row(where == SETTINGS_KEYS_TRUST ? 7 : 4);
        int second = settings_way_row(where == SETTINGS_KEYS_TRUST ? 8 : 5);
        if (where == SETTINGS_KEYS_SSH)
                return null;
        return first < 0 || second < 0 ? null
                                       : settings_ways_of(ways, sizeof(ways), language_of(settings_rows[first].label), language_of(settings_rows[second].label));
}

/*
        A startup entry's row: one of the ordered group (its grip at the start), a remove button at its end and a switch for on or off. An
        app is its picture (its symbol where it has none yet) and its name, its command the quiet note; a command is the terminal's symbol
        and the command itself.
*/
static fn settings_startup_describe(const struct settings_item address_to it, struct ui_row address_to row)
{
        struct setting_startup e;
        if (!settings_startup_entry(it, &e))
                return;
        row->order = SETTINGS_STARTUP_ORDER, row->remove = true, row->columns = settings_columns_for(SETTINGS_STARTUP_LIST);
        row->cell_check = 1u << SETTINGS_STARTUP_ON_COLUMN, row->cell_on = e.on ? 1u << SETTINGS_STARTUP_ON_COLUMN : 0;
        row->label = settings_startup_label(it);
        if (!e.app)
                return (void)(row->icon = UI_ICON_TERMINAL + 1);
        row->cells[1] = e.command, row->tile_picture = settings_startup_picture;
        ui_apps_symbol(it->app, row);
}

static fn settings_describe_item(int id, const struct settings_item address_to item, struct ui_row address_to row)
{
        int list = settings_list_of(id);
        if (item->kind == SETTINGS_STARTUP)
                return settings_startup_describe(item, row);
        // A key: one row of columns, its name, kind, id, state and fingerprint, dim while it is off or blocked; Enter is its menu.
        if (item->kind == SETTINGS_AI)
        {
                row->columns = settings_columns_for(SETTINGS_AI_LIST);
                row->cells[1] = item->access, row->cells[2] = language_of(item->state), row->cells[3] = item->detail;
                row->value = row->cells[2];
                row->dim = string_equals((string_address)item->state, (string_address) "not running");
                row->remove = item->where == SETTINGS_AI_EXTERNALS;
                if (item->where == SETTINGS_AI_APPS && item->detail[0])
                        row->kind = UI_ROW_BUTTON, row->words = "Open";
                return;
        }
        if (item->kind == SETTINGS_KEY)
        {
                row->columns = settings_columns_for(SETTINGS_KEYS_LIST);
                row->cells[1] = item->access, row->cells[2] = item->port, row->cells[3] = language_of(item->state), row->cells[4] = item->detail;
                row->value = row->cells[3];
                row->dim = string_equals((string_address)item->state, (string_address) "off") || string_equals((string_address)item->state, (string_address) "blocked");
                return;
        }
        // The keys' add row: its ways a key file imported and a group made (settings_keys_way).
        if (item->kind == SETTINGS_ADD && list == SETTINGS_KEYS_LIST)
                return (void)(row->kind = UI_ROW_ADD, row->label = WORDS(settings_keys_add), row->words = settings_keys_ways(item->where));
        if (item->kind == SETTINGS_ADD && list == SETTINGS_STARTUP_LIST)
                return (void)(row->kind = UI_ROW_ADD, row->words = settings_startup_ways());
        // A list's row of a registry row: drawn as the add row is, its mark the one of taking away.
        if (item->kind == SETTINGS_LIST_ACTION)
                return (void)(row->kind = UI_ROW_ADD, row->icon = UI_ICON_REMOVE + 1);
        // Waterlink's add row: its ways a code shown and a code typed; while a pairing waits it stops it.
        if (item->kind == SETTINGS_ADD && list == 3)
        {
                row->kind = UI_ROW_ADD;
                if (settings_pair_waiting(settings_way_row(1)))
                        row->label = WORDS(settings_link_stop);
                else
                        row->words = settings_link_ways();
                return;
        }
        if (item->kind == SETTINGS_NETWORK)
                row->columns = settings_columns_for(0), row->mark = (item->flags & SETTINGS_ITEM_JOINED) != 0,
                row->note = item->flags & SETTINGS_ITEM_JOINED ? WORDS(settings_joined) : item->flags & SETTINGS_ITEM_SAVED ? WORDS(settings_saved) : null,
                row->value = item->security[0] ? item->security : null, row->bars = item->flags & SETTINGS_ITEM_HEARD ? item->bars : -1,
                row->dim = !(item->flags & SETTINGS_ITEM_HEARD), row->cells[1] = row->note, row->cells[2] = row->value,
                row->remove = (item->flags & SETTINGS_ITEM_SAVED) != 0; // a saved network's button forgets it, asking first (settings_forget_item)
        // A device kept has its remove button (it forgets the device, asking first); the add row after them is the kit's, its one way the
        // field of a name.
        // A Bluetooth device says connected, paired, or (heard by the last scan) Pair, which Enter does; a paired one is marked
        // while connected and removed (forgotten) from its menu or by Delete.
        else if (item->kind == SETTINGS_DEVICE && item->port[0])
                row->columns = settings_columns_for(1), row->mark = (item->flags & SETTINGS_ITEM_JOINED) != 0,
                row->value = row->cells[1] = item->flags & SETTINGS_ITEM_JOINED ? WORDS(installer_wifi_joined)
                                             : item->flags & SETTINGS_ITEM_SAVED ? WORDS(settings_bt_paired) : WORDS(settings_button_pair),
                row->remove = (item->flags & SETTINGS_ITEM_SAVED) != 0;
        else if (item->kind == SETTINGS_DEVICE || item->kind == SETTINGS_ADD)
                row->columns = settings_columns_for(1), row->value = row->cells[1] = item->kind == SETTINGS_DEVICE ? WORDS(settings_kept) : null,
                row->remove = item->kind == SETTINGS_DEVICE, row->kind = item->kind == SETTINGS_ADD ? UI_ROW_ADD : row->kind;
        else if (item->kind == SETTINGS_PORT)
        {
                b32 waiting = string_equals((string_address)item->state, (string_address) "waiting");
                const char address_to sw = item->state[0] ? settings_state_word(item->state) : null;
                row->columns = settings_columns_for(2), row->kind = UI_ROW_TABS, row->words = settings_port_words(), row->at = item->flags & SETTINGS_ITEM_JOINED ? 0 : 1;
                if (item->flags & SETTINGS_ITEM_DISK)
                        language_format(settings_device_note, sizeof(settings_device_note), WORDS(settings_device_usb_drive), item->port),
                        string_copy_bounded((string_address)settings_device_port_cell, (string_address)settings_device_note, sizeof(settings_device_port_cell)),
                        settings_drive_strip(item, row);
                else if (item->flags & SETTINGS_ITEM_USB)
                {
                        language_format(settings_device_port_cell, sizeof(settings_device_port_cell), WORDS(settings_device_usb_port), item->port);
                        if (waiting) language_format(settings_device_note, sizeof(settings_device_note), WORDS(settings_device_usb), item->port, sw);
                        else string_copy_bounded((string_address)settings_device_note, (string_address)settings_device_port_cell, sizeof(settings_device_note));
                }
                else
                        string_copy_bounded((string_address)settings_device_note, (string_address)(waiting ? sw : ""), sizeof(settings_device_note)),
                        string_copy_bounded((string_address)settings_device_port_cell, (string_address)item->port, sizeof(settings_device_port_cell));
                row->note = settings_device_note[0] ? settings_device_note : null, row->cells[1] = settings_device_port_cell[0] ? settings_device_port_cell : null, row->cells[2] = sw;
        }
        else if (item->flags & SETTINGS_ITEM_DRIVE)
        {
                language_format(settings_device_note, sizeof(settings_device_note), item->where == SETTINGS_WHERE_SD ? WORDS(settings_device_sd) : WORDS(settings_device_drive), settings_state_word(item->state));
                row->note = settings_device_note, row->value = item->segment_count ? null : item->size;
                if (settings_device_section(item) == 1)
                        row->columns = settings_columns_for(2), row->cells[1] = settings_device_note,
                        row->cells[2] = item->state[0] ? settings_state_word(item->state) : null, row->cells[3] = row->value;
                settings_drive_strip(item, row);
        }
        else if (item->kind == SETTINGS_LINK)
        {
                // A machine is one row of columns, this machine's first: its dot is its state (online), its address, latency and packets
                // are its next cells (an offline one says its state where its address would be, and is dim), and its grants are checks
                // (this machine's the grants it allows any). Nothing folds under it. Its removal is its menu's and Delete's.
                b32 self = item->where == 0;
                const char address_to st = item->link_state ? language_text(settings_link_states[item->link_state]) : item->state[0] ? item->state : item->detail[0] ? item->detail : null;
                unsigned char granted = self ? settings_link_global_grants : item->grants;
                row->mark = (item->flags & SETTINGS_ITEM_JOINED) != 0, row->mark_ink = ui_role(UI_SUCCESS);
                row->columns = settings_columns_for(3);
                row->cells[1] = item->link_addr[0] ? item->link_addr : self ? (item->detail[0] ? item->detail : null) : st;
                row->cells[2] = item->link_rtt[0] ? item->link_rtt : null;
                row->cells[SETTINGS_LINK_UP_COLUMN] = item->link_up[0] ? item->link_up : null;
                row->cells[SETTINGS_LINK_DOWN_COLUMN] = item->link_down[0] ? item->link_down : null;
                row->cells[SETTINGS_LINK_GROUP_COLUMN] = item->link_group[0] ? item->link_group : null;
                row->value = row->cells[1];
                row->dim = !self && (item->link_state == SETTINGS_LINK_OFFLINE || item->link_state == SETTINGS_LINK_SWITCHED_OFF);
                // Another machine's switch: on unless switched off (this machine's is the Waterlink row's, the listener).
                if (!self)
                {
                        row->cell_check |= 1u << SETTINGS_LINK_ON_COLUMN;
                        if (item->link_state != SETTINGS_LINK_SWITCHED_OFF)
                                row->cell_on |= 1u << SETTINGS_LINK_ON_COLUMN;
                }
                for (int part = 0; part < SETTINGS_LINK_GRANTS; part++)
                {
                        unsigned int cell = 1u << (SETTINGS_LINK_GRANT_COLUMN + part);
                        row->cell_check |= cell;
                        if (!self && !(settings_link_global_grants & 1u << part))
                                row->cell_dim |= cell;
                        else if (granted & 1u << part)
                                row->cell_on |= cell;
                }
                row->remove = !self;
        }
        else if (item->kind == SETTINGS_NOTE)
        {
                if ((list == 0 && settings.item_count[list] > 1) || (list == 2 && settings_device_section(item) == 1)) row->columns = settings_columns_for(list);
                row->dim = true;
        }
        // A saved item whose remove button (or Delete) asked once says so in its row, where its state is: the second press removes it.
        // The ask was said in the status line alone, so a single press on the button looked like nothing.
        if (settings_forget_asked(item))
                row->cells[1] = row->value = WORDS(settings_remove_again), row->note = row->columns ? row->note : null;
}

static fn settings_describe(int id, struct ui_row address_to row)
{
        int offset, dom = settings_domain_of(id, &offset);
        const struct settings_row address_to w = dom == SETTINGS_DOM_ROW ? &settings_rows[offset] : null;
        const struct settings_item address_to item = dom == SETTINGS_DOM_LIST ? settings_item(id) : null;
        unsigned int state = w ? settings.state[offset] : SETTINGS_READ;
        // A switch turned says where it goes until it is read back (settings_switch_word).
        const char address_to shown = w ? (w->kind == SETTINGS_SWITCH ? settings_switch_word(offset) : settings.value[offset]) : "", address_to header;

        if (dom < 0)
                return;
        if (dom == SETTINGS_DOM_SUB) { if (offset < settings_sub_count) settings_sub_describe(offset, row); return; }
        if (dom == SETTINGS_DOM_TRY) return settings_try_describe(id, row);
        if (dom == SETTINGS_DOM_ABOUT) return settings_about_describe(id, row);
        row->section = settings_section_start(id), header = settings_header(id);
        row->header = header && !header[0] ? null : language_of(header), row->label = settings_label_window(id);
        if (w)
                row->about = language_of(w->about), settings_badge(id, row), row->expander = settings_expander(id), row->turn = settings_fold_turn(id);
        if (id == settings_editing())
        {
                const struct settings_generic address_to g = settings_generic_of(id);
                row->kind = UI_ROW_FIELD, row->edit = &settings.edit;
                if (item && settings_item_startup(item))
                        row->label = WORDS(settings_startup_command), row->placeholder = WORDS(settings_startup_hint);
                else if (item && settings_item_in(item, 3) && settings_way_row(2) >= 0)
                        row->label = language_of(settings_rows[settings_way_row(2)].label);
                else if (item && settings_item_in(item, SETTINGS_KEYS_LIST))
                {
                        unsigned char w = item->where == SETTINGS_KEYS_SSH ? 6 : item->where == SETTINGS_KEYS_TRUST ? 8 : 5;
                        if (settings_way_row(w) >= 0)
                                row->label = language_of(settings_rows[settings_way_row(w)].label);
                }
                else if (item)
                        row->label = item->kind == SETTINGS_ADD ? WORDS(settings_device_name) : settings.joining;
                else if (!w)
                {
                        const char address_to hint = g ? settings_large->pool + g->command + g->verb : WORDS(settings_verb_hint);
                        if (g) settings_slice(settings.head, sizeof(settings.head), settings_large->pool + g->command, g->verb);
                        else string_copy_bounded((string_address)settings.head, (string_address) "moonwater", sizeof(settings.head));
                        while (*hint == ' ') hint++;
                        row->label = settings.head, row->placeholder = hint, row->head = true;
                }
                return;
        }
        if (item) return settings_describe_item(id, item, row);
        if (!w) return (void)(row->value = settings_row_asks(id) ? WORDS(settings_asks_first) : null);
        if (w->output != SETTINGS_OUT_NONE) return settings_describe_output(id, row);
        if (w->kind == SETTINGS_ACTION)
                return (void)(row->kind = UI_ROW_BUTTON, row->words = settings_button_words(id),
                              row->dim = state == SETTINGS_UNREAD || state == SETTINGS_ABSENT || (settings_action_busy(id) && !settings_pair_waiting(id)),
                              row->note = w->read[0] ? settings_state_text(id, state, shown) : null);
        row->dim = state == SETTINGS_UNREAD || state == SETTINGS_ABSENT, row->value = settings_state_text(id, state, shown);
        if (state != SETTINGS_READ)
                return;
        switch (w->kind)
        {
        case SETTINGS_SWITCH:
                row->kind = UI_ROW_SWITCH, row->on = string_equals((string_address)shown, (string_address) "on"), row->working = settings_turning_is(id);
                break;
        case SETTINGS_STEP:   row->kind = UI_ROW_STEP; break;
        case SETTINGS_CHOICE:
                if (settings_is_tabs(id) && setting_place(w->choices, (string_address)shown) >= 0)
                        row->kind = UI_ROW_TABS, row->words = settings_tab_words(id), row->at = (int)setting_place(w->choices, (string_address)shown);
                else if (settings_row_is(id, SETTING_ACCENT_PATH))
                {
                        const struct settings_ink address_to ink = settings_ink_find(w, shown, false);
                        row->kind = UI_ROW_SWATCHES, row->words = settings.accents;
                        if (ink) row->at = (int)(ink - settings_accents);
                }
                else
                        row->kind = UI_ROW_CHOICE;
                break;
        case SETTINGS_SLIDER:
        {
                long n = 0;
                setting_typed_number(w, (string_address)shown, &n);
                n = n < w->low ? w->low : n > w->high ? w->high : n;
                row->kind = UI_ROW_SLIDER, row->at = (int)n, row->low = (int)w->low, row->high = (int)w->high;
                row->step = settings_slider_step(w), row->words = setting_percent(w) ? "%" : language_of(w->unit);
                break;
        }
        }
}

#define SETTINGS_COPY_VALUE UI_LIST_MENU_COPY
#define SETTINGS_COPY_BOTH UI_LIST_MENU_COPY_ROW
#define SETTINGS_MENU_REMOVE UI_LIST_MENU_REMOVE
#define SETTINGS_MENU_ACT 0x103
#define SETTINGS_KEY_MENU UI_KEY_MENU
#define SETTINGS_KEY_F10 UI_KEY_F10

static const char address_to settings_copy_text(int id)
{
        int offset, dom = settings_domain_of(id, &offset);
        struct ui_row row;
        if (dom < 0 || (dom != SETTINGS_DOM_ABOUT && !settings_large))
                return null;
        switch (dom)
        {
        case SETTINGS_DOM_ROW:
                if (settings_rows[offset].output == SETTINGS_OUT_NONE)
                        return settings.state[offset] == SETTINGS_READ && settings.value[offset][0] ? settings_number_shown(offset, settings.value[offset]) : null;
                memory_zero(&row, sizeof(row)), settings_describe(id, &row);
                return !row.dim && row.value && row.value[0] ? row.value : null;
        case SETTINGS_DOM_COMMAND: return offset > 0 ? settings_label_shown(id) : null;
        case SETTINGS_DOM_LIST:
        {
                const struct settings_item address_to it = settings_item(id);
                return it && it->kind == SETTINGS_STARTUP ? settings_startup_label(it) : it && it->kind != SETTINGS_ADD && it->label[0] ? it->label : null;
        }
        case SETTINGS_DOM_SUB:
                if (offset >= settings_sub_count) return null;
                if (settings_sub[offset].action == SETTINGS_SUB_COPY) return settings_sub[offset].text[0] ? settings_sub[offset].text : null;
                if (settings_sub[offset].action != SETTINGS_SUB_PARTITION) return null;
                memory_zero(&row, sizeof(row)), settings_describe(id, &row);
                return row.label && row.label[0] ? row.label : null;
        case SETTINGS_DOM_ABOUT:   return settings_about_url(offset);
        default:                   return null;
        }
}

static p32 settings_row_menu_flags(int id)
{
        int offset, dom = settings_domain_of(id, &offset);
        b32 has = dom >= 0 && settings_copy_text(id) != null;
        switch (dom)
        {
        case SETTINGS_DOM_ROW: case SETTINGS_DOM_ABOUT: return UI_LIST_MENU_VALUE_WORDS | UI_LIST_MENU_HAS_COPY_ROW | (has ? UI_LIST_MENU_HAS_COPY : 0);
        case SETTINGS_DOM_COMMAND: return offset > 0 && has ? UI_LIST_MENU_HAS_COPY | UI_LIST_MENU_HAS_COPY_ROW : 0;
        case SETTINGS_DOM_LIST:
        {
                const struct settings_item address_to it = settings_item(id);
                p32 copy = has ? UI_LIST_MENU_HAS_COPY | UI_LIST_MENU_HAS_COPY_ROW : 0;
                if (!it || it->kind == SETTINGS_ADD) return 0;
                if (it->kind == SETTINGS_NOTE) return has ? UI_LIST_MENU_HAS_COPY : 0;
                if (it->kind == SETTINGS_NETWORK) return copy | ((it->flags & SETTINGS_ITEM_SAVED) ? UI_LIST_MENU_CAN_REMOVE : 0);
                return copy | ((it->kind == SETTINGS_DEVICE && (it->flags & SETTINGS_ITEM_SAVED)) || it->kind == SETTINGS_STARTUP || (it->kind == SETTINGS_LINK && it->where == 1) ? UI_LIST_MENU_CAN_REMOVE : 0);
        }
        case SETTINGS_DOM_SUB:
                if (offset >= settings_sub_count) return 0;
                if (settings_sub[offset].action == SETTINGS_SUB_COPY) return (has ? UI_LIST_MENU_HAS_COPY : 0) | (windows_issue_kernel(settings_sub[offset].code) ? UI_LIST_MENU_CAN_REMOVE : 0);
                return settings_sub[offset].action == SETTINGS_SUB_PARTITION && has ? UI_LIST_MENU_HAS_COPY | UI_LIST_MENU_HAS_COPY_ROW : 0;
        default: return 0;
        }
}

static fn settings_row_menu_extra(struct ui_popmenu address_to m, int id)
{
        const struct settings_item address_to it = settings_item(id);
        const char address_to label = !it ? null
            : it->kind == SETTINGS_NETWORK && !(it->flags & (SETTINGS_ITEM_JOINED | SETTINGS_ITEM_CANNOT)) ? WORDS(installer_wifi_join)
            : it->kind == SETTINGS_PORT ? ((it->flags & SETTINGS_ITEM_JOINED) ? WORDS(settings_device_deny) : WORDS(mixer_allow)) : null;
        if (label)
                ui_popmenu_add(m, label, null, 0, SETTINGS_MENU_ACT), ui_popmenu_add(m, null, null, UI_MENU_SEPARATOR, 0);
}

static fn settings_copy_row_text(int id, char address_to into, positive room)
{
        int offset, dom = settings_domain_of(id, &offset);
        const char address_to value = settings_copy_text(id), address_to second = null;
        char summary[SETTINGS_SUB_TEXT] = {0};
        into[0] = 0;
        if (!value)
                return;
        if (dom == SETTINGS_DOM_ROW || dom == SETTINGS_DOM_ABOUT)
                return (void)language_format(into, room, WORDS(settings_copy_line), dom == SETTINGS_DOM_ROW ? settings_label_window(id) : settings_label_shown(id), value);
        if (dom == SETTINGS_DOM_COMMAND && offset > 0)
                second = settings_text(id);
        else if (dom == SETTINGS_DOM_LIST || (dom == SETTINGS_DOM_SUB && offset < settings_sub_count && settings_sub[offset].action == SETTINGS_SUB_PARTITION))
        {
                struct ui_row row;
                positive at = 0;
                memory_zero(&row, sizeof(row)), settings_describe(id, &row);
                if (dom == SETTINGS_DOM_SUB)
                        at = settings_cat_sep(summary, sizeof(summary), settings_cat_sep(summary, sizeof(summary), 0, " ", row.amount), " ", row.share);
                else
                {
                        const struct settings_item address_to it = settings_item(id);
                        if (it && it->kind == SETTINGS_PORT)
                                at = settings_cat_sep(summary, sizeof(summary), settings_cat_sep(summary, sizeof(summary), 0, ", ", row.cells[1]), ", ", row.cells[2]);
                        else
                                at = settings_cat_sep(summary, sizeof(summary), settings_cat_sep(summary, sizeof(summary), 0, ", ", row.note), ", ",
                                                      row.value ? row.value : (it && (it->flags & SETTINGS_ITEM_DRIVE) ? it->size : null));
                }
                (void)at, second = summary;
        }
        if (second && second[0]) language_format(into, room, WORDS(settings_copy_line), value, second);
        else string_copy_bounded((string_address)into, (string_address)value, room);
}

static fn settings_row_copied(int id)
{
        (void)id;
        // The list offers the copy and then tells the app: the row was copied when the offer took, which the serial the menu opened on says.
        settings_offered(settings.own.table && settings.own.table->clip_offer_serial[settings.own.row] != settings_copy_serial);
}
static fn settings_row_before_menu(int before, int row) { settings_copy_serial = settings.own.table ? settings.own.table->clip_offer_serial[settings.own.row] : 0; settings_menu_close(); if (row != before) ui_confirm_drop(&settings.confirm), settings_said_of(before); }

static fn settings_row_menu_act(int id, int item_id)
{
        if (item_id == SETTINGS_MENU_REMOVE)
        {
                int offset, dom = settings_domain_of(id, &offset);
                if (dom == SETTINGS_DOM_LIST)
                {
                        const struct settings_item address_to it = settings_item(id);
                        char code = it && (it->flags & SETTINGS_ITEM_SAVED) ? settings_forget_code(it->kind) : 0;
                        if (it && it->kind == SETTINGS_STARTUP && settings_item_startup(it))
                                settings_startup_apply(SETTINGS_STARTUP_REMOVE, (int)(it - settings.item[SETTINGS_STARTUP_LIST]), 0);
                        else if (code && it->kind == SETTINGS_DEVICE && it->port[0])
                                settings_act('g', it->port, null);
                        else if (code) settings_act(code, it->label, null);
                }
                else if (dom == SETTINGS_DOM_SUB && offset < settings_sub_count)
                        settings_dismiss_notice(settings_sub[offset].code);
        }
        else if (item_id == SETTINGS_MENU_ACT)
        {
                const struct settings_item address_to it = settings_item(id);
                if (it && it->kind == SETTINGS_NETWORK) settings_item_activate(id, it);
                else if (it && it->kind == SETTINGS_PORT) settings_port_set(it, !(it->flags & SETTINGS_ITEM_JOINED));
        }
}

static const struct ui_list_menu settings_list_menu = {
    .flags = settings_row_menu_flags, .copy = settings_copy_text, .copy_row = settings_copy_row_text,
    .extra = settings_row_menu_extra, .act = settings_row_menu_act, .copied = settings_row_copied, .before_open = settings_row_before_menu,
};

static fn settings_field_menu(void)
{
        struct ui_text address_to t = &settings.edit;
        struct ui_popmenu address_to m = &settings.popup.menu;
        int row = settings_editing();
        if (!t->own)
                return;
        m->count = 0, m->typed_length = 0, ui_text_menu_items(m, t, false), settings.popup.list = null, settings.popup.list_row = -1;
        if (row >= 0 && row < SETTINGS_ANY)
                ui_list_menu_attach(&settings.popup, &settings.list, row);
        settings.popup.field = t;
        if (!ui_popmenu_open(&settings.popup, t->own, &settings.ui, t->menu_x, t->menu_y, 0, 0, WINDOW_POPUP_POINT, ui_kit_touch))
                settings.popup.list = null, settings.popup.list_row = -1;
}

/*
        The mix router, at the foot of the Sound page: the sound server's graph (src/audio/graph.c) as nodes wired on the kit's graph (the
        display map's). Every node the server has is one: each program with a sound, each microphone, Main and the person's combiners, each
        output and the loopback microphone, and each device of another machine over Waterlink, which says the machine and that it comes over
        Waterlink (or that it is not allowed there, and the line that allows it) and is ringed in the information accent. Any out is wired to
        any in by the hand or the keys (ui.c's ui_graph_wire_key: arrows, Enter, Tab, M, Delete, Page Up and Down, F2), each wire's knob its
        level (the master volume on Main's wire to the output that plays), a tap on it (or M) its mute, the level kept and the wire drawn
        faded while it is muted; a wire that would close a loop of combiners is not drawn. Add
        combiner makes one, offered to programs as a microphone too; a second press on a combiner's name (or Rename, or F2) names it in place,
        and Remove lets it go with its wires; a second press on an output makes it the one that plays. The server's page (src/audio/state.c,
        version 5) is read four times a second while the page is up; what the router does goes to the server's file of the wiring
        (control.c's ctl_graph_*), and the master volume over its socket. Where the person put a node is kept for the session by what it is.
*/
#define SETTINGS_ROUTER_WHOLE 65536ul // a volume of 100%, PulseAudio's
#define SETTINGS_ROUTER_POLL_NS 250000000ll
#define SETTINGS_ROUTER_AGAIN_NS 400000000ll // a second press on an output this soon makes it the one that plays
#define SETTINGS_ROUTER_HOLD_NS 1500000000ll  // what the hand did is shown this long while the page catches up
#define SETTINGS_ROUTER_WRITE_NS 100000000ll  // a knob turned is written at most this often, and when it is let go
#define SETTINGS_ROUTER_REMAP_NS 2000000000ll // a page that has not moved for this long is a server that went: its new page is looked for
#define SETTINGS_ROUTER_PANEL 220
#define SETTINGS_ROUTER_TALL 420
#define SETTINGS_ROUTER_SOCKET "/run/moonwater/pulse/native"
#define SETTINGS_ROUTER_HOLDS 8

static struct settings_router
{
        struct ui_graph graph;
        // A kit node and a page row for each of the server's nodes, a kit edge for each of its wires: as many as there are (grown).
        struct ui_graph_node address_to node;
        struct ui_graph_edge address_to edge;
        struct audio_state_node address_to rows;
        struct audio_state_edge address_to wires;
        unsigned long address_to id;          // what a node is (its kind and name), for where it was put and what the hand did
        unsigned long address_to listed;      // the ids the list before had: a node new to them frames the nodes again (settings_graph_fresh)
        char (address_to lines)[2][128];      // a node's two lines under its label
        long node_room, edge_room, row_room, wire_room, id_room, lines_room, listed_room, listed_count;
        unsigned int address_to ends;         // the check of a loop's: the combiners' wires (from, to a pair) and a mark a node
        unsigned char address_to marks;
        long ends_room, marks_room;
        struct { unsigned long id; int x, y; } address_to place;
        long places, place_room;
        int pressed;
        b64 pressed_at;
        // What the hand did that the page does not say yet (the server reads the file at once, and writes its page after): a wire drawn
        // (1) or taken off (0), its knob at level (-1 the page's), between two nodes by what they are, until a moment has passed.
        struct settings_route_hold { unsigned long from, to; int level; signed char wired, muted; b64 until; } hold[SETTINGS_ROUTER_HOLDS];
        // A knob turned and not yet written (a drag is many turns: the file is written at most every SETTINGS_ROUTER_WRITE_NS).
        char pending_from[AUDIO_GRAPH_KEY], pending_to[AUDIO_GRAPH_KEY];
        int pending_level, pending_mute, pending_default;
        b64 written_at, seen_at;
        struct audio_state copy;
        const volatile struct audio_state address_to page;
        long mapped;
        b32 have, connected, keys;
        b64 polled;
        struct ctl ctl;
        struct ui_rect panel;
        struct ui_control fit, add, rename, remove;
} address_to settings_route;

static b32 settings_router_on(void)
{
        // The Sound group's row, looked up once: the registry is the program's, and this is asked at every tick, event and paint.
        static int row = -2;
        if (row == -2)
                row = settings_row_of(SETTING_AUDIO_VOLUME_PATH);
        return row >= 0 && !settings.page.card && !settings_filter_length() && settings_group_of(row) == settings.page.chosen;
}

static b32 settings_router_ready(void)
{
        if (!settings_route && (settings_route = (struct settings_router address_to)settings_alloc_pages(sizeof(struct settings_router))))
        {
                ui_graph_start(&settings_route->graph);
                settings_route->pressed = -1;
        }
        return settings_route != null;
}

// A table of the router's made room for want rows of size bytes (doubling, in pages), what it held kept: false when there was no memory.
static b32 settings_router_fit(void address_to address_to table, long address_to room, long want, long size)
{
        long next = *room ? *room : 16;
        void address_to made;
        if (want <= *room)
                return true;
        while (next < want)
                next *= 2;
        if (!(made = settings_alloc_pages((positive)(next * size))))
                return false;
        if (*table)
        {
                memory_copy(made, *table, (positive)(*room * size));
                compositor_call(syscall(munmap), (positive)*table, (positive)(((positive)(*room * size) + 4095) & ~(positive)4095), 0, 0, 0, 0);
        }
        *table = made, *room = next;
        return true;
}


// A page row's key, as the graph's file names it (graph.c's audio_node_key).
static fn settings_router_key(long k, char address_to key, positive room)
{
        audio_node_key(key, (long)room, (int)settings_route->rows[k].kind, settings_route->rows[k].name);
}

static unsigned long settings_router_id_of(unsigned int kind, const char address_to name)
{
        return (unsigned long)kind << 56 ^ hash_fnv1a(2166136261u, name, string_length((string_address)name));
}

// The words of a node: its label, and its lines (the machine it is of and that it comes over Waterlink, or that it is not allowed there
// and the line that allows it; what an output does; that a combiner is a microphone too).
static fn settings_router_words(long k)
{
        struct settings_router address_to r = settings_route;
        const struct audio_state_node address_to row = &r->rows[k];
        struct ui_graph_node address_to node = &r->node[k];
        unsigned int f = row->flags;
        b32 is_main = row->kind == AUDIO_NODE_COMBINER && string_equals((string_address)row->name, (string_address)AUDIO_GRAPH_MAIN);
        node->label = is_main ? WORDS(settings_router_main)
                      : row->kind == AUDIO_NODE_LOOPBACK ? WORDS(mixer_loopback)
                      : row->description[0] ? row->description : row->name;
        node->line[0] = node->line[1] = null;
        r->lines[k][0][0] = r->lines[k][1][0] = 0;
        if (row->kind == AUDIO_NODE_REMOTE_SOURCE || row->kind == AUDIO_NODE_REMOTE_OUTPUT)
        {
                language_format(r->lines[k][0], sizeof(r->lines[k][0]), f & AUDIO_NODE_DENIED ? WORDS(settings_router_denied) : WORDS(settings_router_remote), row->machine);
                node->line[0] = r->lines[k][0];
                if ((f & AUDIO_NODE_DENIED) && row->allow[0])
                        string_copy_bounded((string_address)r->lines[k][1], (string_address)row->allow, sizeof(r->lines[k][1])), node->line[1] = r->lines[k][1];
                else if (f & AUDIO_NODE_AWAY)
                        node->line[1] = WORDS(settings_router_away);
                return;
        }
        if (row->kind == AUDIO_NODE_OUTPUT)
                node->line[0] = (f & AUDIO_NODE_CLOCK) && (f & AUDIO_NODE_PLAYING) ? WORDS(mixer_state_playing) : f & AUDIO_NODE_PLAYING ? WORDS(mixer_state_mirrored)
                                : f & AUDIO_NODE_UNPLUGGED ? WORDS(mixer_unplugged) : null;
        else if (row->kind == AUDIO_NODE_CAPTURE)
                node->line[0] = WORDS(settings_router_microphone);
        else if (row->kind == AUDIO_NODE_COMBINER && !is_main)
                node->line[0] = WORDS(settings_router_combiner);
}

// The graph from the page's rows: a kit node for each (put where the person left it, else in the column of its side: sources, combiners,
// sinks), a kit edge for each wire (its knob the wire's level), and what the hand did that the page does not say yet over it.
static fn settings_router_list(void)
{
        struct settings_router address_to r = settings_route;
        struct ui_graph address_to g = &r->graph;
        long nodes = r->copy.graph_nodes, edges = r->copy.graph_edges, column[3] = {0, 0, 0};
        b32 fresh = false;
        if (!settings_router_fit((void address_to address_to)&r->node, &r->node_room, nodes + 1, sizeof(r->node[0])) ||
            !settings_router_fit((void address_to address_to)&r->id, &r->id_room, nodes + 1, sizeof(r->id[0])) ||
            !settings_router_fit((void address_to address_to)&r->listed, &r->listed_room, nodes + 1, sizeof(r->listed[0])) ||
            !settings_router_fit((void address_to address_to)&r->lines, &r->lines_room, nodes + 1, sizeof(r->lines[0])) ||
            !settings_router_fit((void address_to address_to)&r->edge, &r->edge_room, edges + SETTINGS_ROUTER_HOLDS + 1, sizeof(r->edge[0])))
                return;
        g->nodes = g->edges = 0;
        for (long k = 0; k < nodes; k++)
        {
                const struct audio_state_node address_to row = &r->rows[k];
                struct ui_graph_node address_to node = &r->node[k];
                int side = audio_node_ins((int)row->kind) && audio_node_outs((int)row->kind) ? 1 : audio_node_outs((int)row->kind) ? 0 : 2;
                b32 placed = false;
                memory_zero(node, sizeof(*node));
                r->id[k] = settings_router_id_of(row->kind == AUDIO_NODE_REMOTE_OUTPUT ? AUDIO_NODE_REMOTE_SOURCE : row->kind, row->name);
                node->ins = audio_node_ins((int)row->kind) ? 1 : 0, node->outs = audio_node_outs((int)row->kind) ? 1 : 0;
                node->w = side == 1 ? 160 : 200, node->h = 56;
                node->flags = (row->flags & AUDIO_NODE_CLOCK ? UI_GRAPH_MARKED : 0) |
                              (row->kind == AUDIO_NODE_REMOTE_SOURCE || row->kind == AUDIO_NODE_REMOTE_OUTPUT ? UI_GRAPH_FAR : 0) |
                              (row->flags & (AUDIO_NODE_DENIED | AUDIO_NODE_AWAY) ? UI_GRAPH_DIM : 0) |
                              (row->kind == AUDIO_NODE_COMBINER && !string_equals((string_address)row->name, (string_address)AUDIO_GRAPH_MAIN) ? UI_GRAPH_NAMABLE : 0);
                settings_router_words(k);
                for (long at = 0; at < r->places && !placed; at++)
                        if (r->place[at].id == r->id[k])
                                node->x = r->place[at].x, node->y = r->place[at].y, placed = true;
                if (!placed)
                        node->x = side * 300, node->y = (int)column[side] * 80;
                // Only a node new to the graph, in a column of its own, frames the nodes again: every node the person never moved was
                // fresh at every page the server wrote, and the camera was taken back from the hand at each (settings_graph_fresh).
                fresh = fresh || settings_graph_fresh(r->listed, r->listed_count, r->id[k], placed);
                column[side]++;
        }
        memory_copy(r->listed, r->id, (positive)nodes * sizeof(r->id[0])), r->listed_count = nodes;
        g->nodes = (int)nodes;
        // Main sits in the middle of its column's height where nobody moved it.
        for (long k = 0; k < nodes; k++)
                if (r->rows[k].kind == AUDIO_NODE_COMBINER && string_equals((string_address)r->rows[k].name, (string_address)AUDIO_GRAPH_MAIN) && r->node[k].y == 0 &&
                    r->node[k].x == 300 && column[1] == 1)
                        r->node[k].y = (int)((column[0] > column[2] ? column[0] : column[2]) - 1) * 40;
        for (long e = 0; e < edges; e++)
        {
                const struct audio_state_edge address_to wire = &r->wires[e];
                r->edge[g->edges++] = (struct ui_graph_edge){(unsigned short)wire->from, (unsigned short)wire->to, 0, 0, 1, 1, (unsigned char)!(wire->flags & AUDIO_EDGE_LIVE),
                                                             (unsigned short)wire->level, (unsigned char)((wire->flags & AUDIO_EDGE_MUTED) != 0)};
        }
        // What the hand did and the page does not say yet, shown as the hand left it.
        for (int h = 0; h < SETTINGS_ROUTER_HOLDS; h++)
        {
                struct settings_route_hold address_to hold = &r->hold[h];
                int from = -1, to = -1, e;
                if (!hold->until || (b64)ui_kit.now >= hold->until)
                {
                        hold->until = 0;
                        continue;
                }
                for (int k = 0; k < g->nodes; k++)
                        from = r->id[k] == hold->from ? k : from, to = r->id[k] == hold->to ? k : to;
                if (from < 0 || to < 0)
                        continue;
                for (e = 0; e < g->edges && !(r->edge[e].from == from && r->edge[e].to == to); e++)
                        ;
                if (!hold->wired && e < g->edges)
                        r->edge[e] = r->edge[--g->edges];
                else if (hold->wired && e == g->edges)
                        r->edge[g->edges++] = (struct ui_graph_edge){(unsigned short)from, (unsigned short)to, 0, 0, 1, 1, 0, (unsigned short)(hold->level >= 0 ? hold->level : 100),
                                                                     (unsigned char)(hold->muted > 0)};
                else if (hold->wired)
                {
                        if (hold->level >= 0)
                                r->edge[e].level = (unsigned short)hold->level;
                        if (hold->muted >= 0)
                                r->edge[e].muted = (unsigned char)hold->muted;
                }
        }
        g->node = r->node, g->edge = r->edge;
        if (g->chosen >= g->nodes)
                g->chosen = -1;
        if (g->edge_chosen >= g->edges)
                g->edge_chosen = -1;
        if (fresh)
                g->homed = 0;
}

static b32 settings_router_holding(void)
{
        for (int h = 0; h < SETTINGS_ROUTER_HOLDS; h++)
                if (settings_route->hold[h].until)
                        return true;
        return false;
}

// What the hand did between two nodes, held over the page until it says so (or a moment has passed): the same pair's hold is replaced.
static fn settings_router_hold(int from, int to, int wired, int level, int muted)
{
        struct settings_router address_to r = settings_route;
        int at = 0, oldest = 0;
        for (int h = 0; h < SETTINGS_ROUTER_HOLDS; h++)
        {
                if (r->hold[h].until && r->hold[h].from == r->id[from] && r->hold[h].to == r->id[to])
                {
                        at = h, oldest = -1;
                        break;
                }
                oldest = !r->hold[h].until || r->hold[h].until < r->hold[oldest].until ? h : oldest;
        }
        at = oldest >= 0 ? oldest : at;
        r->hold[at] = (struct settings_route_hold){r->id[from], r->id[to], level, (signed char)wired, (signed char)muted, (b64)ui_kit.now + SETTINGS_ROUTER_HOLD_NS};
}

// The page read again (mapped read-only as the mixer maps it, as much of it as it says it is): true when what the router shows changed.
static b32 settings_router_poll(b32 now)
{
        struct settings_router address_to r = settings_route;
        unsigned int before = r->copy.seq, gen = r->copy.graph_gen;
        long want_nodes = 0, want_edges = 0;
        b32 had = r->have;
        if (!now && (b64)ui_kit.now - r->polled < SETTINGS_ROUTER_POLL_NS)
                return false;
        // Nothing is listed again while the hand holds a node, a wire or a knob, or types a name: the edges it names keep their places.
        if (r->graph.turning >= 0 || r->graph.drag_from >= 0 || r->graph.held >= 0 || r->graph.naming)
                return false;
        r->polled = (b64)ui_kit.now;
        // A page that stopped moving (it is written twice a second at the least) is an old server's: it is let go, and the new one's mapped.
        if (r->page && (b64)ui_kit.now - r->seen_at > SETTINGS_ROUTER_REMAP_NS)
        {
                compositor_call(syscall(munmap), (positive)r->page, (positive)r->mapped, 0, 0, 0, 0);
                r->page = null, r->seen_at = (b64)ui_kit.now;
        }
        for (int tries = 0; tries < 3; tries++)
        {
                if (!r->page)
                {
                        long fd = compositor_call(syscall(openat), (positive)AT_FDCWD, (positive)AUDIO_STATE_PATH, FILE_READ | O_NOFOLLOW | O_CLOEXEC, 0, 0, 0), got = -1, size = 0;
                        if (fd >= 0)
                        {
                                size = compositor_call(syscall(lseek), (positive)fd, 0, 2, 0, 0, 0);
                                if (size >= (long)sizeof(struct audio_state))
                                        got = compositor_call(syscall(mmap), 0, (positive)((size + 4095) & ~4095l), 1, 1, (positive)fd, 0);
                                compositor_call(syscall(close), (positive)fd, 0, 0, 0, 0, 0);
                        }
                        r->page = got < 0 && got > -4096 ? null : (const volatile struct audio_state address_to)got;
                        r->mapped = r->page ? (size + 4095) & ~4095l : 0;
                }
                r->have = r->page && audio_state_graph_read(r->page, (unsigned long)r->mapped, &r->copy, r->rows, r->row_room, r->wires, r->wire_room, &want_nodes, &want_edges);
                // The graph outgrew the map or the rows: the page mapped again at its size, the rows grown, and read again.
                if (r->page && (long)r->copy.total > r->mapped)
                {
                        compositor_call(syscall(munmap), (positive)r->page, (positive)r->mapped, 0, 0, 0, 0);
                        r->page = null;
                        continue;
                }
                if (want_nodes > r->row_room || want_edges > r->wire_room)
                {
                        if (!settings_router_fit((void address_to address_to)&r->rows, &r->row_room, want_nodes + 1, sizeof(r->rows[0])) ||
                            !settings_router_fit((void address_to address_to)&r->wires, &r->wire_room, want_edges + 1, sizeof(r->wires[0])))
                                break;
                        continue;
                }
                break;
        }
        if (r->have && (r->copy.seq != before || !had))
                r->seen_at = (b64)ui_kit.now;
        if (r->have == had && (!r->have || (r->copy.seq == before && r->copy.graph_gen == gen)) && r->graph.nodes && !settings_router_holding())
                return false;
        if (r->have)
                settings_router_list();
        else
                r->graph.nodes = r->graph.edges = 0;
        return true;
}

static fn settings_router_damage(void)
{
        if (settings_route)
                ui_page_damage(&settings.page, settings_route->panel.y, settings_route->panel.y + settings_route->panel.h);
}

static fn settings_router_flush(void);
static long settings_router_tick(long timeout)
{
        if (!settings_router_on() || !settings_router_ready())
                return timeout;
        if (settings_route->pending_from[0] && (b64)ui_kit.now - settings_route->written_at >= SETTINGS_ROUTER_WRITE_NS)
                settings_router_flush();
        if (settings_router_poll(false))
                settings_router_damage();
        return ui_deadline_wait(timeout, (b64)ui_kit.now, settings_route->polled + SETTINGS_ROUTER_POLL_NS);
}

static fn settings_router_frame(void)
{
        struct ui_graph address_to g = &settings_route->graph;
        g->x = settings_route->panel.x, g->y = settings_route->panel.y, g->w = settings_route->panel.w, g->h = settings_route->panel.h;
        g->top = ui_px(&settings.ui, SETTINGS_MAP_STRIP + UI_GAP2);
        g->rules = UI_GRAPH_SIDES | UI_GRAPH_GRID | UI_GRAPH_APART | UI_GRAPH_WIRING, g->grid = 20, g->least = UI_GRAPH_ONE / 4, g->most = UI_GRAPH_ONE * 2;
        g->knob_most = 200;
        g->keys = settings_route->keys || g->naming;
}

// The person's combiner chosen (not Main), or -1.
static long settings_router_combiner(void)
{
        int k = settings_route->graph.chosen;
        return k >= 0 && k < settings_route->graph.nodes && (settings_route->node[k].flags & UI_GRAPH_NAMABLE) ? k : -1;
}

static fn settings_router_below(void)
{
        int tall = settings.ui.scale > 0 ? settings.height * 100 / settings.ui.scale * 2 / 5 : 0;
        struct settings_router address_to r;
        if (!settings_router_on() || !settings_router_ready())
                return;
        r = settings_route;
        tall = tall < SETTINGS_ROUTER_PANEL ? SETTINGS_ROUTER_PANEL : tall > SETTINGS_ROUTER_TALL ? SETTINGS_ROUTER_TALL : tall;
        r->fit.kind = UI_BUTTON, r->fit.variant = UI_BUTTON_DEFAULT, r->fit.label = (string_address)WORDS(settings_map_fit);
        r->add.kind = UI_BUTTON, r->add.variant = UI_BUTTON_DEFAULT, r->add.label = (string_address)WORDS(settings_router_add);
        r->rename.kind = UI_BUTTON, r->rename.variant = UI_BUTTON_DEFAULT, r->rename.label = (string_address)WORDS(settings_router_rename);
        r->remove.kind = UI_BUTTON, r->remove.variant = UI_BUTTON_DEFAULT, r->remove.label = (string_address)WORDS(settings_router_remove);
        ui_text(WORDS(settings_router), .class = "title");
        ui_col(.host = &r->panel, .class = "map", .h = tall)
                ui_row(.class = "foot", .h = SETTINGS_MAP_STRIP)
                {
                        ui_control(&r->fit, .w = SETTINGS_MAP_BUTTON_W, .h = SETTINGS_MAP_BUTTON_H, .shrink = 1);
                        if (r->have)
                                ui_control(&r->add, .w = SETTINGS_MAP_BUTTON_W, .h = SETTINGS_MAP_BUTTON_H, .shrink = 1);
                        if (r->have && settings_router_combiner() >= 0)
                        {
                                ui_control(&r->rename, .w = SETTINGS_MAP_BUTTON_W, .h = SETTINGS_MAP_BUTTON_H, .shrink = 1);
                                ui_control(&r->remove, .w = SETTINGS_MAP_BUTTON_W, .h = SETTINGS_MAP_BUTTON_H, .shrink = 1);
                        }
                }
        ui_text(!r->have ? WORDS(mixer_off) : r->keys ? WORDS(settings_router_keys) : WORDS(settings_router_hint), .class = "caption");
}

static fn settings_router_paint(struct ui address_to ui)
{
        if (!settings_router_on() || !settings_router_ready())
                return;
        settings_router_poll(false), settings_router_frame();
        if (settings_route->have)
                ui_graph_draw(ui, &settings_route->graph);
}

/* What the router does: the graph's file (control.c's ctl_graph_*), and the master volume through the server's socket. */

static b32 settings_router_connect(void)
{
        struct settings_router address_to r = settings_route;
        if (!r->connected)
                r->connected = ctl_connect(&r->ctl, SETTINGS_ROUTER_SOCKET) == 0;
        return r->connected;
}

static fn settings_router_answer(long answer)
{
        if (answer == CTL_FAILED)
                ctl_disconnect(&settings_route->ctl), settings_route->connected = false;
}

// A wire's two ends as the file names them: Main's wire to the output that plays is to output:default, whichever output that is, and the
// server's wire of the default microphone to a machine that hears it is from capture:default (the route's line, graph.c, names it so).
static fn settings_router_ends(int e, char address_to from, char address_to to)
{
        const struct ui_graph_edge address_to edge = &settings_route->edge[e];
        unsigned int flags = e < (int)settings_route->copy.graph_edges ? settings_route->wires[e].flags : 0;
        settings_router_key(edge->from, from, AUDIO_GRAPH_KEY);
        settings_router_key(edge->to, to, AUDIO_GRAPH_KEY);
        if (flags & AUDIO_EDGE_PLAYING)
                string_copy_bounded((string_address)to, (string_address)AUDIO_GRAPH_DEFAULT_OUTPUT, AUDIO_GRAPH_KEY);
        if ((flags & AUDIO_EDGE_FAR) && settings_route->rows[edge->from].kind == AUDIO_NODE_CAPTURE)
                string_copy_bounded((string_address)from, (string_address)AUDIO_GRAPH_DEFAULT_CAPTURE, AUDIO_GRAPH_KEY);
}

// The page's wire an edge is, while the list is the page's (a held edge is none): its flags, else 0.
static unsigned int settings_router_flags(int e)
{
        const struct settings_router address_to r = settings_route;
        return e >= 0 && e < (int)r->copy.graph_edges && r->wires[e].from == r->edge[e].from && r->wires[e].to == r->edge[e].to ? r->wires[e].flags : 0;
}

static fn settings_router_flush(void)
{
        struct settings_router address_to r = settings_route;
        if (!r->pending_from[0])
                return;
        ctl_graph_wire(r->pending_from, r->pending_to, r->pending_level, r->pending_mute, r->pending_default);
        r->pending_from[0] = 0, r->written_at = (b64)ui_kit.now;
}

// A wire's knob turned: the master volume on Main's wire to the output that plays, the wire's own level in the file on any other.
static fn settings_router_turned(int e, int level)
{
        struct settings_router address_to r = settings_route;
        unsigned int flags = settings_router_flags(e);
        char from[AUDIO_GRAPH_KEY], to[AUDIO_GRAPH_KEY];
        r->edge[e].level = (unsigned short)level;
        if (flags & AUDIO_EDGE_PLAYING)
        {
                if (settings_router_connect())
                        settings_router_answer(ctl_set_sink_volume(&r->ctl, r->copy.name, (unsigned long)level * SETTINGS_ROUTER_WHOLE / 100));
                return;
        }
        settings_router_ends(e, from, to);
        // A drag is many turns: the file is written now and then, and at the knob's release (settings_router_flush).
        if (r->pending_from[0] && !(string_equals((string_address)r->pending_from, (string_address)from) && string_equals((string_address)r->pending_to, (string_address)to)))
                settings_router_flush();
        string_copy_bounded((string_address)r->pending_from, (string_address)from, sizeof(r->pending_from));
        string_copy_bounded((string_address)r->pending_to, (string_address)to, sizeof(r->pending_to));
        r->pending_level = level, r->pending_mute = r->edge[e].muted != 0, r->pending_default = (flags & AUDIO_EDGE_DEFAULT) != 0;
        if ((b64)ui_kit.now - r->written_at >= SETTINGS_ROUTER_WRITE_NS)
                settings_router_flush();
}

// A wire muted or unmuted at its level, kept in the file (Main's wire to the output that plays at a whole: its knob is the master volume).
static fn settings_router_muted(int e, int mute)
{
        unsigned int flags = settings_router_flags(e);
        char from[AUDIO_GRAPH_KEY], to[AUDIO_GRAPH_KEY];
        if (settings_route->pending_from[0])
                settings_router_flush();
        settings_router_ends(e, from, to);
        ctl_graph_wire(from, to, flags & AUDIO_EDGE_PLAYING ? 100 : settings_route->edge[e].level, mute, (flags & AUDIO_EDGE_DEFAULT) != 0);
}

// A wire taken off: a wire of the server's own is cut in the file, the person's own goes from it.
static fn settings_router_unwired(int e)
{
        char from[AUDIO_GRAPH_KEY], to[AUDIO_GRAPH_KEY];
        settings_router_ends(e, from, to);
        ctl_graph_unwire(from, to, (settings_router_flags(e) & AUDIO_EDGE_DEFAULT) != 0);
}

// Whether a wire from one node to another would close a loop of combiners: to reaches from already (graph.c's audio_graph_reaches).
static b32 settings_router_loops(int from, int to)
{
        struct settings_router address_to r = settings_route;
        long count = 0, edges = r->graph.edges;
        if (r->rows[from].kind != AUDIO_NODE_COMBINER || r->rows[to].kind != AUDIO_NODE_COMBINER)
                return false;
        // The combiners' wires among themselves (the only ones a loop can run along); with no room for the check the server's refusal is the one.
        if (!settings_router_fit((void address_to address_to)&r->ends, &r->ends_room, 2 * edges + 2, sizeof(r->ends[0])) ||
            !settings_router_fit((void address_to address_to)&r->marks, &r->marks_room, r->graph.nodes + 1, 1))
                return false;
        for (long e = 0; e < edges; e++)
                if (r->rows[r->edge[e].from].kind == AUDIO_NODE_COMBINER && r->rows[r->edge[e].to].kind == AUDIO_NODE_COMBINER)
                        r->ends[count] = r->edge[e].from, r->ends[edges + count++] = r->edge[e].to;
        return audio_graph_reaches(r->ends, r->ends + edges, count, r->marks, r->graph.nodes, (unsigned int)to, (unsigned int)from);
}

// A wire drawn from one node's out to another's in, at a whole (what the hand gets back is a wire of its own in the file).
static b32 settings_router_wired(int from, int to)
{
        char a[AUDIO_GRAPH_KEY], b[AUDIO_GRAPH_KEY];
        if (from < 0 || to < 0 || from >= settings_route->graph.nodes || to >= settings_route->graph.nodes || settings_router_loops(from, to))
                return false;
        settings_router_key(from, a, sizeof(a));
        settings_router_key(to, b, sizeof(b));
        ctl_graph_wire(a, b, 100, 0, 0);
        return true;
}

// A combiner of the person's made, named the first "Combiner N" no node has.
static fn settings_router_make(void)
{
        char name[AUDIO_GRAPH_KEY];
        for (long n = 1; n < 1000; n++)
        {
                b32 taken = false;
                language_format(name, sizeof(name), WORDS(settings_router_new), n);
                for (long k = 0; k < (long)settings_route->copy.graph_nodes && !taken; k++)
                        taken = settings_route->rows[k].kind == AUDIO_NODE_COMBINER && string_equals((string_address)settings_route->rows[k].name, (string_address)name);
                if (!taken)
                {
                        ctl_graph_combiner(CTL_GRAPH_MAKE, name, null);
                        settings_route->polled = 0;
                        return;
                }
        }
}

// What an event did to the graph (the hand's or the keys'), done: a knob, a wire taken off and drawn, a name given, a node let go.
static fn settings_router_did(unsigned int did)
{
        struct settings_router address_to r = settings_route;
        struct ui_graph address_to g = &r->graph;
        if (did & UI_GRAPH_TURNED)
        {
                settings_router_hold(r->edge[g->turned].from, r->edge[g->turned].to, 1, g->turned_level, r->edge[g->turned].muted);
                settings_router_turned(g->turned, g->turned_level);
        }
        if (did & UI_GRAPH_UNWIRED)
        {
                settings_router_hold(r->edge[g->unwired].from, r->edge[g->unwired].to, 0, -1, -1);
                settings_router_unwired(g->unwired);
        }
        if ((did & UI_GRAPH_WIRED) && settings_router_wired(g->wired_from, g->wired_to))
                settings_router_hold(g->wired_from, g->wired_to, 1, 100, 0);
        if ((did & UI_GRAPH_MUTED) && g->muted_edge >= 0 && g->muted_edge < g->edges)
        {
                int e = g->muted_edge, mute = !r->edge[e].muted;
                settings_router_hold(r->edge[e].from, r->edge[e].to, 1, -1, mute);
                settings_router_muted(e, mute);
                r->edge[e].muted = (unsigned char)mute;
        }
        if (g->turning < 0 && r->pending_from[0])
                settings_router_flush();
        if ((did & UI_GRAPH_NAMED) && settings_router_combiner() >= 0)
        {
                long k = settings_router_combiner();
                unsigned long named = settings_router_id_of(AUDIO_NODE_COMBINER, g->naming_text);
                // A combiner renamed is the node it was: its place and its id in the list before go with its name, so the camera stays.
                if (ctl_graph_combiner(CTL_GRAPH_RENAME, r->rows[k].name, g->naming_text) == 0)
                {
                        for (long at = 0; at < r->places; at++)
                                if (r->place[at].id == r->id[k])
                                        r->place[at].id = named;
                        for (long at = 0; at < r->listed_count; at++)
                                if (r->listed[at] == r->id[k])
                                        r->listed[at] = named;
                }
                r->polled = 0;
        }
        if ((did & UI_GRAPH_DROP) && g->dropped >= 0 && g->dropped < g->nodes)
        {
                int k = g->dropped;
                long at = 0;
                r->node[k].x = g->at_x, r->node[k].y = g->at_y;
                while (at < r->places && r->place[at].id != r->id[k])
                        at++;
                if (at < r->places || settings_router_fit((void address_to address_to)&r->place, &r->place_room, r->places + 1, sizeof(r->place[0])))
                        r->place[at].id = r->id[k], r->place[at].x = g->at_x, r->place[at].y = g->at_y, r->places += at == r->places;
        }
        // A wire's change is listed at once over the page (its hold); a turned knob moved its edge itself.
        if (did & (UI_GRAPH_WIRED | UI_GRAPH_UNWIRED | UI_GRAPH_MUTED))
                r->polled = 0;
        if (did & (UI_GRAPH_DRAW | UI_GRAPH_CHOSE | UI_GRAPH_NAMED))
                settings_router_damage();
        if (did & UI_GRAPH_CHOSE)
                ui_page_redraw(&settings.page); // the buttons of a combiner come and go with it
}

static b32 settings_router_event(const struct window_event address_to event)
{
        struct settings_router address_to r;
        struct ui_graph address_to g;
        int x = ui_kit.pointer_x, y = ui_kit.pointer_y;
        unsigned int did;
        b32 had;
        if (!settings_router_ready())
                return false;
        r = settings_route, g = &r->graph, had = g->held >= 0 || g->panning || g->drag_from >= 0 || g->turning >= 0;
        settings_router_poll(false), settings_router_frame();
        if (!r->have)
                return false;
        if (event->type == WINDOW_EVENT_BUTTON && (event->flags & WINDOW_KEY_DOWN) && event->a == UI_POINTER_LEFT)
        {
                long combiner = settings_router_combiner();
                if (ui_control_hit(&settings.ui, &r->fit, x, y) >= 0)
                        return ui_graph_home(&settings.ui, g), settings_router_damage(), true;
                if (ui_control_hit(&settings.ui, &r->add, x, y) >= 0)
                        return settings_router_make(), true;
                if (combiner >= 0 && ui_control_hit(&settings.ui, &r->rename, x, y) >= 0)
                        return ui_graph_name_begin(g, (int)combiner), settings_router_damage(), true;
                if (combiner >= 0 && ui_control_hit(&settings.ui, &r->remove, x, y) >= 0)
                        return ctl_graph_combiner(CTL_GRAPH_REMOVE, r->rows[combiner].name, null), g->chosen = -1, r->polled = 0, ui_page_redraw(&settings.page), true;
                r->keys = false;
        }
        did = ui_graph_event(&settings.ui, g, event);
        settings_router_did(did);
        // A second press on an output soon after the first: the one that plays.
        if (event->type == WINDOW_EVENT_BUTTON && (event->flags & WINDOW_KEY_DOWN) && g->held >= 0)
        {
                int k = g->held;
                if (k == r->pressed && (b64)ui_kit.now - r->pressed_at < SETTINGS_ROUTER_AGAIN_NS && k < (int)r->copy.graph_nodes && r->rows[k].kind == AUDIO_NODE_OUTPUT &&
                    !(r->rows[k].flags & AUDIO_NODE_CLOCK))
                {
                        char line[sizeof(r->rows[k].name) + 2];
                        positive n;
                        string_copy_bounded((string_address)line, (string_address)r->rows[k].name, sizeof(line) - 2);
                        n = string_length((string_address)line), line[n++] = '\n', line[n] = 0;
                        (void)file_write_atomic_at(AT_FDCWD, (string_address)SETTING_AUDIO_DEVICE_PATH, line, n, 0644);
                        k = -1;
                }
                r->pressed = k, r->pressed_at = (b64)ui_kit.now;
        }
        return event->type == WINDOW_EVENT_MOTION ? had || (did & UI_GRAPH_TAKEN) != 0 : (did & UI_GRAPH_TAKEN) != 0;
}

/*
        The router's keys (Down past the page's last row takes them there, Escape gives them back): the kit's wiring keys on its graph, and
        Insert, which makes a combiner. True when the router took the key.
*/
static b32 settings_router_keyed(const struct window_event address_to event)
{
        struct settings_router address_to r = settings_route;
        unsigned int did;
        if (!r || !settings_router_on() || !r->have || (!r->keys && !r->graph.naming))
                return false;
        settings_router_frame();
        if ((event->flags & WINDOW_KEY_DOWN) && event->a == 110 && !r->graph.naming) // Insert
                return settings_router_make(), true;
        did = ui_graph_key(&settings.ui, &r->graph, event);
        settings_router_did(did);
        if (did & UI_GRAPH_TAKEN)
                return true;
        if ((event->flags & WINDOW_KEY_DOWN) && (event->a == UI_KEY_ESCAPE || event->a == UI_KEY_UP))
                r->keys = false, r->graph.keys = false, ui_page_redraw(&settings.page);
        return (event->flags & WINDOW_KEY_DOWN) && event->a == UI_KEY_ESCAPE;
}

// Down at the page's last row with the router there: the keys go to it, the first node chosen.
static b32 settings_router_enter(void)
{
        struct settings_router address_to r = settings_route;
        if (!r || !settings_router_on() || !r->have || !r->graph.nodes)
                return false;
        r->keys = r->graph.keys = true;
        if (r->graph.chosen < 0)
                r->graph.chosen = 0;
        ui_page_redraw(&settings.page);
        return true;
}

/* ---- pointer/touch events, drawing, fold stepping & lifecycle ---- */

static fn settings_press_at(void);

static b32 settings_map_event(const struct window_event address_to event)
{
        struct ui_graph address_to g = &settings.map.graph;
        unsigned int number[WINDOWS_OUTPUTS] = {0}, did;
        int x = ui_kit.pointer_x, y = ui_kit.pointer_y;
        const struct ui_rect address_to p = &settings.map.panel;
        b32 inside = x >= p->x && x < p->x + p->w && y >= p->y && y < p->y + p->h, had = g->held >= 0 || g->panning;

        settings_map_load(number), settings_map_frame();
        if (event->type == WINDOW_EVENT_BUTTON && (event->flags & WINDOW_KEY_DOWN) && inside)
        {
                settings.map.keys = g->keys = false;
                if (event->a == UI_POINTER_LEFT && ui_control_hit(&settings.ui, &settings.map.identify, x, y) >= 0)
                        return settings_change(SETTINGS_JOB_IDENTIFY, ""), true;
                if (event->a == UI_POINTER_LEFT && ui_control_hit(&settings.ui, &settings.map.fit, x, y) >= 0)
                        return ui_graph_home(&settings.ui, g), settings_map_damage(), true;
        }
        did = ui_graph_event(&settings.ui, g, event);
        if (did & UI_GRAPH_CHOSE) settings.map.display = g->chosen;
        if (did & UI_GRAPH_DROP) settings_map_place(g->dropped, g->at_x, g->at_y);
        if ((did & (UI_GRAPH_CHOSE | UI_GRAPH_DROP)) || (event->type == WINDOW_EVENT_BUTTON && (did & UI_GRAPH_TAKEN)) || ((did & UI_GRAPH_DRAG) && !had))
                ui_page_redraw(&settings.page);
        else if (did & UI_GRAPH_DRAW)
                settings_map_damage();
        return event->type == WINDOW_EVENT_MOTION ? had : (did & UI_GRAPH_TAKEN) != 0;
}

// A slider is written while the hand moves it: each value the kit reports while a drag holds it goes out once (the queue keeps one
// change per row), and the release writes the value it was left at.
static int settings_live_sent = -1;
static void settings_slid(void)
{
        int row = settings.list.slide > 0 ? settings.list.slide - 1 : settings.list.slid - 1;
        char word[SETTINGS_VALUE];
        b32 dragging = settings.list.slide > 0;
        if (dragging)
        {
                if (row < 0 || row >= SETTINGS_ANY || settings_rows[row].kind != SETTINGS_SLIDER || settings.state[row] != SETTINGS_READ ||
                    settings.list.slid_value == settings_live_sent)
                        return;
                settings_live_sent = settings.list.slid_value;
                positive_into_string((p8 address_to)word, (positive)settings.list.slid_value);
                if (!string_equals((string_address)word, (string_address)settings.value[row]))
                        settings_change(row, word);
                return;
        }
        if (settings.list.slid <= 0)
                return;
        settings.list.slid = 0;
        settings_live_sent = -1;
        if (row < 0 || row >= SETTINGS_ANY || settings_rows[row].kind != SETTINGS_SLIDER || settings.state[row] != SETTINGS_READ)
                return;
        positive_into_string((p8 address_to)word, (positive)settings.list.slid_value);
        if (!string_equals((string_address)word, (string_address)settings.value[row]))
                settings_change(row, word);
}

/*
        A file dropped on the window while the Security group is shown (as Files and the editor take one: a list of URIs, the kit's
        ui_drop_*) is a key file, imported as the keys' add row's first way imports one; anywhere else, and anything else, is declined.
*/
static struct ui_drop settings_drop;

static b32 settings_drop_event(const struct window_event address_to event)
{
        static const char address_to const uri_name[1] = {WINDOWS_CLIP_URIS};
        int what = ui_drop_event(&settings_drop, event), import = settings_way_row(4);
        b32 keys = import >= 0 && settings_feed_of_group() == SETTINGS_KEYS_LIST && !settings.page.card;
        if (what == UI_DROP_OVER)
                ui_drop_pick(&settings.own, &settings_drop, uri_name, keys ? 1 : 0, WINDOWS_DRAG_COPY, WINDOWS_DRAG_COPY);
        else if (what == UI_DROP_READY && settings_drop.nth == 0)
        {
                p8 address_to bytes, path[SETTINGS_TYPED];
                unsigned long length;
                positive at = 0;
                b32 took = false;
                if (keys && ui_drop_read(&settings.own, &settings_drop, &bytes, &length))
                {
                        if (ui_uri_next(bytes, (positive)length, &at, path, sizeof(path)))
                                settings_change(import, (const char address_to)path), took = true;
                        windows_clip_free(bytes, length);
                }
                ui_drop_done(&settings.own, &settings_drop, took);
        }
        return true;
}

static b32 settings_event_take(const struct window_event address_to event)
{
        if (gallery.on)
        {
                b32 redraw = false, keep = gallery_event(&settings.ui, settings.width, settings.height, &settings.popup, event, &redraw);
                if (redraw)
                        if (gallery.band_bottom > gallery.band_top) ui_page_damage(&settings.page, gallery.band_top, gallery.band_bottom);
                        else ui_page_redraw(&settings.page);
                return keep;
        }
        // A pairing's pop-up has every key and press while it is up (settings_dialog_event): the page under its scrim takes none.
        if (settings_dialog.kind)
                return settings_dialog_event(event);
        if (event->type == WINDOW_EVENT_DRAG)
                return settings_drop_event(event);
        if (settings_map_on() && settings.page.menu_row < 0 && event->type != WINDOW_EVENT_KEY) { if (settings_map_event(event)) return true; }
        else if (!settings_map_on()) ui_graph_let_go(&settings.map.graph);
        if (settings_router_on() && settings.page.menu_row < 0 && event->type != WINDOW_EVENT_KEY && settings_router_event(event))
                return true;
        if (!settings_router_on() && settings_route)
                ui_graph_let_go(&settings_route->graph);
        if (event->type == WINDOW_EVENT_BUTTON && (event->flags & WINDOW_KEY_DOWN))
                settings.map.keys = false;
        if ((event->type == WINDOW_EVENT_MOTION || event->type == WINDOW_EVENT_BUTTON) &&
            (event->type != WINDOW_EVENT_BUTTON || event->a == UI_POINTER_LEFT) &&
            ui_page_bars(&settings.ui, &settings.page, (int)event->type, (event->flags & WINDOW_KEY_DOWN) != 0))
                return true;
        if (event->type != WINDOW_EVENT_KEY && event->type != WINDOW_EVENT_WHEEL && !settings.page.card && settings.page.menu_row < 0)
        {
                int x = ui_kit.pointer_x, y = ui_kit.pointer_y;
                p32 asks;
                if (settings_editing() >= 0 && (settings_edit_shown() || event->type != WINDOW_EVENT_MOTION || settings.edit.sel.dragging) &&
                    (asks = ui_field_event(&settings.ui, &settings.edit, null, event, x, y)))
                {
                        b32 outside = event->type == WINDOW_EVENT_BUTTON && (asks == UI_TEXT_COMMIT || asks == UI_TEXT_CANCEL);
                        b32 own = outside && ui_page_target(&settings.ui, &settings.page, &settings.list, x, y) == settings_editing();
                        settings_edit_asked(asks);
                        if (!outside || own)
                                return ui_page_redraw(&settings.page), true;
                }
                if (settings.filter_open && (asks = ui_field_event(&settings.ui, &settings.filter_edit, &settings.popup, event, x, y)) &&
                    (event->type != WINDOW_EVENT_BUTTON || (asks != UI_TEXT_COMMIT && asks != UI_TEXT_CANCEL)))
                        return settings_filter_asked(asks), ui_page_redraw(&settings.page), true;
        }
        switch (event->type)
        {
        case WINDOW_EVENT_KEY:    return settings_key(event);
        case WINDOW_EVENT_MOTION: case WINDOW_EVENT_BUTTON: ui_page_pointer(&settings.ui, &settings.page, &settings.list, event, settings_press_at), settings_slid(), settings_managed(); break;
        case WINDOW_EVENT_WHEEL:  ui_page_wheel(&settings.ui, &settings.page, event); break;
        }
        return true;
}

static b32 settings_event(const struct window_event address_to event) { b32 t; settings.hand = ui_event_hand(event); t = settings_event_take(event); settings.hand = false; return t; }

static fn settings_press_at(void)
{
        int x = ui_kit.pointer_x, y = ui_kit.pointer_y, row, before = settings.list.focus, offset, dom;
        if (settings.page.card)
                return settings_card_leave();
        if ((row = ui_page_column_hit(&settings.ui, &settings.page, x, y)) >= 0)
                return settings_edit_end(), settings.page.pane = 0, settings_group_choose(row), ui_page_redraw(&settings.page);
        // ui_page_pointer already ran ui_list_pointer(..., true) on press (setting focus/part/way and starting the single press ripple).
        row = ui_list_hit(&settings.ui, &settings.list, x, y);
        if (settings_editing() >= 0 && row != settings_editing())
                settings_edit_end();
        if (row < 0)
                return;
        dom = settings_domain_of(row, &offset);
        if (dom == SETTINGS_DOM_SUB)
        {
                if (settings_partitions_owner(row) >= 0) settings_toggle(settings_partitions_owner(row));
                else if (offset < settings_sub_count && settings_sub[offset].action == SETTINGS_SUB_LINK_GRANT) settings_link_grant_toggle(offset);
                else if (offset < settings_sub_count && settings_sub[offset].action == SETTINGS_SUB_DISMISS_ALL) windows_kernel_dismiss(settings.own.table, KERNEL_NOTICE_ALL);
                else if (offset < settings_sub_count && settings_sub[offset].action == SETTINGS_SUB_ALARM && settings_sub[offset].code < settings_alarm_count)
                        settings_alarm_list[settings_sub[offset].code].dismissed = 1, settings_rebuild();
                else if (offset < settings_sub_count && settings_sub[offset].action != SETTINGS_SUB_PARTITION) settings_copy(offset);
                return ui_page_redraw(&settings.page);
        }
        if (dom == SETTINGS_DOM_TRY || dom == SETTINGS_DOM_ABOUT)
        {
                settings.page.pane = 1;
                if (dom == SETTINGS_DOM_TRY) settings_try_press(row, x, y); else settings_about_press(row);
                return ui_page_redraw(&settings.page);
        }
        if (row < SETTINGS_ANY && ui_list_expander_at(&settings.ui, &settings.list, row, x))
                return settings_toggle(row), ui_page_redraw(&settings.page);
        if (row != before)
                ui_confirm_drop(&settings.confirm), settings_said_of(before);
        settings.page.pane = 1, ui_page_redraw(&settings.page);
        if (settings.list.part >= 0 && row < (int)SETTINGS_ALL && settings_item(row) && settings_item(row)->kind == SETTINGS_PORT)
        {
                const struct settings_item address_to it = settings_item(row);
                if (((it->flags & SETTINGS_ITEM_JOINED) != 0) != (settings.list.part == 0))
                        settings_port_set(it, settings.list.part == 0);
                return;
        }
        if (settings.list.part >= 0 && row < SETTINGS_ANY && settings.state[row] == SETTINGS_READ)
        {
                char word[SETTINGS_VALUE];
                if (settings_row_is(row, SETTING_ACCENT_PATH) && settings.list.part < (int)(sizeof(settings_accents) / sizeof(settings_accents[0])))
                        settings_change(row, settings_accents[settings.list.part].name);
                else if (settings_word(settings_rows[row].choices, (positive)settings.list.part, word, sizeof(word)))
                {
                        // The choice's word and the row's value are keys, English both; what is said of them is the language's.
                        if (string_equals((string_address)word, (string_address)settings.value[row]))
                                settings_say((string_address)WORDS(settings_already_set));
                        else
                                settings_change(row, word);
                }
                return;
        }
        if (settings_item(row) && (settings_item(row)->flags & SETTINGS_ITEM_DISK))
                return;
        if (settings_editing() != row && !(row < SETTINGS_ANY && settings_rows[row].kind == SETTINGS_SLIDER))
                settings_activate(row, settings.list.way);
}

static void settings_map_paint(struct ui address_to ui)
{
        unsigned int number[WINDOWS_OUTPUTS] = {0};
        if (settings_map_on())
                settings_map_load(number), settings_map_frame(), ui_graph_draw(ui, &settings.map.graph);
        settings_router_paint(ui);
}

static void settings_card_paint(struct ui address_to ui)
{
        ui_lines_draw(ui, &settings.card, ui_px(ui, UI_PAD), &settings.card_text);
}

static fn settings_draw_rows(unsigned int address_to pixels, int band_top, int band_bottom)
{
        struct ui address_to ui = &settings.ui;
        struct ui_page_parts parts;
        ui_paint_into(ui, pixels, settings.own.table->stride, settings.width, settings.height, band_top, band_bottom);
        if (gallery.on)
                return gallery_draw(ui);
        settings.page.title = settings.page.card ? settings.card_title : language_of("Settings");
        settings.list.empty = WORDS(settings_nothing_matches);
        settings.page.search.items[0] = settings.page.card ? null : WORDS(settings_filter_hint);
        settings.page.search.edit = settings.page.card ? null : settings_filter_field();
        memory_zero(&parts, sizeof(parts));
        parts.keys = settings_editing() < 0 && settings.focused && !settings_dialog.kind, parts.group_name = settings_group_text, parts.groups = settings_groups();
        parts.column_keys = settings.focused && !settings.page.pane && !settings_dialog.kind, parts.column_off = settings_filter_length() != 0;
        parts.list_lit = (settings.page.pane || settings_filter_length()) && settings_editing() < 0 && !settings.map.keys;
        parts.list_keys = settings.focused && settings.page.pane && !settings.map.keys && !settings_dialog.kind;
        parts.list = &settings.list, parts.between = settings_map_paint, parts.card = settings_card_paint;
        parts.overlays[0] = settings_editing() >= 0 && settings_edit_shown() ? &settings.edit : null;
        parts.overlays[1] = settings.filter_open && !settings.page.card ? &settings.filter_edit : null;
        ui_page_paint(ui, &settings.page, &parts);
        if (settings_dialog.kind)
                settings_dialog_paint(ui);
}

static b32 settings_frame(void)
{
        ui_list_fold_step(&settings.ui, &settings.list);
        if (settings.own.table && settings.width > 0 && settings_least() &&
            ((settings.width < settings.least_w && settings.width < (int)settings.own.table->output_width &&
              (!settings.own.table->stride || settings.width < (int)settings.own.table->stride)) ||
             (settings.height < settings.least_h && settings.height < (int)settings.own.table->output_height)))
                settings_size((unsigned int)settings.width, (unsigned int)settings.height);
        if (!ui_buffers_present(&settings.page.buffers, &settings.own, settings.width, settings.height, settings_draw_rows, null))
                return false;
        return settings.page.dirty = false, true;
}

static fn settings_size(unsigned int width, unsigned int height)
{
        struct windows address_to t = settings.own.table;
        unsigned int most = t->stride && t->stride < t->output_width ? t->stride : t->output_width;
        if (settings_least())
                width = width < (unsigned int)settings.least_w ? (unsigned int)settings.least_w : width,
                height = height < (unsigned int)settings.least_h ? (unsigned int)settings.least_h : height;
        settings.width = (int)(width > most ? most : width), settings.height = (int)(height > t->output_height ? t->output_height : height);
        ui_scratch_fit(&settings.ui, (unsigned int)settings.width);
        if (settings.page.card)
                ui_lines_wrap(&settings.ui, &settings.card_text, settings.width);
        settings_layout(), ui_page_column_show(&settings.ui, &settings.page), ui_page_menu_close(&settings.page, &settings.popup), ui_page_redraw(&settings.page);
}

static fn settings_language(void)
{
        settings_say((string_address) ""), settings_gpu_key = 0xffffffffu;
        if (settings.width > 0 && settings.height > 0)
                settings_layout();
        ui_page_redraw(&settings.page);
}

static b32 settings_notices_asked;
static int settings_system_group(void) { int r = settings_output_row(SETTINGS_OUT_NOTICES); return r >= 0 ? settings_group_of(r) : 0; }
static void settings_asked(unsigned int page) { settings_group_choose((int)page); }

static int settings_open(void)
{
        struct windows address_to t = settings.own.table;
        int width = ui_px(&settings.ui, gallery.on ? GALLERY_W : SETTINGS_WIDTH), height = ui_px(&settings.ui, gallery.on ? GALLERY_H : SETTINGS_HEIGHT);
        int room = (int)t->output_height - ui_px(&settings.ui, 2 * (24 + 24));
        if (!gallery.on && (settings_notices_asked ? ui_lift_row(&settings.own, (string_address) "settings", false, (unsigned int)settings_system_group() + 1)
                                                   : ui_lift_other(&settings.own, (string_address) "settings", false)))
                return 0;
        if (settings_notices_asked)
                settings.page.chosen = settings_system_group();
        settings_refilter();
        if (gallery.on)
                gallery_build(&settings.own, settings_name_accepts, SETTINGS_NAME_MOST);
        settings_size((unsigned int)width, (unsigned int)(height < room ? height : room > 0 ? room : height));
        ui_free(t, settings.own.row, settings.width, settings.height, gallery.on ? 0 : ui_px(&settings.ui, 12));
        if (!gallery.on)
                settings_say((string_address) ""), settings_ask_all(), settings.help = 1, settings_next_job();
        settings_frame();
        return -1;
}

static fn settings_chose(int id)
{
        struct ui_text address_to t = settings.popup.field;
        // An add row's ways (ui_list_ways opens them with no list or field of the menu's), one taken or the menu gone.
        if (settings.ways && !settings.popup.list && !t && settings.page.menu_row < 0)
        {
                int row = settings.ways - 1;
                const struct settings_item address_to it = settings_item(row);
                settings.ways = 0;
                if (it && it->kind == SETTINGS_KEY && id >= UI_LIST_WAY && id < UI_LIST_WAY + SETTINGS_KEY_ACTIONS && settings_pos(row) >= 0)
                        settings_keys_take(row, id - UI_LIST_WAY);
                else if (id >= UI_LIST_WAY && id <= UI_LIST_WAY + 1 && settings_pos(row) >= 0)
                        settings_way_taken(row, id - UI_LIST_WAY);
                return ui_page_redraw(&settings.page);
        }
        settings.ways = 0;
        if (ui_list_menu_do(&settings.popup, &settings.own, id))
                return ui_page_redraw(&settings.page);
        if (!t && settings.page.menu_row >= 0)
                return id >= 0 ? settings_menu_apply(id) : settings_menu_close();
        if (t == &settings.edit && settings_editing() >= 0)
                settings_edit_asked(ui_text_menu_do(&settings.ui, t, id));
        else if (t == &settings.filter_edit && settings_editing() < 0)
                settings_filter_asked(ui_text_menu_do(&settings.ui, t, id)), ui_page_redraw(&settings.page);
        else if (t && (t == &gallery.field[0] || t == &gallery.field[1]))
                ui_text_menu_do(&settings.ui, t, id), ui_page_redraw(&settings.page);
        else if (t && (((settings_dialog.fields & 1u) && t == &settings_dialog.field[0]) || ((settings_dialog.fields & 2u) && t == &settings_dialog.field[1])))
                settings_dialog_asked(t, ui_text_menu_do(&settings.ui, t, id)), ui_page_redraw(&settings.page);
}

static fn settings_chose_hand(int id, b32 hand)
{
        settings.hand = hand;
        settings_chose(id);
        settings.hand = false;
}

static int settings_popup_pump(struct ui_popup address_to p, b32 address_to hand_out)
{
        struct window_event event;
        int answer = UI_MENU_NOTHING;
        b32 hand = false;

        ui_tree_ready(&p->menu.tree);
        if (!p->open)
                return UI_MENU_NOTHING;
        ui_kit.now = (b64)ui_kit_clock();
        if (p->pending && windows_ready(&p->own))
                ui_popmenu_present(p);
        if (p->own.table && (p->own.table->ground[p->own.row] & 0xffffffu) && (p->own.table->ground[p->own.row] & 0xffffffu) != p->ui.ground)
        {
                ui_inks(&p->ui, p->own.table->ground[p->own.row]);
                ui_popmenu_present(p);
        }
        {
                int owner_x = ui_kit.pointer_x, owner_y = ui_kit.pointer_y;
                unsigned int owner_shape = ui_kit_shape;
                while (p->own.table && windows_event(&p->own, &event) && answer == UI_MENU_NOTHING)
                {
                        int hot = p->menu.hot, scroll = p->menu.tree.node[0].offset;
                        b32 lit = p->menu.scroll.hover, held = p->menu.scroll.held;
                        ui_event_context(&event);
                        if (event.type == WINDOW_EVENT_MOTION)
                                p->x = event.a, p->y = event.b;
                        answer = ui_popmenu_event(&p->ui, &p->menu, &event, p->x, p->y);
                        if (answer == UI_MENU_OPEN)
                                answer = UI_MENU_NOTHING;
                        if (answer != UI_MENU_NOTHING)
                                hand = ui_event_hand(&event);
                        if (p->menu.hot != hot || p->menu.tree.node[0].offset != scroll || p->menu.scroll.hover != lit || p->menu.scroll.held != held)
                                ui_popmenu_present(p);
                }
                ui_kit.pointer_x = owner_x, ui_kit.pointer_y = owner_y, ui_kit_shape = owner_shape;
        }
        if (p->menu.moving && answer == UI_MENU_NOTHING)
                ui_popmenu_present(p);
        if (p->own.table && (p->own.table->state[p->own.row] & WINDOW_CLOSING))
                answer = UI_MENU_GONE, hand = false;
        if (answer != UI_MENU_NOTHING)
                ui_popmenu_close(p);
        if (hand_out)
                *hand_out = hand;
        return answer;
}

static fn settings_pass(void)
{
        if (settings.popup.open)
        {
                b32 hand = false;
                int choice = settings_popup_pump(&settings.popup, &hand);
                if (choice != UI_MENU_NOTHING)
                        settings_chose_hand(choice, hand);
        }
}

static long settings_tick(long timeout, long address_to other)
{
        timeout = settings_dialog_tick(timeout);
        if (settings.list.ids)
                timeout = ui_timeout_min(timeout, settings_board_tick());
        if (!settings.page.card && !settings_dialog.kind && (gallery.on || settings_editing() >= 0 || settings.filter_open))
        {
                struct ui_text address_to t = gallery.on ? &gallery.field[gallery.field[1].focused] : settings_editing() >= 0 ? &settings.edit : &settings.filter_edit;
                timeout = ui_field_tick(&settings.ui, &settings.page, t, timeout, gallery.on ? t->focused : settings.focused);
        }
        timeout = ui_timeout_min(timeout, settings_keep_tick());
        timeout = settings_router_tick(timeout);
        if (other)
                *other = -1;
        settings_runner_ready();
        if (settings.runner.child > 0 && settings.runner.ending == 1 && settings.runner.timeout_ns && (positive)ui_kit.now >= settings.runner.began + settings.runner.timeout_ns)
                return ui_job_kill(&settings.runner), 0;
        timeout = ui_job_tick(&settings.runner, timeout, other);
        // The picker's line read as it comes, and its pipe waited on while the runner's is not; the apps' pictures (startup rows) made.
        if (settings.picker > 0)
        {
                settings_picker_read();
                if (settings.picker_out >= 0 && other && *other < 0)
                        *other = settings.picker_out;
        }
        if (ui_apps.read)
        {
                b32 taken;
                timeout = ui_apps_pictures_tick(timeout, false, &taken);
                if (taken)
                        ui_page_redraw(&settings.page);
        }
        if (settings.runner.child <= 0)
        {
                timeout = ui_timeout_min(timeout, settings_feed_tick());
                if (settings.runner.child > 0)
                        return 0;
        }
        return timeout;
}

static fn settings_close(void)
{
        settings_wall_free();
        settings_dialog_wipe();
        memory_wipe(settings.job_value, sizeof(settings.job_value));
        memory_wipe(settings.status, sizeof(settings.status));
        if (settings_large)
        {
                memory_wipe(settings_large->said, sizeof(settings_large->said));
                memory_wipe(settings_large->card, sizeof(settings_large->card));
                memory_wipe(settings_large->split, sizeof(settings_large->split));
        }
        if (settings.queue && settings.queue_room)
                memory_wipe(settings.queue, settings.queue_room * sizeof(settings.queue[0]));
        ui_field_close(&settings.edit);
        if (settings.picker > 0)
        {
                positive status = 0;
                system_call_2(syscall(kill), (positive)settings.picker, SIGTERM);
                system_close(settings.picker_out), system_wait4_retry(settings.picker, address_of status, 0, null), settings.picker = 0;
        }
        if (settings.runner.child > 0)
        {
                positive status = 0;
                // A pairing that waits is ended by its signal (it takes its code back and puts the listener as it was); any other is killed.
                system_call_2(syscall(kill), (positive)settings.runner.child, settings.job_sets && settings_waits(settings.job) ? SIGTERM : SIGKILL);
                system_wait4_retry(settings.runner.child, address_of status, 1, null);
        }
}

static b32 settings_focus(b32 focused)
{
        if (!focused)
        {
                ui_graph_let_go(&settings.map.graph), ui_page_let_go(&settings.ui, &settings.page, &settings.list);
                if (settings_route)
                        ui_graph_let_go(&settings_route->graph);
        }
        return true;
}

static struct ui_app settings_app = {
    .own = &settings.own, .ui = &settings.ui,
    .missing = (string_address) "settings: no window: the compositor's desktop is not up\n",
    .title = (string_address) "Settings", .name = (string_address) "settings",
    .glass = 0, .side = true, .font = null,
    .nofont = (string_address) "settings: no font to draw with (-f FONT.ttf), pid ",
    .drawer = &settings.page, .dirty = &settings.page.dirty, .focused = &settings.focused, .ground = &settings.ground,
    .open = settings_open, .pass = settings_pass, .page = settings_asked, .frame = settings_frame,
    .language = settings_language, .event = settings_event, .focus = settings_focus,
    .buffers = &settings.page.buffers, .size = settings_size, .tick = settings_tick,
    .job = &settings.runner, .close = settings_close, .popup = &settings.popup, .chose = settings_chose, .ready = settings_picker_read,
};

static b32 settings_main()
{
        memory_zero(&settings, sizeof(settings));
        settings.moonwater = (string_address) "/moonwater", ui_buffers_start(&settings.page.buffers);
        settings.runner.output = -1, settings.picker_out = -1, settings.page.pane = 1, settings.page.menu_row = -1, settings_runner_ready();
        for (positive at = 1; at < (positive)program_argument_count();)
        {
                positive used = ui_app_option(&settings_app, at);
                string_address value;
                if (used) at += used;
                else if ((value = ui_argument(at, (string_address) "-m"))) settings.moonwater = value, at += 2;
                else if (string_equals(program_argument(at), (string_address) "-n")) settings_notices_asked = true, at++;
                else if (string_equals(program_argument(at), (string_address) "-g"))
                        gallery.on = 1, settings_app.glass = 0, settings_app.side = false, settings_app.mono = 1,
                        settings_app.title = (string_address) "Gallery", settings_app.name = (string_address) "gallery", at++;
                else at++;
        }
        if (!settings_map())
                return compositor_kmsg((string_address) "settings: no memory, pid ", (positive)compositor_call(syscall(getpid), 0, 0, 0, 0, 0, 0), (string_address) ""), 1;
        return ui_app_run(&settings_app);
}

#endif // MOONWATER_CANVAS_SETTINGS
