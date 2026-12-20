#ifndef MOONWATER_CANVAS_UI_ICONS_H
#define MOONWATER_CANVAS_UI_ICONS_H

/*
        The desktop's icons as arithmetic alone (ui/icons.c reads them and draws them; the compositor lays their picture under every
        window): where each icon goes in the room a screen leaves beside its taskbar, which icon a point is on, where an arrow moves the
        choice, which mounts are drives a person plugs in, which names are shown and in what order, what a name of the folder is (a
        link, and a link to nothing), where a person put each icon (the layout file: its words, its reading, and the cells it gives),
        and how a shortcut and the layout file are written. Nothing here opens a file, the kit or the compositor: what is written is
        written through the calls a struct icons_disk is handed, so test/desktop_icons.c builds it on its own with any C compiler and
        writes into a scratch folder of its own.

        The icons stand in a grid of cells, columns down from the room's top, the first column at the edge a language starts from (the
        right, or the left where it reads from the right), margin from the room's edges and gap apart. Only an icon that fits whole is
        laid: none crosses the room's edge, so none is under the taskbar or off the screen, and the rest are not laid at all. With no
        place kept an icon has the next cell down the columns in the order of icons_before; with one (a person dragged it there) it
        has that cell while it is one of the grid's.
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

// The top left of the cell column, row of the room's grid (column 0 at the edge the language starts from), at place[0] and place[1].
// Distributes columns and rows evenly from margin to margin so all four corners of the desktop are always occupied.
static inline void icons_cell_place(const int room[4], int cell_w, int cell_h, int gap, int margin, int rtl, int column, int row, int *place)
{
        int cols = icons_columns(room, cell_w, gap, margin), rows = icons_rows(room, cell_h, gap, margin);
        long span_x = (long)room[2] - 2l * margin - cell_w;
        long span_y = (long)room[3] - 2l * margin - cell_h;
        long off_x = cols > 1 ? (span_x * column) / (cols - 1) : 0;
        long off_y = rows > 1 ? (span_y * row) / (rows - 1) : 0;

        place[0] = (int)(rtl ? (long)room[0] + margin + off_x : (long)room[0] + room[2] - margin - cell_w - off_x);
        place[1] = (int)((long)room[1] + margin + off_y);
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
                icons_cell_place(room, cell_w, cell_h, gap, margin, rtl, k / rows, k % rows, place + 2 * k);
        return (int)fit;
}

/*
        The cell of the room's grid a point is in, its column and row at cell[0] and cell[1]: matches icons_cell_place's
        even distribution across the full desktop room so every pixel of a cell maps to that cell and gaps split evenly.
*/
static inline int icons_axis_at(long u, int cell, int n, long span)
{
        long k, lo, hi;

        if (n <= 1 || span <= 0 || u <= 0)
                return 0;
        if (u >= span)
                return n - 1;
        k = (u * (n - 1)) / span;
        lo = (span * k) / (n - 1);
        hi = (span * (k + 1)) / (n - 1);
        return (int)(u < (lo + cell + hi) / 2 ? k : k + 1);
}

static inline int icons_cell_at(const int room[4], int cell_w, int cell_h, int gap, int margin, int rtl, int x, int y, int *cell)
{
        int rows = icons_rows(room, cell_h, gap, margin), columns = icons_columns(room, cell_w, gap, margin);
        long span_x = (long)room[2] - 2l * margin - cell_w;
        long span_y = (long)room[3] - 2l * margin - cell_h;
        long along, down;

        if (rows <= 0 || columns <= 0 || x < room[0] || y < room[1] || (long)x >= (long)room[0] + room[2] || (long)y >= (long)room[1] + room[3])
                return 0;
        along = rtl ? (long)x - ((long)room[0] + margin) : ((long)room[0] + room[2] - margin - 1) - (long)x;
        down = (long)y - ((long)room[1] + margin);
        cell[0] = icons_axis_at(along, cell_w, columns, span_x);
        cell[1] = icons_axis_at(down, cell_h, rows, span_y);
        return 1;
}

/*
        The cells of count icons in their order (icons_before's), each column * rows + row at cell[k], or -1 for one the grid has no room
        for. An icon with a place kept, want[2k] and want[2k + 1] its column and row (-1 for none), has it where that is a cell of the grid
        and no icon before it has it; every other icon has the first cell free, down the columns from the first, so an icon that comes
        takes the next free cell and moves none that was put. taken: rows * columns bytes for the work. Answers how many have a cell.
*/
static inline int icons_place(int rows, int columns, int count, const int *want, int *cell, unsigned char *taken)
{
        long cells = (long)rows * columns, next = 0;
        int laid = 0;

        for (long at = 0; at < cells && taken; at++)
                taken[at] = 0;
        for (int k = 0; k < count; k++)
        {
                int column = want ? want[2 * k] : -1, row = want ? want[2 * k + 1] : -1;

                cell[k] = -2;
                if (cells > 0 && taken && column >= 0 && row >= 0 && column < columns && row < rows && !taken[(long)column * rows + row])
                        cell[k] = column * rows + row, taken[cell[k]] = 1, laid++;
        }
        for (int k = 0; k < count; k++)
                if (cell[k] == -2)
                {
                        while (taken && next < cells && taken[next])
                                next++;
                        cell[k] = taken && next < cells ? (int)next : -1;
                        if (cell[k] >= 0)
                                taken[next] = 1, laid++;
                }
        return laid;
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

/*
        The same, of laid icons at any cells (icons_place's, column * rows + row): dy to the nearest icon above or below in its column, dx
        to the nearest column that way that has an icon, and in it the icon nearest its row (the upper of two as near). Where every icon has
        the cell of its place in the order, as with no place kept, it is icons_step's move for every move (test/desktop_icons.c holds it
        so). With nothing chosen, the icon of the first cell.
*/
static inline int icons_step_cells(int at, int laid, const int *cell, int rows, int dx, int dy, int rtl)
{
        int best = -1, column, row, toward;
        long best_far = 0, best_row = 0;

        if (laid <= 0 || rows <= 0 || !cell)
                return -1;
        if (at < 0 || at >= laid)
        {
                for (int k = 0; k < laid; k++)
                        best = best < 0 || cell[k] < cell[best] ? k : best;
                return best;
        }
        column = cell[at] / rows, row = cell[at] % rows;
        if (!dy && !dx)
                return at;
        toward = (dx < 0) == !rtl ? 1 : -1; // columns are counted from the start edge: the right, or the left reading from the right
        for (int k = 0; k < laid; k++)
        {
                long c = cell[k] / rows, r = cell[k] % rows, far, across;

                if (k == at)
                        continue;
                if (dy)
                {
                        if (c != column || (dy < 0 ? r >= row : r <= row))
                                continue;
                        far = r > row ? r - row : row - r, across = 0;
                }
                else
                {
                        if ((c - column) * toward <= 0)
                                continue;
                        far = (c - column) * toward, across = r > row ? r - row : row - r;
                }
                if (best < 0 || far < best_far || (far == best_far && (across < best_row || (across == best_row && r < cell[best] % rows))))
                        best = k, best_far = far, best_row = across;
        }
        return best < 0 ? at : best;
}

// The icon of the first cell (last 0) or the last (last 1) of laid icons: where Home and End go. -1 with none laid.
static inline int icons_end_cell(int laid, const int *cell, int last)
{
        int best = -1;

        for (int k = 0; cell && k < laid; k++)
                best = best < 0 || (last ? cell[k] > cell[best] : cell[k] < cell[best]) ? k : best;
        return best;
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

/*
        What a name of the folder is as an icon. lmode is what a look at the name says without following it (lstat's): a symbolic link is
        told from what it points to by that alone. For a link, found says whether a look that follows it found its target, and mode is
        the target's mode. A link is an icon with the link's own name and the kit's arrow, drawn and ordered by its target (a link to a
        folder is a folder, and Files opens it), opened by its target's mode as a file is, so a link to a device, a pipe or a socket is
        never handed on. A link to nothing (its target gone, or a loop of links) is missing: dimmed, said so, and opened by nothing. The
        desktop never reads what a link's target holds: a link to a folder is one icon, not the folder's names.
*/
struct icons_kind
{
        unsigned int mode;     // the mode its symbol is drawn by: its own, a link's target's, a plain file's for a link to nothing
        unsigned char linked;  // a symbolic link
        unsigned char missing; // a link to nothing
        unsigned char folder;  // a folder or a link to one
        unsigned char opens;   // handed to the open tool (icons_mode_opens of mode); never a link to nothing
};

static inline struct icons_kind icons_entry(unsigned int lmode, int found, unsigned int mode)
{
        struct icons_kind kind = {lmode, 0, 0, 0, 0};

        if ((lmode & 0170000u) == 0120000u)
        {
                kind.linked = 1;
                if (!found)
                        return kind.mode = 0100000u, kind.missing = 1, kind;
                kind.mode = mode;
        }
        kind.folder = (kind.mode & 0170000u) == 0040000u;
        kind.opens = icons_mode_opens(kind.mode);
        return kind;
}

/*
        The path an opened link hands the open tool: its target, as the link says it (text, length), from the folder it is in when it does
        not start at /. 0 when it does not fit path's room, or the link says nothing.
*/
static inline int icons_link_path(const char *folder, const char *text, unsigned long length, char *path, unsigned long room)
{
        unsigned long head = 0, at = 0;

        if (!text || !length || !path || !room)
                return 0;
        if (text[0] != '/')
        {
                for (; folder && folder[head]; head++)
                        ;
                if (head + (head && folder[head - 1] == '/' ? 0 : 1) + length + 1 > room)
                        return 0;
                for (; at < head; at++)
                        path[at] = folder[at];
                if (!head || path[head - 1] != '/')
                        path[at++] = '/';
        }
        else if (length + 1 > room)
                return 0;
        for (unsigned long k = 0; k < length; k++)
                path[at++] = text[k];
        path[at] = 0;
        return 1;
}

/*
        A shortcut's name: the last name of the path it opens, trailing slashes left off, and the dots a hidden name starts with too so
        that it is an icon (icons_name_shown). Its start at *name and its length; 0 for none (/ alone, an empty path, a name of dots).
*/
static inline unsigned long icons_link_name(const char *path, const char **name)
{
        unsigned long length = 0, start;

        for (; path && path[length]; length++)
                ;
        while (length > 0 && path[length - 1] == '/')
                length--;
        for (start = length; start > 0 && path[start - 1] != '/';)
                start--;
        while (start < length && path[start] == '.')
                start++;
        *name = path ? path + start : path;
        return length - start;
}

// Whether a shortcut may have this name: one name (no slash), an icon's (no leading dot, icons_name_shown), and no longer than a
// name may be (255 bytes).
static inline int icons_link_name_ok(const char *name)
{
        unsigned long length = 0;

        if (!icons_name_shown(name))
                return 0;
        for (; name[length]; length++)
                if (name[length] == '/')
                        return 0;
        return length <= 255;
}

/*
        An icon's keys in the layout file: its name in the folder, and for a link the target the link says (target_length 0 for an icon
        that is no link). An icon is its saved place's by its name; a link that no saved name is, by its target, so a link renamed, or
        made again under another name, keeps the place it had.
*/
struct icons_key
{
        const char *name;
        unsigned long name_length;
        const char *target;
        unsigned long target_length;
};

static inline int icons_same(const char *a, unsigned long a_length, const char *b, unsigned long b_length)
{
        if (a_length != b_length)
                return 0;
        for (unsigned long at = 0; at < a_length; at++)
                if (a[at] != b[at])
                        return 0;
        return 1;
}

/*
        The places kept for count icons (item), from saved_count entries of the file (saved, each one's column and row at saved_at[2e]
        and saved_at[2e + 1]): want[2k] and want[2k + 1], -1 for none. By name first, an entry taken once; then a link not found by its
        name, by its target, of the entries no name took. claimed: saved_count bytes for the work.
*/
static inline void icons_match(const struct icons_key *item, int count, const struct icons_key *saved, const int *saved_at, int saved_count, int *want,
                               unsigned char *claimed)
{
        for (int e = 0; e < saved_count; e++)
                claimed[e] = 0;
        for (int k = 0; k < count; k++)
        {
                want[2 * k] = want[2 * k + 1] = -1;
                for (int e = 0; e < saved_count; e++)
                        if (!claimed[e] && icons_same(item[k].name, item[k].name_length, saved[e].name, saved[e].name_length))
                        {
                                want[2 * k] = saved_at[2 * e], want[2 * k + 1] = saved_at[2 * e + 1], claimed[e] = 1;
                                break;
                        }
        }
        for (int k = 0; k < count; k++)
                for (int e = 0; want[2 * k] < 0 && item[k].target_length && e < saved_count; e++)
                        if (!claimed[e] && saved[e].target_length &&
                            icons_same(item[k].target, item[k].target_length, saved[e].target, saved[e].target_length))
                                want[2 * k] = saved_at[2 * e], want[2 * k + 1] = saved_at[2 * e + 1], claimed[e] = 1;
}

/*
        The layout file: where a person put each icon, $HOME/desktop.layout (/root/desktop.layout), the desktop's alone (0600), written by
        the desktop only when a person moves an icon or a shortcut is let go on it, and read at the start and whenever the folder changes.
        Text, its first line the version and every other line one icon's place:

            moonwater desktop layout 1
            COLUMN<TAB>ROW<TAB>NAME<TAB>TARGET

        COLUMN and ROW the cell's (column 0 at the edge the language starts from), decimal; NAME the icon's name in the folder, TARGET
        what a link says it points to and nothing for an icon that is no link. In a name and a target a percent sign, a byte below a
        blank and DEL are %XX (two upper case hex digits), so a tab or a line's end in a name is no field's end. Every line ends with a
        line's end. A file another version wrote, or one that is not this to the last byte, is none: the desktop says so once and lays
        the icons on its grid, and the file is left as it is until a person moves an icon.
*/
#define ICONS_LAYOUT_FILE "desktop.layout"
#define ICONS_LAYOUT_HEAD "moonwater desktop layout "
#define ICONS_LAYOUT_VERSION 1
#define ICONS_LAYOUT_CORRUPT (-1L) // icons_layout_parse: not a layout file
#define ICONS_LAYOUT_OTHER (-2L)   // a layout file of another version

static inline int icons_layout_plain(unsigned char c) { return c >= 0x20 && c != 0x7f && c != '%'; }

// bytes as the file has them, into into (null: only counted). Answers how many bytes that is: 3 for one at the most.
static inline unsigned long icons_layout_escape(char *into, const char *bytes, unsigned long length)
{
        static const char hex[] = "0123456789ABCDEF";
        unsigned long put = 0;

        for (unsigned long at = 0; at < length; at++)
        {
                unsigned char c = (unsigned char)bytes[at];

                if (icons_layout_plain(c))
                {
                        if (into)
                                into[put] = (char)c;
                        put++;
                        continue;
                }
                if (into)
                        into[put] = '%', into[put + 1] = hex[c >> 4], into[put + 2] = hex[c & 15];
                put += 3;
        }
        return put;
}

static inline unsigned long icons_layout_number(char *into, unsigned int value)
{
        char digits[10];
        unsigned long count = 0;

        do
                digits[count++] = (char)('0' + value % 10), value /= 10;
        while (value);
        for (unsigned long at = 0; into && at < count; at++)
                into[at] = digits[count - 1 - at];
        return count;
}

// One icon's place, to be written: its column, its row and its keys.
struct icons_spot
{
        int column, row;
        struct icons_key key;
};

/*
        The layout file's bytes for count places: answers how many bytes they are, written into into only where room holds them all (a
        call with room 0 sizes the file). A place with no cell (a column or row below 0) or a name no icon may have is left out.
*/
static inline unsigned long icons_layout_format(const struct icons_spot *spot, int count, char *into, unsigned long room)
{
        static const char head[] = ICONS_LAYOUT_HEAD;
        unsigned long length = 0, at;
        int write;

        for (int pass = 0; pass < 2; pass++)
        {
                write = pass == 1;
                if (write && (!into || length > room))
                        break;
                at = 0;
                for (unsigned long k = 0; k < sizeof(head) - 1; k++, at++)
                        if (write)
                                into[at] = head[k];
                at += icons_layout_number(write ? into + at : 0, ICONS_LAYOUT_VERSION);
                if (write)
                        into[at] = '\n';
                at++;
                for (int k = 0; k < count; k++)
                {
                        const struct icons_spot *s = &spot[k];
                        int bad = s->column < 0 || s->row < 0 || s->column > 65535 || s->row > 65535 || !s->key.name || !s->key.name_length ||
                                  s->key.name_length > 255 || s->key.name[0] == '.';

                        for (unsigned long c = 0; !bad && c < s->key.name_length; c++)
                                bad = s->key.name[c] == '/' || !s->key.name[c];
                        for (unsigned long c = 0; !bad && s->key.target && c < s->key.target_length; c++)
                                bad = !s->key.target[c];
                        if (bad)
                                continue;
                        at += icons_layout_number(write ? into + at : 0, (unsigned int)s->column);
                        if (write)
                                into[at] = '\t';
                        at++;
                        at += icons_layout_number(write ? into + at : 0, (unsigned int)s->row);
                        if (write)
                                into[at] = '\t';
                        at++;
                        at += icons_layout_escape(write ? into + at : 0, s->key.name, s->key.name_length);
                        if (write)
                                into[at] = '\t';
                        at++;
                        at += icons_layout_escape(write ? into + at : 0, s->key.target ? s->key.target : "", s->key.target ? s->key.target_length : 0);
                        if (write)
                                into[at] = '\n';
                        at++;
                }
                length = at;
        }
        return length;
}

// A saved place as read: its column and row, and its name and target as offsets into the text the reading decoded them into.
struct icons_saved
{
        int column, row;
        unsigned long name, name_length, target, target_length;
};

static inline int icons_layout_hex(unsigned char c)
{
        return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

// A field of a line, from at up to a tab or the line's end (stop): decoded into text at *used. 0 for a %XX ill made or a NUL in it.
static inline int icons_layout_field(const char *file, unsigned long *at, unsigned long stop, char *text, unsigned long *used, unsigned long *length)
{
        unsigned long start = *used;

        while (*at < stop && file[*at] != '\t')
        {
                unsigned char c = (unsigned char)file[*at];

                if (c == '%')
                {
                        int hi = *at + 2 < stop ? icons_layout_hex((unsigned char)file[*at + 1]) : -1;
                        int lo = *at + 2 < stop ? icons_layout_hex((unsigned char)file[*at + 2]) : -1;

                        if (hi < 0 || lo < 0 || !(hi | lo) || icons_layout_plain((unsigned char)(hi << 4 | lo)))
                                return 0;
                        c = (unsigned char)(hi << 4 | lo), *at += 2;
                }
                else if (!icons_layout_plain(c))
                        return 0;
                if (text)
                        text[*used] = (char)c;
                (*used)++, (*at)++;
        }
        *length = *used - start;
        return 1;
}

// A cell's column or row: decimal digits, no sign, no leading zero but 0 itself, below 65536.
static inline int icons_layout_cell(const char *file, unsigned long *at, unsigned long stop, int *value)
{
        unsigned long start = *at;
        long number = 0;

        while (*at < stop && file[*at] >= '0' && file[*at] <= '9' && *at - start < 6)
                number = number * 10 + (file[*at] - '0'), (*at)++;
        if (*at == start || (file[start] == '0' && *at - start > 1) || number > 65535 || *at >= stop || file[*at] != '\t')
                return 0;
        return (*at)++, *value = (int)number, 1;
}

/*
        The layout file of size bytes read: answers how many places it keeps, each into saved (when it is not null and room holds them;
        the count is answered all the same), their names and targets decoded into text (size bytes is room for them all). A file of
        another version is ICONS_LAYOUT_OTHER, and one that is not a layout file to its last byte (a line ill made, a name with a slash
        or none, a last line with no end) is ICONS_LAYOUT_CORRUPT: then no place of it is kept.
*/
static inline long icons_layout_parse(const char *file, unsigned long size, char *text, struct icons_saved *saved, long room)
{
        static const char head[] = ICONS_LAYOUT_HEAD;
        unsigned long at = 0, used = 0;
        long count = 0, version = 0;

        if (!file || size < sizeof(head))
                return ICONS_LAYOUT_CORRUPT;
        for (; at < sizeof(head) - 1; at++)
                if (file[at] != head[at])
                        return ICONS_LAYOUT_CORRUPT;
        if (file[at] < '1' || file[at] > '9')
                return ICONS_LAYOUT_CORRUPT;
        for (; at < size && file[at] >= '0' && file[at] <= '9' && version < 1000000; at++)
                version = version * 10 + (file[at] - '0');
        if (at >= size || file[at] != '\n')
                return ICONS_LAYOUT_CORRUPT;
        // What another version keeps after its first line is that version's to say.
        if (version != ICONS_LAYOUT_VERSION)
                return ICONS_LAYOUT_OTHER;
        if (file[size - 1] != '\n')
                return ICONS_LAYOUT_CORRUPT;
        for (at++; at < size; at++, count++)
        {
                struct icons_saved one;
                unsigned long stop = at, name_at;

                while (stop < size && file[stop] != '\n')
                        stop++;
                one.name = used;
                if (!icons_layout_cell(file, &at, stop, &one.column) || !icons_layout_cell(file, &at, stop, &one.row))
                        return ICONS_LAYOUT_CORRUPT;
                name_at = at;
                if (!icons_layout_field(file, &at, stop, text, &used, &one.name_length) || at >= stop || file[at] != '\t')
                        return ICONS_LAYOUT_CORRUPT;
                // A dot and a slash are plain bytes, never %XX (icons_layout_field takes no %XX of one): as the file has them.
                if (!one.name_length || one.name_length > 255 || file[name_at] == '.')
                        return ICONS_LAYOUT_CORRUPT;
                for (unsigned long c = name_at; c < at; c++)
                        if (file[c] == '/')
                                return ICONS_LAYOUT_CORRUPT;
                at++, one.target = used;
                if (!icons_layout_field(file, &at, stop, text, &used, &one.target_length) || at != stop)
                        return ICONS_LAYOUT_CORRUPT;
                if (saved && count < room)
                        saved[count] = one;
        }
        return count;
}

/*
        The disk a shortcut and the layout file are written to: one folder (the desktop folder for a shortcut, the home for the layout
        file), names in it, through the calls of whoever holds it (ui/icons.c and Files: the kernel's; test/desktop_icons.c: a scratch
        folder's). An absolute name is looked at where it is.
*/
struct icons_disk
{
        void *context;
        int (*look)(void *context, const char *name, int follow, unsigned int *mode); // 0 and its mode; below 0 for none (a loop of links too)
        int (*make)(void *context, const char *name);                                 // a new file, never one that is there or a link: its handle, 0600
        long (*write)(void *context, int handle, const char *bytes, unsigned long length); // bytes written, below 0 for a fault
        int (*sync)(void *context, int handle);                                        // its bytes on the disk; -1: the folder's names
        int (*close)(void *context, int handle);
        int (*rename)(void *context, const char *from, const char *to);              // over to, whole or not at all
        int (*remove)(void *context, const char *name);
        int (*link)(void *context, const char *target, const char *name);            // a symbolic link, never over a name that is there
        int (*folder)(void *context);                                                  // the folder made where it is not there
};

/*
        The layout file written whole or not at all, as the link writes its own files: the bytes into stage beside it (a new file, made
        where nothing is, 0600; one a cut save left taken away first), synced, renamed over name, and the folder synced. Killed at any
        point, the file is the old one or the new one, never part of either; only stage may be left, and the next save takes it away.
        0 when written.
*/
static inline int icons_save(const struct icons_disk *disk, const char *name, const char *stage, const char *bytes, unsigned long length)
{
        unsigned long at = 0;
        long wrote = 0;
        int handle, ok = 1;

        (void)disk->remove(disk->context, stage);
        if ((handle = disk->make(disk->context, stage)) < 0)
                return -1;
        for (; ok && at < length; at += (unsigned long)wrote)
                ok = (wrote = disk->write(disk->context, handle, bytes + at, length - at)) > 0;
        ok = ok && disk->sync(disk->context, handle) == 0;
        ok = disk->close(disk->context, handle) == 0 && ok;
        if (!ok || disk->rename(disk->context, stage, name) != 0)
                return (void)disk->remove(disk->context, stage), -1;
        (void)disk->sync(disk->context, -1);
        return 0;
}

// What a shortcut asked for came to.
enum
{
        ICONS_LINK_MADE,   // the link is in the folder
        ICONS_LINK_ASK,    // a link of that name is there: replaced only when the person says so (asked again)
        ICONS_LINK_TAKEN,  // a file or a folder of that name is there: never replaced, another name is chosen
        ICONS_LINK_GONE,   // what it would open is not there (or is a link to nothing): no link to nothing is made
        ICONS_LINK_BAD,    // no name a shortcut may have, or a target that is no path from /
        ICONS_LINK_FAILED, // the disk said no
};

// Whether path is name in folder (each from /, a slash at the end of either no matter): a shortcut there would point at itself.
static inline int icons_link_self(const char *folder, const char *path, const char *name)
{
        unsigned long head = 0, length = 0, at = 0, own = 0;

        for (; folder && folder[head]; head++)
                ;
        for (; path && path[length]; length++)
                ;
        for (; name && name[own]; own++)
                ;
        while (head > 1 && folder[head - 1] == '/')
                head--;
        while (length > 1 && path[length - 1] == '/')
                length--;
        if (!folder || !path || !name || !own || length != head + (head > 1) + own)
                return 0;
        for (; at < head; at++)
                if (path[at] != folder[at])
                        return 0;
        if (head > 1 && path[at++] != '/')
                return 0;
        for (unsigned long k = 0; k < own; k++)
                if (path[at + k] != name[k])
                        return 0;
        return 1;
}

/*
        A shortcut: a symbolic link named name in the folder (its path, folder: null when it is not known), to target (a path from /),
        never a copy. Made only to what is there, and never over a name that is there; with replace (the person said yes to replacing it)
        a link of that name is replaced by the new one through stage, whole: made beside it and renamed over it. A file or a folder of
        that name is never replaced, and a name of the folder is never made a shortcut to itself (asked again, it would point at itself).
*/
static inline int icons_link_make(const struct icons_disk *disk, const char *folder, const char *target, const char *name, const char *stage,
                                  int replace)
{
        unsigned int mode = 0;

        if (!name || !icons_link_name_ok(name) || !target || target[0] != '/')
                return ICONS_LINK_BAD;
        if (icons_link_self(folder, target, name))
                return ICONS_LINK_TAKEN;
        if (disk->look(disk->context, target, 1, &mode) != 0)
                return ICONS_LINK_GONE;
        if (disk->folder(disk->context) != 0)
                return ICONS_LINK_FAILED;
        if (disk->look(disk->context, name, 0, &mode) != 0)
                return disk->link(disk->context, target, name) == 0 ? ICONS_LINK_MADE : ICONS_LINK_FAILED;
        if ((mode & 0170000u) != 0120000u)
                return ICONS_LINK_TAKEN;
        if (!replace)
                return ICONS_LINK_ASK;
        (void)disk->remove(disk->context, stage);
        if (disk->link(disk->context, target, stage) != 0)
                return ICONS_LINK_FAILED;
        if (disk->rename(disk->context, stage, name) != 0)
                return (void)disk->remove(disk->context, stage), ICONS_LINK_FAILED;
        return ICONS_LINK_MADE;
}

#endif /* MOONWATER_CANVAS_UI_ICONS_H */
