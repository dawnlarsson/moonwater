/*
        The on-screen keyboard, as a window on the compositor in userspace.

        A strip along the bottom of the primary screen, above the panel: four rows of keys laid out by the kit's view and drawn with
        the kit's buttons (ui.c), and at the end of the top two rows a column of two more, the same on every page: the X, which puts the
        keyboard away whatever it is showing (a close of its own row, which the compositor takes for that, manage.c compositor_osk_away),
        and the pin, the setting keyboard onscreen pin (/root/keyboard.onscreen.pin), which the compositor reads and says back in the
        table's osk_pin: pinned, a keyboard that is up stays up when no field needs it, until its X puts it away.

        The keyboard never has the keys. Its window is WINDOW_NO_KEYS, so a press on a key does not move the keys from the field that has them (the compositor never gives a WINDOW_NO_KEYS window the keys, when it is made or pressed), and
        WINDOW_NO_TAB, so it is in no focus cycle. A key is sent to the window with the keys as a key of the keyboard's own would be:
        its evdev code, the character the key makes, and the modifiers (Shift), through the window table's key ring (windows_keyboard_send,
        window.c), which the compositor reads (compositor_osk_read) only while a press of the person's is on this window. So the
        editor, the terminal, the launcher and the Settings fields take the keys unchanged. A client of Wayland has no character to read,
        only keys by its keymap, so for it the compositor looks the character up in the layout in use and sends the key and the Shift or
        AltGr that types it there (compositor_wl_osk_key, wayland_host.c): the keyboard's code is only where it asks first, and a character
        no key of the layout has (a long press's accent) is committed to the client's text field when it has one open.

        Pages: the letters; the numbers and the common symbols, with Tab and the arrows on the second symbols page; and the
        second symbols page. The letters follow the keyboard layout the compositor keeps (the table's osk_layout): osk_layouts has the
        letter rows of each layout (QWERTY, QWERTZ, AZERTY, and the Nordic, Spanish, Italian, Arabic, Hebrew and Persian ones), and
        QWERTY for a layout that is not listed. Shift is a latch: one tap makes the next letter a capital, two taps in a row (within
        OSK_SHIFT_NS) hold it for every letter, one more tap lets go. Backspace and the arrows repeat while their key is held (after OSK_HOLD_NS, every
        OSK_REPEAT_NS). A key's feedback is the kit's: its ripple, its press and its hover.

        A letter held for the kit's hold (UI_HOLD_NS) shows its accents (osk_accents, the Latin letters of the Settings languages) in a
        row above the key, or over it on the top row. The letter is typed on the press, as any key's; lifting on an accent takes that
        letter back with one Backspace and types the accent on the key's own code (and its character: the windows of the kit read that,
        a client of Wayland has it from the layout's key or a text commit, as above); lifting anywhere else sends nothing more.

        The keyboard is a thin strip across the output (osk_width_of, osk_height_of): as wide as the output, up to OSK_WIDTH_MOST, and as
        high as four rows of the kit's touch target, UI_TARGET a row: a key and the gap under it, which the kit's reach (ui_reach_hit)
        takes a touch on for the nearer key; never over half of an output too short for that. It is sized again when the output changes
        (osk_tick), and the compositor puts it away when a screen turns (compositor_osk_turned), unless it is pinned.
        On a phone (mobile mode: the output has a room, windows_roomed) the strip is the room's whole width, side to side of the safe
        area at its foot, and has no side column: no X and no pin, since a tap anywhere off the keyboard puts it away and lets the field
        go (manage.c compositor_osk_dismiss).

        Two fingers at once (a shift held with a letter) is not done: a window's events carry no finger, so the compositor does not tell
        a second press from a first. The keyboard takes presses one at a time.

            osk [-f FONT.ttf] [-t FILE] [-k]

        -f is the face the keys are drawn in. -t FILE writes the screen rectangle of each key, in pixels, when the keyboard opens (the
        keyboard's own test hook, for the e2e lane): one line a key, "page row column x y w h label", and the X and the pin after the
        pages as page OSK_PAGE_SIDE. -k is the desktop's start (session.rover): kept away until a field needs it. A person's start
        (MOONWATER_ASKED: the launcher's Keyboard, a pin of it, osk typed) comes up at once (manage.c compositor_take_first); with a
        keyboard up already, a start asks that one up instead and stops.

        Dawn Larsson - Apache-2.0 license
        github.com/dawnlarsson/moonwater
*/
#ifndef MOONWATER_CANVAS_OSK
#define MOONWATER_CANVAS_OSK

#define OSK_WIDTH_MOST 960   // logical pixels: the widest the strip spans on wide screens, centred at the bottom
#define OSK_WIDTH_LEAST 360  // logical pixels: the narrowest a hand resize allows
#define OSK_HEIGHT_LEAST 120 // logical pixels: the shortest a hand resize allows
#define OSK_GAP UI_KEY_GAP   // between keys and between rows, logical (the class "keyrow" says it for the view)
#define OSK_TOUCH (UI_TARGET - OSK_GAP) // a key's height, logical: with the gap under it a row is the kit's touch target, UI_TARGET
#define OSK_EDGE (OSK_GAP / 2)          // from the keyboard's edge to its keys, logical: half a gap, so the outer rows' targets are whole
#define OSK_SIDE UI_TARGET              // the side column's width, logical: the X and the pin, each a target across
#define OSK_ROWS 4
#define OSK_COLS 12          // the most keys a row has (spacers count)
#define OSK_PAGES 3
#define OSK_KEYS (OSK_ROWS * OSK_COLS) // the keys' controls; the side column's come after them
#define OSK_SIDE_CLOSE 0                // the X, at the end of the top row
#define OSK_SIDE_PIN 1                  // the pin, under it
#define OSK_SIDES 2
#define OSK_CONTROLS (OSK_KEYS + OSK_SIDES)
// The keyboard's height, logical: four rows of the touch target (192 at the kit's 48), a thin strip on any output.
#define OSK_HEIGHT (2 * OSK_EDGE + OSK_ROWS * OSK_TOUCH + (OSK_ROWS - 1) * OSK_GAP)
#define OSK_HOLD_NS 500000000ull   // a held key repeats after this
#define OSK_REPEAT_NS 60000000ull  // and then every this
#define OSK_SHIFT_NS 400000000ull  // two taps of Shift this close make it hold (caps)
#define OSK_ALT_MOST 9             // the accents a letter has in the table below (its row is ten: the letter and nine)
#define OSK_ALT_PATH_MOST 256      // the trace's name with ".alt" on it
#define OSK_TRACE_LINE 96
#define OSK_TRACE_MOST (((OSK_PAGES + 1) * OSK_KEYS + OSK_SIDES) * OSK_TRACE_LINE) // the pages, the email page and the side column

// What a key does.
#define OSK_NONE 0   // a space between keys: drawn nowhere, hit by nothing
#define OSK_CHAR 1   // sends its character (and its evdev code)
#define OSK_SHIFT 2  // the latch
#define OSK_BACK 3   // Backspace, repeats
#define OSK_ENTER 4
#define OSK_SPACE 5
#define OSK_TAB 6
#define OSK_ARROW 7  // repeats; its code is the arrow's
#define OSK_PAGE 8   // shows the page in its alt
#define OSK_WORD 9   // a short run of letters and dots (.com): each character is a key press and a release

// The content purposes the page is picked by (the protocol's content_purpose values, the table's osk_purpose).
#define OSK_PURPOSE_DIGITS 2
#define OSK_PURPOSE_NUMBER 3
#define OSK_PURPOSE_PHONE 4
#define OSK_PURPOSE_URL 5
#define OSK_PURPOSE_EMAIL 6

// The evdev codes the keys send (linux/input-event-codes.h).
#define OSK_CODE_BACKSPACE 14
#define OSK_CODE_TAB 15
#define OSK_CODE_ENTER 28
#define OSK_CODE_SPACE 57
#define OSK_CODE_LEFT 105
#define OSK_CODE_RIGHT 106
#define OSK_CODE_UP 103
#define OSK_CODE_DOWN 108

struct osk_key
{
        unsigned char kind, span;   // what the key does; its width in halves of a unit, against the others in its row
        unsigned short code;        // the evdev code it sends
        unsigned int ch, alt;       // the character it makes (OSK_CHAR), and the one with Shift (0: the letter's capital); OSK_PAGE: the page
        const char address_to word; // the words on it, for a key that makes no character
};

#define OSK_L(code, ch) {OSK_CHAR, 2, code, ch, 0, null}
#define OSK_W(kind, span, code, word) {kind, span, code, 0, 0, word}
#define OSK_S(kind, span) {kind, span, 0, 0, 0, null}
#define OSK_P(span, page, word) {OSK_PAGE, span, 0, 0, page, word}
#define OSK_C(code, ch, alt) {OSK_CHAR, 2, code, ch, alt, null}

#define OSK_PAGE_LETTERS 0
#define OSK_PAGE_NUMBERS 1
#define OSK_PAGE_SYMBOLS 2
#define OSK_PAGE_SIDE (OSK_PAGES + 1) // the trace's page of the side column, after the email page (OSK_PAGES)

// The pin's symbol, on the grid of the kit's symbols (struct ui_icon_part, halves of a 24th of its side): a pushpin on its point, its
// head, its body and its collar over the needle. The X is the kit's cross (UI_ICON_REMOVE).
static const struct ui_icon_part osk_pin_parts[] = {
    {UI_ICON_BOX, 15, 6, 33, 11, 2}, {UI_ICON_BOX, 19, 11, 29, 24, 1}, {UI_ICON_BOX, 12, 24, 36, 29, 2}, {UI_ICON_LINE, 24, 29, 24, 43, 0}};

// The letter rows of each keyboard layout the compositor keeps (keymap.c's compositor_layouts), by its name (two letters, packed: us is
// 'u' | 's' << 8). Each key is the evdev code of the physical key the layout has the letter on (osk_pair), so the letter a press sends
// is the one the layout types there (a Wayland client makes its character from the code). A row ends at code 0. A layout with its own
// rows is listed by each of its names (sv, nb and gb are the layouts se, no and uk). QWERTY is the default, for a layout that is not listed.
#define OSK_LAYOUT(a, b) ((unsigned int)(a) | (unsigned int)(b) << 8)
#define OSK_K(code, ch) {code, ch}
struct osk_pair
{
        unsigned short code;
        unsigned int ch;
};
static const struct osk_pair osk_qwerty_0[] = {OSK_K(16, 'q'), OSK_K(17, 'w'), OSK_K(18, 'e'), OSK_K(19, 'r'), OSK_K(20, 't'), OSK_K(21, 'y'),
                                               OSK_K(22, 'u'), OSK_K(23, 'i'), OSK_K(24, 'o'), OSK_K(25, 'p'), {0, 0}};
static const struct osk_pair osk_qwerty_1[] = {OSK_K(30, 'a'), OSK_K(31, 's'), OSK_K(32, 'd'), OSK_K(33, 'f'), OSK_K(34, 'g'), OSK_K(35, 'h'),
                                               OSK_K(36, 'j'), OSK_K(37, 'k'), OSK_K(38, 'l'), {0, 0}};
static const struct osk_pair osk_qwerty_2[] = {OSK_K(44, 'z'), OSK_K(45, 'x'), OSK_K(46, 'c'), OSK_K(47, 'v'), OSK_K(48, 'b'), OSK_K(49, 'n'),
                                               OSK_K(50, 'm'), {0, 0}};
// QWERTZ (de): the Z is where Y is, the Y where Z is, and the umlauts on the keys after P, L and the apostrophe.
static const struct osk_pair osk_de_0[] = {OSK_K(16, 'q'), OSK_K(17, 'w'), OSK_K(18, 'e'), OSK_K(19, 'r'), OSK_K(20, 't'), OSK_K(21, 'z'),
                                           OSK_K(22, 'u'), OSK_K(23, 'i'), OSK_K(24, 'o'), OSK_K(25, 'p'), OSK_K(26, 0xfc), {0, 0}};
static const struct osk_pair osk_de_1[] = {OSK_K(30, 'a'), OSK_K(31, 's'), OSK_K(32, 'd'), OSK_K(33, 'f'), OSK_K(34, 'g'), OSK_K(35, 'h'),
                                           OSK_K(36, 'j'), OSK_K(37, 'k'), OSK_K(38, 'l'), OSK_K(39, 0xf6), OSK_K(40, 0xe4), {0, 0}};
static const struct osk_pair osk_de_2[] = {OSK_K(44, 'y'), OSK_K(45, 'x'), OSK_K(46, 'c'), OSK_K(47, 'v'), OSK_K(48, 'b'), OSK_K(49, 'n'),
                                           OSK_K(50, 'm'), {0, 0}};
// AZERTY (fr): A is on Q's key, Z on W's, and M is the key after L; the rows have 10, 10 and 6 letters.
static const struct osk_pair osk_fr_0[] = {OSK_K(16, 'a'), OSK_K(17, 'z'), OSK_K(18, 'e'), OSK_K(19, 'r'), OSK_K(20, 't'), OSK_K(21, 'y'),
                                           OSK_K(22, 'u'), OSK_K(23, 'i'), OSK_K(24, 'o'), OSK_K(25, 'p'), {0, 0}};
static const struct osk_pair osk_fr_1[] = {OSK_K(30, 'q'), OSK_K(31, 's'), OSK_K(32, 'd'), OSK_K(33, 'f'), OSK_K(34, 'g'), OSK_K(35, 'h'),
                                           OSK_K(36, 'j'), OSK_K(37, 'k'), OSK_K(38, 'l'), OSK_K(39, 'm'), {0, 0}};
static const struct osk_pair osk_fr_2[] = {OSK_K(44, 'w'), OSK_K(45, 'x'), OSK_K(46, 'c'), OSK_K(47, 'v'), OSK_K(48, 'b'), OSK_K(49, 'n'),
                                           {0, 0}};
// Spanish (es): QWERTY with the n-tilde on the key after L.
static const struct osk_pair osk_es_1[] = {OSK_K(30, 'a'), OSK_K(31, 's'), OSK_K(32, 'd'), OSK_K(33, 'f'), OSK_K(34, 'g'), OSK_K(35, 'h'),
                                           OSK_K(36, 'j'), OSK_K(37, 'k'), OSK_K(38, 'l'), OSK_K(39, 0xf1), {0, 0}};
// Italian (it): the e-grave after P, the o-grave and a-grave after L and the apostrophe, and the u-grave on the backslash key (43).
static const struct osk_pair osk_it_0[] = {OSK_K(16, 'q'), OSK_K(17, 'w'), OSK_K(18, 'e'), OSK_K(19, 'r'), OSK_K(20, 't'), OSK_K(21, 'y'),
                                           OSK_K(22, 'u'), OSK_K(23, 'i'), OSK_K(24, 'o'), OSK_K(25, 'p'), OSK_K(26, 0xe8), {0, 0}};
static const struct osk_pair osk_it_1[] = {OSK_K(30, 'a'), OSK_K(31, 's'), OSK_K(32, 'd'), OSK_K(33, 'f'), OSK_K(34, 'g'), OSK_K(35, 'h'),
                                           OSK_K(36, 'j'), OSK_K(37, 'k'), OSK_K(38, 'l'), OSK_K(39, 0xf2), OSK_K(40, 0xe0), OSK_K(43, 0xf9),
                                           {0, 0}};
// Swedish and Finnish (se, sv, fi): the a-ring after P, the o-diaeresis and a-diaeresis after L and the apostrophe.
static const struct osk_pair osk_se_0[] = {OSK_K(16, 'q'), OSK_K(17, 'w'), OSK_K(18, 'e'), OSK_K(19, 'r'), OSK_K(20, 't'), OSK_K(21, 'y'),
                                           OSK_K(22, 'u'), OSK_K(23, 'i'), OSK_K(24, 'o'), OSK_K(25, 'p'), OSK_K(26, 0xe5), {0, 0}};
static const struct osk_pair osk_se_1[] = {OSK_K(30, 'a'), OSK_K(31, 's'), OSK_K(32, 'd'), OSK_K(33, 'f'), OSK_K(34, 'g'), OSK_K(35, 'h'),
                                           OSK_K(36, 'j'), OSK_K(37, 'k'), OSK_K(38, 'l'), OSK_K(39, 0xf6), OSK_K(40, 0xe4), {0, 0}};
// Norwegian (no, nb): the a-ring after P, the o-stroke and ae after L and the apostrophe.
static const struct osk_pair osk_no_1[] = {OSK_K(30, 'a'), OSK_K(31, 's'), OSK_K(32, 'd'), OSK_K(33, 'f'), OSK_K(34, 'g'), OSK_K(35, 'h'),
                                           OSK_K(36, 'j'), OSK_K(37, 'k'), OSK_K(38, 'l'), OSK_K(39, 0xf8), OSK_K(40, 0xe6), {0, 0}};
// Danish (dk): the same row with ae after L and the o-stroke on the apostrophe (keymap.c's compositor_dk).
static const struct osk_pair osk_dk_1[] = {OSK_K(30, 'a'), OSK_K(31, 's'), OSK_K(32, 'd'), OSK_K(33, 'f'), OSK_K(34, 'g'), OSK_K(35, 'h'),
                                           OSK_K(36, 'j'), OSK_K(37, 'k'), OSK_K(38, 'l'), OSK_K(39, 0xe6), OSK_K(40, 0xf8), {0, 0}};
// Arabic (ar), Hebrew (il) and Persian (ir): the base letters of keymap.c's tables, on the keys of their place (the grave key is a letter
// in Arabic, and the Hebrew and Persian rows end in punctuation that the layout puts there). A row of ten letters has Shift and Back.
static const struct osk_pair osk_ar_0[] = {OSK_K(16, 0x636), OSK_K(17, 0x635), OSK_K(18, 0x62b), OSK_K(19, 0x642), OSK_K(20, 0x641),
                                           OSK_K(21, 0x63a), OSK_K(22, 0x639), OSK_K(23, 0x647), OSK_K(24, 0x62e), OSK_K(25, 0x62d),
                                           OSK_K(26, 0x62c), OSK_K(27, 0x62f), {0, 0}};
static const struct osk_pair osk_ar_1[] = {OSK_K(30, 0x634), OSK_K(31, 0x633), OSK_K(32, 0x64a), OSK_K(33, 0x628), OSK_K(34, 0x644),
                                           OSK_K(35, 0x627), OSK_K(36, 0x62a), OSK_K(37, 0x646), OSK_K(38, 0x645), OSK_K(39, 0x643),
                                           OSK_K(40, 0x637), OSK_K(41, 0x630), {0, 0}};
static const struct osk_pair osk_ar_2[] = {OSK_K(44, 0x626), OSK_K(45, 0x621), OSK_K(46, 0x624), OSK_K(47, 0x631), OSK_K(48, 0xfefb),
                                           OSK_K(49, 0x649), OSK_K(50, 0x629), OSK_K(51, 0x648), OSK_K(52, 0x632), OSK_K(53, 0x638), {0, 0}};
static const struct osk_pair osk_il_0[] = {OSK_K(16, '/'), OSK_K(17, '\''), OSK_K(18, 0x5e7), OSK_K(19, 0x5e8), OSK_K(20, 0x5d0),
                                           OSK_K(21, 0x5d8), OSK_K(22, 0x5d5), OSK_K(23, 0x5df), OSK_K(24, 0x5dd), OSK_K(25, 0x5e4),
                                           OSK_K(26, ']'), OSK_K(27, '['), {0, 0}};
static const struct osk_pair osk_il_1[] = {OSK_K(30, 0x5e9), OSK_K(31, 0x5d3), OSK_K(32, 0x5d2), OSK_K(33, 0x5db), OSK_K(34, 0x5e2),
                                           OSK_K(35, 0x5d9), OSK_K(36, 0x5d7), OSK_K(37, 0x5dc), OSK_K(38, 0x5da), OSK_K(39, 0x5e3),
                                           OSK_K(40, ','), OSK_K(41, ';'), {0, 0}};
static const struct osk_pair osk_il_2[] = {OSK_K(44, 0x5d6), OSK_K(45, 0x5e1), OSK_K(46, 0x5d1), OSK_K(47, 0x5d4), OSK_K(48, 0x5e0),
                                           OSK_K(49, 0x5de), OSK_K(50, 0x5e6), OSK_K(51, 0x5ea), OSK_K(52, 0x5e5), OSK_K(53, '.'), {0, 0}};
static const struct osk_pair osk_ir_0[] = {OSK_K(16, 0x636), OSK_K(17, 0x635), OSK_K(18, 0x62b), OSK_K(19, 0x642), OSK_K(20, 0x641),
                                           OSK_K(21, 0x63a), OSK_K(22, 0x639), OSK_K(23, 0x647), OSK_K(24, 0x62e), OSK_K(25, 0x62d),
                                           OSK_K(26, 0x62c), OSK_K(27, 0x686), {0, 0}};
static const struct osk_pair osk_ir_1[] = {OSK_K(30, 0x634), OSK_K(31, 0x633), OSK_K(32, 0x6cc), OSK_K(33, 0x628), OSK_K(34, 0x644),
                                           OSK_K(35, 0x627), OSK_K(36, 0x62a), OSK_K(37, 0x646), OSK_K(38, 0x645), OSK_K(39, 0x6a9),
                                           OSK_K(40, 0x6af), {0, 0}};
static const struct osk_pair osk_ir_2[] = {OSK_K(44, 0x638), OSK_K(45, 0x637), OSK_K(46, 0x632), OSK_K(47, 0x631), OSK_K(48, 0x630),
                                           OSK_K(49, 0x62f), OSK_K(50, 0x67e), OSK_K(51, 0x648), OSK_K(52, '.'), OSK_K(53, '/'), {0, 0}};
static const struct osk_layout
{
        unsigned int name;
        const struct osk_pair address_to rows[3];
} osk_layouts[] = {
    {OSK_LAYOUT('u', 's'), {osk_qwerty_0, osk_qwerty_1, osk_qwerty_2}},
    {OSK_LAYOUT('u', 'k'), {osk_qwerty_0, osk_qwerty_1, osk_qwerty_2}},
    {OSK_LAYOUT('g', 'b'), {osk_qwerty_0, osk_qwerty_1, osk_qwerty_2}},
    {OSK_LAYOUT('d', 'e'), {osk_de_0, osk_de_1, osk_de_2}},
    {OSK_LAYOUT('f', 'r'), {osk_fr_0, osk_fr_1, osk_fr_2}},
    {OSK_LAYOUT('e', 's'), {osk_qwerty_0, osk_es_1, osk_qwerty_2}},
    {OSK_LAYOUT('i', 't'), {osk_it_0, osk_it_1, osk_qwerty_2}},
    {OSK_LAYOUT('s', 'e'), {osk_se_0, osk_se_1, osk_qwerty_2}},
    {OSK_LAYOUT('s', 'v'), {osk_se_0, osk_se_1, osk_qwerty_2}},
    {OSK_LAYOUT('f', 'i'), {osk_se_0, osk_se_1, osk_qwerty_2}},
    {OSK_LAYOUT('n', 'o'), {osk_se_0, osk_no_1, osk_qwerty_2}},
    {OSK_LAYOUT('n', 'b'), {osk_se_0, osk_no_1, osk_qwerty_2}},
    {OSK_LAYOUT('d', 'k'), {osk_se_0, osk_dk_1, osk_qwerty_2}},
    {OSK_LAYOUT('a', 'r'), {osk_ar_0, osk_ar_1, osk_ar_2}},
    {OSK_LAYOUT('i', 'l'), {osk_il_0, osk_il_1, osk_il_2}},
    {OSK_LAYOUT('i', 'r'), {osk_ir_0, osk_ir_1, osk_ir_2}},
};

// The accents a long press of a letter shows: each row is the lower-case letter and the characters it takes (code points), in the
// order they are shown. They cover the Latin-script languages of the Settings list (Español, Français, Deutsch, Português, Italiano,
// Nederlands, Polski, Türkçe, Svenska; English has none, and the Cyrillic, Greek, Arabic, Hebrew, Persian and Urdu keyboards are not
// Latin letters). The layout does not change them. Capitals come from unicode_case (Shift on the key makes the capital of each).
static const unsigned int osk_accents[][10] = {
    {'a', 0xe0, 0xe1, 0xe2, 0xe4, 0xe3, 0xe5, 0xe6, 0x105},          // à á â ä ã å æ ą
    {'c', 0xe7, 0x107, 0x10d},                                       // ç ć č
    {'e', 0xe9, 0xe8, 0xea, 0xeb, 0x119},                            // é è ê ë ę
    {'g', 0x11f},                                                    // ğ
    {'i', 0xec, 0xed, 0xee, 0xef, 0x131},                            // ì í î ï ı
    {'l', 0x142},                                                    // ł
    {'n', 0xf1, 0x144},                                              // ñ ń
    {'o', 0xf3, 0xf2, 0xf4, 0xf6, 0xf5, 0x153, 0xf8},                // ó ò ô ö õ œ ø
    {'s', 0xdf, 0x15b, 0x15f, 0x161},                                // ß ś ş š
    {'u', 0xf9, 0xfa, 0xfb, 0xfc},                                   // ù ú û ü
    {'y', 0xff},                                                     // ÿ
    {'z', 0x17a, 0x17c, 0x17e},                                      // ź ż ž
};

// The pages: the letters (built for the layout, osk_letters_build), the numbers and the common symbols, the second symbols page. A row
// of keys is the kit's buttons in a line, each as wide as its span of the row's halves says, and the row fills the keyboard's width.
static struct osk_key osk_letter_keys[OSK_ROWS][OSK_COLS];
static const struct osk_key osk_bottom[OSK_COLS] = {
    OSK_P(3, OSK_PAGE_NUMBERS, "123"), OSK_L(51, ','), OSK_W(OSK_SPACE, 10, OSK_CODE_SPACE, "Space"), OSK_L(52, '.'), OSK_W(OSK_ENTER, 3, OSK_CODE_ENTER, "Enter"),
};

static const struct osk_key osk_numbers[OSK_ROWS][OSK_COLS] = {
    {OSK_C(2, '1', 0), OSK_C(3, '2', 0), OSK_C(4, '3', 0), OSK_C(5, '4', 0), OSK_C(6, '5', 0), OSK_C(7, '6', 0), OSK_C(8, '7', 0), OSK_C(9, '8', 0),
     OSK_C(10, '9', 0), OSK_C(11, '0', 0)},
    {OSK_C(12, '-', 0), OSK_C(53, '/', 0), OSK_C(39, ':', 0), OSK_C(39, ';', 0), OSK_C(10, '(', 0), OSK_C(11, ')', 0), OSK_C(5, '$', 0), OSK_C(8, '&', 0),
     OSK_C(3, '@', 0), OSK_C(40, '"', 0)},
    {OSK_P(3, OSK_PAGE_SYMBOLS, "#+="), OSK_C(52, '.', 0), OSK_C(51, ',', 0), OSK_C(53, '?', 0), OSK_C(2, '!', 0), OSK_C(40, '\'', 0),
     OSK_W(OSK_BACK, 3, OSK_CODE_BACKSPACE, "Back")},
    {OSK_P(3, OSK_PAGE_LETTERS, "ABC"), OSK_W(OSK_SPACE, 5, OSK_CODE_SPACE, "Space"), OSK_W(OSK_ENTER, 3, OSK_CODE_ENTER, "Enter")},
};

static const struct osk_key osk_symbols[OSK_ROWS][OSK_COLS] = {
    {OSK_C(26, '[', 0), OSK_C(27, ']', 0), OSK_C(26, '{', 0), OSK_C(27, '}', 0), OSK_C(4, '#', 0), OSK_C(6, '%', 0), OSK_C(7, '^', 0), OSK_C(9, '*', 0),
     OSK_C(13, '+', 0), OSK_C(13, '=', 0)},
    {OSK_S(OSK_NONE, 1), OSK_C(12, '_', 0), OSK_C(43, '\\', 0), OSK_C(43, '|', 0), OSK_C(41, '~', 0), OSK_C(51, '<', 0), OSK_C(52, '>', 0),
     OSK_C(41, '`', 0), OSK_C(40, '\'', 0), OSK_S(OSK_NONE, 1)},
    {OSK_P(3, OSK_PAGE_NUMBERS, "123"), OSK_W(OSK_TAB, 2, OSK_CODE_TAB, "Tab"), OSK_W(OSK_ARROW, 2, OSK_CODE_UP, "Up"),
     OSK_W(OSK_ARROW, 2, OSK_CODE_DOWN, "Down"), OSK_W(OSK_BACK, 3, OSK_CODE_BACKSPACE, "Back")},
    {OSK_P(3, OSK_PAGE_LETTERS, "ABC"), OSK_W(OSK_ARROW, 2, OSK_CODE_LEFT, "Left"), OSK_W(OSK_SPACE, 5, OSK_CODE_SPACE, "Space"),
     OSK_W(OSK_ARROW, 2, OSK_CODE_RIGHT, "Right"), OSK_W(OSK_ENTER, 3, OSK_CODE_ENTER, "Enter")},
};

// The symbols page of an email or a url field: the same, with @ for the first key of its second row and .com for the last.
static struct osk_key osk_symbols_mail[OSK_ROWS][OSK_COLS];
static const struct osk_key (*osk_page_keys[OSK_PAGES])[OSK_COLS] = {osk_letter_keys, osk_numbers, osk_symbols};

// The letters of a layout into the letters page: its three letter rows, the rows' spacers (a row of nine letters is centred, ten fill
// it) and Shift and Back at the ends of the last, and the bottom row as it is. A layout that is not listed is QWERTY.
static void osk_letters_build(unsigned int name)
{
        const struct osk_layout address_to layout = &osk_layouts[0];

        for (unsigned int at = 0; at < sizeof(osk_layouts) / sizeof(osk_layouts[0]); at++)
                if (osk_layouts[at].name == name)
                        layout = &osk_layouts[at];
        for (int row = 0; row < 3; row++)
        {
                const struct osk_pair address_to letters = layout->rows[row];
                int count = 0, at = 0;

                // A row of letters is at most OSK_COLS keys; the last row has Shift and Back as well, so at most OSK_COLS - 2 letters.
                while (letters[count].code)
                        count++;
                for (int k = 0; k < OSK_COLS; k++)
                        osk_letter_keys[row][k] = (struct osk_key){OSK_NONE, 0, 0, 0, 0, null};
                if (row == 1 && count == 9)
                        osk_letter_keys[row][at++] = (struct osk_key)OSK_S(OSK_NONE, 1);
                if (row == 2)
                        osk_letter_keys[row][at++] = (struct osk_key)OSK_W(OSK_SHIFT, 3, 42, "Shift");
                for (int k = 0; k < count; k++, at++)
                        osk_letter_keys[row][at] = (struct osk_key)OSK_L(letters[k].code, letters[k].ch);
                if (row == 1 && count == 9)
                        osk_letter_keys[row][at++] = (struct osk_key)OSK_S(OSK_NONE, 1);
                if (row == 2)
                        osk_letter_keys[row][at++] = (struct osk_key)OSK_W(OSK_BACK, 3, OSK_CODE_BACKSPACE, "Back");
        }
        for (int k = 0; k < OSK_COLS; k++)
                osk_letter_keys[3][k] = osk_bottom[k];
}

// The keyboard's state. keys are the kit's controls, one a key of the page shown (the spacers and the empty ones are none), and after
// them the side column's X and pin; the view lays the page out (osk_layout), and box is the rectangle it gave each key, side_box each
// row's cell of the side column.
static struct
{
        struct window_row own;
        struct ui ui;
        struct ui_control keys[OSK_CONTROLS];
        struct ui_view view;
        struct ui_rect box[OSK_KEYS];
        struct ui_rect side_box[OSK_ROWS];  // the X's, the pin's, and two that stay empty
        b32 kept;                           // -k: the desktop's start, away until a field needs it
        b32 pinned;                         // the pin as it is drawn
        unsigned int pin_seen;              // the table's osk_pin as it was last taken (~0 before the first)
        int side_held;                      // the side control a press is on (its index in keys), or -1
        char words[OSK_KEYS][5];            // the character a key makes, drawn (UTF-8, a NUL): upper case under Shift
        int width, height, shown;
        int screen_width, screen_height;    // the output the keyboard is sized for (osk_metrics); another one sizes it again (osk_tick)
        int room[4];                        // and in mobile mode the room of it the keyboard is docked in (windows_output_room)
        int scale_seen;                     // the scale osk_metrics last sized for
        b32 sized;                          // resized by hand: kept across theme/focus changes until the output or scale changes
        b32 phone;                          // mobile mode (the output has a room, windows_roomed): edge to edge, and no side column
        int left, top;                      // where the keyboard is placed, in the screen's pixels
        b32 dirty, focused;
        unsigned int ground;
        int page;
        unsigned int layout;                // the keyboard layout the letters are built for (the table's osk_layout; ~0 before the first)
        unsigned int purpose;               // the content purpose the page was picked by (the table's osk_purpose; ~0 before the first)
        unsigned int shift;                 // 0 off, 1 the next letter, 2 held (caps)
        b64 shift_at;                       // the last tap of Shift
        int held;                           // the key the press is on (its index), or -1
        unsigned short held_code;           // what its release sends
        int repeat;                         // the key that repeats, or -1
        b64 next;                           // when the held key next repeats
        int long_key;                       // the letter a press is on, until it is a long press (its index), or -1
        b64 long_at;                        // when that press becomes a long one (the kit's hold)
        unsigned int long_capital;          // the press typed a capital (Shift was on): its accents are capitals too
        int alt_key;                        // the letter whose accents are shown (its index), or -1
        int alt_count;                      // the accents shown, in alts (the row above the key, or over it on the top row)
        unsigned int alt_chars[OSK_ALT_MOST];
        struct ui_control alts[OSK_ALT_MOST];
        char alt_words[OSK_ALT_MOST][5];    // the accent each control says (UTF-8, a NUL)
        const char *trace;                  // -t FILE
        char trace_text[OSK_TRACE_MOST];
} osk;

static struct ui_app osk_app;

// The code and the character a key sends now: the shift state makes a letter a capital and a symbol its Shift form.
static unsigned int osk_character(const struct osk_key address_to key)
{
        unsigned int ch = key->ch;

        if (osk.shift && ch >= 'a' && ch <= 'z')
                return ch - 'a' + 'A';
        if (osk.shift && key->alt)
                return key->alt;
        return ch;
}

static unsigned int osk_modifiers(void)
{
        return osk.shift ? WINDOW_KEY_SHIFT : 0;
}

// A key's label: the character as UTF-8 (a letter of Arabic, Hebrew or Persian is more than one byte), with a NUL after it.
static void osk_word_put(char address_to into, unsigned int ch)
{
        p8 bytes[4];
        positive size = memory_utf8_encode(bytes, sizeof(bytes), ch);

        for (positive b = 0; b < size && b < 4; b++)
                into[b] = (char)bytes[b];
        into[size < 4 ? size : 4] = 0;
}

// A control's box, logical, from the view's rectangle (device pixels, in from the keyboard's edge by edge, in a view width wide). The keys
// are the physical keys' and are not read from the right, so what the view mirrors there is turned back, and the side column with them.
static void osk_place(struct ui_control address_to c, struct ui_rect box, int edge, int width)
{
        int scale = osk.ui.scale;

        c->x = (edge + ui_mirror(box.x, box.w, 0, width)) * 100 / scale, c->y = (edge + box.y) * 100 / scale;
        c->w = box.w * 100 / scale, c->h = box.h * 100 / scale;
}

// The keys of the page shown, laid out in the window's pixels by the view: the four rows are a column and each key a box weighted by its
// span of the row's halves (a spacer is one too, and is drawn nowhere), so the rows fill the window and the view does the arithmetic. Each
// row ends in its cell of the side column, OSK_SIDE wide whatever the row's keys are: the X on the top row, the pin under it, and the
// cells of the other two empty. The view is the window less half a gap all round (OSK_EDGE).
static void osk_layout(void)
{
        struct ui address_to ui = &osk.ui;
        int edge = ui_px(ui, OSK_EDGE), width = osk.width - 2 * edge;

        ui_view_begin(&osk.view, ui, width, -(osk.height - 2 * edge));
        ui_col(.class = "keyrow")
                for (int row = 0; row < OSK_ROWS; row++)
                        ui_row(.class = "keyrow")
                        {
                                for (int k = 0; k < OSK_COLS && osk_page_keys[osk.page][row][k].span; k++)
                                        ui_host(&osk.box[row * OSK_COLS + k], .grow = osk_page_keys[osk.page][row][k].span);
                                if (!osk.phone)
                                        ui_host(&osk.side_box[row], .w = OSK_SIDE);
                        }
        ui_view_end(&osk.view);
        for (int index = 0; index < OSK_KEYS; index++)
        {
                const struct osk_key address_to key = &osk_page_keys[osk.page][index / OSK_COLS][index % OSK_COLS];
                struct ui_control address_to c = &osk.keys[index];

                c->kind = key->kind == OSK_NONE ? 0 : UI_BUTTON;
                c->variant = key->kind == OSK_SHIFT && osk.shift ? UI_BUTTON_PRIMARY : UI_BUTTON_KEY;
                c->disabled = 0;
                osk_place(c, osk.box[index], edge, width);
                if (key->kind == OSK_CHAR)
                        osk_word_put(osk.words[index], osk_character(key));
                // Backspace draws a vector icon (osk_draw) instead of a text label; trace still writes key->word ("Back").
                c->label = key->kind == OSK_CHAR ? osk.words[index] : key->kind == OSK_BACK ? "" : key->word;
        }
        // The X and the pin, on every page and over nothing: symbols (osk_draw), the pin filled while it holds. A phone has neither: the
        // keys take the whole width, and a tap anywhere off the keyboard puts it away (manage.c compositor_osk_dismiss).
        for (int side = 0; side < OSK_SIDES; side++)
        {
                struct ui_control address_to c = &osk.keys[OSK_KEYS + side];

                c->kind = osk.phone ? 0 : UI_BUTTON;
                c->variant = side == OSK_SIDE_PIN && osk.pinned ? UI_BUTTON_PRIMARY : UI_BUTTON_KEY;
                c->disabled = 0;
                osk_place(c, osk.side_box[side], edge, width);
                c->label = "";
        }
}

static void osk_relayout(void)
{
        osk_layout();
        osk.dirty = true;
}

// A symbol on a key, in its middle and moved with its press, in its ink: the kit's (which), or the keyboard's own parts (count of them).
static void osk_symbol(struct ui address_to ui, struct ui_control address_to c, int which, const struct ui_icon_part address_to parts, int count)
{
        b64 sx, sy;
        b32 tx, ty;
        int side = ui_px(ui, 24), cx, cy;

        if (side > ui_dev(ui, c->h) * 2 / 3)
                side = ui_dev(ui, c->h) * 2 / 3;
        ui_kit_press_transform(ui, c, 1, &sx, &sy, &tx, &ty);
        cx = (ui_q8(ui, c->x) + ui_q8(ui, c->w) / 2 + tx) / 256;
        cy = (ui_q8(ui, c->y) + ui_q8(ui, c->h) / 2 + ty) / 256;
        if (parts)
                ui_icon_draw_parts_styled(ui, parts, count, cx - side / 2, cy - side / 2, side, ui_kit_colour(&c->ink), false);
        else
                ui_icon(ui, which, cx - side / 2, cy - side / 2, side, 0, ui_kit_colour(&c->ink));
}

static void osk_draw(unsigned int address_to pixels)
{
        struct ui address_to ui = &osk.ui;

        ui_begin(ui, pixels, osk.own.table->stride, osk.width, osk.height);
        for (int k = 0; k < OSK_CONTROLS; k++)
                if (osk.keys[k].kind)
                {
                        struct ui_control address_to c = &osk.keys[k];

                        ui_control_draw(ui, c);
                        // Backspace, the X and the pin are symbols, not words.
                        if (k == OSK_KEYS + OSK_SIDE_CLOSE)
                                osk_symbol(ui, c, UI_ICON_REMOVE, null, 0);
                        else if (k == OSK_KEYS + OSK_SIDE_PIN)
                                osk_symbol(ui, c, 0, osk_pin_parts, (int)(sizeof(osk_pin_parts) / sizeof(osk_pin_parts[0])));
                        else if (k < OSK_KEYS && osk_page_keys[osk.page][k / OSK_COLS][k % OSK_COLS].kind == OSK_BACK)
                                osk_symbol(ui, c, UI_ICON_BACKSPACE, null, 0);
                }
        // The accents of a long press are drawn over the keys, after them.
        if (osk.alt_key >= 0)
                for (int at = 0; at < osk.alt_count; at++)
                        ui_control_draw(ui, &osk.alts[at]);
}

// A capital or a symbol that is a shifted key on the US keyboard: its key is sent with Shift. The kit's windows take the character as it is
// and ignore this. A client of Wayland makes its character from the key and the modifiers, so the compositor looks the character up in
// the layout in use and sends the key and the Shift or AltGr that types it there (compositor_wl_osk_key, wayland_host.c); the flag is
// what it falls back on for a character the layout has no key for and the client's text field cannot be given.
static b32 osk_shifted(unsigned int ch)
{
        static const char shifted[] = "!@#$%^&*()_+{}|:\"~<>?";

        if (ch >= 'A' && ch <= 'Z')
                return true;
        for (int at = 0; shifted[at]; at++)
                if ((unsigned int)(unsigned char)shifted[at] == ch)
                        return true;
        return false;
}

// A key sent: a press (with the Shift the keyboard holds, or the one its character takes) or a release, to the window with the keys.
static void osk_send(unsigned int code, unsigned int ch, b32 down)
{
        unsigned int mods = osk_modifiers();

        if (down && osk_shifted(ch))
                mods |= WINDOW_KEY_SHIFT;
        windows_keyboard_send(&osk.own, (int)code, (int)ch, (down ? WINDOW_KEY_DOWN : 0) | mods);
}

// The evdev code of a letter or a dot on the page of letters (the layout's, so the word follows the layout), or 0 for none.
static unsigned int osk_code_of(unsigned int ch)
{
        for (int row = 0; row < OSK_ROWS; row++)
                for (int k = 0; k < OSK_COLS; k++)
                        if (osk_letter_keys[row][k].kind == OSK_CHAR && osk_letter_keys[row][k].ch == ch)
                                return osk_letter_keys[row][k].code;
        return 0;
}

// The Shift latch: one tap for the next letter, a second tap soon after for every letter, a third tap, or a tap after one, off.
static void osk_shift_tap(void)
{
        b64 now = ui_kit.now;

        if (osk.shift == 2)
                osk.shift = 0;
        else if (osk.shift == 1 && now - osk.shift_at < OSK_SHIFT_NS)
                osk.shift = 2;
        else
                osk.shift = osk.shift ? 0 : 1;
        osk.shift_at = now;
}

// The accents of a letter (its row of osk_accents), or null for a letter that has none.
static const unsigned int *osk_accents_of(unsigned int letter)
{
        for (unsigned int at = 0; at < sizeof(osk_accents) / sizeof(osk_accents[0]); at++)
                if (osk_accents[at][0] == letter)
                        return osk_accents[at];
        return null;
}

// A press on a key: what it does, and the repeat it starts when it repeats.
static void osk_press(int index)
{
        const struct osk_key address_to key = &osk_page_keys[osk.page][index / OSK_COLS][index % OSK_COLS];

        osk.held = index;
        osk.repeat = -1;
        osk.long_key = -1;
        switch (key->kind)
        {
        case OSK_CHAR:
                osk.held_code = key->code;
                osk_send(key->code, osk_character(key), true);
                // A letter with accents: held for the kit's hold, its accents are shown (osk_tick). The capital the press typed decides
                // their case, so it is read before the Shift latch lets go.
                if (osk_accents_of(key->ch))
                {
                        osk.long_key = index;
                        osk.long_at = ui_kit.now + ui_hold_ns;
                        osk.long_capital = osk_character(key) != key->ch;
                }
                if (osk.shift == 1)
                {
                        osk.shift = 0;
                        osk_relayout();
                }
                break;
        case OSK_SHIFT:
                osk.held = -1;
                osk_shift_tap();
                osk_relayout();
                break;
        case OSK_PAGE:
                osk.held = -1;
                osk.shift = 0;
                osk.page = (int)key->alt;
                osk_relayout();
                break;
        case OSK_WORD:
                // Each character is a press and a release of its key, with no Shift (the latch is not the word's).
                osk.held = -1;
                for (int at = 0; key->word[at]; at++)
                {
                        unsigned int ch = (unsigned char)key->word[at], code = osk_code_of(ch);

                        if (!code)
                                continue;
                        windows_keyboard_send(&osk.own, (int)code, (int)ch, WINDOW_KEY_DOWN);
                        windows_keyboard_send(&osk.own, (int)code, (int)ch, 0);
                }
                break;
        case OSK_BACK:
        case OSK_ARROW:
                osk.held_code = key->code;
                osk_send(key->code, 0, true);
                osk.repeat = index;
                osk.next = ui_kit.now + OSK_HOLD_NS;
                break;
        default:
                osk.held_code = key->code;
                osk_send(key->code, key->kind == OSK_SPACE ? ' ' : 0, true);
                break;
        }
}

// The release of the key the press was on: its key goes up, its repeat ends, and a long press is over (its accents are shut by the
// caller, which has read the one lifted on first).
static void osk_release(void)
{
        if (osk.held >= 0)
                osk_send(osk.held_code, 0, false);
        osk.held = -1;
        osk.repeat = -1;
        osk.long_key = -1;
}

// The accents of a long press are shut: the row is not drawn, and nothing is hit under it.
static void osk_alts_close(void)
{
        if (osk.alt_key < 0)
                return;
        osk.alt_key = -1;
        osk.alt_count = 0;
        osk.dirty = true;
}

// A letter's accent picked on the row: the letter the press typed is taken back with a Backspace, and the accent is sent on the
// letter's own key (the same key, so the evdev code is the letter's and the character is the accent's).
static void osk_accent(int letter, unsigned int ch)
{
        const struct osk_key address_to key = &osk_page_keys[osk.page][letter / OSK_COLS][letter % OSK_COLS];

        osk_send(OSK_CODE_BACKSPACE, 0, true);
        osk_send(OSK_CODE_BACKSPACE, 0, false);
        osk_send(key->code, ch, true);
        osk_send(key->code, 0, false);
}

// The accent under a point of the row, or -1.
static int osk_alt_hit(int x, int y)
{
        for (int at = 0; at < osk.alt_count; at++)
                if (ui_control_hit(&osk.ui, &osk.alts[at], x, y) >= 0)
                        return at;
        return -1;
}

// Trace helpers shared by osk_alts_trace and osk_trace: formats "<prefix vals...> x y w h label\n" and writes to path.
static int osk_trace_line(char address_to into, int room, const int address_to prefix, int nprefix, const struct ui_control address_to c, const char address_to name)
{
        int values[7], count = nprefix + 4, length = 0;
        const char address_to label = name && name[0] ? name : c->label;

        if (room < OSK_TRACE_LINE)
                return 0;
        for (int v = 0; v < nprefix; v++)
                values[v] = prefix[v];
        values[nprefix] = osk.left + ui_dev(&osk.ui, c->x);
        values[nprefix + 1] = osk.top + ui_dev(&osk.ui, c->y);
        values[nprefix + 2] = ui_dev(&osk.ui, c->w);
        values[nprefix + 3] = ui_dev(&osk.ui, c->h);
        for (int v = 0; v < count; v++)
        {
                int n = values[v];

                positive mag = n < 0 ? (positive)(-(b64)n) : (positive)n;
                if (n < 0)
                        into[length++] = '-';
                length += (int)positive_into_string((string_address)(into + length), mag);
                into[length++] = ' ';
        }
        // A key's word is a few bytes ("Space", ".com"): 24 keeps the worst line (3 small numbers, 4 ten-digit ones, the word) inside OSK_TRACE_LINE.
        for (int w = 0; label[w] && w < 24; w++)
                into[length++] = label[w];
        into[length++] = '\n';
        return length;
}

static void osk_trace_save(const char address_to path, const char address_to text, int length)
{
        bipolar handle = system_open_at_mode(AT_FDCWD, (string_address)path, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);

        if (handle >= 0)
        {
                system_write_once(handle, text, (positive)length);
                system_close(handle);
        }
}

// The trace's accents: "index x y w h word" a line each, in the file the trace's name with .alt on it, written when the row opens (the
// e2e lane picks an accent by it).
static void osk_alts_trace(void)
{
        char path[OSK_ALT_PATH_MOST], text[OSK_ALT_MOST * OSK_TRACE_LINE];
        int length = 0;

        if (!osk.trace)
                return;
        string_copy_bounded((string_address)path, (string_address)osk.trace, sizeof(path) - 4);
        string_append_bounded((string_address)path, (string_address) ".alt", sizeof(path));
        for (int k = 0; k < osk.alt_count; k++)
                length += osk_trace_line(text + length, (int)sizeof(text) - length, &k, 1, &osk.alts[k], null);
        osk_trace_save(path, text, length);
}

// The accents of the letter held (its index): the row is laid out above the key, or over it on the top row, centred on it, kept on the
// keys (the X beside them is never covered), and its accents are the letter's (capitals when the press typed one). A letter with none, or
// a press no longer held, is no row.
static void osk_alts_open(void)
{
        int letter = osk.long_key, count = 0, gap = OSK_GAP, row = letter / OSK_COLS;
        const struct osk_key address_to key;
        const unsigned int address_to accents;
        struct ui_control address_to k;
        int width, x0, y, total, most, at;

        osk.long_key = -1;
        if (letter < 0 || osk.held != letter)
                return;
        key = &osk_page_keys[osk.page][row][letter % OSK_COLS];
        accents = osk_accents_of(key->ch);
        if (!accents)
                return;
        for (unsigned int n = 1; n < sizeof(osk_accents[0]) / sizeof(osk_accents[0][0]) && accents[n] && count < OSK_ALT_MOST; n++)
                osk.alt_chars[count++] = osk.long_capital ? (unsigned int)unicode_case(accents[n], UNICODE_CASE_UPPER) : accents[n];
        k = &osk.keys[letter];
        width = k->w, total = count * width + (count - 1) * gap;
        most = osk.phone ? osk.width * 100 / osk.ui.scale - OSK_EDGE : osk.keys[OSK_KEYS + OSK_SIDE_CLOSE].x - gap;
        x0 = k->x + k->w / 2 - total / 2;
        if (x0 < OSK_EDGE)
                x0 = OSK_EDGE;
        if (x0 + total > most)
                x0 = most - total;
        y = row > 0 ? k->y - k->h - gap : k->y;
        for (at = 0; at < count; at++)
        {
                struct ui_control address_to c = &osk.alts[at];

                memory_zero(c, sizeof(*c));
                c->kind = UI_BUTTON;
                c->variant = UI_BUTTON_KEY;
                c->x = x0 + at * (width + gap), c->y = y, c->w = width, c->h = k->h;
                osk_word_put(osk.alt_words[at], osk.alt_chars[at]);
                c->label = osk.alt_words[at];
        }
        osk.alt_key = letter;
        osk.alt_count = count;
        osk.dirty = true;
        osk_alts_trace();
}

static void osk_repeat_key(void)
{
        const struct osk_key address_to key;

        if (osk.repeat < 0)
                return;
        key = &osk_page_keys[osk.page][osk.repeat / OSK_COLS][osk.repeat % OSK_COLS];
        osk_send(key->code, 0, true);
        osk.next = ui_kit.now + OSK_REPEAT_NS;
}

// The key or the side control under a point of the window, or -1.
static int osk_hit(int x, int y)
{
        for (int k = 0; k < OSK_CONTROLS; k++)
                if (osk.keys[k].kind && ui_control_hit(&osk.ui, &osk.keys[k], x, y) >= 0)
                        return k;
        return -1;
}

// The X: the keyboard put away as the tray's cell and the chord put it away (manage.c compositor_osk_away), pinned or not: a close of its
// own row, which the compositor takes for that, and a knock so it reads it now. If this process is not the compositor's recorded keyboard
// (osk_pid), return false so the window closes and exits instead of being stuck open.
static b32 osk_close(void)
{
        unsigned int mine = (unsigned int)system_call(syscall(getpid));

        osk_alts_close();
        if (__atomic_load_n(&osk.own.table->osk_pid, __ATOMIC_ACQUIRE) != mine)
                return false;
        ui_app_put_away(&osk_app);
        windows_knock(&osk.own);
        return true;
}

// The pin turned over: the setting written (keyboard onscreen pin), which the compositor reads and says back in the table's osk_pin
// (osk_pin_take). It is drawn turned at once; a write that fails leaves it as it was.
static void osk_pin_flip(void)
{
        b32 pin = !osk.pinned;

        if (compositor_row_write(SETTING_ONSCREEN_PIN_PATH, pin ? "on" : "off"))
                osk.pinned = pin;
        osk_relayout();
}

static b32 osk_event(const struct window_event address_to event)
{
        struct ui address_to ui = &osk.ui;

        // The keyboard has no keys of its own: a key the window gets is the kit's to ignore (the window never has them).
        if (event->type == WINDOW_EVENT_MOTION)
        {
                struct ui_control address_to ctls = osk.alt_key >= 0 ? osk.alts : osk.keys;
                int count = osk.alt_key >= 0 ? osk.alt_count : OSK_CONTROLS;
                unsigned char was_hover[OSK_CONTROLS], was_down[OSK_CONTROLS];
                b32 changed = false;

                if (count > OSK_CONTROLS)
                        count = OSK_CONTROLS;
                for (int k = 0; k < count; k++)
                        was_hover[k] = (unsigned char)ctls[k].hover, was_down[k] = (unsigned char)ctls[k].down;
                ui_kit_pointer(ui, ctls, count, WINDOW_EVENT_MOTION, event->a, event->b, false, event->flags);
                for (int k = 0; k < count; k++)
                        if ((unsigned char)ctls[k].hover != was_hover[k] || (unsigned char)ctls[k].down != was_down[k])
                                changed = true;
                if (changed)
                        osk.dirty = true;
        }
        else if (event->type == WINDOW_EVENT_BUTTON && event->a == UI_POINTER_LEFT)
        {
                b32 down = (event->flags & WINDOW_KEY_DOWN) != 0;

                ui_kit_pointer(ui, osk.keys, OSK_CONTROLS, WINDOW_EVENT_BUTTON, ui_kit.pointer_x, ui_kit.pointer_y, down, event->flags);
                if (down)
                {
                        int index = osk_hit(ui_kit.pointer_x, ui_kit.pointer_y);

                        if (index >= 0)
                        {
                                // A press while another key is still down (a second finger, a press whose release went nowhere) lets that
                                // key up first: osk_press would forget it, and the program would keep it down.
                                osk_release();
                                // The X and the pin act where the press is lifted, on them (a press slid off does nothing); a key as it goes down.
                                osk.side_held = index >= OSK_KEYS ? index : -1;
                                if (index < OSK_KEYS)
                                        osk_press(index);
                        }
                }
                else
                {
                        // Lifted on an accent of the row: it is typed (osk_accent). Lifted anywhere else, nothing is sent but the key's up.
                        b32 cancelled = (event->flags & WINDOW_KEY_CANCEL) != 0;
                        int letter = osk.alt_key, at = letter >= 0 ? osk_alt_hit(ui_kit.pointer_x, ui_kit.pointer_y) : -1, side = osk.side_held;
                        unsigned int ch = at >= 0 ? osk.alt_chars[at] : 0;

                        osk.side_held = -1;
                        osk_release();
                        osk_alts_close();
                        if (!cancelled && ch)
                                osk_accent(letter, ch);
                        if (!cancelled && side >= 0 && osk_hit(ui_kit.pointer_x, ui_kit.pointer_y) == side)
                        {
                                if (side == OSK_KEYS + OSK_SIDE_CLOSE)
                                {
                                        if (!osk_close())
                                                return false;
                                }
                                else
                                        osk_pin_flip();
                        }
                }
                osk.dirty = true;
        }
        return true;
}

static b32 osk_layout_take(void);
static b32 osk_purpose_take(void);
static b32 osk_pin_take(void);
static b32 osk_screen_changed(void);
static void osk_metrics(void);

// The held key repeats while the keyboard is held down: a key's repeat is due at its time and the loop waits for it.
static long osk_tick(long timeout, long address_to other)
{
        b64 now = ui_kit.now;
        b32 layout, purpose;

        (void)other;
        // The layout or the focus's content purpose changed (the compositor woke the keyboard for it): the letters are built again,
        // the page is picked again, and the picture is due.
        layout = osk_layout_take();
        purpose = osk_purpose_take();
        if (layout || purpose)
        {
                osk.long_key = -1;
                osk_alts_close();
                osk_relayout();
                return 0;
        }
        // The pin turned (here, in Settings or by the verb; the compositor woke the keyboard for it): it is drawn as it is now.
        if (osk_pin_take())
        {
                osk_relayout();
                return 0;
        }
        // The output changed (a turn, a screen plugged in or out): the keyboard is sized for it, and placed, again.
        if (osk_screen_changed())
        {
                osk.sized = false;
                osk_metrics();
                return 0;
        }
        // A letter held for the kit's hold is a long press: its accents are shown (the picture is due). Until then the loop waits for it.
        if (osk.long_key >= 0)
        {
                if (now >= osk.long_at)
                        osk_alts_open();
                else
                        timeout = ui_deadline_wait(timeout, now, osk.long_at);
        }
        if (osk.repeat >= 0)
        {
                if (now >= osk.next)
                        osk_repeat_key();
                timeout = ui_deadline_wait(timeout, now, osk.next);
        }
        return timeout;
}

// The kit moved a control (a ripple, a hover): the picture is due.
static void osk_moving(int top, int bottom, b32 all)
{
        (void)top, (void)bottom, (void)all;
        osk.dirty = true;
}

static void osk_dock(b32 moved);

// The keyboard's height in device pixels on an output this high: four rows of the kit's touch target (OSK_HEIGHT), a thin strip on any
// output, landscape or portrait, and never more than half of one too short for it.
static int osk_height_of(const struct ui address_to ui, int screen_height)
{
        int height = ui_px(ui, OSK_HEIGHT), most = screen_height / 2;

        return height > most ? most : height;
}

// Its width on an output this wide: all of it, a strip from edge to edge, up to OSK_WIDTH_MOST (where it is centred, osk_dock); on a
// phone all of the room whatever its width, from one side of the safe area to the other.
static int osk_width_of(const struct ui address_to ui, int screen_width)
{
        int cap = ui_px(ui, OSK_WIDTH_MOST);

        return screen_width > cap && !osk.phone ? cap : screen_width;
}

// The output the keyboard is on has another size than the one it was sized for (osk_metrics), or another room in mobile mode.
static b32 osk_screen_changed(void)
{
        int x, y, width, height, room[4];

        windows_output(osk.own.table, 0, &x, &y, &width, &height);
        windows_output_room(osk.own.table, 0, &room[0], &room[1], &room[2], &room[3]);
        return width != osk.screen_width || height != osk.screen_height || memory_compare(room, osk.room, sizeof(room));
}

// The keyboard's size and place for the scale it is drawn at and the output it is on: its pixels (across the output, osk_width_of), its
// strip's height (osk_height_of), the scratch rows its text is written through (ui_scratch_fit), its keys laid out again, and its place
// asked of the compositor (osk_dock), which moves it when it is up.
static void osk_metrics(void)
{
        b32 up = osk.shown >= 0;
        int x, y;

        windows_output(osk.own.table, 0, &x, &y, &osk.screen_width, &osk.screen_height);
        windows_output_room(osk.own.table, 0, &osk.room[0], &osk.room[1], &osk.room[2], &osk.room[3]);
        osk.phone = windows_roomed(osk.own.table, 0) != 0;
        osk.scale_seen = osk.ui.scale;
        osk.width = osk_width_of(&osk.ui, osk.room[2]);
        osk.height = osk_height_of(&osk.ui, osk.screen_height);
        ui_scratch_fit(&osk.ui, (unsigned int)osk.width);
        osk_alts_close();
        osk_layout();
        osk_dock(up);
        osk.dirty = true;
}

// The keyboard layout the compositor keeps (the table's osk_layout): the letters are built for it when it is not the one they are.
// True when they changed; the caller lays the keys out again.
static b32 osk_layout_take(void)
{
        unsigned int name = __atomic_load_n(&osk.own.table->osk_layout, __ATOMIC_ACQUIRE);

        if (name == osk.layout)
                return false;
        osk.layout = name;
        osk_letters_build(name);
        return true;
}

// The symbols page the keyboard shows: the one of an email or a url field (mail, with @ and .com), or the plain one.
static void osk_symbols_use(b32 mail)
{
        if (mail)
        {
                for (int row = 0; row < OSK_ROWS; row++)
                        for (int k = 0; k < OSK_COLS; k++)
                                osk_symbols_mail[row][k] = osk_symbols[row][k];
                osk_symbols_mail[1][0] = (struct osk_key)OSK_C(3, '@', 0);
                osk_symbols_mail[1][9] = (struct osk_key)OSK_W(OSK_WORD, 3, 0, ".com"); // the last key of the row (its ten keys are 0 to 9)
                osk_page_keys[OSK_PAGE_SYMBOLS] = osk_symbols_mail;
        }
        else
                osk_page_keys[OSK_PAGE_SYMBOLS] = osk_symbols;
}

// The focus's content purpose (the table's osk_purpose), which picks the page: a number or digits open the numbers page, an email or a
// url the symbols page (with @ and .com), and every other purpose (a password included: the keyboard keeps nothing of what is typed, and
// it has no suggestions) the letters. True when it changed; the caller lays the keys out again.
static b32 osk_purpose_take(void)
{
        unsigned int purpose = __atomic_load_n(&osk.own.table->osk_purpose, __ATOMIC_ACQUIRE);
        b32 mail = purpose == OSK_PURPOSE_EMAIL || purpose == OSK_PURPOSE_URL;

        if (purpose == osk.purpose)
                return false;
        osk.purpose = purpose;
        osk_symbols_use(mail);
        osk.page = purpose == OSK_PURPOSE_DIGITS || purpose == OSK_PURPOSE_NUMBER || purpose == OSK_PURPOSE_PHONE ? OSK_PAGE_NUMBERS
                   : mail                                                          ? OSK_PAGE_SYMBOLS
                                                                                   : OSK_PAGE_LETTERS;
        osk_release();
        osk.shift = 0;
        osk.held = -1;
        osk.repeat = -1;
        osk.long_key = -1;
        osk.alt_key = -1;
        return true;
}

// The pin as the compositor says it (the table's osk_pin, the setting keyboard onscreen pin), taken when it changed: a pin turned in
// Settings or by the verb shows here too, and one turned here (osk_pin_flip) is not turned back before the compositor has read it. True
// when it changed; the caller lays the keys out again.
static b32 osk_pin_take(void)
{
        unsigned int pin = __atomic_load_n(&osk.own.table->osk_pin, __ATOMIC_ACQUIRE);

        if (pin == osk.pin_seen)
                return false;
        osk.pin_seen = pin;
        osk.pinned = pin != 0;
        return true;
}

// The keyboard's place: centred across the primary screen, its bottom above the panel (the panel is its own strip); in mobile mode
// centred across the screen's room and at its foot, clear of the status bar and the cutouts (windows_output_room).
// It is asked with the picture it is for (the first one takes it); a keyboard that is up is moved by a count of the placement (moved).
static void osk_dock(b32 moved)
{
        struct windows address_to table = osk.own.table;
        unsigned int row = osk.own.row;
        struct window_place place;
        int x, y, screen_width, screen_height, room[4];

        windows_output(table, 0, &x, &y, &screen_width, &screen_height);
        windows_output_room(table, 0, &room[0], &room[1], &room[2], &room[3]);
        memory_zero(&place, sizeof(place));
        place.how = WINDOW_PLACE_AT | WINDOW_PLACE_SIZE;
        place.x = room[0] - x + (room[2] - osk.width) / 2;
        place.y = room[1] - y + room[3] - osk.height - (windows_roomed(table, 0) ? 0 : ui_px(&osk.ui, COMPOSITOR_PANEL));
        place.width = (unsigned int)osk.width;
        place.height = (unsigned int)osk.height;
        windows_place_set(table, row, &place);
        osk.left = x + place.x, osk.top = y + place.y;
        if (moved)
                __atomic_add_fetch(&table->moved[row], 1u, __ATOMIC_RELEASE);
}

// The layout matching a UI language code (he -> il, fa -> ir; others match osk_layouts directly or fall back to QWERTY).
static unsigned int osk_layout_for_language(unsigned int code)
{
        if (code == OSK_LAYOUT('h', 'e'))
                return OSK_LAYOUT('i', 'l');
        if (code == OSK_LAYOUT('f', 'a'))
                return OSK_LAYOUT('i', 'r');
        return code;
}

static fn osk_changed(void)
{
        osk_layout_take();
        if (osk.ui.scale != osk.scale_seen)
        {
                osk.sized = false;
                osk_metrics();
        }
        else if (osk.sized)
                osk_relayout();
        else
                osk_metrics();
}

// The language changed in Settings: switch the keyboard letters to match the chosen language and relayout.
static fn osk_language(void)
{
        osk_letters_build(osk_layout_for_language(language.code));
        osk.long_key = -1;
        osk_alts_close();
        osk_relayout();
}

// The trace: one line a key of the page shown, "page row column x y w h word", the rectangle in the screen's pixels as the window
// stands when the keyboard opens.
static void osk_trace(void)
{
        int length = 0, shown = osk.page;

        if (!osk.trace)
                return;
        // Every page is laid out in turn for the trace, and the page shown is laid out again after it. The symbols page of an email or
        // a url field is written after them as page OSK_PAGES (the plain one has no @ and no .com).
        for (int variant = 0; variant < 2; variant++)
        {
                int first = variant ? OSK_PAGE_SYMBOLS : 0, last = variant ? OSK_PAGE_SYMBOLS + 1 : OSK_PAGES;

                osk_symbols_use(variant);
                for (int page = first; page < last; page++)
                {
                        int number = variant ? OSK_PAGES : page;

                        osk.page = page;
                        osk_layout();
                        for (int row = 0; row < OSK_ROWS; row++)
                                for (int k = 0; k < OSK_COLS; k++)
                                {
                                        const struct osk_key address_to key = &osk_page_keys[page][row][k];
                                        const struct ui_control address_to c = &osk.keys[row * OSK_COLS + k];
                                        int prefix[3] = {number, row, k};

                                        if (c->kind)
                                                length += osk_trace_line(osk.trace_text + length, OSK_TRACE_MOST - length, prefix, 3, c,
                                                                         key->kind == OSK_BACK ? key->word : null);
                                }
                }
        }
        osk_symbols_use(osk.purpose == OSK_PURPOSE_EMAIL || osk.purpose == OSK_PURPOSE_URL);
        osk.page = shown;
        osk_layout();
        // The side column after them, as page OSK_PAGE_SIDE: the X and the pin, in the column after the keys' (the same on every page).
        for (int side = 0; side < OSK_SIDES && !osk.phone; side++)
        {
                int prefix[3] = {OSK_PAGE_SIDE, side, OSK_COLS};

                length += osk_trace_line(osk.trace_text + length, OSK_TRACE_MOST - length, prefix, 3, &osk.keys[OSK_KEYS + side],
                                         side == OSK_SIDE_CLOSE ? "Close" : "Pin");
        }
        osk_trace_save(osk.trace, osk.trace_text, length);
}

static struct ui_app osk_app;

// Another keyboard: the row of the program osk whose window is a keyboard's and has shown a picture, or -1.
static int osk_other(void)
{
        struct windows address_to table = osk.own.table;

        for (unsigned int row = 0; row < windows_rows(table); row++)
        {
                unsigned int pid = __atomic_load_n(&table->pid[row], __ATOMIC_ACQUIRE);

                if (row != osk.own.row && pid && (__atomic_load_n(&table->glass[row], __ATOMIC_ACQUIRE) & WINDOW_KEYBOARD) &&
                    __atomic_load_n(&table->frame[row], __ATOMIC_ACQUIRE) && ui_is_program(pid, (string_address) "osk"))
                        return (int)row;
        }
        return -1;
}

// That keyboard asked up by a person: its row lifted, which the compositor takes for an ask of the keyboard's (manage.c compositor_take),
// and its door knocked so the compositor reads it now.
static void osk_ask_up(int row)
{
        char door_name[48];
        bipolar door;

        __atomic_add_fetch(&osk.own.table->lift[row], 1, __ATOMIC_RELEASE);
        windows_door_name(door_name, (unsigned int)row, 0);
        door = system_open_at(AT_FDCWD, (string_address)door_name, O_WRONLY | O_NONBLOCK | O_CLOEXEC);
        if (door >= 0)
        {
                system_write_once((b32)door, "", 1);
                system_close(door);
        }
}

static int osk_open(void)
{
        struct windows address_to table = osk.own.table;
        int other = osk_other();

        // The desktop's start (-k) is no person's ask: start minimized so the compositor keeps it away until a field needs it.
        if (osk.kept)
        {
                __atomic_store_n(&table->asked[osk.own.row], 0u, __ATOMIC_RELEASE);
                table->state[osk.own.row] = WINDOW_MINIMIZED;
        }
        // A keyboard is up already: a person's start (MOONWATER_ASKED, the launcher's Keyboard, a pin) asks that one up and this one
        // stops; the desktop's start again leaves it as it is. The keyboard on record is that one again (this start recorded its own pid,
        // ui_start and rover's runner).
        if (other >= 0)
        {
                unsigned int mine = (unsigned int)system_call(syscall(getpid));

                if (__atomic_load_n(&table->asked[osk.own.row], __ATOMIC_ACQUIRE))
                        osk_ask_up(other);
                __atomic_compare_exchange_n(&table->osk_pid, &mine, __atomic_load_n(&table->pid[other], __ATOMIC_ACQUIRE), false,
                                            __ATOMIC_RELEASE, __ATOMIC_RELAXED);
                return 0;
        }
        osk_layout_take();
        osk_purpose_take();
        osk_pin_take();
        osk_metrics();
        ui_app_frame(&osk_app); // the first picture before the trace, which says where the keys are as the keyboard opens
        osk_trace();
        return -1;
}

// Resized by hand or scale change: fit the keys to the new window size and redraw during and after resize.
static fn osk_size(unsigned int width, unsigned int height)
{
        struct windows address_to table = osk.own.table;
        unsigned int row = osk.own.row;
        int x, y, sw, sh, min_w, min_h, w, h;

        windows_output_room(table, 0, &x, &y, &sw, &sh);
        min_w = ui_px(&osk.ui, OSK_WIDTH_LEAST);
        min_h = ui_px(&osk.ui, OSK_HEIGHT_LEAST);
        if (min_w > sw)
                min_w = sw;
        if (min_h > sh)
                min_h = sh;
        w = (int)width;
        h = (int)height;
        if (w < min_w)
                w = min_w;
        if (w > sw)
                w = sw;
        if (h < min_h)
                h = min_h;
        if (h > sh)
                h = sh;
        if (table->want_width[row] == width && table->want_height[row] == height)
                osk.sized = true;
        osk.width = w;
        osk.height = h;
        ui_scratch_fit(&osk.ui, (unsigned int)osk.width);
        osk_alts_close();
        osk_layout();
        osk.dirty = true;
}

static struct ui_app osk_app = {
        .own = &osk.own,
        .ui = &osk.ui,
        .missing = (string_address) "osk: no window: the compositor's desktop is not up\n",
        .title = (string_address) "Keyboard",
        .name = (string_address) "osk",
        .glass = WINDOW_NO_KEYS | WINDOW_NO_TAB | WINDOW_NO_CLOSE | WINDOW_NO_GRAB | WINDOW_KEYBOARD, // never the keys, never a tab, no frame
        .nofont = (string_address) "osk: no font to draw with (-f FONT.ttf), pid ",
        .dirty = &osk.dirty,
        .focused = &osk.focused,
        .ground = &osk.ground,
        .open = osk_open,
        .language = osk_language,
        .event = osk_event,
        .changed = osk_changed,
        .size = osk_size,
        .tick = osk_tick,
        .moving = osk_moving,
        .width = &osk.width,
        .height = &osk.height,
        .shown = &osk.shown,
        .draw = osk_draw,
};

static b32 osk_main()
{
        memory_zero(&osk, sizeof(osk));
        osk.layout = ~0u; // no layout yet: the first take builds the letters
        osk.purpose = ~0u; // no purpose yet: the first take picks the page
        osk.held = -1;
        osk.repeat = -1;
        osk.side_held = -1;
        osk.pin_seen = ~0u; // no pin yet: the first take draws it as the table says
        osk.page = OSK_PAGE_LETTERS;
        osk_app.font = (string_address)UI_FONT_REGULAR;
        for (positive at = 1, took; at < (positive)program_argument_count(); at += took)
        {
                string_address value;

                if ((took = ui_app_option(&osk_app, at)))
                        continue;
                took = 1;
                if ((value = ui_argument(at, (string_address) "-t")))
                        osk.trace = (const char address_to)value, took = 2;
                else if (string_equals(program_argument(at), (string_address) "-k"))
                        osk.kept = true;
        }
        return ui_app_run(&osk_app);
}

#endif // MOONWATER_CANVAS_OSK
