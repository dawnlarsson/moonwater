#ifndef MOONWATER_CANVAS_UI_ICONS_H
#define MOONWATER_CANVAS_UI_ICONS_H

/*
        The desktop's icons as arithmetic alone (ui/icons.c reads them and draws them; the compositor lays their picture under every
        window): where each icon goes in the room a screen leaves beside its taskbar, which icon a point is on, where an arrow moves the
        choice, which mounts are drives a person plugs in, which names are shown and in what order. Nothing here reads a file, the kit or
        the compositor, so test/icons_icons.c builds it on its own with any C compiler.

        The icons stand in columns down from the room's top, the first column at the edge a language starts from (the right, or the left
        where it reads from the right), margin from the room's edges and gap apart. Only an icon that fits whole is laid: none crosses
        the room's edge, so none is under the taskbar or off the screen, and the rest are not laid at all.
*/

// How many icons stand in a column of the room (x, y, w, h), and how many columns it holds: 0 when not one fits.
static inline int icons_rows(const int room[4], int cell_h, int gap, int margin)
{
        long inner = (long)room[3] - 2l * margin;

        return cell_h <= 0 || gap < 0 || margin < 0 || inner < cell_h ? 0 : (int)((inner + gap) / ((long)cell_h + gap));
}

static inline int icons_columns(const int room[4], int cell_w, int gap, int margin)
{
        long inner = (long)room[2] - 2l * margin;

        return cell_w <= 0 || gap < 0 || margin < 0 || inner < cell_w ? 0 : (int)((inner + gap) / ((long)cell_w + gap));
}

// count icons laid in the room, each one's top left at place[2k] and place[2k + 1]: how many are laid, those that fit whole.
static inline int icons_lay(const int room[4], int cell_w, int cell_h, int gap, int margin, int rtl, int count, int *place)
{
        int rows = icons_rows(room, cell_h, gap, margin), columns = icons_columns(room, cell_w, gap, margin);
        long fit = (long)rows * columns;

        if (!place || count <= 0 || fit <= 0)
                return 0;
        if (fit > count)
                fit = count;
        for (int k = 0; k < (int)fit; k++)
        {
                long column = k / rows, row = k % rows, step = (long)cell_w + gap;

                place[2 * k] = (int)(rtl ? (long)room[0] + margin + column * step : (long)room[0] + room[2] - margin - cell_w - column * step);
                place[2 * k + 1] = (int)((long)room[1] + margin + row * ((long)cell_h + gap));
        }
        return (int)fit;
}

// The icon of laid a point (x, y) is on, -1 for none: the gap between two is no icon's.
static inline int icons_at(const int *place, int laid, int cell_w, int cell_h, int x, int y)
{
        for (int k = 0; place && k < laid; k++)
                if (x >= place[2 * k] && x < place[2 * k] + cell_w && y >= place[2 * k + 1] && y < place[2 * k + 1] + cell_h)
                        return k;
        return -1;
}

// The box every laid icon is in, x, y, w and h; w and h 0 with none laid.
static inline void icons_box(const int *place, int laid, int cell_w, int cell_h, int box[4])
{
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;

        for (int k = 0; place && k < laid; k++)
        {
                int x = place[2 * k], y = place[2 * k + 1];

                x0 = !k || x < x0 ? x : x0, y0 = !k || y < y0 ? y : y0;
                x1 = !k || x + cell_w > x1 ? x + cell_w : x1, y1 = !k || y + cell_h > y1 ? y + cell_h : y1;
        }
        box[0] = x0, box[1] = y0, box[2] = x1 - x0, box[3] = y1 - y0;
}

/*
        Where an arrow moves the choice from at, of laid icons in columns of rows: dy -1 up and 1 down within its column, dx -1 left and
        1 right to the next column that way (the first column is at the right, or at the left where the language reads from the right),
        to its last icon where that column is shorter. at itself where there is nothing that way; 0 when nothing was chosen.
*/
static inline int icons_step(int at, int laid, int rows, int dx, int dy, int rtl)
{
        int next;

        if (laid <= 0 || rows <= 0)
                return -1;
        if (at < 0 || at >= laid)
                return 0;
        if (dy)
        {
                next = at + (dy < 0 ? -1 : 1);
                return next >= 0 && next < laid && next / rows == at / rows ? next : at;
        }
        if (!dx)
                return at;
        next = at + ((dx < 0) == !rtl ? rows : -rows);
        if (next < 0)
                return at;
        if (next >= laid)
                return (laid - 1) / rows == at / rows + 1 ? laid - 1 : at;
        return next;
}

// Whether a mount's folder is a drive a person opened to plug in and take away: one in /run/media, where moonwater device open (Files'
// Open of a stick, a card or a disc) mounts it at /run/media/USER/NAME, as Files' Removable band has a machine's mounts.
static inline int icons_mount_shown(const char *path)
{
        static const char media[] = "/run/media/";
        int at = 0, slashes = 0;

        if (!path)
                return 0;
        for (; media[at]; at++)
                if (path[at] != media[at])
                        return 0;
        // A user's folder and a name in it, each a name and not a step up: /run/media/USER/NAME.
        for (int start = at; path[at]; at++)
                if (path[at] == '/')
                {
                        if (at == start || (at - start == 1 && path[start] == '.') || (at - start == 2 && path[start] == '.' && path[start + 1] == '.'))
                                return 0;
                        slashes++, start = at + 1;
                }
                else if (!path[at + 1] && ((at == start && path[at] == '.') || (at == start + 1 && path[start] == '.' && path[at] == '.')))
                        return 0;
        return slashes == 1 && path[at - 1] != '/';
}

// Whether a name of the desktop folder is an icon: not . or .., and not one a dot hides, as Files hides them.
static inline int icons_name_shown(const char *name)
{
        return name && name[0] && name[0] != '.';
}

// Whether icon a goes before icon b: folders first, then by name, byte by byte (a shorter name first where one starts the other).
static inline int icons_before(int a_folder, const char *a, int b_folder, const char *b)
{
        if (!a_folder != !b_folder)
                return a_folder != 0;
        for (; *a && *a == *b; a++, b++)
                ;
        return (unsigned char)*a < (unsigned char)*b;
}

/*
        Whether a second press opens: it is on the icon the press before chose. A press is found by its place (icons_at), and the folder
        may be read again between the two presses of a double press: a file come or gone moves every icon after it (icons_before's
        order), the place then holds another icon, and a double press opened whatever had slid under the hand, for anything that can
        put a file in the folder at the right moment. The icon chosen is kept by its name across a reading, so at the second press
        chosen is where the first press's icon is now: the place pressed is that icon only when the two are one.
*/
static inline int icons_press_again(int at, int chosen)
{
        return at >= 0 && at == chosen;
}

/*
        Whether an icon is opened at all, by the mode of what it is (a link's: of what it points to): a folder and a plain file are; a
        device, a pipe and a socket are not, as Files hands none of them on. The open tool opens what it is handed to tell its type.
*/
static inline int icons_mode_opens(unsigned int mode)
{
        unsigned int type = mode & 0170000u;

        return type == 0040000u || type == 0100000u;
}

#endif /* MOONWATER_CANVAS_UI_ICONS_H */
