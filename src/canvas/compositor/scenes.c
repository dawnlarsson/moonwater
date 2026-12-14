#include "scenes.h"

// The Scenes overview's model and layout (C8, comp-manage): pure arithmetic from rects in, rects out. The overview draws
// nothing here; the drawing and the input sit on these rects. Rects are {x, y, w, h}.

// The fit of count windows in cols columns of the area: the scale, in 1/1024 of a window, that every window's rect takes to fit
// its cell (the least of them), never more than its own size (1024); -1 when a cell has no room.
static long long compositor_scenes_fit(const int (*size)[2], unsigned int count, const int area[4], int gap, unsigned int cols)
{
        unsigned int rows = (count + cols - 1) / cols;
        long long cw = ((long long)area[2] - (long long)(cols - 1) * gap) / cols, ch = ((long long)area[3] - (long long)(rows - 1) * gap) / rows;
        long long fit = -1;

        if (cw <= 0 || ch <= 0)
                return -1;
        for (unsigned int at = 0; at < count; at++)
        {
                long long w = size[at][0] > 0 ? size[at][0] : 1, h = size[at][1] > 0 ? size[at][1] : 1;
                long long s = cw * h <= ch * w ? cw * 1024 / w : ch * 1024 / h;

                s = s > 1024 ? 1024 : s;
                if (fit < 0 || s < fit)
                        fit = s;
        }
        return fit;
}

// The column count that fits every window the largest, ties to fewer columns (0 for none).
static unsigned int compositor_scenes_cols(const int (*size)[2], unsigned int count, const int area[4], int gap)
{
        unsigned int best_cols = 0;
        long long best = -1;

        if (!count || area[2] <= 0 || area[3] <= 0)
                return 0;
        for (unsigned int cols = 1; cols <= count; cols++)
        {
                long long fit = compositor_scenes_fit(size, count, area, gap, cols);

                if (fit > best)
                        best = fit, best_cols = cols;
        }
        return best < 0 ? 0 : best_cols;
}

// The windows of one Scene, laid out large and without overlap in the area, each in its own aspect and never larger than it is
// (Exposé). Returns the number placed (all of them). Window `at` takes cell `at`, row by row, in the grid of the column count
// that fits every window's rect the largest.
static unsigned int compositor_scenes_grid(const int (*size)[2], unsigned int count, const int area[4], int gap, int (*out)[4])
{
        unsigned int cols = compositor_scenes_cols(size, count, area, gap);

        if (!cols)
                return 0;
        for (unsigned int at = 0; at < count; at++)
        {
                unsigned int rows = (count + cols - 1) / cols, col = at % cols, row = at / cols;
                long long cw = ((long long)area[2] - (long long)(cols - 1) * gap) / cols, ch = ((long long)area[3] - (long long)(rows - 1) * gap) / rows;
                long long w = size[at][0] > 0 ? size[at][0] : 1, h = size[at][1] > 0 ? size[at][1] : 1;
                long long fw, fh;

                if (cw * h <= ch * w)
                        fw = cw, fh = h * cw / w;
                else
                        fh = ch, fw = w * ch / h;
                if (fw > w || fh > h)
                        fw = w, fh = h;
                out[at][0] = area[0] + (int)(col * (cw + gap) + (cw - fw) / 2);
                out[at][1] = area[1] + (int)(row * (ch + gap) + (ch - fh) / 2);
                out[at][2] = (int)fw;
                out[at][3] = (int)fh;
        }
        return count;
}

// The Scene strip along the top: one card per Scene at the screen's aspect, and a "+" card last. Cards are the same height and
// shrink together to fit the width; the row of them is centred in the strip. Returns the number of cards (scenes + 1).
static unsigned int compositor_scenes_strip(unsigned int scenes, const int area[4], int screen_w, int screen_h, int gap, int (*out)[4])
{
        unsigned int cards = scenes + 1;
        long long ch = area[3], cw = ch * screen_w / (screen_h > 0 ? screen_h : 1), left;

        if (!cards || area[2] <= 0 || area[3] <= 0 || screen_w <= 0 || screen_h <= 0)
                return 0;
        if ((long long)cards * cw + (long long)(cards - 1) * gap > area[2])
        {
                cw = ((long long)area[2] - (long long)(cards - 1) * gap) / cards;
                ch = cw * screen_h / screen_w;
        }
        left = ((long long)area[2] - (long long)cards * cw - (long long)(cards - 1) * gap) / 2;
        for (unsigned int at = 0; at < cards; at++)
        {
                out[at][0] = area[0] + (int)(left + at * (cw + gap));
                out[at][1] = area[1] + (int)((area[3] - ch) / 2);
                out[at][2] = (int)cw;
                out[at][3] = (int)ch;
        }
        return cards;
}

// The index of the rect under (x, y), or -1. Rects are tested in order; the first that holds the point wins.
static int compositor_scenes_hit(const int (*rect)[4], unsigned int count, int x, int y)
{
        for (unsigned int at = 0; at < count; at++)
                if (x >= rect[at][0] && x < rect[at][0] + rect[at][2] && y >= rect[at][1] && y < rect[at][1] + rect[at][3])
                        return (int)at;
        return -1;
}


// The overview's model: what is on it, from the screen and the Spaces. The Scene cards are the Spaces of the screen, then "+";
// the windows are the current Scene's (the rows whose Space is the active one), laid out large in the middle.
static int compositor_scenes_gap(void)
{
        int gap = 16 * compositor.scale / 100;

        return gap < 4 ? 4 : gap;
}

// Words on a plate (taskbar_scenes_title, the kit's painter): its picture, the plate's width in it, and what it was made of (the words,
// the picture's size and inks), so it is made again only when one changes.
struct compositor_scenes_plate
{
        unsigned int *pixels;
        unsigned long bytes;
        int w, h, plate;
        unsigned int ink, ground;
        char of[WINDOWS_TITLE];
};

// What the overview draws, kept between presents (C8 step 4): the layout's sizes, the generations it was made at, and the
// wallpaper's miniature every Scene card is drawn on.
static struct
{
        int (*size)[2]; // each laid out window's size when it was laid out: a new size lays them out again (a window's each, the rows')
        int (*sizes)[2], (*centre)[2]; // the layout's own, as it is made
        unsigned int (*span)[2];       // the frames of each laid out window, as the overview's frames are made
        unsigned int stack_gen, spaces_gen;     // the stack and the Spaces the layout was made from
        unsigned int *wall;                     // the wallpaper's miniature, a card's size (its pitch the card's width)
        unsigned long wall_bytes;
        const unsigned int *wall_of;            // the wallpaper it was made from, at its gen/turn, and the screen and card it was made for
        unsigned int wall_gen;
        b64 wall_turn;
        int wall_screen[4], wall_w, wall_h;
        b64 shown, speed; // how far the overview is shown, 0 to COMPOSITOR_SCENES_FULL, and its speed (the same units a second): the kit's spring
        positive stepped; // when the spring was last stepped (0: at rest)
        // What the hand is over while it is open (step 6): the window, the Scene card, the card's close button; a press held past the slop
        // with a window under it (held: its miniature follows the hand) and the card it would be dropped on; the pointer they were made at.
        int hover_row, hover_card, hover_close, held, drop_card, at_x, at_y;
        int auto_opened; // opened by a window dragged to the band, which shuts it again when the drag ends
        int room[4];     // the screen's room the overview was laid out in (the screen less the band)
        // The title under the window under the hand, and the name beside a Scene card's lifted brush.
        struct compositor_scenes_plate title, tip;
        unsigned int *wall_half;
        unsigned long wall_half_bytes;
        // Each Scene card's brush (the kit's glass mark, UI_ICON_BRUSH): the card whose brush is under the hand and the one with the keys
        // (-1 none), its three pictures one under the other (at rest, lifted, lifted with the keys) and what they were drawn at, and the
        // keys it took (their release is its too).
        int hover_brush, key_brush;
        unsigned int *brush;
        unsigned long brush_bytes;
        int brush_side, brush_scale;
        unsigned int brush_theme, brush_accent;
        unsigned char keys[32];
} compositor_scenes_kept = {.hover_brush = -1, .key_brush = -1};

// The height of the title under a window, in device pixels at a scale in percent.
static int compositor_scenes_title_h(int scale)
{
        int h = 24 * scale / 100;

        return h < 16 ? 16 : h;
}

/*
        The overview's motion (C8 step 5). It is shown by a share, 0 closed to all of it open: the current Scene's windows go from where
        they are to their rects by it, and the strip comes down from above the screen with it. Opened or closed, the share goes to its
        end on the kit's spring home (ui_body_spring_step: critically damped, 90 percent of the way in 0.17 s, at the kit's pace), from
        the speed it had; a drag from the globe sets it from the drag's progress, and its release carries the hand's speed into the
        spring. Reduced motion has no spring: the share is its end at once, and a drag's progress.
*/
#define COMPOSITOR_SCENES_FULL (1000 * UI_ONE) // the whole share, in units the spring rests within a quarter of (BODY_REST)
#define COMPOSITOR_SCENES_DIM 77               // the desktop under the overview all the way open: black at 30 percent over it
// ui_body_spring_step is declared and implemented in ui.asm.c (included via ui.c)

// The share shown, Q30 (0 to UI_ONE).
static b64 compositor_scenes_t(void)
{
        if (!compositor_glides())
                return compositor.scenes.open ? UI_ONE : compositor.scenes.drag ? (b64)compositor.scenes.progress * UI_ONE / COMPOSITOR_SCENES_PROGRESS_ONE : 0;
        return compositor_scenes_kept.shown / 1000;
}

// Whether a window is one the overview lays out: shown, not minimised or closing, not a popup and in a Space.
static int compositor_scenes_member(int row)
{
        return row >= 0 && row < COMPOSITOR_ROWS && compositor.showing[row] && !(compositor.state[row] & (WINDOW_MINIMIZED | WINDOW_CLOSING)) &&
               (!compositor_popup_parent || compositor_popup_parent[row] < 0) && !compositor_row_space_exempt(row) && compositor.row_space &&
               !(compositor_scenes_kept.auto_opened && row == compositor.drag); // the window dragged to the band is where the hand has it
}

static void compositor_scenes_damage(void)
{
        unsigned int count = 0;
        const int (*screens)[4] = compositor_screens(&count);
        int screen = compositor.scenes.screen;

        if (screen >= 0 && (unsigned int)screen < count)
                compositor_damage(screens[screen][0], screens[screen][1], screens[screen][2], screens[screen][3]);
}

static int compositor_scenes_brush(int card, const int c[4], int scale, int out[4]);
static int compositor_scenes_scale(void);
// mobile.c: in mobile mode the overview is the switcher, its layout, frames, hands and motion mobile.c's
static void compositor_mobile_relayout(void);
static int compositor_mobile_opening(int screen);
static void compositor_mobile_reset(void);
static int compositor_mobile_shown(void);
static void compositor_mobile_button(unsigned int code, int down);
static unsigned int compositor_mobile_frames(struct compositor_frame *frames, unsigned int *rows, unsigned int at, unsigned int room);
static int compositor_mobile_drew(int row);
static void compositor_mobile_step(positive now);
static positive compositor_mobile_due(positive now);
static void compositor_mobile_pointer(positive now);

static void compositor_scenes_relayout(void)
{
        unsigned int count = 0;
        const int (*screens)[4] = compositor_screens(&count);
        int screen = compositor.scenes.screen, gap = compositor_scenes_gap(), strip_h, strip[4], win[4], room[4];
        int (*sizes)[2] = compositor_scenes_kept.sizes, (*centre)[2] = compositor_scenes_kept.centre;
        unsigned int n = 0, cols;
        struct compositor_space *active;

        if (compositor.mobile)
        {
                compositor_mobile_relayout();
                return;
        }
        if (screen < 0 || (unsigned int)screen >= count || !compositor_spaces_room(compositor.spaces.count))
                return;
        compositor_scenes_kept.stack_gen = compositor.stack_gen, compositor_scenes_kept.spaces_gen = compositor.spaces.gen;
        // The overview is laid out in the screen's room: the band keeps its place over it, on any edge.
        compositor_room(screens[screen], room);
        memory_copy(compositor_scenes_kept.room, room, sizeof(room));
        strip_h = room[3] * 18 / 100;
        strip[0] = room[0] + gap, strip[1] = room[1] + gap, strip[2] = room[2] - 2 * gap, strip[3] = strip_h;
        win[0] = room[0] + 2 * gap, win[1] = room[1] + strip_h + 3 * gap, win[2] = room[2] - 4 * gap, win[3] = room[3] - strip_h - 5 * gap;
        compositor.scenes.cards = compositor_scenes_strip((unsigned int)compositor_spaces_count_on(screen), strip, screens[screen][2],
                                                          screens[screen][3], gap, compositor.scenes.card);
        active = compositor_space_at(screen, compositor_spaces_active_index(screen));
        for (unsigned int at = 0; at < compositor.stacked && active; at++)
        {
                int row = (int)compositor.stack[at];

                if (!compositor_scenes_member(row) || compositor.row_space[row] != active->id)
                        continue;
                compositor.scenes.row[n] = row;
                sizes[n][0] = (int)compositor.w[row], sizes[n][1] = (int)compositor.h[row];
                centre[n][0] = compositor.x[row] + sizes[n][0] / 2, centre[n][1] = compositor.y[row] + sizes[n][1] / 2;
                n++;
        }
        // Each window takes the cell nearest where it is: the windows by their centre's height, a grid row of them at a time, and
        // each row left to right; so the overview moves every window the least it can.
        cols = compositor_scenes_cols((const int (*)[2])sizes, n, win, gap);
        for (unsigned int i = 1; i < n; i++)
                for (unsigned int j = i; j > 0 && centre[j][1] < centre[j - 1][1]; j--)
                {
                        int r = compositor.scenes.row[j], s0 = sizes[j][0], s1 = sizes[j][1], c0 = centre[j][0], c1 = centre[j][1];

                        compositor.scenes.row[j] = compositor.scenes.row[j - 1], sizes[j][0] = sizes[j - 1][0], sizes[j][1] = sizes[j - 1][1];
                        centre[j][0] = centre[j - 1][0], centre[j][1] = centre[j - 1][1];
                        compositor.scenes.row[j - 1] = r, sizes[j - 1][0] = s0, sizes[j - 1][1] = s1, centre[j - 1][0] = c0, centre[j - 1][1] = c1;
                }
        for (unsigned int first = 0; cols && first < n; first += cols)
                for (unsigned int i = first + 1; i < n && i < first + cols; i++)
                        for (unsigned int j = i; j > first && centre[j][0] < centre[j - 1][0]; j--)
                        {
                                int r = compositor.scenes.row[j], s0 = sizes[j][0], s1 = sizes[j][1], c0 = centre[j][0], c1 = centre[j][1];

                                compositor.scenes.row[j] = compositor.scenes.row[j - 1], sizes[j][0] = sizes[j - 1][0], sizes[j][1] = sizes[j - 1][1];
                                centre[j][0] = centre[j - 1][0], centre[j][1] = centre[j - 1][1];
                                compositor.scenes.row[j - 1] = r, sizes[j - 1][0] = s0, sizes[j - 1][1] = s1, centre[j - 1][0] = c0, centre[j - 1][1] = c1;
                        }
        memory_copy(compositor_scenes_kept.size, sizes, (positive)n * sizeof(sizes[0]));
        compositor.scenes.windows = compositor_scenes_grid((const int (*)[2])sizes, n, win, gap, compositor.scenes.rect);
        // What is under a pointer that has not moved is asked again (compositor_scenes_hover skips a pointer at rest), and a brush with
        // the keys that is no brush any more (its Scene gone, or the cards moved past it) has them no more.
        compositor_scenes_kept.at_x = compositor_scenes_kept.at_y = -(1 << 30);
        {
                int at = compositor_scenes_kept.key_brush, b[4];

                if (at >= 0 && ((unsigned int)at + 1 >= compositor.scenes.cards ||
                                !compositor_scenes_brush(at, compositor.scenes.card[at], compositor_scenes_scale(), b)))
                        compositor_scenes_kept.key_brush = -1;
        }
}

// The Scene card or window rect under (x, y). A window is an index into rect, a card an index into card; -1 is none.
static int compositor_scenes_card_at(int x, int y)
{
        return compositor_scenes_hit(compositor.scenes.card, compositor.scenes.cards, x, y);
}

static int compositor_scenes_window_at(int x, int y)
{
        int at = compositor_scenes_hit(compositor.scenes.rect, compositor.scenes.windows, x, y);

        return at < 0 ? COMPOSITOR_NONE : compositor.scenes.row[at];
}

static void compositor_scenes_in_card(const int s[4], const int c[4], const int r[4], int out[4]);

// The window drawn on a Scene card under (x, y), the topmost of it: the miniatures are where its windows are on its screen.
static int compositor_scenes_strip_row_at(int x, int y)
{
        unsigned int count = 0;
        const int (*screens)[4] = compositor_screens(&count);
        int card = compositor_scenes_hit(compositor.scenes.card, compositor.scenes.cards, x, y), screen = compositor.scenes.screen;
        struct compositor_space *sp;

        if (card < 0 || (unsigned int)card + 1 >= compositor.scenes.cards || screen < 0 || (unsigned int)screen >= count || !compositor.row_space ||
            screens[screen][2] <= 0 || screens[screen][3] <= 0 || !(sp = compositor_space_at(screen, card)))
                return COMPOSITOR_NONE;
        for (unsigned int k = compositor.stacked; k--;)
        {
                int row = (int)compositor.stack[k], r[4] = {compositor.x[row], compositor.y[row], (int)compositor.w[row], (int)compositor.h[row]}, in[4];

                if (!compositor_scenes_member(row) || compositor.row_space[row] != sp->id)
                        continue;
                compositor_scenes_in_card(screens[screen], compositor.scenes.card[card], r, in);
                if (compositor_scenes_hit((const int (*)[4])&in, 1, x, y) == 0)
                        return row;
        }
        return COMPOSITOR_NONE;
}

// Whether Scene card i can be taken away (a desktop Scene while the screen has another), and where its close button is: the window
// close button's place and size on a frame of the card's rect (compositor_close_box), drawn with the button's own look.
static int compositor_scenes_card_close(int card, int *x, int *y, int *side)
{
        struct compositor_space *sp = compositor_space_at(compositor.scenes.screen, card);
        struct compositor_frame f;
        int scale = compositor_output_scale(compositor.scenes.screen) > 0 ? compositor_output_scale(compositor.scenes.screen) : compositor.scale;

        if (card < 0 || (unsigned int)card + 1 >= compositor.scenes.cards || !sp || sp->kind != COMPOSITOR_SPACE_DESKTOP ||
            compositor_space_desktop_count(compositor.scenes.screen) < 2)
                return 0;
        memory_zero(&f, sizeof(f));
        f.x = compositor.scenes.card[card][0], f.y = compositor.scenes.card[card][1];
        f.width = compositor.scenes.card[card][2], f.height = compositor.scenes.card[card][3], f.scale = scale, f.close = 1;
        return compositor_close_box(&f, x, y, side);
}

static int compositor_scenes_on_close(int card, int px, int py)
{
        int x, y, side;

        return compositor_scenes_card_close(card, &x, &y, &side) && px >= x && px < x + side && py >= y && py < y + side;
}

// The Space id of Scene card i (the "+" card has none).
static unsigned int compositor_scenes_sid(int card)
{
        struct compositor_space *sp = compositor_space_at(compositor.scenes.screen, card);

        return sp ? sp->id : 0;
}

// The overview's scale: its screen's, or the compositor's.
static int compositor_scenes_scale(void)
{
        int scale = compositor_output_scale(compositor.scenes.screen);

        return scale > 0 ? scale : compositor.scale;
}

/*
        Scene card i's brush where card c is drawn: the kit's glass mark (UI_SOURCE_MARK_SIDE across, a third of the card at the most) in its
        foot's end corner, the start reading from the right, in from its edges as the wallpaper editor's source mark is; the close button
        has the top's. A desktop Scene's card has one ("+" and a fullscreen window's Scene none), and a card too small for it none.
*/
static int compositor_scenes_brush(int card, const int c[4], int scale, int out[4])
{
        struct compositor_space *sp = compositor_space_at(compositor.scenes.screen, card);
        int pad = 6 * scale / 100, side = UI_SOURCE_MARK_SIDE * scale / 100;

        pad = pad < 2 ? 2 : pad;
        side = side > c[3] / 3 ? c[3] / 3 : side;
        if (card < 0 || (unsigned int)card + 1 >= compositor.scenes.cards || !sp || sp->kind != COMPOSITOR_SPACE_DESKTOP || side < 12 || c[2] < side + 2 * pad)
                return 0;
        out[0] = language_rtl() ? c[0] + pad : c[0] + c[2] - pad - side, out[1] = c[1] + c[3] - pad - side, out[2] = out[3] = side;
        return 1;
}

/*
        The card whose brush a point is on, or -1. Its hit is sized by what points: a finger (compositor.touching, which input.c's
        compositor_touch_button sets round the press and the release it hands on, and compositor_touch_motion round a move) gets the
        kit's least target round the mark (UI_TARGET, as every small control's is); a pointer gets the mark and
        COMPOSITOR_SCENES_BRUSH_REACH logical pixels round it, so a click by the card's foot is still the card's (its switch, or a
        miniature's drag).
*/
#define COMPOSITOR_SCENES_BRUSH_REACH 4
static int compositor_scenes_brush_at(int x, int y)
{
        int scale = compositor_scenes_scale(), b[4];

        for (unsigned int card = 0; card + 1 < compositor.scenes.cards; card++)
                if (compositor_scenes_brush((int)card, compositor.scenes.card[card], scale, b) &&
                    ui_reach_hit(1, compositor.touching ? UI_TARGET * scale / 100 : b[2] + 2 * (COMPOSITOR_SCENES_BRUSH_REACH * scale / 100), x, y, b[0], b[1],
                                 b[2], b[3]))
                        return (int)card;
        return -1;
}

// The overview opens on a screen: the Scene strip and the current Scene's windows are laid out there. Mission Control, the
// drawer this replaces, is closed when it opens.
static void compositor_wall_edit(int screen, int how); // wallpaper.c: the wallpaper's editor, which shuts when the overview opens

static void compositor_scenes_open(int screen)
{
        if (screen < 0 || screen >= compositor_output_count() || (compositor.mobile && !compositor_mobile_opening(screen)))
                return;
        compositor_spaces_ensure();
        compositor_moon_menu_damage(), taskbar_menu_shut();
        compositor_wall_edit(-1, 0);
        if (compositor.scenes.open && compositor.scenes.screen != screen)
                compositor_scenes_damage();
        compositor.scenes.open = 1, compositor.scenes.screen = screen;
        compositor.scenes.pressed = 0, compositor.scenes.press_row = COMPOSITOR_NONE;
        compositor_scenes_kept.hover_row = compositor_scenes_kept.hover_card = compositor_scenes_kept.drop_card = COMPOSITOR_NONE;
        compositor_scenes_kept.hover_close = compositor_scenes_kept.held = compositor_scenes_kept.auto_opened = 0;
        compositor_roll.on = 0, compositor_roll_wall_drop();
        compositor_scenes_kept.hover_brush = compositor_scenes_kept.key_brush = -1;
        compositor_scenes_relayout();
        compositor_scenes_damage();
}

// Where the hand's drag is: its progress as the share, and its speed in the share's units (progress is a whole share across half the
// screen from the band's edge, scenes.h).
static void compositor_scenes_follow(int progress, int velocity)
{
        unsigned int count = 0;
        const int (*screens)[4] = compositor_screens(&count);
        unsigned int pos = taskbar_position();
        int screen = compositor.scenes.screen, half = 1;

        if (screen >= 0 && (unsigned int)screen < count)
                half = (pos == TASKBAR_LEFT || pos == TASKBAR_RIGHT ? screens[screen][2] : screens[screen][3]) / 2;
        compositor_scenes_kept.shown = (b64)progress * COMPOSITOR_SCENES_FULL / COMPOSITOR_SCENES_PROGRESS_ONE;
        compositor_scenes_kept.speed = (b64)velocity * COMPOSITOR_SCENES_FULL / (half > 0 ? half : 1);
}

static void compositor_scenes_close(void)
{
        if (!compositor.scenes.open)
                return;
        compositor_scenes_damage();
        compositor.scenes.open = 0, compositor.scenes.pressed = 0, compositor.scenes.press_row = COMPOSITOR_NONE;
        compositor_scenes_kept.hover_row = compositor_scenes_kept.hover_card = compositor_scenes_kept.drop_card = COMPOSITOR_NONE;
        compositor_scenes_kept.hover_close = compositor_scenes_kept.held = compositor_scenes_kept.auto_opened = 0;
        compositor_roll.on = 0, compositor_roll_wall_drop();
        compositor_scenes_kept.hover_brush = compositor_scenes_kept.key_brush = -1;
}

// The overview shut at once, with no motion (the screens changed under it).
static void compositor_scenes_shut(void)
{
        compositor_scenes_close();
        compositor.scenes.drag = 0;
        compositor_scenes_kept.shown = 0, compositor_scenes_kept.speed = 0, compositor_scenes_kept.stepped = 0;
        compositor_mobile_reset();
}

// Ctrl+Alt+Up and the current Space's tab: the overview opens on the screen, or shuts when it is open there.
static void compositor_scenes_toggle(int screen)
{
        if (compositor.scenes.open && (screen < 0 || screen == compositor.scenes.screen))
                compositor_scenes_close();
        else
                compositor_scenes_open(screen < 0 ? 0 : screen);
}

// The overview opened by a window dragged to the band shuts when the drag ends anywhere but on a card (input.c's paths that end it).
static void compositor_scenes_auto_close(void)
{
        if (compositor.scenes.open && compositor_scenes_kept.auto_opened)
                compositor_scenes_close();
}

// A press of the overview's let go of by another path (a touch released, the window it held gone): nothing is held any more.
static void compositor_scenes_let_go(int row)
{
        if (row != COMPOSITOR_NONE && compositor.scenes.press_row != row)
                return;
        if (compositor_scenes_kept.held)
                compositor_scenes_damage();
        compositor.scenes.pressed = 0, compositor.scenes.press_row = COMPOSITOR_NONE;
        compositor_scenes_kept.held = 0, compositor_scenes_kept.drop_card = COMPOSITOR_NONE;
}

// Whether a miniature is held and follows the hand (the pointer's shape is the hand then).
static int compositor_scenes_held(void)
{
        return compositor.scenes.open && compositor_scenes_kept.held;
}

// A Scene card's brush pressed (or Enter on it): the overview leaves for that Scene, rolled to as a press on the card rolls to it, and the
// wallpaper's editor opens over it.
static void compositor_scenes_brush_press(int card)
{
        int screen = compositor.scenes.screen;

        compositor_scenes_close();
        compositor_space_switch_index(screen, card);
        compositor_scenes_relayout(); // the Scene switched to goes home from the overview, its windows from their rects
        compositor_wall_edit(screen, 1);
}

/*
        The overview's keys (input.c's compositor_key_chord asks here first): Tab goes to each Scene card's brush in turn and past the last
        to none (Shift the other way), and Enter, keypad Enter or Space presses the brush with the keys. A key's release is taken where its
        press was, so no window is let go of a key it never had. Answers whether it was taken.
*/
static int compositor_scenes_key(unsigned int code, int value, unsigned int mods4)
{
        unsigned char mask = (unsigned char)(1u << (code & 7)), *bit = code < 256 ? &compositor_scenes_kept.keys[code >> 3] : 0;
        int n = (int)compositor.scenes.cards - 1, at = compositor_scenes_kept.key_brush, way = mods4 & WINDOW_KEY_SHIFT ? -1 : 1, b[4];

        if (!value)
        {
                if (!bit || !(*bit & mask))
                        return 0;
                *bit &= (unsigned char)~mask;
                return 1;
        }
        if (!compositor.scenes.open || !bit || (mods4 & ~WINDOW_KEY_SHIFT))
                return 0;
        if (code == 15) // Tab
        {
                do
                        at = at < 0 ? (way > 0 ? 0 : n - 1) : at + way;
                while (at >= 0 && at < n && !compositor_scenes_brush(at, compositor.scenes.card[at], compositor_scenes_scale(), b));
                compositor_scenes_kept.key_brush = at >= 0 && at < n ? at : -1;
                compositor_scenes_damage();
        }
        else if ((code == 28 || code == 96 || code == 57) && !mods4 && at >= 0 && at < n && compositor_scenes_brush(at, compositor.scenes.card[at], compositor_scenes_scale(), b))
        {
                if (value == 1)
                        compositor_scenes_brush_press(at);
        }
        else
                return 0;
        *bit |= mask;
        return 1;
}

// A click that did not drag: a window is focused and the overview leaves; a Scene card switches to that Scene and leaves; the
// "+" card adds a Scene and stays open; anything else leaves. A Scene card's brush leaves for its Scene with the wallpaper's editor open.
static void compositor_scenes_click(int x, int y)
{
        int card = compositor_scenes_card_at(x, y), row = compositor_scenes_window_at(x, y), brush = compositor_scenes_brush_at(x, y);

        if (brush >= 0)
        {
                compositor_scenes_brush_press(brush);
                return;
        }

        // A Scene card's close button takes the Scene away (its windows go to the one before it) and the overview stays.
        if (card >= 0 && compositor_scenes_on_close(card, x, y))
        {
                compositor_space_remove_index(compositor.scenes.screen, card);
                compositor_scenes_relayout();
                compositor_scenes_damage();
                return;
        }
        if (row != COMPOSITOR_NONE)
        {
                compositor_scenes_close();
                compositor_raise(row);
                compositor_focus(row);
                return;
        }
        if (card >= 0 && (unsigned int)card + 1 < compositor.scenes.cards)
        {
                int screen = compositor.scenes.screen;

                compositor_scenes_close();
                compositor_space_switch_index(screen, card);
                compositor_scenes_relayout(); // the Scene switched to goes home from the overview, its windows from their rects
                return;
        }
        if (card >= 0)
        {
                (void)compositor_space_add_id(compositor.scenes.screen, 1);
                compositor_scenes_relayout();
                compositor_scenes_damage();
                return;
        }
        compositor_scenes_close();
}

// A window dropped on a Scene card moves to that Scene (its membership changes; the overview stays open). Dropped anywhere else
// it stays where it was.
static int compositor_scenes_drop(int row, int x, int y)
{
        int card = compositor_scenes_card_at(x, y);
        struct compositor_space *sp = card >= 0 ? compositor_space_at(compositor.scenes.screen, card) : 0;
        unsigned int sid;

        if (row == COMPOSITOR_NONE || card < 0 || row >= COMPOSITOR_ROWS || compositor.fullscreen[row] || compositor_row_space_exempt(row))
                return 0;
        // The "+" card: a Scene of its own for the window.
        if ((unsigned int)card + 1 == compositor.scenes.cards)
                sid = compositor_space_add_id(compositor.scenes.screen, 0);
        else
                sid = sp && sp->kind == COMPOSITOR_SPACE_DESKTOP ? sp->id : 0;
        if (!sid || compositor.row_space[row] == sid)
                return 0;
        compositor_space_move_row(row, sid, 0);
        compositor_scenes_relayout();
        compositor_scenes_damage();
        return 1;
}

// The overview's button: a press records where it began (and the window under it), a release is a click or, after a move, a
// drop. A press outside the overview, or a right button, leaves it.
static void compositor_scenes_button(unsigned int code, int down)
{
        int slop = 8 * compositor.scale / 100, dx, dy;

        if (compositor.mobile)
        {
                compositor_mobile_button(code, down);
                return;
        }
        if (code != COMPOSITOR_BTN_LEFT)
        {
                if (down)
                        compositor_scenes_close();
                return;
        }
        if (down)
        {
                compositor.scenes.pressed = 1, compositor.scenes.moved = 0;
                compositor.scenes.press_x = compositor.pointer_x, compositor.scenes.press_y = compositor.pointer_y;
                compositor.scenes.press_row = compositor_scenes_window_at(compositor.pointer_x, compositor.pointer_y);
                if (compositor.scenes.press_row == COMPOSITOR_NONE)
                        compositor.scenes.press_row = compositor_scenes_strip_row_at(compositor.pointer_x, compositor.pointer_y);
                if (compositor.scenes.press_row >= 0 && compositor.scenes.press_row < COMPOSITOR_ROWS && compositor.fullscreen[compositor.scenes.press_row])
                        compositor.scenes.press_row = COMPOSITOR_NONE;
                return;
        }
        if (!compositor.scenes.pressed)
                return;
        compositor.scenes.pressed = 0;
        if (compositor_scenes_kept.held)
                compositor_scenes_kept.held = 0, compositor_scenes_kept.drop_card = COMPOSITOR_NONE, compositor_scenes_damage();
        dx = compositor.pointer_x - compositor.scenes.press_x, dy = compositor.pointer_y - compositor.scenes.press_y;
        if (dx < 0)
                dx = -dx;
        if (dy < 0)
                dy = -dy;
        if (dx + dy <= (slop < 2 ? 2 : slop))
                compositor_scenes_click(compositor.scenes.press_x, compositor.scenes.press_y);
        else if (compositor.scenes.press_row != COMPOSITOR_NONE)
                compositor_scenes_drop(compositor.scenes.press_row, compositor.pointer_x, compositor.pointer_y);
}

// The overview takes a press while it is open, but one on the band (the band is the band's over the overview: its globe, its tabs, its
// Space tabs), and the release of a press that began in it. The release of a button held from before the overview opened goes to the
// normal path, so its button and grab are let go.
static int compositor_scenes_takes(unsigned int code, int down)
{
        unsigned int index = code - COMPOSITOR_BTN_LEFT;

        if (!compositor.scenes.open)
                return 0;
        if (down)
                return compositor_band_hit(compositor.pointer_x, compositor.pointer_y) == TASKBAR_HIT_NONE;
        return index < 8 && !((compositor.button_down >> index) & 1);
}

// The globe's drag (scenes.h). BEGIN starts a drag on a screen without opening anything; MOVE sets its progress and velocity;
// END decides: over the swipe speed away from the band commits, over it toward the band cancels, otherwise progress over half
// commits. A commit opens the overview on the screen. Phases outside a drag, and a BEGIN while the overview is open, do nothing.
void compositor_scenes_drag(unsigned int phase, int screen, int progress, int velocity)
{
        int commit;

        if (progress < 0)
                progress = 0;
        if (progress > COMPOSITOR_SCENES_PROGRESS_ONE)
                progress = COMPOSITOR_SCENES_PROGRESS_ONE;
        if (phase == COMPOSITOR_SCENES_DRAG_BEGIN)
        {
                if (compositor.scenes.open || compositor.scenes.drag || screen < 0 || (unsigned int)screen >= compositor_output_count())
                        return;
                compositor_spaces_ensure();
                compositor.scenes.drag = 1, compositor.scenes.screen = screen;
                compositor.scenes.progress = 0, compositor.scenes.velocity = 0;
                compositor_scenes_relayout();
        }
        else if (phase == COMPOSITOR_SCENES_DRAG_MOVE)
        {
                if (!compositor.scenes.drag)
                        return;
                compositor.scenes.progress = progress, compositor.scenes.velocity = velocity;
                compositor_scenes_follow(progress, velocity);
                compositor_scenes_damage();
        }
        else if (phase == COMPOSITOR_SCENES_DRAG_END)
        {
                if (!compositor.scenes.drag)
                        return;
                compositor.scenes.drag = 0;
                compositor_scenes_follow(progress, velocity);
                compositor_scenes_kept.stepped = 0;
                compositor_scenes_damage();
                if (velocity > COMPOSITOR_SCENES_SWIPE)
                        commit = 1;
                else if (velocity < -COMPOSITOR_SCENES_SWIPE)
                        commit = 0;
                else
                        commit = progress > COMPOSITOR_SCENES_PROGRESS_ONE / 2;
                if (commit)
                        compositor_scenes_open(compositor.scenes.screen);
        }
}

/*
        The overview drawn (C8 step 4). present.c's present_build_frames leaves the rows of the overview's screen out of the
        stack's frames (compositor_scenes_hides) and puts the overview's own frames in their place, under the band. So a window is
        not drawn at its size under the overview, and nothing has to cover it: the ground is the wallpaper, drawn under the
        overview's frames as under the desktop's, and the overview costs the screen no more than the desktop does, with no frame
        in which a window and a cover over it are both drawn.

        A window is its own frame (compositor_frame_of: its picture read where the client lends it, the card's address with it)
        moved to the overview's rect and scaled from its picture (source_w by source_h), and its layers (a client's subsurfaces,
        compositor_wl_layers_frames, made while the frame is still at its own size) are moved and scaled with it. The card scales
        each from the client's own picture (compositor_gpu_scale_frames); nothing of it is copied. A Scene card is the wallpaper's
        miniature (compositor_scenes_wall_of, made once and kept) with that Scene's windows over it, cut to the card.

        The frames are drawn by the overview, not the windows (layer: the glass pass leaves them, a glass window's picture is what
        it was made over), and none of them is the row's own (row_plus1 0: a close button's ink is the row's, kept for its return).
*/

// Whether the overview is drawn: open, or on its way open or shut, or dragged out by the globe.
static int compositor_scenes_shown(void)
{
        return compositor.scenes.open || compositor_scenes_t() > 0 || compositor_mobile_shown();
}

// Whether the overview draws a row in its own place or not at all: a window on its screen, but the desktop's ground (a
// background layer) and the keyboard on the screen, which stay where they are.
// A window dragged to the band, which opened the overview, is the overview's to draw too: under the hand, at a Scene card's scale.
static int compositor_scenes_hides(int row)
{
        return compositor_scenes_shown() && row >= 0 && row < COMPOSITOR_ROWS && compositor.layer[row] != WINDOW_LAYER_BACKGROUND &&
               !(compositor.asks[row] & WINDOW_KEYBOARD) && compositor_screen_of(row) == compositor.scenes.screen;
}

// Whether a point is the overview's while it is drawn: on its screen and not on the band, so no window under it takes it.
static int compositor_scenes_point(int x, int y)
{
        unsigned int count = 0;
        const int (*screens)[4] = compositor_screens(&count);
        int screen = compositor.scenes.screen;

        return compositor_scenes_shown() && screen >= 0 && (unsigned int)screen < count && x >= screens[screen][0] && y >= screens[screen][1] &&
               x < screens[screen][0] + screens[screen][2] && y < screens[screen][1] + screens[screen][3] && compositor_band_hit(x, y) == TASKBAR_HIT_NONE;
}

/*
        A window dragged by its title to the band's edge opens the overview on the screen there (auto_opened), while the taskbar's Scenes
        are on (taskbar scenes, off as it comes): a Scene card under the hand
        is lit as the drop's, and the window let go over it goes to that Scene ("+" makes it a Scene of its own); let go anywhere else, the
        drag ends as it would have and the overview shuts. True while the hand is over the overview, so the snap's preview is not shown.
*/
static int compositor_scenes_drag_motion(int row, int x, int y)
{
        unsigned int count = 0, pos = taskbar_position();
        const int (*screens)[4] = compositor_screens(&count);
        int screen, scale, zone, near, drop;

        if (!taskbar_scenes_on() || row < 0 || row >= COMPOSITOR_ROWS || compositor.fullscreen[row] || compositor_row_space_exempt(row) || !count)
                return 0;
        screen = compositor_screen_at(screens, count, x, y);
        screen = screen < 0 ? compositor_screen_of(row) : screen;
        if (screen < 0 || (unsigned int)screen >= count)
                return 0;
        scale = compositor_output_scale(screen) > 0 ? compositor_output_scale(screen) : compositor.scale;
        zone = taskbar_thick(scale) + 12 * scale / 100;
        near = pos == TASKBAR_TOP ? y <= screens[screen][1] + zone : pos == TASKBAR_LEFT ? x <= screens[screen][0] + zone
               : pos == TASKBAR_RIGHT ? x >= screens[screen][0] + screens[screen][2] - zone : y >= screens[screen][1] + screens[screen][3] - zone;
        if (!compositor.scenes.open && near)
                compositor_scenes_open(screen), compositor_scenes_kept.auto_opened = 1, compositor_scenes_relayout();
        if (!compositor.scenes.open || !compositor_scenes_kept.auto_opened)
                return 0;
        drop = compositor_scenes_card_at(x, y);
        if (drop >= 0 && (unsigned int)drop + 1 < compositor.scenes.cards)
        {
                struct compositor_space *sp = compositor_space_at(compositor.scenes.screen, drop);
                if (!sp || sp->kind != COMPOSITOR_SPACE_DESKTOP)
                        drop = COMPOSITOR_NONE;
        }
        if (drop != compositor_scenes_kept.drop_card)
                compositor_scenes_kept.drop_card = drop, compositor_scenes_damage();
        return compositor_scenes_point(x, y);
}

// The dragged window let go: on a Scene card it goes to that Scene. The overview the drag opened shuts. True when it moved.
static int compositor_scenes_drag_drop(int row, int x, int y)
{
        int moved;

        if (!compositor.scenes.open || !compositor_scenes_kept.auto_opened)
                return 0;
        moved = compositor_scenes_drop(row, x, y);
        compositor_scenes_close();
        return moved;
}

// The wallpaper's miniature for a card of w by h of the screen s: each pixel the mean of up to 4 by 4 of the wallpaper's under
// it. Made when the wallpaper, its turn, the screen or the card's size changes, and kept; 0 with no wallpaper kept.
static const unsigned int *compositor_scenes_wall_of(const int s[4], int w, int h)
{
        unsigned long pitch_w = compositor_whole_lines(w), bytes = pitch_w * (unsigned long)h * 4; // its rows as a miniature's are (compositor_wall_mini)

        if (!compositor_wall || w <= 0 || h <= 0 || s[2] <= 0 || s[3] <= 0 || s[0] < 0 || s[1] < 0 || s[0] + s[2] > compositor_wall_w ||
            s[1] + s[3] > compositor_wall_h)
                return 0;
        if (compositor_scenes_kept.wall && compositor_scenes_kept.wall_of == compositor_wall && compositor_scenes_kept.wall_gen == compositor_wall_gen &&
            compositor_scenes_kept.wall_turn == compositor_wall_turn &&
            compositor_scenes_kept.wall_w == w && compositor_scenes_kept.wall_h == h && !memory_compare(compositor_scenes_kept.wall_screen, s, 4 * sizeof(int)))
                return compositor_scenes_kept.wall;
        if (compositor_scenes_kept.wall_bytes < bytes)
        {
                void *p = compositor_scenes_kept.wall;

                if (!mem_buf_grow(&p, &compositor_scenes_kept.wall_bytes, bytes, MEM_BUF_GPU_FORGET))
                        return compositor_scenes_kept.wall = 0, compositor_scenes_kept.wall_bytes = 0, (const unsigned int *)0;
                compositor_scenes_kept.wall = (unsigned int *)p;
        }
        if (s[2] >= w * 2 && s[3] >= h * 2)
        {
                int pitch = s[2] / 2, sw = pitch, sh = s[3] / 2;
                unsigned long hbytes = (unsigned long)pitch * (unsigned long)sh * 4;

                if (compositor_scenes_kept.wall_half_bytes < hbytes)
                {
                        void *p = compositor_scenes_kept.wall_half;

                        if (!mem_buf_grow(&p, &compositor_scenes_kept.wall_half_bytes, hbytes, 0))
                                return compositor_scenes_kept.wall_half = 0, compositor_scenes_kept.wall_half_bytes = 0, (const unsigned int *)0;
                        compositor_scenes_kept.wall_half = (unsigned int *)p;
                }
                memory_halve_u32(compositor_scenes_kept.wall_half, (positive)pitch,
                                 compositor_wall + (long)s[1] * compositor_wall_pitch + s[0], (positive)compositor_wall_pitch,
                                 (positive)sw, (positive)sh);
                while (sw >= w * 2 && sh >= h * 2)
                {
                        sw /= 2, sh /= 2;
                        memory_halve_u32(compositor_scenes_kept.wall_half, (positive)pitch,
                                         compositor_scenes_kept.wall_half, (positive)pitch, (positive)sw, (positive)sh);
                }
                memory_resample_u32_rect(compositor_scenes_kept.wall, (positive)pitch_w, (positive)w, (positive)h,
                                         compositor_scenes_kept.wall_half, (positive)pitch, (positive)sw, (positive)sh,
                                         (positive)w, (positive)h, 0, 0);
        }
        else
        {
                memory_resample_u32_rect(compositor_scenes_kept.wall, (positive)pitch_w, (positive)w, (positive)h,
                                         compositor_wall + (long)s[1] * compositor_wall_pitch + s[0], (positive)compositor_wall_pitch,
                                         (positive)s[2], (positive)s[3], (positive)w, (positive)h, 0, 0);
        }
        compositor_scenes_kept.wall_of = compositor_wall, compositor_scenes_kept.wall_gen = compositor_wall_gen, compositor_scenes_kept.wall_turn = compositor_wall_turn;
        compositor_scenes_kept.wall_w = w, compositor_scenes_kept.wall_h = h;
        memory_copy(compositor_scenes_kept.wall_screen, s, 4 * sizeof(int));
        return compositor_scenes_kept.wall;
}

// A frame cut to clip (x0, y0, x1, y1): its rect, its picture's part (a scaled frame's source cut by the same share) and the card's
// address with it; a corner cut through is square. False when nothing of it is in the clip.
static int compositor_scenes_cut(struct compositor_frame *f, const int clip[4])
{
        int x0 = f->x > clip[0] ? f->x : clip[0], y0 = f->y > clip[1] ? f->y : clip[1];
        int x1 = f->x + f->width < clip[2] ? f->x + f->width : clip[2], y1 = f->y + f->height < clip[3] ? f->y + f->height : clip[3];
        long long sw = f->source_w > 0 ? f->source_w : f->width, sh = f->source_h > 0 ? f->source_h : f->height, px0, py0, px1, py1;

        if (x1 <= x0 || y1 <= y0 || f->width <= 0 || f->height <= 0)
                return 0;
        if (x0 == f->x && y0 == f->y && x1 == f->x + f->width && y1 == f->y + f->height)
                return 1;
        px0 = (long long)(x0 - f->x) * sw / f->width, py0 = (long long)(y0 - f->y) * sh / f->height;
        px1 = ((long long)(x1 - f->x) * sw + f->width - 1) / f->width, py1 = ((long long)(y1 - f->y) * sh + f->height - 1) / f->height;
        px1 = px1 > sw ? sw : px1 <= px0 ? px0 + 1 : px1, py1 = py1 > sh ? sh : py1 <= py0 ? py0 + 1 : py1;
        if (f->pixels)
        {
                f->pixels += py0 * (long long)f->pitch + px0;
                if (f->gpu_base)
                        f->gpu_base += 4ull * (positive)(py0 * (long long)f->pitch + px0);
        }
        f->square |= (x0 > f->x || y0 > f->y ? 1 : 0) | (x1 < f->x + f->width || y0 > f->y ? 2 : 0) | (x0 > f->x || y1 < f->y + f->height ? 4 : 0) |
                     (x1 < f->x + f->width || y1 < f->y + f->height ? 8 : 0);
        f->x = x0, f->y = y0, f->width = x1 - x0, f->height = y1 - y0;
        f->source_w = (int)(px1 - px0), f->source_h = (int)(py1 - py0);
        return 1;
}

// A window's frames (its own, then its layers) moved from the rect `from` to `to` and each scaled from its picture by the same
// share, then cut to clip. The window's own keeps its corners (radius, in device pixels) and its line (line, 0 for none); a frame
// left with no area is dropped. Answers how many are left, in place.
static unsigned int compositor_scenes_put(struct compositor_frame *span, unsigned int count, const int from[4], const int to[4], const int clip[4],
                                          int radius, int line)
{
        unsigned int kept = 0;

        if (from[2] <= 0 || from[3] <= 0)
                return 0;
        for (unsigned int at = 0; at < count; at++)
        {
                struct compositor_frame f = span[at];
                int row = f.row_plus1 - 1;
                long long fx0 = f.x - from[0], fy0 = f.y - from[1];
                int x0 = to[0] + (int)(fx0 * to[2] / from[2]), y0 = to[1] + (int)(fy0 * to[3] / from[3]);
                int x1 = to[0] + (int)((fx0 + f.width) * to[2] / from[2]), y1 = to[1] + (int)((fy0 + f.height) * to[3] / from[3]);

                if (!f.source_w || !f.source_h)
                        f.source_w = f.width, f.source_h = f.height;
                f.x = x0, f.y = y0, f.width = x1 - x0, f.height = y1 - y0;
                // A client's tiled picture is scaled by the card from its descriptor whole (compositor_gpu_scale_frames): one the clip cuts is
                // drawn from the row's own picture instead, which the card brings up to date from it first (one read of the client's).
                if (f.tiled_kind && (x0 < clip[0] || y0 < clip[1] || x1 > clip[2] || y1 > clip[3]))
                {
                        if (row >= 0)
                                compositor_wl_straight_settle(row, 0, (long)compositor.h[row]);
                        f.tiled_kind = 0;
                }
                if (f.glass_under)
                {
                        if (row >= 0)
                                compositor_glass_settle(row);
                        f.glass_under = f.glass_over = 0;
                        f.glass_over_pitch = 0;
                }
                f.runs = 0;
                f.close = f.minimize = 0, f.lit = 0, f.row_plus1 = 0, f.layer = 1;
                f.preview[2] = f.preview[3] = 0, f.preview_under = 0, f.mark[2] = f.mark[3] = 0;
                if (!at)
                        f.radius = radius, f.line = line, f.square = 0, f.edge = compositor_line_unlit();
                if (f.width <= 0 || f.height <= 0 || (f.pitch && f.pitch < (unsigned long)f.source_w) || !compositor_scenes_cut(&f, clip))
                        continue;
                span[kept++] = f;
        }
        return kept;
}

// Whether the card scales a client's tiled picture in place, from its descriptor (gpu.c's op 8 scale bit and its self-test).
static int compositor_scenes_tiled_scales(void)
{
#ifdef MOONWATER_GPU_C
        return gpu_scaled_ready();
#else
        return 0;
#endif
}

// Room for a window and as many layers as a window may have (wayland.c's WAYLAND_LAYERS) at frames[at].
#define COMPOSITOR_SCENES_LAYERS 8

// A window's own frame and its layers where it is, at frames[at]: answers how many.
static unsigned int compositor_scenes_own(int row, struct compositor_frame *frames, unsigned int *rows, unsigned int at, unsigned int room)
{
        if (at + 1 > room)
                return 0;
        compositor_row_prepare(row);
        compositor_frame_of(row, &frames[at]);
        rows[at] = (unsigned int)row;
        // A client's tiled picture is scaled by the card from its descriptor where the card can (gpu_scaled_ready); where it cannot, the
        // overview draws the row's own picture, which the card brings up to date from it first (one read of the client's).
        if (frames[at].tiled_kind && !compositor_scenes_tiled_scales())
                compositor_wl_straight_settle(row, 0, (long)compositor.h[row]), frames[at].tiled_kind = 0;
        return 1 + (at + 1 + COMPOSITOR_SCENES_LAYERS <= room ? compositor_wl_layers_frames(row, frames, rows, at + 1) : 0);
}

// A rect of the screen s mapped into the card c.
static void compositor_scenes_in_card(const int s[4], const int c[4], const int r[4], int out[4])
{
        long long x0 = c[0] + (long long)(r[0] - s[0]) * c[2] / s[2], y0 = c[1] + (long long)(r[1] - s[1]) * c[3] / s[3];
        long long x1 = c[0] + (long long)(r[0] + r[2] - s[0]) * c[2] / s[2], y1 = c[1] + (long long)(r[1] + r[3] - s[1]) * c[3] / s[3];

        out[0] = (int)x0, out[1] = (int)y0, out[2] = (int)(x1 - x0), out[3] = (int)(y1 - y0);
}

// A plain frame of the overview's own (a card's ground, the "+"), at frames[at] if there is room: answers how many (0 or 1).
static unsigned int compositor_scenes_plain(struct compositor_frame *frames, unsigned int *rows, unsigned int at, unsigned int room, unsigned int filler,
                                            const int r[4], const int clip[4], int scale)
{
        struct compositor_frame *f = &frames[at];

        if (at >= room)
                return 0;
        memory_zero(f, sizeof(*f));
        f->x = r[0], f->y = r[1], f->width = r[2], f->height = r[3], f->scale = scale, f->layer = 1;
        rows[at] = filler;
        return compositor_scenes_cut(f, clip) ? 1 : 0;
}

// Words as a plate w by h at the most (taskbar_scenes_title, the kit's painter), kept in kept: made when the words, the size or the inks
// change. Answers the plate's width, 0 for none.
static int compositor_scenes_plate_of(struct compositor_scenes_plate *kept, const char *words, int w, int h, int screen)
{
        unsigned long bytes = compositor_whole_lines(w) * (unsigned long)h * 4;
        unsigned int ink = compositor_ink_role(UI_ON_SURFACE) & 0xffffffu, ground = compositor_ink_role(UI_SURFACE_HIGH) & 0xffffffu;
        struct taskbar_view view;
        char said[WINDOWS_TITLE];

        if (w <= 0 || h <= 0 || !words || !words[0])
                return 0;
        memory_zero(said, sizeof(said)), string_copy_bounded((p8 *)said, (string_address)words, sizeof(said));
        if (kept->pixels && kept->w == w && kept->h == h && kept->ink == ink && kept->ground == ground && !memory_compare(kept->of, said, sizeof(said)))
                return kept->plate;
        if (kept->bytes < bytes)
        {
                void *p = kept->pixels;

                if (!mem_buf_grow(&p, &kept->bytes, bytes, MEM_BUF_GPU_FORGET))
                        return kept->pixels = 0, kept->bytes = 0, 0;
                kept->pixels = (unsigned int *)p;
        }
        view = compositor_taskbar_view_for(compositor_bands() > 1 ? screen : 0);
        kept->plate = taskbar_scenes_title(&view, kept->pixels, compositor_whole_lines(w), w, h, said, ink, ground);
        kept->w = w, kept->h = h, kept->ink = ink, kept->ground = ground;
        memory_copy(kept->of, said, sizeof(said));
        return kept->plate;
}

// The title of a window as a plate (compositor_scenes_plate_of).
static int compositor_scenes_title_of(int row, int w, int h, int screen)
{
        return row >= 0 && row < COMPOSITOR_ROWS ? compositor_scenes_plate_of(&compositor_scenes_kept.title, compositor.title[row], w, h, screen) : 0;
}

// The brush's picture side across in its state (0 at rest, 1 lifted, 2 lifted with the keys): the kit's glass mark with its symbol
// (ui_brush_mark_card_draw), the three made when the side, the scale or the look changes and kept one under the other. 0 with no memory.
static const unsigned int *compositor_scenes_brush_pixels(int side, int scale, int state)
{
        struct windows *table = compositor.table;
        unsigned int themed = table && table->themed, theme = themed ? table->theme : UI_THEME_LIGHT, accent = themed ? table->accent : UI_ACCENT_STANDARD;
        unsigned long pitch = compositor_whole_lines(side), bytes = pitch * (unsigned long)side * 3 * 4;

        if (side <= 0 || state < 0 || state > 2)
                return 0;
        if (!compositor_scenes_kept.brush || compositor_scenes_kept.brush_side != side || compositor_scenes_kept.brush_scale != scale ||
            compositor_scenes_kept.brush_theme != theme || compositor_scenes_kept.brush_accent != accent)
        {
                void *p = compositor_scenes_kept.brush;

                if (compositor_scenes_kept.brush_bytes < bytes && !mem_buf_grow(&p, &compositor_scenes_kept.brush_bytes, bytes, MEM_BUF_GPU_FORGET))
                        return compositor_scenes_kept.brush = 0, compositor_scenes_kept.brush_bytes = 0, (const unsigned int *)0;
                compositor_scenes_kept.brush = (unsigned int *)p;
                for (int k = 0; k < 3; k++)
                        ui_brush_mark_card_draw(compositor_scenes_kept.brush + (unsigned long)k * pitch * (unsigned long)side, pitch, side, scale, theme, accent,
                                                k > 0, k == 2);
                compositor_scenes_kept.brush_side = side, compositor_scenes_kept.brush_scale = scale;
                compositor_scenes_kept.brush_theme = theme, compositor_scenes_kept.brush_accent = accent;
        }
        return compositor_scenes_kept.brush + (unsigned long)state * pitch * (unsigned long)side;
}

// Card i where it is drawn: its rect in the strip, lifted above the screen's top by the share not shown.
static void compositor_scenes_card_shown(unsigned int i, const int s[4], int gap, b64 t, int out[4])
{
        const int *c = compositor.scenes.card[i];
        long long lift = (long long)(c[1] + c[3] + gap - s[1]);

        memory_copy(out, c, 4 * sizeof(int));
        out[1] -= (int)((lift * (UI_ONE - t)) >> UI_Q);
}

static const unsigned int *compositor_wall_card(const struct compositor_space *sp, const int s[4], int w, int h); // wallpaper.c

// The overview's frames at frames[at], the rows' in rows (room of each at the most): the current Scene's windows at their
// rects, then the strip, a card a Scene with its windows on the wallpaper's miniature, and the "+" card. Answers how many.
static unsigned int compositor_scenes_frames(struct compositor_frame *frames, unsigned int *rows, unsigned int at, unsigned int room)
{
        unsigned int count = 0, start = at, filler, (*span)[2] = compositor_scenes_kept.span;
        const int (*screens)[4] = compositor_screens(&count);
        int screen = compositor.scenes.screen, scale, radius, line, s[4], clip[4], gap = compositor_scenes_gap();
        struct compositor_space *active;
        const unsigned int *wall = 0;
        b64 t = compositor_scenes_t();
        unsigned int accent = compositor_ink_role(UI_ACCENT_BRIGHT) & 0xffffffu;
        // The window the hand has: a miniature picked up in the overview, or a window dragged by its title to the band, which opened it.
        int dragged = compositor.scenes.open && compositor_scenes_kept.auto_opened && compositor.drag >= 0 && compositor.drag < COMPOSITOR_ROWS;
        int held = compositor.scenes.open && compositor_scenes_kept.held ? compositor.scenes.press_row : dragged ? compositor.drag : COMPOSITOR_NONE, lit_w;

        if (compositor.mobile)
                return compositor_mobile_frames(frames, rows, at, room);
        if (screen < 0 || (unsigned int)screen >= count || !compositor.row_space)
                return 0;
        memory_copy(s, screens[screen], sizeof(s));
        if (s[2] <= 0 || s[3] <= 0)
                return 0;
        clip[0] = s[0], clip[1] = s[1], clip[2] = s[0] + s[2], clip[3] = s[1] + s[3];
        scale = compositor_output_scale(screen) > 0 ? compositor_output_scale(screen) : compositor.scale;
        radius = UI_RADIUS * scale / 100, line = compositor_line_px(scale), lit_w = 2 * compositor_lit_px(scale);
        filler = compositor.scenes.windows ? (unsigned int)compositor.scenes.row[0] : 0;
        active = compositor_space_at(screen, compositor_spaces_active_index(screen));
        // The desktop under the overview is dimmed by the share shown: the scene's tint over the room (the band keeps its look), which
        // compositor_preview_lift takes to its own frame, and every frame after this one is drawn again over it, so the ground alone is dimmed.
        if (t > 0 && at < room && compositor_scenes_kept.room[2] > 0 && compositor_scenes_kept.room[3] > 0)
        {
                struct compositor_frame *dim = &frames[at];

                memory_zero(dim, sizeof(*dim));
                dim->scale = scale, dim->layer = 1;
                memory_copy(dim->preview, compositor_scenes_kept.room, sizeof(dim->preview));
                dim->preview_ink = (unsigned int)((COMPOSITOR_SCENES_DIM * t) >> UI_Q) << 24;
                rows[at++] = filler;
        }
        // The current Scene's windows in the stack's order, each its own frames where it is (moved after the strip has its copies of them).
        for (unsigned int i = 0; i < compositor.scenes.windows; i++)
                span[i][0] = span[i][1] = 0;
        for (unsigned int k = 0; k < compositor.stacked; k++)
                for (unsigned int i = 0; i < compositor.scenes.windows; i++)
                        if ((unsigned int)compositor.scenes.row[i] == compositor.stack[k] && compositor_scenes_member(compositor.scenes.row[i]))
                        {
                                span[i][0] = at;
                                at += compositor_scenes_own(compositor.scenes.row[i], frames, rows, at, room);
                                span[i][1] = at;
                        }
        // The strip: each Scene's card, its ground its wallpaper's miniature (a fullscreen Scene's black), its windows over it.
        for (unsigned int card = 0; card + 1 < compositor.scenes.cards; card++)
        {
                int c[4];
                struct compositor_space *sp = compositor_space_at(screen, (int)card);
                int cut[4];

                compositor_scenes_card_shown(card, s, gap, t, c);
                cut[0] = c[0], cut[1] = c[1], cut[2] = c[0] + c[2], cut[3] = c[1] + c[3];

                if (!sp || !compositor_scenes_plain(frames, rows, at, room, filler, c, clip, scale))
                        continue;
                wall = sp->kind != COMPOSITOR_SPACE_FULLSCREEN ? compositor_wall_card(sp, s, c[2], c[3]) : 0; // the Scene's own (wallpaper.c)
                if (wall)
                        frames[at].pixels = wall + (unsigned long)(frames[at].y - c[1]) * compositor_whole_lines(c[2]) + (frames[at].x - c[0]),
                        frames[at].pitch = compositor_whole_lines(c[2]);
                else
                        frames[at].fill = sp->kind == COMPOSITOR_SPACE_FULLSCREEN ? 0xff000000u : compositor_ground | 0xff000000u;
                frames[at].radius = radius, frames[at].line = line;
                frames[at].edge = active && sp->id == active->id ? accent : compositor_line_unlit();
                // Under the hand the card's ring is lit (in the accent when a window would be dropped on it), and a Scene that can be taken
                // away has the close button over its corner.
                if (compositor.scenes.open && (compositor_scenes_kept.drop_card == (int)card || compositor_scenes_kept.hover_card == (int)card))
                {
                        frames[at].lit = COMPOSITOR_LIT_ALL, frames[at].lit_w = lit_w;
                        frames[at].lit_ink = compositor_scenes_kept.drop_card == (int)card ? accent : COMPOSITOR_INK_LINE_HOVER;
                }
                if (compositor.scenes.open && compositor_scenes_kept.hover_card == (int)card && held == COMPOSITOR_NONE &&
                    compositor_scenes_card_close((int)card, &(int){0}, &(int){0}, &(int){0}))
                        frames[at].close = 1;
                at++;
                cut[0] = cut[0] > clip[0] ? cut[0] : clip[0], cut[1] = cut[1] > clip[1] ? cut[1] : clip[1];
                cut[2] = cut[2] < clip[2] ? cut[2] : clip[2], cut[3] = cut[3] < clip[3] ? cut[3] : clip[3];
                for (unsigned int k = 0; k < compositor.stacked && at < room; k++)
                {
                        int row = (int)compositor.stack[k], from[4], to[4];
                        unsigned int own = at, made = 0;

                        if (!compositor_scenes_member(row) || compositor.row_space[row] != sp->id)
                                continue;
                        // A window of the current Scene is copied from its frames above, which are still where it is.
                        for (unsigned int i = 0; i < compositor.scenes.windows && !made; i++)
                                if (compositor.scenes.row[i] == row && span[i][1] > span[i][0] && at + (span[i][1] - span[i][0]) <= room)
                                {
                                        memory_copy(&frames[at], &frames[span[i][0]], (positive)(span[i][1] - span[i][0]) * sizeof(frames[0]));
                                        memory_copy(&rows[at], &rows[span[i][0]], (positive)(span[i][1] - span[i][0]) * sizeof(rows[0]));
                                        made = span[i][1] - span[i][0];
                                }
                        if (!made && !(active && sp->id == active->id))
                                made = compositor_scenes_own(row, frames, rows, at, room);
                        if (!made)
                                continue;
                        from[0] = frames[own].x, from[1] = frames[own].y, from[2] = frames[own].width, from[3] = frames[own].height;
                        compositor_scenes_in_card(s, c, from, to);
                        at = own + compositor_scenes_put(&frames[own], made, from, to, cut, radius * c[2] / s[2], 0);
                }
                // Its brush over the foot's corner, over its windows: the glass mark blended over the picture, lifted under the hand or with
                // the keys, and lifted all the way open, its name beside it inward along the foot on a plate as a window's title is.
                int b[4], lifted = compositor.scenes.open && (compositor_scenes_kept.hover_brush == (int)card || compositor_scenes_kept.key_brush == (int)card);

                if (compositor_scenes_brush((int)card, c, scale, b) && compositor_scenes_plain(frames, rows, at, room, filler, b, clip, scale))
                {
                        const unsigned int *px = compositor_scenes_brush_pixels(b[2], scale, !lifted ? 0 : compositor_scenes_kept.key_brush == (int)card ? 2 : 1);

                        if (px)
                        {
                                frames[at].pixels = px + (unsigned long)(frames[at].y - b[1]) * compositor_whole_lines(b[2]) + (frames[at].x - b[0]);
                                frames[at].pitch = compositor_whole_lines(b[2]), frames[at].blend = 1;
                                at++;
                        }
                        // The name stays inside its own card: the room from the brush to the card's start edge, less the brush's own inset,
                        // and the kit's painter ends it with an ellipsis where it is longer.
                        int inset = c[1] + c[3] - (b[1] + b[3]); // the brush's own, from the card's foot
                        int roomy = language_rtl() ? c[0] + c[2] - inset - (b[0] + b[2] + gap / 2) : b[0] - gap / 2 - (c[0] + inset);
                        int plate = lifted && t == UI_ONE && roomy > b[3] ? compositor_scenes_plate_of(&compositor_scenes_kept.tip, ui_brush_name(), roomy, b[3], screen) : 0;
                        int tip[4] = {language_rtl() ? b[0] + b[2] + gap / 2 : b[0] - gap / 2 - plate, b[1], plate, b[3]};

                        if (plate > 0 && compositor_scenes_plain(frames, rows, at, room, filler, tip, clip, scale))
                        {
                                frames[at].pixels = compositor_scenes_kept.tip.pixels + (unsigned long)(frames[at].y - tip[1]) * compositor_whole_lines(roomy) +
                                                    (frames[at].x - tip[0]);
                                frames[at].pitch = compositor_whole_lines(roomy), frames[at].radius = b[3] / 2;
                                at++;
                        }
                }
        }
        // The "+" card: a plate of the kit's surface with a line, and a plus in its middle.
        int plus[4];

        if (compositor.scenes.cards)
                compositor_scenes_card_shown(compositor.scenes.cards - 1, s, gap, t, plus);
        if (compositor.scenes.cards && compositor_scenes_plain(frames, rows, at, room, filler, plus, clip, scale))
        {
                const int *c = plus;
                int arm = (c[2] < c[3] ? c[2] : c[3]) / 4, bar = compositor_px1(2 * scale), cx = c[0] + c[2] / 2, cy = c[1] + c[3] / 2;
                int across[4] = {cx - arm, cy - bar / 2, 2 * arm, bar}, down[4] = {cx - bar / 2, cy - arm, bar, 2 * arm};
                unsigned int ink = compositor_ink_role(UI_ON_SURFACE_VARIANT) | 0xff000000u;
                int lit = compositor.scenes.open && (compositor_scenes_kept.drop_card == (int)compositor.scenes.cards - 1 ||
                                                     compositor_scenes_kept.hover_card == (int)compositor.scenes.cards - 1);

                frames[at].fill = compositor_ink_role(UI_SURFACE_CONTAINER) | 0xff000000u;
                frames[at].radius = radius, frames[at].line = line, frames[at].edge = compositor_line_unlit();
                if (lit)
                        frames[at].lit = COMPOSITOR_LIT_ALL, frames[at].lit_w = lit_w,
                        frames[at].lit_ink = compositor_scenes_kept.drop_card == (int)compositor.scenes.cards - 1 ? accent : COMPOSITOR_INK_LINE_HOVER;
                at++;
                if (compositor_scenes_plain(frames, rows, at, room, filler, across, clip, scale))
                        frames[at++].fill = ink;
                if (compositor_scenes_plain(frames, rows, at, room, filler, down, clip, scale))
                        frames[at++].fill = ink;
        }
        // A held miniature follows the hand, over everything of the overview, from where it was pressed (its rect, or its card's miniature),
        // its ring lit; the window's place in the grid is left empty under it.
        if (held != COMPOSITOR_NONE && at < room)
        {
                unsigned int own = at, made = 0;
                int from[4], to[4], press_card = dragged ? -1 : compositor_scenes_card_at(compositor.scenes.press_x, compositor.scenes.press_y), big = -1;

                for (unsigned int i = 0; i < compositor.scenes.windows; i++)
                        if (compositor.scenes.row[i] == held)
                                big = (int)i;
                if (big >= 0 && span[big][1] > span[big][0] && at + (span[big][1] - span[big][0]) <= room)
                {
                        made = span[big][1] - span[big][0];
                        memory_copy(&frames[at], &frames[span[big][0]], (positive)made * sizeof(frames[0]));
                        memory_copy(&rows[at], &rows[span[big][0]], (positive)made * sizeof(rows[0]));
                }
                else if (big < 0 || press_card >= 0)
                        made = compositor_scenes_own(held, frames, rows, at, room);
                if (made)
                {
                        from[0] = frames[own].x, from[1] = frames[own].y, from[2] = frames[own].width, from[3] = frames[own].height;
                        if (press_card >= 0)
                        {
                                int r[4] = {compositor.x[held], compositor.y[held], (int)compositor.w[held], (int)compositor.h[held]};

                                compositor_scenes_in_card(s, compositor.scenes.card[press_card], r, to);
                                to[0] += compositor.pointer_x - compositor.scenes.press_x, to[1] += compositor.pointer_y - compositor.scenes.press_y;
                        }
                        else
                        {
                                // At a Scene card's scale, as it will be in the card it is dropped on: the screen and the cards one measure,
                                // so where it lands is seen. The point the hand holds stays under it: the press's place in its rect, or for
                                // a window dragged by its title, the hand's place on the window.
                                int r[4] = {compositor.x[held], compositor.y[held], (int)compositor.w[held], (int)compositor.h[held]};
                                int card = compositor_spaces_active_index(screen), grab[4];
                                long long fx, fy;

                                if (dragged || big < 0)
                                        memory_copy(grab, r, sizeof(grab));
                                else
                                        memory_copy(grab, compositor.scenes.rect[big], sizeof(grab));
                                fx = grab[2] > 0 ? ((long long)((dragged ? compositor.pointer_x : compositor.scenes.press_x) - grab[0]) << 16) / grab[2] : 0;
                                fy = grab[3] > 0 ? ((long long)((dragged ? compositor.pointer_y : compositor.scenes.press_y) - grab[1]) << 16) / grab[3] : 0;
                                card = card >= 0 && (unsigned int)card + 1 < compositor.scenes.cards ? card : 0;
                                compositor_scenes_in_card(s, compositor.scenes.card[card], r, to);
                                to[0] = compositor.pointer_x - (int)((fx * to[2]) >> 16), to[1] = compositor.pointer_y - (int)((fy * to[3]) >> 16);
                        }
                        made = compositor_scenes_put(&frames[own], made, from, to, clip, press_card >= 0 ? 0 : radius, press_card >= 0 ? 0 : line);
                        if (made)
                                frames[own].lit = COMPOSITOR_LIT_ALL, frames[own].lit_ink = accent, frames[own].lit_w = lit_w;
                        at = own + made;
                }
                if (big >= 0 && press_card < 0)
                        for (unsigned int k = span[big][0]; k < span[big][1]; k++)
                                memory_zero(&frames[k], sizeof(frames[0])), frames[k].layer = 1, frames[k].scale = scale;
        }
        // The current Scene's windows moved to their rects, in place. A frame dropped (no area left) leaves the window's others moved
        // down over it, and a frame of nothing at the span's end.
        for (unsigned int i = 0; i < compositor.scenes.windows; i++)
        {
                unsigned int made = span[i][1] - span[i][0], left;
                const struct compositor_frame *own = &frames[span[i][0]];
                int from[4], to[4];

                if (!made)
                        continue;
                // From where it is, at its own corners and line, to its rect at the overview's, by the share shown.
                from[0] = own->x, from[1] = own->y, from[2] = own->width, from[3] = own->height;
                canvas_tween_rect(to, from, compositor.scenes.rect[i], t);
                if (!own->pixels && !own->fill)
                        continue; // the held one's place, left empty above
                left = compositor_scenes_put(&frames[span[i][0]], made, from, to, clip, canvas_tween_lerp(compositor_radius(own), radius, t),
                                             canvas_tween_lerp(own->line, line, t));
                // The window under the hand has its ring lit in the accent.
                if (left && compositor.scenes.open && compositor.scenes.row[i] == compositor_scenes_kept.hover_row && held == COMPOSITOR_NONE)
                        frames[span[i][0]].lit = COMPOSITOR_LIT_ALL, frames[span[i][0]].lit_ink = accent, frames[span[i][0]].lit_w = lit_w;
                for (unsigned int k = left; k < made; k++)
                        memory_zero(&frames[span[i][0] + k], sizeof(frames[0])), frames[span[i][0] + k].layer = 1, frames[span[i][0] + k].scale = scale;
        }
        // The title of the window under the hand, on a plate under its rect, once the overview is all the way open.
        if (compositor.scenes.open && t == UI_ONE && held == COMPOSITOR_NONE && compositor_scenes_kept.hover_row != COMPOSITOR_NONE && at < room)
                for (unsigned int i = 0; i < compositor.scenes.windows; i++)
                        if (compositor.scenes.row[i] == compositor_scenes_kept.hover_row)
                        {
                                const int *r = compositor.scenes.rect[i];
                                int h = compositor_scenes_title_h(scale), w = r[2] + 2 * gap < s[2] ? r[2] + 2 * gap : s[2], place[4];
                                int plate = compositor_scenes_title_of(compositor.scenes.row[i], w, h, screen);

                                if (plate <= 0)
                                        break;
                                place[0] = r[0] + r[2] / 2 - plate / 2, place[1] = r[1] + r[3] + gap / 2, place[2] = plate, place[3] = h;
                                if (place[1] + h > s[1] + s[3])
                                        place[1] = r[1] + r[3] - h - gap / 2; // no room under it: over its foot
                                place[0] = place[0] < s[0] ? s[0] : place[0] + plate > s[0] + s[2] ? s[0] + s[2] - plate : place[0];
                                if (compositor_scenes_plain(frames, rows, at, room, filler, place, clip, scale))
                                {
                                        frames[at].pixels = compositor_scenes_kept.title.pixels + (unsigned long)(frames[at].y - place[1]) * compositor_whole_lines(w) + (frames[at].x - place[0]);
                                        frames[at].pitch = compositor_whole_lines(w), frames[at].radius = h / 2;
                                        at++;
                                }
                                break;
                        }
        return at - start;
}

// A window's new picture while the overview is drawn: where the overview draws it is drawn again (its card, and its rect in the
// current Scene), and not its own place, where it is not drawn. True when the overview draws the row or hides it.
static int compositor_scenes_took(int row)
{
        unsigned int count = 0;
        const int (*screens)[4] = compositor_screens(&count);
        int screen = compositor.scenes.screen;

        if (compositor.mobile)
                return compositor_mobile_drew(row);
        if (!compositor_scenes_shown() || row < 0 || row >= COMPOSITOR_ROWS || screen < 0 || (unsigned int)screen >= count)
                return 0;
        for (unsigned int i = 0; i < compositor.scenes.windows; i++)
                if (compositor.scenes.row[i] == row)
                {
                        const int *r = compositor.scenes.rect[i];

                        // A new size is a new aspect: the Scene is laid out again (and all of it drawn).
                        if ((int)compositor.w[row] != compositor_scenes_kept.size[i][0] || (int)compositor.h[row] != compositor_scenes_kept.size[i][1])
                                return compositor_scenes_relayout(), compositor_scenes_damage(), 1;
                        // with its line and a lit ring round it, and the title under it
                        compositor_damage(r[0] - 8 - compositor_scenes_gap(), r[1] - 8, r[2] + 16 + 2 * compositor_scenes_gap(),
                                          r[3] + 16 + compositor_scenes_gap() + compositor_scenes_title_h(compositor.scale * 2));
                }
        if (compositor_scenes_member(row))
                for (unsigned int card = 0; card + 1 < compositor.scenes.cards; card++)
                        if (compositor_scenes_sid((int)card) == compositor.row_space[row])
                        {
                                const int *c = compositor.scenes.card[card];

                                compositor_damage(c[0], c[1], c[2], c[3]);
                                return 1;
                        }
        return compositor_scenes_hides(row);
}

// The spring a step to its end (open or shut) over the time since its last step, in steps of a millisecond, at the kit's pace; a drag
// holds it where the hand is. A share that moves draws the overview again, and so does each pass while it is still on its way.
static void compositor_scenes_step(positive now)
{
        b64 goal = compositor.scenes.open ? COMPOSITOR_SCENES_FULL : 0, was = compositor_scenes_kept.shown;
        positive gone;
        b64 left;

        if (compositor.scenes.drag || !compositor_glides())
        {
                if (!compositor.scenes.drag)
                        compositor_scenes_kept.shown = goal, compositor_scenes_kept.speed = 0;
                compositor_scenes_kept.stepped = 0;
                if (compositor_scenes_kept.shown != was)
                        compositor_scenes_damage();
                return;
        }
        if (compositor_scenes_kept.shown == goal && !compositor_scenes_kept.speed)
        {
                compositor_scenes_kept.stepped = 0;
                return;
        }
        gone = compositor_scenes_kept.stepped && now > compositor_scenes_kept.stepped ? now - compositor_scenes_kept.stepped : 0;
        // A pass after a long stall steps half a second at the most: twelve of the spring's time constants, at rest from anywhere.
        left = ui_paced_elapsed((b64)(gone > 500 * UI_MS ? 500 * UI_MS : gone));
        while (left > 0)
        {
                b64 ns = left > UI_MS ? UI_MS : left;

                left -= ns;
                if (!ui_body_spring_step(&compositor_scenes_kept.shown, &compositor_scenes_kept.speed, goal, ns * UI_ONE / 1000000000))
                        break;
        }
        // Past an end is past it: the share is never more than all of it, nor less than none.
        if (compositor_scenes_kept.shown < 0)
                compositor_scenes_kept.shown = 0, compositor_scenes_kept.speed = 0;
        if (compositor_scenes_kept.shown > COMPOSITOR_SCENES_FULL)
                compositor_scenes_kept.shown = COMPOSITOR_SCENES_FULL, compositor_scenes_kept.speed = 0;
        compositor_scenes_kept.stepped = now;
        compositor_scenes_damage();
}

// Before a frame, every pass of the loop: the motion's step, and a change to the stack or the Spaces while the overview is open lays it
// out again.
// What the hand is over while the overview is open: the window (its ring lit), the Scene card and its close button; a press held past
// the slop over a window is a held miniature, which follows the hand, and the card under it is the drop's. A change draws it again.
static void compositor_scenes_hover(void)
{
        int x = compositor.pointer_x, y = compositor.pointer_y, slop = 8 * compositor.scale / 100;
        if (x == compositor_scenes_kept.at_x && y == compositor_scenes_kept.at_y && !compositor.scenes.pressed && !compositor_scenes_kept.held)
                return;
        int row = compositor_scenes_window_at(x, y), card = compositor_scenes_card_at(x, y), close = card >= 0 && compositor_scenes_on_close(card, x, y);
        int brush = compositor_scenes_brush_at(x, y);
        int held = compositor_scenes_kept.held, d = (x - compositor.scenes.press_x < 0 ? compositor.scenes.press_x - x : x - compositor.scenes.press_x) +
                                                     (y - compositor.scenes.press_y < 0 ? compositor.scenes.press_y - y : y - compositor.scenes.press_y);

        if (compositor.scenes.pressed && compositor.scenes.press_row != COMPOSITOR_NONE && d > (slop < 2 ? 2 : slop))
                held = 1;
        if (held && !compositor_scenes_kept.auto_opened)
        {
                int drop = card;
                if (drop >= 0 && (unsigned int)drop + 1 < compositor.scenes.cards)
                {
                        struct compositor_space *sp = compositor_space_at(compositor.scenes.screen, drop);
                        if (!sp || sp->kind != COMPOSITOR_SPACE_DESKTOP)
                                drop = COMPOSITOR_NONE;
                }
                compositor_scenes_kept.drop_card = drop;
        }
        if (row != compositor_scenes_kept.hover_row || card != compositor_scenes_kept.hover_card || close != compositor_scenes_kept.hover_close ||
            brush != compositor_scenes_kept.hover_brush ||
            held != compositor_scenes_kept.held || (held && (x != compositor_scenes_kept.at_x || y != compositor_scenes_kept.at_y)))
                compositor_scenes_damage();
        compositor_scenes_kept.hover_row = row, compositor_scenes_kept.hover_card = card, compositor_scenes_kept.hover_close = close;
        compositor_scenes_kept.hover_brush = brush;
        compositor_scenes_kept.held = held, compositor_scenes_kept.at_x = x, compositor_scenes_kept.at_y = y;
}

/*
        When the loop is owed its next pass for the overview's spring: a frame after the last present while the share is on its way (0 at
        rest, held by the hand, or with motion off). The spring steps only on a pass (compositor_scenes_tick), and nothing else need
        wake one: the overview opened and closed in jumps, a frame now and then a stall of up to 200 ms until a window drew (the
        headless rig: 4 to 7 presents of 14 in 700 ms more than 20 ms apart).
*/
static positive compositor_scenes_due(positive now)
{
        positive period = compositor.period ? compositor.period : 16666667ull, mobile = compositor.mobile ? compositor_mobile_due(now) : 0;
        b64 goal = compositor.scenes.open ? COMPOSITOR_SCENES_FULL : 0;

        if (compositor.scenes.drag || !compositor_glides() || (compositor_scenes_kept.shown == goal && !compositor_scenes_kept.speed))
                return mobile;
        return compositor.presented + period > now ? compositor.presented + period : now;
}

static void compositor_scenes_tick(positive now)
{
        if (compositor.mobile)
                compositor_mobile_step(now);
        compositor_scenes_step(now);
        if (!compositor.scenes.open)
                return;
        if (compositor_scenes_kept.stack_gen != compositor.stack_gen || compositor_scenes_kept.spaces_gen != compositor.spaces.gen)
                compositor_scenes_relayout(), compositor_scenes_damage();
        if (compositor.mobile)
                compositor_mobile_pointer(now);
        else
                compositor_scenes_hover();
}

/* ---- the task previews ---- */

/*
        The task previews: the hand resting on a task of the panel COMPOSITOR_PEEK_WAIT_NS opens a popup beside its button, over every
        window, with a card for each of the task's windows (a program's windows kept together, the view's group_*, or the tab's one
        window): its title and its picture. The card under the hand is lit and has a close button. A press on a card gives its window
        the keys (compositor_reveal) and a press on the close button, or the middle button on a card, asks the window to close
        (compositor_close). The pictures are the overview's: a window's frames moved and scaled into its card (compositor_scenes_own and
        compositor_scenes_put), which the card path draws from the window's own picture, nothing of it copied by the processor; the
        titles are the overview's plates. The popup is the compositor's own frames, no program's window, and goes when the hand has
        left the task and the popup COMPOSITOR_PEEK_LEAVE_NS, on a press anywhere but on it, when its task has no window left, and
        while the overview, a menu, a drag, a held button or a touch is under way. Its size is the screen's room: the cards are
        COMPOSITOR_PEEK_W by COMPOSITOR_PEEK_H, smaller when a task's cards do not fit along the band, and as many as fit at the least.
*/
#define COMPOSITOR_PEEK_WAIT_NS 400000000ull  // the hand rests on a task this long before its windows are shown
#define COMPOSITOR_PEEK_LEAVE_NS 150000000ull // and the popup stays this long after the hand left it and the task, so a path off them comes back
#define COMPOSITOR_PEEK_W 200                 // a card's picture, logical pixels
#define COMPOSITOR_PEEK_H 124
#define COMPOSITOR_PEEK_LEAST 80 // a card's picture across at the least: the close button's place (compositor_close_box: five of its sides)

// A card of the popup: its window's row, the card and the picture's box in it on the desktop, and its title's plate.
struct compositor_peek_card
{
        int row;
        int card[4], picture[4];
        struct compositor_scenes_plate title;
};

static struct
{
        int tab, band, open;   // the task under the hand (its place in its band's view, -1 none), its band, and the popup shown
        int held_off;          // a press put the popup away: it opens again only once the hand has been off the task
        positive due, leave;   // when the popup opens, and when it goes now that the hand has left (0: neither)
        int rect[4], bridge[4]; // the popup on the desktop, and the box over it and the task's button the hand crosses between them
        int scale, pad, th, side; // the popup's measures: its screen's scale, the inset, a title's height, the close button's side
        int hover, hover_close; // the card under the hand (-1 none), and whether the hand is on its close button
        unsigned int count, stack_gen, shown_row; // the cards, the stack they were laid out from, and the row the task's button shows
        struct compositor_peek_card *cards;
        unsigned long cards_bytes;
} compositor_peek = {.tab = -1, .band = -1, .hover = -1};

static int compositor_peek_shown(void)
{
        return compositor_peek.open && compositor_peek.count;
}

static void compositor_peek_damage(void)
{
        int out = compositor_line_px(compositor_peek.scale) + 2 * compositor_lit_px(compositor_peek.scale) + 1, *r = compositor_peek.rect;

        if (compositor_peek.open && r[2] > 0 && r[3] > 0)
                compositor_damage(r[0] - out, r[1] - out, r[2] + 2 * out, r[3] + 2 * out);
}

static void compositor_peek_shut(void)
{
        compositor_peek_damage();
        compositor_peek.open = 0, compositor_peek.count = 0, compositor_peek.tab = compositor_peek.band = -1;
        compositor_peek.due = compositor_peek.leave = 0, compositor_peek.hover = -1, compositor_peek.hover_close = 0;
}

static int compositor_peek_inside(const int r[4], int x, int y)
{
        return r[2] > 0 && r[3] > 0 && x >= r[0] && y >= r[1] && x < r[0] + r[2] && y < r[1] + r[3];
}

// A point of the popup or of the way to it from the task's button (the bar's own pixels come first: compositor_under).
static int compositor_peek_point(int x, int y)
{
        return compositor_peek_shown() && (compositor_peek_inside(compositor_peek.rect, x, y) || compositor_peek_inside(compositor_peek.bridge, x, y));
}

// Card k's close button as compositor_close_box places it on the card's frame (the frame compositor_peek_frames lays under it).
static int compositor_peek_close_box(unsigned int k, int *x, int *y, int *side)
{
        struct compositor_frame f;

        memory_zero(&f, sizeof(f));
        f.x = compositor_peek.cards[k].card[0], f.y = compositor_peek.cards[k].card[1];
        f.width = compositor_peek.cards[k].card[2], f.height = compositor_peek.cards[k].card[3], f.scale = compositor_peek.scale, f.close = 1;
        f.ctl_side = compositor_peek.side, f.ctl_in = compositor_peek.pad, f.ctl_top = compositor_peek.pad + (compositor_peek.th - compositor_peek.side) / 2;
        return compositor_close_box(&f, x, y, side);
}

// The card under a point (-1 none), and in *close whether the point is on its close button.
static int compositor_peek_at(int px, int py, int *close)
{
        int x, y, side;

        *close = 0;
        for (unsigned int k = 0; compositor_peek_shown() && k < compositor_peek.count; k++)
                if (compositor_peek_inside(compositor_peek.cards[k].card, px, py))
                        return *close = compositor_peek_close_box(k, &x, &y, &side) && px >= x && py >= y && px < x + side && py < y + side, (int)k;
        return -1;
}

// Room for count cards, the cards there kept (their plates' pictures with them).
static int compositor_peek_room(unsigned int count)
{
        void *p = compositor_peek.cards;

        if (!mem_buf_grow(&p, &compositor_peek.cards_bytes, (unsigned long)count * sizeof(*compositor_peek.cards), MEM_BUF_KEEP))
                return 0;
        compositor_peek.cards = (struct compositor_peek_card *)p;
        return 1;
}

static int compositor_peek_clamp(int v, int least, int most)
{
        return most < least ? least : v < least ? least : v > most ? most : v;
}

// Whether task `at` of a view has the window `row` (its button's, or one of its program's kept together).
static int compositor_peek_task_has(const struct taskbar_view *view, unsigned int at, unsigned int row)
{
        if (view->rows[at] == row)
                return 1;
        for (unsigned int k = 0; view->group_first && view->group_count && view->group_rows && k < view->group_count[at]; k++)
                if (view->group_rows[view->group_first[at] + k] == row)
                        return 1;
        return 0;
}

/*
        The popup laid out for the task at compositor_peek.tab of its band's view (compositor.band_at that band), or with `same` for the
        task it was laid out for, wherever its button is now: the cards, how many (0 when the task is gone).
*/
static unsigned int compositor_peek_lay(int same)
{
        struct taskbar_view view = compositor_band_view_for(compositor_peek.band);
        int tab = compositor_peek.tab, sx, sy, sw, sh, ax, ay, aw, ah, s, pad, th, inner, gap, least, bw, bh, card_w, card_h, along, pw, ph, px, py;
        int vertical = view.position == TASKBAR_LEFT || view.position == TASKBAR_RIGHT, grouped = view.group_first && view.group_count && view.group_rows;
        unsigned int count, n = 0;

        if (same && (tab < 0 || (unsigned int)tab >= view.count || !compositor_peek_task_has(&view, (unsigned int)tab, compositor_peek.shown_row)))
        {
                for (tab = 0; (unsigned int)tab < view.count && !compositor_peek_task_has(&view, (unsigned int)tab, compositor_peek.shown_row); tab++)
                        ;
                compositor_peek.tab = tab;
        }
        if (tab < 0 || (unsigned int)tab >= view.count || view.rows[tab] == TASKBAR_GHOST || !taskbar_anchor(&view, tab, &ax, &ay, &aw, &ah))
                return 0;
        count = grouped ? view.group_count[tab] : 1;
        if (!count || !compositor_peek_room(count))
                return 0;
        for (unsigned int k = 0; k < count; k++)
        {
                unsigned int row = grouped ? view.group_rows[view.group_first[tab] + k] : view.rows[tab];

                if (row < (unsigned int)COMPOSITOR_ROWS && compositor.showing[row] && !(compositor.state[row] & WINDOW_CLOSING))
                        compositor_peek.cards[n++].row = (int)row;
        }
        if (!n)
                return 0;
        compositor_peek.shown_row = view.rows[tab];
        compositor_output_rect(compositor_peek.band, &sx, &sy, &sw, &sh);
        s = compositor_output_scale(compositor_peek.band) > 0 ? compositor_output_scale(compositor_peek.band) : compositor.scale;
        pad = UI_RADIUS * s / 100 > 4 ? UI_RADIUS * s / 100 : 4, th = compositor_scenes_title_h(s), inner = pad / 2, gap = pad;
        least = COMPOSITOR_PEEK_LEAST * s / 100, bw = COMPOSITOR_PEEK_W * s / 100;
        // The cards along the band in the screen's room: smaller to fit, and as many as fit at the least.
        along = (vertical ? sh : sw) - 2 * gap - 2 * inner;
        if (vertical && (int)n * (2 * pad + th + pad / 2 + bw * COMPOSITOR_PEEK_H / COMPOSITOR_PEEK_W) + ((int)n - 1) * inner > along)
                bw = ((along - ((int)n - 1) * inner) / (int)n - (2 * pad + th + pad / 2)) * COMPOSITOR_PEEK_W / COMPOSITOR_PEEK_H;
        else if (!vertical && (int)n * (2 * pad + bw) + ((int)n - 1) * inner > along)
                bw = (along - ((int)n - 1) * inner) / (int)n - 2 * pad;
        if (bw < least)
        {
                int one = vertical ? 2 * pad + th + pad / 2 + least * COMPOSITOR_PEEK_H / COMPOSITOR_PEEK_W : 2 * pad + least, fit = (along + inner) / (one + inner);

                bw = least, n = fit < 1 ? 1u : (unsigned int)fit < n ? (unsigned int)fit : n;
        }
        bh = bw * COMPOSITOR_PEEK_H / COMPOSITOR_PEEK_W;
        card_w = 2 * pad + bw, card_h = 2 * pad + th + pad / 2 + bh;
        pw = 2 * inner + (vertical ? card_w : (int)n * card_w + ((int)n - 1) * inner);
        ph = 2 * inner + (vertical ? (int)n * card_h + ((int)n - 1) * inner : card_h);
        px = view.position == TASKBAR_LEFT ? ax + aw + gap : view.position == TASKBAR_RIGHT ? ax - gap - pw : ax + aw / 2 - pw / 2;
        py = view.position == TASKBAR_TOP ? ay + ah + gap : view.position == TASKBAR_BOTTOM ? ay - gap - ph : ay + ah / 2 - ph / 2;
        px = compositor_peek_clamp(px, sx + gap, sx + sw - gap - pw), py = compositor_peek_clamp(py, sy + gap, sy + sh - gap - ph);
        compositor_peek.rect[0] = px, compositor_peek.rect[1] = py, compositor_peek.rect[2] = pw, compositor_peek.rect[3] = ph;
        compositor_peek.bridge[0] = px < ax ? px : ax, compositor_peek.bridge[1] = py < ay ? py : ay;
        compositor_peek.bridge[2] = (px + pw > ax + aw ? px + pw : ax + aw) - compositor_peek.bridge[0];
        compositor_peek.bridge[3] = (py + ph > ay + ah ? py + ph : ay + ah) - compositor_peek.bridge[1];
        for (unsigned int k = 0; k < n; k++)
        {
                struct compositor_peek_card *c = &compositor_peek.cards[k];
                int at = language_rtl() && !vertical ? (int)(n - 1 - k) : (int)k;

                c->card[0] = px + inner + (vertical ? 0 : at * (card_w + inner)), c->card[1] = py + inner + (vertical ? at * (card_h + inner) : 0);
                c->card[2] = card_w, c->card[3] = card_h;
                c->picture[0] = c->card[0] + pad, c->picture[1] = c->card[1] + pad + th + pad / 2, c->picture[2] = bw, c->picture[3] = bh;
        }
        compositor_peek.scale = s, compositor_peek.pad = pad, compositor_peek.th = th, compositor_peek.side = UI_CLOSE * s / 100;
        compositor_peek.stack_gen = compositor.stack_gen;
        return n;
}

// The popup laid out (with `same`, again for its task: its windows, or where its button is, changed): false when there is nothing of
// it to show.
static int compositor_peek_layout(int same)
{
        int band = compositor.band_at;

        compositor_peek.count = 0;
        if (compositor_peek.band < 0 || compositor_peek.band >= compositor_bands())
                return 0;
        compositor.band_at = compositor_peek.band;
        compositor_peek.count = compositor_peek_lay(same);
        compositor.band_at = band;
        compositor_windows_for(band);
        if (compositor_peek.hover >= (int)compositor_peek.count)
                compositor_peek.hover = -1, compositor_peek.hover_close = 0;
        return compositor_peek.count != 0;
}

// When the loop is owed a pass for the previews: the popup to open, or to go.
static positive compositor_peek_due(void)
{
        return compositor_peek.due && (!compositor_peek.leave || compositor_peek.due < compositor_peek.leave) ? compositor_peek.due : compositor_peek.leave;
}

// Whether the previews are to stay away: the overview, a menu, a drag, a resize, a button held, a touch, or the band slid away.
static int compositor_peek_away(void)
{
        int menu[4];

        return compositor.touching || compositor.drag >= 0 || compositor.resize >= 0 || compositor.grab >= 0 || compositor.button_down ||
               compositor_scenes_shown() || compositor_wall_editor_shown() || taskbar_menu_rect(menu) || taskbar_shift() >= UI_ONE;
}

/*
        The hand moved (compositor_motion, with the band's tab under it, compositor_under's): resting on a window's task it opens the
        popup after COMPOSITOR_PEEK_WAIT_NS, or at once on another task while one is open; on the popup it keeps it and lights the card
        under it; off both it puts it away after COMPOSITOR_PEEK_LEAVE_NS.
*/
static void compositor_peek_motion(int tab, positive now)
{
        int x = compositor.pointer_x, y = compositor.pointer_y, band = compositor.band_hit, card, close;
        int task = tab >= 0 && tab < COMPOSITOR_ROWS && compositor.listed[tab] != TASKBAR_GHOST;

        if (compositor_peek_away())
        {
                if (compositor_peek.open || compositor_peek.due)
                        compositor_peek_shut();
                return;
        }
        if (task && compositor_peek.held_off && tab == compositor_peek.tab && band == compositor_peek.band)
                return;
        compositor_peek.held_off = 0;
        if (task)
        {
                compositor_peek.leave = 0;
                if (tab != compositor_peek.tab || band != compositor_peek.band)
                {
                        compositor_peek.tab = tab, compositor_peek.band = band;
                        if (compositor_peek.open)
                        {
                                compositor_peek_damage();
                                if (compositor_peek_layout(0))
                                        compositor_peek_damage();
                                else
                                        compositor_peek_shut();
                        }
                        else
                                compositor_peek.due = now + COMPOSITOR_PEEK_WAIT_NS;
                }
                else if (!compositor_peek.open && !compositor_peek.due)
                        compositor_peek.due = now + COMPOSITOR_PEEK_WAIT_NS;
        }
        else if (compositor_peek_point(x, y))
                compositor_peek.leave = 0;
        else if (compositor_peek.open)
                compositor_peek.leave = compositor_peek.leave ? compositor_peek.leave : now + COMPOSITOR_PEEK_LEAVE_NS;
        else
                compositor_peek.tab = compositor_peek.band = -1, compositor_peek.due = 0;
        card = compositor_peek_at(x, y, &close);
        if (card != compositor_peek.hover || close != compositor_peek.hover_close)
                compositor_peek.hover = card, compositor_peek.hover_close = close, compositor_peek_damage();
}

// The previews' pass (compositor_taskbar_slide's, every pass): the popup opened or put away when its time has come, and laid out
// again when the stack changed (a window of the task gone, or another; its button moved).
static void compositor_peek_tick(positive now)
{
        if ((compositor_peek.open || compositor_peek.due) && compositor_peek_away())
        {
                compositor_peek_shut();
                return;
        }
        if (compositor_peek.due && now >= compositor_peek.due)
        {
                compositor_peek.due = 0;
                if (compositor_peek_layout(0))
                        compositor_peek.open = 1, compositor_peek_damage();
                else
                        compositor_peek_shut();
        }
        if (compositor_peek.leave && now >= compositor_peek.leave)
                compositor_peek_shut();
        if (compositor_peek.open && compositor_peek.stack_gen != compositor.stack_gen)
        {
                compositor_peek_damage();
                if (compositor_peek_layout(1))
                        compositor_peek_damage();
                else
                        compositor_peek_shut();
        }
}

/*
        A button over the popup is its (true): a press on a card gives its window the keys and puts the popup away, a press on its close
        button or the middle button on it asks the window to close. A press anywhere else puts the popup away (held off until the hand
        has left the task, so a press on the task's own button does not open it again) and is not its.
*/
static int compositor_peek_takes(unsigned int code, int down)
{
        int x = compositor.pointer_x, y = compositor.pointer_y, card, close, row;

        if (!compositor_peek.open && !compositor_peek.due)
                return 0;
        if (!compositor_peek_point(x, y) || compositor_band_hit(x, y) != TASKBAR_HIT_NONE)
        {
                int tab = compositor_peek.tab, band = compositor_peek.band;

                if (down)
                        compositor_peek_shut(), compositor_peek.tab = tab, compositor_peek.band = band, compositor_peek.held_off = 1;
                return 0;
        }
        card = compositor_peek_at(x, y, &close);
        if (!down || card < 0)
                return 1;
        row = compositor_peek.cards[card].row;
        if (code == COMPOSITOR_BTN_LEFT && !close)
                compositor_peek_shut(), compositor_reveal(row);
        else if (code == COMPOSITOR_BTN_LEFT || code == COMPOSITOR_BTN_MIDDLE)
                compositor_close(row);
        return 1;
}

// A window's new picture: its card in the popup is drawn again (its own place is too, as ever).
static void compositor_peek_took(int row)
{
        for (unsigned int k = 0; compositor_peek_shown() && k < compositor_peek.count; k++)
                if (compositor_peek.cards[k].row == row)
                {
                        const int *p = compositor_peek.cards[k].picture;

                        compositor_damage(p[0], p[1], p[2], p[3]);
                }
}

// A window's picture fitted in a card's box, as large as its own size at the most, in the middle.
static void compositor_peek_fit(const int from[4], const int box[4], int to[4])
{
        long long w = from[2], h = from[3];

        if (w * box[3] > h * box[2])
                h = h * box[2] / w, w = box[2];
        else
                w = w * box[3] / h, h = box[3];
        w = w > from[2] ? from[2] : w < 1 ? 1 : w, h = h > from[3] ? from[3] : h < 1 ? 1 : h;
        to[0] = box[0] + (box[2] - (int)w) / 2, to[1] = box[1] + (box[3] - (int)h) / 2, to[2] = (int)w, to[3] = (int)h;
}

// The popup's frames at frames[at], their rows in rows (room of each at the most): its ground, and each card's lit plate under the hand
// with the close button, its title and its window's frames in its box. Answers how many.
static unsigned int compositor_peek_frames(struct compositor_frame *frames, unsigned int *rows, unsigned int at, unsigned int room)
{
        unsigned int start = at, filler;
        int s = compositor_peek.scale, radius = UI_RADIUS * compositor_peek.scale / 100, pad = compositor_peek.pad, th = compositor_peek.th, clip[4];
        const int *r = compositor_peek.rect;

        if (!compositor_peek_shown())
                return 0;
        filler = (unsigned int)compositor_peek.cards[0].row;
        clip[0] = r[0], clip[1] = r[1], clip[2] = r[0] + r[2], clip[3] = r[1] + r[3];
        if (!compositor_scenes_plain(frames, rows, at, room, filler, r, clip, s))
                return 0;
        frames[at].fill = compositor_ink_role(UI_SURFACE_CONTAINER) | 0xff000000u, frames[at].radius = radius;
        frames[at].line = compositor_line_px(s), frames[at].edge = compositor_line_unlit();
        at++;
        for (unsigned int k = 0; k < compositor_peek.count; k++)
        {
                struct compositor_peek_card *c = &compositor_peek.cards[k];
                int row = c->row, title_w = c->picture[2] - compositor_peek.side - pad, plate, place[4], from[4], to[4], cut[4];
                unsigned int own, made;

                if (row < 0 || row >= COMPOSITOR_ROWS || !compositor.showing[row])
                        continue;
                if ((int)k == compositor_peek.hover && compositor_scenes_plain(frames, rows, at, room, filler, c->card, clip, s))
                {
                        struct compositor_frame *f = &frames[at++];

                        f->fill = compositor_ink_role(UI_SURFACE_HIGH) | 0xff000000u, f->radius = radius, f->close = 1;
                        f->ctl_side = compositor_peek.side, f->ctl_in = pad, f->ctl_top = pad + (th - compositor_peek.side) / 2;
                }
                plate = compositor_scenes_plate_of(&c->title, compositor.title[row], title_w, th, compositor_peek.band);
                place[0] = language_rtl() ? c->card[0] + c->card[2] - pad - plate : c->card[0] + pad, place[1] = c->card[1] + pad, place[2] = plate, place[3] = th;
                if (plate > 0 && compositor_scenes_plain(frames, rows, at, room, filler, place, clip, s))
                {
                        frames[at].pixels = c->title.pixels + (unsigned long)(frames[at].y - place[1]) * compositor_whole_lines(title_w) + (frames[at].x - place[0]);
                        frames[at].pitch = compositor_whole_lines(title_w), frames[at].radius = th / 2;
                        at++;
                }
                own = at;
                made = compositor_scenes_own(row, frames, rows, at, room);
                if (!made || frames[own].width <= 0 || frames[own].height <= 0)
                {
                        at = own;
                        continue;
                }
                from[0] = frames[own].x, from[1] = frames[own].y, from[2] = frames[own].width, from[3] = frames[own].height;
                compositor_peek_fit(from, c->picture, to);
                cut[0] = c->picture[0], cut[1] = c->picture[1], cut[2] = c->picture[0] + c->picture[2], cut[3] = c->picture[1] + c->picture[3];
                at = own + compositor_scenes_put(&frames[own], made, from, to, cut, radius / 2, 0);
        }
        return at - start;
}
