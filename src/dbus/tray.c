/*
        The tray as the session bus hands it to the compositor, and the compositor's presses back.

        WHY

        A program that keeps running in the background (a chat, a sync client, a game store) shows itself in the tray through
        StatusNotifierItem: it registers with org.kde.StatusNotifierWatcher, which is the session bus's own (dbus.c), and a host
        reads its icon, its title, its status and its menu (com.canonical.dbusmenu) over the bus. The host is the bus itself: it
        is the process that already reads what a program of a bowl sends, validated down to the padding, while the compositor
        holds the card and every input device and parses none of it. The bus hands the compositor what it decoded, in this
        file's form; the compositor draws it on the panel and tells the bus what was pressed.

        THE FILE (TRAY_FILE, written by the bus, read by the compositor)

        Written whole each time an item changes, under a name of its own and renamed over the old one, so a reader has the old
        file or the new one; the bus then rings the compositor's door (WINDOWS_CLIP_DOOR, a byte). It holds what is registered
        now and nothing else: its size is what its items hold. A head, then one record for each item, each a multiple of 8 bytes:

            tray_record   the item's number (the bus's, never 0, not used again while the bus runs), what it says of itself
                          (TRAY_*), how many times the bus asked for its menu to be shown, and the counts of what follows
            key           the item's name for the person's placement file (its SNI Id, or the program's own name where the Id
                          is one many programs share), its NUL after it, to 4 bytes
            title         what it is called (Title, else its tooltip's title, else its Id), its NUL, to 4 bytes
            pictures      each: width, height, then width * height premultiplied ARGB words (the item's own, IconPixmap)
            encoded       the bytes of a picture file (a PNG) found by the item's IconName, to 4 bytes, when it has no pixmap
            rows          its menu, depth first: each a tray_row, its label after it (its NUL, to 4 bytes)

        Everything in it was bounded by the bus; the reader (tray_record_read, tray_row_read) checks it all again, because a
        file is a file: a length past its record, a text without its NUL, a picture larger than TRAY_SIDE, a row deeper than
        TRAY_DEPTH, and the whole file is not taken.

        THE DOOR (TRAY_DOOR, the bus's FIFO)

        The compositor writes one struct tray_ask a press (32 bytes: a FIFO write of at most PIPE_BUF is whole), and the bus
        acts on it when the item it names is still registered (dbus_tray_ask). Both files are root's, 0600, beside the window
        table in /run/moonwater.
*/
#ifndef TRAY_INCLUDED
#define TRAY_INCLUDED

#define TRAY_FILE "/run/moonwater/tray"
#define TRAY_DOOR "/run/moonwater/tray.door"
#define TRAY_MAGIC 0x5254574du // "MWTR"
#define TRAY_VERSION 1u

// What an item says of itself. The first three are the panel's (COMPOSITOR_TRAY_ATTENTION, _MENU, _PASSIVE).
#define TRAY_ATTENTION 1u    // NeedsAttention
#define TRAY_MENU 2u         // it has a menu the compositor shows (its rows are in the record)
#define TRAY_PASSIVE 4u      // Passive: it asks to be out of the way
#define TRAY_ITEM_IS_MENU 8u // its main press opens its menu (ItemIsMenu)

// A menu row: what it is and how it is drawn.
#define TRAY_ROW_SEPARATOR 1u
#define TRAY_ROW_DISABLED 2u
#define TRAY_ROW_CHECK 4u   // a check mark when TRAY_ROW_ON
#define TRAY_ROW_RADIO 8u   // a dot when TRAY_ROW_ON
#define TRAY_ROW_ON 16u
#define TRAY_ROW_SUBMENU 32u // its rows follow it, one deeper

/*
        The bounds, each against what a program writes: a text is cut to what is drawn of it (the panel's popup shows a title in one
        line, the kit's menu shows TRAY_LABEL bytes of a row), a picture larger than the panel ever draws is not kept (72 pixels at
        300 percent; 256 is the largest a theme ships for a status icon), and a menu deeper than a person follows is cut where it
        passes TRAY_DEPTH. The bus keeps a menu of at most DBUS_OWN bytes of message, which bounds how much of each there can be.
*/
#define TRAY_TEXT 128
#define TRAY_LABEL 96
#define TRAY_SIDE 256
#define TRAY_DEPTH 16
#define TRAY_FILE_MOST (64ul << 20) // a reader's bound on the whole file: 32 items of the bus's largest replies are under it

struct tray_head
{
        unsigned int magic, version;
        unsigned int gen;   // bumps with every file written: a reader that saw this one has nothing to read again
        unsigned int count; // records
        unsigned long long bytes; // the file's length
};

struct tray_record
{
        unsigned int size;     // the record's bytes, what follows it with it, a multiple of 8
        unsigned int id;       // the bus's number of the item
        unsigned int flags;    // TRAY_*
        unsigned int open;     // bumps when the bus asks for its menu to be shown now (its Activate was refused)
        unsigned int pictures; // pixmaps that follow the texts
        unsigned int encoded;  // bytes of a picture file after them (0: none)
        unsigned int rows;     // menu rows after that
        unsigned short key, title; // the texts' lengths (without their NUL)
};

struct tray_row
{
        int id;                       // the row's id in the item's menu (com.canonical.dbusmenu)
        unsigned short depth, flags;  // depth 0 is the menu's own rows; TRAY_ROW_*
        unsigned short label, spare;  // the label's length (without its NUL), its _ mnemonic taken out
};

_Static_assert(sizeof(struct tray_head) == 24 && sizeof(struct tray_record) == 32 && sizeof(struct tray_row) == 12, "the file is read as it is");

// A press of the compositor's, for the bus (TRAY_DOOR).
#define TRAY_ASK_MAGIC 0x4b534154u // "TASK"
enum
{
        TRAY_ASK_PRESS = 1, // a: 1 main (Activate), 2 second (SecondaryActivate), 3 the menu (ContextMenu, when it has none); b, c: x, y
        TRAY_ASK_WHEEL,     // a: notches (Scroll by 120 a notch), b: 1 across
        TRAY_ASK_SHOWN,     // a: a row of its menu was opened (0 the menu itself): AboutToShow and the "opened" event
        TRAY_ASK_CLICKED,   // a: the row chosen: the "clicked" event
        TRAY_ASK_CLOSED     // a: the row (0 the menu) put away: the "closed" event
};

struct tray_ask
{
        unsigned int magic, kind, id;
        int a, b, c;
        unsigned int spare[2];
};

_Static_assert(sizeof(struct tray_ask) == 32, "an ask is one write");

static inline unsigned long tray_round(unsigned long n, unsigned long to) { return (n + to - 1) & ~(to - 1); }

// What a record holds, read in place; the pointers are into the file.
struct tray_view
{
        unsigned int id, flags, open, pictures, encoded, rows;
        const char *key, *title;
        const unsigned char *picture; // the first pixmap (tray_picture_read walks them)
        const unsigned char *file;    // the encoded picture's bytes
        const unsigned char *row;     // the first row (tray_row_read walks them)
        const unsigned char *stop;    // the record's end
};

// A text of a record at *at: length bytes, its NUL, within limit. The end, to 4 bytes, or 0.
static inline const unsigned char *tray_text_at(const unsigned char *at, const unsigned char *limit, unsigned long length, unsigned long most)
{
        if (length > most || (unsigned long)(limit - at) < length + 1 || at[length])
                return 0;
        for (unsigned long k = 0; k < length; k++)
                if (!at[k])
                        return 0;
        return at + tray_round(length + 1, 4) <= limit ? at + tray_round(length + 1, 4) : 0;
}

// A pixmap at *at: its side and its words; *at past it. 0 when it is not one.
static inline int tray_picture_read(const unsigned char **at, const unsigned char *limit, unsigned int *width, unsigned int *height, const unsigned int **words)
{
        unsigned int w, h;

        if ((unsigned long)(limit - *at) < 8)
                return 0;
        w = ((const unsigned int *)*at)[0], h = ((const unsigned int *)*at)[1];
        if (!w || !h || w > TRAY_SIDE || h > TRAY_SIDE || (unsigned long)(limit - *at) - 8 < (unsigned long)w * h * 4)
                return 0;
        *width = w, *height = h, *words = (const unsigned int *)(*at + 8);
        *at += 8 + (unsigned long)w * h * 4;
        return 1;
}

// A menu row at *at: the row and its label; *at past it. 0 when it is not one.
static inline int tray_row_read(const unsigned char **at, const unsigned char *limit, struct tray_row *row, const char **label)
{
        const unsigned char *after;

        if ((unsigned long)(limit - *at) < sizeof *row)
                return 0;
        *row = *(const struct tray_row *)*at;
        if (row->depth >= TRAY_DEPTH || !(after = tray_text_at(*at + sizeof *row, limit, row->label, TRAY_LABEL)))
                return 0;
        *label = (const char *)(*at + sizeof *row);
        *at = after;
        return 1;
}

/*
        The record at offset *at of a file of length bytes, read and checked whole (its texts, every pixmap, the encoded bytes, every
        row); *at past it. 1 a record, 0 the file's end, -1 a file that is not one (nothing of it is to be taken).
*/
static inline int tray_record_read(const unsigned char *file, unsigned long length, unsigned long *at, struct tray_view *v)
{
        const struct tray_record *r;
        const unsigned char *p, *limit, *walk;

        if (*at == length)
                return 0;
        if (*at + sizeof *r > length || (*at & 7))
                return -1;
        r = (const struct tray_record *)(file + *at);
        if (r->size < sizeof *r || (r->size & 7) || r->size > length - *at || !r->id)
                return -1;
        limit = file + *at + r->size;
        if (!(p = tray_text_at(file + *at + sizeof *r, limit, r->key, TRAY_TEXT)))
                return -1;
        v->key = (const char *)(file + *at + sizeof *r);
        v->title = (const char *)p;
        if (!(p = tray_text_at(p, limit, r->title, TRAY_TEXT)))
                return -1;
        v->picture = walk = p;
        for (unsigned int k = 0; k < r->pictures; k++)
        {
                unsigned int w, h;
                const unsigned int *words;

                if (!tray_picture_read(&walk, limit, &w, &h, &words))
                        return -1;
        }
        if (r->encoded > (unsigned long)(limit - walk) || tray_round(r->encoded, 4) > (unsigned long)(limit - walk))
                return -1;
        v->file = walk;
        walk += tray_round(r->encoded, 4);
        v->row = walk;
        for (unsigned int k = 0; k < r->rows; k++)
        {
                struct tray_row row;
                const char *label;

                if (!tray_row_read(&walk, limit, &row, &label))
                        return -1;
        }
        if (tray_round((unsigned long)(walk - (file + *at)), 8) != r->size)
                return -1;
        v->id = r->id, v->flags = r->flags, v->open = r->open, v->pictures = r->pictures, v->encoded = r->encoded, v->rows = r->rows;
        v->stop = limit;
        *at += r->size;
        return 1;
}

// The head of a file: its record count, or -1 when it is not one of this version, of this length.
static inline long tray_head_read(const unsigned char *file, unsigned long length, unsigned int *gen)
{
        const struct tray_head *h = (const struct tray_head *)file;

        if (length < sizeof *h || length > TRAY_FILE_MOST || h->magic != TRAY_MAGIC || h->version != TRAY_VERSION || h->bytes != length)
                return -1;
        *gen = h->gen;
        return (long)h->count;
}

#endif /* TRAY_INCLUDED */
