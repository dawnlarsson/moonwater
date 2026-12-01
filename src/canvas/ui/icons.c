/*
        The desktop's icons: the entries of the desktop folder as icons on the primary screen, under every window, as a person's desktop
        shows the files and folders put on it.

        The folder is $HOME/Desktop, beside the Downloads and Pictures Files has as places in the home (the session's home is /root, so
        the folder is /root/Desktop). It is read again when its watch on the compositor's inotify says it changed (icons_heard, from
        session.c's dispatch), when it is made in the home, and when it is no longer the folder that was read (a disk bound over the home's
        name). A symbolic link in it is an icon with the link's own name (lstat tells it from its target), drawn and opened by what it
        points to: a link to a folder is a folder Files opens, a link to a file opens that file, and a link to nothing is dimmed, says
        missing, and opens nothing (icons.h's icons_entry). What a link points to is never read for the desktop: a link to a folder is one
        icon. The icons are laid by icons.h on the grid of cells of the room the taskbar leaves (manage.c's compositor_room), each at the
        cell a person put it (the layout file, $HOME/desktop.layout: icons.h says its words) or else the next free cell, and painted with
        the kit's glass, its file symbols and its label type into one premultiplied picture, which the compositor lays over the
        wallpaper as the first frame of a present (present.c's present_build_frames), so every window is over them. Not on a screen
        showing a fullscreen Scene, whose ground is black, and not while the Scenes overview or a roll draws the desktop's ground itself.

        A press of the left button on one chooses it and takes the keys from the windows; a second press on it soon after, or Enter, opens
        it as Files opens a file (the open tool, /open: the person's app for its type, Files for a folder). The arrows move the choice
        to the nearest icon that way, Home and End go to the first and the last cell's, and Escape lets it go. A press on the bare desktop
        lets it go too. A press held and moved drags the icon (the drag engine's hooks in manage.c: icons_dragging, icons_drag_move and
        icons_drag_release); let go on a free cell it is put there and every laid icon's place is written to the layout file, let go on
        the taskbar, over a window, off the room or on another icon it goes back. The layout file is read at the start and at every
        reading of the folder, and written only by a move and by a shortcut let go on the desktop; a file this desktop cannot read is said
        once and left as it is.

        A shortcut is a symbolic link in the folder, never a copy (icons_shortcut, icons.h's icons_link_make): made by a drag of files from
        Files let go on the desktop (icons_drop_over and icons_drop, through the drag engine), by the desktop menu's New shortcut (Files'
        picker, files -pick shortcut) and by Files' Make a desktop shortcut. Never to what is not there, never over a file or a folder, and
        over a link of that name only when the person asks again.

        The compositor calls icons_frames, icons_press, icons_key, icons_heard and the drag engine's hooks, declared where it calls them,
        and Files calls icons_shortcut. This file comes after the compositor and Files in the program (src/sh/shell.c, and the terminal's
        checks), so all of the compositor is here to call.
*/

#include "icons.h"

#define ICONS_CELL_W 96 // an icon's tile, logical pixels: its symbol and its name under it
#define ICONS_CELL_H 84
#define ICONS_GLYPH 44 // its symbol's side
#define ICONS_PAD 6    // from the tile's edge to its symbol and its name
#define ICONS_LINE 16  // a line of its words (the kit's label, 12/16)
#define ICONS_MARGIN 16 // from the room's edges to the first icons
#define ICONS_RING 4   // room round the tiles in the picture for the focus ring
#ifndef ICONS_FOLDER
#define ICONS_FOLDER "Desktop" // in the home (the terminal's checks name one no home has, so their pictures have no icons)
#endif
#ifndef ICONS_LAYOUT_AT
#define ICONS_LAYOUT_AT ICONS_LAYOUT_FILE // the layout file, in the home (the terminal's checks name one no home has, as their folder)
#endif
#define ICONS_PATH 4096 // a path, as long as the kernel takes one
#define ICONS_LOOK_NS (2ull * 1000000000ull) // how often a present looks whether the folder is still the one read
#define ICONS_ASK_NS (60ull * 1000000000ull) // how long a shortcut asked about is replaced by the same drop again
#define ICONS_STAGE ".shortcut.new"           // a link being made over another of its name, in the folder (hidden: no icon)
#define ICONS_LAYOUT_LINE (12 + 3 * 255 + 3 * ICONS_PATH + 3) // the most bytes one place of the layout file is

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

// What a look at a name says (statx's: its type and mode, its inode and its device, its size and when it changed), read by the
// compositor's own calls as its other looks are, so this builds where the shell's file routines are not (the terminal's checks).
struct icons_facts
{
        unsigned int mode, device_major, device_minor;
        unsigned long long inode, size;
        long long changed;
};

#define ICONS_AT_SYMLINK_NOFOLLOW 0x100u
#define ICONS_AT_EMPTY_PATH 0x1000u

static int icons_stat(bipolar directory, const char *name, unsigned int flags, struct icons_facts *facts)
{
        p8 info[256];
        p16 mode = 0;

        memory_zero(facts, sizeof(*facts));
        // type, mode, inode, size and the time it changed
        if (compositor_call(syscall(statx), (positive)directory, (positive)name, flags, 0x343u, (positive)info, 0) != 0)
                return -1;
        memory_copy(&mode, info + 28, 2), memory_copy(&facts->inode, info + 32, 8), memory_copy(&facts->size, info + 40, 8);
        memory_copy(&facts->changed, info + 112, 8);
        memory_copy(&facts->device_major, info + 136, 4), memory_copy(&facts->device_minor, info + 140, 4);
        facts->mode = mode;
        return 0;
}

struct icons_one
{
        unsigned int kind;         // UI_FILE_*, with UI_FILE_LINKED for a link
        unsigned int label;        // its name as words (ui_label_foreign), at this place in icons_state.text
        unsigned int name;         // its name as the folder has it, or a drive's folder from /, at this place in icons_state.text
        unsigned int name_length;
        unsigned int target;       // a link's target as the link says it, at this place in icons_state.text
        unsigned int target_length; // 0 for an icon that is no link
        int want[2];               // the cell kept for it in the layout file (icons_match), -1 for none
        int cell;                  // its cell (icons_place): column * rows + row, -1 for none
        unsigned char folder;
        unsigned char opens;       // a folder or a plain file, a link's by its target (icons_entry): a device, a pipe or a socket is never opened
        unsigned char linked;      // a symbolic link
        unsigned char missing;     // a link to nothing: dimmed, said missing, never opened
};

static struct
{
        b32 begun;
        int wd;                         // the folder's watch, -1 for none
        struct icons_facts read;        // the folder as it was read (its device and inode)
        positive looked;                // when a present last looked whether it is still that folder
        char folder[ICONS_PATH];        // $HOME/Desktop
        char home[ICONS_PATH];          // the folder the layout file is in: $HOME
        char layout[ICONS_PATH];        // $HOME/desktop.layout
        struct icons_one *icon;         // the icons, the laid first, each in its order
        unsigned long icon_bytes;
        unsigned int count;
        char *text;                     // their labels, names and targets, each ended by a NUL
        unsigned long text_bytes;
        unsigned int text_used;
        int *place;                     // the laid icons' top lefts, in the space
        unsigned long place_bytes;
        int laid, rows, columns, relay; // how many are laid, the grid's rows and columns; to be laid again
        int *work;                      // icons_place's: two wants and a cell for each icon
        unsigned long work_bytes;
        unsigned char *taken;           // icons_place's: a byte a cell
        unsigned long taken_bytes;
        b32 dirty;                      // to be read again at the next present
        int room[4], scale, rtl;        // what they were laid in
        int cell_w, cell_h, gap, margin; // a tile and the grid's gap and margin, device pixels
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
        // The layout file as read: its bytes, the places it keeps (their names and targets decoded into kept), and what it was.
        char *file, *kept;
        unsigned long file_bytes, kept_bytes;
        struct icons_saved *saved;
        unsigned long saved_bytes;
        long saved_count;
        struct icons_key *keys;         // icons_match's: an icon's keys, then a saved place's
        unsigned long keys_bytes;
        struct icons_facts warned;      // the layout file last said to be none, so it is said once
        // The drag of the chosen icon: held by the left button, moved past the slop, and its ghost at the hand.
        b32 held, moved;
        int press[2], grab[2];          // where the press was, and from the tile's top left
        int ghost[4];                   // the ghost's place and size in the space, w 0 for none
        unsigned int *ghost_pixels;
        unsigned long ghost_bytes;
        // A shortcut let go on the desktop that was asked about: the same let go again soon replaces it.
        char asked[ICONS_PATH];
        positive asked_at;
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

static void icons_add(const char *name, positive name_length, const char *target, positive target_length, unsigned int kind, struct icons_kind is)
{
        void *p = icons_state.icon;
        unsigned int shown, kept, pointed = 0;

        if (!mem_buf_grow(&p, &icons_state.icon_bytes, (icons_state.count + 1ul) * sizeof(struct icons_one), MEM_BUF_KEEP | MEM_BUF_GROW_2X))
                return;
        icons_state.icon = (struct icons_one *)p;
        if ((shown = icons_keep(name, name_length, 1)) == ~0u || (kept = icons_keep(name, name_length, 0)) == ~0u ||
            (target_length && (pointed = icons_keep(target, target_length, 0)) == ~0u))
                return;
        icons_state.icon[icons_state.count++] = (struct icons_one){kind,    shown,  kept, (unsigned int)name_length, pointed, (unsigned int)target_length,
                                                                   {-1, -1}, -1,    is.folder, is.opens, is.linked, is.missing};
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

/*
        The desktop folder's entries: each name shown, looked at without following it (a link is told from its target so), a link looked
        at again through it for what it points to and read for what it says (its key in the layout file), its kind by icons_entry.
*/
static void icons_list_folder(void)
{
        p8 block[4096];
        char target[ICONS_PATH];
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
                        struct icons_facts own, facts;
                        struct icons_kind is;
                        long said = 0;
                        b32 linked, found;

                        at += record->d_reclen ? record->d_reclen : got;
                        if (!icons_name_shown(name) || icons_stat(handle, name, ICONS_AT_SYMLINK_NOFOLLOW, &own) < 0)
                                continue;
                        linked = (own.mode & 0170000u) == 0120000u;
                        found = !linked || icons_stat(handle, name, 0, &facts) == 0;
                        is = icons_entry(own.mode, found, linked ? facts.mode : own.mode);
                        if (linked && (said = compositor_call(syscall(readlinkat), (positive)handle, (positive)name, (positive)target, sizeof(target), 0, 0)) < 0)
                                said = 0;
                        icons_add(name, string_length((string_address)name), target, (positive)said,
                                  (unsigned int)ui_file_kind(name, is.mode) | (is.linked ? UI_FILE_LINKED : 0u), is);
                }
        system_close(handle);
        icons_sort(first);
}

/* ---- the layout file ---- */

// Room for count of each: false with no memory.
static b32 icons_room_for(void **p, unsigned long *bytes, unsigned long want)
{
        return mem_buf_grow(p, bytes, want ? want : 1, MEM_BUF_GROW_2X) != 0;
}

/*
        The layout file read (icons.h: ICONS_LAYOUT_FILE in the home): its places kept in icons_state.saved, none where there is no file.
        One that is not a plain file, not this desktop's version or not a layout file is none, and is said once (until it is another
        file); it is never written here.
*/
static void icons_layout_read(void)
{
        struct icons_facts facts = {0, 0, 0, 0, 0, 0}, now;
        bipolar handle;
        unsigned long got = 0, most = ((unsigned long)icons_state.count + 1024ul) * ICONS_LAYOUT_LINE;
        long count = 0;
        void *p;
        const char *why = null;

        icons_state.saved_count = 0;
        if ((handle = system_open_at(AT_FDCWD, (string_address)icons_state.layout, FILE_READ | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)) < 0)
        {
                if (handle != -2) // ENOENT: no file is no layout, and nothing to say
                        why = "cannot be opened (a link is not followed)";
        }
        else if (icons_stat(handle, "", ICONS_AT_EMPTY_PATH, &facts) < 0 || (facts.mode & 0170000u) != 0100000u)
                why = "is not a plain file";
        else if (facts.size > most)
                why = "is larger than any layout of these icons";
        else
        {
                p = icons_state.file;
                if (!icons_room_for(&p, &icons_state.file_bytes, (unsigned long)facts.size + 1))
                        why = "could not be read: no memory";
                icons_state.file = (char *)p;
                while (!why && got < facts.size)
                {
                        bipolar read = system_call_3(syscall(read), (positive)handle, (positive)(icons_state.file + got), (positive)(facts.size - got));

                        if (read <= 0)
                                break;
                        got += (unsigned long)read;
                }
                count = why ? 0 : icons_layout_parse(icons_state.file, got, null, null, 0);
                if (!why && count == ICONS_LAYOUT_OTHER)
                        why = "is of another version";
                else if (!why && count < 0)
                        why = "is not a layout file";
                p = icons_state.kept;
                if (!why && !icons_room_for(&p, &icons_state.kept_bytes, got))
                        why = "could not be read: no memory";
                icons_state.kept = (char *)p, p = icons_state.saved;
                if (!why && !icons_room_for(&p, &icons_state.saved_bytes, (unsigned long)count * sizeof(struct icons_saved)))
                        why = "could not be read: no memory";
                icons_state.saved = (struct icons_saved *)p;
                if (!why)
                        icons_state.saved_count = icons_layout_parse(icons_state.file, got, icons_state.kept, icons_state.saved, count);
        }
        if (handle >= 0)
                system_close(handle);
        if (!why)
                return (void)memory_zero(&icons_state.warned, sizeof(icons_state.warned));
        icons_state.saved_count = 0;
        // Said once: again only when the file is another (its mode, inode, size or time changed; one not opened is mode 1).
        now = handle >= 0 ? facts : (struct icons_facts){1, 0, 0, 0, 0, 0};
        if (icons_state.warned.mode && now.mode == icons_state.warned.mode && now.inode == icons_state.warned.inode && now.size == icons_state.warned.size &&
            now.changed == icons_state.warned.changed)
                return;
        icons_state.warned = now;
        string_format(log, "desktop: %s %s: the icons are laid on the grid, and the file is left as it is until an icon is moved\n",
                      (string_address)icons_state.layout, (string_address)why);
        log_flush();
}

/*
        The places kept for the icons (each one's want) from the layout file as read: by name, then a link by its target (icons_match).
        The icons are then laid again.
*/
static void icons_layout_take(void)
{
        unsigned long count = icons_state.count, saved = (unsigned long)icons_state.saved_count;
        void *p = icons_state.keys, *q = icons_state.work;
        struct icons_key *keys;

        for (unsigned long k = 0; k < count; k++)
                icons_state.icon[k].want[0] = icons_state.icon[k].want[1] = -1;
        if (!count || !saved || !icons_room_for(&p, &icons_state.keys_bytes, (count + saved) * sizeof(struct icons_key)) ||
            !icons_room_for(&q, &icons_state.work_bytes, (2 * count + 2 * saved) * sizeof(int) + saved))
                return (void)(icons_state.keys = (struct icons_key *)p, icons_state.work = (int *)q);
        icons_state.keys = keys = (struct icons_key *)p, icons_state.work = (int *)q;
        for (unsigned long k = 0; k < count; k++)
        {
                const struct icons_one *icon = &icons_state.icon[k];

                keys[k] = (struct icons_key){icons_text(icon->name), icon->name_length, icon->target_length ? icons_text(icon->target) : "", icon->target_length};
        }
        for (unsigned long e = 0; e < saved; e++)
        {
                const struct icons_saved *s = &icons_state.saved[e];

                keys[count + e] = (struct icons_key){icons_state.kept + s->name, s->name_length, icons_state.kept + s->target, s->target_length};
                icons_state.work[2 * count + 2 * e] = s->column, icons_state.work[2 * count + 2 * e + 1] = s->row;
        }
        icons_match(keys, (int)count, keys + count, icons_state.work + 2 * count, (int)saved, icons_state.work,
                    (unsigned char *)(icons_state.work + 2 * count + 2 * saved));
        for (unsigned long k = 0; k < count; k++)
                icons_state.icon[k].want[0] = icons_state.work[2 * k], icons_state.icon[k].want[1] = icons_state.work[2 * k + 1];
}

// The kernel's disk for icons.h: one folder, named by its path, opened when it is first needed (and made, for the desktop folder).
struct icons_folder_disk
{
        const char *path;
        bipolar handle;
};

static bipolar icons_disk_at(void *context, const char *name)
{
        struct icons_folder_disk *on = (struct icons_folder_disk *)context;

        return name && name[0] == '/' ? AT_FDCWD : on->handle;
}

static int icons_disk_look(void *context, const char *name, int follow, unsigned int *mode)
{
        struct icons_facts facts;
        bipolar at = icons_disk_at(context, name);

        if (at < 0 && at != AT_FDCWD)
                return -1;
        if (icons_stat(at, name, follow ? 0 : ICONS_AT_SYMLINK_NOFOLLOW, &facts) < 0)
                return -1;
        return *mode = facts.mode, 0;
}

static int icons_disk_make(void *context, const char *name)
{
        return (int)system_open_at_mode(icons_disk_at(context, name), (string_address)name, FILE_WRITE | FILE_EXCLUSIVE | O_NOFOLLOW | O_CLOEXEC, 0600);
}

static long icons_disk_write(void *context, int handle, const char *bytes, unsigned long length)
{
        (void)context;
        return (long)system_call_3(syscall(write), (positive)handle, (positive)bytes, (positive)length);
}

static int icons_disk_sync(void *context, int handle)
{
        bipolar on = handle >= 0 ? handle : ((struct icons_folder_disk *)context)->handle;

        return on >= 0 && system_call_1(syscall(fsync), (positive)on) == 0 ? 0 : -1;
}

static int icons_disk_close(void *context, int handle)
{
        (void)context;
        return system_close(handle) == 0 ? 0 : -1;
}

static int icons_disk_rename(void *context, const char *from, const char *to)
{
        bipolar at = ((struct icons_folder_disk *)context)->handle;

        return at >= 0 && system_rename_at(at, (string_address)from, at, (string_address)to, 0) >= 0 ? 0 : -1;
}

static int icons_disk_remove(void *context, const char *name)
{
        bipolar at = ((struct icons_folder_disk *)context)->handle;

        return at >= 0 && system_remove_at(at, (string_address)name, 0) >= 0 ? 0 : -1;
}

static int icons_disk_link(void *context, const char *target, const char *name)
{
        bipolar at = ((struct icons_folder_disk *)context)->handle;

        return at >= 0 && system_call_3(syscall(symlinkat), (positive)target, (positive)at, (positive)name) >= 0 ? 0 : -1;
}

static int icons_disk_folder(void *context)
{
        struct icons_folder_disk *on = (struct icons_folder_disk *)context;

        if (on->handle >= 0)
                return 0;
        (void)system_make_directory_at(AT_FDCWD, (string_address)on->path, 0755);
        on->handle = system_open_at(AT_FDCWD, (string_address)on->path, FILE_READ | O_DIRECTORY | O_CLOEXEC);
        return on->handle >= 0 ? 0 : -1;
}

static struct icons_disk icons_disk_of(struct icons_folder_disk *on, const char *path, b32 open)
{
        on->path = path, on->handle = open ? system_open_at(AT_FDCWD, (string_address)path, FILE_READ | O_DIRECTORY | O_CLOEXEC) : -1;
        return (struct icons_disk){on,
                                   icons_disk_look,
                                   icons_disk_make,
                                   icons_disk_write,
                                   icons_disk_sync,
                                   icons_disk_close,
                                   icons_disk_rename,
                                   icons_disk_remove,
                                   icons_disk_link,
                                   icons_disk_folder};
}

// The home's folder of a name ($HOME/NAME, else /root/NAME) into path: what the desktop and Files both name the folder and the file by.
static void icons_home_path(char *path, positive room, const char *name)
{
        string_address home = getenv((string_address) "HOME");

        if (!home || home[0] != '/' ||
            !string_join((p8 *)path, room, (string_address)home, string_length(home) > 1 ? "/" : "", (string_address)name))
                string_join((p8 *)path, room, (string_address) "/root/", (string_address)name, "");
}

/*
        Every laid icon's place written to the layout file, and each that has none laid but one kept (a smaller screen's), and the more
        given (a shortcut let go, not yet read): the file whole or not at all (icons_save). What is written is then the places kept, so
        a move stays where it was put when the disk said no (and is said). 1 when written.
*/
static int icons_layout_write(const struct icons_spot *more, int more_count)
{
        unsigned long count = icons_state.count, length;
        struct icons_spot *spot;
        struct icons_folder_disk home_disk;
        struct icons_disk disk;
        void *p = icons_state.keys, *q;
        int put = 0, written;

        if (!icons_room_for(&p, &icons_state.keys_bytes, (count + (unsigned long)more_count) * sizeof(struct icons_spot)))
                return 0;
        icons_state.keys = (struct icons_key *)p, spot = (struct icons_spot *)p;
        for (unsigned long k = 0; k < count; k++)
        {
                const struct icons_one *icon = &icons_state.icon[k];
                int column = icon->cell >= 0 && icons_state.rows ? icon->cell / icons_state.rows : icon->want[0];
                int row = icon->cell >= 0 && icons_state.rows ? icon->cell % icons_state.rows : icon->want[1];

                if (column >= 0 && row >= 0)
                        spot[put++] = (struct icons_spot){column, row, {icons_text(icon->name), icon->name_length,
                                                                        icon->target_length ? icons_text(icon->target) : "", icon->target_length}};
        }
        for (int k = 0; k < more_count; k++)
                spot[put++] = more[k];
        length = icons_layout_format(spot, put, null, 0), q = icons_state.file;
        if (!icons_room_for(&q, &icons_state.file_bytes, length + 1))
                return 0;
        icons_state.file = (char *)q;
        icons_layout_format(spot, put, icons_state.file, length);
        disk = icons_disk_of(&home_disk, icons_state.home, 1);
        written = home_disk.handle >= 0 && icons_save(&disk, ICONS_LAYOUT_AT, ICONS_LAYOUT_AT ".new", icons_state.file, length) == 0;
        if (home_disk.handle >= 0)
                system_close(home_disk.handle);
        if (!written)
                string_format(log, "desktop: %s could not be written: the icons stay where they are put until the folder is read again\n",
                              (string_address)icons_state.layout),
                    log_flush();
        // What was written is what is kept: read as the file is (its bytes are ours, so it is one).
        q = icons_state.kept;
        if (icons_room_for(&q, &icons_state.kept_bytes, length) && (icons_state.kept = (char *)q, 1))
        {
                long places = icons_layout_parse(icons_state.file, length, null, null, 0);

                q = icons_state.saved;
                if (places >= 0 && icons_room_for(&q, &icons_state.saved_bytes, (unsigned long)places * sizeof(struct icons_saved)))
                        icons_state.saved = (struct icons_saved *)q,
                        icons_state.saved_count = icons_layout_parse(icons_state.file, length, icons_state.kept, icons_state.saved, places);
                else
                        icons_state.saved = (struct icons_saved *)q;
        }
        icons_layout_take();
        icons_state.relay = 1, icons_state.stale = 1;
        return written;
}

// The icon of a name, -1 for none.
static int icons_named(const char *name)
{
        for (unsigned int at = 0; name && name[0] && at < icons_state.count; at++)
                if (string_equals((string_address)icons_text(icons_state.icon[at].name), (string_address)name))
                        return (int)at;
        return -1;
}

// The icons read again, and the layout file with them, the one chosen kept by its name, and laid again at the next present.
static void icons_list(void)
{
        icons_state.count = icons_state.text_used = 0;
        icons_list_folder();
        icons_layout_read();
        icons_layout_take();
        icons_state.chosen = icons_named(icons_state.chosen_name);
        if (icons_state.chosen < 0)
                icons_state.chosen_name[0] = 0, icons_state.keyed = 0, icons_state.held = icons_state.moved = 0;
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

// The room the icons are laid in: the primary screen's, less its taskbar, its scale and the way its language reads.
static void icons_room(int room[4], int *scale, int *rtl)
{
        unsigned int screens_count;
        const int (*screens)[4] = compositor_screens(&screens_count);
        int band_at = compositor.band_at;

        compositor_room(screens[0], room); // (which walks the bands: the one a present is at is put back)
        compositor.band_at = band_at;
        *scale = compositor_output_scale(0) > 0 ? compositor_output_scale(0) : compositor.scale, *rtl = language_rtl() != 0;
}

/*
        The icons laid in the primary screen's room, again when the room, the scale, the reading side or the icons changed: each at its
        cell (icons_place: its kept one where that is free and on the grid, else the next free one), the laid first, each in the order;
        the old picture's place and the new one's damaged.
*/
static void icons_lay_out(void)
{
        int room[4], scale, rtl, out, box[4], cells;
        void *p = icons_state.place, *q, *r = icons_state.taken;
        unsigned int count = icons_state.count, laid = 0;

        icons_room(room, &scale, &rtl);
        if (!icons_state.relay && !memory_compare(room, icons_state.room, sizeof(room)) && scale == icons_state.scale && rtl == icons_state.rtl)
                return;
        icons_damage();
        memory_copy(icons_state.room, room, sizeof(room)), icons_state.scale = scale, icons_state.rtl = rtl, icons_state.relay = 0, icons_state.stale = 1;
        icons_state.cell_w = ICONS_CELL_W * scale / 100, icons_state.cell_h = ICONS_CELL_H * scale / 100, out = ICONS_RING * scale / 100;
        icons_state.gap = UI_GAP2 * scale / 100, icons_state.margin = ICONS_MARGIN * scale / 100;
        icons_state.rows = icons_rows(room, icons_state.cell_h, icons_state.gap, icons_state.margin);
        icons_state.columns = icons_columns(room, icons_state.cell_w, icons_state.gap, icons_state.margin);
        icons_state.laid = 0, memory_zero(icons_state.picture, sizeof(icons_state.picture));
        cells = icons_state.rows * icons_state.columns;
        q = icons_state.work;
        if (!count || !mem_buf_grow(&p, &icons_state.place_bytes, 2ul * count * sizeof(int), MEM_BUF_GROW_2X) ||
            !icons_room_for(&q, &icons_state.work_bytes, 3ul * count * sizeof(int)) || !icons_room_for(&r, &icons_state.taken_bytes, (unsigned long)cells))
                return (void)(icons_state.place = (int *)p, icons_state.work = (int *)q, icons_state.taken = (unsigned char *)r);
        icons_state.place = (int *)p, icons_state.work = (int *)q, icons_state.taken = (unsigned char *)r;
        // In their order again (a laying before put the laid first), each its kept place, then each its cell.
        icons_sort(0);
        for (unsigned int k = 0; k < count; k++)
                icons_state.work[2 * k] = icons_state.icon[k].want[0], icons_state.work[2 * k + 1] = icons_state.icon[k].want[1];
        icons_place(icons_state.rows, icons_state.columns, (int)count, icons_state.work, icons_state.work + 2 * count, icons_state.taken);
        for (unsigned int k = 0; k < count; k++)
                icons_state.icon[k].cell = icons_state.work[2 * count + k];
        // The laid first, each in its order: the picture's places are theirs.
        for (unsigned int k = 0; k < count; k++)
                if (icons_state.icon[k].cell >= 0)
                {
                        struct icons_one held = icons_state.icon[k];

                        for (unsigned int to = k; to > laid; to--)
                                icons_state.icon[to] = icons_state.icon[to - 1];
                        icons_state.icon[laid++] = held;
                }
        icons_state.laid = (int)laid;
        icons_state.chosen = icons_named(icons_state.chosen_name);
        icons_state.chosen = icons_state.chosen < icons_state.laid ? icons_state.chosen : -1;
        for (unsigned int k = 0; k < laid; k++)
                icons_cell_place(room, icons_state.cell_w, icons_state.cell_h, icons_state.gap, icons_state.margin, rtl,
                                 icons_state.icon[k].cell / icons_state.rows, icons_state.icon[k].cell % icons_state.rows, icons_state.place + 2 * k);
        if (!icons_state.laid)
                return;
        icons_box(icons_state.place, icons_state.laid, icons_state.cell_w, icons_state.cell_h, box);
        icons_state.picture[0] = box[0] - out, icons_state.picture[1] = box[1] - out, icons_state.picture[2] = box[2] + 2 * out, icons_state.picture[3] = box[3] + 2 * out;
        icons_damage();
}

/*
        One icon's tile at x, y of a picture w by h: the kit's glass, its file symbol and its name under it; the one chosen more solid with
        an accent line, and the focus ring round it while it has the keys. dim (a link to nothing, or the icon a drag took away) halves its
        glass and its ink; a link to nothing has a smaller symbol and says missing over its name.
*/
static void icons_tile(struct ui *ui, const struct icons_one *icon, int x, int y, int chosen, int keyed, int dim, int w, int h)
{
        int scale = icons_state.scale, cw = icons_state.cell_w, ch = icons_state.cell_h, pad = ICONS_PAD * scale / 100;
        int glyph = ICONS_GLYPH * scale / 100, radius = UI_RADIUS * scale / 100, line = ICONS_LINE * scale / 100, top;
        unsigned int fade = dim ? 2u : 1u;
        unsigned int glass = (ui_role(UI_SURFACE) & 0xffffffu) | ((chosen ? 0xd0u : 0x99u) / fade) << 24;
        unsigned int rim = chosen ? (ui_role(UI_ACCENT_BRIGHT) & 0xffffffu) | (0xffu / fade) << 24 : (ui_role(UI_ON_SURFACE) & 0xffffffu) | (0x2eu / fade) << 24;
        unsigned int ink = (ui_role(UI_ON_SURFACE) & 0xffffffu) | (0xffu / fade) << 24;
        struct ui_box tile = {x * 256, y * 256, (x + cw) * 256, (y + ch) * 256, radius * 256, radius * 256};
        char extension[8], fitted[ICONS_PATH];

        if (icon->missing)
                glyph = glyph * 2 / 3;
        ui_kit_fill(ui, &tile, glass, null);
        ui_kit_ring(ui, &tile, chosen ? 2 * ui_stroke(ui) : ui_stroke(ui), rim);
        ui_file_icon(ui, icon->kind, icon->folder ? null : ui_file_extension(icons_text(icon->name), extension, sizeof(extension)),
                     x + (cw - glyph) / 2, y + pad, glyph, ink);
        top = y + pad + glyph + pad / 2;
        if (compositor.engine)
        {
                string_address said;
                int width;

                if (icon->missing)
                {
                        said = ui_fit(ui, (string_address)WORDS(icons_missing), UI_LABEL_MEDIUM, cw - 2 * pad, fitted, sizeof(fitted));
                        width = ui_kit_measure(ui, said, UI_LABEL_MEDIUM);
                        ui_kit_text(ui, x + (cw - width) / 2, ui_kit_baseline(ui, top, UI_LABEL_MEDIUM), said, UI_LABEL_MEDIUM, ink, 0);
                        top += line;
                }
                said = ui_fit(ui, (string_address)icons_text(icon->label), UI_LABEL_MEDIUM, cw - 2 * pad, fitted, sizeof(fitted));
                width = ui_kit_measure(ui, said, UI_LABEL_MEDIUM);
                ui_kit_text(ui, x + (cw - width) / 2, ui_kit_baseline(ui, top, UI_LABEL_MEDIUM), said, UI_LABEL_MEDIUM, ink, 0);
        }
        if (chosen && keyed)
        {
                struct ui_box ring = ui_kit_focus_outset(ui, tile);

                ring.x0 = ring.x0 < 0 ? 0 : ring.x0, ring.y0 = ring.y0 < 0 ? 0 : ring.y0;
                ring.x1 = ring.x1 > w * 256 ? w * 256 : ring.x1, ring.y1 = ring.y1 > h * 256 ? h * 256 : ring.y1;
                ui_kit_focus_ring(ui, &ring);
        }
}

// The icons painted into the picture, each its tile (icons_tile); the one a drag has taken dimmed where it was.
static void icons_paint(void)
{
        struct windows *table = compositor.table;
        unsigned int themed = table && table->themed;
        int w = icons_state.picture[2], h = icons_state.picture[3];
        unsigned long pitch = compositor_whole_lines(w);
        struct ui *ui = &icons_ui;
        struct ui_card_theme kept;
        void *p = icons_state.pixels;

        if (w <= 0 || h <= 0 || !mem_buf_grow(&p, &icons_state.pixels_bytes, pitch * (unsigned long)h * 4, MEM_BUF_GPU_FORGET))
                return;
        icons_state.pixels = (unsigned int *)p, icons_state.stale = 0, icons_state.look = icons_look(), icons_state.painted[0] = w, icons_state.painted[1] = h;
        memory_zero(icons_state.pixels, pitch * (unsigned long)h * 4);
        ui_card_theme_take(&kept, themed ? table->theme : UI_THEME_LIGHT, themed ? table->accent : UI_ACCENT_STANDARD);
        ui_card_ui(ui, icons_state.pixels, pitch, w, h, icons_state.scale, compositor.engine, &compositor.face);
        for (int k = 0; k < icons_state.laid; k++)
        {
                const struct icons_one *icon = &icons_state.icon[k];
                int chosen = k == icons_state.chosen;

                icons_tile(ui, icon, icons_state.place[2 * k] - icons_state.picture[0], icons_state.place[2 * k + 1] - icons_state.picture[1], chosen,
                           icons_state.keyed && !icons_state.moved, icon->missing || (chosen && icons_state.moved), w, h);
        }
        ui_card_theme_give(&kept);
}

// The ghost a drag carries at the hand: the chosen icon's tile alone, three quarters of its alpha. 0 when it could not be made.
static int icons_ghost_paint(void)
{
        struct windows *table = compositor.table;
        unsigned int themed = table && table->themed;
        int out = ICONS_RING * icons_state.scale / 100, w = icons_state.cell_w + 2 * out, h = icons_state.cell_h + 2 * out;
        unsigned long pitch = compositor_whole_lines(w);
        struct ui_card_theme kept;
        void *p = icons_state.ghost_pixels;

        if (icons_state.chosen < 0 || w <= 0 || h <= 0 || !mem_buf_grow(&p, &icons_state.ghost_bytes, pitch * (unsigned long)h * 4, MEM_BUF_GPU_FORGET))
                return 0;
        icons_state.ghost_pixels = (unsigned int *)p, icons_state.ghost[2] = w, icons_state.ghost[3] = h;
        memory_zero(icons_state.ghost_pixels, pitch * (unsigned long)h * 4);
        ui_card_theme_take(&kept, themed ? table->theme : UI_THEME_LIGHT, themed ? table->accent : UI_ACCENT_STANDARD);
        ui_card_ui(&icons_ui, icons_state.ghost_pixels, pitch, w, h, icons_state.scale, compositor.engine, &compositor.face);
        icons_tile(&icons_ui, &icons_state.icon[icons_state.chosen], out, out, 1, 0, 0, w, h);
        ui_card_theme_give(&kept);
        for (unsigned long at = 0; at < pitch * (unsigned long)h; at++)
        {
                unsigned int c = icons_state.ghost_pixels[at];

                icons_state.ghost_pixels[at] = ((c >> 24) * 3 / 4) << 24 | (((c >> 16) & 255) * 3 / 4) << 16 | (((c >> 8) & 255) * 3 / 4) << 8 | (c & 255) * 3 / 4;
        }
        return 1;
}

static void icons_focus_moved(void *context, int was, int now);
static const struct compositor_row_hooks icons_hooks = {.focus = icons_focus_moved};

// The first present: the folder and the layout file named, the folder watched and read.
static void icons_begin(void)
{
        icons_state.begun = 1;
        icons_home_path(icons_state.folder, sizeof(icons_state.folder), ICONS_FOLDER);
        icons_home_path(icons_state.home, sizeof(icons_state.home), ".");
        icons_home_path(icons_state.layout, sizeof(icons_state.layout), ICONS_LAYOUT_AT);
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
        The icons' frames at frames[at], before every window's (present.c's present_build_frames): their picture over the wallpaper,
        blended, a frame of no row (as the roll's wallpaper is, rows[] past the rows), and while an icon is dragged its ghost at the hand.
        Answers how many frames it put: 0, 1 or 2.
*/
static unsigned int icons_frames(struct compositor_frame *frames, unsigned int *rows, unsigned int at, unsigned int room)
{
        struct compositor_frame *frame = &frames[at];
        unsigned int put = 0;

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
        rows[at] = (unsigned int)COMPOSITOR_ROWS, put = 1;
        if (icons_state.moved && icons_state.ghost_pixels && icons_state.ghost[2] > 0 && at + 1 < room)
        {
                frame = &frames[at + 1];
                memory_zero(frame, sizeof(*frame));
                frame->x = icons_state.ghost[0], frame->y = icons_state.ghost[1], frame->width = icons_state.ghost[2], frame->height = icons_state.ghost[3];
                frame->scale = icons_state.scale, frame->pixels = icons_state.ghost_pixels, frame->pitch = compositor_whole_lines(icons_state.ghost[2]);
                frame->blend = 1, frame->layer = 1;
                rows[at + 1] = (unsigned int)COMPOSITOR_ROWS, put = 2;
        }
        return put;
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

/*
        What an opened link hands the open tool: what the kernel finds at its end (the link opened as a path, its name read back from
        /proc/self/fd), so a link to a folder opens the folder itself in Files and not the link; where that is not to be had, its target
        as it says it, from the folder (icons.h's icons_link_path). 0 for none.
*/
static int icons_link_target(const struct icons_one *icon, char *path, positive room)
{
        char proc[32] = "/proc/self/fd/";
        bipolar folder = system_open_at(AT_FDCWD, (string_address)icons_state.folder, FILE_READ | O_DIRECTORY | O_CLOEXEC), handle, said = -1;

        handle = folder >= 0 ? system_open_at(folder, (string_address)icons_text(icon->name), O_PATH | O_CLOEXEC) : -1;
        if (handle >= 0)
        {
                positive at = string_length((string_address)proc);

                at += icons_layout_number(proc + at, (unsigned int)handle), proc[at] = 0;
                said = compositor_call(syscall(readlinkat), (positive)AT_FDCWD, (positive)proc, (positive)path, room - 1, 0, 0);
                system_close(handle);
        }
        if (folder >= 0)
                system_close(folder);
        if (said > 0 && path[0] == '/')
                return path[said] = 0, 1;
        return icon->target_length && icons_link_path(icons_state.folder, icons_text(icon->target), icon->target_length, path, room);
}

// An icon opened as Files opens a file: by the open tool, with the person's app for its type (a folder's is Files); a link by its target.
static void icons_open(int at)
{
        char path[ICONS_PATH];
        string_address argv[4] = {(string_address) "/open", (string_address) "--", (string_address)path, null};
        const struct icons_one *icon;
        const char *name;

        //      A device, a pipe or a socket in the folder (or a link to one) is an icon and nothing to open: the open tool opens its
        //      target to tell what it is, and Files hands it no such thing either. A link to nothing is missing, and opens nothing.
        if (at < 0 || at >= (int)icons_state.count || !icons_state.icon[at].opens || icons_state.icon[at].missing)
                return;
        icon = &icons_state.icon[at], name = icons_text(icon->name);
        if (icon->linked ? !icons_link_target(icon, path, sizeof(path))
                         : !(name[0] == '/' ? string_copy_bounded((p8 *)path, (string_address)name, sizeof(path)) < sizeof(path)
                                            : string_join((p8 *)path, sizeof(path), (string_address)icons_state.folder, "/", (string_address)name)))
                return;
        (void)compositor_wall_start_program(argv);
}

// A press on the bare desktop (no window and no band under the hand, compositor_button): the left button on an icon chooses it and takes
// the keys, and a second press on it soon after opens it, else it is held for a drag; anywhere else it lets the choice go. 1 when it was an
// icon's.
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
        icons_state.held = icons_state.moved = 0;
        if (ui_click_same(&icons_state.click, clock_monotonic_nanoseconds(), at) && again)
                icons_open(at);
        else
                icons_state.held = 1, icons_state.press[0] = x, icons_state.press[1] = y,
                icons_state.grab[0] = x - icons_state.place[2 * at], icons_state.grab[1] = y - icons_state.place[2 * at + 1];
        return 1;
}

/* ---- the drag of an icon, through the drag engine's hooks (manage.c) ---- */

// An icon held by the left button: the drag engine hands this the motion and the release (compositor_dnd_motion, _release, _escape).
static int icons_dragging(void) { return icons_state.held; }

static void icons_ghost_damage(void)
{
        if (icons_state.ghost[2] > 0 && icons_state.ghost[3] > 0)
                compositor_damage(icons_state.ghost[0], icons_state.ghost[1], icons_state.ghost[2], icons_state.ghost[3]);
}

// The drag over: the ghost gone, and the icon painted where it is.
static void icons_drag_end(void)
{
        if (icons_state.moved)
                icons_ghost_damage(), icons_state.stale = 1, icons_damage();
        icons_state.held = icons_state.moved = 0, icons_state.ghost[2] = icons_state.ghost[3] = 0;
}

// The hand moved with the icon held: past the slop the drag begins (the icon dimmed where it was, its ghost at the hand), and the ghost
// follows. A release the drag engine never saw (the left button is up) ends it.
static void icons_drag_move(int x, int y)
{
        int out = ICONS_RING * icons_state.scale / 100;

        if (!icons_state.held)
                return;
        if (!(compositor.cursor.held & 1u) || icons_state.chosen < 0)
                return icons_drag_end();
        if (!icons_state.moved)
        {
                if (!ui_touch_past(icons_state.press[0], icons_state.press[1], x, y, ui_touch_slop(icons_state.scale)) || !icons_ghost_paint())
                        return;
                icons_state.moved = 1, icons_state.stale = 1, icons_damage();
        }
        icons_ghost_damage();
        icons_state.ghost[0] = x - icons_state.grab[0] - out, icons_state.ghost[1] = y - icons_state.grab[1] - out;
        icons_ghost_damage();
}

/*
        The icon let go (cancel: Escape, or a release the drag engine took for another): where its ghost's middle is, on a free cell of
        the grid with no window and no band under the hand, it is put there and every laid icon's place written to the layout file; on
        the taskbar, over a window, outside the room (another screen) or on another icon's cell it stays where it was.
*/
static void icons_drag_release(int x, int y, int cancel)
{
        int moved = icons_state.moved, at = icons_state.chosen, tab = TASKBAR_HIT_NONE, under, cell[2], to;

        if (!icons_state.held)
                return;
        icons_drag_end();
        if (!moved || cancel || at < 0 || at >= icons_state.laid || icons_state.rows <= 0)
                return;
        under = compositor_under(x, y, &tab);
        if (under >= 0 || tab != TASKBAR_HIT_NONE ||
            !icons_cell_at(icons_state.room, icons_state.cell_w, icons_state.cell_h, icons_state.gap, icons_state.margin, icons_state.rtl,
                           x - icons_state.grab[0] + icons_state.cell_w / 2, y - icons_state.grab[1] + icons_state.cell_h / 2, cell))
                return;
        to = cell[0] * icons_state.rows + cell[1];
        for (int k = 0; k < icons_state.laid; k++)
                if (icons_state.icon[k].cell == to)
                        return;
        icons_state.icon[at].cell = to;
        (void)icons_layout_write(null, 0);
        icons_damage();
}

/* ---- shortcuts ---- */

/*
        A shortcut on the desktop to target (a path from /), named name, or with none the last name of the target (icons.h's
        icons_link_name), into made (its name, room bytes) when it is made: a symbolic link in the desktop folder, made where it is not
        there (icons_link_make). replace: the person asked again, and a link of that name is replaced. ICONS_LINK_*. Files calls this
        too (its menu's Make a desktop shortcut, and its shortcut picker), as the person's own program.
*/
static int icons_shortcut(const char *target, const char *name, int replace, char *made, positive room)
{
        char folder[ICONS_PATH], own[256];
        const char *last;
        unsigned long length;
        struct icons_folder_disk desk;
        struct icons_disk disk;
        int said;

        if (!name || !name[0])
        {
                length = icons_link_name(target, &last);
                if (!length || length >= sizeof(own))
                        return ICONS_LINK_BAD;
                memory_copy(own, last, length), own[length] = 0, name = own;
        }
        if (made && room)
                string_copy_bounded((p8 *)made, (string_address)name, room);
        icons_home_path(folder, sizeof(folder), ICONS_FOLDER);
        disk = icons_disk_of(&desk, folder, 0);
        said = icons_link_make(&disk, folder, target, name, ICONS_STAGE, replace);
        if (desk.handle >= 0)
                system_close(desk.handle);
        return said;
}

/*
        The desktop menu's New shortcut: Files in its picker for a shortcut (files -pick shortcut), where the person picks a file or a
        folder and Files makes the shortcut to it on the desktop (icons_shortcut, with its own words for a name that is there), then ends;
        the folder's watch shows the new icon at the next free cell.
*/
static void icons_shortcut_pick(void)
{
        string_address argv[4] = {(string_address) "/files", (string_address) "-pick", (string_address) "shortcut", null};

        (void)compositor_wall_start_program(argv);
}

// What a shortcut's coming to is said as, for a person.
static const char *icons_shortcut_said(int said)
{
        return said == ICONS_LINK_MADE    ? WORDS(shortcut_made)
               : said == ICONS_LINK_ASK   ? WORDS(shortcut_again)
               : said == ICONS_LINK_TAKEN ? WORDS(shortcut_taken)
               : said == ICONS_LINK_GONE  ? WORDS(shortcut_gone)
                                          : WORDS(shortcut_failed);
}

// Whether a drag of files over x, y may be let go on the desktop: the primary screen's room, with no window and no band under the hand.
static int icons_drop_over(int x, int y)
{
        int room[4], scale, rtl, tab = TASKBAR_HIT_NONE;

        if (!icons_state.begun || !icons_state.folder[0] || compositor_under(x, y, &tab) >= 0 || tab != TASKBAR_HIT_NONE)
                return 0;
        icons_room(room, &scale, &rtl);
        return x >= room[0] && y >= room[1] && x < room[0] + room[2] && y < room[1] + room[3];
}

/*
        A drag of files let go on the desktop at x, y (the drag engine's, its text/uri-list): a shortcut made to each of this machine's
        files and folders (icons_shortcut), never a copy, and the first one made put at the cell let go on where that is free, every laid
        icon's place written with it. A name that is there is said in an alert (the first such one): a link of that name is replaced by
        the same file let go again soon after; a file or a folder of that name never. 1 when one was made.
*/
static int icons_drop(const p8 *uris, positive length, int x, int y)
{
        char path[ICONS_PATH], name[256], first[256], target[ICONS_PATH];
        positive at = 0, now = clock_monotonic_nanoseconds();
        int made = 0, told = 0, cell[2] = {-1, -1}, room[4], scale, rtl, cw, ch, gap, margin, rows;

        if (!uris || !icons_state.begun)
                return 0;
        first[0] = target[0] = 0;
        while (ui_uri_next(uris, length, &at, (p8 *)path, sizeof(path)))
        {
                int again = icons_state.asked[0] && now - icons_state.asked_at < ICONS_ASK_NS &&
                            string_equals((string_address)path, (string_address)icons_state.asked);
                int said = (name[0] = 0, icons_shortcut(path, null, again, name, sizeof(name)));

                if (said == ICONS_LINK_MADE)
                {
                        if (!made++)
                                string_copy_bounded((p8 *)first, (string_address)name, sizeof(first)),
                                    string_copy_bounded((p8 *)target, (string_address)path, sizeof(target));
                        if (again)
                                icons_state.asked[0] = 0;
                        continue;
                }
                if (said == ICONS_LINK_ASK)
                        string_copy_bounded((p8 *)icons_state.asked, (string_address)path, sizeof(icons_state.asked)), icons_state.asked_at = now;
                if (!told++)
                {
                        char title[3 * 256 + 1];

                        (void)ui_label_foreign(title, sizeof(title), (const p8 *)name, string_length((string_address)name));
                        compositor_alert_show(1, title[0] ? title : WORDS(shortcut_failed), icons_shortcut_said(said));
                }
        }
        if (!made)
                return 0;
        // The first one made, at the cell let go on where no icon is (the grid as it is laid now, an empty desktop's too): its place
        // written with every laid icon's.
        icons_room(room, &scale, &rtl);
        cw = ICONS_CELL_W * scale / 100, ch = ICONS_CELL_H * scale / 100, gap = UI_GAP2 * scale / 100, margin = ICONS_MARGIN * scale / 100;
        rows = icons_rows(room, ch, gap, margin);
        if (rows > 0 && (rows == icons_state.rows || !icons_state.laid) && icons_cell_at(room, cw, ch, gap, margin, rtl, x, y, cell))
        {
                struct icons_spot spot = {cell[0], cell[1], {first, string_length((string_address)first), target, string_length((string_address)target)}};
                int free = icons_named(first) < 0;

                for (int k = 0; free && k < icons_state.laid; k++)
                        free = icons_state.icon[k].cell != cell[0] * rows + cell[1];
                if (free)
                        (void)icons_layout_write(&spot, 1);
        }
        icons_changed();
        return 1;
}

// A key while an icon has the keys and no window does: Enter opens it, the arrows, Home and End choose another, Escape lets it go. A key with
// Ctrl, Alt or the logo, and any other key, goes on as it would. 1 when it was the desktop's (its release too).
static int icons_key(unsigned int code, int value, unsigned int modifiers)
{
        int next = icons_state.chosen, *cell;
        void *p = icons_state.work;

        if (!icons_state.keyed || icons_state.chosen < 0 || (modifiers & (WINDOW_KEY_CONTROL | WINDOW_KEY_ALT | WINDOW_KEY_SUPER)))
                return 0;
        if (code == 28 || code == 96) // Enter, the keypad's Enter
                return value == 1 ? icons_open(icons_state.chosen), 1 : 1;
        if (code == CK_KEY_ESC)
                return value == 1 ? icons_choose(-1, 0), 1 : 1;
        if (code != CK_KEY_UP && code != CK_KEY_DOWN && code != CK_KEY_LEFT && code != CK_KEY_RIGHT && code != 102 && code != 107) // Home, End
                return 0;
        // The laid icons' cells, in the order they are laid (the laying's work, which it fills again).
        if (!icons_room_for(&p, &icons_state.work_bytes, (unsigned long)icons_state.laid * sizeof(int)))
                return icons_state.work = (int *)p, 1;
        icons_state.work = cell = (int *)p;
        for (int k = 0; k < icons_state.laid; k++)
                cell[k] = icons_state.icon[k].cell;
        if (code == CK_KEY_UP || code == CK_KEY_DOWN)
                next = icons_step_cells(icons_state.chosen, icons_state.laid, cell, icons_state.rows, 0, code == CK_KEY_UP ? -1 : 1, icons_state.rtl);
        else if (code == CK_KEY_LEFT || code == CK_KEY_RIGHT)
                next = icons_step_cells(icons_state.chosen, icons_state.laid, cell, icons_state.rows, code == CK_KEY_LEFT ? -1 : 1, 0, icons_state.rtl);
        else
                next = icons_end_cell(icons_state.laid, cell, code == 107);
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
