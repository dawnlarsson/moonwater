/*
        The desktop's icons, their arithmetic alone (src/canvas/ui/icons.h): where each icon is laid in the room a screen leaves
        beside its taskbar (never under the taskbar, never off the screen, never over another), which icon a point is on, where an
        arrow moves the choice, which mounts are drives shown on the desktop, which names are icons and in what order. Hosted: any C
        compiler, no lib.c, no box.

        Build & run, from the repository's root:
          cc -std=c11 -O2 -Wall -Wextra -Werror test/icons_icons.c -o /tmp/icons_icons && /tmp/icons_icons
          cc -std=c11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror test/icons_icons.c -o /tmp/icons_icons_san && /tmp/icons_icons_san
*/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
                int rows = icons_rows(room, 84, 8, 16), laid = icons_lay(room, 96, 84, 8, 16, 0, rows + 1, place);

                check("lay: the first icon is at the top right, margin in", laid == rows + 1 && place[0] == 1920 - 16 - 96 && place[1] == 16);
                check("lay: the second is under the first, a gap down", place[2] == place[0] && place[3] == 16 + 84 + 8);
                check("lay: a column is as many as fit whole above the taskbar", rows == (1032 - 32 + 8) / (84 + 8) && 16 + rows * 92 - 8 <= 1032 - 16);
                check("lay: the icon after a full column starts the next one, to its left", place[2 * rows] == place[0] - 104 && place[2 * rows + 1] == 16);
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
        check("box: is no larger than they are: two columns, the second one icon short of full",
              box[0] == place[2 * (laid - 1)] && box[1] == 16 && box[0] + box[2] == 1920 - 16 && box[3] == rows * 92 - 8 && laid == 2 * rows - (2 * rows - 30));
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

int main(void)
{
        check_lay();
        check_hit_and_box();
        check_step();
        check_drives();
        check_names();
        check_press();
        printf("desktop icons: %d passed, %d failed\n", passed, failed);
        return failed != 0;
}
