/*
        The desktop's icons, their arithmetic and their rules (src/canvas/ui/icons.h): where each icon is laid in the room a screen
        leaves beside its taskbar (never under the taskbar, never off the screen, never over another), which icon a point is on, where
        an arrow moves the choice, which mounts are drives shown on the desktop, which names are icons and in what order; what a link
        in the folder is (a link to nothing is missing and never opened, a link to a folder opens the folder), how a shortcut is made
        (a link, never a copy, never to nothing, never over a name that is there unless the person says so, and never over a file or
        a folder), where a person put each icon (the layout file: kept by name and a link's target, a new icon at the next free cell,
        a removed one's place dropped at the next save, a corrupt file ignored and left as it is) and that the file is written whole
        or not at all (a writer killed between its write and its rename, or in its write, leaves the old file). Hosted: any C compiler
        with POSIX, no lib.c, no box. What is written is written in a scratch folder of its own (mkdtemp under TMPDIR), never a home.

        Build & run, from the repository's root:
          cc -std=c11 -O2 -Wall -Wextra -Werror test/desktop_icons.c -o /tmp/desktop_icons && /tmp/desktop_icons
          cc -std=c11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror test/desktop_icons.c -o /tmp/desktop_icons_san && /tmp/desktop_icons_san
        With -DDESKTOP_ICONS_BEFORE the rules are icons.c's before the links, the shortcuts and the layout file (a link to nothing a
        plain file's icon handed to the opener, no place kept, a file written where it is): the rows of those rules fail.
*/
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE // O_NOFOLLOW and mkdtemp on macOS
#define _DEFAULT_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../src/canvas/ui/icons.h"

static int failed, passed;

static void check(const char *what, int ok)
{
        if (ok)
                passed++;
        else
                failed++, printf("FAIL: %s\n", what);
}

static int meets(const int a[4], const int b[4])
{
        return a[0] < b[0] + b[2] && b[0] < a[0] + a[2] && a[1] < b[1] + b[3] && b[1] < a[1] + a[3];
}

static int inside(const int a[4], const int room[4])
{
        return a[0] >= room[0] && a[1] >= room[1] && a[0] + a[2] <= room[0] + room[2] && a[1] + a[3] <= room[1] + room[3];
}

// Every laid icon whole in the room (so off the band and on the screen), none over another, and as many laid as fit or as asked.
static int laid_well(const int screen[4], const int band[4], const int room[4], int cell_w, int cell_h, int gap, int margin, int rtl, int count)
{
        int *place = malloc(sizeof(int) * 2 * (size_t)(count > 0 ? count : 1)), laid, ok = 1;
        long fit = (long)icons_rows(room, cell_h, gap, margin) * icons_columns(room, cell_w, gap, margin);

        laid = icons_lay(room, cell_w, cell_h, gap, margin, rtl, count, place);
        ok &= laid == (count < fit ? count : (int)fit);
        for (int k = 0; k < laid && ok; k++)
        {
                int cell[4] = {place[2 * k], place[2 * k + 1], cell_w, cell_h};

                ok &= inside(cell, room) && inside(cell, screen) && !(band[2] > 0 && band[3] > 0 && meets(cell, band));
                for (int j = 0; j < k && ok; j++)
                {
                        int other[4] = {place[2 * j], place[2 * j + 1], cell_w, cell_h};
                        ok &= !meets(cell, other);
                }
        }
        free(place);
        return ok;
}

static void check_lay(void)
{
        static const int screen[4] = {0, 0, 1920, 1080};
        // The room a 48-pixel taskbar leaves at each edge (manage.c's compositor_room cuts it so), and the band itself.
        static const struct { const char *edge; int band[4], room[4]; } bands[] = {
                {"bottom", {0, 1032, 1920, 48}, {0, 0, 1920, 1032}},
                {"top", {0, 0, 1920, 48}, {0, 48, 1920, 1032}},
                {"left", {0, 0, 48, 1080}, {48, 0, 1872, 1080}},
                {"right", {1872, 0, 48, 1080}, {0, 0, 1872, 1080}},
        };
        int place[2 * 400];
        char what[160];

        for (unsigned int b = 0; b < sizeof(bands) / sizeof(bands[0]); b++)
                for (int rtl = 0; rtl < 2; rtl++)
                        for (int count = 0; count <= 400; count += count < 12 ? 1 : 37)
                        {
                                snprintf(what, sizeof(what), "lay: %d icons, taskbar at the %s%s: each whole in the room, none over another", count,
                                         bands[b].edge, rtl ? ", right to left" : "");
                                check(what, laid_well(screen, bands[b].band, bands[b].room, 96, 84, 8, 16, rtl, count));
                        }

        // The first icon at the top of the room at the edge the language starts from; the next under it; the column after beside it.
        {
                const int room[4] = {0, 0, 1920, 1032};
                int rows = icons_rows(room, 84, 8, 16), cols = icons_columns(room, 96, 8, 16), laid = icons_lay(room, 96, 84, 8, 16, 0, rows + 1, place);

                check("lay: the first icon is at the top right, margin in", laid == rows + 1 && place[0] == 1920 - 16 - 96 && place[1] == 16);
                check("lay: the second is under the first, distributed margin to margin",
                      place[2] == place[0] && place[3] == 16 + (1032 - 32 - 84) / (rows - 1) && place[2 * (rows - 1) + 1] == 1032 - 16 - 84);
                check("lay: a column is as many as fit whole above the taskbar", rows == (1032 - 32 + 8) / (84 + 8) && 16 + rows * 92 - 8 <= 1032 - 16);
                check("lay: the icon after a full column starts the next one, to its left",
                      place[2 * rows] == place[0] - (1920 - 32 - 96) / (cols - 1) && place[2 * rows + 1] == 16);
                laid = icons_lay(room, 96, 84, 8, 16, 1, 2, place);
                check("lay: reading from the right, the first icon is at the top left", laid == 2 && place[0] == 16 && place[1] == 16 && place[2] == 16);
        }
        // A room offset on a second screen, or after a taskbar on the left: places are in the space, not the screen.
        {
                const int room[4] = {1920 + 48, 100, 800, 600};
                int laid = icons_lay(room, 96, 84, 8, 16, 0, 1, place);

                check("lay: in a room away from the origin, the first icon is at its own top right", laid == 1 && place[0] == 1920 + 48 + 800 - 16 - 96 &&
                                                                                                         place[1] == 116);
        }
        // Rooms too small for an icon, and nonsense sizes: nothing laid.
        {
                const int tiny[4] = {0, 0, 100, 100}, flat[4] = {0, 0, 1920, 100}, none[4] = {0, 0, 0, 0}, room[4] = {0, 0, 1920, 1080};

                check("lay: a room narrower than an icon and its margins lays none", icons_lay(tiny, 96, 84, 8, 16, 0, 5, place) == 0);
                check("lay: a room lower than an icon and its margins lays none", icons_lay(flat, 96, 84, 8, 16, 0, 5, place) == 0);
                check("lay: an empty room lays none", icons_lay(none, 96, 84, 8, 16, 0, 5, place) == 0);
                check("lay: a cell of no size lays none", icons_lay(room, 0, 84, 8, 16, 0, 5, place) == 0 && icons_lay(room, 96, -1, 8, 16, 0, 5, place) == 0);
                check("lay: a negative gap or margin lays none", icons_lay(room, 96, 84, -1, 16, 0, 5, place) == 0 && icons_lay(room, 96, 84, 8, -2, 0, 5, place) == 0);
                check("lay: no icons, or no places to put them, lays none", icons_lay(room, 96, 84, 8, 16, 0, 0, place) == 0 &&
                                                                            icons_lay(room, 96, 84, 8, 16, 0, 5, NULL) == 0);
        }
        // Random rooms, cells and counts, at every scale a screen has: the same three rules.
        {
                unsigned long long state = 0x9e3779b97f4a7c15ull;
                int bad = 0;

                for (int round = 0; round < 20000; round++)
                {
                        int sw, sh, edge, thick, cell_w, cell_h, gap, margin, count, band[4] = {0, 0, 0, 0}, screen[4], room[4];

                        state ^= state << 13, state ^= state >> 7, state ^= state << 17;
                        sw = 320 + (int)(state % 7360), sh = 240 + (int)((state >> 13) % 4080), edge = (int)((state >> 27) % 5);
                        thick = 24 + (int)((state >> 31) % 120), cell_w = 40 + (int)((state >> 37) % 300), cell_h = 40 + (int)((state >> 41) % 300);
                        gap = (int)((state >> 45) % 24), margin = (int)((state >> 49) % 48), count = (int)((state >> 53) % 400);
                        screen[0] = (int)((state >> 20) % 4000) - 2000, screen[1] = (int)((state >> 24) % 2000) - 1000, screen[2] = sw, screen[3] = sh;
                        memcpy(room, screen, sizeof(room));
                        if (edge == 1) band[0] = screen[0], band[1] = screen[1] + sh - thick, band[2] = sw, band[3] = thick, room[3] -= thick;
                        if (edge == 2) band[0] = screen[0], band[1] = screen[1], band[2] = sw, band[3] = thick, room[1] += thick, room[3] -= thick;
                        if (edge == 3) band[0] = screen[0], band[1] = screen[1], band[2] = thick, band[3] = sh, room[0] += thick, room[2] -= thick;
                        if (edge == 4) band[0] = screen[0] + sw - thick, band[1] = screen[1], band[2] = thick, band[3] = sh, room[2] -= thick;
                        bad += !laid_well(screen, band, room, cell_w, cell_h, gap, margin, (int)(state >> 60) & 1, count);
                }
                check("lay: 20000 random screens, taskbars, cells and counts, every icon whole in the room and none over another", !bad);
        }
}

static void check_hit_and_box(void)
{
        const int room[4] = {0, 0, 1920, 1032};
        int place[2 * 30], box[4], laid = icons_lay(room, 96, 84, 8, 16, 0, 30, place), rows = icons_rows(room, 84, 8, 16), all = 1;

        for (int k = 0; k < laid; k++)
                all &= icons_at(place, laid, 96, 84, place[2 * k] + 48, place[2 * k + 1] + 42) == k &&
                       icons_at(place, laid, 96, 84, place[2 * k], place[2 * k + 1]) == k &&
                       icons_at(place, laid, 96, 84, place[2 * k] + 95, place[2 * k + 1] + 83) == k;
        check("at: a point on an icon is that icon's, its corners too", all);
        check("at: the gap between two icons of a column is no icon's", icons_at(place, laid, 96, 84, place[0] + 48, place[1] + 84 + 3) == -1);
        check("at: the gap between two columns is no icon's", icons_at(place, laid, 96, 84, place[0] - 4, place[1] + 10) == -1);
        check("at: a point past an icon's right and bottom edge is not that icon's", icons_at(place, laid, 96, 84, place[0] + 96, place[1]) == -1 &&
                                                                                       icons_at(place, laid, 96, 84, place[0], place[1] + 84) != 0);
        check("at: the bare desktop and the taskbar are no icon's", icons_at(place, laid, 96, 84, 10, 10) == -1 && icons_at(place, laid, 96, 84, 1900, 1050) == -1);
        check("at: with none laid there is none", icons_at(place, 0, 96, 84, place[0] + 1, place[1] + 1) == -1 && icons_at(NULL, 3, 96, 84, 1, 1) == -1);

        icons_box(place, laid, 96, 84, box);
        all = 1;
        for (int k = 0; k < laid; k++)
        {
                int cell[4] = {place[2 * k], place[2 * k + 1], 96, 84};
                all &= inside(cell, box);
        }
        check("box: holds every laid icon", all);
        check("box: is no larger than they are: full columns spanning margin to margin",
              box[0] == place[2 * (laid - 1)] && box[1] == 16 && box[0] + box[2] == 1920 - 16 && box[3] == 1032 - 32 && laid == 30 && rows == 10);
        icons_box(place, 0, 96, 84, box);
        check("box: of none is empty", box[2] == 0 && box[3] == 0);
}

static void check_step(void)
{
        // 10 icons in columns of 4: 0-3 the first column (at the right), 4-7 the second, 8-9 the third.
        check("step: down within a column", icons_step(1, 10, 4, 0, 1, 0) == 2);
        check("step: up within a column", icons_step(2, 10, 4, 0, -1, 0) == 1);
        check("step: down from a column's foot stays", icons_step(3, 10, 4, 0, 1, 0) == 3);
        check("step: up from a column's head stays", icons_step(4, 10, 4, 0, -1, 0) == 4);
        check("step: down from the last icon stays", icons_step(9, 10, 4, 0, 1, 0) == 9);
        check("step: left goes to the next column (they run leftward)", icons_step(1, 10, 4, -1, 0, 0) == 5);
        check("step: right goes back to the column before", icons_step(5, 10, 4, 1, 0, 0) == 1);
        check("step: right from the first column stays", icons_step(2, 10, 4, 1, 0, 0) == 2);
        check("step: left into a shorter column takes its last icon", icons_step(7, 10, 4, -1, 0, 0) == 9);
        check("step: left from the last column stays", icons_step(9, 10, 4, -1, 0, 0) == 9);
        check("step: reading from the right, right goes to the next column", icons_step(1, 10, 4, 1, 0, 1) == 5 && icons_step(5, 10, 4, -1, 0, 1) == 1);
        check("step: with nothing chosen, an arrow chooses the first", icons_step(-1, 10, 4, 0, 1, 0) == 0 && icons_step(12, 10, 4, 1, 0, 0) == 0);
        check("step: with none laid there is nothing to choose", icons_step(0, 0, 4, 0, 1, 0) == -1 && icons_step(0, 3, 0, 0, 1, 0) == -1);
        check("step: no arrow, no move", icons_step(6, 10, 4, 0, 0, 0) == 6);
}

// A mount table's fifth field, each mount point: what ui/icons.c's files_drives_parse (the Files app's drive list) hands the pick.
static int mounts_shown(const char *text, char shown[][64], int most)
{
        int count = 0;

        for (const char *line = text; *line && count < most;)
        {
                const char *stop = strchr(line, '\n'), *at = line;
                int field = 0;

                stop = stop ? stop : line + strlen(line);
                while (at < stop && field < 4)
                        field += *at++ == ' ';
                if (field == 4)
                {
                        char path[256];
                        size_t n = 0;

                        while (at < stop && *at != ' ' && n + 1 < sizeof(path))
                                path[n++] = *at++;
                        path[n] = 0;
                        if (icons_mount_shown(path))
                                snprintf(shown[count++], 64, "%s", path);
                }
                line = *stop ? stop + 1 : stop;
        }
        return count;
}

static void check_drives(void)
{
        static const char mountinfo[] =
                "22 1 259:2 / / rw,relatime - ext4 /dev/nvme0n1p2 rw\n"
                "23 22 0:21 / /proc rw,nosuid - proc proc rw\n"
                "24 22 259:1 / /boot rw - vfat /dev/nvme0n1p1 rw\n"
                "25 22 0:23 / /run rw - tmpfs tmpfs rw\n"
                "31 25 8:17 / /run/media/root/STICK ro,nosuid,nodev,noexec - vfat /dev/sdb1 ro\n"
                "32 25 11:0 / /run/media/root/HOLIDAY_DVD ro,nosuid,nodev,noexec - iso9660 /dev/sr0 ro\n"
                "33 25 8:33 / /run/media/1000/Backup ro - exfat /dev/sdc1 ro\n"
                "34 22 8:2 / /mnt/data rw - ext4 /dev/sda2 rw\n"
                "35 22 8:3 / /home rw - ext4 /dev/sda3 rw\n"
                "36 25 0:40 / /run/media rw - tmpfs tmpfs rw\n"
                "37 25 0:41 / /run/media/root rw - tmpfs tmpfs rw\n";
        char shown[8][64];
        int count = mounts_shown(mountinfo, shown, 8);

        check("drives: of a machine's mounts, the three opened in /run/media are shown, in the table's order",
              count == 3 && !strcmp(shown[0], "/run/media/root/STICK") && !strcmp(shown[1], "/run/media/root/HOLIDAY_DVD") &&
                  !strcmp(shown[2], "/run/media/1000/Backup"));
        check("drives: the root, /boot, /home, /mnt and the media folders themselves are not",
              !icons_mount_shown("/") && !icons_mount_shown("/boot") && !icons_mount_shown("/home") && !icons_mount_shown("/mnt/data") &&
                  !icons_mount_shown("/run/media") && !icons_mount_shown("/run/media/") && !icons_mount_shown("/run/media/root") &&
                  !icons_mount_shown("/run/media/root/"));
        check("drives: a name that only begins like the media folder is not", !icons_mount_shown("/run/mediaX/root/STICK") &&
                                                                                 !icons_mount_shown("/run/medi") && !icons_mount_shown("/srv/run/media/root/S"));
        check("drives: a step up, an empty name or a name deeper than USER/NAME is not",
              !icons_mount_shown("/run/media/../etc/x") && !icons_mount_shown("/run/media/root/..") && !icons_mount_shown("/run/media/root/.") &&
                  !icons_mount_shown("/run/media//STICK") && !icons_mount_shown("/run/media/root/STICK/inner") && !icons_mount_shown(NULL));
        check("drives: a label with blanks, dots and UTF-8 is shown", icons_mount_shown("/run/media/root/My Stick 2.0") &&
                                                                          icons_mount_shown("/run/media/root/.hidden") &&
                                                                          icons_mount_shown("/run/media/root/F\xc3\xa9tes"));
}

static void check_names(void)
{
        check("names: a plain name, a folder's and one with blanks are icons", icons_name_shown("notes.txt") && icons_name_shown("Projects") &&
                                                                                   icons_name_shown("A B"));
        check("names: ., .., a hidden name and an empty one are not", !icons_name_shown(".") && !icons_name_shown("..") &&
                                                                           !icons_name_shown(".directory") && !icons_name_shown("") && !icons_name_shown(NULL));
        check("order: a folder before a file, whatever their names", icons_before(1, "zebra", 0, "apple") && !icons_before(0, "apple", 1, "zebra"));
        check("order: by name within folders and within files", icons_before(0, "apple", 0, "banana") && !icons_before(0, "banana", 0, "apple") &&
                                                                   icons_before(1, "Music", 1, "Pictures"));
        check("order: a name before a longer one it starts", icons_before(0, "note", 0, "notes") && !icons_before(0, "notes", 0, "note"));
        check("order: the same name is not before itself", !icons_before(0, "same", 0, "same") && !icons_before(1, "same", 1, "same"));
        check("order: bytes, so capitals before small letters and UTF-8 after both", icons_before(0, "Z", 0, "a") && icons_before(0, "z", 0, "\xc3\xa9"));
}

/*
        A double press opens the icon the first press chose, and only a folder or a plain file is opened at all. The folder as icons.c
        keeps it: names in icons_before's order, the one chosen kept by its name when the folder is read again (icons_list). Before, a
        second press opened whatever was at the place pressed.
*/
static int place_of(const char *const *names, int count, const char *name)
{
        for (int at = 0; at < count; at++)
                if (!strcmp(names[at], name))
                        return at;
        return -1;
}

static void check_press(void)
{
        static const char *const first[] = {"notes.txt", "report.pdf", "todo.txt"};
        // The folder read again between the two presses: a file come whose name sorts before report.pdf.
        static const char *const second[] = {"notes.txt", "open-me.sh", "report.pdf", "todo.txt"};
        int pressed = place_of(first, 3, "report.pdf"), chosen;

        check("press: the names are in the order the desktop lays them",
              icons_before(0, second[0], 0, second[1]) && icons_before(0, second[1], 0, second[2]) && icons_before(0, second[2], 0, second[3]));
        check("press: a second press on the icon just chosen opens it", icons_press_again(pressed, pressed));
        chosen = place_of(second, 4, first[pressed]); // where the icon chosen is after the reading
        check("press: the place pressed holds another icon once a file came before it", strcmp(second[pressed], first[pressed]) != 0 && chosen == pressed + 1);
        check("press: so a second press there opens nothing", !icons_press_again(pressed, chosen));
        check("press: and a press on the icon where it is now does", icons_press_again(chosen, chosen));
        check("press: a press with nothing chosen, or on no icon, is no second press", !icons_press_again(0, -1) && !icons_press_again(-1, -1));
        check("opens: a folder and a plain file", icons_mode_opens(0040755u) && icons_mode_opens(0100644u) && icons_mode_opens(0100755u));
        check("opens: no pipe, socket, character or block device", !icons_mode_opens(0010644u) && !icons_mode_opens(0140755u) &&
                                                                         !icons_mode_opens(0020666u) && !icons_mode_opens(0060660u));
        check("opens: nor a link read without following it, nor a mode of no type", !icons_mode_opens(0120777u) && !icons_mode_opens(0644u));
}

/*
        The rules this test holds icons.c to. Before, as icons.c had them: a link's kind by what a look that follows it says, a link to
        nothing a plain file's (and so opened), no place kept for any icon, and a file written where it is.
*/
#ifdef DESKTOP_ICONS_BEFORE
static struct icons_kind entry_rule(unsigned int lmode, int found, unsigned int mode)
{
        struct icons_kind kind = {lmode, 0, 0, 0, 0};
        int linked = (lmode & 0170000u) == 0120000u;

        if (linked)
                kind.mode = found ? mode : 0100000u, kind.linked = 1;
        kind.folder = (kind.mode & 0170000u) == 0040000u, kind.opens = icons_mode_opens(kind.mode);
        return kind;
}

// Before, an icon was opened by its own path in the folder, a link's too.
static int open_rule(const char *folder, const char *name, const char *text, unsigned long length, char *path, unsigned long room)
{
        (void)text, (void)length;
        return snprintf(path, room, "%s/%s", folder, name) < (int)room;
}
#define PLACES_KEPT 0
#else
#define entry_rule icons_entry
#define PLACES_KEPT 1

// A link is opened by what it points to (icons_link_path).
static int open_rule(const char *folder, const char *name, const char *text, unsigned long length, char *path, unsigned long room)
{
        (void)name;
        return icons_link_path(folder, text, length, path, room);
}
#endif

/* ---- a scratch folder, and the disk icons.h writes through ---- */

static char scratch[1024];

struct scratch_disk
{
        int folder; // the folder the names are in
        int crash;  // 0 none; 1: killed in the write, half of it written; 2: killed between the write and the rename
};

static int sd_look(void *context, const char *name, int follow, unsigned int *mode)
{
        struct stat facts;

        if (fstatat(((struct scratch_disk *)context)->folder, name, &facts, follow ? 0 : AT_SYMLINK_NOFOLLOW) != 0)
                return -1;
        return *mode = (unsigned int)facts.st_mode, 0;
}

static int sd_make(void *context, const char *name)
{
        return openat(((struct scratch_disk *)context)->folder, name, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
}

static long sd_write(void *context, int handle, const char *bytes, unsigned long length)
{
        if (((struct scratch_disk *)context)->crash == 1)
        {
                if (write(handle, bytes, length / 2) < 0)
                        _exit(3);
                _exit(0);
        }
        return (long)write(handle, bytes, length);
}

static int sd_sync(void *context, int handle) { return handle >= 0 ? fsync(handle) : (fsync(((struct scratch_disk *)context)->folder), 0); }
static int sd_close(void *context, int handle) { return (void)context, close(handle); }

static int sd_rename(void *context, const char *from, const char *to)
{
        struct scratch_disk *disk = context;

        if (disk->crash == 2)
                _exit(0);
        return renameat(disk->folder, from, disk->folder, to);
}

static int sd_remove(void *context, const char *name) { return unlinkat(((struct scratch_disk *)context)->folder, name, 0); }
static int sd_link(void *context, const char *target, const char *name) { return symlinkat(target, ((struct scratch_disk *)context)->folder, name); }
static int sd_folder(void *context) { return (void)context, 0; }

static struct icons_disk disk_of(struct scratch_disk *on)
{
        return (struct icons_disk){on, sd_look, sd_make, sd_write, sd_sync, sd_close, sd_rename, sd_remove, sd_link, sd_folder};
}

// A folder of the scratch folder, made empty: its handle.
static int scratch_folder(const char *name, char *path, size_t room)
{
        snprintf(path, room, "%s/%s", scratch, name);
        mkdir(path, 0700);
        return open(path, O_RDONLY | O_DIRECTORY);
}

static int scratch_put(int folder, const char *name, const char *bytes)
{
        int handle = openat(folder, name, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        int ok = handle >= 0 && write(handle, bytes, strlen(bytes)) == (ssize_t)strlen(bytes);

        if (handle >= 0)
                close(handle);
        return ok;
}

// A file's bytes (at most room - 1, NUL-ended): how many, -1 for none.
static long scratch_get(int folder, const char *name, char *into, size_t room)
{
        int handle = openat(folder, name, O_RDONLY | O_NOFOLLOW);
        long got;

        if (handle < 0)
                return -1;
        got = (long)read(handle, into, room - 1);
        close(handle);
        into[got > 0 ? got : 0] = 0;
        return got;
}

/* ---- links in the folder ---- */

// A name of the folder as icons.c looks at it: lstat, and for a link a look that follows it (entry_rule).
static struct icons_kind look_at(int folder, const char *name)
{
        struct stat own, target;
        int found;

        if (fstatat(folder, name, &own, AT_SYMLINK_NOFOLLOW) != 0)
                return (struct icons_kind){0, 0, 1, 0, 0};
        found = fstatat(folder, name, &target, 0) == 0;
        return entry_rule((unsigned int)own.st_mode, found, found ? (unsigned int)target.st_mode : 0);
}

static void check_links(void)
{
        char desk[1100], path[2300], text[2048], other[2300];
        int folder = scratch_folder("Desktop", desk, sizeof(desk)), outside = scratch_folder("Elsewhere", other, sizeof(other));
        struct icons_kind kind;
        long length;

        kind = entry_rule(0120777u, 0, 0);
        check("links: a link to nothing is missing, and never handed to the opener", kind.linked && kind.missing && !kind.opens && !kind.folder);
        kind = entry_rule(0120777u, 1, 0040755u);
        check("links: a link to a folder is a folder (first in the order), and opened", kind.linked && !kind.missing && kind.folder && kind.opens);
        kind = entry_rule(0120777u, 1, 0100644u);
        check("links: a link to a plain file is opened as the file is", kind.linked && !kind.missing && !kind.folder && kind.opens);
        check("links: a link to a device, a pipe or a socket is an icon never opened",
              !entry_rule(0120777u, 1, 0020666u).opens && !entry_rule(0120777u, 1, 0010644u).opens && !entry_rule(0120777u, 1, 0140755u).opens);
        kind = entry_rule(0040755u, 1, 0040755u);
        check("links: a folder and a file that are no links are as they were", !kind.linked && kind.folder && kind.opens && !entry_rule(0100644u, 1, 0100644u).linked &&
                                                                                 !entry_rule(0010644u, 1, 0010644u).opens);

        // The same of a real folder: a file, a folder, links to each (from / and from the folder), one to nothing, a loop, a pipe.
        mkdir(strcat(strcpy(path, other), "/Projects"), 0755);
        scratch_put(outside, "notes.txt", "notes\n");
        snprintf(path, sizeof(path), "%s/Projects", other), symlinkat(path, folder, "Projects");
        symlinkat("../Elsewhere/notes.txt", folder, "notes");
        snprintf(path, sizeof(path), "%s/gone", other), symlinkat(path, folder, "Gone");
        symlinkat("Loop", folder, "Loop");
        mkfifoat(folder, "pipe", 0600);
        kind = look_at(folder, "Projects");
        check("links: in a folder, a link to a folder is a folder that is opened", kind.linked && kind.folder && kind.opens && !kind.missing);
        kind = look_at(folder, "notes");
        check("links: a link from the folder to a file is that file's, opened", kind.linked && !kind.folder && kind.opens && !kind.missing);
        check("links: a link to a name that is gone is missing, and so is a loop of links",
              look_at(folder, "Gone").missing && !look_at(folder, "Gone").opens && look_at(folder, "Loop").missing && !look_at(folder, "Loop").opens);
        check("links: a pipe in the folder is shown and never opened", !look_at(folder, "pipe").opens && !look_at(folder, "pipe").linked);

        // The open tool is handed what the link points to: from / as the link says it, else from the folder; there it is the folder.
        length = (long)readlinkat(folder, "Projects", text, sizeof(text));
        {
                struct stat facts;
                int ok = length > 0 && open_rule(desk, "Projects", text, (unsigned long)length, path, sizeof(path)) && stat(path, &facts) == 0 &&
                         S_ISDIR(facts.st_mode) && !strncmp(path, other, strlen(other));

                check("links: opening a link to a folder hands on the folder itself, not the link", ok);
                length = (long)readlinkat(folder, "notes", text, sizeof(text));
                ok = length > 0 && open_rule(desk, "notes", text, (unsigned long)length, path, sizeof(path)) && stat(path, &facts) == 0 && S_ISREG(facts.st_mode);
                check("links: a link that does not start at / is its target from the folder", ok && !strncmp(path, desk, strlen(desk)));
                check("links: a target that does not fit, or no target, is no path", !icons_link_path(desk, "x", 1, path, 4) && !icons_link_path(desk, "x", 0, path, 64) &&
                                                                                          icons_link_path("/", "x", 1, path, 3) && !strcmp(path, "/x"));
        }
        close(folder), close(outside);
}

static void check_link_names(void)
{
        const char *name;
        unsigned long length;
        char long_name[300];

        length = icons_link_name("/root/Projects", &name);
        check("names: a shortcut is named by the last name of what it opens", length == 8 && !strncmp(name, "Projects", length));
        length = icons_link_name("/root/Projects//", &name);
        check("names: trailing slashes are no name", length == 8 && !strncmp(name, "Projects", length));
        length = icons_link_name("/root/.config", &name);
        check("names: a hidden name's dots are left off, so the shortcut is an icon", length == 6 && !strncmp(name, "config", length));
        check("names: / alone, nothing, and a name of dots have none", !icons_link_name("/", &name) && !icons_link_name("", &name) &&
                                                                         !icons_link_name("/a/..", &name) && !icons_link_name(NULL, &name));
        memset(long_name, 'a', sizeof(long_name)), long_name[255] = 0;
        check("names: a shortcut's name is one name, shown, and no longer than 255 bytes", icons_link_name_ok("a b") && icons_link_name_ok(long_name) &&
                                                                                                 !icons_link_name_ok(".a") && !icons_link_name_ok("a/b") &&
                                                                                                 !icons_link_name_ok("") && (long_name[255] = 'a', long_name[256] = 0, !icons_link_name_ok(long_name)));
}

static void check_make(void)
{
        char desk[1100], other[1100], target[2300], said[2300], bytes[64], target_before[2300];
        int folder = scratch_folder("Shortcuts", desk, sizeof(desk)), outside = scratch_folder("Things", other, sizeof(other));
        struct scratch_disk on = {folder, 0};
        struct icons_disk disk = disk_of(&on);
        struct stat facts;
        long length;
        int made;

        scratch_put(outside, "report.pdf", "%PDF\n"), scratch_put(outside, "second.pdf", "%PDF 2\n");
        snprintf(target, sizeof(target), "%s/report.pdf", other);
        made = icons_link_make(&disk, desk, target, "report.pdf", ".stage", 0);
        length = (long)readlinkat(folder, "report.pdf", said, sizeof(said) - 1);
        check("make: a shortcut is a symbolic link to what it opens, never a copy", made == ICONS_LINK_MADE && fstatat(folder, "report.pdf", &facts, AT_SYMLINK_NOFOLLOW) == 0 &&
                                                                                      S_ISLNK(facts.st_mode) && length == (long)strlen(target) && !strncmp(said, target, (size_t)length));
        snprintf(target, sizeof(target), "%s/not-there", other);
        made = icons_link_make(&disk, desk, target, "not-there", ".stage", 1);
        check("make: a shortcut to what is not there is refused, and nothing is made", made == ICONS_LINK_GONE && fstatat(folder, "not-there", &facts, AT_SYMLINK_NOFOLLOW) != 0);
        symlinkat("nowhere", folder, "dangling");
        snprintf(target, sizeof(target), "%s/dangling", desk);
        check("make: so is one to a link to nothing", icons_link_make(&disk, desk, target, "again", ".stage", 1) == ICONS_LINK_GONE);
        snprintf(target, sizeof(target), "%s/second.pdf", other);
        made = icons_link_make(&disk, desk, target, "report.pdf", ".stage", 0);
        length = (long)readlinkat(folder, "report.pdf", said, sizeof(said) - 1);
        check("make: a name that is a link already is asked about, and the link is left as it was",
              made == ICONS_LINK_ASK && length > 0 && !strncmp(said + length - 10, "report.pdf", 10));
        made = icons_link_make(&disk, desk, target, "report.pdf", ".stage", 1);
        length = (long)readlinkat(folder, "report.pdf", said, sizeof(said) - 1);
        check("make: said yes, the link of that name is the new one, and nothing of the work is left",
              made == ICONS_LINK_MADE && length == (long)strlen(target) && !strncmp(said, target, (size_t)length) &&
                  fstatat(folder, ".stage", &facts, AT_SYMLINK_NOFOLLOW) != 0);
        scratch_put(folder, "letter.txt", "dear\n"), mkdirat(folder, "Photos", 0755);
        check("make: a file or a folder of that name is never replaced, said yes or not",
              icons_link_make(&disk, desk, target, "letter.txt", ".stage", 1) == ICONS_LINK_TAKEN && icons_link_make(&disk, desk, target, "Photos", ".stage", 0) == ICONS_LINK_TAKEN &&
                  scratch_get(folder, "letter.txt", bytes, sizeof(bytes)) == 5 && !strcmp(bytes, "dear\n") && fstatat(folder, "Photos", &facts, AT_SYMLINK_NOFOLLOW) == 0 &&
                  S_ISDIR(facts.st_mode));
        check("make: a name no icon may have, or a target that is no path from /, is refused",
              icons_link_make(&disk, desk, target, ".hidden", ".stage", 0) == ICONS_LINK_BAD && icons_link_make(&disk, desk, target, "a/b", ".stage", 0) == ICONS_LINK_BAD &&
                  icons_link_make(&disk, desk, "relative", "x", ".stage", 0) == ICONS_LINK_BAD && icons_link_make(&disk, desk, target, "", ".stage", 0) == ICONS_LINK_BAD);
        // A name of the folder made a shortcut to itself (Make a desktop shortcut on an icon of the desktop, asked again) is never made.
        snprintf(target, sizeof(target), "%s/report.pdf", desk);
        length = (long)readlinkat(folder, "report.pdf", target_before, sizeof(target_before) - 1);
        made = icons_link_make(&disk, desk, target, "report.pdf", ".stage", 1);
        check("make: a name of the folder is never made a shortcut to itself, said yes or not",
              made == ICONS_LINK_TAKEN && length > 0 && readlinkat(folder, "report.pdf", said, sizeof(said) - 1) == length &&
                  !memcmp(said, target_before, (size_t)length) &&
                  icons_link_self("/root/Desktop/", "/root/Desktop/a", "a") && icons_link_self("/root/Desktop", "/root/Desktop/a/", "a") && icons_link_self("/", "/a", "a") && !icons_link_self("/root/Desktop", "/root/Desktop/a/b", "b") &&
                  !icons_link_self("/root/Desk", "/root/Desktop/a", "a") && !icons_link_self("/root/Desktop", "/root/Desktop/ab", "a"));
        close(folder), close(outside);
}

/* ---- the layout file ---- */

static void check_layout_text(void)
{
        static const char name_odd[] = "50%\ttab\nline \x7f ok \xc3\xa9t\xc3\xa9";
        struct icons_spot spot[3] = {
            {2, 5, {name_odd, sizeof(name_odd) - 1, "", 0}},
            {0, 0, {"Projects", 8, "/home/x/Projects", 16}},
            {65535, 7, {"rel", 3, "../Elsewhere/n%tes", 18}},
        };
        char file[512], text[512];
        struct icons_saved saved[4];
        unsigned long size = icons_layout_format(spot, 3, NULL, 0), written = icons_layout_format(spot, 3, file, sizeof(file));
        long count = icons_layout_parse(file, written, text, saved, 4);
        int same = count == 3;

        for (int k = 0; same && k < 3; k++)
                same = saved[k].column == spot[k].column && saved[k].row == spot[k].row && saved[k].name_length == spot[k].key.name_length &&
                       !memcmp(text + saved[k].name, spot[k].key.name, spot[k].key.name_length) && saved[k].target_length == spot[k].key.target_length &&
                       !memcmp(text + saved[k].target, spot[k].key.target, spot[k].key.target_length);
        check("layout: places written are read back as they were, a tab, a line's end, a percent sign and DEL in a name, UTF-8 too", same && size == written);
        check("layout: the file is text, its version on its first line, a line a place", !strncmp(file, "moonwater desktop layout 1\n", 27) &&
                                                                                             strstr(file, "0\t0\tProjects\t/home/x/Projects\n") &&
                                                                                             strstr(file, "50%25%09tab%0Aline %7F ok") && file[written - 1] == '\n');
        check("layout: a room too small writes nothing, and says how much is needed", icons_layout_format(spot, 3, file, 10) == size);
        {
                struct icons_spot bad[4] = {{-1, 0, {"a", 1, "", 0}}, {0, 0, {".hidden", 7, "", 0}}, {0, 0, {"a/b", 3, "", 0}}, {0, 0, {"ok", 2, NULL, 0}}};
                unsigned long n = icons_layout_format(bad, 4, file, sizeof(file));

                file[n] = 0;
                check("layout: a place with no cell or a name no icon has is not written", !strcmp(file, "moonwater desktop layout 1\n0\t0\tok\t\n"));
        }
        // What is not this file to its last byte is none.
        {
                static const char *const corrupt[] = {
                    "",
                    "moonwater desktop layout 1",
                    "moonwater desktop layout 1\n0\t0\tname\t",
                    "moonwater desktop layout 1\n0\t0\tname\n",
                    "moonwater desktop layout 1\n0\t0\t\t\n",
                    "moonwater desktop layout 1\n0\t0\t.hidden\t\n",
                    "moonwater desktop layout 1\n0\t0\ta/b\t\n",
                    "moonwater desktop layout 1\n-1\t0\ta\t\n",
                    "moonwater desktop layout 1\n00\t0\ta\t\n",
                    "moonwater desktop layout 1\n65536\t0\ta\t\n",
                    "moonwater desktop layout 1\n0\t0\ta%4\t\n",
                    "moonwater desktop layout 1\n0\t0\ta%41\t\n",
                    "moonwater desktop layout 1\n0\t0\ta%00\t\n",
                    "moonwater desktop layout 1\n0\t0\ta\tb\tc\n",
                    "moonwater desktop layout 1\n0\t0\ta\t\n\n",
                    "moonwater desktop layout 01\n",
                    "moonwater desktop layout\n",
                    "Moonwater desktop layout 1\n",
                };
                int all = 1;

                for (size_t k = 0; k < sizeof(corrupt) / sizeof(corrupt[0]); k++)
                        all &= icons_layout_parse(corrupt[k], strlen(corrupt[k]), text, saved, 4) == ICONS_LAYOUT_CORRUPT;
                check("layout: cut short, a line ill made, a name with a slash, a dot first or none, a %XX ill made or of a plain byte, is corrupt", all);
                check("layout: a file of another version is not read", icons_layout_parse("moonwater desktop layout 2\n0\t0\ta\t\n", 34, text, saved, 4) == ICONS_LAYOUT_OTHER);
                check("layout: a file of no places is read as none", icons_layout_parse("moonwater desktop layout 1\n", 27, text, saved, 4) == 0);
        }
        // Noise and mutations of a good file: never past its bytes (the sanitizers' build), and a place read back is one that was written.
        {
                unsigned long long state = 0x2545f4914f6cdd1dull;
                char mutated[512];
                int sound = 1;

                for (int round = 0; round < 200000; round++)
                {
                        unsigned long n = written;
                        long got;

                        state ^= state << 13, state ^= state >> 7, state ^= state << 17;
                        memcpy(mutated, file, n);
                        for (int flips = 1 + (int)(state % 3); flips > 0; flips--)
                                state = state * 6364136223846793005ull + 1442695040888963407ull,
                                mutated[(state >> 33) % n] = (char)(state >> 20);
                        if (state & 64)
                                n = (unsigned long)((state >> 40) % (n + 1));
                        got = icons_layout_parse(mutated, n, text, saved, 4);
                        sound &= got == ICONS_LAYOUT_CORRUPT || got == ICONS_LAYOUT_OTHER || (got >= 0 && got <= 4);
                }
                check("layout: 200000 mutated files are each read whole or found to be none", sound);
        }
}

/*
        The desktop's own steps (as ui/icons.c takes them): its icons in their order with their keys, the layout file read and the
        icons given cells; a move (the drag of an icon) or a shortcut let go on it writes every laid icon's place, and nothing else does.
*/
struct desk
{
        struct icons_key item[16];
        int count, rows, columns, cell[16];
        long read; // what the file was: its places, or ICONS_LAYOUT_CORRUPT / ICONS_LAYOUT_OTHER, -3 for none
};

static void desk_arrange(struct desk *d, int folder)
{
        char file[4096], text[4096];
        struct icons_saved saved[32];
        struct icons_key keys[32];
        int at[64], want[32], count = 0;
        unsigned char claimed[32], taken[256];
        long size = scratch_get(folder, ICONS_LAYOUT_FILE, file, sizeof(file));

        d->read = size < 0 ? -3 : icons_layout_parse(file, (unsigned long)size, text, saved, 32);
        for (long e = 0; PLACES_KEPT && e < d->read && e < 32; e++, count++)
                keys[e] = (struct icons_key){text + saved[e].name, saved[e].name_length, text + saved[e].target, saved[e].target_length},
                at[2 * e] = saved[e].column, at[2 * e + 1] = saved[e].row;
        icons_match(d->item, d->count, keys, at, count, want, claimed);
        icons_place(d->rows, d->columns, d->count, want, d->cell, taken);
}

static int desk_cell(const struct desk *d, const char *name)
{
        for (int k = 0; k < d->count; k++)
                if (d->item[k].name_length == strlen(name) && !memcmp(d->item[k].name, name, d->item[k].name_length))
                        return d->cell[k];
        return -1;
}

static int desk_save(const struct desk *d, int folder, int crash)
{
        struct icons_spot spot[16];
        char bytes[4096];
        unsigned long length;
        struct scratch_disk on = {folder, crash};
        struct icons_disk disk = disk_of(&on);

        for (int k = 0; k < d->count; k++)
                spot[k] = (struct icons_spot){d->cell[k] >= 0 ? d->cell[k] / d->rows : -1, d->cell[k] >= 0 ? d->cell[k] % d->rows : -1, d->item[k]};
        length = icons_layout_format(spot, d->count, bytes, sizeof(bytes));
#ifdef DESKTOP_ICONS_BEFORE
        // Before: written where it is, so a writer killed after its open (crash 2: it has no rename) or in its write leaves what it had.
        (void)disk;
        {
                int handle = openat(folder, ICONS_LAYOUT_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0644);

                if (crash == 2 || handle < 0)
                        _exit(0);
                if (crash == 1)
                        (void)!write(handle, bytes, length / 2), _exit(0);
                return (void)!write(handle, bytes, length), close(handle), 0;
        }
#else
        return icons_save(&disk, ICONS_LAYOUT_FILE, ICONS_LAYOUT_FILE ".new", bytes, length);
#endif
}

// The icon at k moved to a cell (a drag let go there): only to a free cell; then every laid icon's place is written.
static int desk_move(struct desk *d, int folder, const char *name, int column, int row)
{
        int to = column * d->rows + row;

        for (int k = 0; k < d->count; k++)
                if (d->cell[k] == to)
                        return 0;
        for (int k = 0; k < d->count; k++)
                if (d->item[k].name_length == strlen(name) && !memcmp(d->item[k].name, name, d->item[k].name_length))
                        d->cell[k] = to;
        return desk_save(d, folder, 0) == 0;
}

static void desk_item(struct desk *d, int at, const char *name, const char *target)
{
        memmove(&d->item[at + 1], &d->item[at], sizeof(d->item[0]) * (size_t)(d->count - at));
        d->item[at] = (struct icons_key){name, strlen(name), target ? target : "", target ? strlen(target) : 0};
        d->count++;
}

static void desk_drop(struct desk *d, const char *name)
{
        for (int k = 0; k < d->count; k++)
                if (d->item[k].name_length == strlen(name) && !memcmp(d->item[k].name, name, d->item[k].name_length))
                {
                        memmove(&d->item[k], &d->item[k + 1], sizeof(d->item[0]) * (size_t)(d->count - k - 1));
                        d->count--;
                        return;
                }
}

static void check_layout(void)
{
        char home[1100], before[4096], after[4096];
        int folder = scratch_folder("home", home, sizeof(home)), fresh = 1;
        struct desk d = {.rows = 4, .columns = 3};
        struct stat facts;

        // Folders first, then files, by name: as icons_before orders them.
        desk_item(&d, 0, "Projects", "/home/x/Projects");
        desk_item(&d, 1, "Photos", NULL);
        desk_item(&d, 2, "a.txt", NULL);
        desk_item(&d, 3, "b.txt", NULL);
        desk_arrange(&d, folder);
        for (int k = 0; k < d.count; k++)
                fresh &= d.cell[k] == k;
        check("layout: with no file the icons are on the grid in their order", fresh && d.read == -3);

        // A person drags Projects to the third column, second row, and b.txt to the second column's top.
        check("layout: a drag to a free cell is kept, and writes the file", desk_move(&d, folder, "Projects", 2, 1) && desk_move(&d, folder, "b.txt", 1, 0));
        check("layout: a drag onto another icon's cell moves nothing and writes nothing", !desk_move(&d, folder, "a.txt", 1, 0));
        check("layout: the file is the desktop's alone", fstatat(folder, ICONS_LAYOUT_FILE, &facts, AT_SYMLINK_NOFOLLOW) == 0 && (facts.st_mode & 0777) == 0600 &&
                                                              S_ISREG(facts.st_mode));
        desk_arrange(&d, folder);
        check("layout: read again (a relist, a reboot), every icon is where it was put", desk_cell(&d, "Projects") == 2 * 4 + 1 && desk_cell(&d, "b.txt") == 1 * 4 + 0 &&
                                                                                          desk_cell(&d, "Photos") == 1 && desk_cell(&d, "a.txt") == 2);

        // A folder comes whose name is first in the order: it takes the next free cell, and no icon that was put moves.
        desk_item(&d, 0, "Archive", NULL);
        desk_arrange(&d, folder);
        check("layout: an icon that comes takes the next free cell and moves none that was put", desk_cell(&d, "Archive") == 0 && desk_cell(&d, "Projects") == 9 &&
                                                                                                    desk_cell(&d, "b.txt") == 4 && desk_cell(&d, "Photos") == 1 &&
                                                                                                    desk_cell(&d, "a.txt") == 2);
        scratch_get(folder, ICONS_LAYOUT_FILE, before, sizeof(before));
        check("layout: and the file is not written by that reading", !strstr(before, "Archive"));

        // The link Projects renamed Work (a rename is a name gone and a name come): its place by the target it points to.
        desk_drop(&d, "Projects");
        desk_item(&d, 2, "Work", "/home/x/Projects");
        desk_arrange(&d, folder);
        check("layout: a link renamed keeps its place, by its target", desk_cell(&d, "Work") == 9);
        desk_drop(&d, "Work");
        desk_item(&d, 2, "Projects", "/home/x/Projects");
        desk_arrange(&d, folder);
        check("layout: a link made again under its name keeps its place", desk_cell(&d, "Projects") == 9);
        desk_drop(&d, "Projects");
        desk_item(&d, 2, "Projects", "/home/x/Elsewhere");
        desk_item(&d, 3, "Works", "/home/x/Projects");
        desk_arrange(&d, folder);
        check("layout: by name before target: a link of the same name to another target has the name's place, and the target's goes no other way",
              desk_cell(&d, "Projects") == 9 && desk_cell(&d, "Works") != 9);
        desk_drop(&d, "Works");

        // a.txt removed: its place stays in the file until the next save, which drops it.
        desk_drop(&d, "a.txt");
        desk_arrange(&d, folder);
        scratch_get(folder, ICONS_LAYOUT_FILE, before, sizeof(before));
        desk_move(&d, folder, "Photos", 0, 3);
        scratch_get(folder, ICONS_LAYOUT_FILE, after, sizeof(after));
        check("layout: a removed icon's place is dropped at the next save", strstr(before, "\ta.txt\t") && !strstr(after, "\ta.txt\t") && strstr(after, "\tPhotos\t"));

        // A smaller screen: a place off its grid gives that icon the next free cell, and the file keeps the place.
        d.rows = 2, d.columns = 2;
        desk_arrange(&d, folder);
        check("layout: a place off a smaller grid has the next free cell, and the place stays in the file", desk_cell(&d, "Projects") >= 0 && desk_cell(&d, "Projects") < 4 &&
                                                                                                                  strstr(after, "2\t1\tProjects\t"));
        d.rows = 4, d.columns = 3;

        // A file not of this version, or not one at all: the grid, said once, and the file left as it is.
        scratch_put(folder, ICONS_LAYOUT_FILE, "moonwater desktop layout 1\n0\t0\tPhotos\n");
        desk_arrange(&d, folder);
        fresh = 1;
        for (int k = 0; k < d.count; k++)
                fresh &= d.cell[k] == k;
        scratch_get(folder, ICONS_LAYOUT_FILE, after, sizeof(after));
        check("layout: a corrupt file is ignored: the icons are on the grid in their order",
              fresh && d.read == ICONS_LAYOUT_CORRUPT && !strcmp(after, "moonwater desktop layout 1\n0\t0\tPhotos\n"));
        scratch_put(folder, ICONS_LAYOUT_FILE, "moonwater desktop layout 7\n0\t2\tPhotos\t\n");
        desk_arrange(&d, folder);
        check("layout: so is a file of another version, and neither is written by a reading",
              d.read == ICONS_LAYOUT_OTHER && desk_cell(&d, "Photos") == 1 && scratch_get(folder, ICONS_LAYOUT_FILE, after, sizeof(after)) > 0 &&
                  !strcmp(after, "moonwater desktop layout 7\n0\t2\tPhotos\t\n"));
        desk_move(&d, folder, "Photos", 2, 3);
        desk_arrange(&d, folder);
        check("layout: a move then writes a file of this version in its place", d.read == d.count && desk_cell(&d, "Photos") == 11);

        // Two places kept at one cell (a file put together by hand): the first in the order has it.
        scratch_put(folder, ICONS_LAYOUT_FILE, "moonwater desktop layout 1\n1\t1\tb.txt\t\n1\t1\tArchive\t\n");
        desk_arrange(&d, folder);
        check("layout: two icons kept at one cell: the first in the order has it, the other the next free cell",
              desk_cell(&d, "Archive") == 5 && desk_cell(&d, "b.txt") != 5 && desk_cell(&d, "b.txt") >= 0);
        close(folder);
}

// Killed between the write and the rename, or in the write: the file is the old one whole, and the next save the new one whole.
static int save_killed(int folder, int crash, struct desk *d, const char *old)
{
        char now[4096];
        pid_t child;
        int status = 0;

        scratch_put(folder, ICONS_LAYOUT_FILE, old);
        if ((child = fork()) == 0)
                _exit(desk_save(d, folder, crash) == 0 ? 9 : 8); // a save that came back was not killed
        waitpid(child, &status, 0);
        return WIFEXITED(status) && WEXITSTATUS(status) == 0 && scratch_get(folder, ICONS_LAYOUT_FILE, now, sizeof(now)) >= 0 && !strcmp(now, old);
}

static void check_save(void)
{
        static const char old[] = "moonwater desktop layout 1\n0\t0\tOld one\t\n";
        char home[1100], now[4096], victim[2300];
        int folder = scratch_folder("save", home, sizeof(home)), victim_ok;
        struct desk d = {.rows = 4, .columns = 3};
        struct stat facts;

        for (int k = 0; k < 12; k++)
        {
                static char names[12][16];

                snprintf(names[k], sizeof(names[k]), "file %02d", k);
                desk_item(&d, k, names[k], NULL);
        }
        d.count = 12;
        for (int k = 0; k < 12; k++)
                d.cell[k] = 11 - k;
        check("save: killed between the write and the rename, the file is the old one, whole", save_killed(folder, 2, &d, old));
        check("save: and only the stage beside it is left", fstatat(folder, ICONS_LAYOUT_FILE ".new", &facts, AT_SYMLINK_NOFOLLOW) == 0);
        check("save: killed part way through the write, the file is the old one, whole", save_killed(folder, 1, &d, old));
        check("save: the next save takes the stage away, and the file is the new one whole",
              desk_save(&d, folder, 0) == 0 && fstatat(folder, ICONS_LAYOUT_FILE ".new", &facts, AT_SYMLINK_NOFOLLOW) != 0 &&
                  scratch_get(folder, ICONS_LAYOUT_FILE, now, sizeof(now)) > 0 && icons_layout_parse(now, strlen(now), victim, NULL, 0) == 12);
        // A stage that is a link to some other file (planted beside it) is taken away, never written through.
        scratch_put(folder, "victim", "untouched\n");
        snprintf(victim, sizeof(victim), "%s/victim", home);
        unlinkat(folder, ICONS_LAYOUT_FILE ".new", 0), symlinkat(victim, folder, ICONS_LAYOUT_FILE ".new");
        victim_ok = desk_save(&d, folder, 0) == 0 && scratch_get(folder, "victim", now, sizeof(now)) > 0 && !strcmp(now, "untouched\n");
        check("save: a stage that is a link is taken away and never written through", victim_ok);
        close(folder);
}

/* ---- cells: the drop of an icon, and the arrows ---- */

static void check_cells(void)
{
        unsigned long long state = 0x853c49e6748fea9bull;
        int own = 1, outside = 1, edges = 1;

        for (int round = 0; round < 20000; round++)
        {
                int room[4], cell_w, cell_h, gap, margin, rtl, rows, columns, place[2], cell[2];

                state ^= state << 13, state ^= state >> 7, state ^= state << 17;
                room[0] = (int)(state % 4000) - 2000, room[1] = (int)((state >> 12) % 2000) - 1000;
                room[2] = 100 + (int)((state >> 23) % 4000), room[3] = 100 + (int)((state >> 35) % 2400);
                cell_w = 40 + (int)((state >> 13) % 200), cell_h = 40 + (int)((state >> 29) % 200), gap = (int)((state >> 41) % 24), margin = (int)((state >> 47) % 48);
                rtl = (int)(state >> 63);
                rows = icons_rows(room, cell_h, gap, margin), columns = icons_columns(room, cell_w, gap, margin);
                for (int c = 0; c < columns; c++)
                        for (int r = 0; r < rows; r++)
                        {
                                icons_cell_place(room, cell_w, cell_h, gap, margin, rtl, c, r, place);
                                own &= icons_cell_at(room, cell_w, cell_h, gap, margin, rtl, place[0], place[1], cell) && cell[0] == c && cell[1] == r;
                                own &= icons_cell_at(room, cell_w, cell_h, gap, margin, rtl, place[0] + cell_w - 1, place[1] + cell_h - 1, cell) && cell[0] == c &&
                                       cell[1] == r;
                        }
                outside &= !icons_cell_at(room, cell_w, cell_h, gap, margin, rtl, room[0] - 1, room[1], cell) &&
                           !icons_cell_at(room, cell_w, cell_h, gap, margin, rtl, room[0], room[1] + room[3], cell);
                if (rows > 0 && columns > 0)
                        edges &= icons_cell_at(room, cell_w, cell_h, gap, margin, rtl, room[0], room[1], cell) && cell[0] == (rtl ? 0 : columns - 1) && cell[1] == 0 &&
                                 icons_cell_at(room, cell_w, cell_h, gap, margin, rtl, room[0] + room[2] - 1, room[1] + room[3] - 1, cell) &&
                                 cell[0] == (rtl ? columns - 1 : 0) && cell[1] == rows - 1;
        }
        check("cells: every point of a cell is that cell's, in 20000 random rooms, both ways of reading", own);
        check("cells: a point outside the room is no cell (an icon let go there is put nowhere)", outside);
        check("cells: the room's corners and margins are the nearest whole cell's", edges);
        {
                const int room[4] = {0, 0, 1920, 1032};
                int cell[2], place[2];

                icons_cell_place(room, 96, 84, 8, 16, 0, 0, 0, place);
                check("cells: the gap between two cells is split between them", icons_cell_at(room, 96, 84, 8, 16, 0, place[0] - 3, place[1] + 10, cell) && cell[0] == 0 &&
                                                                                    icons_cell_at(room, 96, 84, 8, 16, 0, place[0] - 5, place[1] + 10, cell) && cell[0] == 1);
                check("cells: icons_lay is the grid's cells in order", place[0] == 1920 - 16 - 96 && place[1] == 16);
        }
        // icons_place: with nothing kept, icon k has cell k; more icons than cells, the rest none.
        {
                int cell[20], all = 1, want[40];
                unsigned char taken[12];

                for (int k = 0; k < 40; k++)
                        want[k] = -1;
                all = icons_place(4, 3, 20, want, cell, taken) == 12;
                for (int k = 0; k < 20; k++)
                        all &= cell[k] == (k < 12 ? k : -1);
                check("place: with no place kept, icon k has cell k, and those past the grid none", all);
                want[2 * 5] = 0, want[2 * 5 + 1] = 0, want[2 * 0] = 9, want[2 * 0 + 1] = 0;
                icons_place(4, 3, 3, want, cell, taken);
                check("place: a place off the grid is none, a kept one is the icon's", cell[0] == 0 && cell[1] == 1 && cell[2] == 2);
                icons_place(4, 3, 6, want, cell, taken);
                check("place: an icon kept at a cell has it, the icons before take the free cells round it", cell[5] == 0 && cell[0] == 1 && cell[1] == 2);
                check("place: a grid of no cells lays none", icons_place(0, 3, 3, want, cell, taken) == 0 && cell[0] == -1);
        }
}

static void check_step_cells(void)
{
        int cell[64], same = 1;

        for (int laid = 1; laid <= 40; laid++)
                for (int rows = 1; rows <= 7; rows++)
                {
                        for (int k = 0; k < laid; k++)
                                cell[k] = k;
                        for (int at = -1; at <= laid; at++)
                                for (int rtl = 0; rtl < 2; rtl++)
                                        for (int dir = 0; dir < 5; dir++)
                                        {
                                                int dx = dir == 1 ? -1 : dir == 2 ? 1 : 0, dy = dir == 3 ? -1 : dir == 4 ? 1 : 0;

                                                same &= icons_step_cells(at, laid, cell, rows, dx, dy, rtl) == icons_step(at, laid, rows, dx, dy, rtl);
                                        }
                }
        check("step: on the grid with no place kept, an arrow goes where it went, every icon, every arrow, both ways of reading", same);
        // Columns of 4: icon 0 at column 0 row 0, icon 1 at column 0 row 3, icon 2 at column 2 row 2, icon 3 at column 2 row 0.
        cell[0] = 0, cell[1] = 3, cell[2] = 2 * 4 + 2, cell[3] = 2 * 4 + 0;
        check("step: down goes past empty cells to the next icon of the column", icons_step_cells(0, 4, cell, 4, 0, 1, 0) == 1 && icons_step_cells(1, 4, cell, 4, 0, 1, 0) == 1);
        check("step: left goes past an empty column to the icon nearest its row", icons_step_cells(1, 4, cell, 4, -1, 0, 0) == 2 && icons_step_cells(0, 4, cell, 4, -1, 0, 0) == 3);
        check("step: right back, and reading from the right the other way", icons_step_cells(2, 4, cell, 4, 1, 0, 0) == 1 && icons_step_cells(1, 4, cell, 4, 1, 0, 1) == 2);
        check("step: with nothing chosen, the first cell's icon; Home and End the first and last cells'",
              icons_step_cells(-1, 4, cell, 4, 0, 1, 0) == 0 && icons_end_cell(4, cell, 0) == 0 && icons_end_cell(4, cell, 1) == 2 && icons_end_cell(0, cell, 1) == -1);
}

// The scratch folder taken away at the end, what is in it first (a link is taken away, never followed).
static void scratch_clear(int at, const char *name)
{
        int handle = openat(at, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
        DIR *folder = handle >= 0 ? fdopendir(handle) : NULL;
        struct dirent *entry;

        while (folder && (entry = readdir(folder)))
        {
                struct stat facts;

                if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
                        continue;
                if (fstatat(handle, entry->d_name, &facts, AT_SYMLINK_NOFOLLOW) == 0 && S_ISDIR(facts.st_mode))
                        scratch_clear(handle, entry->d_name);
                else
                        unlinkat(handle, entry->d_name, 0);
        }
        if (folder)
                closedir(folder);
        else if (handle >= 0)
                close(handle);
        unlinkat(at, name, AT_REMOVEDIR);
}

int main(void)
{
        const char *tmp = getenv("TMPDIR");

        snprintf(scratch, sizeof(scratch), "%s/desktop_icons.XXXXXX", tmp && tmp[0] ? tmp : "/tmp");
        if (!mkdtemp(scratch))
                return printf("desktop icons: no scratch folder: %s\n", strerror(errno)), 2;
        check_lay();
        check_hit_and_box();
        check_step();
        check_drives();
        check_names();
        check_press();
        check_links();
        check_link_names();
        check_make();
        check_layout_text();
        check_layout();
        check_save();
        check_cells();
        check_step_cells();
        scratch_clear(AT_FDCWD, scratch);
        printf("desktop icons: %d passed, %d failed\n", passed, failed);
        return failed != 0;
}
