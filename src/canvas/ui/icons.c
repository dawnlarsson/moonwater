/*
        The desktop's icons: the entries of the desktop folder as icons on the primary screen, under every window, as a person's desktop
        shows the files and folders put on it.

        The folder is $HOME/Desktop, beside the Downloads and Pictures Files has as places in the home (the session's home is /root). It
        is read again when its watch on the compositor's inotify says it changed (icons_heard, from session.c's dispatch), when it is
        made in the home, and when it is no longer the folder that was read (a disk bound over the home's name). The icons are laid by
        icons.h, in columns from the top at the edge the language starts from, in the room the taskbar leaves (manage.c's
        compositor_room), and painted with the kit's glass, its file symbols and its label type into one premultiplied picture, which the
        compositor lays over the wallpaper as the first frame of a present (present.c's present_build_frames), so every window is over
        them. Not on a screen showing a fullscreen Scene, whose ground is black, and not while the Scenes overview or a roll draws the
        desktop's ground itself.

        A press of the left button on one chooses it and takes the keys from the windows; a second press on it soon after, or Enter, opens
        it as Files opens a file (the open tool, /open: the person's app for its type, Files for a folder). The arrows move the choice
        down a column and across the columns, Home and End go to the first and the last, and Escape lets it go. A press on the bare desktop
        lets it go too.

        The compositor calls icons_frames, icons_press, icons_key and icons_heard, declared where it calls them. This file comes
        after the compositor in the program (src/sh/shell.c, and the terminal's checks), so all of the compositor is here to call.
*/

#include "icons.h"

#define ICONS_CELL_W 96 // an icon's tile, logical pixels: its symbol and its name under it
#define ICONS_CELL_H 84
#define ICONS_GLYPH 44 // its symbol's side
#define ICONS_PAD 6    // from the tile's edge to its symbol and its name
#define ICONS_MARGIN 16 // from the room's edges to the first icons
#define ICONS_RING 4   // room round the tiles in the picture for the focus ring
#ifndef ICONS_FOLDER
#define ICONS_FOLDER "Desktop" // in the home (the terminal's checks name one no home has, so their pictures have no icons)
#endif
#define ICONS_PATH 4096 // a path, as long as the kernel takes one
#define ICONS_LOOK_NS (2ull * 1000000000ull) // how often a present looks whether the folder is still the one read

// inotify's: what changes the folder's names, and the folder going.
#define ICONS_IN_ATTRIB 0x4u
#define ICONS_IN_MOVED_FROM 0x40u
#define ICONS_IN_MOVED_TO 0x80u
#define ICONS_IN_CREATE 0x100u
#define ICONS_IN_DELETE 0x200u
#define ICONS_IN_DELETE_SELF 0x400u
#define ICONS_IN_MOVE_SELF 0x800u
#define ICONS_IN_ONLYDIR 0x01000000u
#define ICONS_IN_MASK_ADD 0x20000000u // a folder that is one the compositor watches already keeps the compositor's events too

// What a look at a name says (statx's: its type and mode, its inode and its device), read by the compositor's own calls as its other
// looks are, so this builds where the shell's file routines are not (the terminal's checks).
struct icons_facts
{
        unsigned int mode, device_major, device_minor;
        unsigned long long inode;
};

#define ICONS_AT_SYMLINK_NOFOLLOW 0x100u
#define ICONS_AT_EMPTY_PATH 0x1000u

static int icons_stat(bipolar directory, const char *name, unsigned int flags, struct icons_facts *facts)
{
        p8 info[256];
        p16 mode = 0;

        memory_zero(facts, sizeof(*facts));
        if (compositor_call(syscall(statx), (positive)directory, (positive)name, flags, 0x103u, (positive)info, 0) != 0) // type, mode, inode
                return -1;
        memory_copy(&mode, info + 28, 2), memory_copy(&facts->inode, info + 32, 8);
        memory_copy(&facts->device_major, info + 136, 4), memory_copy(&facts->device_minor, info + 140, 4);
        facts->mode = mode;
        return 0;
}

struct icons_one
{
        unsigned int kind;  // UI_FILE_*, with UI_FILE_LINKED for a link
        unsigned int label; // its name as words (ui_label_foreign), at this place in icons_state.text
        unsigned int name;  // its name as the folder has it, or a drive's folder from /, at this place in icons_state.text
        unsigned char folder;
        unsigned char opens; // a folder or a plain file (icons_mode_opens): a device, a pipe or a socket is shown and never opened
};

static struct
{
        b32 begun;
        int wd;                         // the folder's watch, -1 for none
        struct icons_facts read;        // the folder as it was read (its device and inode)
        positive looked;                // when a present last looked whether it is still that folder
        char folder[ICONS_PATH];        // $HOME/Desktop
        struct icons_one *icon;         // the icons, in the order they are laid
        unsigned long icon_bytes;
        unsigned int count;
        char *text;                     // their labels and names, each ended by a NUL
        unsigned long text_bytes;
        unsigned int text_used;
        int *place;                     // the laid icons' top lefts, in the space
        unsigned long place_bytes;
        int laid, rows, relay;          // how many are laid, how many in a column; to be laid again
        b32 dirty;                      // to be read again at the next present
        int room[4], scale, rtl;        // what they were laid in
        int cell_w, cell_h;             // a tile, device pixels
        int picture[4];                 // the picture's place and size in the space: the tiles' box and the ring's room round it
        unsigned int *pixels;           // the picture, premultiplied, its rows on whole 64-byte lines
        unsigned long pixels_bytes;
        int painted[2];                 // its width and height as last painted
        unsigned int look;              // the theme, the accent and the scale it was painted in
        b32 stale;                      // to be painted again
        int chosen;                     // the icon chosen, -1 for none
        b32 keyed;                      // and it has the keys
        char chosen_name[ICONS_PATH];   // its name, so it stays chosen when the folder is read again
        struct ui_click click;          // the double press
} icons_state = {.wd = -1, .chosen = -1};

static struct ui icons_ui;

static inline const char *icons_text(unsigned int at) { return icons_state.text + at; }

// A copy of length bytes kept in the text, NUL-ended, its place answered; ~0u with no memory. foreign: written as words (ui_label_foreign).
static unsigned int icons_keep(const char *bytes, positive length, b32 foreign)
{
        positive room = foreign ? 3 * length + 1 : length + 1;
        unsigned int at = icons_state.text_used;
        void *p = icons_state.text;

        if (!mem_buf_grow(&p, &icons_state.text_bytes, (unsigned long)at + room, MEM_BUF_KEEP | MEM_BUF_GROW_2X))
                return ~0u;
        icons_state.text = (char *)p;
        if (foreign)
                length = ui_label_foreign(icons_state.text + at, room, (const p8 *)bytes, length);
        else
                memory_copy(icons_state.text + at, bytes, length), icons_state.text[at + length] = 0;
        icons_state.text_used = at + (unsigned int)length + 1;
        return at;
}

static void icons_add(const char *label, positive label_length, const char *name, positive name_length, unsigned int kind, b32 folder,
                      b32 opens)
{
        void *p = icons_state.icon;
        unsigned int shown, kept;

        if (!mem_buf_grow(&p, &icons_state.icon_bytes, (icons_state.count + 1ul) * sizeof(struct icons_one), MEM_BUF_KEEP | MEM_BUF_GROW_2X))
                return;
        icons_state.icon = (struct icons_one *)p;
        if ((shown = icons_keep(label, label_length, 1)) == ~0u || (kept = icons_keep(name, name_length, 0)) == ~0u)
                return;
        icons_state.icon[icons_state.count++] = (struct icons_one){kind, shown, kept, (unsigned char)(folder != 0), (unsigned char)(opens != 0)};
}

// The folder's icons sorted from first: folders, then files, each by name (icons.h's icons_before), a gap's sort.
static void icons_sort(unsigned int first)
{
        static const unsigned int gaps[] = {701, 301, 132, 57, 23, 10, 4, 1};
        struct icons_one *icon = icons_state.icon + first;
        unsigned int count = icons_state.count - first;

        for (unsigned int g = 0; g < sizeof(gaps) / sizeof(gaps[0]); g++)
                for (unsigned int at = gaps[g]; at < count; at++)
                {
                        struct icons_one held = icon[at];
                        unsigned int to = at;

                        for (; to >= gaps[g] && icons_before(held.folder, icons_text(held.name), icon[to - gaps[g]].folder,
                                                               icons_text(icon[to - gaps[g]].name));
                             to -= gaps[g])
                                icon[to] = icon[to - gaps[g]];
                        icon[to] = held;
                }
}

// The desktop folder's entries: each name shown, its kind by its name and its mode (a link's by what it points to, its arrow added).
static void icons_list_folder(void)
{
        p8 block[4096];
        bipolar handle, got;
        unsigned int first = icons_state.count;

        memory_zero(&icons_state.read, sizeof(icons_state.read));
        if (!icons_state.folder[0] || (handle = system_open_at(AT_FDCWD, (string_address)icons_state.folder, FILE_READ | O_DIRECTORY | O_CLOEXEC)) < 0)
                return;
        (void)icons_stat(handle, "", ICONS_AT_EMPTY_PATH, &icons_state.read);
        while ((got = system_call_3(syscall(getdents64), (positive)handle, (positive)block, sizeof(block))) > 0)
                for (bipolar at = 0; at < got;)
                {
                        const struct linux_dirent64 *record = (const struct linux_dirent64 *)(block + at);
                        const char *name = (const char *)record->d_name;
                        struct icons_facts facts;
                        unsigned int kind, linked;

                        at += record->d_reclen ? record->d_reclen : got;
                        if (!icons_name_shown(name) || icons_stat(handle, name, ICONS_AT_SYMLINK_NOFOLLOW, &facts) < 0)
                                continue;
                        linked = (facts.mode & 0170000u) == 0120000u;
                        if (linked && icons_stat(handle, name, 0, &facts) < 0)
                                facts.mode = 0100000u; // a link to nothing: a plain file's symbol, with the arrow
                        kind = (unsigned int)ui_file_kind(name, facts.mode) | (linked ? UI_FILE_LINKED : 0u);
                        icons_add(name, string_length((string_address)name), name, string_length((string_address)name), kind,
                                    (facts.mode & 0170000u) == 0040000u, icons_mode_opens(facts.mode));
                }
        system_close(handle);
        icons_sort(first);
}

// The icons read again, the one chosen kept by its name, and laid again at the next present.
static void icons_list(void)
{
        icons_state.count = icons_state.text_used = 0;
        icons_list_folder();
        icons_state.chosen = -1;
        for (unsigned int at = 0; icons_state.chosen_name[0] && at < icons_state.count; at++)
                if (string_equals((string_address)icons_text(icons_state.icon[at].name), (string_address)icons_state.chosen_name))
                        icons_state.chosen = (int)at;
        if (icons_state.chosen < 0)
                icons_state.chosen_name[0] = 0, icons_state.keyed = 0;
        icons_state.relay = 1, icons_state.stale = 1;
}

// The folder watched, again where it was watched before: a watch the compositor has of its own (the folder is one it watches) is never let go.
static void icons_watch(void)
{
        int shared = 0;

        for (unsigned int k = 0; k < sizeof(compositor_watch_wd) / sizeof(compositor_watch_wd[0]); k++)
                shared |= icons_state.wd >= 0 && icons_state.wd == compositor_watch_wd[k];
        if (icons_state.wd >= 0 && !shared && compositor.watch >= 0)
                (void)compositor_call(syscall(inotify_rm_watch), (positive)compositor.watch, (positive)icons_state.wd, 0, 0, 0, 0);
        icons_state.wd = -1;
        if (compositor.watch >= 0 && icons_state.folder[0])
        {
                long wd = compositor_call(syscall(inotify_add_watch), (positive)compositor.watch, (positive)icons_state.folder,
                                          ICONS_IN_ATTRIB | ICONS_IN_MOVED_FROM | ICONS_IN_MOVED_TO | ICONS_IN_CREATE | ICONS_IN_DELETE |
                                              ICONS_IN_DELETE_SELF | ICONS_IN_MOVE_SELF | ICONS_IN_ONLYDIR | ICONS_IN_MASK_ADD,
                                          0, 0, 0);
                icons_state.wd = wd >= 0 ? (int)wd : -1;
        }
}

// What the picture shows that is not the icons: the theme of the windows, their accent, and the scale.
static unsigned int icons_look(void)
{
        struct windows *table = compositor.table;
        unsigned int themed = table && table->themed;

        return (themed ? (table->theme * 16777619u) ^ (table->accent & 0xffffffu) : 0u) ^ ((unsigned int)icons_state.scale << 24);
}

// The picture's damage: where it was, so what it showed is composed again.
static void icons_damage(void)
{
        if (icons_state.picture[2] > 0 && icons_state.picture[3] > 0)
                compositor_damage(icons_state.picture[0], icons_state.picture[1], icons_state.picture[2], icons_state.picture[3]);
}

// The icons laid in the primary screen's room, again when the room, the scale, the reading side or the icons changed: the old picture's
// place and the new one's damaged.
static void icons_lay_out(void)
{
        unsigned int screens_count;
        const int (*screens)[4] = compositor_screens(&screens_count);
        int room[4], scale = compositor_output_scale(0) > 0 ? compositor_output_scale(0) : compositor.scale, rtl = language_rtl() != 0;
        int gap = UI_GAP2 * scale / 100, margin = ICONS_MARGIN * scale / 100, out = ICONS_RING * scale / 100, box[4], band_at = compositor.band_at;
        void *p = icons_state.place;

        compositor_room(screens[0], room); // (which walks the bands: the one a present is at is put back)
        compositor.band_at = band_at;
        if (!icons_state.relay && !memory_compare(room, icons_state.room, sizeof(room)) && scale == icons_state.scale && rtl == icons_state.rtl)
                return;
        icons_damage();
        memory_copy(icons_state.room, room, sizeof(room)), icons_state.scale = scale, icons_state.rtl = rtl, icons_state.relay = 0, icons_state.stale = 1;
        icons_state.cell_w = ICONS_CELL_W * scale / 100, icons_state.cell_h = ICONS_CELL_H * scale / 100;
        icons_state.laid = icons_state.rows = 0, memory_zero(icons_state.picture, sizeof(icons_state.picture));
        if (!icons_state.count || !mem_buf_grow(&p, &icons_state.place_bytes, 2ul * icons_state.count * sizeof(int), MEM_BUF_GROW_2X))
                return;
        icons_state.place = (int *)p;
        icons_state.laid = icons_lay(room, icons_state.cell_w, icons_state.cell_h, gap, margin, rtl, (int)icons_state.count, icons_state.place);
        icons_state.rows = icons_rows(room, icons_state.cell_h, gap, margin);
        if (!icons_state.laid)
                return;
        icons_box(icons_state.place, icons_state.laid, icons_state.cell_w, icons_state.cell_h, box);
        icons_state.picture[0] = box[0] - out, icons_state.picture[1] = box[1] - out, icons_state.picture[2] = box[2] + 2 * out, icons_state.picture[3] = box[3] + 2 * out;
        icons_damage();
}

// The icons painted into the picture: each a glass tile (the kit's glass mark's look), its file symbol and its name under it, the one
// chosen more solid with an accent line, and the focus ring round it while it has the keys.
static void icons_paint(void)
{
        struct windows *table = compositor.table;
        unsigned int themed = table && table->themed;
        int w = icons_state.picture[2], h = icons_state.picture[3], scale = icons_state.scale, cw = icons_state.cell_w, ch = icons_state.cell_h;
        int pad = ICONS_PAD * scale / 100, glyph = ICONS_GLYPH * scale / 100, radius = UI_RADIUS * scale / 100;
        unsigned long pitch = compositor_whole_lines(w);
        struct ui *ui = &icons_ui;
        struct ui_card_theme kept;
        void *p = icons_state.pixels;

        if (w <= 0 || h <= 0 || !mem_buf_grow(&p, &icons_state.pixels_bytes, pitch * (unsigned long)h * 4, MEM_BUF_GPU_FORGET))
                return;
        icons_state.pixels = (unsigned int *)p, icons_state.stale = 0, icons_state.look = icons_look(), icons_state.painted[0] = w, icons_state.painted[1] = h;
        memory_zero(icons_state.pixels, pitch * (unsigned long)h * 4);
        ui_card_theme_take(&kept, themed ? table->theme : UI_THEME_LIGHT, themed ? table->accent : UI_ACCENT_STANDARD);
        ui_card_ui(ui, icons_state.pixels, pitch, w, h, scale, compositor.engine, &compositor.face);
        for (int k = 0; k < icons_state.laid; k++)
        {
                const struct icons_one *icon = &icons_state.icon[k];
                int x = icons_state.place[2 * k] - icons_state.picture[0], y = icons_state.place[2 * k + 1] - icons_state.picture[1], chosen = k == icons_state.chosen;
                unsigned int glass = (ui_role(UI_SURFACE) & 0xffffffu) | (chosen ? 0xd0000000u : 0x99000000u);
                unsigned int rim = chosen ? (ui_role(UI_ACCENT_BRIGHT) & 0xffffffu) | 0xff000000u : (ui_role(UI_ON_SURFACE) & 0xffffffu) | 0x2e000000u;
                unsigned int ink = (ui_role(UI_ON_SURFACE) & 0xffffffu) | 0xff000000u;
                struct ui_box tile = {x * 256, y * 256, (x + cw) * 256, (y + ch) * 256, radius * 256, radius * 256};
                char extension[8], fitted[ICONS_PATH];

                ui_kit_fill(ui, &tile, glass, null);
                ui_kit_ring(ui, &tile, chosen ? 2 * ui_stroke(ui) : ui_stroke(ui), rim);
                ui_file_icon(ui, icon->kind, icon->folder ? null : ui_file_extension(icons_text(icon->name), extension, sizeof(extension)),
                             x + (cw - glyph) / 2, y + pad, glyph, ink);
                if (compositor.engine)
                {
                        string_address said = ui_fit(ui, (string_address)icons_text(icon->label), UI_LABEL_MEDIUM, cw - 2 * pad, fitted, sizeof(fitted));
                        int width = ui_kit_measure(ui, said, UI_LABEL_MEDIUM);

                        ui_kit_text(ui, x + (cw - width) / 2, ui_kit_baseline(ui, y + pad + glyph + pad / 2, UI_LABEL_MEDIUM), said, UI_LABEL_MEDIUM, ink, 0);
                }
                if (chosen && icons_state.keyed)
                {
                        struct ui_box ring = ui_kit_focus_outset(ui, tile);

                        ring.x0 = ring.x0 < 0 ? 0 : ring.x0, ring.y0 = ring.y0 < 0 ? 0 : ring.y0;
                        ring.x1 = ring.x1 > w * 256 ? w * 256 : ring.x1, ring.y1 = ring.y1 > h * 256 ? h * 256 : ring.y1;
                        ui_kit_focus_ring(ui, &ring);
                }
        }
        ui_card_theme_give(&kept);
}

static void icons_focus_moved(void *context, int was, int now);
static const struct compositor_row_hooks icons_hooks = {.focus = icons_focus_moved};

// The first present: the folder named, watched and read.
static void icons_begin(void)
{
        string_address home = getenv((string_address) "HOME");

        icons_state.begun = 1;
        if (!home || home[0] != '/' || !string_join((p8 *)icons_state.folder, sizeof(icons_state.folder), (string_address)home,
                                                    string_length(home) > 1 ? "/" : "", ICONS_FOLDER))
                string_copy_bounded((p8 *)icons_state.folder, (string_address) "/root/" ICONS_FOLDER, sizeof(icons_state.folder));
        (void)compositor_row_hooks_register(&icons_hooks);
        icons_watch();
        icons_state.dirty = 1;
}

// The icons to be read again at the next present, a burst of changes once: where they were drawn (or the primary screen, with none
// drawn) composed again, so that present comes.
static void icons_changed(void)
{
        unsigned int count;
        const int (*screens)[4] = compositor_screens(&count);

        if (icons_state.picture[2] > 0 && icons_state.picture[3] > 0)
                icons_damage();
        else if (!icons_state.dirty)
                compositor_damage(screens[0][0], screens[0][1], screens[0][2], screens[0][3]);
        icons_state.dirty = 1;
}

// Whether the folder is still the one read (a disk bound over the home's name after the start, the folder made or taken away while
// nothing watched it): looked at by a present at most every ICONS_LOOK_NS, and read and watched again when it is not.
static void icons_look_again(positive now)
{
        struct icons_facts facts;
        b32 here;

        if (now - icons_state.looked < ICONS_LOOK_NS)
                return;
        icons_state.looked = now;
        here = icons_stat(AT_FDCWD, icons_state.folder, 0, &facts) == 0 && (facts.mode & 0170000u) == 0040000u;
        if (here == (icons_state.read.inode != 0) &&
            (!here || (facts.inode == icons_state.read.inode && facts.device_major == icons_state.read.device_major && facts.device_minor == icons_state.read.device_minor)))
                return;
        icons_watch();
        icons_changed();
}

/*
        The icons' frame at frames[at], before every window's (present.c's present_build_frames): their picture over the wallpaper, blended,
        a frame of no row (as the roll's wallpaper is, rows[] past the rows). Answers how many frames it put: 0 or 1.
*/
static unsigned int icons_frames(struct compositor_frame *frames, unsigned int *rows, unsigned int at, unsigned int room)
{
        struct compositor_frame *frame = &frames[at];

        if (!icons_state.begun)
                icons_begin();
        if (at >= room || compositor_space_screen_fullscreen(0))
                return 0;
        icons_look_again(clock_monotonic_nanoseconds());
        if (icons_state.dirty)
                icons_state.dirty = 0, icons_list();
        if (!icons_state.count) // none: nothing laid, and nothing asked of the screens (where the last were drawn is composed already)
                return icons_state.laid = 0, memory_zero(icons_state.picture, sizeof(icons_state.picture)), 0;
        icons_lay_out();
        if (!icons_state.laid)
                return 0;
        if (icons_state.look != icons_look())
                icons_state.stale = 1;
        // Painted only while the card reads no picture; held, the last picture is laid where it is still the picture's size.
        if (icons_state.stale && !compositor_card_holds())
                icons_paint();
        if (!icons_state.pixels || icons_state.painted[0] != icons_state.picture[2] || icons_state.painted[1] != icons_state.picture[3])
                return 0;
        memory_zero(frame, sizeof(*frame));
        frame->x = icons_state.picture[0], frame->y = icons_state.picture[1], frame->width = icons_state.picture[2], frame->height = icons_state.picture[3];
        frame->scale = icons_state.scale, frame->pixels = icons_state.pixels, frame->pitch = compositor_whole_lines(icons_state.picture[2]);
        frame->blend = 1, frame->layer = 1;
        rows[at] = (unsigned int)COMPOSITOR_ROWS;
        return 1;
}

// One icon chosen (-1: none), with the keys or without, and painted so.
static void icons_choose(int at, b32 keyed)
{
        if (at == icons_state.chosen && (keyed != 0) == (icons_state.keyed != 0))
                return;
        icons_state.chosen = at >= 0 && at < icons_state.laid ? at : -1, icons_state.keyed = icons_state.chosen >= 0 && keyed, icons_state.stale = 1;
        if (icons_state.chosen >= 0)
                string_copy_bounded((p8 *)icons_state.chosen_name, (string_address)icons_text(icons_state.icon[icons_state.chosen].name), sizeof(icons_state.chosen_name));
        else
                icons_state.chosen_name[0] = 0;
        icons_damage();
}

// A window took the keys: the choice stays, without them.
static void icons_focus_moved(void *context, int was, int now)
{
        (void)context, (void)was;
        if (now >= 0 && icons_state.keyed)
                icons_choose(icons_state.chosen, 0);
}

// An icon opened as Files opens a file: by the open tool, with the person's app for its type (a folder's is Files).
static void icons_open(int at)
{
        char path[ICONS_PATH];
        string_address argv[4] = {(string_address) "/open", (string_address) "--", (string_address)path, null};
        const char *name;

        //      A device, a pipe or a socket in the folder (or a link to one) is an icon and nothing to open: the open tool opens its
        //      target to tell what it is, and Files hands it no such thing either.
        if (at < 0 || at >= (int)icons_state.count || !icons_state.icon[at].opens)
                return;
        name = icons_text(icons_state.icon[at].name);
        if (!(name[0] == '/' ? string_copy_bounded((p8 *)path, (string_address)name, sizeof(path)) < sizeof(path)
                             : string_join((p8 *)path, sizeof(path), (string_address)icons_state.folder, "/", (string_address)name)))
                return;
        (void)compositor_wall_start_program(argv);
}

// A press on the bare desktop (no window and no band under the hand, compositor_button): the left button on an icon chooses it and takes
// the keys, and a second press on it soon after opens it; anywhere else it lets the choice go. 1 when it was an icon's.
static int icons_press(unsigned int code, int x, int y)
{
        int at, again;

        if (code != COMPOSITOR_BTN_LEFT || !icons_state.begun)
                return 0;
        at = icons_at(icons_state.place, icons_state.laid, icons_state.cell_w, icons_state.cell_h, x, y);
        if (at < 0)
        {
                icons_choose(-1, 0);
                return 0;
        }
        //      Whether this place still holds the icon the press before chose (icons_press_again): asked before this press chooses.
        again = icons_press_again(at, icons_state.chosen);
        icons_choose(at, 1);
        compositor_focus(COMPOSITOR_NONE);
        if (ui_click_same(&icons_state.click, clock_monotonic_nanoseconds(), at) && again)
                icons_open(at);
        return 1;
}

// A key while an icon has the keys and no window does: Enter opens it, the arrows, Home and End choose another, Escape lets it go. A key with
// Ctrl, Alt or the logo, and any other key, goes on as it would. 1 when it was the desktop's (its release too).
static int icons_key(unsigned int code, int value, unsigned int modifiers)
{
        int next = icons_state.chosen;

        if (!icons_state.keyed || icons_state.chosen < 0 || (modifiers & (WINDOW_KEY_CONTROL | WINDOW_KEY_ALT | WINDOW_KEY_SUPER)))
                return 0;
        if (code == 28 || code == 96) // Enter, the keypad's Enter
                return value == 1 ? icons_open(icons_state.chosen), 1 : 1;
        if (code == CK_KEY_ESC)
                return value == 1 ? icons_choose(-1, 0), 1 : 1;
        if (code == CK_KEY_UP || code == CK_KEY_DOWN)
                next = icons_step(icons_state.chosen, icons_state.laid, icons_state.rows, 0, code == CK_KEY_UP ? -1 : 1, icons_state.rtl);
        else if (code == CK_KEY_LEFT || code == CK_KEY_RIGHT)
                next = icons_step(icons_state.chosen, icons_state.laid, icons_state.rows, code == CK_KEY_LEFT ? -1 : 1, 0, icons_state.rtl);
        else if (code == 102 || code == 107) // Home, End
                next = code == 102 ? 0 : icons_state.laid - 1;
        else
                return 0;
        if (value && next >= 0)
                icons_choose(next, 1);
        return 1;
}

/*
        An event of the compositor's inotify (session.c's compositor_inputs_watch, name "" for one of none): the folder's watch, whatever
        it says (a name come, gone or renamed, a mode changed, the folder itself gone), and the folder made in the home (/root's watch).
*/
static void icons_heard(int wd, const char *name)
{
        if (!icons_state.begun || wd < 0)
                return;
        if (wd == icons_state.wd)
                icons_changed();
        else if (wd == compositor_watch_wd[1] && name && string_equals((string_address)name, (string_address)ICONS_FOLDER) &&
                 string_equals((string_address)icons_state.folder, (string_address) "/root/" ICONS_FOLDER))
                icons_watch(), icons_changed();
}
