/*
        Quick settings: the panel's bell, pressed, opens it beside the cell (the machine script starts it with -a when the
        compositor says quick_button). The notices, the tiles, the brightness and a foot, each of the system as it is:

        - The notices, there only while the board holds any: what it holds, errors before warnings, up to QUICK_NOTICES, each a line in
          its severity's colour (the popup's words, notices.c), then Open System notices (Settings on that page, -n) and Dismiss all
          (the kernel's notices leave the board; an option's issue stays until its own program clears it).

        - The tiles, three to a row: Wi-Fi, Bluetooth (there only when the machine has a Bluetooth radio), Airplane mode and Dark mode,
          each the accent's when on. A press asks the system's own verb (moonwater wifi, bluetooth and airplane on or off, which need
          the root the desktop is, and moonwater canvas theme dark or light) and shows what was asked until the system says so, or
          for QUICK_ASKED_NS. What they read is what the verbs keep: /root/wifi.power and /root/bluetooth.power (on or off; none is on
          when something is remembered, as the verbs have it), airplane mode the key airplane of /root/tune with both radios off, and
          the theme the window table's (auto has come to light or dark there).
        - The brightness, the panel's backlight as moonwater brightness picks it (the firmware's, then the platform's, then a raw
          one), written where the kernel keeps it; no backlight, no slider.
        - The foot: the battery and its time left (there only with one) over the volume, the default output's as the sound server's
          page has it (a bar to drag, there only while the server is up; dragged above nought it unmutes), Power, which shows the
          launcher's three ways (power off, restart and sleep where the kernel sleeps to memory), each pressed twice, and Settings.
          There is no lock screen to offer.

        It is glass, put away by a press elsewhere, by the keys going elsewhere and by Escape, and one flyout at a time is the
        compositor's (a press on another cell puts this away). The radios, the backlight, the battery, the volume and the board are
        looked at as often as QUICK_FILES_NS while it is up.

            quick [-a] [-f FONT.ttf] [-b BOLD.ttf]

        Dawn Larsson - Apache-2.0 license
        github.com/dawnlarsson/moonwater
*/
#ifndef MOONWATER_CANVAS_QUICK
#define MOONWATER_CANVAS_QUICK

#include "../../audio/state.c"
#include "../../audio/control.c"
#include "../jingle.c"

#define QUICK_W 360                   // logical px: the window's width
#define QUICK_TILE_H 56               // logical px: a tile three to a row (its symbol over its label)
#define QUICK_TILE_WIDE_H 48          // logical px: one two to a row (its symbol beside its label)
#define QUICK_TILE_ROW 3              // the most tiles to a row; the rows share the tiles evenly, each row's filling its width
#define QUICK_INSET (UI_GAP1 + UI_GAP2) // logical px: the flyout's pad and a well's, each side
#define QUICK_GLYPH 20                // logical px: a row's symbol
#define QUICK_VALUE_W 40              // logical px: the slider's number
#define QUICK_BUTTON 32               // logical px: the foot's buttons and the slider's height
#define QUICK_FILES_NS 500000000ll    // the radios' words, the backlight and the battery looked at
#define QUICK_ASKED_NS 3000000000ll   // a tile pressed shows what was asked until the system says so, or this long
#define QUICK_BACKLIGHT "/sys/class/backlight"
#define QUICK_POWERS 3
#define QUICK_NOTICES 3               // the board's items listed, the most urgent first
#define QUICK_PAGE_BYTES ((sizeof(struct audio_state) + 4095) & ~4095ul)

// What the radios' verbs keep (src/sh/net.c, src/sh/host/tune.c): the words and the lists they go by.
#define QUICK_WIFI_POWER "/root/wifi.power"
#define QUICK_WIFI_LIST "/root/wifi"
#define QUICK_BLUETOOTH_POWER "/root/bluetooth.power"
#define QUICK_BLUETOOTH_LIST "/root/bluetooth"
#define QUICK_TUNE "/root/tune"
// The Rotation lock (src/sh/registry.c's row, kept by its verb), and the flag the compositor puts up while it turns the screen with the
// device (sensors.c): the lock tile is shown only then.
#define QUICK_ROTATE_LOCK "/root/canvas.rotate.lock"
#define QUICK_ROTATE_FLAG "/run/moonwater/rotation-auto"

enum quick_tile
{
        QUICK_WIFI,
        QUICK_BLUETOOTH,
        QUICK_AIRPLANE,
        QUICK_DARK,
        QUICK_ROTATE,
        QUICK_TILES
};

// The launcher's ways to power, its words and commands (launcher.c's): sleep only where the kernel sleeps to memory.
static const struct
{
        unsigned short label, says;
        const char address_to command;
} quick_powers[QUICK_POWERS] = {
    {LANGUAGE_launcher_power_off, LANGUAGE_launcher_power_off_armed, "poweroff"},
    {LANGUAGE_launcher_restart, LANGUAGE_launcher_restart_armed, "reboot"},
    {LANGUAGE_launcher_sleep, LANGUAGE_launcher_sleep_armed, "moonwater sleep"},
};

struct quick_big
{
        struct ui_view view;
        struct ui_control tile[QUICK_TILES], brightness, volume, power, settings;
        char bright_said[16], battery_line[128];
        char notice[QUICK_NOTICES][NOTICES_TEXT];
        b32 notice_error[QUICK_NOTICES];
        struct windows_issues board;
        struct audio_state sound; // the server's page, copied
        struct ctl ctl;
        struct canvas_jingle jingle; // the volume's tick, as the mixer's slider and the volume keys play it
        char bright_path[sizeof(QUICK_BACKLIGHT) + 256 + sizeof("/max_brightness")]; // a name of a directory is 255 bytes at most
};

static struct
{
        struct window_row own;
        struct ui ui;
        struct quick_big address_to big;
        int width, height, shown;
        unsigned int ground;
        b32 focused, dirty, powers, sleeps, moved;
        b32 state[QUICK_TILES], shows[QUICK_TILES], asked[QUICK_TILES], want[QUICK_TILES];
        b64 asked_at[QUICK_TILES];
        int bright;                   // the backlight in percent, -1 with none
        positive bright_max;
        int battery, minutes;         // the battery's percent (-1 with none) and its minutes left (-1 unknown)
        unsigned int charging;
        b64 next_files, held_until;   // the volume as dragged is shown until then, not the page's
        const volatile struct audio_state address_to page; // the sound server's, mapped read-only; null while it is not up
        int volume, muted;            // the default output's volume in percent (-1 with no server) and whether it is muted
        int notices;                  // the board's items listed
} quick;

static struct ui_app quick_app;

/* ---- what the system says ---- */

// A file's first word, whitespace cut: its length, or -1 when it is not there.
static bipolar quick_word(const char address_to path, char address_to into, positive room)
{
        bipolar got = file_slurp_once_at(AT_FDCWD, (string_address)path, (p8 address_to)into, room - 1);
        if (got < 0)
                return into[0] = 0, -1;
        into[got] = 0;
        for (bipolar at = 0; at < got; at++)
                if (into[at] == ' ' || into[at] == '\n' || into[at] == '\t')
                        return into[at] = 0, at;
        return got;
}

// A radio as its verb has it (radio_kept): its word on, any other word off, and with none, on when something is remembered for it.
static b32 quick_radio(const char address_to power, const char address_to list)
{
        char word[16], some[2];
        if (quick_word(power, word, sizeof(word)) >= 0)
                return string_equals((string_address)word, (string_address) "on");
        return file_slurp_once_at(AT_FDCWD, (string_address)list, (p8 address_to)some, sizeof(some)) > 0;
}

// A flag file the compositor puts up: true while it is there (quick_word is -1 for a file that is not).
static b32 quick_flag_up(const char address_to path)
{
        char word[2];

        return quick_word(path, word, sizeof(word)) >= 0;
}

// The Rotation lock as its row keeps it: on, and off when the file says anything else or is not there.
static b32 quick_rotate_locked(void)
{
        char word[16];

        return quick_word(QUICK_ROTATE_LOCK, word, sizeof(word)) >= 0 && string_equals((string_address)word, (string_address) "on");
}

// Airplane mode as tune.c has it: the key kept in its file (QUICK_TUNE), with every radio off.
static b32 quick_airplane(const char address_to tune, b32 wifi, b32 bluetooth)
{
        char text[512];
        bipolar got = file_slurp_once_at(AT_FDCWD, (string_address)tune, (p8 address_to)text, sizeof(text) - 1);
        if (got <= 0 || wifi || bluetooth)
                return false;
        text[got] = 0;
        for (bipolar at = 0; at < got; at++)
                if ((!at || text[at - 1] == '\n') && string_has_prefix((string_address)text + at, "airplane "))
                        return true;
        return false;
}

// The entries of a folder, each given to visit with what it was given; a dot-name is none.
static fn quick_each(const char address_to folder, b32 (*visit)(const char address_to name, address_any with), address_any with)
{
        p64 block[256];
        p8 address_to bytes = (p8 address_to)block;
        bipolar handle = system_open_at(AT_FDCWD, (string_address)folder, FILE_READ | O_DIRECTORY | O_CLOEXEC);
        if (handle < 0)
                return;
        for (b32 going = true; going;)
        {
                bipolar got = system_read_directory(handle, block, sizeof(block));
                if (got <= 0)
                        break;
                for (bipolar at = 0; at < got && going;)
                {
                        struct linux_dirent64 address_to entry = (struct linux_dirent64 address_to)(bytes + at);
                        at += entry->d_reclen > 0 ? entry->d_reclen : got;
                        if (entry->d_name[0] != '.')
                                going = visit((const char address_to)entry->d_name, with);
                }
        }
        system_close((positive)handle);
}

// A Bluetooth radio is a controller the kernel has, or a radio its rfkill knows as one.
static b32 quick_rfkill_bluetooth(const char address_to name, address_any with)
{
        char path[sizeof("/sys/class/rfkill/") + 256 + sizeof("/type")], word[16];
        if (string_join((p8 address_to)path, sizeof(path), "/sys/class/rfkill/", (string_address)name, "/type") &&
            quick_word(path, word, sizeof(word)) > 0 && string_equals((string_address)word, (string_address) "bluetooth"))
                return *(b32 address_to)with = true, false;
        return true;
}

static b32 quick_any(const char address_to name, address_any with)
{
        (void)name;
        return *(b32 address_to)with = true, false;
}

static b32 quick_has_bluetooth(void)
{
        b32 here = false;
        quick_each("/sys/class/bluetooth", quick_any, &here);
        if (!here)
                quick_each("/sys/class/rfkill", quick_rfkill_bluetooth, &here);
        return here;
}

// The backlight moonwater brightness sets: the firmware's before the platform's before a raw one (tune.c's order).
static b32 quick_backlight_visit(const char address_to name, address_any with)
{
        int address_to rank = with;
        char path[sizeof(QUICK_BACKLIGHT) + 256 + sizeof("/type")], word[16];
        int mine;
        if (!string_join((p8 address_to)path, sizeof(path), QUICK_BACKLIGHT "/", (string_address)name, "/type") || quick_word(path, word, sizeof(word)) < 0)
                return true;
        mine = string_equals((string_address)word, (string_address) "firmware") ? 3 : string_equals((string_address)word, (string_address) "platform") ? 2 : 1;
        if (mine > *rank && string_join((p8 address_to)quick.big->bright_path, sizeof(quick.big->bright_path), QUICK_BACKLIGHT "/", (string_address)name, "/"))
                *rank = mine;
        return true;
}

static positive quick_number(const char address_to path)
{
        char word[24];
        positive used = 0, number;
        bipolar got = quick_word(path, word, sizeof(word));
        if (got <= 0)
                return 0;
        number = string_digits_max((string_address)word, (positive)got, &used);
        return used == (positive)got ? number : 0;
}

// The backlight's file of a leaf (brightness, max_brightness): the folder found, with the leaf after it.
static const char address_to quick_backlight_file(const char address_to leaf, char address_to into, positive room)
{
        return string_join((p8 address_to)into, room, (string_address)quick.big->bright_path, (string_address)leaf) ? into : "";
}

static fn quick_backlight(void)
{
        char path[sizeof(quick.big->bright_path) + 16];
        positive now;
        if (!quick.big->bright_path[0])
        {
                int rank = 0;
                quick_each(QUICK_BACKLIGHT, quick_backlight_visit, &rank);
        }
        quick.bright_max = quick.big->bright_path[0] ? quick_number(quick_backlight_file("max_brightness", path, sizeof(path))) : 0;
        now = quick.bright_max ? quick_number(quick_backlight_file("brightness", path, sizeof(path))) : 0;
        quick.bright = quick.bright_max ? (int)((now * 100 + quick.bright_max / 2) / quick.bright_max) : -1;
}

// The sound server's page mapped read-only: false while there is none (the server is not up, or not yet).
static b32 quick_sound_map(void)
{
        long fd, size, got;

        if (quick.page)
                return true;
        fd = compositor_call(syscall(openat), (positive)AT_FDCWD, (positive)AUDIO_STATE_PATH, FILE_READ | O_NOFOLLOW | O_CLOEXEC, 0, 0, 0);
        if (fd < 0)
                return false;
        size = compositor_call(syscall(lseek), (positive)fd, 0, 2, 0, 0, 0);
        got = size < (long)sizeof(struct audio_state) ? -1 : compositor_call(syscall(mmap), 0, (positive)QUICK_PAGE_BYTES, 1, 1, (positive)fd, 0);
        compositor_call(syscall(close), (positive)fd, 0, 0, 0, 0, 0);
        if (got < 0 && got > -4096)
                return false;
        quick.page = (const volatile struct audio_state address_to)got;
        return true;
}

// The volume as the page has it, while no hand has the bar and what it last sent has had its time to come back.
static fn quick_sound(b64 now)
{
        struct quick_big address_to big = quick.big;
        unsigned long percent;

        if (!quick_sound_map() || !audio_state_read(quick.page, &big->sound) || !big->sound.name[0])
        {
                quick.volume = -1;
                return;
        }
        if (big->volume.down || big->volume.sliding || now < quick.held_until)
                return;
        percent = ((unsigned long)big->sound.volume * 100 + 32768) / 65536;
        quick.volume = percent > 100 ? 100 : (int)percent, quick.muted = big->sound.muted != 0;
}

// The board's items, errors before warnings (notices_board's order), each in the popup's words: how many.
static int quick_board(void)
{
        struct quick_big address_to big = quick.big;
        static const unsigned int passes[2] = {WINDOWS_ISSUE_ERROR, WINDOWS_ISSUE_WARNING};
        int count = 0;

        if (!quick.own.table || !windows_issues_read(quick.own.table, &big->board))
                return 0;
        for (int p = 0; p < 2 && count < QUICK_NOTICES; p++)
                for (int i = 0; i < WINDOWS_ISSUES && count < QUICK_NOTICES; i++)
                {
                        const struct windows_issue address_to issue = &big->board.issue[i];
                        char message[NOTICES_TEXT];
                        const char address_to key;

                        if (!issue->used || issue->severity != passes[p])
                                continue;
                        settings_issue_text(issue, message, sizeof(message));
                        key = (const char address_to)language_of(issue->key);
                        if (windows_issue_kernel(issue->code))
                                notices_said(big->notice[count], sizeof(big->notice[count]), key, message, issue->a, issue->b);
                        else
                                language_format(big->notice[count], sizeof(big->notice[count]), WORDS(notices_item), (long)key, (long)message);
                        big->notice_error[count++] = issue->severity == WINDOWS_ISSUE_ERROR;
                }
        return count;
}

// The radios, the theme, the backlight, the battery, the volume and the board read again: true when what is shown changed.
static b32 quick_files(b64 now)
{
        struct windows address_to table = quick.own.table;
        struct battery_state battery;
        b32 had[QUICK_TILES], changed = false;
        int bright = quick.bright, percent = quick.battery, minutes = quick.minutes, volume = quick.volume, muted = quick.muted, notices = quick.notices;
        unsigned int charging = quick.charging;

        memory_copy(had, quick.state, sizeof(had));
        quick.state[QUICK_WIFI] = quick_radio(QUICK_WIFI_POWER, QUICK_WIFI_LIST);
        quick.state[QUICK_BLUETOOTH] = quick_radio(QUICK_BLUETOOTH_POWER, QUICK_BLUETOOTH_LIST);
        quick.state[QUICK_AIRPLANE] = quick_airplane(QUICK_TUNE, quick.state[QUICK_WIFI], quick.state[QUICK_BLUETOOTH]);
        quick.state[QUICK_DARK] = table && table->themed && table->theme == UI_THEME_DARK;
        quick.state[QUICK_ROTATE] = quick_rotate_locked();
        for (int k = 0; k < QUICK_TILES; k++)
        {
                // What was asked shows until the system says the same, or it has had its time.
                if (quick.asked[k] && (quick.state[k] == quick.want[k] || now - quick.asked_at[k] > QUICK_ASKED_NS))
                        quick.asked[k] = false, changed = true;
                changed |= had[k] != quick.state[k];
        }
        quick_backlight();
        quick.battery = battery_read(null, &battery) && battery.present ? battery.percent : -1;
        quick.charging = battery.charging;
        quick.minutes = quick.battery >= 0 && battery.charging == BATTERY_DISCHARGING ? battery_minutes((string_address)battery.name) : -1;
        quick_sound(now);
        quick.notices = quick_board();
        return changed || bright != quick.bright || percent != quick.battery || minutes != quick.minutes || charging != quick.charging ||
               volume != quick.volume || muted != quick.muted || notices != quick.notices;
}

static b32 quick_on(int which)
{
        return quick.asked[which] ? quick.want[which] : quick.state[which];
}

/* ---- what a press does ---- */

static string_address quick_face(void)
{
        return quick_app.font ? quick_app.font : (string_address)UI_FONT_REGULAR;
}

// A tile pressed: its verb asked for the other way, and the tile shows that meanwhile.
static b32 quick_tile(int which)
{
        b32 want = !quick_on(which);
        string_address words[6] = {(string_address) "/moonwater", null, null, null, null, null};
        positive count = 3;

        if (which == QUICK_DARK)
                words[1] = (string_address) "canvas", words[2] = (string_address) "theme", words[3] = (string_address)(want ? "dark" : "light"), count = 4;
        else if (which == QUICK_ROTATE)
                words[1] = (string_address) "canvas", words[2] = (string_address) "rotate", words[3] = (string_address) "lock",
                words[4] = (string_address)(want ? "on" : "off"), count = 5;
        else
                words[1] = (string_address)(which == QUICK_WIFI ? "wifi" : which == QUICK_BLUETOOTH ? "bluetooth" : "airplane"),
                words[2] = (string_address)(want ? "on" : "off");
        if (ui_start_apart(words, count))
                quick.asked[which] = true, quick.want[which] = want, quick.asked_at[which] = (b64)ui_kit.now;
        quick.dirty = true;
        return true;
}

// The backlight where the slider is, written where the kernel keeps it; a percent above nought is never a dark screen.
static b32 quick_brightness_moved(int unused)
{
        char path[sizeof(quick.big->bright_path) + 16], digits[24];
        int percent = (int)((quick.big->brightness.value + UI_HALF) >> UI_Q);
        positive value, at = sizeof(digits) - 1;
        bipolar file;

        (void)unused;
        // The slider's least is 1 percent: the panel is never written dark from here (the display-off switch does that).
        percent = percent < 1 ? 1 : percent > 100 ? 100 : percent;
        value = (quick.bright_max * (positive)percent + 99) / 100;
        if (!quick.bright_max)
                return true;
        value = percent > 0 && !value ? 1 : value;
        digits[at] = 0;
        do
                digits[--at] = (char)('0' + value % 10), value /= 10;
        while (value && at);
        file = system_open_at(AT_FDCWD, (string_address)quick_backlight_file("brightness", path, sizeof(path)), O_WRONLY | O_CLOEXEC | O_NOFOLLOW);
        if (file >= 0)
                system_write_once((positive)file, digits + at, sizeof(digits) - 1 - at), system_close((positive)file);
        quick.bright = percent;
        return true;
}

// The volume where the bar is, told to the sound server as the mixer tells it; above nought a muted output is unmuted.
static b32 quick_volume_moved(int unused)
{
        struct quick_big address_to big = quick.big;
        int percent = (int)((big->volume.value + UI_HALF) >> UI_Q);
        long answer = 0;

        (void)unused;
        percent = percent < 0 ? 0 : percent > 100 ? 100 : percent;
        if (quick.volume < 0 || !big->sound.name[0])
                return true;
        if (!big->ctl.open && ctl_connect(&big->ctl, CTL_SOCKET) < 0)
                return true;
        answer = ctl_set_sink_volume(&big->ctl, big->sound.name, (unsigned long)percent * 65536 / 100);
        if (answer >= 0 && quick.muted && percent > 0)
                answer = ctl_set_sink_mute(&big->ctl, big->sound.name, 0), quick.muted = answer < 0;
        if (answer >= 0 && percent > 0)
                canvas_jingle_play(&big->ctl, &big->jingle, CTL_SOCKET, CANVAS_JINGLE_VOLUME, CTL_NONE, (long)(ui_kit.now / 1000000ll), 60);
        if (answer < 0)
                ctl_disconnect(&big->ctl);
        quick.volume = percent, quick.held_until = (b64)ui_kit.now + QUICK_FILES_NS * 2;
        return true;
}

// Open System notices: Settings on that page (-n), and this put away.
static b32 quick_notices_open(int unused)
{
        string_address words[5] = {(string_address) "/settings", (string_address) "-f", quick_face(), (string_address) "-n", null};
        (void)unused;
        return !ui_start_apart(words, 4);
}

static int quick_lay(int width, int limit); // below
static fn quick_fit(void);

// Dismiss all: the kernel's notices leave the board (an option's issue stays until its own program clears it).
static b32 quick_notices_dismiss(int unused)
{
        (void)unused;
        windows_kernel_dismiss(quick.own.table, KERNEL_NOTICE_ALL);
        quick.notices = quick_board();
        quick_fit();
        quick.dirty = true;
        return true;
}

// Settings: its own window, and this put away.
static b32 quick_settings_open(int unused)
{
        string_address words[4] = {(string_address) "/settings", (string_address) "-f", quick_face(), null};
        (void)unused;
        return !ui_start_apart(words, 3);
}

// The window as tall as its tree again (Power's row shown or put away, a backlight come or gone), moved beside its cell
// with the next picture (quick_draw).
static fn quick_fit(void)
{
        int height = quick_lay(quick.width, ui_app_room(&quick_app));

        if (height == quick.height)
                return;
        ui_app_size(&quick_app, (unsigned int)quick.width, (unsigned int)height);
        quick.moved = quick_app.anchor.anchored;
}

// Power: the row of its ways shown or put away; a way, pressed twice (the kit's confirm), run as the launcher runs it.
static b32 quick_power_row(int unused)
{
        (void)unused;
        quick.powers = !quick.powers;
        quick_fit();
        quick.dirty = true;
        return true;
}

static b32 quick_power_act(int which)
{
        string_address words[4] = {(string_address) "/shell", (string_address) "-c", (string_address)quick_powers[which].command, null};
        return !ui_start_apart(words, 3);
}

/* ---- the window ---- */

// The words of the window from what was read: the brightness and the battery.
static fn quick_words(void)
{
        struct quick_big address_to big = quick.big;

        language_format(big->bright_said, sizeof(big->bright_said), WORDS(settings_percent), (long)(quick.bright < 0 ? 0 : quick.bright));
        if (quick.battery < 0)
                big->battery_line[0] = 0;
        else if (quick.charging == BATTERY_FULL)
                language_format(big->battery_line, sizeof(big->battery_line), WORDS(quick_battery_full), (long)quick.battery);
        else if (quick.charging == BATTERY_CHARGING)
                language_format(big->battery_line, sizeof(big->battery_line), WORDS(quick_battery_charging), (long)quick.battery);
        else if (quick.minutes >= 60)
                language_format(big->battery_line, sizeof(big->battery_line), WORDS(quick_battery_hours), (long)quick.battery, (long)(quick.minutes / 60),
                                (long)(quick.minutes % 60));
        else if (quick.minutes >= 0)
                language_format(big->battery_line, sizeof(big->battery_line), WORDS(quick_battery_minutes), (long)quick.battery, (long)quick.minutes);
        else
                language_format(big->battery_line, sizeof(big->battery_line), WORDS(settings_percent), (long)quick.battery);
}

// The window as a tree, width wide and limit tall (ui_view_begin's): its height.
static int quick_lay(int width, int limit)
{
        struct quick_big address_to big = quick.big;
        const char address_to labels[QUICK_TILES] = {language_of("Wi-Fi"), language_of("Bluetooth"), language_of("Airplane mode"), WORDS(quick_dark),
                                                     language_of("Rotation lock")};
        // The rotation lock has no glyph of its own yet: the circling arrow stands for the turn.
        static const int icons[QUICK_TILES] = {UI_ICON_NETWORK, UI_ICON_BLUETOOTH, UI_ICON_AIRPLANE, UI_ICON_MOON, UI_ICON_REFRESH};
        int shown[QUICK_TILES], count = 0, rows, columns, tile_w;

        quick_words();
        for (int k = 0; k < QUICK_TILES; k++)
        {
                struct ui_control address_to c = &big->tile[k];
                c->label = labels[k], c->role = icons[k] + 1, c->on = quick_on(k);
                if (quick.shows[k])
                        shown[count++] = k;
        }
        rows = (count + QUICK_TILE_ROW - 1) / QUICK_TILE_ROW, columns = rows ? (count + rows - 1) / rows : 1;
        tile_w = (QUICK_W - 2 * QUICK_INSET - (columns - 1) * UI_GAP1) / columns;
        // The app's value is the slider's while no hand has it.
        if (!big->brightness.down && !big->brightness.sliding && quick.bright >= 0)
                big->brightness.value = ui_q(quick.bright);
        if (!big->volume.down && !big->volume.sliding && quick.volume >= 0)
                big->volume.value = ui_q(quick.volume);
        ui_view_begin(&big->view, &quick.ui, width, limit);
        ui_col(.class = "flyout")
        {
                if (quick.notices > 0)
                        ui_col(.class = "well")
                        {
                                for (int k = 0; k < quick.notices; k++)
                                        ui_text(big->notice[k], .class = big->notice_error[k] ? "error" : "warning");
                                ui_row(.class = "gap2")
                                {
                                        ui_button(WORDS(notices_open), .class = "ghost", .grow = 1, .on = quick_notices_open);
                                        ui_button(WORDS(notices_dismiss), .class = "ghost", .grow = 1, .on = quick_notices_dismiss);
                                }
                        }
                ui_col(.class = "well.gap1")
                        for (int first = 0; first < count; first += columns)
                                ui_row(.class = "gap1")
                                        for (int k = first; k < count && k < first + columns; k++)
                                                ui_control(&big->tile[shown[k]], .w = tile_w, .h = columns < QUICK_TILE_ROW ? QUICK_TILE_WIDE_H : QUICK_TILE_H, .grow = 1,
                                                           .on = quick_tile, .arg = shown[k]);
                if (quick.bright >= 0)
                        ui_col(.class = "well")
                                ui_row(.class = "gap3.level")
                                {
                                        ui_glyph(UI_ICON_SUN, .w = QUICK_GLYPH, .h = QUICK_GLYPH);
                                        ui_control(&big->brightness, .grow = 1, .h = QUICK_BUTTON, .on = quick_brightness_moved);
                                        ui_text(big->bright_said, .class = "status", .w = QUICK_VALUE_W);
                                }
                ui_col(.class = "well")
                {
                        if (quick.battery >= 0)
                                ui_row(.class = "gap2.level")
                                {
                                        ui_glyph(UI_ICON_BATTERY, .w = QUICK_GLYPH, .h = QUICK_GLYPH, .size = quick.battery);
                                        ui_text(big->battery_line, .class = "status", .grow = 1);
                                }
                        ui_row(.class = "gap2.level")
                        {
                                ui_glyph(UI_ICON_SPEAKER, .w = QUICK_GLYPH, .h = QUICK_GLYPH, .size = quick.muted ? -1 : quick.volume, .hidden = quick.volume < 0);
                                ui_control(&big->volume, .grow = 1, .h = QUICK_BUTTON, .on = quick_volume_moved, .hidden = quick.volume < 0);
                                ui_text("", .grow = 1, .hidden = quick.volume >= 0);
                                ui_control(&big->power, .w = QUICK_BUTTON, .h = QUICK_BUTTON, .on = quick_power_row);
                                ui_control(&big->settings, .w = QUICK_BUTTON, .h = QUICK_BUTTON, .on = quick_settings_open);
                        }
                        if (quick.powers)
                                ui_row(.class = "gap2", .h = QUICK_BUTTON)
                                        for (int k = 0; k < QUICK_POWERS; k++)
                                                if (k < QUICK_POWERS - 1 || quick.sleeps)
                                                        ui_button(language_text(quick_powers[k].label), .class = "outlined", .grow = 1,
                                                                  .says = language_text(quick_powers[k].says), .on = quick_power_act, .arg = k);
                }
        }
        return ui_view_end(&big->view);
}

static fn quick_draw(unsigned int address_to pixels)
{
        struct windows address_to table = quick.own.table;

        ui_begin(&quick.ui, pixels, table->stride, quick.width, quick.height);
        quick_lay(quick.width, -quick.height);
        ui_view_draw(&quick.ui, &quick.big->view, quick.focused);
        if (quick.moved)
        {
                ui_anchor_set(&quick_app.anchor, table, quick.own.row, quick.width, quick.height);
                __atomic_add_fetch(&table->moved[quick.own.row], 1u, __ATOMIC_RELEASE);
                quick.moved = false;
        }
}

static b32 quick_event(const struct window_event address_to event)
{
        p32 asks;

        if (event->type == WINDOW_EVENT_KEY && (event->flags & WINDOW_KEY_DOWN) && event->a == UI_KEY_ESCAPE)
                return false;
        ui_kit.now = (b64)ui_kit_clock();
        quick_lay(quick.width, -quick.height);
        asks = ui_view_event(&quick.ui, &quick.big->view, event);
        quick.dirty |= (asks & UI_VIEW_DRAW) != 0;
        return !(asks & UI_VIEW_QUIT);
}

// The timer: the files looked at as often as they are due.
static long quick_tick(long timeout, long address_to other)
{
        b64 now = (b64)ui_kit.now;

        (void)other;
        if (now >= quick.next_files)
        {
                b32 backlight = quick.bright >= 0, battery = quick.battery >= 0;
                int notices = quick.notices;

                quick.dirty |= quick_files(now);
                if (backlight != (quick.bright >= 0) || battery != (quick.battery >= 0) || notices != quick.notices)
                        quick_fit();
                quick.next_files = now + QUICK_FILES_NS;
        }
        return ui_deadline_wait(timeout, now, quick.next_files);
}

static fn quick_language(void)
{
        quick.dirty = true;
}

static int quick_open(void)
{
        struct quick_big address_to big;
        char text[128];
        bipolar got;
        int width = ui_px(&quick.ui, QUICK_W);

        if (ui_lift_other(&quick.own, (string_address) "quick", false))
                return 0;
        if (!(big = quick.big = ui_app_map(&quick_app, sizeof(struct quick_big))))
                return 1;
        quick_app.view = &big->view;
        for (int k = 0; k < QUICK_TILES; k++)
                big->tile[k].kind = UI_BUTTON, big->tile[k].variant = UI_BUTTON_TILE, ui_control_start(&big->tile[k]), quick.shows[k] = true;
        big->tile[QUICK_WIFI].value = 4; // the radio's symbol with its four bars
        quick.shows[QUICK_BLUETOOTH] = quick_has_bluetooth();
        quick.shows[QUICK_ROTATE] = quick_flag_up(QUICK_ROTATE_FLAG);
        big->brightness.kind = UI_SLIDER, big->brightness.variant = UI_SLIDER_BARE;
        big->brightness.low = ui_q(1), big->brightness.high = ui_q(100), big->brightness.step = ui_q(1);
        ui_control_start(&big->brightness);
        big->volume.kind = UI_SLIDER, big->volume.variant = UI_SLIDER_BARE;
        big->volume.low = 0, big->volume.high = ui_q(100), big->volume.step = ui_q(1);
        ui_control_start(&big->volume);
        big->ctl.timeout_ms = 60;
        big->power.kind = big->settings.kind = UI_BUTTON;
        big->power.variant = big->settings.variant = UI_BUTTON_TEXT;
        big->power.label = big->settings.label = "";
        big->power.role = UI_ICON_POWER + 1, big->settings.role = UI_ICON_SETTINGS + 1;
        ui_control_start(&big->power), ui_control_start(&big->settings);
        got = file_slurp_once_at(AT_FDCWD, (string_address) "/sys/power/state", (p8 address_to)text, sizeof(text) - 1);
        text[got > 0 ? got : 0] = 0;
        for (bipolar at = 0; at + 3 <= got; at++)
                quick.sleeps |= (!at || text[at - 1] == ' ') && !memory_compare(text + at, "mem", 3) && (text[at + 3] == ' ' || text[at + 3] == '\n' || !text[at + 3]);
        quick.bright = quick.battery = quick.minutes = quick.volume = -1;
        quick_files((b64)ui_kit.now);
        {
                struct ctl ctl;
                struct canvas_jingle jingle;
                memory_zero(&ctl, sizeof(ctl));
                memory_zero(&jingle, sizeof(jingle));
                ctl.timeout_ms = 60;
                canvas_jingle_play(&ctl, &jingle, CTL_SOCKET, CANVAS_JINGLE_POP, CTL_NONE, (long)(ui_kit_clock() / 1000000ll), 0);
                ctl_disconnect(&ctl);
        }
        ui_app_place(&quick_app, width, quick_lay(width, ui_app_room(&quick_app)));
        return -1;
}

static struct ui_app quick_app = {
        .own = &quick.own,
        .ui = &quick.ui,
        .missing = (string_address) "quick: no window: the compositor's desktop is not up\n",
        .title = (string_address) "Quick settings",
        .name = (string_address) "quick",
        .glass = WINDOW_GLASS | WINDOW_NO_CLOSE | WINDOW_DISMISS | WINDOW_NO_TAB, // glass over what is under it, no close button (a press anywhere but on it puts it away), no tab
        .nofont = (string_address) "quick: no font to draw with (-f FONT.ttf), pid ",
        .dirty = &quick.dirty,
        .focused = &quick.focused,
        .ground = &quick.ground,
        .open = quick_open,
        .language = quick_language,
        .event = quick_event,
        .tick = quick_tick,
        .dismiss = true, // and by the keys going elsewhere
        .width = &quick.width,
        .height = &quick.height,
        .shown = &quick.shown,
        .draw = quick_draw,
};

static b32 quick_main()
{
        memory_zero(&quick, sizeof(quick));
        for (positive at = 1, took; at < (positive)program_argument_count(); at += took ? took : 1)
                took = ui_app_option(&quick_app, at);
        return ui_app_run(&quick_app);
}

#endif // MOONWATER_CANVAS_QUICK
