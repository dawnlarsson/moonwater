/*
        The tray: the items of programs that keep running in the background, on the panel and among the hidden icons (the arrow's).

        One list holds both kinds of item. A StatusNotifierItem is hosted by the session bus, which hands over all of them in TRAY_FILE
        (src/dbus/tray.c says its shape); compositor_tray_look reads it again when the bus rings the clipboard's door, and once a
        second when its inode, size or time moved. An X11 tray icon is docked by xwm.c (compositor_tray_x11_*). Each is kept by its key,
        the person's word for it in COMPOSITOR_TRAY_PLACES: a line an item, its key and "shown" or "hidden". An item the file does not
        name is shown, but for one that says it is Passive, which waits among the hidden icons until it says otherwise or is moved. The
        panel has cells for TASKBAR_TRAY_ITEM_MAX items; shown ones past those are among the hidden icons too, so none is out of reach.

        Its picture: the largest pixmap the item gave (the bus made them premultiplied), else the PNG its icon's name found, decoded here
        by the kit, else a plain disc. The panel asks for it at the side it draws (compositor_tray_icon), made from that once and kept,
        two sides at a time (screens of two scales).

        A press goes back to the bus through TRAY_DOOR (a struct tray_ask a write), or to the X11 icon's window. An item's menu is the
        band's one menu (taskbar_menu): a level of its rows at a time, a submenu opened in its place with a row back first, and the
        person's row last, Hide icon or Show on taskbar. The hidden icons are a grid in the same menu, above the arrow.
*/
#include "../../dbus/tray.c"

#define COMPOSITOR_TRAY_PLACES "/root/taskbar.tray" // the person's placement of the items (under compositor_settings_root)
#define COMPOSITOR_TRAY_BUS 1u
#define COMPOSITOR_TRAY_X11 2u
#define COMPOSITOR_TRAY_SIDES 2      // the sides an item's picture is kept made at: the screens' two scales
#define COMPOSITOR_TRAY_OPEN_MS 5000 // a press whose Activate the bus may yet answer "show its menu" for

static const char *compositor_tray_file = TRAY_FILE, *compositor_tray_door = TRAY_DOOR; // the bus's (a check's are its own)

static unsigned int *ui_image_decode(const p8 *file, positive size, int *width_out, int *height_out);

struct compositor_tray_item
{
        unsigned char source;  // COMPOSITOR_TRAY_BUS or COMPOSITOR_TRAY_X11
        unsigned char hidden;  // among the hidden icons
        unsigned char seen;    // in the file just read
        unsigned int number;   // the bus's number of it, or its X11 icon window
        void *owner;           // an X11 one's window manager
        void (*click)(void *owner, unsigned int id, int button);
        unsigned int flags;    // TRAY_* as the bus said
        unsigned int open;     // the bus's count of asks to show its menu
        char key[TRAY_TEXT], title[TRAY_TEXT];
        unsigned long long sum; // what its picture was made from (0: none)
        unsigned int *picture; // premultiplied, side by side; null for none yet
        int side;
        unsigned int *made[COMPOSITOR_TRAY_SIDES];
        int made_side[COMPOSITOR_TRAY_SIDES];
        unsigned char *rows;   // its menu's rows as the file holds them
        unsigned long rows_bytes;
        unsigned int row_count;
};

static struct
{
        struct compositor_tray_item *item;
        unsigned int count, room;
        unsigned long long file[3], places_file[3]; // TRAY_FILE's and the placement file's inode, size and time when read
        char *places;                               // the placement file's text, NUL ended (places_bytes with it)
        unsigned long places_bytes;
        // the item whose menu (or the hidden icons) is the band's menu now
        int menu, grid, grid_cells; // grid_cells: the hidden icons' cells as they were laid
        unsigned char menu_source;
        unsigned int menu_number;
        int menu_band, menu_rect[4];
        int menu_level[TRAY_DEPTH + 1], menu_depth; // the row (its dbusmenu id) of each level opened, 0 the menu's own
        // the last press of a bus item, whose menu is shown where it was if the bus says its Activate was refused
        unsigned int pressed;
        unsigned int pressed_open;
        int pressed_band, pressed_rect[4];
        unsigned long long pressed_at;
} compositor_tray;

static void compositor_tray_grid_again(void);

// The items changed: the panel lays them again, and the hidden icons, when they are up, are made again over what they are now.
static void compositor_tray_changed(void)
{
        compositor.tray_gen++;
        compositor_tabs_changed();
        if (compositor_tray.menu && compositor_tray.grid)
                compositor_tray_grid_again();
}

/* ---- the files ---- */

/*
        A file read whole when it is a regular file of root's that only root may write and no longer than most: its bytes in a block of
        their size and one more (a NUL after them, memory_free(block, *length + 1)), or null. identity is its inode, size and time; with
        *same set, it is read only when they moved (*same then answers whether they did not).
*/
static p8 *compositor_tray_slurp(const char *path, unsigned long most, unsigned long long identity[3], int *same, unsigned long *length)
{
        p8 facts[256];
        unsigned long long now[3];
        unsigned long size;
        long handle = compositor_call(syscall(openat), (positive)AT_FDCWD, (positive)path, FILE_READ | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC | O_NOCTTY, 0, 0, 0);
        p8 *bytes = null;

        *length = 0;
        if (handle < 0)
        {
                *same = !identity[0] && !identity[1];
                identity[0] = identity[1] = identity[2] = 0;
                return null;
        }
        memory_zero(facts, sizeof facts);
        // statx: uid at 20, mode at 28, inode at 32, size at 40, the change's seconds at 112 and nanoseconds at 120
        {
                unsigned int uid = 0, nsec = 0;
                unsigned short mode = 0;
                int ok = system_stat_at(handle, (string_address) "", AT_EMPTY_PATH, 0x7ff, facts) >= 0;

                memory_copy(&uid, facts + 20, sizeof uid);
                memory_copy(&mode, facts + 28, sizeof mode);
                if (!ok || (mode & 0170000u) != 0100000u || uid != 0 || (mode & 022u))
                {
                        system_close(handle);
                        *same = 0, identity[0] = identity[1] = identity[2] = 0;
                        return null;
                }
                memory_copy(&now[0], facts + 32, 8), memory_copy(&now[1], facts + 40, 8), memory_copy(&now[2], facts + 112, 8);
                memory_copy(&nsec, facts + 120, sizeof nsec);
                now[2] = now[2] * 1000000000ull + nsec;
        }
        *same = now[0] == identity[0] && now[1] == identity[1] && now[2] == identity[2];
        identity[0] = now[0], identity[1] = now[1], identity[2] = now[2];
        size = (unsigned long)now[1];
        if (!*same && size <= most && (bytes = (p8 *)memory_checked((positive)size + 1)))
        {
                if (system_read_retry((positive)handle, bytes, (positive)size) != (bipolar)size)
                        memory_free(bytes, (positive)size + 1), bytes = null, identity[0] = identity[1] = identity[2] = 0;
                else
                        bytes[size] = 0, *length = size;
        }
        system_close(handle);
        return bytes;
}

/* ---- the items ---- */

static void compositor_tray_made_drop(struct compositor_tray_item *it)
{
        for (int k = 0; k < COMPOSITOR_TRAY_SIDES; k++)
                if (it->made[k])
                        memory_free(it->made[k], (positive)it->made_side[k] * (positive)it->made_side[k] * 4), it->made[k] = null, it->made_side[k] = 0;
}

static void compositor_tray_picture_drop(struct compositor_tray_item *it)
{
        compositor_tray_made_drop(it);
        if (it->picture)
                memory_free(it->picture, (positive)it->side * (positive)it->side * 4);
        it->picture = null, it->side = 0, it->sum = 0;
}

static void compositor_tray_rows_drop(struct compositor_tray_item *it)
{
        if (it->rows)
                memory_free(it->rows, (positive)it->rows_bytes);
        it->rows = null, it->rows_bytes = 0, it->row_count = 0;
}

static void compositor_tray_drop(unsigned int at)
{
        struct compositor_tray_item *it = &compositor_tray.item[at];

        if (compositor_tray.menu && it->source == compositor_tray.menu_source && it->number == compositor_tray.menu_number)
                compositor_menu_close();
        compositor_tray_picture_drop(it), compositor_tray_rows_drop(it);
        for (unsigned int k = at; k + 1 < compositor_tray.count; k++)
                compositor_tray.item[k] = compositor_tray.item[k + 1];
        compositor_tray.count--;
}

static int compositor_tray_find(unsigned int source, const void *owner, unsigned int number)
{
        for (unsigned int at = 0; at < compositor_tray.count; at++)
                if (compositor_tray.item[at].source == source && compositor_tray.item[at].number == number && (!owner || compositor_tray.item[at].owner == owner))
                        return (int)at;
        return -1;
}

// A new item at the list's end (the list grows to twice its room when it is full): its place, or -1 when there is no memory.
static int compositor_tray_add(unsigned int source, void *owner, unsigned int number)
{
        struct compositor_tray_item *it;

        if (compositor_tray.count == compositor_tray.room)
        {
                unsigned int room = compositor_tray.room ? 2 * compositor_tray.room : 16;
                struct compositor_tray_item *grown = (struct compositor_tray_item *)memory_checked((positive)room * sizeof *grown);

                if (!grown)
                        return -1;
                if (compositor_tray.item)
                        memory_copy(grown, compositor_tray.item, (positive)compositor_tray.count * sizeof *grown),
                            memory_free(compositor_tray.item, (positive)compositor_tray.room * sizeof *grown);
                compositor_tray.item = grown, compositor_tray.room = room;
        }
        it = &compositor_tray.item[compositor_tray.count++];
        memory_zero(it, sizeof *it);
        it->source = (unsigned char)source, it->owner = owner, it->number = number;
        return (int)compositor_tray.count - 1;
}

// An item is listed once there is something to show of it: a bus item once it said what it is, an X11 one once it has a picture.
static int compositor_tray_listed(const struct compositor_tray_item *it)
{
        return it->source == COMPOSITOR_TRAY_BUS ? it->key[0] != 0 : it->picture != null;
}

/*
        The place of the index-th listed item on the panel (hidden 0: the shown ones the panel has a cell for, TASKBAR_TRAY_ITEM_MAX) or
        among the hidden icons (hidden 1: the hidden ones and the shown ones past those), or -1; index -1 counts them.
*/
static int compositor_tray_nth(int index, int hidden)
{
        int n = 0, shown = 0;

        for (unsigned int at = 0; at < compositor_tray.count; at++)
        {
                const struct compositor_tray_item *it = &compositor_tray.item[at];
                int panel;

                if (!compositor_tray_listed(it))
                        continue;
                panel = !it->hidden && shown++ < TASKBAR_TRAY_ITEM_MAX;
                if (panel == !hidden && n++ == index)
                        return (int)at;
        }
        return index < 0 ? n : -1;
}

/* ---- the person's placement ---- */

// What the placement file says of a key: 1 shown, 0 hidden, -1 nothing.
static int compositor_tray_place_of(const char *key)
{
        const char *at = compositor_tray.places;
        positive length = string_length((string_address)key);

        while (at && *at)
        {
                const char *line = at, *word;

                while (*at && *at != '\n')
                        at++;
                word = line + length;
                if (length && word < at && !memory_compare(line, key, length) && (*word == ' ' || *word == '\t'))
                {
                        while (word < at && (*word == ' ' || *word == '\t'))
                                word++;
                        if (at - word >= 5 && !memory_compare(word, "shown", 5))
                                return 1;
                        if (at - word >= 6 && !memory_compare(word, "hidden", 6))
                                return 0;
                }
                if (*at)
                        at++;
        }
        return -1;
}

// Each item's place found again (the file, else its status): 1 when one moved.
static int compositor_tray_settle(void)
{
        int moved = 0;

        for (unsigned int at = 0; at < compositor_tray.count; at++)
        {
                struct compositor_tray_item *it = &compositor_tray.item[at];
                int place = it->key[0] ? compositor_tray_place_of(it->key) : -1;
                unsigned char hidden = (unsigned char)(place >= 0 ? !place : (it->flags & TRAY_PASSIVE) != 0);

                moved |= hidden != it->hidden;
                it->hidden = hidden;
        }
        return moved;
}

static void compositor_tray_places_path(char *into, positive room)
{
        string_copy_bounded((p8 *)into, (string_address)compositor_settings_root, room);
        string_append_bounded((p8 *)into, (string_address)COMPOSITOR_TRAY_PLACES, room);
}

/*
        The placement file read again when it moved (a person may write it too). It is a line an item: no bound but this one, past
        which it is no placement file and the items keep the places their status gives them.
*/
#define COMPOSITOR_TRAY_PLACES_MOST (4ul << 20)

static void compositor_tray_places_look(void)
{
        char path[256];
        unsigned long length;
        int same = 1;
        p8 *text;

        compositor_tray_places_path(path, sizeof path);
        text = compositor_tray_slurp(path, COMPOSITOR_TRAY_PLACES_MOST, compositor_tray.places_file, &same, &length);
        if (same)
                return;
        if (compositor_tray.places)
                memory_free(compositor_tray.places, (positive)compositor_tray.places_bytes);
        compositor_tray.places = (char *)text, compositor_tray.places_bytes = text ? length + 1 : 0;
        if (compositor_tray_settle())
                compositor_tray_changed();
}

// An item put on the panel (shown 1) or among the hidden icons, and the file written so: its line replaced, the others kept.
static void compositor_tray_place(struct compositor_tray_item *it, int shown)
{
        char path[256];
        const char *at = compositor_tray.places;
        positive key = string_length((string_address)it->key), old = compositor_tray.places_bytes, room = old + key + 16, length = 0;
        char *text;

        for (positive k = 0; k < key; k++)
                if ((unsigned char)it->key[k] <= ' ' || it->key[k] == 127) // a key is one word of a line (the bus's and xwm's are made so)
                        return;
        if (!key || !(text = (char *)memory_checked(room)))
                return;
        while (at && *at)
        {
                const char *line = at;

                while (*at && *at != '\n')
                        at++;
                if (!((positive)(at - line) > key && !memory_compare(line, it->key, key) && (line[key] == ' ' || line[key] == '\t')) && at > line)
                        memory_copy(text + length, line, (positive)(at - line)), length += (positive)(at - line), text[length++] = '\n';
                if (*at)
                        at++;
        }
        memory_copy(text + length, it->key, key), length += key;
        memory_copy(text + length, shown ? " shown\n" : " hidden\n", shown ? 7 : 8), length += shown ? 7 : 8;
        text[length] = 0;
        compositor_tray_places_path(path, sizeof path);
        (void)file_write_atomic_at(AT_FDCWD, (string_address)path, text, length, 0644);
        if (compositor_tray.places)
                memory_free(compositor_tray.places, (positive)compositor_tray.places_bytes);
        compositor_tray.places = text, compositor_tray.places_bytes = room;
        compositor_tray.places_file[0] = compositor_tray.places_file[1] = compositor_tray.places_file[2] = ~0ull; // read again at the next look
        if (compositor_tray_settle())
                compositor_tray_changed();
}

/* ---- pictures ---- */

static unsigned long long compositor_tray_sum(const void *bytes, unsigned long length, unsigned long long sum)
{
        const unsigned char *b = (const unsigned char *)bytes;

        for (unsigned long k = 0; k < length; k++)
                sum = (sum ^ b[k]) * 0x100000001b3ull;
        return sum;
}

// An item's picture taken (words, premultiplied, width by height, which it then owns): made square, and no larger than TRAY_SIDE.
static void compositor_tray_picture_take(struct compositor_tray_item *it, unsigned int *words, int width, int height, unsigned long long sum)
{
        int side = width > height ? width : height, kept = side > TRAY_SIDE ? TRAY_SIDE : side;
        unsigned int *square = words, *picture;

        compositor_tray_picture_drop(it);
        if (width != height)
        {
                if ((square = (unsigned int *)memory_checked((positive)side * (positive)side * 4))) // zeroed: the sides it pads are clear
                        for (int y = 0; y < height; y++)
                                memory_copy(square + (positive)(y + (side - height) / 2) * (positive)side + (side - width) / 2,
                                            words + (positive)y * (positive)width, (positive)width * 4);
                memory_free(words, (positive)width * (positive)height * 4);
                if (!square)
                        return;
        }
        if (kept != side)
        {
                if ((picture = (unsigned int *)memory_checked((positive)kept * (positive)kept * 4)))
                        ui_picture_scale(picture, kept, square, side);
                memory_free(square, (positive)side * (positive)side * 4);
                if (!picture)
                        return;
                square = picture, side = kept;
        }
        it->picture = square, it->side = side, it->sum = sum;
}

// A stand-in for an item that has no picture: a plain disc, half bright, which the panel draws as it draws an icon.
static void compositor_tray_disc(struct compositor_tray_item *it)
{
        int side = 64;
        unsigned int *words;

        if (it->picture || !(words = (unsigned int *)memory_checked((positive)side * (positive)side * 4)))
                return;
        for (int y = 0; y < side; y++)
                for (int x = 0; x < side; x++)
                {
                        int dx = 2 * x + 1 - side, dy = 2 * y + 1 - side, r = side * 5 / 8, d = dx * dx + dy * dy;
                        unsigned int a = d <= (r - 2) * (r - 2) ? 0xa0u : d <= r * r ? 0x50u : 0;

                        words[y * side + x] = a << 24 | (a / 2) << 16 | (a / 2) << 8 | (a / 2);
                }
        compositor_tray_picture_take(it, words, side, side, 1);
}

// An item's picture at want pixels a side: made once from its own and kept (the one asked least lately given up for a new side).
static const unsigned int *compositor_tray_made(struct compositor_tray_item *it, int want)
{
        int k;

        if (!it->picture || want <= 0 || want > TRAY_SIDE)
                return null;
        if (want == it->side)
                return it->picture;
        for (k = 0; k < COMPOSITOR_TRAY_SIDES; k++)
                if (it->made[k] && it->made_side[k] == want)
                {
                        if (k) // the latest first
                        {
                                unsigned int *made = it->made[k];

                                it->made[k] = it->made[0], it->made_side[k] = it->made_side[0], it->made[0] = made, it->made_side[0] = want;
                        }
                        return it->made[0];
                }
        k = COMPOSITOR_TRAY_SIDES - 1;
        if (it->made[k])
                memory_free(it->made[k], (positive)it->made_side[k] * (positive)it->made_side[k] * 4), it->made[k] = null;
        for (; k > 0; k--)
                it->made[k] = it->made[k - 1], it->made_side[k] = it->made_side[k - 1];
        if (!(it->made[0] = (unsigned int *)memory_checked((positive)want * (positive)want * 4)))
                return it->made_side[0] = 0, null;
        it->made_side[0] = want;
        ui_picture_scale(it->made[0], want, it->picture, it->side);
        return it->made[0];
}

// A bus item's picture from its record: its largest pixmap, else its encoded file decoded; made again only when what it is from changed.
static void compositor_tray_record_picture(struct compositor_tray_item *it, const struct tray_view *v)
{
        const unsigned char *walk = v->picture, *best = null;
        unsigned int best_w = 0, best_h = 0, w, h;
        const unsigned int *words;
        unsigned long long sum = 0xcbf29ce484222325ull;

        for (unsigned int k = 0; k < v->pictures && tray_picture_read(&walk, v->stop, &w, &h, &words); k++)
                if ((unsigned long)w * h > (unsigned long)best_w * best_h)
                        best = (const unsigned char *)words, best_w = w, best_h = h;
        if (best)
        {
                unsigned int *copy;

                sum = compositor_tray_sum(best, (unsigned long)best_w * best_h * 4, compositor_tray_sum(&best_w, 4, sum));
                if (sum == it->sum && it->picture)
                        return;
                if ((copy = (unsigned int *)memory_checked((positive)best_w * best_h * 4)))
                        memory_copy(copy, best, (positive)best_w * best_h * 4), compositor_tray_picture_take(it, copy, (int)best_w, (int)best_h, sum);
                return;
        }
        if (v->encoded)
        {
                int width = 0, height = 0;
                unsigned int *decoded;

                sum = compositor_tray_sum(v->file, v->encoded, sum);
                if (sum == it->sum && it->picture)
                        return;
                if ((decoded = ui_image_decode((const p8 *)v->file, (positive)v->encoded, &width, &height)) && width > 0 && height > 0)
                        return compositor_tray_picture_take(it, decoded, width, height, sum);
        }
        if (it->sum != 1)
                compositor_tray_picture_drop(it);
        compositor_tray_disc(it);
}

/* ---- the bus's file ---- */

static void compositor_tray_menu_show(int at, int band, const int rect[4], int level, int tell);

// A record's rows kept as the file holds them (the menu shown from them later): 1 when they changed.
static int compositor_tray_record_rows(struct compositor_tray_item *it, const struct tray_view *v)
{
        unsigned long bytes = (unsigned long)(v->stop - v->row);
        const unsigned char *walk = v->row;
        struct tray_row row;
        const char *label;

        for (unsigned int k = 0; k < v->rows; k++)
                tray_row_read(&walk, v->stop, &row, &label);
        bytes = (unsigned long)(walk - v->row);
        if (it->row_count == v->rows && it->rows_bytes == bytes && (!bytes || !memory_compare(it->rows, v->row, bytes)))
                return 0;
        compositor_tray_rows_drop(it);
        if (bytes && (it->rows = (unsigned char *)memory_checked((positive)bytes)))
                memory_copy(it->rows, v->row, bytes), it->rows_bytes = bytes, it->row_count = v->rows;
        return 1;
}

/*
        The bus's file taken (null: there is none, and the bus holds no item): every record checked before any is taken, then each item
        found by its number or added, what it says taken, and the bus's items it no longer holds let go. 0 for a file that is not one,
        whose items stay as they were.
*/
static int compositor_tray_take(const p8 *file, unsigned long length)
{
        unsigned long at;
        int changed = 0;
        unsigned int gen;
        long count;
        struct tray_view v;

        count = file ? tray_head_read(file, length, &gen) : 0;
        at = sizeof(struct tray_head);
        for (long k = 0; file && k < count; k++)
                if (tray_record_read(file, length, &at, &v) != 1)
                        count = -1;
        if (count < 0 || (file && at != length))
                return 0;
        for (unsigned int k = 0; k < compositor_tray.count; k++)
                compositor_tray.item[k].seen = compositor_tray.item[k].source != COMPOSITOR_TRAY_BUS;
        at = sizeof(struct tray_head);
        for (long k = 0; k < count && tray_record_read(file, length, &at, &v) == 1; k++)
        {
                int place = compositor_tray_find(COMPOSITOR_TRAY_BUS, null, v.id);
                struct compositor_tray_item *it;
                unsigned int was_open;

                if (place < 0 && (place = compositor_tray_add(COMPOSITOR_TRAY_BUS, null, v.id)) < 0)
                        continue;
                it = &compositor_tray.item[place];
                it->seen = 1;
                was_open = it->open;
                changed |= it->flags != v.flags || string_compare((string_address)it->key, (string_address)v.key) ||
                           string_compare((string_address)it->title, (string_address)v.title);
                it->flags = v.flags, it->open = v.open;
                string_copy_bounded((p8 *)it->key, (string_address)v.key, sizeof it->key);
                string_copy_bounded((p8 *)it->title, (string_address)v.title, sizeof it->title);
                if (it->key[0])
                {
                        unsigned long long before = it->sum;

                        compositor_tray_record_picture(it, &v);
                        changed |= before != it->sum;
                }
                if (compositor_tray_record_rows(it, &v) && compositor_tray.menu && compositor_tray.menu_source == COMPOSITOR_TRAY_BUS &&
                    compositor_tray.menu_number == it->number && !compositor_tray.grid)
                        compositor_tray_menu_show(place, compositor_tray.menu_band, compositor_tray.menu_rect, compositor_tray.menu_depth, 0); // its rows changed while shown
                // its Activate refused: its menu is shown where it was pressed, when that was a moment ago
                if (it->open != was_open && it->row_count && compositor_tray.pressed == it->number &&
                    clock_monotonic_nanoseconds() - compositor_tray.pressed_at < (unsigned long long)COMPOSITOR_TRAY_OPEN_MS * 1000000ull)
                        compositor_tray.pressed = 0, compositor_tray_menu_show(place, compositor_tray.pressed_band, compositor_tray.pressed_rect, 0, 1);
        }
        for (unsigned int k = compositor_tray.count; k-- > 0;)
                if (!compositor_tray.item[k].seen)
                        compositor_tray_drop(k), changed = 1;
        changed |= compositor_tray_settle();
        if (changed)
                compositor_tray_changed();
        return 1;
}

// TRAY_FILE read again (always: once a second, when it moved, with the person's placement file; else at the bus's ring) and taken.
static void compositor_tray_look(int always)
{
        unsigned long length = 0;
        int same = 1;
        p8 *file = compositor_tray_slurp(compositor_tray_file, TRAY_FILE_MOST, compositor_tray.file, &same, &length);

        if (always)
                compositor_tray_places_look();
        if (same)
                return;
        (void)compositor_tray_take(file, length);
        if (file)
                memory_free(file, (positive)length + 1);
}

/* ---- X11 tray icons (xwm.c) ---- */

static int compositor_tray_x11_dock(void *owner, unsigned int window, void (*click)(void *owner, unsigned int id, int button))
{
        int at = compositor_tray_find(COMPOSITOR_TRAY_X11, owner, window);

        if (at < 0 && (at = compositor_tray_add(COMPOSITOR_TRAY_X11, owner, window)) < 0)
                return 0;
        compositor_tray.item[at].click = click;
        return 1;
}

static int compositor_tray_x11_docked(const void *owner, unsigned int window) { return compositor_tray_find(COMPOSITOR_TRAY_X11, owner, window) >= 0; }

// An X11 icon gone (window 0: all of its window manager's).
static void compositor_tray_x11_undock(void *owner, unsigned int window)
{
        int changed = 0;

        for (unsigned int k = compositor_tray.count; k-- > 0;)
                if (compositor_tray.item[k].source == COMPOSITOR_TRAY_X11 && compositor_tray.item[k].owner == owner && (!window || compositor_tray.item[k].number == window))
                        changed |= compositor_tray_listed(&compositor_tray.item[k]), compositor_tray_drop(k);
        if (changed)
                compositor_tray_changed();
}

// An X11 icon's name (WM_CLASS's class): its key and its title, with no space or control byte in the key.
static void compositor_tray_x11_class(const void *owner, unsigned int window, const char *name)
{
        int at = compositor_tray_find(COMPOSITOR_TRAY_X11, owner, window);
        struct compositor_tray_item *it;

        if (at < 0 || !name[0])
                return;
        it = &compositor_tray.item[at];
        string_copy_bounded((p8 *)it->title, (string_address)name, sizeof it->title);
        string_copy_bounded((p8 *)it->key, (string_address)name, sizeof it->key);
        for (char *c = it->key; *c; c++)
                if ((unsigned char)*c <= ' ' || *c == 127)
                        *c = '_';
        if (compositor_tray_settle() || compositor_tray_listed(it))
                compositor_tray_changed();
}

/*
        An X11 icon's _NET_WM_ICON (pictures of 32-bit ARGB words, not premultiplied, each after its width and height): the largest that
        fits TRAY_SIDE taken, else the smallest (made smaller when it is taken), premultiplied. Its words are the property's as it came
        (length bytes, the little end first); a side past 4096 ends the walk, as one past what is left of it does.
*/
static void compositor_tray_x11_icon(const void *owner, unsigned int window, const unsigned char *value, unsigned long length)
{
        int place = compositor_tray_find(COMPOSITOR_TRAY_X11, owner, window), listed;
        unsigned long at = 0, best = 0, best_w = 0, best_h = 0, least = 0, least_w = 0, least_h = 0;
        unsigned int *words;
        struct compositor_tray_item *it;

        if (place < 0)
                return;
        while (at + 8 <= length)
        {
                unsigned long w = (unsigned long)value[at] | (unsigned long)value[at + 1] << 8 | (unsigned long)value[at + 2] << 16 | (unsigned long)value[at + 3] << 24;
                unsigned long h = (unsigned long)value[at + 4] | (unsigned long)value[at + 5] << 8 | (unsigned long)value[at + 6] << 16 | (unsigned long)value[at + 7] << 24;

                at += 8;
                if (!w || !h || w > 4096 || h > 4096 || w * h * 4 > length - at)
                        break;
                if (w <= TRAY_SIDE && h <= TRAY_SIDE && w * h > best_w * best_h)
                        best = at, best_w = w, best_h = h;
                if (!least_w || w * h < least_w * least_h)
                        least = at, least_w = w, least_h = h;
                at += w * h * 4;
        }
        if (!best_w)
                best = least, best_w = least_w, best_h = least_h;
        it = &compositor_tray.item[place];
        if (!best_w || !(words = (unsigned int *)memory_checked((positive)best_w * best_h * 4)))
                return;
        for (unsigned long k = 0; k < best_w * best_h; k++)
        {
                const unsigned char *p = value + best + 4 * k; // little-endian words: blue, green, red, alpha
                unsigned int a = p[3];

                words[k] = a << 24 | ((p[2] * a + 127) / 255) << 16 | ((p[1] * a + 127) / 255) << 8 | (p[0] * a + 127) / 255;
        }
        listed = compositor_tray_listed(it);
        compositor_tray_picture_take(it, words, (int)best_w, (int)best_h, compositor_tray_sum(value + best, best_w * best_h * 4, 0xcbf29ce484222325ull));
        if (!listed && compositor_tray_listed(it))
                compositor_tray_settle();
        compositor_tray_changed();
}

/* ---- presses ---- */

// An ask for the bus (TRAY_DOOR): written whole, or not at all when the bus is not there to read it.
static void compositor_tray_ask(unsigned int number, unsigned int kind, int a, int b, int c)
{
        struct tray_ask ask = {TRAY_ASK_MAGIC, kind, number, a, b, c, {0, 0}};
        long door = compositor_call(syscall(openat), (positive)AT_FDCWD, (positive)compositor_tray_door, 01 | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW, 0, 0, 0);

        if (door < 0)
                return;
        (void)compositor_call(syscall(write), (positive)door, (positive)&ask, sizeof ask, 0, 0, 0);
        system_close(door);
}

// The rectangle of the band's cell slot on the desktop, the band's own view taken: 1, or 0 when it has none.
static int compositor_tray_cell(int band, int slot, int rect[4])
{
        struct taskbar_view view;
        int got;

        if (band < 0 || band >= compositor_bands())
                return 0;
        compositor.band_at = band, view = compositor_band_view();
        got = taskbar_anchor(&view, slot, &rect[0], &rect[1], &rect[2], &rect[3]);
        compositor.band_at = 0;
        return got;
}

// A press of the item at `at` (button 1 main, 2 second, 3 its menu) at x, y, the middle of its cell on band, rect the cell.
static void compositor_tray_item_press(int at, int button, int x, int y, int band, const int rect[4])
{
        struct compositor_tray_item *it = &compositor_tray.item[at];

        if (it->source == COMPOSITOR_TRAY_X11)
        {
                if (it->click)
                        it->click(it->owner, it->number, button);
                return;
        }
        if ((button == 3 || (button == 1 && (it->flags & TRAY_ITEM_IS_MENU))) && it->row_count)
                return compositor_tray_menu_show(at, band, rect, 0, 1);
        if (button == 1)
        {
                compositor_tray.pressed = it->number, compositor_tray.pressed_open = it->open, compositor_tray.pressed_band = band;
                compositor_tray.pressed_at = clock_monotonic_nanoseconds();
                memory_copy(compositor_tray.pressed_rect, rect, sizeof compositor_tray.pressed_rect);
        }
        compositor_tray_ask(it->number, TRAY_ASK_PRESS, button, x, y);
}

/* ---- the menus ---- */

/*
        Item at's menu on band beside rect: the level under the row of level (0 its own rows), as taskbar.c builds it from the item's
        rows (a submenu's level with a row back first, the top level with the person's row last). With tell, its program is told the
        level opened; not when it is shown again because its rows changed, which the telling may have changed (a menu made anew each
        time it opens would never rest).
*/
static void compositor_tray_menu_show(int at, int band, const int rect[4], int level, int tell)
{
        struct compositor_tray_item *it = &compositor_tray.item[at];
        struct taskbar_view view;
        int shown, parent = level > 0 ? compositor_tray.menu_level[level] : 0, same;

        if (band < 0 || band >= compositor_bands())
                return;
        same = compositor_tray.menu && !compositor_tray.grid && compositor_tray.menu_source == it->source && compositor_tray.menu_number == it->number;
        if (same)
                compositor_tray.menu = 0; // a level of the same menu in place of another: its program is not told it closed
        compositor_menu_close();
        compositor.band_at = band, view = compositor_band_view(), compositor_menu.band = band, compositor_menu.drawn = 0;
        shown = taskbar_tray_menu_open(&view, rect, it->rows, it->rows_bytes, parent, it->hidden);
        compositor.band_at = 0;
        if (!shown)
        {
                if (same && it->source == COMPOSITOR_TRAY_BUS)
                        compositor_tray_ask(it->number, TRAY_ASK_CLOSED, 0, 0, 0);
                return;
        }
        if (shown == 2) // its row is gone from its menu: its own rows instead
                level = 0, parent = 0;
        compositor_tray.menu = 1, compositor_tray.grid = 0, compositor_tray.menu_source = it->source, compositor_tray.menu_number = it->number;
        compositor_tray.menu_band = band, compositor_tray.menu_depth = level;
        memory_copy(compositor_tray.menu_rect, rect, sizeof compositor_tray.menu_rect);
        compositor_moon_menu_damage();
        if (tell && it->source == COMPOSITOR_TRAY_BUS)
                compositor_tray_ask(it->number, TRAY_ASK_SHOWN, parent, 0, 0);
}

// The band's menu put away (compositor_menu_close): an item's menu tells its program it closed.
static void compositor_tray_menu_gone(void)
{
        int at = compositor_tray.menu && !compositor_tray.grid ? compositor_tray_find(compositor_tray.menu_source, null, compositor_tray.menu_number) : -1;

        if (at >= 0 && compositor_tray.menu_source == COMPOSITOR_TRAY_BUS)
                compositor_tray_ask(compositor_tray.menu_number, TRAY_ASK_CLOSED, 0, 0, 0);
        compositor_tray.menu = compositor_tray.grid = 0;
}

static int compositor_tray_menu_item(void)
{
        return compositor_tray.menu ? compositor_tray_find(compositor_tray.menu_source, null, compositor_tray.menu_number) : -1;
}

/*
        A row of a tray menu chosen (TASKBAR_MENU_TRAY_*): a submenu's row opens its level in its place, the row back the level above, a
        program's row is told to it, and the person's row moves the item. In the hidden icons, a cell's press is its item's.
*/
static void compositor_tray_chose(int id)
{
        int at = compositor_tray_menu_item(), band = compositor_tray.menu_band, rect[4], depth = compositor_tray.menu_depth, row;
        unsigned int flags;
        struct compositor_tray_item *it = at >= 0 && !compositor_tray.grid ? &compositor_tray.item[at] : null;

        memory_copy(rect, compositor_tray.menu_rect, sizeof rect);
        if (compositor_tray.menu && compositor_tray.grid)
        {
                int cell = id >= TASKBAR_MENU_TRAY_CELL ? (id - TASKBAR_MENU_TRAY_CELL) / 4 : -1, button = (id - TASKBAR_MENU_TRAY_CELL) & 3;
                int got = cell >= 0 ? compositor_tray_nth(cell, 1) : -1, laid = got >= 0 && taskbar_tray_grid_cell(cell, rect);

                compositor_tray.menu = compositor_tray.grid = 0;
                compositor_menu_close();
                if (laid && button >= 1)
                        compositor_tray_item_press(got, button, rect[0] + rect[2] / 2, rect[1] + rect[3] / 2, band, rect);
                return;
        }
        if (!it)
                return compositor_menu_close();
        if (id == TASKBAR_MENU_TRAY_PLACE)
        {
                compositor_menu_close();
                compositor_tray_place(it, it->hidden);
                return;
        }
        if (id == TASKBAR_MENU_TRAY_BACK && depth > 0)
                return compositor_tray_menu_show(at, band, rect, depth - 1, 1);
        if (!taskbar_tray_menu_row(id, &row, &flags))
                return compositor_menu_close();
        if ((flags & TRAY_ROW_SUBMENU) && depth < TRAY_DEPTH)
        {
                compositor_tray.menu_level[depth + 1] = row;
                return compositor_tray_menu_show(at, band, rect, depth + 1, 1);
        }
        if (it->source == COMPOSITOR_TRAY_BUS)
                compositor_tray_ask(it->number, TRAY_ASK_CLICKED, row, 0, 0);
        compositor_menu_close();
}

/* ---- the panel's calls (compositor.c declares them) ---- */

static int compositor_tray_count(void) { return compositor_tray_nth(-1, 0); }
static int compositor_tray_gen(void) { return compositor.tray_gen; }
static int compositor_tray_hidden_count(void) { return compositor_tray_nth(-1, 1); }

static const unsigned int *compositor_tray_icon(int index, int want, int *side)
{
        int at = compositor_tray_nth(index, 0);
        const unsigned int *made = at >= 0 ? compositor_tray_made(&compositor_tray.item[at], want) : null;

        *side = made ? want : 0;
        return made;
}

static const unsigned int *compositor_tray_hidden_icon(int index, int want, int *side)
{
        int at = compositor_tray_nth(index, 1);
        const unsigned int *made = at >= 0 ? compositor_tray_made(&compositor_tray.item[at], want) : null;

        *side = made ? want : 0;
        return made;
}

static unsigned int compositor_tray_flags(int index)
{
        int at = compositor_tray_nth(index, 0);

        return at >= 0 ? compositor_tray.item[at].flags & (COMPOSITOR_TRAY_ATTENTION | COMPOSITOR_TRAY_MENU | COMPOSITOR_TRAY_PASSIVE) : 0;
}

static unsigned int compositor_tray_hidden_flag(int index)
{
        int at = compositor_tray_nth(index, 1);

        return at >= 0 ? compositor_tray.item[at].flags & (COMPOSITOR_TRAY_ATTENTION | COMPOSITOR_TRAY_MENU | COMPOSITOR_TRAY_PASSIVE) : 0;
}

static unsigned int compositor_tray_hidden_flags(void)
{
        unsigned int flags = 0;

        for (int k = 0, n = compositor_tray_hidden_count(); k < n; k++)
                flags |= compositor_tray_hidden_flag(k);
        return flags;
}

static void compositor_tray_press(int index, int button, int x, int y)
{
        int at = compositor_tray_nth(index, 0), band = compositor.band_hit, rect[4];

        if (at < 0)
                return;
        if (!compositor_tray_cell(band, TASKBAR_TRAY_ITEM_BASE - index, rect))
                rect[0] = x, rect[1] = y, rect[2] = rect[3] = 1;
        compositor_tray_item_press(at, button, x, y, band, rect);
}

static void compositor_tray_item_wheel(int at, int notches, int across)
{
        struct compositor_tray_item *it = &compositor_tray.item[at];

        if (!notches)
                return;
        if (it->source == COMPOSITOR_TRAY_BUS)
                return compositor_tray_ask(it->number, TRAY_ASK_WHEEL, notches, across, 0);
        for (int k = 0; it->click && k < (notches < 0 ? -notches : notches) && k < 10; k++)
                it->click(it->owner, it->number, across ? (notches > 0 ? 6 : 7) : notches > 0 ? 4 : 5); // up 4, down 5, left 6, right 7
}

static void compositor_tray_wheel(int index, int notches)
{
        int at = compositor_tray_nth(index, 0);

        if (at >= 0)
                compositor_tray_item_wheel(at, notches, 0);
}

// The hidden icons, a grid beside rect (the arrow's) on band: 1 shown, 0 not (none hidden, or no face to lay them in).
static int compositor_tray_grid_show(int band, const int rect[4])
{
        struct taskbar_view view;
        int count = compositor_tray_hidden_count(), shown;

        compositor_menu_close();
        if (!count || band < 0 || band >= compositor_bands())
                return 0;
        compositor.band_at = band, view = compositor_band_view(), compositor_menu.band = band, compositor_menu.drawn = 0;
        shown = taskbar_tray_grid_open(&view, rect, count);
        compositor.band_at = 0;
        if (!shown)
                return 0;
        compositor_tray.menu = compositor_tray.grid = 1, compositor_tray.grid_cells = count, compositor_tray.menu_band = band, compositor_tray.menu_number = 0;
        memory_copy(compositor_tray.menu_rect, rect, sizeof compositor_tray.menu_rect);
        compositor_moon_menu_damage();
        return 1;
}

// The hidden icons, a grid above the arrow (band's TASKBAR_OVERFLOW): opened, or put away when it is up already.
static void compositor_tray_overflow(int band)
{
        int rect[4];

        if (compositor_tray.menu && compositor_tray.grid)
                return compositor_menu_close();
        if (compositor_tray_cell(band, TASKBAR_OVERFLOW, rect))
                (void)compositor_tray_grid_show(band, rect);
        else
                compositor_menu_close();
}

// The hidden icons up while the items changed: drawn again, or laid again where they were when their count moved (put away at none).
static void compositor_tray_grid_again(void)
{
        int rect[4], band = compositor_tray.menu_band;

        compositor_menu.drawn = 0;
        compositor_moon_menu_damage();
        if (compositor_tray_hidden_count() == compositor_tray.grid_cells)
                return;
        memory_copy(rect, compositor_tray.menu_rect, sizeof rect);
        compositor_tray.menu = compositor_tray.grid = 0;
        (void)compositor_tray_grid_show(band, rect);
}

/*
        A wheel's turn (v120, 120 a notch) over the band's cell `over` or the hidden icons at x, y: told to the item under the hand in
        whole notches (up is more). 1 when it was a tray item's, or the hidden icons' anywhere over them.
*/
static int compositor_tray_wheel_over(int over, int x, int y, int v120, int horizontal)
{
        static int notch;
        int rect[4], cell = -1, at = -1, index = -1, turns;

        if (compositor_tray.menu && compositor_tray.grid && taskbar_menu_rect(rect) && x >= rect[0] && y >= rect[1] && x < rect[0] + rect[2] &&
            y < rect[1] + rect[3])
                cell = taskbar_tray_grid_at(x, y), at = cell >= 0 ? compositor_tray_nth(cell, 1) : -2;
        else if (over <= TASKBAR_TRAY_ITEM_BASE && over > TASKBAR_TRAY_ITEM_BASE - TASKBAR_TRAY_ITEM_MAX)
                index = TASKBAR_TRAY_ITEM_BASE - over, at = compositor_tray_nth(index, 0);
        else
                return 0;
        if (!(turns = ui_notch_take(&notch, v120)) || at < 0)
                return 1;
        if (index >= 0 && !horizontal)
                compositor_tray_wheel(index, turns); // the panel's call for an item's wheel
        else
                compositor_tray_item_wheel(at, turns, horizontal);
        return 1;
}
