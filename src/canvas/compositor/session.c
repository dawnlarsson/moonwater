/*
        The session around the desktop: a machine that slept and woke, the kernel's log, the settings under /root read
        (the look, the theme and its inks, the hand, the taskbar, the input devices' settings) and published to the
        table, the input devices found and opened as they come, and the doors: the threads that wait on the programs'
        knocks and the posts the compositor sends a row.

        What is read here is what a setting says, not what a key or the hand means (keymap.c, pointer.c, input.c) or what
        a window does (manage.c). It reads the compositor's state and the parts before it; what it asks of manage.c and
        input.c (the keyboard on the screen, the clipboard's and the GPU's settings, touch and the prediction) is
        declared before the call. Called by compositor.c's startup and loop (the settings, the devices, the doors, the
        wake), by kms.c, manage.c and input.c (the log, a setting's word, a door's question, a post), and for the inks by
        damage.c and the taskbar (ui/taskbar.c), through compositor.c's declarations of them.
*/

/*
        What a sleep does to the screen, and what the compositor does about it. The card is left to the compositor, which
        hears of a wake in two ways, whichever comes first: the sleep verb, awake again, sends it SIGUSR2 (desktop_woke),
        and CLOCK_BOOTTIME, which runs through a sleep where CLOCK_MONOTONIC does not, is found further ahead of it than it
        was by whatever wakes the loop next (a key, the power button, a lid, a uevent, the minute's tick). Either is the
        same wake (compositor_woke), said once.

        Nothing the compositor knew of the card before the sleep is trusted after it. A flip in flight when the machine
        slept never sends its event, and while it is pending nothing is presented and the screens are not taken: it is let
        go of as landed, and the pictures it held are given back. The inputs are looked at again: a device the wake took
        away answers its descriptor with ENODEV and is let go of, the devices there now are opened, and what no device has
        down is let go (the Enter of `moonwater sleep`, released while the machine slept). Then the screens are taken again
        as a screen that came back is (compositor_space_take's regained): every connector asked again, so a monitor that
        came back as another connector or with other modes is the one set, each crtc turned off and set with ALLOW_MODESET's
        legacy equal (SETCRTC on a crtc that was off is always a mode set, which is what trains a DisplayPort link again),
        the pointer's plane set anew and the whole space drawn. That is done at half a second and again at two and a half,
        where a driver and a monitor slow to wake have settled; a take the card refuses, or that finds no screen yet, leaves
        the screens looked at every five seconds until one is set (screens_gone). A virtual card's crtcs are set and not
        turned off first: a guest's display has no link to train, and virtio-gpu does not always get its host window back
        from an off. The card's GPU is started again before it next draws (compositor_gpu_resumed).

        What a wake did is in the kernel's log (dmesg: the lines that begin "compositor: wake") and in moonwater debug's
        wake line (the table's wakes, wake_how, wake_sets and wake_refused).
*/
static int compositor_virtual(void); // kms.c: a guest's card

// How far ahead of the clock that stops in a sleep the one that does not is, in nanoseconds.
static positive compositor_slept_clock(void)
{
        timespec boot = {0, 0}, mono = {0, 0};
        long long ahead;

        clock_gettime(CLOCK_BOOTTIME, address_of boot);
        clock_gettime(CLOCK_MONOTONIC, address_of mono);
        ahead = ((long long)boot.tv_sec - (long long)mono.tv_sec) * 1000000000ll +
                ((long long)boot.tv_nsec - (long long)mono.tv_nsec);
        return ahead < 0 ? 0 : (positive)ahead;
}

// Whether the machine slept between two looks: the boot clock's lead `gap` is more than COMPOSITOR_SLEPT_NS past the lead seen at the last
// look (kept), which is the length of a sleep. The lead is kept either way.
static b32 compositor_slept(positive gap, positive *seen)
{
        b32 slept = gap > *seen + COMPOSITOR_SLEPT_NS;

        *seen = gap;
        return slept;
}

// A line in the machine's log: the compositor's own output goes where its parent put it.
void compositor_kmsg(string_address text, positive value, string_address tail)
{
        p8 line[160];
        positive length = 0;
        bipolar handle;

        while (text[length] && length < 100)
        {
                line[length] = text[length];
                length++;
        }
        if (value)
                length += positive_into_string(line + length, value);
        for (positive at = 0; tail[at] && length < sizeof(line) - 1; at++)
                line[length++] = tail[at];
        line[length++] = '\n';

        handle = system_open_at(AT_FDCWD, (string_address) "/dev/kmsg", O_WRONLY | O_CLOEXEC | O_NOFOLLOW);
        if (handle < 0)
                return;
        system_write_once(handle, line, length);
        system_close(handle);
}

// input.c's, for the wake: a device's reports read (a device gone is let go of there), and what no device has down let go.
#define COMPOSITOR_EVIOCSMASK 0x40104593u // _IOW('E', 0x93, struct input_mask): the codes of one event type a reader is sent
static void compositor_input_read(unsigned int at);
static void compositor_input_dropped(unsigned int at, positive now);
static void compositor_input_add(unsigned int number);

/*
        The inputs after a wake: a device whose descriptor answers ENODEV went with the sleep (a USB device reset on resume is
        another device under the same name) and is read, which lets it go and all it held; every device there now is opened
        (one already open is passed over) where /dev/input is watched; and what no device has down is let go. The count of devices let go, and of opened.
*/
#define COMPOSITOR_EVIOCGVERSION 0x80044501u
static void compositor_reader_changed(unsigned int at); // input.c: the reader takes its set of devices again
static int compositor_reader_running(void);             // input.c: the reader thread reads the devices, not the loop
static void compositor_input_gone(unsigned int at);     // input.c: a device let go of, and all it held
static void compositor_inputs_woke(positive now, unsigned int *gone, unsigned int *opened)
{
        unsigned int before = 0, after = 0;

        *gone = 0;
        for (unsigned int at = 0; at < compositor.input_count && at < COMPOSITOR_INPUTS; at++)
        {
                int version = 0;

                if (compositor.inputs[at] < 0)
                        continue;
                before++;
                if (system_control(compositor.inputs[at], COMPOSITOR_EVIOCGVERSION, address_of version) == -COMPOSITOR_ENODEV)
                {
                        // Read to its end, which lets it go; where the reader reads the devices, let go of here (the reader reads its own duplicate
                        // of it, compositor_reader.own, so the number this frees is never one the reader reads).
                        if (compositor_reader_running())
                                compositor_input_gone(at);
                        else
                                compositor_input_read(at);
                        *gone += compositor.inputs[at] < 0;
                }
        }
        // Looked for again where the compositor watches /dev/input for devices (a check's compositor does not).
        for (unsigned int number = 0; compositor.watch >= 0 && number < COMPOSITOR_DEVICES; number++)
                compositor_input_add(number);
        for (unsigned int at = 0; at < compositor.input_count && at < COMPOSITOR_INPUTS; at++)
                after += compositor.inputs[at] >= 0;
        *opened = after + *gone > before ? after + *gone - before : 0;
        if (compositor.input_count)
                compositor_input_dropped(0, now);
}

/*
        A wake, however it was heard (how: 1 the clocks, 2 the sleep verb's signal). One heard a second way within the first
        pass's half second is the same wake, and is only said. What a wake lets go of and asks for is above.
*/
#define COMPOSITOR_WAKE_CLOCK 1u
#define COMPOSITOR_WAKE_SIGNAL 2u

static void compositor_woke(positive now, unsigned int how)
{
        unsigned int gone = 0, opened = 0;
        int flip = compositor.flip_pending;

        // The lead the sleep put on the boot clock is this wake's, however it was heard: the next look finds no other in it.
        (void)compositor_slept(compositor_slept_clock(), &compositor.asleep);
        if (compositor.wake_stage == 1 && compositor.wake_at > now && compositor.wake_at - now <= COMPOSITOR_WAKE_FIRST_NS)
        {
                if (compositor.table)
                        compositor.table->wake_how |= how;
                return;
        }
        compositor.wakes++;
        compositor_frametrace_note('W', -1, now);
        if (compositor.table)
                compositor.table->wakes = compositor.wakes, compositor.table->wake_how = how;
        // The flip the sleep cut off is let go of as landed, and what it held back given back; both plates are drawn whole.
        if (flip)
                compositor_flip_done();
        compositor_stale_all(compositor_front_stale, &compositor_front_stale_any, &compositor_front_parts);
        compositor_stale_all(compositor_spare.stale, &compositor_spare.stale_any, &compositor_spare_parts);
        compositor_inputs_woke(now, &gone, &opened);
        // What the plane wears and where it was is whatever the driver put back: said again, and the whole space drawn.
        compositor.cursor.plane.scale = 0;
        compositor.mirror_stale = 1;
        if (compositor.band)
        {
                (void)taskbar_tick();
                compositor_tabs_changed();
        }
        compositor_damage_space();
        compositor_cursor_move();
#ifdef MOONWATER_GPU_C
        compositor_gpu_resumed();
#endif
        compositor.wake_stage = 1;
        compositor.wake_at = now + COMPOSITOR_WAKE_FIRST_NS;
        compositor_kmsg(how == COMPOSITOR_WAKE_SIGNAL ? (string_address) "compositor: wake, told by the sleep verb: "
                                                      : (string_address) "compositor: wake, seen by the clocks: ",
                        0, flip ? (string_address) "a flip in flight let go of; the screens are set again at +0.5 s and +2.5 s"
                                : (string_address) "no flip in flight; the screens are set again at +0.5 s and +2.5 s");
        if (gone)
                compositor_kmsg((string_address) "compositor: wake: input devices that went with the sleep, let go of: ", gone, (string_address) "");
        if (opened)
                compositor_kmsg((string_address) "compositor: wake: input devices opened: ", opened, (string_address) "");
}

// Looked at whenever the loop wakes: whether the machine slept since it last did.
static void compositor_wake_check(positive now)
{
        static positive checked;
        if (checked && now >= checked && now - checked < 250000000ull)
                return;
        checked = now;
        if (compositor_slept(compositor_slept_clock(), &compositor.asleep))
                compositor_woke(now, COMPOSITOR_WAKE_CLOCK);
}

// The passes after a wake, when they are due: the screens taken again, each crtc set anew (compositor_space_take's regained), once the loop
// may take them (no flip in flight, no present's jobs on the card: compositor.space_wanted).
static void compositor_wake_pass(positive now)
{
        if (!compositor.wake_stage || now < compositor.wake_at)
                return;
        compositor.retrain = 1;
        compositor.space_wanted = 1;
        if (++compositor.wake_stage == 3)
                compositor.wake_stage = 0;
        else
                compositor.wake_at = now + COMPOSITOR_WAKE_SECOND_NS;
}

/*
        How a file of /root (and the compositor's own of /run) is opened to be read: not through a link, which only root
        could plant there but which would have the root compositor read whatever it names, and without waiting, which a
        FIFO in a file's place would have it do for ever, the desktop with it. A file that is either is not there.
*/
#define COMPOSITOR_SETTING_OPEN (FILE_READ | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW)

static void compositor_osk_sync(void);
// access.c: a game device's minor kept, and a controller opened at a slot as the desktop's
static void compositor_access_note(unsigned int minor, b32 game);
static b32 compositor_access_open(unsigned int at, bipolar handle, const p8 *keys, unsigned long absolute, unsigned int properties,
                                  const char *link, unsigned int number);
static void compositor_osk_unpan(int row);
static int compositor_osk_row(void);

// The word kept in a file of /root, cut at its first space or line end: empty when there is none.
static void compositor_word(const char *path, char *word, unsigned int room);

// The layout the machine keeps, which `moonwater keyboard` writes; a machine that has not kept one has the US. A layout that
// changes is the on-screen keyboard's too: its letters are the layout's, so the keyboard is asked again (compositor_osk_sync
// writes the layout to the table) and woken to read it.
static void compositor_layout_read(void)
{
        char name[8];
        int layout;

        compositor_word("/root/keyboard", name, sizeof(name));
        layout = name[0] ? compositor_layout_index(name) : -1;

        if (layout >= 0 && layout != compositor.keymap.layout)
        {
                compositor.keymap.layout = (unsigned char)layout;
                compositor.keymap.dead = 0;
                if (compositor.table)
                {
                        int row = compositor_osk_row();

                        compositor_osk_sync();
                        if (row >= 0)
                                rows_add(&compositor.woken, row);
                }
        }
}

// A file's text, as far as room holds it, newlines and all: "" when the file is not there.
static void compositor_text(const char *path, char *text, unsigned int room)
{
        bipolar handle = system_open_at(AT_FDCWD, (string_address)path, COMPOSITOR_SETTING_OPEN);
        bipolar got = 0;

        if (handle >= 0)
        {
                got = system_read_once(handle, text, room - 1);
                system_close(handle);
        }
        text[got < 0 ? 0 : got] = 0;
}

// The word kept in a file of /root, cut at its first space or line end: empty when there is none.
static void compositor_word(const char *path, char *word, unsigned int room)
{
        long got = windows_read_line(path, word, room, COMPOSITOR_SETTING_OPEN);

        for (long at = 0; at < got; at++)
                if (word[at] == ' ')
                {
                        word[at] = 0;
                        break;
                }
}

/*
        What `moonwater canvas background` and `moonwater canvas cursor` kept in /root: the desktop's ink,
        the pointer's size (a percent of the desktop's own for it, 80 when nothing is kept, and auto or 1 to
        4 kept before as the registry reads them) and its colours (light or dark, or the light it always
        was). Read when the compositor starts and again when a file of them is written; a word it does not
        know is the default, as if nothing were kept. What changed is drawn at once.
*/
static p8 compositor_setting_kept(const char *path, const char *word, long *value);
static void compositor_setting_apply_binds(unsigned int mask);

static p8 compositor_setting_num(const char *path, long *value)
{
        char word[16];

        compositor_word(path, word, sizeof(word));
        return compositor_setting_kept(path, word, value);
}

static void compositor_walls_read(void); // wallpaper.c: each Scene's word, and the pictures remembered
static int compositor_wall_ask_name(const char *name);
static void compositor_walls_asks(void);

static void compositor_wall_read(void)
{
        unsigned int stamp = 0;

        compositor_walls_read();
        compositor_wall_rows.stamp = compositor_wall_look(COMPOSITOR_WALL_DIR, &stamp) == 0040000u ? stamp | 1u : 0;
        compositor_wall_rows.sharpen = compositor_wall_strength();
        compositor_wall_rows.ready = 1;
        compositor_damage(0, 0, compositor.width, compositor.height);
}

static void compositor_cursor_look_read(void)
{
        char word[16];
        long colour, sized = 0, percent = 25, opacity = COMPOSITOR_GLASS_OPACITY_STANDARD;
        int size, look = 0, style, squeeze;

        compositor_word(SETTING_BACKGROUND_PATH, word, sizeof(word));
        colour = word[0] ? window_colour_parse((string_address)word) : -1;
        if ((unsigned int)(colour < 0 ? COMPOSITOR_INK_DESKTOP : colour) != compositor_ground)
        {
                compositor_ground = (unsigned int)(colour < 0 ? COMPOSITOR_INK_DESKTOP : colour);
                compositor_damage(0, 0, compositor.width, compositor.height);
        }
        compositor_setting_num(SETTING_CURSOR_SIZE_PATH, &sized);
        size = sized < 50 ? 50 : sized > 400 ? 400 : (int)sized;
        compositor_word(SETTING_CURSOR_LOOK_PATH, word, sizeof(word));
        look = !string_compare((string_address)word, (string_address) "light") ? 1
               : !string_compare((string_address)word, (string_address) "dark") ? 2 : 0;
        compositor_word(SETTING_CURSOR_STYLE_PATH, word, sizeof(word));
        style = string_compare((string_address)word, (string_address) "classic") ? 1 : 0;
        compositor_setting_num(SETTING_SQUEEZE_PATH, &percent);
        squeeze = percent < 0 ? 0 : percent > 50 ? 50 : (int)percent;
        compositor_setting_num(SETTING_GLASS_OPACITY_PATH, &opacity);
        compositor_glass_opacity_set(opacity);
        if (size != compositor.cursor.size || look != compositor.cursor.look || style != compositor.cursor.style ||
            squeeze != compositor.cursor.squeeze)
        {
                compositor.cursor.size = size, compositor.cursor.look = look;
                compositor.cursor.style = style, compositor.cursor.squeeze = squeeze;
                compositor.cursor.plane.scale = 0;
                compositor_cursor_move();
        }
}

// Every window row that holds a program woken to read the table's updated settings.
static void compositor_wake_all(void)
{
        struct windows *table = compositor.table;

        if (!table)
                return;
        for (int row = 0; row < (int)compositor_rows_in_use; row++)
                if (table->pid[row])
                        rows_add(&compositor.woken, row);
}

/*
        The theme of Canvas's own windows, as `moonwater canvas theme`, `canvas theme accent` and `canvas
        motion` keep it, into the window table's header (theme, accent, motion), with themed counted up and
        every window knocked when any of it changes; auto is light from 7 to 19 by the local clock, and is
        worked out again each minute (compositor_theme_tick). Every glass window is tinted to the theme's
        side from then on, its blur made again.
*/
static void compositor_theme_set(unsigned int theme, unsigned int accent, unsigned int motion)
{
        struct windows *table = compositor.table;

        if (!table || (table->theme == theme && table->accent == accent && table->motion == motion && table->themed))
                return;
        table->theme = theme;
        table->accent = accent;
        table->motion = motion;
        __atomic_add_fetch(&table->themed, 1, __ATOMIC_RELEASE);
        if (compositor.theme_side != !theme)
        {
                compositor.theme_side = !theme;
                for (int row = 0; row < (int)compositor_rows_in_use; row++)
                        if (compositor.glassy[row])
                                compositor.glass_side[row] = COMPOSITOR_GLASS_UNSIDED;
                compositor_damage(0, 0, compositor.width, compositor.height);
        }
        compositor_wake_all();
}

// Whether the local clock says day (SETTING_THEME_DAY_FROM to SETTING_THEME_DAY_UNTIL).
static unsigned int compositor_theme_day(void)
{
        timespec real = {0, 0};
        tm broken;
        time_t seconds;

        clock_gettime(CLOCK_REALTIME, address_of real);
        seconds = real.tv_sec;
        if (!localtime_r(&seconds, &broken))
                return 1;
        return broken.tm_hour >= SETTING_THEME_DAY_FROM && broken.tm_hour < SETTING_THEME_DAY_UNTIL;
}

/*
        The theme's inks for the compositor's own chrome, the minimal look kept (frameless, 8 px corners, a 1 px line and no
        shadow), so the line is what tells the window with the keys from the rest. A window without the keys has the theme's
        outline (a1a1aa on the light theme, 52525b on the dark, 2.2 to 1 on the dark default wallpaper, so a dark window does
        not vanish into it). The window with the keys has the primary, made to stand out COMPOSITOR_FOCUS_READ from that
        outline (compositor_line_focus): the light standard's is the kit's ink, 18181b, at 6.9 to 1. A tab's glass is tinted
        toward the theme's surface, and the tab of the window with the keys toward its primary. A table the compositor has not
        themed yet has the standard, as the kit has.
*/
#define COMPOSITOR_FOCUS_READ 300
struct compositor_chrome
{
        struct ui_theme roles;
        unsigned int dark; // the theme the roles are made for: UI_THEME_DARK, else light
        unsigned int lit, unlit; // the line of the window with the keys and of one without them, 0xrrggbb
};

/*
        The line of the window with the keys: the primary, taken a step at a time toward the far end of the theme's lightness
        (black on the light theme, white on the dark) till it stands out COMPOSITOR_FOCUS_READ from the outline, the line of a
        window without the keys; an accent that already does is kept. On the dark theme a primary brighter than it needs to
        be is then taken toward the window's paper while it still does, so the standard's white is a light grey, a7a7a7,
        and not a glare round every window it is on; the amber, ff8800, is kept as it is. The steps are of 5 percent, so the
        line ends just past the ratio with as much of the accent's colour as it can keep.
*/
static unsigned int compositor_line_focus(const struct ui_theme *roles, unsigned int dark)
{
        unsigned int unlit = roles->role[UI_OUTLINE] | 0xff000000u, paper = roles->role[UI_SURFACE] | 0xff000000u;
        unsigned int lit = roles->role[UI_PRIMARY] | 0xff000000u, pole = dark ? 0xffffffffu : 0xff000000u;

        for (int step = 0; step < 64 && ui_contrast(lit, unlit) < COMPOSITOR_FOCUS_READ; step++)
                lit = ui_mix(lit, 95, pole);
        for (int step = 0; dark && step < 64 && ui_contrast(ui_mix(lit, 95, paper), unlit) >= COMPOSITOR_FOCUS_READ; step++)
                lit = ui_mix(lit, 95, paper);
        return lit & 0xffffffu;
}

// The roles the chrome is drawn with, made by the kit (ui/ui.c) for the window table's theme and accent, made again
// when either changes. A table not themed yet has the standard: dark, with white.
static const struct compositor_chrome *compositor_chrome_now(void)
{
        static struct compositor_chrome chrome;
        static unsigned int made, made_dark, made_accent;
        struct windows address_to table = compositor.table;
        unsigned int themed = table && table->themed, dark = themed ? table->theme == UI_THEME_DARK : 0;
        unsigned int accent = themed ? table->accent & 0xffffffu : UI_ACCENT_STANDARD;

        if (!made || made_dark != dark || made_accent != accent)
        {
                ui_theme_make(&chrome.roles, dark, accent);
                chrome.dark = dark;
                chrome.unlit = chrome.roles.role[UI_OUTLINE] & 0xffffffu;
                chrome.lit = compositor_line_focus(&chrome.roles, dark);
                made = 1, made_dark = dark, made_accent = accent;
        }
        return &chrome;
}

// The line of the window with the keys (compositor_line_focus): the light standard's 18181b, the dark standard's a7a7a7.
static unsigned int compositor_line_lit(void)
{
        return compositor_chrome_now()->lit;
}

// The line of a window without the keys: the theme's outline, a1a1aa on the light theme and 52525b on the dark.
static unsigned int compositor_line_unlit(void)
{
        return compositor_chrome_now()->unlit;
}

static unsigned int compositor_ink_shadow(void)
{
        return compositor_chrome_now()->roles.role[UI_SHADOW] & 0xffffffu;
}

// The kit's selection is the bright accent at 28%: its colour is the snap's, its alpha is not (compositor_snap_ink).
static unsigned int compositor_ink_selection(void)
{
        return compositor_chrome_now()->roles.role[UI_SELECTION];
}

/*
        The snap's tint, read on the wallpaper it is over. The selection's colour at COMPOSITOR_SNAP_PERCENT is kept while its
        edge reads COMPOSITOR_SNAP_READ against the wallpaper (the dark wallpaper: white at 40 percent is 3.8 to 1). Where it
        does not, the colour is mixed a step at a time toward black or white, whichever stands out more from the wallpaper,
        and if no colour reads at that percent the tint is made more opaque, 10 percent at a time to
        COMPOSITOR_SNAP_PERCENT_MOST (a light wallpaper: the light theme's grey at 40 percent is 2.0 to 1 at best; at 50 it
        is 3.0 in the colour 262628). Made once for each wallpaper and selection.
*/
static unsigned int compositor_snap_ink(void)
{
        static unsigned int made_ground, made_selection, made_ink;
        unsigned int ground = compositor_ground | 0xff000000u, selection = compositor_ink_selection() | 0xff000000u;
        unsigned int pole, ink = 0;

        if (made_ink && made_ground == ground && made_selection == selection)
                return made_ink;
        pole = ui_contrast(0xff000000u, ground) >= ui_contrast(0xffffffffu, ground) ? 0xff000000u : 0xffffffffu;
        for (unsigned int percent = COMPOSITOR_SNAP_PERCENT; percent <= COMPOSITOR_SNAP_PERCENT_MOST && !ink; percent += 10)
        {
                unsigned int at = selection;

                for (int step = 0; step <= 48 && !ink; step++)
                {
                        if (ui_contrast(ui_mix(at, percent, ground), ground) >= COMPOSITOR_SNAP_READ)
                                ink = (at & 0xffffffu) | ((unsigned int)(percent * 255 + 50) / 100u) << 24;
                        else
                                at = ui_mix(at, 95, pole);
                }
        }
        if (!ink)
                ink = (selection & 0xffffffu) | (COMPOSITOR_SNAP_PERCENT_MOST * 255u / 100u) << 24;
        made_ground = ground, made_selection = selection, made_ink = ink;
        return ink;
}

// The colour a tab's glass is tinted toward: the theme's surface, or its primary for the tab of the window with the keys.
static unsigned int compositor_tab_target(b32 lit)
{
        return compositor_chrome_now()->roles.role[lit ? UI_PRIMARY : UI_SURFACE] & 0xffffffu;
}

// A role of the theme the chrome is drawn in (ui_theme_make, for the table's theme and accent), 0xaarrggbb. The compositor's tray draws
// its status cells in these: the kit's own roles (ui_role) are the windows' and are only made in a window's process, so in this one they
// are all zero, which drew the notices dot and the microphone black on either theme.
static unsigned int compositor_ink_role(int role)
{
        return compositor_chrome_now()->roles.role[role];
}


// A setting the table keeps for every window, a field of it or two (other none for one), set to what was read: a change knocks every
// window (themed counts up), as a theme change does, and the same value knocks none.
static void compositor_table_publish(unsigned int *field, unsigned int value, unsigned int *other, unsigned int other_value)
{
        if (!compositor.table || (*field == value && (!other || *other == other_value)))
                return;
        *field = value;
        if (other)
                *other = other_value;
        __atomic_add_fetch(&compositor.table->themed, 1, __ATOMIC_RELEASE);
        compositor_wake_all();
}

// The width of a lit edge or corner (compositor_lit_px): the lit edge is drawn again at the old width and at the new, so the
// pixels the old one drew are not left behind. Only the window the hand is on has one lit.
static void compositor_border_publish(unsigned int width)
{
        if (compositor.border == width)
                return;
        if (compositor.lit_row >= 0)
                compositor_damage_line(compositor.lit_row);
        compositor.border = width;
        if (compositor.lit_row >= 0)
                compositor_damage_line(compositor.lit_row);
}

// The language the windows speak (ui/ui.c), as the table keeps it.
static void compositor_language_publish(unsigned int code)
{
        if (compositor.table)
                compositor_table_publish(&compositor.table->language, code, 0, 0);
}

// The text's size in percent (ui.c's ui_em), as the table keeps it, 0 for 100.
static void compositor_text_publish(unsigned int percent)
{
        if (compositor.table)
                compositor_table_publish(&compositor.table->text_scale, percent, 0, 0);
}

// Whether a Scrolling switch is on for the word its file holds (the row's standard when it holds none, or none of its words). A switch row's
// value is the place of its word in "on off" (registry.c: setting_words_of), so on is 0 and off is 1, as every other reader of a switch has it
// (touch, predict touch, shake, acceleration). This was read as if on were 1: momentum and the rubber band, whose standard is on, were off in a
// desktop that had never set them (and, set on, off), and a release threw nothing and an end stopped dead.
static p8 compositor_switch_on(const char *path, const char *word)
{
        long value = 0;

        compositor_setting_kept(path, word, &value);
        return value == 0;
}

// The table's scroll_off (WINDOW_SCROLL_FLIP, _STOPS, _STILL and _DRAG) for the words of natural direction, momentum, the rubber band and the
// mouse's drag: nothing set is the standard (natural direction off: the OS's sign; momentum and the rubber band on, no bits; a mouse's drag
// of a list on, its one bit).
static unsigned int compositor_scroll_bits(const char *natural, const char *momentum, const char *rubber, const char *drag)
{
        return (compositor_switch_on(SETTING_SCROLL_NATURAL_PATH, natural) ? WINDOW_SCROLL_FLIP : 0) |
               (compositor_switch_on(SETTING_SCROLL_MOMENTUM_PATH, momentum) ? 0 : WINDOW_SCROLL_STOPS) |
               (compositor_switch_on(SETTING_SCROLL_RUBBER_PATH, rubber) ? 0 : WINDOW_SCROLL_STILL) |
               (compositor_switch_on(SETTING_SCROLL_DRAG_PATH, drag) ? WINDOW_SCROLL_DRAG : 0);
}

// The Scrolling group's switch rows (trackpad_speed is bound declaratively in compositor_setting_specs[]).
static void compositor_scroll_read(void)
{
        char natural[16], momentum[16], rubber[16], drag[16];

        compositor_word(SETTING_SCROLL_NATURAL_PATH, natural, sizeof(natural));
        compositor_word(SETTING_SCROLL_MOMENTUM_PATH, momentum, sizeof(momentum));
        compositor_word(SETTING_SCROLL_RUBBER_PATH, rubber, sizeof(rubber));
        compositor_word(SETTING_SCROLL_DRAG_PATH, drag, sizeof(drag));
        if (compositor.table)
                compositor_table_publish(&compositor.table->scroll_off, compositor_scroll_bits(natural, momentum, rubber, drag),
                                         &compositor.table->scroll_speed, compositor.trackpad_speed);
}

/*
        The pace of every transition (`moonwater canvas motion speed`, ui.c's ui_paced) for the word its file holds: the row's
        standard, 115, when it holds none or none of the row's words. The compositor's own transitions take it at once, and the
        table carries it to every window, which a change knocks, as a theme change does.
*/
static void compositor_pace_set(const char *word)
{
        long percent = UI_PACE_STANDARD;

        compositor_setting_kept(SETTING_MOTION_SPEED_PATH, word, &percent);
        ui_pace = percent < UI_PACE_LEAST || percent > UI_PACE_MOST ? UI_PACE_STANDARD : (unsigned int)percent;
        if (compositor.table)
                compositor_table_publish(&compositor.table->motion_pace, ui_pace, 0, 0);
}

static void compositor_theme_core_read(void)
{
        char word[16];
        long accent = -1, smooth = 0, blink = 0, thick = 0, text = 100, border = COMPOSITOR_BORDER_STANDARD;
        unsigned int motion;

        compositor_word(SETTING_THEME_PATH, word, sizeof(word));
        compositor.theme_word = string_equals((string_address)word, (string_address) "dark") ? 1
                                : string_equals((string_address)word, (string_address) "auto") ? 2 : 0;
        compositor_word(SETTING_ACCENT_PATH, word, sizeof(word));
        if (word[0] && !string_equals((string_address)word, (string_address) "reset") && !string_equals((string_address)word, (string_address) "default"))
                accent = window_colour_parse((string_address)word);
        compositor_word(SETTING_MOTION_PATH, word, sizeof(word));
        motion = string_equals((string_address)word, (string_address) "reduced");
        compositor_setting_num(SETTING_WHEEL_SMOOTH_PATH, &smooth);
        compositor_setting_num(SETTING_CARET_BLINK_PATH, &blink);
        compositor_setting_num(SETTING_CARET_THICKNESS_PATH, &thick);
        if (compositor.table)
        {
                compositor_table_publish(&compositor.table->wheel_off, smooth != 0, 0, 0);
                compositor_table_publish(&compositor.table->caret_speed, (unsigned int)blink + 1, &compositor.table->caret_thick, (unsigned int)thick + 1);
        }
        compositor_word(SETTING_LANGUAGE_PATH, word, sizeof(word));
        compositor_language_publish(windows_language_code(word, string_length((string_address)word)));
        compositor_setting_num(SETTING_TEXT_SCALE_PATH, &text);
        compositor_text_publish(text == 100 ? 0 : (unsigned int)text);
        compositor_setting_num(SETTING_BORDER_WIDTH_PATH, &border);
        compositor_border_publish((unsigned int)(border < 1 ? 1 : border > COMPOSITOR_BORDER_MOST ? COMPOSITOR_BORDER_MOST : border));
        compositor_word(SETTING_TERMINAL_GLASS_PATH, word, sizeof(word));
        if (compositor.table)
                compositor_table_publish(&compositor.table->terminal_solid, !compositor_switch_on(SETTING_TERMINAL_GLASS_PATH, word), 0, 0);
        compositor_theme_set(compositor.theme_word == 2 ? !compositor_theme_day() : compositor.theme_word,
                             accent < 0 ? 0xffffffu : (unsigned int)accent, motion);
        compositor_word(SETTING_MOTION_SPEED_PATH, word, sizeof(word));
        compositor_pace_set(word);
}

// Auto, again by the clock: a minute's wake is enough.
static void compositor_theme_tick(void)
{
        if (compositor.theme_word == 2 && compositor.table)
                compositor_theme_set(!compositor_theme_day(), compositor.table->accent, compositor.table->motion);
}

/*
        What the settings table keeps for the compositor (live is SETTING_LIVE_COMPOSITOR): the file of a
        row, as the row says it. A value is the row's standard when nothing is kept, and kept says that
        something is.
*/
static p8 compositor_setting_kept(const char *path, const char *word, long *value)
{
        const struct settings_row *row = setting_by_path((string_address)path);

        *value = 0;
        return row && setting_kept(row, (string_address)word, value);
}

static void compositor_clip_settings(void);
#ifndef SHELL_NO_GPU
static void compositor_gpu_settings(void);
#endif

// Whether a name in /root is the file of a row the compositor takes at once.
static p8 compositor_setting_file(const char *name)
{
        for (unsigned int at = 0; at < SETTINGS_ROWS; at++)
                if (settings_rows[at].live == SETTING_LIVE_COMPOSITOR && settings_rows[at].path &&
                    string_equals((string_address)name, (string_address)settings_rows[at].path + sizeof("/root/") - 1))
                        return true;
        return false;
}

// A keyboard's repeat as the settings have it, when that is not what it has: delay, then period.
static void compositor_repeat_apply(unsigned int at)
{
        int want[2];

        if (!compositor.repeats[at] || compositor.inputs[at] < 0)
                return;
        compositor_repeat_target(compositor.repeat_kept, compositor.repeat_delay, compositor.repeat_rate,
                                 compositor.repeat_own[at], want);
        if (want[0] == compositor.devices[at].repeat_now[0] && want[1] == compositor.devices[at].repeat_now[1])
                return;
        if (system_control(compositor.inputs[at], COMPOSITOR_EVIOCSREP, want) == 0)
        {
                compositor.devices[at].repeat_now[0] = want[0];
                compositor.devices[at].repeat_now[1] = want[1];
        }
}

/*
        `moonwater canvas cursor shake` (and its delay), `moonwater keyboard repeat` (delay, the rate's switch and its
        rate hz) and `moonwater mouse` (sensitivity and acceleration), as the words their files hold (none is an empty
        word): taken at once. The defaults are what the compositor did before there were settings, to the
        bit; a repeat that is not kept leaves each keyboard the way it opened, and one that was kept and is
        put back is told to the keyboards as they were. A rate switched off is a period of none, whatever the rate
        row holds; on, or with nothing kept, the rate is the rate row's when it holds one.
*/
static void compositor_input_settings_set(const char *shake, const char *shake_delay, const char *sensitivity,
                                          const char *acceleration, const char *repeat_delay, const char *repeat_rate,
                                          const char *repeat_hz)
{
        long value;
        int was_off = compositor.cursor.shake_off;

        compositor.cursor.shake_off = compositor_setting_kept(SETTING_SHAKE_PATH, shake, &value) && value == 1;
        compositor_setting_kept(SETTING_SHAKE_DELAY_PATH, shake_delay, &value);
        compositor.cursor.shake_ns = (positive)value * 1000000ull;
        compositor_setting_kept(SETTING_SENSITIVITY_PATH, sensitivity, &value);
        compositor.sensitivity = (int)value;
        compositor.flat = compositor_setting_kept(SETTING_ACCELERATION_PATH, acceleration, &value) && value == 1;

        compositor.repeat_kept = 0;
        if (compositor_setting_kept(SETTING_REPEAT_DELAY_PATH, repeat_delay, &value))
        {
                compositor.repeat_kept |= 1;
                compositor.repeat_delay = (int)value;
        }
        if (compositor_setting_kept(SETTING_REPEAT_RATE_PATH, repeat_rate, &value) && value == 1)
        {
                compositor.repeat_kept |= 2;
                compositor.repeat_rate = 0;
        }
        else if (compositor_setting_kept(SETTING_REPEAT_HZ_PATH, repeat_hz, &value))
        {
                compositor.repeat_kept |= 2;
                compositor.repeat_rate = (int)value;
        }
        for (unsigned int at = 0; at < compositor.input_count; at++)
                compositor_repeat_apply(at);

        // A pointer that is large is no longer shaken for when shaking is turned off.
        if (compositor.cursor.shake_off && !was_off && (compositor.cursor.magnified || compositor.cursor.magnify))
        {
                compositor.cursor.magnified = compositor.cursor.magnify = 0;
                compositor_cursor_move();
        }
}

/*
        The taskbar's settings: its position, the screens it is on (primary, or all: a band on every screen), its
        battery and which way a side band's text faces (the place of the word kept among center and edge, the row's
        standard when none is), as the files in /root hold them. Read when the compositor starts and again when a file
        of them is written. Every band is damaged where it was as well as where it is now, a band on a screen that had
        none is given its memory, and when a band moved, came or went a window that fills a screen's room fills the
        room the bands leave now.
*/

// Where each band is, a rectangle each and the rest none: what a change of the settings is held against.
static void compositor_bands_where(int (*rects)[4])
{
        memory_zero(rects, sizeof(int) * 4 * WINDOWS_OUTPUTS);
        for (compositor.band_at = 0; compositor.band_at < compositor_bands(); compositor.band_at++)
        {
                struct taskbar_view view = compositor_taskbar_view();

                taskbar_band(&view, &rects[compositor.band_at][0], &rects[compositor.band_at][1], &rects[compositor.band_at][2],
                             &rects[compositor.band_at][3]);
        }
        compositor.band_at = 0;
}

static void compositor_taskbar_settings_read(void)
{
        // The files of the layout's values, in the order of ui.c's TASKBAR_SPEC_*: a number row's kept value is the value, a choice
        // row's word after auto is the value 0, the next 1 and so on, and a row that keeps nothing (or auto) is the layout's.
        static const char *const spec_paths[TASKBAR_SPECS] = {
                SETTING_TASKBAR_SIZE_PATH,   SETTING_TASKBAR_INSET_PATH, SETTING_TASKBAR_ICON_PATH,    SETTING_TASKBAR_TILE_PATH,
                SETTING_TASKBAR_FONT_PATH,   SETTING_TASKBAR_TITLES_PATH, SETTING_TASKBAR_TITLE_WIDTH_PATH, SETTING_TASKBAR_GAP_PATH,
                SETTING_TASKBAR_RADIUS_PATH, SETTING_TASKBAR_CORNERS_PATH, SETTING_TASKBAR_TASKS_PATH,  SETTING_TASKBAR_FILL_PATH,
                SETTING_TASKBAR_EDGE_PATH,   SETTING_TASKBAR_MARK_PATH,  SETTING_TASKBAR_DATE_PATH,    SETTING_TASKBAR_DESKTOP_PATH,
                SETTING_TASKBAR_ENDS_PATH};
        char position[16], display[16], tune[512], word[16];
        int was[WINDOWS_OUTPUTS][4], now[WINDOWS_OUTPUTS][4], is12, own[TASKBAR_SPECS] = {0};
        long edge = 0, percent = TASKBAR_SCALE_STANDARD, pixels = TASKBAR_PADDING_STANDARD, layout = 0, value;
        unsigned int owned = 0;

        compositor_word(SETTING_TASKBAR_POSITION_PATH, position, sizeof(position));
        compositor_word(SETTING_TASKBAR_DISPLAY_PATH, display, sizeof(display));
        compositor_text(TASKBAR_TUNE_PATH, tune, sizeof(tune));
        compositor_word(SETTING_CLOCK_FORMAT_PATH, word, sizeof(word));
        is12 = string_equals((string_address)word, (string_address) "12h");
        compositor_word(SETTING_DATE_FORMAT_PATH, word, sizeof(word));
        taskbar_clock_set(is12 ? SETTING_TASKBAR_CLOCK_12H : SETTING_TASKBAR_CLOCK_24H,
                          word[0] == 'd'   ? SETTING_TASKBAR_DATE_DMY
                          : word[0] == 'm' ? SETTING_TASKBAR_DATE_MDY
                                           : SETTING_TASKBAR_DATE_YMD,
                          is12);
        compositor_setting_num(SETTING_TASKBAR_TEXT_PATH, &edge);
        compositor_setting_num(SETTING_TASKBAR_SCALE_PATH, &percent);
        compositor_setting_num(SETTING_TASKBAR_PADDING_PATH, &pixels);
        compositor_setting_num(SETTING_TASKBAR_LAYOUT_PATH, &layout);
        for (int at = 0; at < TASKBAR_SPECS; at++)
        {
                const struct settings_row *row = setting_by_path((string_address)spec_paths[at]);

                if (!row || !compositor_setting_num(spec_paths[at], &value))
                        continue;
                if (row->type != SETTING_NUMBER && value < 1)
                        continue;
                own[at] = (int)(row->type == SETTING_NUMBER ? value : value - 1), owned |= 1u << at;
        }
        compositor_bands_where(was);
        compositor_tabs_changed();
        taskbar_settings_set(position, display, tune);
        taskbar_text_set(edge == 1);
        compositor_word(SETTING_TASKBAR_LAUNCHER_PATH, word, sizeof(word));
        taskbar_launcher_set(compositor_switch_on(SETTING_TASKBAR_LAUNCHER_PATH, word));
        compositor_word(SETTING_TASKBAR_SCENES_PATH, word, sizeof(word));
        taskbar_scenes_set(compositor_switch_on(SETTING_TASKBAR_SCENES_PATH, word));
        taskbar_scale_set((int)percent);
        taskbar_padding_set((int)pixels);
        compositor_word(SETTING_TASKBAR_FULLSCREEN_PATH, word, sizeof(word));
        taskbar_hide_set(!string_equals((string_address)word, (string_address) "off"));
        taskbar_layout_set((int)layout, owned, own);
        compositor_band_room();
        compositor_tabs_changed();
        compositor_bands_where(now);
        if (memory_compare(was, now, sizeof(was)))
                compositor_room_follow();
}

static void compositor_touch_settings_read(void);
static void compositor_predict_set(unsigned int cls, int on);

/*
        What a hand takes, as the files of their rows keep them (none, default or a word that is none of a row's is its standard):
        `moonwater mouse double click` and `canvas touch hold` (ui.c's ui_click_ns and ui_hold_ns, which the windows' tops, the tray and
        the touch recogniser take at once), `canvas terminal wheel` (the terminal's), `canvas cursor shake sensitivity` (compositor_shake)
        and `canvas border grip` (compositor_grip). The double click, the long press and the terminal's lines are the table's too, for
        every window, which a change of them knocks, as a theme change does.
*/
static void compositor_hand_set(const char *click, const char *hold, const char *wheel, const char *feel, const char *grip)
{
        struct windows *table = compositor.table;
        long value;
        unsigned int click_ms, hold_ms, lines;

        compositor_setting_kept(SETTING_DOUBLE_CLICK_PATH, click, &value);
        click_ms = value >= UI_CLICK_LEAST && value <= UI_CLICK_MOST ? (unsigned int)value : (unsigned int)(UI_CLICK_NS / UI_MS);
        compositor_setting_kept(SETTING_TOUCH_HOLD_PATH, hold, &value);
        hold_ms = value >= UI_HOLD_LEAST && value <= UI_HOLD_MOST ? (unsigned int)value : (unsigned int)(UI_HOLD_NS / UI_MS);
        compositor_setting_kept(SETTING_TERMINAL_WHEEL_PATH, wheel, &value);
        lines = value >= 1 && value <= 10 ? (unsigned int)value : 3;
        // The words are low, normal and high; the shake's feel is 0 for normal (what a zeroed compositor is), 1 low and 2 high.
        compositor_setting_kept(SETTING_SHAKE_FEEL_PATH, feel, &value);
        compositor.shake.feel = value == 0 ? 1 : value == 2 ? 2 : 0;
        compositor_setting_kept(SETTING_BORDER_GRIP_PATH, grip, &value);
        compositor.grip = value >= 2 && value <= 16 ? (int)value : COMPOSITOR_GRIP;
        ui_click_ns = (b64)click_ms * UI_MS, ui_hold_ns = (b64)hold_ms * UI_MS;
        if (!table || (table->click_ms == click_ms && table->hold_ms == hold_ms && table->wheel_lines == lines && table->border_grip == (unsigned int)compositor.grip))
                return;
        table->click_ms = click_ms, table->hold_ms = hold_ms, table->wheel_lines = lines, table->border_grip = (unsigned int)compositor.grip;
        __atomic_add_fetch(&table->themed, 1, __ATOMIC_RELEASE);
        compositor_wake_all();
}

_Static_assert(COMPOSITOR_INPUTS == WINDOWS_INPUTS, "an input slot is a row of the table's");

// What moonwater debug is shown of slot at: the device in it, or none, its counts started again. Once the table is made.
static void compositor_input_publish(unsigned int at)
{
        struct windows *table = compositor.table;

        if (!table)
                return;
        table->input_number[at] = at < compositor.input_count && compositor.inputs[at] >= 0 ? compositor.devices[at].number : -1;
        table->input_kinds[at] = compositor.input_kinds[at];
        memory_copy(table->input_id[at], compositor.devices[at].id, sizeof(table->input_id[at]));
        memory_copy(table->input_name[at], compositor.devices[at].name, sizeof(table->input_name[at]));
        table->input_wheel_read[at] = table->input_wheel_used[at] = table->input_dropped[at] = 0;
        table->input_wheel_last[at] = 0;
}

/*
        Every keyboard and pointer evdev has, now and as they come. Read
        beside Canvas's own handler, not grabbed from it: a grab would take
        Control-Alt-Backspace away from the kernel, and that chord is how a
        person gets out of a compositor that has stopped answering.

        The directory is watched before it is read, so a device that appears
        in between is in one or the other, and one that is in both is open
        once: the number in its name says which it is. A device that goes
        away is let go of where it is read (compositor_input_read) and its
        number is free again for the one that is plugged in next.
*/
static void compositor_space_retake(void);

/*
        Whether a device's sysfs path (the link /sys/dev/char/MAJOR:MINOR resolves to, "../../devices/...") runs under a USB bus: a path
        element usbN (the kernel names a bus's root hub usbN and a device on it N-P). A screen on such a bus is no part of the machine's
        panel, and is the primary's (compositor_touch_point).
*/
static int compositor_input_path_external(const char *resolved)
{
        if (!resolved)
                return 0;
        for (; resolved[0]; resolved++)
                if (resolved[0] == '/' && resolved[1] == 'u' && resolved[2] == 's' && resolved[3] == 'b' && resolved[4] >= '0' && resolved[4] <= '9')
                        return 1;
        return 0;
}

/*
        Whether a device is a screen fingers touch: a device with slots (or a single place with BTN_TOUCH) and no pen. A driver marks a
        screen INPUT_PROP_DIRECT, and one that does not is still a screen when it is no pointer (INPUT_PROP_POINTER) and counts no
        fingers on it (BTN_TOOL_FINGER, a pad's mark): a device this turned away was no touch at all, and the screen it was never
        opened for was dark and dead.
*/
static int compositor_input_touchscreen(unsigned int properties, const p8 *keys, int slotted, int tablet)
{
        int pen = keys[COMPOSITOR_BTN_TOOL_PEN / 8] >> (COMPOSITOR_BTN_TOOL_PEN % 8) & 1;
        int finger = keys[COMPOSITOR_BTN_TOOL_FINGER / 8] >> (COMPOSITOR_BTN_TOOL_FINGER % 8) & 1;
        int touch = keys[COMPOSITOR_BTN_TOUCH / 8] >> (COMPOSITOR_BTN_TOUCH % 8) & 1;
        int screen = (properties & 2) || (!(properties & 1) && !finger);

        return screen && !pen && (slotted || (tablet && touch));
}

// A touch screen as it is opened: no finger on it, the range of its places, its slots' where it has slots, the slots the kernel
// announced, and the range of a contact's touch major where it has one. A device with no range for a place says none, and no
// contact is on it until it reports one.
static void compositor_touch_screen_open(unsigned int at, bipolar handle, int slotted, const char *path)
{
        struct compositor_touch_screen *screen = compositor_touch_of(at);
        struct compositor_absinfo x = {0}, y = {0};

        memory_zero(screen, sizeof(*screen));
        for (unsigned int slot = 0; slot < UI_TOUCH_SLOTS; slot++)
                screen->id[slot] = screen->was[slot] = -1, screen->major[slot] = -1;
        if (!compositor.touchscreen[at])
                return;
        screen->slots = slotted;
        screen->slot_count = UI_TOUCH_SLOTS;
        screen->external = compositor_input_path_external(path);
        system_control(handle, COMPOSITOR_EVIOCGABS(slotted ? COMPOSITOR_ABS_MT_POSITION_X : 0), address_of x);
        system_control(handle, COMPOSITOR_EVIOCGABS(slotted ? COMPOSITOR_ABS_MT_POSITION_Y : 1), address_of y);
        screen->range[0] = x.minimum, screen->range[1] = x.maximum;
        screen->range[2] = y.minimum, screen->range[3] = y.maximum;
        // The slot the kernel is on now, which its next events are about until it names another, and how many it announces.
        if (slotted)
        {
                struct compositor_absinfo slot = {0};

                if (system_control(handle, COMPOSITOR_EVIOCGABS(COMPOSITOR_ABS_MT_SLOT), address_of slot) == 0 && slot.maximum >= 0)
                        screen->slot_count = slot.maximum + 1;
                screen->slot = slot.value;
        }
        if (slotted)
        {
                struct compositor_absinfo major = {0};

                if (system_control(handle, COMPOSITOR_EVIOCGABS(COMPOSITOR_ABS_MT_TOUCH_MAJOR), address_of major) == 0)
                        screen->major_range[0] = major.minimum, screen->major_range[1] = major.maximum;
        }
        // The pool's copy is only written here (nothing reads it), so a full pool has no copy to make.
        struct compositor_touch_screen *held = compositor_touch_alloc(at);

        if (held)
                memory_copy(held, screen, sizeof(*screen));
}

/*
        Where the events being posted come from (WINDOW_EVENT_VIRTUAL). An input device is the machine's own when the node opened is
        a device the kernel hangs under a real bus: its device number (statx of the descriptor opened, so it is the node read and no
        other one that took its name since) resolved through /sys/dev/char lies under the kernel's devices and not under
        devices/virtual, where uinput and uhid make theirs. A program writes a uinput or uhid device's bus, vendor, name and phys, so
        none of those is asked; and a Bluetooth keyboard bluez brings up through uhid (Bluetooth LE) is virtual by the same rule, as
        nothing it cannot forge tells bluez's from any other program that can open /dev/uhid, where one through the kernel's hidp
        (classic Bluetooth) hangs under its hci and is the machine's. A laptop's lid, power and hotkey devices, its keyboard and pad
        hang under ACPI, the platform, i8042, USB or I2C, and a virtual machine's virtio-input and usb-tablet under the guest's PCI or
        USB: the machine's own, as the guest sees it. A link that cannot be read is not the machine's.
*/
static unsigned char compositor_input_physical[COMPOSITOR_INPUTS]; // the slots whose device was found to be the machine's own
static int compositor_post_physical; // set by compositor_input_read alone, for the span of its own posts (compositor_post)
// The turn's input was a locked pointer's counts and nothing else, and how many reports it sent: set by compositor_inputs_turn, cleared by any other
// event a device says (compositor_input_read_device), counted where a locked report goes to its client (compositor_report): the loop's slingshot.
static int compositor_sling_only, compositor_sling_sent;

// Whether a device's sysfs path (the link /sys/dev/char/MAJOR:MINOR resolves to, "../../devices/...") is the machine's own.
static int compositor_input_path_physical(const char *resolved)
{
        static const char devices[] = "devices/", virtual[] = "virtual/";

        if (!resolved)
                return 0;
        while (resolved[0] == '.' && resolved[1] == '.' && resolved[2] == '/')
                resolved += 3;
        for (unsigned int at = 0; at < sizeof(devices) - 1; at++)
                if (resolved[at] != devices[at])
                        return 0;
        resolved += sizeof(devices) - 1;
        for (unsigned int at = 0; at < sizeof(virtual) - 1; at++)
                if (resolved[at] != virtual[at])
                        return resolved[0] != 0;
        return 0;
}

// The device of an open input node, classified (compositor_input_path_physical): 1 the machine's own, 0 not or not known.
// Where a device's descriptor hangs: the link /sys/dev/char/MAJOR:MINOR resolves to, into resolved (NUL-ended), and its minor; false when unread.
static b32 compositor_input_handle_link(bipolar handle, p8 *resolved, unsigned int room, unsigned int *minor)
{
        p8 statx[256] = {0}, link[48];
        unsigned int major;
        long got;

        // STATX_TYPE, AT_EMPTY_PATH: stx_rdev_major and stx_rdev_minor at 128 and 132.
        if (compositor_call(syscall(statx), (positive)handle, (positive) "", 0x1000, 1, (positive)statx, 0) != 0)
                return 0;
        memory_copy(address_of major, statx + 128, 4);
        memory_copy(minor, statx + 132, 4);
        windows_num2_path((char *)link, sizeof(link), "/sys/dev/char/", major, ":", *minor);
        got = compositor_call(syscall(readlinkat), (positive)AT_FDCWD, (positive)link, (positive)resolved, room - 1, 0, 0);
        if (got <= 0)
                return 0;
        resolved[got] = 0;
        return 1;
}

static int compositor_input_handle_physical(bipolar handle)
{
        p8 resolved[512];
        unsigned int minor;

        return compositor_input_handle_link(handle, resolved, sizeof(resolved), &minor) && compositor_input_path_physical((const char *)resolved);
}

// Resets all per-device state for slot at (unified struct, pad/touch pool slots, and Wave 1 mirror arrays).
static void compositor_device_reset(unsigned int at)
{
        if (at >= COMPOSITOR_INPUTS)
                return;
        compositor_pad_free(at);
        compositor_touch_free(at);
        memory_zero(&compositor.devices[at], sizeof(compositor.devices[at]));
        compositor.devices[at].number = -1;
        compositor.absolute_x[at][0] = compositor.absolute_x[at][1] = 0;
        compositor.absolute_y[at][0] = compositor.absolute_y[at][1] = 0;
        compositor.wheel_rest[at][0] = compositor.wheel_rest[at][1] = 0;
        compositor.repeat_own[at][0] = compositor.repeat_own[at][1] = 0;
        compositor.held[at] = compositor.hires[at] = compositor.stream_hist_n[at] = 0;
        compositor.touchpad[at] = compositor.touchscreen[at] = compositor.repeats[at] = compositor_input_physical[at] = 0;
        compositor.input_kinds[at] = 0;
}

static void compositor_input_add(unsigned int number)
{
        char path[32];
        unsigned long kinds = 0;
        p8 keys[96] = {0};
        unsigned long relative = 0, absolute = 0;
        bipolar handle;
        unsigned int at = 0;

        if (number >= COMPOSITOR_DEVICES || compositor.device_open[number / 64] >> (number % 64) & 1)
                return;

        while (at < compositor.input_count && compositor.inputs[at] >= 0)
                at++;
        if (at == COMPOSITOR_INPUTS)
                return;

        windows_num_path(path, sizeof(path), "/dev/input/event", number, "");

        handle = system_open_at(AT_FDCWD, (string_address)path, FILE_READ | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
        if (handle < 0)
                return;

        system_control(handle, COMPOSITOR_EVIOCGBIT(0, 8), address_of kinds);
        system_control(handle, COMPOSITOR_EVIOCGBIT(COMPOSITOR_EV_KEY, 96), keys);
        system_control(handle, COMPOSITOR_EVIOCGBIT(COMPOSITOR_EV_REL, 8), address_of relative);
        system_control(handle, COMPOSITOR_EVIOCGBIT(COMPOSITOR_EV_ABS, 8), address_of absolute);

        int keyboard = (kinds >> COMPOSITOR_EV_KEY & 1) &&
                       (keys[COMPOSITOR_KEY_A / 8] >> (COMPOSITOR_KEY_A % 8) & 1);
        int mouse = (kinds >> COMPOSITOR_EV_REL & 1) && (relative & 3) == 3;
        int tablet = (kinds >> COMPOSITOR_EV_ABS & 1) && (absolute & 3) == 3;
        unsigned int properties = 0;
        // A power button and a lid are not typed on, and a machine may be woken by either.
        int wakes = ((kinds >> COMPOSITOR_EV_KEY & 1) && (keys[COMPOSITOR_KEY_POWER / 8] >> (COMPOSITOR_KEY_POWER % 8) & 1)) ||
                    (kinds >> COMPOSITOR_EV_SW & 1);
        /*
                A screen fingers touch: INPUT_PROP_DIRECT, slots (ABS_MT_POSITION_X and Y) or a place and BTN_TOUCH, and
                no pen, whose screen is a tablet's as it always was. A virtual machine's (QEMU's virtio-multitouch) has
                slots and no ABS_X at all, and was not read.
        */
        int slotted = (kinds >> COMPOSITOR_EV_ABS & 1) && (absolute >> COMPOSITOR_ABS_MT_POSITION_X & 1) &&
                      (absolute >> COMPOSITOR_ABS_MT_POSITION_Y & 1);
        int touchscreen, game, stick;
        p8 link[512];
        unsigned int minor = 0;

        link[0] = 0;
        system_control(handle, COMPOSITOR_EVIOCGPROP(4), address_of properties);
        /*
                A pad, a joystick or an accelerometer has ABS_X and ABS_Y and is no tablet. A game reads it, and the desktop reads a
                controller among them too (access.c: the pointer and the actions while no game holds it); an accelerometer, or a pad
                a program made, is not opened here. Every game device's minor is kept, so a program holding one open is known to read pads.
        */
        game = window_input_game(keys, properties);
        if (game)
                tablet = 0;
        if (compositor_input_handle_link(handle, link, sizeof(link), &minor))
                compositor_access_note(minor, game);
        stick = game && compositor_access_open(at, handle, keys, absolute, properties, (const char *)link, number);
        touchscreen = compositor_input_touchscreen(properties, keys, slotted, tablet);

        if (!keyboard && !mouse && !tablet && !wakes && !touchscreen && !stick)
        {
                system_close(handle);
                return;
        }

        compositor_device_reset(at);
        compositor.devices[at].wakeonly = (unsigned char)(!keyboard && !mouse && !tablet && !touchscreen && !stick);
        // A wheel that reports in 120ths says so, and its detents are then not counted twice.
        compositor.hires[at] = (unsigned char)((relative >> COMPOSITOR_REL_WHEEL_HI & 1) |
                                               (relative >> COMPOSITOR_REL_HWHEEL_HI & 1) << 1);
        // What it is, for moonwater debug: a device that is not what this took it for says so there. A pad that
        // counts the fingers on it and is no screen (INPUT_PROP_DIRECT is a screen's mark) is a touchpad.
        {
                unsigned int kinds;

                compositor.touchpad[at] = (unsigned char)(tablet && !(properties & 2) &&
                                                          (keys[COMPOSITOR_BTN_TOOL_FINGER / 8] >> (COMPOSITOR_BTN_TOOL_FINGER % 8) & 1));
                compositor.touchscreen[at] = (unsigned char)touchscreen;
                compositor_touch_screen_open(at, handle, slotted, (const char *)link);
                kinds = (keyboard ? WINDOWS_INPUT_KEYBOARD : 0) | (mouse ? WINDOWS_INPUT_MOUSE : 0) |
                        (tablet && !compositor.touchpad[at] && !touchscreen ? WINDOWS_INPUT_TABLET : 0) |
                        (compositor.devices[at].wakeonly ? WINDOWS_INPUT_WAKES : 0) | (stick ? WINDOWS_INPUT_CONTROLLER : 0);
                kinds |= (relative >> COMPOSITOR_REL_WHEEL & 1 ? WINDOWS_INPUT_WHEEL : 0) |
                         (relative >> COMPOSITOR_REL_WHEEL_HI & 1 ? WINDOWS_INPUT_WHEEL_HI : 0) |
                         (relative >> COMPOSITOR_REL_HWHEEL & 1 ? WINDOWS_INPUT_HWHEEL : 0) |
                         (relative >> COMPOSITOR_REL_HWHEEL_HI & 1 ? WINDOWS_INPUT_HWHEEL_HI : 0) |
                         (keys[COMPOSITOR_BTN_LEFT / 8] >> (COMPOSITOR_BTN_LEFT % 8) & 1 ? WINDOWS_INPUT_BUTTONS : 0) |
                         (keys[COMPOSITOR_BTN_TOUCH / 8] >> (COMPOSITOR_BTN_TOUCH % 8) & 1 ? WINDOWS_INPUT_TOUCH : 0) |
                         (keys[COMPOSITOR_BTN_TOOL_FINGER / 8] >> (COMPOSITOR_BTN_TOOL_FINGER % 8) & 1 ? WINDOWS_INPUT_FINGERS : 0) |
                         (absolute >> COMPOSITOR_ABS_MT_POSITION_X & 1 ? WINDOWS_INPUT_SLOTS : 0) |
                         (properties & 1 ? WINDOWS_INPUT_POINTER : 0) | (properties & 2 ? WINDOWS_INPUT_DIRECT : 0);
                compositor.input_kinds[at] = kinds;
                system_control(handle, COMPOSITOR_EVIOCGID, compositor.devices[at].id);
                system_control(handle, COMPOSITOR_EVIOCGNAME(WINDOWS_INPUT_NAME - 1), compositor.devices[at].name);
        }
        // The events are stamped by the clock the speed of the hand is measured on.
        {
                int monotonic = 1;

                system_control(handle, COMPOSITOR_EVIOCSCLOCKID, address_of monotonic);
        }
        // Nothing here reads EV_MSC. hid-input sends MSC_SCAN before every key and button edge, and where the kernel's filter takes the edge
        // (the spark ring) the read got the MSC_SCAN and its SYN alone, which the reader handed to the loop: the gate straight to the client
        // shut until the loop settled, so the click or key itself, and the motion after it, waited on the main loop. An all-zero code mask for
        // the type (EVIOCSMASK) keeps every MSC event out of the read, and the edge wakes no read here at all.
        {
                unsigned long long none = 0;
                struct
                {
                        unsigned int type, codes_size;
                        unsigned long long codes;
                } mask = {4u, (unsigned int)sizeof none, (unsigned long long)(positive)address_of none};

                system_control(handle, COMPOSITOR_EVIOCSMASK, address_of mask);
        }

        if (tablet)
        {
                struct compositor_absinfo x = {0}, y = {0};

                system_control(handle, COMPOSITOR_EVIOCGABS(0), address_of x);
                system_control(handle, COMPOSITOR_EVIOCGABS(1), address_of y);
                compositor.absolute_x[at][0] = x.minimum;
                compositor.absolute_x[at][1] = x.maximum;
                compositor.absolute_y[at][0] = y.minimum;
                compositor.absolute_y[at][1] = y.maximum;
                if (compositor.touchpad[at])
                {
                        // No pad when the pool is full: the device's events go to compositor_pad_of's sink and are dropped.
                        struct compositor_pad *pad = compositor_pad_alloc(at);

                        // A touchpad's units to a millimetre, which a finger's moves are measured in.
                        if (pad)
                        {
                                pad->per_mm_x = x.resolution > 0 ? x.resolution
                                                : ((long)x.maximum - x.minimum) / COMPOSITOR_PAD_WIDTH_MM > 0
                                                    ? (int)(((long)x.maximum - x.minimum) / COMPOSITOR_PAD_WIDTH_MM)
                                                    : 1;
                                pad->per_mm_y = y.resolution > 0 ? y.resolution : pad->per_mm_x;
                                pad->next_x = pad->at_x = x.value;
                                pad->next_y = pad->at_y = y.value;
                        }
                }
        }

        compositor.inputs[at] = (int)handle;
        compositor.devices[at].number = (int)number;
        compositor_input_physical[at] = (unsigned char)compositor_input_handle_physical(handle);
        // A keyboard whose repeat can be asked is told what the settings keep, now and when they change.
        if (keyboard && system_control(handle, COMPOSITOR_EVIOCGREP, compositor.repeat_own[at]) == 0)
        {
                compositor.repeats[at] = 1;
                compositor.devices[at].repeat_now[0] = compositor.repeat_own[at][0];
                compositor.devices[at].repeat_now[1] = compositor.repeat_own[at][1];
                compositor_repeat_apply(at);
        }
        compositor.device_open[number / 64] |= 1ul << (number % 64);
        compositor.input_count = at + 1 > compositor.input_count ? at + 1 : compositor.input_count;
        // The input thread takes the device into its set now that the count holds it (it reads the slots below the count).
        compositor_reader_changed(at);
        compositor_input_publish(at);
        compositor_osk_sync();
}

static int compositor_watch_wd[3] = {-1, -1, -1};

static void compositor_inputs_open(void)
{
        static const struct { const char *path; unsigned int mask; } watches[3] = {
                {"/dev/input", COMPOSITOR_IN_CREATE | COMPOSITOR_IN_MOVED_TO},
                {"/root", COMPOSITOR_IN_CLOSE_WRITE | COMPOSITOR_IN_MOVED_TO | COMPOSITOR_IN_CREATE},
                {"/run/moonwater", COMPOSITOR_IN_CREATE | COMPOSITOR_IN_MOVED_TO | COMPOSITOR_IN_DELETE | COMPOSITOR_IN_CLOSE_WRITE},
        };

        //      A phone's screen stays out across a restart of this program: the file the power key or the idle time made says so, and
        //      compositor_dark applies it once the screens are taken. A PC's is removed, as it always was.
        if (compositor_mobile_handset())
                compositor_dark_look();
        else
                (void)system_remove_at(AT_FDCWD, (string_address)COMPOSITOR_DARK_FILE, 0);
        compositor_watch_wd[0] = compositor_watch_wd[1] = compositor_watch_wd[2] = -1;
        compositor.watch = (int)compositor_call(syscall(inotify_init1), COMPOSITOR_CLOEXEC | COMPOSITOR_NONBLOCK, 0, 0, 0, 0, 0);
        if (compositor.watch >= 0 &&
            (compositor_watch_wd[0] = (int)compositor_call(syscall(inotify_add_watch), (positive)compositor.watch, (positive)watches[0].path, watches[0].mask, 0, 0, 0)) < 0)
                system_close(compositor.watch), compositor.watch = -1;
        for (int i = 1; compositor.watch >= 0 && i < 3; i++)
                compositor_watch_wd[i] = (int)compositor_call(syscall(inotify_add_watch), (positive)compositor.watch, (positive)watches[i].path, watches[i].mask, 0, 0, 0);
        for (unsigned int number = 0; number < COMPOSITOR_DEVICES; number++)
                compositor_input_add(number);
}

static void compositor_osk_setting_read(void);
static void compositor_access_settings_read(void); // access.c: the aids of the keys and the pointer
static void compositor_keys_read(void);
static void compositor_mobile_settings(void); // mobile.c: mobile mode turned on or off

// Declarative mapping from /root/<name> setting files to the reader group(s) they affect.
#define COMPOSITOR_SET_CLIP     (1u << 0)
#define COMPOSITOR_SET_GPU      (1u << 1)
#define COMPOSITOR_SET_WALL     (1u << 2)
#define COMPOSITOR_SET_LOOK     (1u << 3)
#define COMPOSITOR_SET_THEME    (1u << 4)
#define COMPOSITOR_SET_SCROLL   (1u << 5)
#define COMPOSITOR_SET_VRR      (1u << 6)
#define COMPOSITOR_SET_INPUT    (1u << 7)
#define COMPOSITOR_SET_TASKBAR  (1u << 8)
#define COMPOSITOR_SET_TOUCH    (1u << 9)
#define COMPOSITOR_SET_PREDICT  (1u << 10)
#define COMPOSITOR_SET_CLICK    (1u << 11)
#define COMPOSITOR_SET_HAND     (1u << 12)
#define COMPOSITOR_SET_OSK      (1u << 13)
#define COMPOSITOR_SET_ACCESS   (1u << 14)
#define COMPOSITOR_SET_MOBILE   (1u << 15)
#define COMPOSITOR_SET_DISPLAYS (1u << 16)
#define COMPOSITOR_SET_SENSE    (1u << 17)
#define COMPOSITOR_SET_ALL      ((1u << 17) - 1u)

static void compositor_sense_settings(void); // sensors.c: the Rotation lock and automatic brightness, read again

enum compositor_setting_bind
{
        COMPOSITOR_BIND_NONE = 0, // group callback handles this path
        COMPOSITOR_BIND_INT,      // clamped [lo, hi] (else fallback) -> *(int *)target
        COMPOSITOR_BIND_UINT,     // clamped [lo, hi] (else fallback) -> *(unsigned int *)target
        COMPOSITOR_BIND_INT_EQ,   // *(int *)target = (kept && value == lo)
};

struct compositor_setting_spec
{
        const char *path;
        unsigned int group;
        unsigned char bind;
        long lo, hi, fallback;
        void *target;
};

#define CS_G(p, g) {p, g, COMPOSITOR_BIND_NONE, 0, 0, 0, 0}
static const struct compositor_setting_spec compositor_setting_specs[] = {
        CS_G(SETTING_CLIPBOARD_PATH, COMPOSITOR_SET_CLIP), CS_G(SETTING_CLIPBOARD_HISTORY_PATH, COMPOSITOR_SET_CLIP),
        CS_G(SETTING_GPU_PATH, COMPOSITOR_SET_GPU),
        {"/root/canvas.gpu.tiled", COMPOSITOR_SET_GPU, COMPOSITOR_BIND_INT_EQ, 0, 0, 0, &compositor_tiled_on}, // the opt-in: a switch, on is 0
        CS_G(SETTING_WALLPAPER_SCENES_PATH, COMPOSITOR_SET_WALL), CS_G(SETTING_WALLPAPER_PICTURES_PATH, COMPOSITOR_SET_WALL),
        CS_G(SETTING_WALLPAPER_CURATED_PATH, COMPOSITOR_SET_WALL), CS_G(SETTING_WALLPAPER_SHARPEN_PATH, COMPOSITOR_SET_WALL),
        CS_G(SETTING_BACKGROUND_PATH, COMPOSITOR_SET_LOOK), CS_G(SETTING_CURSOR_SIZE_PATH, COMPOSITOR_SET_LOOK),
        CS_G(SETTING_CURSOR_LOOK_PATH, COMPOSITOR_SET_LOOK), CS_G(SETTING_CURSOR_STYLE_PATH, COMPOSITOR_SET_LOOK),
        CS_G(SETTING_SQUEEZE_PATH, COMPOSITOR_SET_LOOK), CS_G(SETTING_GLASS_OPACITY_PATH, COMPOSITOR_SET_LOOK),
        CS_G(SETTING_THEME_PATH, COMPOSITOR_SET_THEME), CS_G(SETTING_ACCENT_PATH, COMPOSITOR_SET_THEME),
        CS_G(SETTING_MOTION_PATH, COMPOSITOR_SET_THEME), CS_G(SETTING_MOTION_SPEED_PATH, COMPOSITOR_SET_THEME),
        CS_G(SETTING_WHEEL_SMOOTH_PATH, COMPOSITOR_SET_THEME), CS_G(SETTING_CARET_BLINK_PATH, COMPOSITOR_SET_THEME),
        CS_G(SETTING_CARET_THICKNESS_PATH, COMPOSITOR_SET_THEME), CS_G(SETTING_LANGUAGE_PATH, COMPOSITOR_SET_THEME),
        CS_G(SETTING_TEXT_SCALE_PATH, COMPOSITOR_SET_THEME), CS_G(SETTING_BORDER_WIDTH_PATH, COMPOSITOR_SET_THEME),
        CS_G(SETTING_TERMINAL_GLASS_PATH, COMPOSITOR_SET_THEME),
        CS_G(SETTING_SCROLL_NATURAL_PATH, COMPOSITOR_SET_SCROLL), CS_G(SETTING_SCROLL_MOMENTUM_PATH, COMPOSITOR_SET_SCROLL),
        CS_G(SETTING_SCROLL_RUBBER_PATH, COMPOSITOR_SET_SCROLL), CS_G(SETTING_SCROLL_DRAG_PATH, COMPOSITOR_SET_SCROLL),
        {SETTING_TRACKPAD_SPEED_PATH, COMPOSITOR_SET_SCROLL, COMPOSITOR_BIND_UINT, 0, 10000, 100, &compositor.trackpad_speed},
        {SETTING_VRR_PATH, COMPOSITOR_SET_VRR, COMPOSITOR_BIND_UINT, 0, 2, 0, &compositor_vrr.policy},
        {SETTING_CADENCE_PATH, COMPOSITOR_SET_VRR, COMPOSITOR_BIND_UINT, 0, 5, 0, &compositor_cadence.choice},
        {SETTING_TEARING_PATH, COMPOSITOR_SET_VRR, COMPOSITOR_BIND_UINT, 0, 3, COMPOSITOR_TEAR_LATE, &compositor_tear.policy},
        CS_G(SETTING_SHAKE_PATH, COMPOSITOR_SET_INPUT), CS_G(SETTING_SHAKE_DELAY_PATH, COMPOSITOR_SET_INPUT),
        CS_G(SETTING_SENSITIVITY_PATH, COMPOSITOR_SET_INPUT), CS_G(SETTING_ACCELERATION_PATH, COMPOSITOR_SET_INPUT),
        CS_G(SETTING_REPEAT_DELAY_PATH, COMPOSITOR_SET_INPUT), CS_G(SETTING_REPEAT_RATE_PATH, COMPOSITOR_SET_INPUT),
        CS_G(SETTING_REPEAT_HZ_PATH, COMPOSITOR_SET_INPUT),
        CS_G(SETTING_TASKBAR_POSITION_PATH, COMPOSITOR_SET_TASKBAR), CS_G(SETTING_TASKBAR_DISPLAY_PATH, COMPOSITOR_SET_TASKBAR),
        CS_G(SETTING_CLOCK_FORMAT_PATH, COMPOSITOR_SET_TASKBAR), CS_G(SETTING_DATE_FORMAT_PATH, COMPOSITOR_SET_TASKBAR),
        CS_G(SETTING_TASKBAR_TEXT_PATH, COMPOSITOR_SET_TASKBAR), CS_G(SETTING_TASKBAR_LAUNCHER_PATH, COMPOSITOR_SET_TASKBAR), CS_G(SETTING_TASKBAR_SCENES_PATH, COMPOSITOR_SET_TASKBAR),
        CS_G(SETTING_TASKBAR_SCALE_PATH, COMPOSITOR_SET_TASKBAR), CS_G(SETTING_TASKBAR_PADDING_PATH, COMPOSITOR_SET_TASKBAR),
        CS_G(SETTING_TASKBAR_FULLSCREEN_PATH, COMPOSITOR_SET_TASKBAR), CS_G(SETTING_TASKBAR_LAYOUT_PATH, COMPOSITOR_SET_TASKBAR),
        CS_G(SETTING_TASKBAR_SIZE_PATH, COMPOSITOR_SET_TASKBAR), CS_G(SETTING_TASKBAR_INSET_PATH, COMPOSITOR_SET_TASKBAR),
        CS_G(SETTING_TASKBAR_ICON_PATH, COMPOSITOR_SET_TASKBAR), CS_G(SETTING_TASKBAR_TILE_PATH, COMPOSITOR_SET_TASKBAR),
        CS_G(SETTING_TASKBAR_FONT_PATH, COMPOSITOR_SET_TASKBAR), CS_G(SETTING_TASKBAR_TITLES_PATH, COMPOSITOR_SET_TASKBAR),
        CS_G(SETTING_TASKBAR_TITLE_WIDTH_PATH, COMPOSITOR_SET_TASKBAR), CS_G(SETTING_TASKBAR_GAP_PATH, COMPOSITOR_SET_TASKBAR),
        CS_G(SETTING_TASKBAR_RADIUS_PATH, COMPOSITOR_SET_TASKBAR), CS_G(SETTING_TASKBAR_CORNERS_PATH, COMPOSITOR_SET_TASKBAR),
        CS_G(SETTING_TASKBAR_TASKS_PATH, COMPOSITOR_SET_TASKBAR), CS_G(SETTING_TASKBAR_FILL_PATH, COMPOSITOR_SET_TASKBAR),
        CS_G(SETTING_TASKBAR_EDGE_PATH, COMPOSITOR_SET_TASKBAR), CS_G(SETTING_TASKBAR_MARK_PATH, COMPOSITOR_SET_TASKBAR),
        CS_G(SETTING_TASKBAR_DATE_PATH, COMPOSITOR_SET_TASKBAR), CS_G(SETTING_TASKBAR_DESKTOP_PATH, COMPOSITOR_SET_TASKBAR),
        CS_G(SETTING_TASKBAR_ENDS_PATH, COMPOSITOR_SET_TASKBAR),
        CS_G(TASKBAR_TUNE_PATH, COMPOSITOR_SET_TASKBAR),
        CS_G(SETTING_TOUCH_PATH, COMPOSITOR_SET_TOUCH),
        {SETTING_TOUCH_LEFT_PATH, COMPOSITOR_SET_TOUCH, COMPOSITOR_BIND_INT, COMPOSITOR_SIDE_OFF, COMPOSITOR_SIDE_ACT, COMPOSITOR_SIDE_OFF, &compositor.side_left},
        {SETTING_TOUCH_RIGHT_PATH, COMPOSITOR_SET_TOUCH, COMPOSITOR_BIND_INT, COMPOSITOR_SIDE_OFF, COMPOSITOR_SIDE_ACT, COMPOSITOR_SIDE_OFF, &compositor.side_right},
        CS_G(SETTING_PREDICT_TOUCH_PATH, COMPOSITOR_SET_PREDICT),
        {SETTING_CURSOR_CLICK_PATH, COMPOSITOR_SET_CLICK, COMPOSITOR_BIND_INT_EQ, 1, 0, 0, &compositor.cursor.click_off},
        CS_G(SETTING_DOUBLE_CLICK_PATH, COMPOSITOR_SET_HAND), CS_G(SETTING_TOUCH_HOLD_PATH, COMPOSITOR_SET_HAND),
        CS_G(SETTING_TERMINAL_WHEEL_PATH, COMPOSITOR_SET_HAND), CS_G(SETTING_SHAKE_FEEL_PATH, COMPOSITOR_SET_HAND),
        CS_G(SETTING_BORDER_GRIP_PATH, COMPOSITOR_SET_HAND),
        CS_G(SETTING_ONSCREEN_PATH, COMPOSITOR_SET_OSK), CS_G(SETTING_ONSCREEN_PIN_PATH, COMPOSITOR_SET_OSK),
        CS_G(SETTING_ACCESS_STICKY_PATH, COMPOSITOR_SET_ACCESS), CS_G(SETTING_ACCESS_SLOW_PATH, COMPOSITOR_SET_ACCESS),
        CS_G(SETTING_ACCESS_SLOW_MS_PATH, COMPOSITOR_SET_ACCESS), CS_G(SETTING_ACCESS_BOUNCE_PATH, COMPOSITOR_SET_ACCESS),
        CS_G(SETTING_ACCESS_BOUNCE_MS_PATH, COMPOSITOR_SET_ACCESS), CS_G(SETTING_ACCESS_MOUSEKEYS_PATH, COMPOSITOR_SET_ACCESS),
        CS_G(SETTING_ACCESS_DWELL_PATH, COMPOSITOR_SET_ACCESS), CS_G(SETTING_ACCESS_DWELL_MS_PATH, COMPOSITOR_SET_ACCESS),
        CS_G(SETTING_MOBILE_PATH, COMPOSITOR_SET_MOBILE),
        CS_G(SETTING_ROTATE_LOCK_PATH, COMPOSITOR_SET_SENSE), CS_G(SETTING_BRIGHTNESS_AUTO_PATH, COMPOSITOR_SET_SENSE),
        {SETTING_POWERKEY_HOLD_PATH, COMPOSITOR_SET_MOBILE, COMPOSITOR_BIND_UINT, 200, 3000, 800, &compositor_screen.hold_ms},
        {SETTING_SCREEN_IDLE_PATH, COMPOSITOR_SET_MOBILE, COMPOSITOR_BIND_UINT, 0, 3600, 30, &compositor_screen.idle},
        {SETTING_SCREEN_SLEEP_PATH, COMPOSITOR_SET_MOBILE, COMPOSITOR_BIND_UINT, 0, 3600, 10, &compositor_screen.sleep},
        {SETTING_SCREEN_CHARGING_PATH, COMPOSITOR_SET_MOBILE, COMPOSITOR_BIND_INT_EQ, 0, 0, 0, &compositor_screen.charging}, // a switch's on is 0
        CS_G(SETTING_CANVAS_ARRANGE_PATH, COMPOSITOR_SET_DISPLAYS), CS_G(SETTING_CANVAS_DISPLAYS_PATH, COMPOSITOR_SET_DISPLAYS),
};
#undef CS_G

// Applies every declaratively bound setting in compositor_setting_specs[] belonging to mask.
static void compositor_setting_apply_binds(unsigned int mask)
{
        for (unsigned int at = 0; at < sizeof(compositor_setting_specs) / sizeof(compositor_setting_specs[0]); at++)
        {
                const struct compositor_setting_spec *spec = &compositor_setting_specs[at];
                long value = 0;
                p8 kept;

                if (!(spec->group & mask) || spec->bind == COMPOSITOR_BIND_NONE || !spec->target)
                        continue;
                kept = compositor_setting_num(spec->path, &value);
                if (spec->bind == COMPOSITOR_BIND_INT)
                        *(int *)spec->target = (int)(value >= spec->lo && value <= spec->hi ? value : spec->fallback);
                else if (spec->bind == COMPOSITOR_BIND_UINT)
                        *(unsigned int *)spec->target = (unsigned int)(value >= spec->lo && value <= spec->hi ? value : spec->fallback);
                else if (spec->bind == COMPOSITOR_BIND_INT_EQ)
                        *(int *)spec->target = kept && value == spec->lo;
        }
}

// Reads the words of all paths in compositor_setting_specs[] for group into words[0..max-1] in table order.
static void compositor_setting_read_group(unsigned int group, char (*words)[16], unsigned int max)
{
        unsigned int count = 0;

        for (unsigned int at = 0; at < sizeof(compositor_setting_specs) / sizeof(compositor_setting_specs[0]) && count < max; at++)
                if (compositor_setting_specs[at].group == group)
                        compositor_word(compositor_setting_specs[at].path, words[count++], 16);
}

static unsigned int compositor_setting_mask(const char *name)
{
        unsigned int mask = 0;

        if (!name)
                return COMPOSITOR_SET_ALL;
        for (unsigned int at = 0; at < sizeof(compositor_setting_specs) / sizeof(compositor_setting_specs[0]); at++)
                if (string_equals((string_address)name, (string_address)compositor_setting_specs[at].path + sizeof("/root/") - 1))
                        mask |= compositor_setting_specs[at].group;
        if (!mask && compositor_setting_file(name))
                mask = COMPOSITOR_SET_ALL;
        return mask;
}

/*
        The power key's hold, sent to the kernel's bind engine (moonwater.c, SPARK_BIND_HOLD). The bind ABI is copied here as canvas.c
        copies its own: the compositor is not built with spark.c's header. A PC has no hold, so the call is made on a phone or tablet
        only, and a PC keeps the line it had.
*/
#define COMPOSITOR_SPARK_BIND 0xc138730bu // _IOWR('s', 11, struct bind_control)
#define COMPOSITOR_BIND_HOLD 2u           // SPARK_BIND_HOLD
#define COMPOSITOR_BIND_POWEROFF 1u       // SPARK_BIND_POWEROFF, the power key's row
struct compositor_bind_control
{
        unsigned int op, event, runs, flags, count, hold, reserved[2];
        char name[24];
        char command[256];
};
_Static_assert(sizeof(struct compositor_bind_control) == 312, "spark bind ABI");

static void compositor_powerkey_apply(void)
{
        struct compositor_bind_control request;
        bipolar device;

        if (!compositor_mobile_handset())
                return;
        memory_fill(&request, 0, sizeof(request));
        request.op = COMPOSITOR_BIND_HOLD;
        request.event = COMPOSITOR_BIND_POWEROFF;
        request.hold = compositor_screen.hold_ms;
        device = (bipolar)system_open_at(AT_FDCWD, SPARK_DEVICE, FILE_READ_WRITE | O_CLOEXEC);
        if (device < 0)
                return;
        (void)system_control((positive)device, COMPOSITOR_SPARK_BIND, address_of request);
        system_close((positive)device);
}

// Applies every setting group named in mask (declarative bindings first, then group callbacks).
static void compositor_settings_apply(unsigned int mask)
{
        if (!mask)
                return;
        compositor_setting_apply_binds(mask & ~(COMPOSITOR_SET_WALL | COMPOSITOR_SET_TOUCH));
        if (mask & COMPOSITOR_SET_CLIP)
                compositor_clip_settings();
#ifndef SHELL_NO_GPU
        if (mask & COMPOSITOR_SET_GPU)
                compositor_gpu_settings();
#endif
        if (mask & COMPOSITOR_SET_WALL)
                compositor_wall_read();
        if (mask & COMPOSITOR_SET_LOOK)
                compositor_cursor_look_read();
        if (mask & COMPOSITOR_SET_THEME)
                compositor_theme_core_read();
        if (mask & COMPOSITOR_SET_SCROLL)
                compositor_scroll_read();
        if (mask & COMPOSITOR_SET_VRR)
                compositor_vrr_keep();
        if (mask & COMPOSITOR_SET_INPUT)
        {
                char words[7][16];

                compositor_setting_read_group(COMPOSITOR_SET_INPUT, words, 7);
                compositor_input_settings_set(words[0], words[1], words[2], words[3], words[4], words[5], words[6]);
        }
        if (mask & COMPOSITOR_SET_TASKBAR)
                compositor_taskbar_settings_read();
        if (mask & COMPOSITOR_SET_TOUCH)
                compositor_touch_settings_read();
        if (mask & COMPOSITOR_SET_PREDICT)
        {
                long value = 0;

                compositor_setting_num(SETTING_PREDICT_TOUCH_PATH, &value);
                compositor_predict_set(COMPOSITOR_PREDICT_TOUCH, value == 0);
                compositor_predict_set(COMPOSITOR_PREDICT_PEN, value == 0);
        }
        if (mask & COMPOSITOR_SET_HAND)
        {
                char words[5][16];

                compositor_setting_read_group(COMPOSITOR_SET_HAND, words, 5);
                compositor_hand_set(words[0], words[1], words[2], words[3], words[4]);
        }
        if (mask & COMPOSITOR_SET_OSK)
                compositor_osk_setting_read();
        if (mask & COMPOSITOR_SET_ACCESS)
                compositor_access_settings_read();
        if (mask & COMPOSITOR_SET_MOBILE)
                compositor_mobile_settings(), compositor_powerkey_apply();
        if (mask & COMPOSITOR_SET_SENSE)
                compositor_sense_settings();
        if (mask & COMPOSITOR_SET_DISPLAYS)
                compositor_modes_forget(), compositor_space_retake();
}

// Reload only the setting group(s) affected by changed_name (or all non-display groups when changed_name is null).
static void compositor_settings_sync(const char *changed_name)
{
        compositor_settings_apply(compositor_setting_mask(changed_name));
}

static void icons_heard(int wd, const char *name); // ui/icons.c: the desktop's icons, their folder's watch and the names they read

// What appeared in /dev/input since the last look: a name that is eventN is a device;
// and a keyboard written in /root is a layout that was changed.
static void compositor_inputs_watch(void)
{
        for (;;)
        {
                // struct inotify_event: wd, mask, cookie, len, and len bytes of name.
                unsigned int buffer[72]; // one event with the longest name: 16 bytes, and NAME_MAX + 1 after them
                long got = compositor_call(syscall(read), (positive)compositor.watch, (positive)buffer,
                                           sizeof(buffer), 0, 0, 0);

                for (long at = 0; at + 16 <= got;)
                {
                        const p8 *entry = (const p8 *)buffer + at;
                        int wd = 0;
                        unsigned int length = 0, number = 0;
                        const char *name = (const char *)(entry + 16);

                        memory_copy(address_of wd, entry, 4);
                        memory_copy(address_of length, entry + 12, 4);
                        if (at + 16 + (long)length > got)
                                break;
                        icons_heard(wd, length && name[length - 1] == '\0' ? name : "");
                        if (!length || name[length - 1] != '\0')
                        {
                                at += 16 + (long)length;
                                continue;
                        }

                        // Dispatch strictly by watch descriptor: /root (1), /run/moonwater (2), /dev/input (0).
                        if (compositor_watch_wd[1] >= 0 && wd == compositor_watch_wd[1])
                        {
                                // Canvas's word for which mode a screen is driven at (moonwater canvas modes, kept after the kernel took
                                // it): the screens taken again at it, every size refused before asked again (compositor_modes_pick).
                                if (string_equals((string_address)name, (string_address)COMPOSITOR_MODES_KEPT + sizeof("/root/") - 1))
                                {
                                        compositor_modes_forget();
                                        compositor_space_retake();
                                }
                                else if (compositor_setting_mask(name))
                                        compositor_settings_sync(name);
                                else if (length > 8 && !string_compare_max((string_address)name, (string_address) "keyboard", 8) && !name[8] &&
                                         !compositor.layout_given)
                                        compositor_layout_read();
                        }
                        else if (compositor_watch_wd[2] >= 0 && wd == compositor_watch_wd[2])
                        {
                                if (string_equals((string_address)name, (string_address)COMPOSITOR_DARK_FILE + sizeof("/run/moonwater/") - 1))
                                        compositor_dark_look();
                                //      What the command asks of each Scene's wallpaper (wallpaper.c), a file of its own in /run/moonwater.
                                else if (compositor_wall_ask_name(name))
                                        compositor_walls_asks();
                                //      The rules' chords, written again at every load of the rules: read again, so a chord a load
                                //      added is heard without the compositor starting again.
                                else if (string_equals((string_address)name, (string_address) "keys"))
                                        compositor_keys_read();
                        }
                        else if (compositor_watch_wd[0] >= 0 && wd == compositor_watch_wd[0])
                        {
                                if (length > 5 && name[0] == 'e' && name[1] == 'v' && name[2] == 'e' &&
                                    name[3] == 'n' && name[4] == 't')
                                {
                                        for (unsigned int digit = 5; digit < length && name[digit] >= '0' &&
                                                                     name[digit] <= '9' && number < 1000;
                                             digit++)
                                                number = number * 10 + (unsigned int)(name[digit] - '0');
                                        compositor_input_add(number);
                                }
                        }

                        at += 16 + (long)length;
                }

                if (got <= 0)
                        return;
        }
}

/*
        /root read again, whole, at SIGUSR1: the desktop is started before the machine's disks are known (the rover
        runner starts the compositor ahead of boot's verdict), on the image's own /root, and a disk taken after that is
        another directory bound over the name, which the watch on the first hears nothing of. The runner sends the signal
        at a disk's verdict (rover_runner_verdict): the name is watched again and every setting the start read from it is read as a change of its
        file would have it read, the screens laid again by the disk's displays and arrangement. What the disk does not
        say stays as the first frame had it, so a disk with no settings of its own changes nothing on the screen. All
        on the loop's thread, as the watch's own reads are.
*/
static void compositor_root_again(void)
{
        if (compositor.watch >= 0)
        {
                int wd = (int)compositor_call(syscall(inotify_add_watch), (positive)compositor.watch, (positive) "/root",
                                              COMPOSITOR_IN_CLOSE_WRITE | COMPOSITOR_IN_MOVED_TO | COMPOSITOR_IN_CREATE,
                                              0, 0, 0);
                if (wd >= 0)
                        compositor_watch_wd[1] = wd;
        }
        compositor_settings_sync(null);
        if (!compositor.layout_given)
                compositor_layout_read();
        compositor_space_retake();
}

/*
        An event into a row's columns. The compositor writes head and the
        program tail, and a full ring keeps what came first; a motion behind
        a motion the program has not read yet replaces it. tail is the
        program's, so it is read once and only believed as far as the ring
        is long. Whether it was put in the ring, or joined to the one before.

        A wheel behind a wheel the program has not read, turned the same way
        round its axis, is added to it once the program is half a ring
        behind: a swipe is sixty to a hundred and fifty events a second, a
        wheel that reports in 120ths sends eight to a notch, and a program
        that is busy for a moment had the rest of the swipe cut off where the
        ring filled. A program takes an event's number and leaves 0 where it
        was (windows_event), so a turn is added only to a number that is
        still there, in one compare and swap: one the program takes before
        the add is not added to, and the turn goes in an event of its own,
        and one it takes after has the turn in it. Below half a ring every
        turn is an event of its own, as it always was; and an event holds at
        most COMPOSITOR_WHEEL_JOIN, since a program bounds what one event may
        do (a terminal scrolls a screen at most).
*/
static void compositor_clip_gesture(int row);

// The device stamp (CLOCK_MONOTONIC ns) of the device event being read, which the events posted for it carry (window_event.when);
// 0 for an event the device did not make (a timer's, a key of the loop's own). compositor_input_read sets it for each event.
static unsigned long long compositor_stamp_now;

// Whether the left button is down on a keyboard window (WINDOW_KEYBOARD): its key requests are read while it is (compositor_osk_read).
static unsigned char *compositor_osk_held;

static int compositor_post_now(int row, unsigned int type, unsigned int flags, int a, int b, int physical);

/*
        A button or a key let go that a full ring dropped is owed to its window: the window would hold the press for good (a thumb held, a
        pull never let go, a drag of its own, a key repeating or a modifier held on every key after it) with no release to come. It is posted
        again before the next thing the row is sent and at each pass of the loop (compositor_owed_pass), the buttons first and then the keys,
        with the flags it was dropped with (a key's character none, as compositor_keys_release posts it).
*/
#define COMPOSITOR_OWED_CAP 64u
struct compositor_owed_item
{
        int row;
        unsigned int type;
        unsigned int flags;
        int code;
        unsigned char physical;
};
static struct compositor_owed_item compositor_owed_q[COMPOSITOR_OWED_CAP];
static unsigned int compositor_owed_n;
static unsigned int compositor_owed_dropped; // releases the full queue did not keep (each one is also said to the kernel log)

static void compositor_owed_reset(void)
{
        compositor_owed_n = 0;
}

static void compositor_owed_add(int row, unsigned int type, unsigned int flags, int code, int physical)
{
        for (unsigned int at = 0; at < compositor_owed_n; at++)
                if (compositor_owed_q[at].row == row && compositor_owed_q[at].type == type && compositor_owed_q[at].code == code)
                {
                        compositor_owed_q[at].flags = flags;
                        compositor_owed_q[at].physical = (unsigned char)(physical != 0);
                        return;
                }
        if (compositor_owed_n < COMPOSITOR_OWED_CAP)
                compositor_owed_q[compositor_owed_n++] = (struct compositor_owed_item){
                        .row = row, .type = type, .flags = flags, .code = code, .physical = (unsigned char)(physical != 0)
                };
        else
        {
                // The queue is full: this release is not kept, so its window keeps the press until its next key or button. Said, and counted.
                compositor_owed_dropped++;
                compositor_kmsg((string_address) "compositor: a button or key release is not kept, the owed queue is full, row ", (positive)row,
                                (string_address) "");
        }
}

static void compositor_owed_flush(int row)
{
        unsigned int kept = 0;
        int blocked = 0;

        if (row < 0 || !compositor_owed_n)
                return;
        for (int pass = 0; pass < 2 && !blocked; pass++)
        {
                unsigned int want = pass == 0 ? WINDOW_EVENT_BUTTON : WINDOW_EVENT_KEY;

                for (unsigned int at = 0; at < compositor_owed_n; at++)
                {
                        struct compositor_owed_item *item = &compositor_owed_q[at];

                        if (item->row != row || item->type != want)
                                continue;
                        if (!compositor_post_now(row, item->type, item->flags, item->code, 0, item->physical))
                        {
                                blocked = 1;
                                break;
                        }
                        item->row = -1;
                }
        }
        for (unsigned int at = 0; at < compositor_owed_n; at++)
                if (compositor_owed_q[at].row >= 0)
                        compositor_owed_q[kept++] = compositor_owed_q[at];
        compositor_owed_n = kept;
}

static int compositor_post(int row, unsigned int type, unsigned int flags, int a, int b)
{
        int posted;

        if (row < 0)
                return 0;
        if (compositor_input_overrides &&
            (type == WINDOW_EVENT_MOTION || type == WINDOW_EVENT_BUTTON || type == WINDOW_EVENT_WHEEL) &&
            compositor_input_override_pointer(row, type, flags, a, b))
                return 1;
        compositor_owed_flush(row);
        posted = compositor_post_now(row, type, flags, a, b, compositor_post_physical);
        if (!posted && !(flags & WINDOW_KEY_DOWN) &&
            ((type == WINDOW_EVENT_BUTTON && (unsigned int)a - COMPOSITOR_BTN_LEFT < 8) ||
             (type == WINDOW_EVENT_KEY && (unsigned int)a < 256)))
                compositor_owed_add(row, type, flags, a, compositor_post_physical);
        return posted;
}

// A row gone owes nothing: what it was owed was the program's that is gone, not the next one's.
static void compositor_owed_drop(int row)
{
        unsigned int kept = 0;

        for (unsigned int at = 0; at < compositor_owed_n; at++)
                if (compositor_owed_q[at].row != row)
                        compositor_owed_q[kept++] = compositor_owed_q[at];
        compositor_owed_n = kept;
}

// What every row is owed, tried again: a program that has caught up takes the release that did not fit.
static void compositor_owed_pass(void)
{
        int seen[COMPOSITOR_OWED_CAP];
        unsigned int count = 0;

        if (!compositor_owed_n)
                return;
        for (unsigned int at = 0; at < compositor_owed_n; at++)
        {
                int row = compositor_owed_q[at].row;
                unsigned int dup = 0;

                for (unsigned int j = 0; j < count; j++)
                        if (seen[j] == row)
                                dup = 1;
                if (!dup)
                        seen[count++] = row;
        }
        for (unsigned int j = 0; j < count; j++)
                compositor_owed_flush(seen[j]);
}

static int compositor_post_now(int row, unsigned int type, unsigned int flags, int a, int b, int physical)
{
        struct windows *table = compositor.table;
        unsigned int head, used, last;

        if (row < 0)
                return 0;
        if (type == WINDOW_EVENT_BUTTON && a == COMPOSITOR_BTN_LEFT)
                compositor_osk_held[row] = (flags & WINDOW_KEY_DOWN) != 0;
        // A key pressed or a button pressed or let go is the person's: the clipboard lets the row copy and paste for a while.
        if ((type == WINDOW_EVENT_KEY && (flags & WINDOW_KEY_DOWN) && !(flags & WINDOW_KEY_REPEAT)) || type == WINDOW_EVENT_BUTTON)
                compositor_clip_gesture(row);

        // What a finger did says so: a program may scroll what a finger drags where a mouse would select.
        if (compositor.touching && type != WINDOW_EVENT_KEY)
                flags |= WINDOW_KEY_TOUCH;
        // A lead taken away is a place and no step of the hand's (WINDOW_KEY_SETTLE).
        if (compositor.retracting && type == WINDOW_EVENT_MOTION)
                flags |= WINDOW_KEY_SETTLE;
        // The right button of a long press says so, which a program may take as its own (WINDOW_KEY_HOLD).
        if (compositor.touch.holding && type == WINDOW_EVENT_BUTTON)
                flags |= WINDOW_KEY_HOLD;
        // Not read from a device found to be the machine's own, by the device's read itself: marked (WINDOW_EVENT_VIRTUAL). A pinch has no
        // such bit (it is its WINDOW_PINCH_END), and no event of another type is marked.
        if (!physical &&
            (type == WINDOW_EVENT_KEY || type == WINDOW_EVENT_BUTTON || type == WINDOW_EVENT_MOTION || type == WINDOW_EVENT_WHEEL))
                flags |= WINDOW_EVENT_VIRTUAL;
        head = table->event_head[row];
        used = head - __atomic_load_n(&table->event_tail[row], __ATOMIC_ACQUIRE);
        last = (head - 1) % WINDOWS_EVENTS;
        rows_add(&compositor.woken, row);

        if (type == WINDOW_EVENT_WHEEL && used >= WINDOWS_EVENTS / 2 && used <= WINDOWS_EVENTS &&
            table->event_type[row][last] == WINDOW_EVENT_WHEEL && table->event_b[row][last] == b &&
            table->event_flags[row][last] == flags)
        {
                int held = __atomic_load_n(&table->event_a[row][last], __ATOMIC_ACQUIRE);

                if (held && (held < 0) == (a < 0) && (long)held + a <= COMPOSITOR_WHEEL_JOIN &&
                    (long)held + a >= -COMPOSITOR_WHEEL_JOIN &&
                    __atomic_compare_exchange_n(&table->event_a[row][last], &held, held + a, 0, __ATOMIC_ACQ_REL,
                                                __ATOMIC_ACQUIRE))
                {
                        table->event_when[row][last] = compositor_stamp_now;
                        return 1;
                }
        }

        // The record in the row's ring (ring_post, src/lib.c): a motion over the last unread motion, so a program that is behind
        // has one place to catch up to; else in the cell after the last, the head stored once the cell is whole; and nothing
        // when the ring is full, which the program's tail may say whatever is true.
        {
                const address_any ring[7] = {table->event_type[row], table->event_flags[row], table->event_a[row], table->event_b[row],
                                             table->event_when[row], &table->event_head[row], &table->event_tail[row]};
                const p64 record[3] = {compositor_stamp_now, (p64)(unsigned int)a | (p64)(unsigned int)b << 32,
                                       (p64)(unsigned short)type | (p64)(unsigned short)flags << 16};

                return (int)ring_post(ring, WINDOWS_EVENTS, record, type == WINDOW_EVENT_MOTION);
        }
}

/*
        The doors' threads. Every read, write and open of a pipe takes the pipe's lock first, whatever O_NONBLOCK says,
        and poll takes none: a process with an end of one of the compositor's FIFOs can hold that lock for as long as it
        likes (a splice into the pipe from a socket that has nothing to say holds it while it waits, and one out of it into
        a socket that is full), and no signal frees the one that waits for it. So the loop makes no read, write or open of
        a door, a wake, the clipboard's door or keys.fire: it polls the doors (no lock), takes what a knock says from the
        table at once, and hands the pipe's work to the doors' threads -- the knock's bytes drained, a closed door opened
        again, a wake's byte written, the clipboard's door drained and keys.fire's lines said (the misc slot, past the
        rows) -- which may wait on a held lock with nothing else waiting for it. The threads are a few, not one a row: a slot
        asked of is queued (a bit of its own in queued, its asks in asked with COMPOSITOR_DOOR_QUEUED), the eventfd kick
        counts the slots queued (a semaphore: each count wakes one thread), and a thread takes a slot whole, so no two work
        one door; when every thread is in a slot's work (a lock held on each) and another is asked, one more thread is
        started, so a held lock never waits for another. COMPOSITOR_DOOR_THREADS start with the doors. A door is not polled
        while a thread has it, and the thread says it is done through an eventfd the loop polls: the row is read again then
        (a knock that came before the drain is taken), and a row whose door closed is let go once its new door is open, so a
        program that takes the row finds a door to open. With no thread (none could be made, or a check's compositor) it is
        done on the loop.
*/
#define COMPOSITOR_DOOR_DRAIN 1u
#define COMPOSITOR_DOOR_REOPEN 2u
#define COMPOSITOR_DOOR_WAKE 4u
#define COMPOSITOR_DOOR_LINES 8u
#define COMPOSITOR_DOOR_QUEUED 0x80000000u // the slot is in the queue or in a thread's work
#define COMPOSITOR_DOOR_MISC WINDOWS // the clipboard's door and keys.fire
#define COMPOSITOR_DOOR_LINE 34
#define COMPOSITOR_DOOR_THREADS 4

static struct
{
        unsigned int *asked;            // COMPOSITOR_DOOR_* asked of each slot (its row's, and the misc one's at WINDOWS)
        struct compositor_rows queued;  // the slots waiting for a thread, a bit each
        int kick;                       // the eventfd the threads wait on, a count a slot queued (EFD_SEMAPHORE), or -1
        int threads, idle;              // the threads started, and those waiting for a slot
        struct compositor_rows busy;     // the slots whose door a thread has: not polled
        struct compositor_rows drained, reopened; // what the threads have done, for the loop to take
        int done;                       // the eventfd a thread knocks the loop with, or -1
        int clip;                       // the clipboard's door, as the threads have it
        char lines[16][COMPOSITOR_DOOR_LINE];
        unsigned int line_head, line_tail; // the lines for keys.fire, the loop's to add and the thread's to say
} compositor_doors = {.kick = -1, .done = -1};

static const char *compositor_keys_fire;
static int compositor_door_thread(void);

static void compositor_door_kick_fd(int fd)
{
        unsigned long one = 1;

        compositor_call(syscall(write), (positive)fd, (positive)&one, sizeof one, 0, 0, 0);
}

static int compositor_door_ask(unsigned int slot, unsigned int what)
{
        if (!compositor_doors.threads)
                return 0;
        if (__atomic_fetch_or(&compositor_doors.asked[slot], what | COMPOSITOR_DOOR_QUEUED, __ATOMIC_ACQ_REL) & COMPOSITOR_DOOR_QUEUED)
                return 1;
        rows_add_atomic(&compositor_doors.queued, slot);
        if (!__atomic_load_n(&compositor_doors.idle, __ATOMIC_ACQUIRE))
                compositor_door_thread();
        compositor_door_kick_fd(compositor_doors.kick);
        return 1;
}

static void compositor_door_drain(int handle)
{
        char bytes[64];

        for (int reads = 0; reads < 64 && system_read_once(handle, bytes, sizeof(bytes)) > 0; reads++)
                ;
}

static void compositor_door_told(struct compositor_rows *into, unsigned int slot)
{
        rows_add_atomic(into, slot);
        compositor_door_kick_fd(compositor_doors.done);
}

// A row's door opened again after its writer closed it (a FIFO's reader sees the hang-up for ever until it does): the loop's (compositor_door) and
// the door's thread's (compositor_door_row) one way of it.
static void compositor_door_reopen(unsigned int row)
{
        p8 name[48];

        windows_door_name((char *)name, row, 0);
        system_close(compositor.door[row]);
        __atomic_store_n(&compositor.door[row], (int)system_open_at(AT_FDCWD, name, FILE_READ | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW), __ATOMIC_RELEASE);
}

// A row's work: its wake written, its door drained, and its door opened again when it closed.
static void compositor_door_row(unsigned int row, unsigned int asked)
{
        char byte = 0;

        if (asked & COMPOSITOR_DOOR_WAKE)
                system_write_once(compositor.wake[row], &byte, 1);
        if (asked & (COMPOSITOR_DOOR_DRAIN | COMPOSITOR_DOOR_REOPEN))
                compositor_door_drain(compositor.door[row]);
        if (asked & COMPOSITOR_DOOR_REOPEN)
                compositor_door_reopen(row), compositor_door_told(&compositor_doors.reopened, row);
        else if (asked & COMPOSITOR_DOOR_DRAIN)
                compositor_door_told(&compositor_doors.drained, row);
}

// The misc slot's work: the lines for keys.fire said, each an open, a write and a close, and the clipboard's door drained.
static void compositor_door_misc(unsigned int asked)
{
        while (__atomic_load_n(&compositor_doors.line_tail, __ATOMIC_ACQUIRE) != __atomic_load_n(&compositor_doors.line_head, __ATOMIC_ACQUIRE))
        {
                const char *line = compositor_doors.lines[compositor_doors.line_tail % 16];
                bipolar handle = system_open_at(AT_FDCWD, (string_address)compositor_keys_fire, O_WRONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);

                if (handle >= 0)
                {
                        system_write_once(handle, line, string_length((string_address)line));
                        system_close(handle);
                }
                else // nothing reads keys.fire (the runner is not up): said, as the loop's own write says it
                        compositor_kmsg((string_address) "compositor: nothing reads /run/moonwater/keys.fire, error ", (positive)-handle,
                                        (string_address)line);
                __atomic_add_fetch(&compositor_doors.line_tail, 1u, __ATOMIC_RELEASE);
        }
        if (asked & COMPOSITOR_DOOR_DRAIN)
        {
                compositor_door_drain(compositor_doors.clip);
                compositor_door_told(&compositor_doors.drained, COMPOSITOR_DOOR_MISC);
        }
}

// A queued slot taken out of the queue, its bit cleared by this thread alone; -1 when there is none.
HOT static long compositor_door_next(void)
{
        return (long)prows_door_next(compositor_doors.queued.word, compositor_rows_words(), COMPOSITOR_ROW_WORDS - 1);
}

// A door thread: a kick is a slot queued; the slot taken whole, its asks worked until none is left, and it is let go.
static fn compositor_door_run(address_any context)
{
        (void)context;
        for (;;)
        {
                unsigned long count = 0;
                long slot;

                // The kick waits in its read (EFD_SEMAPHORE: a read takes one), so a slot queued wakes one thread.
                long got = compositor_call(syscall(read), (positive)compositor_doors.kick, (positive)&count, sizeof count, 0, 0, 0);

                if (got != (long)sizeof count)
                {
                        // A signal is retried. Any other failure (the kick is not an eventfd any more) ends this thread and takes it out of
                        // the counts: with no thread left, a row is worked on the loop (compositor_door_ask answers 0). Retrying it here
                        // spun a core for as long as the read kept failing.
                        if (got == -COMPOSITOR_EINTR)
                                continue;
                        __atomic_sub_fetch(&compositor_doors.idle, 1, __ATOMIC_ACQ_REL);
                        __atomic_sub_fetch(&compositor_doors.threads, 1, __ATOMIC_ACQ_REL);
                        return;
                }
                __atomic_sub_fetch(&compositor_doors.idle, 1, __ATOMIC_ACQ_REL);
                while ((slot = compositor_door_next()) >= 0)
                        for (;;)
                        {
                                unsigned int asked = __atomic_exchange_n(&compositor_doors.asked[slot], COMPOSITOR_DOOR_QUEUED, __ATOMIC_ACQ_REL) &
                                                     ~COMPOSITOR_DOOR_QUEUED, queued = COMPOSITOR_DOOR_QUEUED;

                                if (!asked)
                                {
                                        // Nothing more: the slot let go, unless an ask came between, which is worked now.
                                        if (__atomic_compare_exchange_n(&compositor_doors.asked[slot], &queued, 0u, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
                                                break;
                                        continue;
                                }
                                if (slot == COMPOSITOR_DOOR_MISC)
                                        compositor_door_misc(asked);
                                else
                                        compositor_door_row((unsigned int)slot, asked);
                        }
                __atomic_add_fetch(&compositor_doors.idle, 1, __ATOMIC_ACQ_REL);
        }
}

// One more door thread: 1 when it runs, 0 when the kernel made none (the slots are then worked by the threads there are, or the loop).
static int compositor_door_thread(void)
{
        if (compositor_doors.kick < 0)
                return 0;
        __atomic_add_fetch(&compositor_doors.idle, 1, __ATOMIC_ACQ_REL);
        if (!thread_start(compositor_door_run, null))
        {
                __atomic_sub_fetch(&compositor_doors.idle, 1, __ATOMIC_ACQ_REL);
                return 0;
        }
        __atomic_add_fetch(&compositor_doors.threads, 1, __ATOMIC_ACQ_REL);
        return 1;
}

// The threads, once the doors are open (clip, the clipboard's); with none, every slot is the loop's, as every slot was.
static void compositor_doors_start(int clip)
{
        compositor_doors.clip = clip;
        compositor_doors.done = (int)compositor_call(syscall(eventfd2), 0, 0x80000 | 0x800, 0, 0, 0, 0); // EFD_CLOEXEC | EFD_NONBLOCK
        if (compositor_doors.done < 0)
                return;
        compositor_wall_knock = compositor_doors.done; // the wallpaper's thread knocks with it too
        compositor_doors.kick = (int)compositor_call(syscall(eventfd2), 0, 0x80000 | 1, 0, 0, 0, 0); // EFD_CLOEXEC | EFD_SEMAPHORE
        for (int each = 0; each < COMPOSITOR_DOOR_THREADS; each++)
                compositor_door_thread();
}

// Every row that was given something in this pass is knocked on, once: its byte written by its thread, or here.
HOT static void compositor_knock(void)
{
        char byte = 0;

        if (!rows_any(&compositor.woken))
                return;
        for (int row = rows_next(&compositor.woken, 0); row >= 0; row = rows_next(&compositor.woken, row + 1))
                if (unlikely(!compositor_door_ask((unsigned int)row, COMPOSITOR_DOOR_WAKE)))
                        system_write_once(compositor.wake[row], &byte, 1);
        rows_none(&compositor.woken);
}

