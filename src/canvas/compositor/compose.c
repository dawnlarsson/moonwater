/*
        The look: what a frame is drawn as, on the processor and as the card's records.

        A frame (struct compositor_frame) is a window's picture, its line and round corners, its close and minimise
        buttons and lit edges, a tab drawn without a font, or a finger's mark. This file draws frames into a target (struct
        compositor_target, compositor.c), copies a picture by the runs of one colour it was learned to have, cuts a present's
        scene in bands and plans it, composes aside the rows a scene reads of a target that is only written (a scanout:
        compositor_scene_reads), and makes the records a present on the card is drawn from (compositor_gpu_*, inside
        MOONWATER_GPU_C).

        It is the start of the backend: the core_state lane cuts compositor.c's text from its "backend" line to this file's
        end line, and keymap.c, pointer.c and outputs.c after it, and builds them for CHECK_canvas_cells with no card, no
        table and no compositor. So nothing here names the compositor's state (struct compositor, which compositor.c
        declares after these four files) or the kernel's interfaces: what it draws is handed to it, as a target and frames.
        Which window is where is manage.c's; what changed, damage.c's; the band's glass, glass.c's.

        It needs what compositor.c has above its includes: the inks and sizes, ui/ui.c's shared part, gpu.c or its stand-ins,
        struct compositor_target and compositor_reading; window.c before that. compositor_map_zeroed and
        compositor_taskbar_view are declared before their use and defined later (compositor.c, damage.c). It is called by
        nearly every part after it: damage.c (a frame's outline, its close box), glass.c, scanout.c and present.c (the scene),
        gpu_host.c (the records), manage.c and input.c (the arrangement's names, a blit, a corner's mask, a mark).
*/

// A scale in percent as the whole device pixels of one logical pixel, never less than one.
int compositor_px1(int percent)
{
        int px = (percent + 50) / 100;

        return px < 1 ? 1 : px;
}

// The line round a window at a scale in percent, in whole device pixels: COMPOSITOR_LINE logical pixels cut to whole ones and
// never less than one. At 50 and 75 percent the cut alone is none, and a window with no line was drawn with no corners
// either (compositor_frame_of), so at those scales a window was square with no outline.
static int compositor_line_px(int percent)
{
        int px = COMPOSITOR_LINE * percent / 100;

        return px < 1 ? 1 : px;
}

/*
        The solid runs of a window's picture, row by row: a stretch of 32 pixels or more that is one colour is a fill when the
        picture is composed, which writes what it writes and reads nothing, where a copy reads it all. memory_runs_u32 reads a
        picture for them, in chunks of 16 pixels (its comment says what a run is). A row keeps up to COMPOSITOR_RUN_ROW of them in
        the order they lie, x0 to x1 (not including it) of the row, and the colour; a stretch past the room is copied like any
        other. A row is 128 bytes, two lines.
*/
#define COMPOSITOR_RUN_ROW 15

// The shortest stretch of a run that is filled when the run is cut to a rectangle; less is copied with what is round it. A call
// for a fill and one for the copy after it cost as much as the 64 pixels they would save writing.
#define COMPOSITOR_RUNS_FILL 64
// The least rectangle composed from runs: its width in pixels and its area; a smaller one is the copy.
#define COMPOSITOR_RUNS_LEAST_WIDTH 64
#define COMPOSITOR_RUNS_LEAST_AREA 16384

struct compositor_run
{
        unsigned short x0, x1;
        unsigned int colour;
};

struct compositor_run_row
{
        unsigned int count, spare;
        struct compositor_run run[COMPOSITOR_RUN_ROW];
};

_Static_assert(sizeof(struct compositor_run_row) == 128, "a run row is two cache lines");

/*
        One thing to draw. A window is its buffer and nothing around it; the
        panel is a band with a mark a window, one byte each:
        COMPOSITOR_TAB_LIT and COMPOSITOR_TAB_AWAY, and its pixels are the
        tabs drawn with their titles, or with none it is the shapes alone.
*/
struct compositor_frame
{
        int x, y;            // the contents' top left
        int width, height;   // the contents
        int scale;
        const unsigned int *pixels;
        unsigned long pitch;
        int builtin;         // the panel: no pixels, the marks are its buttons
        const unsigned char *marks;
        unsigned int mark_count;
        int radius;          // the corners of the window and its line, in device pixels; 0 for square
        int line;            // the line round the contents, outside them, in device pixels; 0 for none
        unsigned int edge;   // the line's colour
        int square;          // corners kept square though there is a radius: 1 top left, 2 top right, 4, 8 below
        int slot;            // the compositor's panel: the tab this frame is (-2 tray, TASKBAR_LAUNCHER the launcher button, 0 up windows)
        unsigned int launcher_lit; // the panel: the launcher is up, so its button is drawn as the tab with the keys is
        unsigned int position; // the panel: where its band sits (TASKBAR_BOTTOM, TOP, LEFT or RIGHT)
        const unsigned char *lengths; // the panel: each window's title in characters, which its tab fits
        int close;           // a window with a close button over its top right
        int minimize;        // a window with a minimise button: it has a tab, which brings it back (none for WINDOW_NO_TAB)
        // The buttons laid over a window that draws no frame of its own on the bar Canvas found in its picture (compositor_controls_apply): their
        // side, their inset from the window's edge and from each other, and their top from the window's top, in device pixels. 0 for the
        // kit's place, UI_CLOSE and UI_CLOSE_IN at the frame's scale.
        int ctl_side, ctl_in, ctl_top;
        // A glass window in a present's frames, as the card draws it: its ground (the backdrop risen, tinted and grained, glass_under, on the
        // frame's own pitch) copied and the program's premultiplied picture (glass_over) laid over it, the same pixels as the composed picture
        // (pixels), which is then not made unless the processor reads it (compositor_glass_settle). Null for every other frame.
        const unsigned int *glass_under, *glass_over;
        unsigned long glass_over_pitch;
        unsigned int close_mean; // the mean colour under the close button, made once a present (compositor_close_mean)
        int close_side;          // the close button's ink side, 1 dark or 2 light, from the row's hysteresis (compositor_close_mean); 0: the plain test
        int row_plus1;           // the window's row + 1 (compositor_frame_of), 0 for a frame that is not a window's: the row keeps its ink side
        // What of its line is lit, and in what ink (COMPOSITOR_INK_LINE_HELD or _HOVER): one edge (CP_EDGE_*) lit whole,
        // two that meet a corner lit with COMPOSITOR_LIT_REACH of each, COMPOSITOR_LIT_ALL all of it; 0 none.
        unsigned int lit, lit_ink;
        int lit_w;           // the lit edges' width in device pixels (compositor_lit_px); the line's, or more
        // A window landing is drawn at less than its picture's size, source_w by source_h: its contents are that
        // picture scaled (compositor_scaled). 0 for a frame drawn at its picture's size.
        int source_w, source_h;
        // The snap preview of the window being dragged: its target's rectangle on the output (width 0 for none) and
        // the kit's selection, 0xaarrggbb, whose alpha is the tint's (compositor_scene draws it); its corners' radius, the
        // window's, and its line in device pixels (0 for none) and the line's ink, 0xaarrggbb. compositor_present takes it
        // off the window's frame into a frame of its own after the tabs (compositor_preview_lift), which names the window's
        // frame in preview_under, one more than its place in the list (0: the preview lies under its own frame). It is drawn
        // under that window and what is over it, and over the windows under it; the overlays (the grid, the assist) are over it.
        int preview[4];
        unsigned int preview_ink;
        int preview_radius, preview_line;
        unsigned int preview_edge;
        int preview_under;
        // The shared edge's indicator over this window (compositor_mark_set): the rectangle and the kit's selection.
        int mark[4];
        unsigned int mark_ink;
        // A window's picture composed from its runs (compositor_runs_note): each row of it, the stretches that are one colour
        // filled and the rest copied; none for a frame whose runs are not known, which is copied whole.
        const struct compositor_run_row *runs;
        // The card's address of the first pixel, for a picture the card reads by an import of a client's dma-buf (0 for one its pages map).
        positive gpu_base;
        // A client's premultiplied ARGB8888 picture that is not opaque: blended over what lies under it (op 11 on the card).
        // 2 on the copy of one the scene draws a piece of through its plan (compositor_scene_plan): nothing is under it in
        // the damage but the ground (compositor_blend_alone), so it is laid over a row of the ground and the target is
        // written and not read.
        int blend;
        // Red and blue the other way round (1): a client's ABGR or XBGR dma-buf the card reads in place (compositor_lent_swap). The card's
        // records of it say so (0x80 on their kind, gpu.asm swaps the two as it loads them); the processor is never given one to read.
        int swap;
        // A layer of its row's window (a client's subsurface read where it keeps it, compositor_wl_layers_frames): a frame after the row's own,
        // with the row in rows[] as the window's own frame has, and nothing of a window but its picture (no line, corners, buttons or runs).
        int layer;
        // Solid opaque fill colour (0xaarrggbb) when !builtin && !pixels (e.g. black letterbox/pillarbox behind an aspect-fitted fullscreen window).
        unsigned int fill;
        // A client's tiled/DCC dma-buf resource (gpu_amd_image) sampled directly in the scene kernel (0x40 on op[0], zero detile pass).
        unsigned int tiled_desc[8];
        unsigned int tiled_kind;
        // An X window's bounding shape (compositor_row_shape): the rectangles of its picture that are the window, x, y, width and
        // height in the picture's pixels (shape_w by shape_h; 0 is the frame's size). Only they are drawn: a shaped frame has no
        // line, corners or buttons and covers nothing under it, and shaped with no rectangles it is nothing at all.
        const int (*shape)[4];
        unsigned int shape_count, shaped;
        int shape_w, shape_h;
        // Laid over the ground and dimmed with it (compositor_dim): a frame with nothing under it but the ground, mobile mode's home
        // under its switcher.
        int dim;
};

/*
        The close button: a disc at the window's top right, inset from both
        edges, and none on a window too small to hold it beside its corner.
        For drawing and for the press alike.
*/
#if MOONWATER_UI_ANY
static inline int language_rtl(void); // the language taken reads from the right (ui/ui.c, which is built after this file)
#else
static inline int language_rtl(void)
{
        return 0; // a build with no window of the kit has no language to read from
}
#endif

static int compositor_close_box(const struct compositor_frame *frame, int *x, int *y, int *side)
{
        int box = frame->ctl_side ? frame->ctl_side : UI_CLOSE * frame->scale / 100;
        int in = frame->ctl_side ? frame->ctl_in : UI_CLOSE_IN * frame->scale / 100;

        if (!frame->close || frame->builtin || box <= 0 || frame->width < box + 2 * in + 4 * box || frame->height < box + 2 * in)
                return 0;
        *side = box;
        // At the window's start corner: the top right, or the top left where the language reads from the right.
        *x = language_rtl() ? frame->x + in : frame->x + frame->width - box - in;
        *y = frame->y + (frame->ctl_side ? frame->ctl_top : in);
        return 1;
}

// Clip (x, y, w, h) against target t; returns 1 if non-empty, writing [x1, x2) x [y1, y2).
static inline INLINE int target_clip(const struct compositor_target *restrict t, int x, int y, int w, int h,
                                     int *restrict x1, int *restrict y1, int *restrict x2, int *restrict y2)
{
        long long rx2, ry2;

        if (w <= 0 || h <= 0)
                return *x1 = *x2 = t->x1, *y1 = *y2 = t->y1, 0;
        rx2 = (long long)x + w;
        ry2 = (long long)y + h;
        *x1 = x > t->x1 ? x : t->x1;
        *y1 = y > t->y1 ? y : t->y1;
        *x2 = rx2 < t->x2 ? (int)rx2 : t->x2;
        *y2 = ry2 < t->y2 ? (int)ry2 : t->y2;
        return *x2 > *x1 && *y2 > *y1;
}

HOT static void compositor_fill(const struct compositor_target *restrict t, int x, int y, int width,
                                int height, unsigned int colour)
{
        int x1, y1, x2, y2;

        if (!target_clip(t, x, y, width, height, &x1, &y1, &x2, &y2))
                return;

        memory_fill_u32_rect(t->pixels + (unsigned long)(y1 - t->oy) * t->pitch + (unsigned long)(x1 - t->ox),
                             t->pitch, (unsigned long)(x2 - x1), (unsigned long)(y2 - y1),
                             colour);
}

HOT static void compositor_blit(const struct compositor_target *restrict t, int x, int y, int width,
                                int height, const unsigned int *restrict source, unsigned long pitch)
{
        int x1, y1, x2, y2;

        if (!target_clip(t, x, y, width, height, &x1, &y1, &x2, &y2))
                return;
        (t->out ? memory_copy_rect_out_u32 : memory_copy_rect_u32)(t->pixels + (unsigned long)(y1 - t->oy) * t->pitch + (unsigned long)(x1 - t->ox),
                                                                   t->pitch, source + (unsigned long)(y1 - y) * pitch + (unsigned long)(x1 - x), pitch,
                                                                   (unsigned long)(x2 - x1), (unsigned long)(y2 - y1));
}

/*
        The wallpaper (`canvas wallpaper moon`): the ground is the moon over its sky (ui_moon_night), each screen its own, made once
        into compositor_wall, as large as the space, and kept (compositor_wall_keep makes it again only when the space, the theme, the
        accent or a wallpaper setting changes); what the ground was filled with is copied from it. With none (plain, or no memory) the
        ground is the background colour, as it always was. The card's path (`canvas gpu on`, alpha) still draws the colour.
*/
static unsigned int *compositor_wall;
static int compositor_wall_w, compositor_wall_h;
// Its pitch in pixels: the width in whole 64-byte lines, so a card that finds a picture's row only on a line (i915) reads it where it is
// whatever the screen's width (a wallpaper 1366 wide at its own width was refused, or copied, with every present over the desktop).
static int compositor_wall_pitch;

// A picture's pitch in pixels for its width: the width in whole 64-byte lines, where a card that finds a picture's row only on a line
// (i915) reads the picture where it is. The compositor's own pictures are made on it, so none of them is copied for the card.
static inline unsigned long compositor_whole_lines(int width)
{
        return ((unsigned long)width + 15) & ~15ul;
}

static int compositor_space_all_fullscreen(void);
static int compositor_roll_active(void);
static int compositor_cast_desktop_ground;

/*
        The dim over the ground and what lies on it (mobile.c's switcher: the home and its wallpaper darker as the cards come up over
        them), for a present the processor composes: dark is the share of black over them (of 255, 0 for none) inside rect (x1, y1,
        x2, y2 of the space). The ground is dimmed as it is laid, and a frame marked dim, which has nothing under it but the ground,
        is laid over the ground and dimmed with it, each pixel once: where the dim was a tint laid over the screen after everything
        and every frame over it drawn a second time (compositor_tint), the cards of the switcher whole at each frame of its motion.
        Set as the present's frames are made (present_build_frames clears it, mobile.c sets it).
*/
static struct
{
        unsigned int dark;
        int rect[4];
} compositor_dim;

#define COMPOSITOR_GROUND_RUN 1024

// Whether the dim meets the rows y1 to y2 and columns x1 to x2 of the space.
static inline int compositor_dim_meets(int x1, int y1, int x2, int y2)
{
        return compositor_dim.dark && x1 < compositor_dim.rect[2] && x2 > compositor_dim.rect[0] && y1 < compositor_dim.rect[3] &&
               y2 > compositor_dim.rect[1];
}

// A pixel under the dim, as memory_scale_u8 makes it (each of its bytes by (255 - dark) / 255, rounded down).
static inline unsigned int compositor_dim_pixel(unsigned int pixel)
{
        unsigned int keep = 255u - compositor_dim.dark;

        return ((pixel >> 24) * keep / 255u) << 24 | ((pixel >> 16 & 255u) * keep / 255u) << 16 | ((pixel >> 8 & 255u) * keep / 255u) << 8 |
               (pixel & 255u) * keep / 255u;
}

// The ground at a point of the space: solid black on Fullscreen Spaces (and behind rolling 2.5D wallpaper planes), else the wallpaper's pixel or colour.
static inline unsigned int compositor_ground_at(int x, int y)
{
        unsigned int pixel;

        if (!compositor_cast_desktop_ground && (compositor_space_all_fullscreen() || compositor_roll_active()))
                pixel = 0xff000000u;
        else
                pixel = compositor_wall && x >= 0 && y >= 0 && x < compositor_wall_w && y < compositor_wall_h ? compositor_wall[(long)y * compositor_wall_pitch + x]
                                                                                                             : compositor_ground;
        return compositor_dim_meets(x, y, x + 1, y + 1) ? compositor_dim_pixel(pixel) : pixel;
}

// Width pixels (COMPOSITOR_GROUND_RUN at the most) of the ground's row y from x, undimmed, into row.
static void compositor_ground_span(unsigned int *row, int x, int y, int width)
{
        int fs = !compositor_cast_desktop_ground && (compositor_space_all_fullscreen() || compositor_roll_active());

        if (!fs && compositor_wall && x >= 0 && y >= 0 && x + width <= compositor_wall_w && y < compositor_wall_h)
                memory_copy(row, compositor_wall + (long)y * compositor_wall_pitch + x, (positive)width * 4);
        else
                memory_fill_u32(row, (positive)width, fs ? 0xff000000u : compositor_ground);
}

// Width pixels of the space's row y from x, from row into into (apart, into only written): dimmed where the dim is, copied elsewhere.
static void compositor_dim_span(unsigned int *into, const unsigned int *row, int x, int y, int width)
{
        int a = x + width, b = x + width;

        if (compositor_dim.dark && y >= compositor_dim.rect[1] && y < compositor_dim.rect[3])
        {
                a = x > compositor_dim.rect[0] ? x : compositor_dim.rect[0], b = x + width < compositor_dim.rect[2] ? x + width : compositor_dim.rect[2];
                a = a < x + width ? a : x + width, b = b > a ? b : a;
        }
        if (a > x)
                memory_copy(into, row, (positive)(a - x) * 4);
        if (b > a)
                memory_scale_u8((p8 *)(into + (a - x)), (const p8 *)(row + (a - x)), (positive)(b - a) * 4, 255u - compositor_dim.dark);
        if (x + width > b)
                memory_copy(into + (b - x), row + (b - x), (positive)(x + width - b) * 4);
}

/*
        A rectangle of the target (x1, y1 to x2, y2, in it) laid with the ground under the dim, or with a frame over the ground under
        the dim (from, its rows from_pitch apart, from its x1, y1): a row and a run of columns at a time, so the target is only written.
*/
static void compositor_dim_rect(const struct compositor_target *t, int x1, int y1, int x2, int y2, const unsigned int *from, unsigned long from_pitch)
{
        unsigned int ground[COMPOSITOR_GROUND_RUN], over[COMPOSITOR_GROUND_RUN];

        for (int y = y1; y < y2; y++)
                for (int x = x1; x < x2; x += COMPOSITOR_GROUND_RUN)
                {
                        int width = x2 - x < COMPOSITOR_GROUND_RUN ? x2 - x : COMPOSITOR_GROUND_RUN;
                        unsigned int *into = t->pixels + (unsigned long)(y - t->oy) * t->pitch + (unsigned long)(x - t->ox);

                        compositor_ground_span(ground, x, y, width);
                        if (from)
                                memory_over_under_u32_rect(over, (positive)width, from + (unsigned long)(y - y1) * from_pitch + (unsigned long)(x - x1),
                                                           (positive)from_pitch, ground, (positive)width, (positive)width, 1);
                        compositor_dim_span(into, from ? over : ground, x, y, width);
                }
}

// The ground over a rectangle of the target: solid black on Fullscreen Spaces (and behind rolling 2.5D wallpaper planes), else the wallpaper or colour.
static void compositor_ground_fill(const struct compositor_target *t, int x, int y, int width, int height)
{
        int x1, y1, x2, y2;

        if (!target_clip(t, x, y, width, height, &x1, &y1, &x2, &y2))
                return;
        if (compositor_dim_meets(x1, y1, x2, y2))
        {
                compositor_dim_rect(t, x1, y1, x2, y2, null, 0);
                return;
        }
        if (!compositor_cast_desktop_ground && (compositor_space_all_fullscreen() || compositor_roll_active()))
        {
                compositor_fill(t, x1, y1, x2 - x1, y2 - y1, 0xff000000u);
                return;
        }
        if (!compositor_wall || x1 < 0 || y1 < 0 || x2 > compositor_wall_w || y2 > compositor_wall_h)
        {
                compositor_fill(t, x1, y1, x2 - x1, y2 - y1, compositor_ground);
                return;
        }
        compositor_blit(t, x1, y1, x2 - x1, y2 - y1, compositor_wall + (long)y1 * compositor_wall_pitch + x1, (unsigned long)compositor_wall_pitch);
}

// Premultiplied ARGB8888 source-over (matching the GPU kernel's op 11: src + dst * (255 - src_a) / 255, saturating each channel at 255).
static inline unsigned int compositor_over_pixel(unsigned int dst, unsigned int src)
{
        unsigned int a = src >> 24, inv;
        unsigned int trb, tga, drb, dga, rb, ga, b, g, r, oa;

        if (a == 255u)
                return src;
        if (!a)
                return dst;
        inv = 255u - a;
        trb = src & 0x00ff00ffu, tga = (src >> 8) & 0x00ff00ffu;
        drb = (dst & 0x00ff00ffu) * inv + 0x007f007fu;
        dga = ((dst >> 8) & 0x00ff00ffu) * inv + 0x007f007fu;
        rb = trb + (((drb + 0x00010001u + ((drb >> 8) & 0x00ff00ffu)) >> 8) & 0x00ff00ffu);
        ga = tga + (((dga + 0x00010001u + ((dga >> 8) & 0x00ff00ffu)) >> 8) & 0x00ff00ffu);
        b = rb & 0x1ffu, r = (rb >> 16) & 0x1ffu, g = ga & 0x1ffu, oa = (ga >> 16) & 0x1ffu;
        b = b > 255u ? 255u : b, g = g > 255u ? 255u : g, r = r > 255u ? 255u : r, oa = oa > 255u ? 255u : oa;
        return b | (g << 8) | (r << 16) | (oa << 24);
}

static inline unsigned int compositor_over_weighted(unsigned int dst, unsigned int src, unsigned int weight)
{
        unsigned int rb, ga;

        if (!weight || !(src >> 24))
                return dst;
        if (weight >= 255u)
                return compositor_over_pixel(dst, src);
        rb = (src & 0x00ff00ffu) * weight + 0x007f007fu;
        ga = ((src >> 8) & 0x00ff00ffu) * weight + 0x007f007fu;
        rb = ((rb + 0x00010001u + ((rb >> 8) & 0x00ff00ffu)) >> 8) & 0x00ff00ffu;
        ga = (ga + 0x00010001u + ((ga >> 8) & 0x00ff00ffu)) & 0xff00ff00u;
        return compositor_over_pixel(dst, rb | ga);
}

/*
        A blended picture over what the target holds, or, ground set, over the ground alone: the scene's plan draws a frame
        that nothing is under that way (compositor_blend_alone), and then the target is only written. The ground is a row
        of COMPOSITOR_GROUND_RUN words on the stack, read at a stride of none for every row, so a rectangle wider than it
        is laid a run of columns at a time; the answer is the ground filled and the picture laid over it, bit for bit. A
        target only written (out: a scanout, never one the next present reads back) takes memory_over_under_out_u32_rect,
        whose stores stream and so read no line they write, as memory_copy_rect_out_u32's do for an opaque window: laid
        with plain stores into the headless plate, which the processor caches, an opaque ARGB root at 3840x2160 cost 7.7 ms
        of compositor time a frame against 6.7 ms composed aside, every store reading its line first.
*/
HOT static void compositor_over_ground(unsigned int *restrict into, unsigned long into_pitch, const unsigned int *restrict from, unsigned long from_pitch,
                                       unsigned long width, unsigned long height, int out, int gx, int gy)
{
        unsigned int ground[COMPOSITOR_GROUND_RUN];
        fn (*over)(p32 address_to, positive, const p32 address_to, positive, const p32 address_to, positive, positive, positive) =
            out ? memory_over_under_out_u32_rect : memory_over_under_u32_rect;

        int fs = !compositor_cast_desktop_ground && (compositor_space_all_fullscreen() || compositor_roll_active());
        unsigned int fill = fs ? 0xff000000u : compositor_ground;

        // Over the ground under the dim: its rows dimmed a run at a time, and the picture's laid over them.
        if (compositor_dim_meets(gx, gy, gx + (int)width, gy + (int)height))
        {
                unsigned int row[COMPOSITOR_GROUND_RUN];

                for (unsigned long y = 0; y < height; y++)
                        for (unsigned long x = 0; x < width; x += COMPOSITOR_GROUND_RUN)
                        {
                                unsigned long run = width - x < COMPOSITOR_GROUND_RUN ? width - x : COMPOSITOR_GROUND_RUN;

                                compositor_ground_span(ground, gx + (int)x, gy + (int)y, (int)run);
                                compositor_dim_span(row, ground, gx + (int)x, gy + (int)y, (int)run);
                                over(into + y * into_pitch + x, (positive)into_pitch, from + y * from_pitch + x, (positive)from_pitch, row, 0, (positive)run, 1);
                        }
                return;
        }
        // Over the wallpaper: its rows under the picture's, where the space has them.
        if (!fs && compositor_wall && gx >= 0 && gy >= 0 && gx + (long)width <= compositor_wall_w && gy + (long)height <= compositor_wall_h)
        {
                over(into, (positive)into_pitch, from, (positive)from_pitch, compositor_wall + (long)gy * compositor_wall_pitch + gx, (positive)compositor_wall_pitch,
                     (positive)width, (positive)height);
                return;
        }
        memory_fill_u32(ground, (positive)(width < COMPOSITOR_GROUND_RUN ? width : COMPOSITOR_GROUND_RUN), fill);
        for (unsigned long at = 0; at < width; at += COMPOSITOR_GROUND_RUN)
                over(into + at, (positive)into_pitch, from + at, (positive)from_pitch, ground, 0,
                     (positive)(width - at < COMPOSITOR_GROUND_RUN ? width - at : COMPOSITOR_GROUND_RUN), (positive)height);
}

HOT static void compositor_blit_blend(const struct compositor_target *restrict t, int x, int y, int width,
                                      int height, const unsigned int *restrict source, unsigned long pitch, int ground)
{
        int x1, y1, x2, y2;
        unsigned int *into;
        const unsigned int *from;

        if (!target_clip(t, x, y, width, height, &x1, &y1, &x2, &y2))
                return;
        into = t->pixels + (unsigned long)(y1 - t->oy) * t->pitch + (unsigned long)(x1 - t->ox);
        from = source + (unsigned long)(y1 - y) * pitch + (unsigned long)(x1 - x);
        if (ground)
        {
                compositor_over_ground(into, t->pitch, from, pitch, (unsigned long)(x2 - x1), (unsigned long)(y2 - y1), t->out, x1, y1);
                return;
        }
        compositor_reading(t);
        memory_over_u32_rect(into, t->pitch, from, pitch, (positive)(x2 - x1), (positive)(y2 - y1));
}

/*
        A frame whose picture has red and blue the other way round (frame->swap: a client's ABGR or XBGR buffer read in place, which the card
        swaps as it loads it), drawn by the processor as the card draws it: each row's run turned into a run of its own and laid from there, copied,
        over what the target holds, or over the ground (blend 2). The bytes are the card's: only red and blue trade places.
*/
static void compositor_blit_swapped(const struct compositor_target *t, const struct compositor_frame *frame)
{
        int x1, y1, x2, y2;
        unsigned int run[1024];

        if (!target_clip(t, frame->x, frame->y, frame->width, frame->height, &x1, &y1, &x2, &y2))
                return;
        if (frame->blend == 1)
        {
                compositor_reading(t);
                unsigned long n = (unsigned long)(x2 - x1);
                for (int py = y1; py < y2; py++)
                        canvas_swizzle_over_u32_row(t->pixels + (unsigned long)(py - t->oy) * t->pitch + (unsigned long)(x1 - t->ox),
                                                    frame->pixels + (unsigned long)(py - frame->y) * frame->pitch + (unsigned long)(x1 - frame->x), n);
                return;
        }
        if (!frame->blend && t->out)
        {
                unsigned long n = (unsigned long)(x2 - x1);
                for (int py = y1; py < y2; py++)
                        canvas_swizzle_copy_out_u32_row(t->pixels + (unsigned long)(py - t->oy) * t->pitch + (unsigned long)(x1 - t->ox),
                                                        frame->pixels + (unsigned long)(py - frame->y) * frame->pitch + (unsigned long)(x1 - frame->x), n);
                return;
        }
        for (int py = y1; py < y2; py++)
                for (int px = x1; px < x2; px += 1024)
                {
                        unsigned long n = (unsigned long)(x2 - px < 1024 ? x2 - px : 1024);
                        unsigned int *into = t->pixels + (unsigned long)(py - t->oy) * t->pitch + (unsigned long)(px - t->ox);

                        memory_swizzle_rb_u32(run, frame->pixels + (unsigned long)(py - frame->y) * frame->pitch + (unsigned long)(px - frame->x), (positive)n, 0);
                        if (frame->blend == 2)
                                compositor_over_ground(into, t->pitch, run, n, n, 1, t->out, px, py);
                        else if (frame->blend)
                                memory_over_u32_rect(into, t->pitch, run, n, n, 1);
                        else
                                (t->out ? memory_copy_rect_out_u32 : memory_copy_rect_u32)(into, t->pitch, run, n, n, 1);
                }
}

// Whether two run rows hold the same runs.
static int compositor_runs_same(const struct compositor_run_row *one, const struct compositor_run_row *two)
{
        return one->count == two->count &&
               !memory_compare(one->run, two->run,
                               (one->count < COMPOSITOR_RUN_ROW ? one->count : COMPOSITOR_RUN_ROW) * sizeof(one->run[0]));
}

/*
        A rectangle composed from its rows' runs: each run filled, what lies between them copied, a run cut to the rectangle
        (skip is the picture's column its left edge is) and one cut to less than COMPOSITOR_RUNS_FILL pixels left to the copy.
        Rows that hold the same runs, as the rows of a band of one colour or of a line's blank end do, are one block: a call to
        fill each run of it and one to copy each gap, for as many rows as the block has.
*/
HOT static void compositor_runs_copy(unsigned int *restrict into, unsigned long into_pitch, const unsigned int *restrict from, unsigned long from_pitch,
                                     unsigned long width, unsigned long height, const struct compositor_run_row *restrict rows, unsigned long skip, int out)
{
        fn (*copy)(p32 address_to, positive, const p32 address_to, positive, positive, positive) = out ? memory_copy_rect_out_u32 : memory_copy_rect_u32;

        while (height)
        {
                unsigned long block = 1, at = 0, count = rows->count < COMPOSITOR_RUN_ROW ? rows->count : COMPOSITOR_RUN_ROW;

                while (block < height && compositor_runs_same(&rows[block], rows))
                        block++;
                for (unsigned long k = 0; k < count; k++)
                {
                        long a = (long)rows->run[k].x0 - (long)skip, b = (long)rows->run[k].x1 - (long)skip;

                        a = a < (long)at ? (long)at : a;
                        b = b > (long)width ? (long)width : b;
                        if (b - a < COMPOSITOR_RUNS_FILL)
                                continue;
                        if ((unsigned long)a > at)
                                copy(into + at, into_pitch, from + at, from_pitch, (unsigned long)a - at, block);
                        memory_fill_u32_rect(into + a, into_pitch, (unsigned long)(b - a), block, rows->run[k].colour);
                        at = (unsigned long)b;
                }
                if (at < width)
                        copy(into + at, into_pitch, from + at, from_pitch, width - at, block);
                into += block * into_pitch;
                from += block * from_pitch;
                rows += block;
                height -= block;
        }
}

// compositor_blit for a window whose runs are known: rows is the run row of the window's picture row 0.
HOT static void compositor_blit_runs(const struct compositor_target *restrict t, int x, int y, int width, int height,
                                     const unsigned int *restrict source, unsigned long pitch, const struct compositor_run_row *restrict rows)
{
        int x1, y1, x2, y2;

        if (!target_clip(t, x, y, width, height, &x1, &y1, &x2, &y2))
                return;
        // A caret's damage, a hover, a letter: what is copied in a few lines is not worth a row's runs.
        if (unlikely(x2 - x1 < COMPOSITOR_RUNS_LEAST_WIDTH || (long)(x2 - x1) * (long)(y2 - y1) < COMPOSITOR_RUNS_LEAST_AREA))
        {
                compositor_blit(t, x, y, width, height, source, pitch);
                return;
        }
        compositor_runs_copy(t->pixels + (unsigned long)(y1 - t->oy) * t->pitch + (unsigned long)(x1 - t->ox), t->pitch,
                             source + (unsigned long)(y1 - y) * pitch + (unsigned long)(x1 - x), pitch,
                             (unsigned long)(x2 - x1), (unsigned long)(y2 - y1), rows + (y1 - y), (unsigned long)(x1 - x), t->out);
}

/*
        A picture drawn at a size that is not its own, which only a window landing is (compositor_land): nearest
        neighbour, the source pixel under the centre of each target pixel. The walk is memory_resample_u32_rect in
        lib.c, the C it was measured against being resample_reference in test/checks.c; the source position steps in
        24-bit fixed point, and the step is rounded down, so the position never reaches the picture's last column or row.
*/
static void compositor_blit_scaled(const struct compositor_target *t, int x, int y, int width, int height,
                                   const unsigned int *source, unsigned long pitch, int source_w, int source_h, int swap)
{
        int x1, y1, x2, y2;

        if (width <= 0 || height <= 0 || source_w <= 0 || source_h <= 0 || !target_clip(t, x, y, width, height, &x1, &y1, &x2, &y2))
                return;
        if (swap)
        {
                // Never read back write-combined scanout memory: resample and swizzle in cached RAM chunks, then store out.
                unsigned int scratch[4096];
                int w = x2 - x1;
                fn (*copy)(p32 address_to, positive, const p32 address_to, positive, positive, positive) =
                    t->out ? memory_copy_rect_out_u32 : memory_copy_rect_u32;

                for (int cx = x1; cx < x2; cx += 1024)
                {
                        int cw = x2 - cx < 1024 ? x2 - cx : 1024;
                        int chunk = 4096 / cw;

                        for (int py = y1; py < y2; py += chunk)
                        {
                                int rows = y2 - py < chunk ? y2 - py : chunk;

                                memory_resample_u32_rect(scratch, (unsigned long)cw, (unsigned long)cw, (unsigned long)rows,
                                                         source, pitch, (unsigned long)source_w, (unsigned long)source_h,
                                                         (unsigned long)width, (unsigned long)height,
                                                         (unsigned long)(cx - x), (unsigned long)(py - y));
                                memory_swizzle_rb_u32(scratch, scratch, (positive)cw * (positive)rows, 0);
                                copy(t->pixels + (unsigned long)(py - t->oy) * t->pitch + (unsigned long)(cx - t->ox),
                                     (positive)t->pitch, scratch, (positive)cw, (positive)cw, (positive)rows);
                        }
                }
                (void)w;
                return;
        }
        memory_resample_u32_rect(t->pixels + (unsigned long)(y1 - t->oy) * t->pitch + (unsigned long)(x1 - t->ox), t->pitch,
                                 (unsigned long)(x2 - x1), (unsigned long)(y2 - y1), source, pitch,
                                 (unsigned long)source_w, (unsigned long)source_h, (unsigned long)width,
                                 (unsigned long)height, (unsigned long)(x1 - x), (unsigned long)(y1 - y));
}

// A frame whose contents are its picture at another size (a window landing), so they are scaled from it.
static int compositor_scaled(const struct compositor_frame *frame)
{
        return frame->source_w > 0 && frame->source_h > 0 && (frame->width != frame->source_w || frame->height != frame->source_h);
}

// The picture's pixel at dx, dy from a frame's contents' top left: the frame's own, or, a frame scaled, the one
// compositor_blit_scaled draws there: the source cell memory_resample_u32_rect's walk gives a frame drawn whole (the first position half a cell in, stepping by the
// floored step in 24 bit fractions), so that a corner's or a button's pixel is the contents' own and the card, which makes the whole frame's picture once, agrees.
static unsigned int compositor_picture_at(const struct compositor_frame *frame, int dx, int dy)
{
        unsigned long sx, sy;

        if (!frame->pixels || dx < 0 || dy < 0 || frame->width <= 0 || frame->height <= 0)
                return 0;
        sx = (unsigned long)dx, sy = (unsigned long)dy;
        if (compositor_scaled(frame))
        {
                unsigned long step_x = ((unsigned long)frame->source_w << 24) / (unsigned long)frame->width, step_y = ((unsigned long)frame->source_h << 24) / (unsigned long)frame->height;

                sx = ((((unsigned long)frame->source_w << 23) / (unsigned long)frame->width) + sx * step_x) >> 24;
                sy = ((((unsigned long)frame->source_h << 23) / (unsigned long)frame->height) + sy * step_y) >> 24;
                if (sx >= (unsigned long)frame->source_w)
                        sx = (unsigned long)frame->source_w - 1;
                if (sy >= (unsigned long)frame->source_h)
                        sy = (unsigned long)frame->source_h - 1;
        }
        else if (sx >= (unsigned long)frame->width || sy >= (unsigned long)frame->height)
                return 0;
        return frame->pixels[sy * frame->pitch + sx];
}

/*
        The minimise button: a disc the close button's size beside it, to its left, with the same gap between them. None
        where the close button is none, or where there is no room for both. A window with no close button (the
        launcher's, WINDOW_NO_CLOSE) has none either: it is put away by dismissing it. The close button's place does not
        change for any window, so a window that cannot minimise has its title bar as it was.
*/
static int compositor_minimize_box(const struct compositor_frame *frame, int *x, int *y, int *side)
{
        int bx, by, box, in = frame->ctl_side ? frame->ctl_in : UI_CLOSE_IN * frame->scale / 100;

        if (!frame->minimize || !compositor_close_box(frame, &bx, &by, &box) || frame->width < 2 * box + 3 * in + 4 * box)
                return 0;
        *side = box;
        *x = language_rtl() ? bx + box + in : bx - in - box;
        *y = by;
        return 1;
}

/*
        The ink of the close and minimise glyphs over the mean of a window's pixels under its close button
        (compositor_close_mean): the text ink of the theme whose paper is on the mean's side of lightness, the light theme's
        18181b on a light mean and the dark theme's ededef on a dark one, so over a window of the kit the glyphs are its own
        text's ink in either theme, and over any other picture they stand out 3.3 to 1 or more from the mean.
*/
// The ink of a frame's close glyphs: the side compositor_close_mean's hysteresis chose for its row (2 light, 1 dark), or the plain test of the mean
// for a frame that has none. A row's side changes only past the threshold by a margin (glass.c), so the glyphs do not alternate on a backdrop that
// sits at the threshold.
static unsigned int compositor_glyph_ink(const struct compositor_frame *frame)
{
        int light = frame->close_side ? frame->close_side == 2 : window_light(frame->close_mean);

        return (light ? ui_theme_dawning.role[UI_ON_SURFACE] : ui_theme_night.role[UI_ON_SURFACE]) & 0xffffffu;
}

/*
        The minimise button over a window's pixels: a dash across its disc, COMPOSITOR_MINIMIZE_IN in from each side and two
        logical pixels thick, in the close button's ink (compositor_glyph_ink), and, as the X, with nothing round it, so the
        two are one look. Drawn after the window's pixels, through the target's clip, as the close button is.
*/
static void compositor_minimize_draw(const struct compositor_target *t, const struct compositor_frame *frame)
{
        int mx, my, side, in = COMPOSITOR_MINIMIZE_IN * frame->scale / 100;

        if (!compositor_minimize_box(frame, &mx, &my, &side))
                return;
        compositor_fill(t, mx + in, my + side / 2 - compositor_px1(frame->scale), side - 2 * in, 2 * compositor_px1(frame->scale),
                        compositor_glyph_ink(frame));
}

// A title's length in characters, the bytes that begin one, to its end or the listing's.
static unsigned char compositor_title_length(const char *title, unsigned int most)
{
        unsigned int count = 0;

        for (unsigned int at = 0; at < most && title[at]; at++)
                count += ((unsigned char)title[at] & 0xc0) != 0x80;
        return (unsigned char)(count > 255 ? 255 : count);
}

// A panel frame's mark: its window's lit and put-away bits, the button's lit one, and none for the tray.
static unsigned int compositor_panel_mark(const struct compositor_frame *frame)
{
        if (frame->slot == TASKBAR_LAUNCHER)
                return frame->launcher_lit ? COMPOSITOR_TAB_LIT : 0;
        return frame->slot >= 0 && frame->slot < (int)frame->mark_count ? frame->marks[frame->slot] : 0;
}

/*
        One tab, its rectangle x, y, width, height: drawn with the taskbar's ink.
*/

/*
        A window's corners are quarters of a circle: the line's outside at
        the radius, the contents' inside it by the line's width. A mask is
        the top left quarter, each pixel's share of its sixteen sample
        points inside the circle, made once for a radius and kept, the
        outside's and the inside's alike; the other three corners read it
        mirrored.
*/
// Every radius's mask in one block, radius r at the sum of the squares below it: the masks of every radius up to
// COMPOSITOR_MASK_MOST, 299536 bytes, of which only the pages of the radii drawn are ever written (a window's radius
// is eight to its scale, four times at most, and a finger's mark is COMPOSITOR_SPOT to its scale). The mirrored masks of
// every radius are a second block of the same size, COMPOSITOR_MASKS_BYTES after the first (compositor_corner_mirror).
#define COMPOSITOR_MASK_MOST 96
#define COMPOSITOR_MASKS_BYTES (COMPOSITOR_MASK_MOST * (COMPOSITOR_MASK_MOST + 1) * (2 * COMPOSITOR_MASK_MOST + 1) / 6)
// Mapped when the first is wanted, not kept in the image: the address space of every program that links this is
// the image's, and a shell under a 12 MiB cap has none to spare.
static void *compositor_map_zeroed(unsigned long bytes);
static unsigned char *compositor_corner_masks;
static unsigned char compositor_corner_made[COMPOSITOR_MASK_MOST + 1];
static unsigned char compositor_corner_none[COMPOSITOR_MASK_MOST * COMPOSITOR_MASK_MOST];

static const unsigned char *compositor_corner_mask(int radius)
{
        unsigned char *mask;

        if (radius < 1 || radius > COMPOSITOR_MASK_MOST)
                return compositor_corner_none;
        if (!compositor_corner_masks)
        {
                compositor_corner_masks = compositor_map_zeroed(2 * COMPOSITOR_MASKS_BYTES);
                if (!compositor_corner_masks)
                        return compositor_corner_none;
        }
        mask = compositor_corner_masks + (unsigned long)(radius - 1) * radius * (2 * radius - 1) / 6;

        if (!compositor_corner_made[radius])
        {
                for (int y = 0; y < radius; y++)
                        for (int x = 0; x < radius; x++)
                        {
                                int inside = 0;

                                // 16x16 supersampling (in 32nds of a pixel, sample centres odd, circle centre at 32*radius) for smooth 256-level AA coverage.
                                for (int sy = 0; sy < 16; sy++)
                                        for (int sx = 0; sx < 16; sx++)
                                        {
                                                int dx = 32 * radius - (32 * x + 2 * sx + 1);
                                                int dy = 32 * radius - (32 * y + 2 * sy + 1);

                                                inside += dx * dx + dy * dy <= 1024 * radius * radius;
                                        }
                                mask[y * radius + x] = (unsigned char)((inside * 255 + 128) >> 8);
                        }
                // The same quarter read backwards along each row, where the corner is on the right: made with it,
                // so the parallel bands only ever read the masks.
                for (int y = 0; y < radius; y++)
                        for (int x = 0; x < radius; x++)
                                mask[COMPOSITOR_MASKS_BYTES + y * radius + x] = mask[y * radius + radius - 1 - x];
                compositor_corner_made[radius] = 1;
        }
        return mask;
}

// The mirrored mask of a radius: mirror[y * radius + x] is the mask's own [y * radius + radius - 1 - x], so a corner on
// the right reads its row forward as a corner on the left does.
static const unsigned char *compositor_corner_mirror(int radius)
{
        const unsigned char *mask = compositor_corner_mask(radius);

        return mask == compositor_corner_none ? compositor_corner_none : mask + COMPOSITOR_MASKS_BYTES;
}

// The rectangle a frame covers: its contents and the line round them.
static void compositor_outline(const struct compositor_frame *frame, int *x, int *y, int *width, int *height)
{
        int line = frame->builtin || frame->line < 0 ? 0 : frame->line;

        *x = frame->x - line;
        *y = frame->y - line;
        *width = frame->width + 2 * line;
        *height = frame->height + 2 * line;
}

/*
        A frame's radius as it is drawn, the line's outside: at least the
        line's width so the line has corners of its own,
        at most half the smaller side and the scratch's.
*/
static int compositor_radius(const struct compositor_frame *frame)
{
        int x, y, width, height, line = frame->builtin || frame->line < 0 ? 0 : frame->line;
        int radius = frame->radius <= 0 ? 0 : frame->radius < line ? line : frame->radius;

        compositor_outline(frame, &x, &y, &width, &height);
        radius = radius > width / 2 ? width / 2 : radius;
        radius = radius > height / 2 ? height / 2 : radius;
        return radius < 0 ? 0 : radius > COMPOSITOR_RADIUS_MOST ? COMPOSITOR_RADIUS_MOST : radius;
}

/*
        Each channel of ground and ink mixed by cover (0 the ground, 255 the ink): (ground * (255 - cover) + ink * cover + 127)
        / 255, rounded down, the top byte of either left out. The ends are the colours themselves: at a cover of none the sum
        is 255 * ground + 127, whose quotient is the ground, and at all of it the ink's. Between, the three
        channels are worked in one word, sixteen bits a lane: a lane's sum is at most 255 * 255 + 127, so none carries
        into the next, and the division is (x + 1 + (x >> 8)) >> 8 in every lane, exact for every sum up to 65534.
*/
static unsigned int compositor_mix(unsigned int ground, unsigned int ink, unsigned int cover)
{
        const unsigned long long low = 0xff00ff00ffull, one = 0x100010001ull;
        unsigned long long g, i, x;

        if (cover == 0)
                return ground & 0xffffffu;
        if (cover >= 255)
                return ink & 0xffffffu;
        g = (ground & 0xffu) | (unsigned long long)(ground & 0xff00u) << 8 | (unsigned long long)(ground & 0xff0000u) << 16;
        i = (ink & 0xffu) | (unsigned long long)(ink & 0xff00u) << 8 | (unsigned long long)(ink & 0xff0000u) << 16;
        x = g * (255 - cover) + i * cover + 127 * one;
        x += one + ((x >> 8) & low);
        x = (x >> 8) & low;
        return (unsigned int)((x & 0xff) | (x >> 8 & 0xff00) | (x >> 16 & 0xff0000));
}

// A target drawn on through a clip of its own: the rectangle, and what of it the target allows.
static struct compositor_target compositor_clipped(const struct compositor_target *t, int x, int y, int width,
                                                   int height)
{
        struct compositor_target part = *t;

        if (!target_clip(t, x, y, width, height, &part.x1, &part.y1, &part.x2, &part.y2))
        {
                if (part.x2 < part.x1)
                        part.x2 = part.x1;
                if (part.y2 < part.y1)
                        part.y2 = part.y1;
        }
        return part;
}

/*
        How much of each pixel of a close button the X's strokes cover, in
        sixteenths (four by four samples): the geometry of the button alone,
        its side and its scale, so made once for them (compositor_close_ready,
        before the scene's bands) and read for every window's button at every
        present, where the sixteen samples a pixel were most of a present's
        cost after the copy.
*/
#define COMPOSITOR_CLOSE_MOST (UI_CLOSE * 8)

static struct
{
        int side, half;
        unsigned char cross[COMPOSITOR_CLOSE_MOST * COMPOSITOR_CLOSE_MOST];
} compositor_close_cover;

// The share of the sixteen sample points of pixel x, y of a close button side wide that are inside the X's strokes, half each stroke's half width.
static unsigned int compositor_close_sample(int side, int half, int x, int y)
{
        int arm = side * 2 / 7;
        unsigned int cross = 0;

        // In eighths of a pixel from the button's middle, sample centres odd.
        for (int sy = 0; sy < 4; sy++)
                for (int sx = 0; sx < 4; sx++)
                {
                        int dx = 8 * x + 2 * sx + 1 - 4 * side, dy = 8 * y + 2 * sy + 1 - 4 * side;
                        int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
                        int d1 = dx - dy, d2 = dx + dy;

                        d1 = d1 < 0 ? -d1 : d1;
                        d2 = d2 < 0 ? -d2 : d2;
                        cross += ax <= 8 * arm && ay <= 8 * arm && (d1 <= 11 * half || d2 <= 11 * half);
                }
        return cross;
}

// The cover of a frame's button, made where it is not already for its side and scale.
static void compositor_close_ready(const struct compositor_frame *frame)
{
        int bx, by, side, half = compositor_px1(frame->scale);

        if (!compositor_close_box(frame, &bx, &by, &side) || side > COMPOSITOR_CLOSE_MOST ||
            (compositor_close_cover.side == side && compositor_close_cover.half == half))
                return;
        for (int y = 0; y < side; y++)
                for (int x = 0; x < side; x++)
                        compositor_close_cover.cross[y * side + x] = (unsigned char)compositor_close_sample(side, half, x, y);
        compositor_close_cover.side = side;
        compositor_close_cover.half = half;
}

/*
        The close button over a window's pixels: an X in the glyph ink (compositor_glyph_ink) and nothing round it, as the
        minimise button's dash has nothing round it, so the two are one look. Each pixel is the window's own mixed with the
        ink by the share of its sixteen sample points inside the strokes. What is under it is read from the window's pixels,
        which are known, and not from the target. Drawn last, after the round corners, through the target's clip, so the
        scene's pieces and its corners' scratch both have it.
*/
static void compositor_close_draw(const struct compositor_target *t, const struct compositor_frame *frame)
{
        int bx, by, side, x1, y1, x2, y2;

        if (!compositor_close_box(frame, &bx, &by, &side) || !target_clip(t, bx, by, side, side, &x1, &y1, &x2, &y2))
                return;

        unsigned int ink = compositor_glyph_ink(frame);
        int half = compositor_px1(frame->scale); // half the X's stroke
        int made = compositor_close_cover.side == side && compositor_close_cover.half == half;
        const unsigned int *picture = compositor_scaled(frame) ? 0 : frame->pixels;

        for (int py = y1; py < y2; py++)
                for (int px = x1; px < x2; px++)
                {
                        unsigned int cross = made ? compositor_close_cover.cross[(py - by) * side + (px - bx)]
                                                  : compositor_close_sample(side, half, px - bx, py - by);

                        if (!cross)
                                continue;

                        unsigned int under = picture ? picture[(unsigned long)(py - frame->y) * frame->pitch + (unsigned long)(px - frame->x)]
                                                     : compositor_picture_at(frame, px - frame->x, py - frame->y);

                        if (frame->swap)
                                under = (under & 0xff00ff00u) | ((under >> 16) & 0xffu) | ((under & 0xffu) << 16);
                        t->pixels[(unsigned long)(py - t->oy) * t->pitch + (unsigned long)(px - t->ox)] = compositor_mix(under, ink, cross * 255 / 16);
                }
}

static void compositor_blit_scaled_blend(const struct compositor_target *t, const struct compositor_frame *frame)
{
        int x = frame->x, y = frame->y, width = frame->width, height = frame->height;
        int x1, y1, x2, y2;

        if (width <= 0 || height <= 0 || frame->source_w <= 0 || frame->source_h <= 0 || !target_clip(t, x, y, width, height, &x1, &y1, &x2, &y2))
                return;
        if (frame->blend != 2)
                compositor_reading(t);
        {
                unsigned int scratch[4096];

                for (int cx = x1; cx < x2; cx += 1024)
                {
                        int cw = x2 - cx < 1024 ? x2 - cx : 1024;
                        int chunk = 4096 / cw;

                        for (int py = y1; py < y2; py += chunk)
                        {
                                int rows = y2 - py < chunk ? y2 - py : chunk;
                                unsigned int *into = t->pixels + (unsigned long)(py - t->oy) * t->pitch + (unsigned long)(cx - t->ox);

                                memory_resample_u32_rect(scratch, (unsigned long)cw, (unsigned long)cw, (unsigned long)rows,
                                                         frame->pixels, frame->pitch,
                                                         (unsigned long)frame->source_w, (unsigned long)frame->source_h,
                                                         (unsigned long)width, (unsigned long)height,
                                                         (unsigned long)(cx - x), (unsigned long)(py - y));
                                if (frame->swap)
                                        memory_swizzle_rb_u32(scratch, scratch, (positive)cw * (positive)rows, 0);
                                if (frame->blend == 2)
                                        compositor_over_ground(into, t->pitch, scratch, (unsigned long)cw, (unsigned long)cw, (unsigned long)rows, t->out, cx, py);
                                else
                                        memory_over_u32_rect(into, t->pitch, scratch, (unsigned long)cw, (unsigned long)cw, (unsigned long)rows);
                        }
                }
        }
}

// What is inside a frame's line, through the target's clip: a window's pixels, or one of the panel's tabs.
static void compositor_contents(const struct compositor_target *t, const struct compositor_frame *frame)
{
        // A frame with no picture is its line and corners only (a grid tile's border), unless it carries a solid backdrop fill.
        if (!frame->builtin && !frame->pixels)
        {
                if (frame->fill)
                        compositor_fill(t, frame->x, frame->y, frame->width, frame->height, frame->fill);
                return;
        }
        if (frame->builtin)
                compositor_fill(t, frame->x, frame->y, frame->width, frame->height, taskbar_tab_ink(((int)(frame->slot)), ((unsigned int)(compositor_panel_mark(frame)))));
        else if (frame->dim && !frame->swap && !compositor_scaled(frame) && compositor_dim.dark)
        {
                // Over the ground and dimmed with it, whatever the target held there (compositor_dim).
                int x1, y1, x2, y2;

                if (target_clip(t, frame->x, frame->y, frame->width, frame->height, &x1, &y1, &x2, &y2))
                        compositor_dim_rect(t, x1, y1, x2, y2, frame->pixels + (unsigned long)(y1 - frame->y) * frame->pitch + (unsigned long)(x1 - frame->x),
                                            frame->pitch);
        }
        else if (frame->swap && !compositor_scaled(frame))
                compositor_blit_swapped(t, frame);
        else if (frame->blend)
        {
                if (compositor_scaled(frame))
                        compositor_blit_scaled_blend(t, frame);
                else
                        compositor_blit_blend(t, frame->x, frame->y, frame->width, frame->height, frame->pixels, frame->pitch,
                                              frame->blend == 2);
        }
        else if (compositor_scaled(frame))
                compositor_blit_scaled(t, frame->x, frame->y, frame->width, frame->height, frame->pixels, frame->pitch,
                                       frame->source_w, frame->source_h, frame->swap);
        else if (frame->runs)
                compositor_blit_runs(t, frame->x, frame->y, frame->width, frame->height, frame->pixels, frame->pitch, frame->runs);
        else
                compositor_blit(t, frame->x, frame->y, frame->width, frame->height, frame->pixels, frame->pitch);
}

/*
        A frame drawn over what the target holds: a window -- its line, then
        its pixels -- or a tab of the panel. Square, the line is four bands
        and the contents one rectangle. Round, the contents are a cross that
        leaves out the four corner squares of the line's radius, the line is
        four bands between them, and in each round corner's square a pixel
        is the target's with the line's outside mixed over it by the outer
        mask and the contents' mixed over that by the inner one: the one
        place anything here reads the target, which the scene makes sure is
        memory of its own and never the scanout. A corner the frame keeps
        square is its line and its contents as they are.
*/
/*
        What of a frame's line is lit (frame->lit), over the line between the corner squares: an edge held whole, a
        corner held as COMPOSITOR_LIT_REACH of each of its two edges from the corner's square (its arc is lit with the
        corners, compositor_corner_lit), or every edge.
*/
struct canvas_box
{
        int x, y, w, h;
};

/*
        Pure geometry of a frame's lit border segments between its corner squares: an edge held whole, a corner held as
        COMPOSITOR_LIT_REACH of each of its two edges from the corner's square (its arc is lit with the corners,
        compositor_corner_lit), or every edge. Shared by CPU and GPU emission.
*/
static unsigned int canvas_lit_segments(const struct compositor_frame *f, int ox, int oy, int ow, int oh,
                                        int r, int b, struct canvas_box out[4])
{
        unsigned int lit = f->lit & COMPOSITOR_LIT_ALL ? 15u : f->lit, n = 0;
        int across = lit & (COMPOSITOR_LIT_LEFT | COMPOSITOR_LIT_RIGHT), down = lit & (COMPOSITOR_LIT_TOP | COMPOSITOR_LIT_BOTTOM);
        int corner = across && down && !(f->lit & COMPOSITOR_LIT_ALL), reach = COMPOSITOR_LIT_REACH * f->scale / 100;
        int wide = ow - 2 * r, tall = oh - 2 * r;
        int seg_w = corner && reach < wide ? reach : wide, seg_h = corner && reach < tall ? reach : tall;
        int from_x = corner && (lit & COMPOSITOR_LIT_RIGHT) ? ox + ow - r - seg_w : ox + r;
        int from_y = corner && (lit & COMPOSITOR_LIT_BOTTOM) ? oy + oh - r - seg_h : oy + r;

        if (lit & COMPOSITOR_LIT_TOP)
                out[n++] = (struct canvas_box){from_x, oy, seg_w, b};
        if (lit & COMPOSITOR_LIT_BOTTOM)
                out[n++] = (struct canvas_box){from_x, oy + oh - b, seg_w, b};
        if (lit & COMPOSITOR_LIT_LEFT)
                out[n++] = (struct canvas_box){ox, from_y, b, seg_h};
        if (lit & COMPOSITOR_LIT_RIGHT)
                out[n++] = (struct canvas_box){ox + ow - b, from_y, b, seg_h};
        return n;
}

// Whether corner (bit 0 the right, bit 1 the bottom) is lit: every edge is, or both of the edges that meet there.
static int compositor_corner_lit(const struct compositor_frame *frame, int corner)
{
        return (frame->lit & COMPOSITOR_LIT_ALL) ||
               ((frame->lit & (corner & 1 ? COMPOSITOR_LIT_RIGHT : COMPOSITOR_LIT_LEFT)) &&
                (frame->lit & (corner & 2 ? COMPOSITOR_LIT_BOTTOM : COMPOSITOR_LIT_TOP)));
}

/*
        Unified frame emission sink: drives both CPU drawing (compositor_draw_with) and GPU scene record emission
        (compositor_gpu_frame) from the exact same pure-geometry decomposition of borders, lit edges, content cross,
        square/round corners, and window chrome buttons.
*/
struct canvas_sink
{
        void (*fill)(void *ctx, int x, int y, int w, int h, unsigned int colour);
        void (*contents)(void *ctx, const struct compositor_frame *f, unsigned int tab, int x, int y, int w, int h);
        int (*round_corner)(void *ctx, const struct compositor_frame *f, int corner, int r, int b, int ri,
                            int cx, int cy, int sx1, int sy1, int sx2, int sy2, unsigned int edge, unsigned int tab);
        int (*lit_corner)(void *ctx, const struct compositor_frame *f, int corner, int r, int thick,
                          int cx, int cy, unsigned int ink);
        int (*buttons)(void *ctx, const struct compositor_frame *f);
};

static int canvas_emit_lit_over(const struct canvas_sink *sink, void *ctx, const struct compositor_frame *f,
                                int ox, int oy, int ow, int oh, int r)
{
        struct canvas_box segs[4];
        int thick = f->lit_w;
        unsigned int n = canvas_lit_segments(f, ox, oy, ow, oh, r, thick, segs);

        for (unsigned int i = 0; i < n; i++)
                sink->fill(ctx, segs[i].x, segs[i].y, segs[i].w, segs[i].h, f->lit_ink);
        for (int corner = 0; r && corner < 4; corner++)
        {
                int cx = corner & 1 ? ox + ow - r : ox, cy = corner & 2 ? oy + oh - r : oy;

                if (!compositor_corner_lit(f, corner))
                        continue;
                if (f->square & (1 << corner))
                {
                        int top = corner & 2 ? oy + oh - thick : oy, left = corner & 1 ? ox + ow - thick : ox;

                        sink->fill(ctx, cx, top, r, thick, f->lit_ink & 0xffffffu);
                        sink->fill(ctx, left, cy, thick, r, f->lit_ink & 0xffffffu);
                        continue;
                }
                if (!sink->lit_corner(ctx, f, corner, r, thick, cx, cy, f->lit_ink))
                        return 0;
        }
        return 1;
}

// A shaped window (compositor_row_shape): its picture in each rectangle of its shape, at the frame's size, and nothing else.
static int canvas_emit_shaped(const struct canvas_sink *sink, void *ctx, const struct compositor_frame *f)
{
        long pw = f->shape_w > 0 ? f->shape_w : f->width, ph = f->shape_h > 0 ? f->shape_h : f->height;

        for (unsigned int at = 0; at < f->shape_count && pw > 0 && ph > 0; at++)
        {
                long x1 = f->shape[at][0], y1 = f->shape[at][1], x2 = x1 + f->shape[at][2], y2 = y1 + f->shape[at][3];

                x1 = (x1 < 0 ? 0 : x1) * f->width / pw, x2 = (x2 > pw ? pw : x2) * f->width / pw;
                y1 = (y1 < 0 ? 0 : y1) * f->height / ph, y2 = (y2 > ph ? ph : y2) * f->height / ph;
                if (x2 > x1 && y2 > y1)
                        sink->contents(ctx, f, 0, f->x + (int)x1, f->y + (int)y1, (int)(x2 - x1), (int)(y2 - y1));
        }
        return 1;
}

static int canvas_emit_frame(const struct canvas_sink *sink, void *ctx, const struct compositor_frame *f, int r)
{
        int x = f->x, y = f->y, w = f->width, h = f->height, ox, oy, ow, oh, b, ri;
        unsigned int tab = f->builtin ? taskbar_tab_ink(f->slot, compositor_panel_mark(f)) : 0;

        if (f->shaped)
                return canvas_emit_shaped(sink, ctx, f);
        compositor_outline(f, &ox, &oy, &ow, &oh);
        b = x - ox;
        ri = r > b ? r - b : 0;
        if (b)
        {
                sink->fill(ctx, ox + r, oy, ow - 2 * r, b, f->edge);
                sink->fill(ctx, ox + r, y + h, ow - 2 * r, b, f->edge);
                sink->fill(ctx, ox, oy + r, b, oh - 2 * r, f->edge);
                sink->fill(ctx, x + w, oy + r, b, oh - 2 * r, f->edge);
                if (f->lit && f->lit_w <= b)
                {
                        struct canvas_box segs[4];
                        unsigned int n = canvas_lit_segments(f, ox, oy, ow, oh, r, b, segs);

                        for (unsigned int i = 0; i < n; i++)
                                sink->fill(ctx, segs[i].x, segs[i].y, segs[i].w, segs[i].h, f->lit_ink);
                }
        }
        if (!r)
        {
                sink->contents(ctx, f, tab, x, y, w, h);
                if (b && f->lit && f->lit_w > b && !canvas_emit_lit_over(sink, ctx, f, ox, oy, ow, oh, r))
                        return 0;
                return sink->buttons(ctx, f);
        }
        sink->contents(ctx, f, tab, x + ri, y, w - 2 * ri, h);
        sink->contents(ctx, f, tab, x, y + ri, ri, h - 2 * ri);
        sink->contents(ctx, f, tab, x + w - ri, y + ri, ri, h - 2 * ri);
        for (int corner = 0; corner < 4; corner++)
        {
                int cx = corner & 1 ? ox + ow - r : ox, cy = corner & 2 ? oy + oh - r : oy;
                int sx1 = cx > x ? cx : x, sx2 = cx + r < x + w ? cx + r : x + w;
                int sy1 = cy > y ? cy : y, sy2 = cy + r < y + h ? cy + r : y + h;
                int picture = f->builtin || f->pixels != 0 || f->fill != 0;
                unsigned int edge = f->lit && compositor_corner_lit(f, corner) ? f->lit_ink : f->edge;

                if (f->square & (1 << corner))
                {
                        if (b && picture)
                                sink->fill(ctx, cx, cy, r, r, edge);
                        else if (b)
                        {
                                int top = corner & 2 ? oy + oh - b : oy, left = corner & 1 ? ox + ow - b : ox;

                                sink->fill(ctx, cx, top, r, b, edge);
                                sink->fill(ctx, left, cy, b, r, edge);
                        }
                        sink->contents(ctx, f, tab, sx1, sy1, sx2 - sx1, sy2 - sy1);
                        continue;
                }
                if (!sink->round_corner(ctx, f, corner, r, b, ri, cx, cy, sx1, sy1, sx2, sy2, edge, tab))
                        return 0;
        }
        if (b && f->lit && f->lit_w > b && !canvas_emit_lit_over(sink, ctx, f, ox, oy, ow, oh, r))
                return 0;
        return sink->buttons(ctx, f);
}

/*
        A lit round corner drawn over the contents, where the lit width (frame->lit_w) is more than the line: the ring
        between the corner's outline and the outline cut lit_w in, in the lit ink, a row at a time as compositor_corner_rows
        makes its line (the same masks, the outer less the inner). Nothing else of the frame is drawn here.
*/
static void compositor_lit_corner(const struct compositor_target *t, const struct compositor_frame *frame, int corner, int r,
                                  int thick, unsigned int ink)
{
        int ox, oy, ow, oh, ri = r > thick ? r - thick : 0, right = corner & 1, down = (corner & 2) != 0;
        const unsigned char *outer = right ? compositor_corner_mirror(r) : compositor_corner_mask(r);
        const unsigned char *inner = ri ? (right ? compositor_corner_mirror(ri) : compositor_corner_mask(ri)) : 0;
        unsigned int ink_row[COMPOSITOR_RADIUS_MOST];
        unsigned char ring[COMPOSITOR_RADIUS_MOST];
        int cx, cy, x1, y1, x2, y2;

        compositor_outline(frame, &ox, &oy, &ow, &oh);
        cx = right ? ox + ow - r : ox;
        cy = down ? oy + oh - r : oy;
        if (!target_clip(t, cx, cy, r, r, &x1, &y1, &x2, &y2))
                return;
        compositor_reading(t);
        memory_fill_u32(ink_row, (positive)(x2 - x1), ink & 0xffffffu);
        for (int py = y1; py < y2; py++)
        {
                int my = down ? cy + r - 1 - py : py - cy;
                unsigned int *at = t->pixels + (unsigned long)(py - t->oy) * t->pitch + (unsigned long)(x1 - t->ox);

                for (int k = 0; k < x2 - x1; k++)
                {
                        int col = x1 - cx + k, iy = my - thick, ix = right ? col : col - thick;
                        unsigned int oc = outer[(unsigned long)my * r + col], ic = 0;

                        if (ri && iy >= 0 && iy < ri && ix >= 0 && ix < ri)
                                ic = inner[(unsigned long)iy * ri + ix];
                        ring[k] = oc > ic ? (unsigned char)(oc - ic) : 0;
                }
                canvas_mix_linear_row(at, ink_row, ring, (positive)(x2 - x1));
        }
}

/*
        One round corner's square, a row at a time, for a frame whose contents are its picture at its own size or a tab's
        ink (a scaled picture keeps the pixel loop in canvas_cpu_round_corner). Each row is two calls of memory_mix_u32_row,
        the same two mixes the pixel loop makes in the same order: the line's outside over the target by the outer
        mask, over the edge, then, where the row is inside the contents, the contents over that by the inner mask (or
        the outer where there is no line). A corner on the right reads the mirrored masks forward, so every call's
        covers and inks are plain runs. The ink rows are made here, on the stack, so bands drawn at once share nothing.
*/
static void compositor_corner_rows(const struct compositor_target *t, const struct compositor_frame *frame, int corner,
                                   int r, int b, unsigned int edge, unsigned int tab)
{
        int x = frame->x, y = frame->y, w = frame->width, h = frame->height, ox, oy, ow, oh;
        int ri = r > b ? r - b : 0, right = corner & 1, down = (corner & 2) != 0;
        const unsigned char *outer = right ? compositor_corner_mirror(r) : compositor_corner_mask(r);
        const unsigned char *inner = ri ? (right ? compositor_corner_mirror(ri) : compositor_corner_mask(ri)) : 0;
        unsigned int edge_row[COMPOSITOR_RADIUS_MOST], tab_row[COMPOSITOR_RADIUS_MOST];
        int cx, cy, x1, y1, x2, y2, sx1, sx2;

        compositor_outline(frame, &ox, &oy, &ow, &oh);
        cx = right ? ox + ow - r : ox;
        cy = down ? oy + oh - r : oy;
        if (!target_clip(t, cx, cy, r, r, &x1, &y1, &x2, &y2))
                return;
        compositor_reading(t);
        // Every row has the same columns, so the inks that are not a picture are made once.
        sx1 = x1 > x ? x1 : x;
        sx2 = x2 < x + w ? x2 : x + w;
        if (b && x2 > x1)
                memory_fill_u32(edge_row, (positive)(x2 - x1), edge & 0xffffffu);
        if ((frame->builtin || (!frame->pixels && frame->fill)) && sx2 > sx1)
                memory_fill_u32(tab_row, (positive)(sx2 - sx1), frame->builtin ? tab : frame->fill);
        for (int py = y1; py < y2; py++)
        {
                int my = down ? cy + r - 1 - py : py - cy;
                unsigned int *at = t->pixels + (unsigned long)(py - t->oy) * t->pitch + (unsigned long)(x1 - t->ox);

                if (b && !frame->builtin && !frame->pixels && !frame->fill)
                {
                        // A border only (a grid tile's): the line's cover is the outer shape's less the inner's, so the square
                        // inside the line is not painted; a picture is what covers it for a frame that has one.
                        unsigned char ring[COMPOSITOR_RADIUS_MOST];

                        for (int k = 0; k < x2 - x1; k++)
                        {
                                int col = x1 - cx + k, iy = my - b, ix = right ? col : col - b;
                                unsigned int oc = outer[(unsigned long)my * r + col], ic = 0;

                                if (ri && iy >= 0 && iy < ri && ix >= 0 && ix < ri)
                                        ic = inner[(unsigned long)iy * ri + ix];
                                ring[k] = oc > ic ? (unsigned char)(oc - ic) : 0;
                        }
                        canvas_mix_linear_row(at, edge_row, ring, (positive)(x2 - x1));
                }
                else if (b)
                        canvas_mix_linear_row(at, edge_row, outer + (unsigned long)my * r + (x1 - cx), (positive)(x2 - x1));
                if (py >= y && py < y + h && ri && sx2 > sx1 && (frame->builtin || frame->pixels || frame->fill))
                {
                        int kx = sx1 - cx;
                        const unsigned char *cover;
                        const unsigned int *row;
                        unsigned int sw[COMPOSITOR_RADIUS_MOST];

                        if (!b)
                                cover = outer + (unsigned long)my * r + kx;
                        else if (right)
                                cover = inner + (unsigned long)(my - b) * ri + kx;
                        else
                                cover = inner + (unsigned long)(my - b) * ri + (kx - b);
                        if (frame->builtin || !frame->pixels)
                                row = tab_row;
                        else
                        {
                                row = frame->pixels + (unsigned long)(py - y) * frame->pitch + (unsigned long)(sx1 - x);
                                if (frame->swap)
                                        memory_swizzle_rb_u32(sw, row, (positive)(sx2 - sx1), 0), row = sw;
                        }
                        canvas_mix_linear_row(t->pixels + (unsigned long)(py - t->oy) * t->pitch + (unsigned long)(sx1 - t->ox),
                                              row, cover, (positive)(sx2 - sx1));
                }
        }
}

static void canvas_cpu_fill(void *ctx, int x, int y, int w, int h, unsigned int colour)
{
        compositor_fill((const struct compositor_target *)ctx, x, y, w, h, colour);
}

static void canvas_cpu_contents(void *ctx, const struct compositor_frame *f, unsigned int tab, int x, int y, int w, int h)
{
        struct compositor_target part = compositor_clipped((const struct compositor_target *)ctx, x, y, w, h);

        (void)tab;
        if (part.x2 > part.x1 && part.y2 > part.y1)
                compositor_contents(&part, f);
}

static int canvas_cpu_round_corner(void *ctx, const struct compositor_frame *f, int corner, int r, int b, int ri,
                                   int cx, int cy, int sx1, int sy1, int sx2, int sy2, unsigned int edge, unsigned int tab)
{
        const struct compositor_target *t = (const struct compositor_target *)ctx;
        int x = f->x, y = f->y, w = f->width, h = f->height, x1, y1, x2, y2;

        (void)sx1, (void)sy1, (void)sx2, (void)sy2;
        if (!target_clip(t, cx, cy, r, r, &x1, &y1, &x2, &y2))
                return 1;
        if (f->builtin || (!compositor_scaled(f) && !f->blend))
        {
                compositor_corner_rows(t, f, corner, r, b, edge, tab);
                return 1;
        }
        compositor_reading(t);
        {
                const unsigned char *outer = compositor_corner_mask(r), *inner = ri ? compositor_corner_mask(ri) : 0;
                int scaled = compositor_scaled(f);
                const unsigned int *picture = scaled ? 0 : f->pixels;
                unsigned long step_x = 0, step_y = 0, base_x = 0, base_y = 0;

                if (scaled && w > 0 && h > 0)
                {
                        step_x = ((unsigned long)f->source_w << 24) / (unsigned long)w;
                        step_y = ((unsigned long)f->source_h << 24) / (unsigned long)h;
                        base_x = ((unsigned long)f->source_w << 23) / (unsigned long)w;
                        base_y = ((unsigned long)f->source_h << 23) / (unsigned long)h;
                }
                for (int py = y1; py < y2; py++)
                {
                        int in_y = py >= y && py < y + h;
                        const unsigned int *src_row = !in_y || f->builtin ? 0
                                                      : picture ? picture + (unsigned long)(py - y) * f->pitch
                                                                : f->pixels + ((base_y + (unsigned long)(py - y) * step_y) >> 24) * f->pitch;

                        for (int px = x1; px < x2; px++)
                        {
                                int mx = corner & 1 ? cx + r - 1 - px : px - cx, my = corner & 2 ? cy + r - 1 - py : py - cy;
                                unsigned int cover = outer[my * r + mx];
                                unsigned int *at = t->pixels + (unsigned long)(py - t->oy) * t->pitch + (unsigned long)(px - t->ox);
                                unsigned int pixel = *at;

                                int inside = in_y && px >= x && px < x + w;
                                unsigned int in = inside ? (!b ? cover : inner ? inner[(my - b) * ri + (mx - b)] : 0) : 0;

                                if (cover && b)
                                {
                                        unsigned int edge_cov = !f->blend ? cover
                                                                          : (in >= 255u || cover <= in) ? 0u
                                                                                                        : ((cover - in) * 255u + (255u - in) / 2u) / (255u - in);
                                        if (edge_cov)
                                                pixel = canvas_mix_linear(pixel, edge & 0xffffffu, edge_cov);
                                }
                                if (inside)
                                {
                                        unsigned int ink = f->builtin ? tab
                                                           : picture  ? src_row[px - x]
                                                                      : src_row[(base_x + (unsigned long)(px - x) * step_x) >> 24];

                                        if (f->swap && !f->builtin)
                                                ink = (ink & 0xff00ff00u) | ((ink >> 16) & 0xffu) | ((ink & 0xffu) << 16);
                                        if (f->blend)
                                                pixel = compositor_over_weighted(pixel, ink, in);
                                        else
                                                pixel = in == 255 ? ink : in ? canvas_mix_linear(pixel, ink, in) : pixel;
                                }
                                *at = pixel;
                        }
                }
        }
        return 1;
}

static int canvas_cpu_lit_corner(void *ctx, const struct compositor_frame *f, int corner, int r, int thick,
                                 int cx, int cy, unsigned int ink)
{
        (void)cx, (void)cy;
        compositor_lit_corner((const struct compositor_target *)ctx, f, corner, r, thick, ink);
        return 1;
}

static int canvas_cpu_buttons(void *ctx, const struct compositor_frame *f)
{
        const struct compositor_target *t = (const struct compositor_target *)ctx;

        compositor_close_draw(t, f);
        compositor_minimize_draw(t, f);
        return 1;
}

static const struct canvas_sink canvas_cpu_sink = {
    canvas_cpu_fill, canvas_cpu_contents, canvas_cpu_round_corner, canvas_cpu_lit_corner, canvas_cpu_buttons,
};

/*
        A frame drawn over a target whose radius is r, which is compositor_radius of the frame: a scene makes those once
        for all its frames, and compositor_draw makes this one. Nothing is written outside the frame's outline, so a
        target the outline misses is left as it is, and that is the first thing asked.
*/
static void compositor_draw_with(const struct compositor_target *t, const struct compositor_frame *frame, int r)
{
        int ox, oy, ow, oh;

        compositor_outline(frame, &ox, &oy, &ow, &oh);
        if (ox + ow <= t->x1 || oy + oh <= t->y1 || ox >= t->x2 || oy >= t->y2)
                return;
        canvas_emit_frame(&canvas_cpu_sink, (void *)t, frame, r);
}

static void compositor_draw(const struct compositor_target *t, const struct compositor_frame *frame)
{
        compositor_draw_with(t, frame, compositor_radius(frame));
}

// Why a window's list was not drawn by the card (counted, and shown by moonwater debug): the program then paints that frame in pixels. The card sets the
// reason (compositor_list_why) before it answers 0.
enum compositor_list_why
{
        COMPOSITOR_LIST_DRAWN,
        COMPOSITOR_LIST_INVALID, // window_list_valid refused the header (magic, version, size, torn)
        COMPOSITOR_LIST_PARTIAL, // a list that is not the whole picture after a frame the program painted in pixels
        COMPOSITOR_LIST_CARD,    // no card to draw it: the setting off, the card away or given up, not started, or a job still running
        COMPOSITOR_LIST_OPEN,    // the list could not be opened as the picture's (its size is not the window's, a publish was writing it)
        COMPOSITOR_LIST_CUT,     // an op of the list is not one a window is made of, or reaches outside what it may
        COMPOSITOR_LIST_TORN,    // the program published a new generation while the ops were read
        COMPOSITOR_LIST_MAPS,    // the cover bytes or the picture could not be mapped for the card
        COMPOSITOR_LIST_JOB,     // the card did not finish the scene
        COMPOSITOR_LIST_PIXELS,  // not a refusal: a frame the program painted in pixels after one the card drew from its list (a switch between the two)
        COMPOSITOR_LIST_COUNT
};
static enum compositor_list_why compositor_list_why;
static b32 compositor_list_busy; // the last COMPOSITOR_LIST_CARD was the card's being busy (a present's or a list's job on it), not its being off or gone
static unsigned int compositor_list_counts[COMPOSITOR_LIST_COUNT];

#ifdef MOONWATER_GPU_C
/*
        The GPU's compose (src/canvas/gpu.c): frames as the records of its scene, which draws them in order as compositor_draw does -- a frame's
        pictures copied, its line filled, and in each round corner's square the line's colour and then the picture mixed by a table of covers
        (compositor_corner_rows' own arithmetic, made once and kept in the GPU's buffer). A frame it cannot draw as the processor does
        (the panel, a picture scaled, a line lit, a close button, a preview) makes the whole answer none, and the frames are drawn by the processor.
*/
#define COMPOSITOR_GPU_TABLES 256

// Why the GPU did not compose a present (compositor_gpu_present), one code each: the presents the card drew and the presents it was refused are
// counted (compositor_gpu_counts, moonwater canvas's gpu lines), and each reason is said in the log. The names are host.c's (the same order).
enum compositor_gpu_why
{
        COMPOSITOR_GPU_WHY_DRAWN,     // not a refusal: the card drew the present
        COMPOSITOR_GPU_WHY_OFF,       // canvas gpu off
        COMPOSITOR_GPU_WHY_HEADLESS,  // no card, and the headless compositor not asked for the GPU (-G)
        COMPOSITOR_GPU_WHY_NO_CARD,   // no card the kernels are for, or the GPU did not start
        COMPOSITOR_GPU_WHY_UNTRUSTED, // a card whose self-test drew wrong
        COMPOSITOR_GPU_WHY_DEAD,      // cooling down after hangs (the card is tried again after it; canvas gpu off and on ends it at once)
        COMPOSITOR_GPU_WHY_ALIGN,     // a width that is not a multiple of 4, or a pitch that is not 16 bytes
        COMPOSITOR_GPU_WHY_BUSY,      // a job given up on may still be running
        COMPOSITOR_GPU_WHY_OUTPUT,    // the scanout is not one the card can draw into
        COMPOSITOR_GPU_WHY_PICTURE,   // a window's picture is not in a map the card can read
        COMPOSITOR_GPU_WHY_SCALED,    // a window landing, drawn scaled
        COMPOSITOR_GPU_WHY_PREVIEW,   // a snap preview or a shared edge's mark is drawn
        COMPOSITOR_GPU_WHY_POOL,      // the records or the cover tables are full
        COMPOSITOR_GPU_WHY_BUTTON,    // a close button that is not wholly in its window's picture
        COMPOSITOR_GPU_WHY_HANG,      // the scene did not finish
        COMPOSITOR_GPU_WHY_TURN,      // a turned screen's rotation did not finish on the card (the processor turned it)
        COMPOSITOR_GPU_WHY_OTHER,     // a frame of another kind, or the damage is empty
        COMPOSITOR_GPU_WHY_ROUND = COMPOSITOR_GPU_WHY_OTHER + 1, // a window with alpha whose picture reaches into a round corner, while gpu-round-off is there (else 12 lays it over)
        // the pointer drawn into the scene wears a window's client's own picture (compositor_picture); slot 17, after OTHER, is the
        // round corners' that window.c names already
        COMPOSITOR_GPU_WHY_POINTER = COMPOSITOR_GPU_WHY_OTHER + 2,
        COMPOSITOR_GPU_WHY_GENERATION = COMPOSITOR_GPU_WHY_OTHER + 3, // a generation the processor outdraws, and canvas gpu not said on (gpu.c's gpu_slower)
        COMPOSITOR_GPU_WHY_COUNT
};
typedef char compositor_gpu_why_fits[COMPOSITOR_GPU_WHY_COUNT <= WINDOWS_GPU_REASONS ? 1 : -1];
typedef char compositor_gpu_why_generation_named[COMPOSITOR_GPU_WHY_GENERATION == WINDOWS_GPU_WHY_GENERATION ? 1 : -1];

// A frame's picture's address for the GPU: in the map that holds all of it, 0 for none. A map that holds only its first byte (made when the window was
// smaller) would have the card read its rows below from the addresses after that map's end, which are another buffer's: another window's pixels.
#define compositor_gpu_va(f) ((f)->gpu_base ? (f)->gpu_base : gpu_va_bytes((f)->pixels, 4 * ((f)->pitch * (positive)((f)->height - 1) + (positive)(f)->width)))
// A picture the card does not read where it is: one of i915's on a pitch that is not whole 64-byte lines, whose part of the damage the processor
// copies to a tile on whole lines (compositor_gpu_rect). Nothing of it is mapped for the card.
#define compositor_gpu_copied(f) (gpu_backend == &gpu_i915_row && (f)->pixels && !(f)->tiled_kind && ((f)->pitch & 15))
struct compositor_gscene
{
        unsigned int *ops;                  // the records, in the GPU's buffer
        unsigned int count, room, width, height; // and the picture they are for
        int clip[4];                        // the rectangle the records are cut to: the picture, or a tint's while its frames are drawn over it (x0 y0 x1 y1)
        int damage[4];                      // 64x4 patch-aligned damage union for culling off-damage frames and occluded backgrounds (empty => whole picture)
        enum compositor_gpu_why why;        // why the frames were refused, when they were
        unsigned char *tables;              // the cover tables' pool, in the GPU's buffer, its size and its place from the buffer's start
        unsigned int tables_size, tables_at, tables_used, kept;
        unsigned int frame_desc;            // byte offset from GPU_VA of the current tiled frame's 8-dword SQ_IMG_RSRC descriptor (0 for linear)
        struct
        {
                int r, b, corner, content;
                unsigned long tag; // what else the bytes depend on (a chip's kind and cover), 0 for the shapes the key says all of
                unsigned int at;
        } table[COMPOSITOR_GPU_TABLES];
};
static struct compositor_gscene compositor_gscene;

// Whether a frame's outer bounding box intersects a clip/damage box [x0, y0, x1, y1].
static inline b32 compositor_frame_meets(const struct compositor_frame *f, const int clip[4])
{
        int ox, oy, ow, oh;

        compositor_outline(f, &ox, &oy, &ow, &oh);
        return ow > 0 && oh > 0 && ox + ow > clip[0] && oy + oh > clip[1] && ox < clip[2] && oy < clip[3];
}

// Whether a frame's opaque interior completely covers [x0, y0, x1, y1] so everything below it (wallpaper + lower windows) can be skipped.
static inline b32 compositor_frame_covers_opaque(const struct compositor_frame *f, const int clip[4])
{
        int r;

        if (f->blend || f->shaped || f->builtin || (!f->pixels && !f->fill && !f->tiled_kind) || compositor_scaled(f) || f->width <= 0 ||
            f->height <= 0)
                return false;
        r = compositor_radius(f);
        if (r <= 0)
                return f->x <= clip[0] && f->y <= clip[1] && f->x + f->width >= clip[2] && f->y + f->height >= clip[3];
        return (f->x <= clip[0] && f->y + r <= clip[1] && f->x + f->width >= clip[2] && f->y + f->height - r >= clip[3]) ||
               (f->x + r <= clip[0] && f->y <= clip[1] && f->x + f->width - r >= clip[2] && f->y + f->height >= clip[3]);
}

// The pool's table for a key and a tag (a size of bytes): its place from the buffer's start and, when it is new, where to fill it; none when the pool is full.
static unsigned int compositor_gpu_slot_tag(int r, int b, int corner, int content, unsigned long tag, unsigned int size, unsigned char **fill)
{
        struct compositor_gscene *g = &compositor_gscene;
        unsigned int rounded = (size + 15) & ~15u;

        *fill = 0;
        for (unsigned int k = 0; k < g->kept; k++)
                if (g->table[k].r == r && g->table[k].b == b && g->table[k].corner == corner && g->table[k].content == content && g->table[k].tag == tag)
                        return g->table[k].at;
        if (g->kept == COMPOSITOR_GPU_TABLES || rounded < size || g->tables_used > g->tables_size || rounded > g->tables_size - g->tables_used)
                return 0;
        *fill = g->tables + g->tables_used;
        g->table[g->kept].r = r, g->table[g->kept].b = b, g->table[g->kept].corner = corner, g->table[g->kept].content = content;
        g->table[g->kept].tag = tag;
        g->table[g->kept++].at = g->tables_at + g->tables_used;
        g->tables_used += rounded;
        return g->table[g->kept - 1].at;
}

// The cover table of a corner's square (r by r bytes, rows from the square's top): the line's outside (content 0), or the picture's inside it (content 1), as
// compositor_corner_rows reads the masks, flipped and mirrored so that the square is read from its own top left. Its place from the buffer's start, 0 for none.
static unsigned int compositor_gpu_table(int r, int b, int corner, int content)
{
        int ri = r > b ? r - b : 0, right = corner & 1, down = (corner & 2) != 0;
        const unsigned char *outer = right ? compositor_corner_mirror(r) : compositor_corner_mask(r);
        const unsigned char *inner = ri ? (right ? compositor_corner_mirror(ri) : compositor_corner_mask(ri)) : 0;
        unsigned char *table;
        unsigned int at = compositor_gpu_slot_tag(r, b, corner, content, 0, (unsigned int)(r * r), &table);

        if (!table)
                return at;
        for (int row = 0; row < r; row++)
                for (int col = 0; col < r; col++)
                {
                        int my = down ? r - 1 - row : row;
                        unsigned char cover = outer[my * r + col];

                        // Content 2 is the raw ring (outer - inner) for border-only frames / lit-over corners; content 3 is the
                        // pre-compensated ring (outer - inner) / (1 - inner) for blended windows so Pass 2's over_weighted(inner)
                        // cancels (1 - inner) with zero wallpaper halo on opaque content (e.g. Chrome) and zero bleed inside translucent corners.
                        if (content == 2 || content == 3)
                        {
                                int iy = my - b, ix = right ? col : col - b;
                                unsigned int in = inner && iy >= 0 && iy < ri && ix >= 0 && ix < ri ? inner[iy * ri + ix] : 0;

                                if (content == 2)
                                        cover = cover > in ? (unsigned char)(cover - in) : 0;
                                else
                                        cover = (in >= 255u || cover <= in) ? 0 : (unsigned char)(((unsigned int)(cover - in) * 255u + (255u - in) / 2u) / (255u - in));
                        }
                        else if (content && b)
                        {
                                int iy = my - b, ix = right ? col : col - b;

                                cover = inner && iy >= 0 && iy < ri && ix >= 0 && ix < ri ? inner[iy * ri + ix] : 0;
                        }
                        table[row * r + col] = cover;
                }
        return at;
}

// A close button's table (side by side bytes): the X's strokes' covers, in 255ths as the processor mixes them (the samples of sixteen).
static unsigned int compositor_gpu_close_table(int side, int half)
{
        unsigned char *table;
        unsigned int at = compositor_gpu_slot_tag(side, half, 4, 3, 0, (unsigned int)(side * side), &table);

        for (int y = 0; table && y < side; y++)
                for (int x = 0; x < side; x++)
                        table[y * side + x] = (unsigned char)(compositor_close_sample(side, half, x, y) * 255 / 16);
        return at;
}

// An 8-dword SQ_IMG_RSRC descriptor placed 32-byte-aligned in the tables pool; returns its byte offset from GPU_VA, or 0 when full.
static unsigned int compositor_gpu_desc(const unsigned int desc[8])
{
        struct compositor_gscene *g = &compositor_gscene;
        unsigned int off = (g->tables_used + 31u) & ~31u;

        if (off > g->tables_size || 32u > g->tables_size - off)
                return 0;
        memory_copy(g->tables + off, desc, 32);
        g->tables_used = off + 32u;
        return g->tables_at + off;
}

// The tiles' pool of Intel i915, the compositor's own pages the card maps: the pieces its scene's kernel has no kind for (a cover's mix, 5, 12 and
// 13: a round corner, a close button's strokes, the drawn pointer) and the pictures on a pitch it does not read (compositor_gpu_copied), each made
// a picture on whole 64-byte lines that kind 11 lays over (or 4 copies). The first COMPOSITOR_I915_STATIC_BYTES keep the tiles of a
// colour through a cover, which are the same every scene; the rest are the scene's own, begun again with each scene. The pool is as large as the
// scenes have wanted: one that found no room for a tile is the processor's, and the pool is made larger before the next (compositor_gpu_frames).
#define COMPOSITOR_I915_STATIC_BYTES (1ul << 20)
#define COMPOSITOR_I915_STATIC_SLOTS 256
#define COMPOSITOR_I915_COVER 0x01000000u // a kept tile's "colour" when it is a cover alone (its alpha the cover's bytes), not a colour through one
static struct
{
        unsigned int *pixels;
        unsigned long bytes, used, static_used;
        unsigned long want;  // the pool's size when it is next made (2 MiB at first)
        unsigned long lacked; // the bytes the scene being built found no room for: the pool grows by them, at least to twice its size
        positive va;
        unsigned int epoch, va_marked, static_count;
        struct
        {
                unsigned int cov_off, colour;
                unsigned short w, h, r;
                unsigned int off;
        } cache[COMPOSITOR_I915_STATIC_SLOTS];
} compositor_gpu_i915_tiles;

// The pool let go of: its maps forgotten (the card is idle where a scene is built, and gpu_trim drops them), its pages unmapped, the kept tiles
// with them. The next tile makes it again, of the size wanted.
static void compositor_gpu_i915_tiles_drop(void)
{
        void *p = compositor_gpu_i915_tiles.pixels;
        positive cap = compositor_gpu_i915_tiles.bytes;

        if (p)
                gpu_forget(p, cap), gpu_own(p, cap, 0), gpu_buf_free(&p, &cap);
        compositor_gpu_i915_tiles.pixels = 0, compositor_gpu_i915_tiles.bytes = 0, compositor_gpu_i915_tiles.used = 0;
        compositor_gpu_i915_tiles.va = 0, compositor_gpu_i915_tiles.va_marked = 0;
        compositor_gpu_i915_tiles.static_used = 0, compositor_gpu_i915_tiles.static_count = 0;
}

// A scene begins: its own tiles from the pool's start again, and the pool made larger first when the last scene lacked room (no record of that
// scene is read again: it was the processor's, and the card is idle where a scene is built).
static void compositor_gpu_i915_tiles_begin(void)
{
        if (compositor_gpu_i915_tiles.lacked)
        {
                unsigned long had = compositor_gpu_i915_tiles.bytes, more = (compositor_gpu_i915_tiles.lacked + (1ul << 20) - 1) & ~((1ul << 20) - 1);

                compositor_gpu_i915_tiles.want = had + (more > had ? more : had);
                compositor_gpu_i915_tiles.lacked = 0;
                compositor_gpu_i915_tiles_drop();
        }
        compositor_gpu_i915_tiles.used = COMPOSITOR_I915_STATIC_BYTES;
        compositor_gpu_i915_tiles.va_marked = 0;
}

static positive compositor_gpu_i915_tiles_va(void)
{
        positive base;

        if (!compositor_gpu_i915_tiles.pixels)
        {
                void *p = 0;
                positive cap = 0;

                if (compositor_gpu_i915_tiles.want < (2ul << 20))
                        compositor_gpu_i915_tiles.want = 2ul << 20;
                // (a size the machine has no memory for is not asked for again: the pool is the first size, and the scenes it is too small for the processor's)
                if (!gpu_buf_grow(&p, &cap, compositor_gpu_i915_tiles.want, 0) &&
                    (compositor_gpu_i915_tiles.want = 2ul << 20, !gpu_buf_grow(&p, &cap, compositor_gpu_i915_tiles.want, 0)))
                        return 0;
                gpu_own(p, cap, 1); // the compositor's own private pages: mapped written where the chip has no read-only maps (Gen7, Gen7.5, Gen11, Gen12)
                compositor_gpu_i915_tiles.pixels = (unsigned int *)p, compositor_gpu_i915_tiles.bytes = (unsigned long)cap;
                compositor_gpu_i915_tiles.used = COMPOSITOR_I915_STATIC_BYTES;
                compositor_gpu_i915_tiles.static_used = 0, compositor_gpu_i915_tiles.static_count = 0;
                compositor_gpu_i915_tiles.va = 0, compositor_gpu_i915_tiles.va_marked = 0;
        }
        if (compositor_gpu_i915_tiles.va && compositor_gpu_i915_tiles.va_marked && compositor_gpu_i915_tiles.epoch == gpu_epoch)
                return compositor_gpu_i915_tiles.va;
        base = gpu_va_bytes(compositor_gpu_i915_tiles.pixels, compositor_gpu_i915_tiles.bytes);
        if (!base && (!gpu_map(compositor_gpu_i915_tiles.pixels, compositor_gpu_i915_tiles.bytes) ||
                      !(base = gpu_va_bytes(compositor_gpu_i915_tiles.pixels, compositor_gpu_i915_tiles.bytes))))
                return 0;
        compositor_gpu_i915_tiles.va = base;
        compositor_gpu_i915_tiles.epoch = gpu_epoch;
        compositor_gpu_i915_tiles.va_marked = 1;
        return base;
}

// A tile's pitch in pixels: its width in whole 64-byte lines. i915 finds a picture's row only where the row begins as far into a line as the first
// does (gpu_i915_scene_batch refuses another pitch), and a tile as wide as its piece (a pointer's 21 pixels, a corner's cover) was refused with every
// present it was in.
static inline unsigned int compositor_gpu_i915_tile_pitch(int w)
{
        return ((unsigned int)w + 15u) & ~15u;
}

// Where a tile of rows pixels' rows on a pitch (pixels, whole 64-byte lines) is put from `from` on: the next whole pitch from the pool's start.
// Tiles of one pitch are then whole rows of it apart, so the card's scene reads them all through one surface (gpu_i915_scene_batch: a picture
// shares an entry already made when its rows are inside that surface's rows), and a desktop of many windows' corners is a few entries, not ten a window.
static inline unsigned long compositor_gpu_i915_tile_at(unsigned long from, unsigned int pitch)
{
        unsigned long line = 4ul * pitch;

        return (from + line - 1) / line * line;
}

// A tile of the scene's own: rows by pitch pixels (the pitch from compositor_gpu_i915_tile_pitch), its pixels and the card's address of them; none
// when the pool has no room, which the scene's builder is told (lacked) and the next scene finds made.
static unsigned int *compositor_gpu_i915_tile_alloc(unsigned int pitch, unsigned long rows, positive *va_out)
{
        unsigned long bytes = 4ul * pitch * rows, at;
        positive base = compositor_gpu_i915_tiles_va();

        if (!pitch || !rows || !base)
                return 0;
        if (compositor_gpu_i915_tiles.used < COMPOSITOR_I915_STATIC_BYTES)
                compositor_gpu_i915_tiles.used = COMPOSITOR_I915_STATIC_BYTES;
        at = compositor_gpu_i915_tile_at(compositor_gpu_i915_tiles.used, pitch);
        if (at > compositor_gpu_i915_tiles.bytes || bytes > compositor_gpu_i915_tiles.bytes - at)
        {
                compositor_gpu_i915_tiles.lacked += bytes + 4ul * pitch;
                return 0;
        }
        *va_out = base + at;
        compositor_gpu_i915_tiles.used = at + bytes;
        return (unsigned int *)((unsigned char *)compositor_gpu_i915_tiles.pixels + at);
}

static unsigned int *compositor_gpu_i915_solid_tile(unsigned int cov_off, unsigned int colour, int w, int h, int r, positive *va_out, int *hit)
{
        unsigned int tp = compositor_gpu_i915_tile_pitch(w);
        unsigned long bytes = 4ul * tp * (unsigned long)h, off;
        positive base = compositor_gpu_i915_tiles_va();

        *hit = 0;
        if (!base || w <= 0 || h <= 0)
                return 0;
        for (unsigned int k = 0; k < compositor_gpu_i915_tiles.static_count; k++)
        {
                if (compositor_gpu_i915_tiles.cache[k].cov_off == cov_off && compositor_gpu_i915_tiles.cache[k].colour == colour &&
                    compositor_gpu_i915_tiles.cache[k].w == (unsigned short)w && compositor_gpu_i915_tiles.cache[k].h == (unsigned short)h &&
                    compositor_gpu_i915_tiles.cache[k].r == (unsigned short)r)
                {
                        *va_out = base + compositor_gpu_i915_tiles.cache[k].off;
                        *hit = 1;
                        return (unsigned int *)((unsigned char *)compositor_gpu_i915_tiles.pixels + compositor_gpu_i915_tiles.cache[k].off);
                }
        }
        off = compositor_gpu_i915_tile_at(compositor_gpu_i915_tiles.static_used, tp);
        if (compositor_gpu_i915_tiles.static_count < COMPOSITOR_I915_STATIC_SLOTS && off <= COMPOSITOR_I915_STATIC_BYTES &&
            bytes <= COMPOSITOR_I915_STATIC_BYTES - off)
        {
                unsigned int k = compositor_gpu_i915_tiles.static_count++;

                compositor_gpu_i915_tiles.cache[k].cov_off = cov_off, compositor_gpu_i915_tiles.cache[k].colour = colour;
                compositor_gpu_i915_tiles.cache[k].w = (unsigned short)w, compositor_gpu_i915_tiles.cache[k].h = (unsigned short)h;
                compositor_gpu_i915_tiles.cache[k].r = (unsigned short)r, compositor_gpu_i915_tiles.cache[k].off = (unsigned int)off;
                compositor_gpu_i915_tiles.static_used = off + bytes;
                *va_out = base + off;
                return (unsigned int *)((unsigned char *)compositor_gpu_i915_tiles.pixels + off);
        }
        return compositor_gpu_i915_tile_alloc(tp, (unsigned long)h, va_out);
}

static inline unsigned int compositor_gpu_mul255(unsigned int c, unsigned int a)
{
        unsigned int t = c * a + 128u;
        return (t + (t >> 8)) >> 8;
}

// One record: the rectangle cut to the picture, none when nothing is left. A fill writes the colour; a copy takes the picture's pixels from the frame, at the
// rectangle's own corner; a mix (5) is memory_mix_u32_row by the cover table at cover (pitch r), the ink the colour or, with a frame, the picture; 12 is the
// same words with the premultiplied picture laid over by the cover (compositor_over_weighted), a blended picture's round corner.
static void compositor_gpu_rect(unsigned int kind, int x0, int y0, int x1, int y1, unsigned int colour, const struct compositor_frame *frame, unsigned int cover, int r)
{
        struct compositor_gscene *g = &compositor_gscene;
        int cx0 = x0 < g->clip[0] ? g->clip[0] : x0, cy0 = y0 < g->clip[1] ? g->clip[1] : y0, cx1 = x1 > g->clip[2] ? g->clip[2] : x1, cy1 = y1 > g->clip[3] ? g->clip[3] : y1;
        unsigned int *op = g->ops + 8 * g->count;

        if (cx1 <= cx0 || cy1 <= cy0 || g->count >= g->room)
                return;
        // Intel i915 scene shader supports ops 0 (fill), 1 (tone), 4 (image copy), and 11 (premultiplied image over).
        // Lower cover-masked ops (5, 12, 13) into op 1 (constant alpha) or op 11 (premultiplied RGBA tile in GPU_VA_MAPS).
        if (gpu_backend == &gpu_i915_row && (kind == 5 || kind == 12 || kind == 13) && cover >= g->tables_at)
        {
                unsigned int cov_off = cover - g->tables_at;

                if (kind == 5 && !frame && r == 0 && cov_off < g->tables_size)
                {
                        unsigned int a = g->tables[cov_off];
                        unsigned int pr = compositor_gpu_mul255((colour >> 16) & 255u, a);
                        unsigned int pg = compositor_gpu_mul255((colour >> 8) & 255u, a);
                        unsigned int pb = compositor_gpu_mul255(colour & 255u, a);

                        op[0] = 1u, op[1] = (unsigned int)cx0, op[2] = (unsigned int)cy0, op[3] = (unsigned int)cx1, op[4] = (unsigned int)cy1;
                        op[5] = (a << 24) | (pr << 16) | (pg << 8) | pb, op[6] = op[7] = 0;
                        g->count++;
                        return;
                }
                // A colour mixed through a cover in linear light (13: a round corner's line, as canvas_mix_linear lays it) is the card's mix: the
                // cover (its bytes the alpha of a tile made once and kept) and the colour mixed through it by the scene's kernel, the pixels the
                // processor's.
                if (r > 0 && !frame && kind == 13)
                {
                        int w = cx1 - cx0, h = cy1 - cy0, hit = 0;
                        unsigned int slice_off = cov_off + (unsigned int)((cy0 - y0) * r + (cx0 - x0)), tp = compositor_gpu_i915_tile_pitch(w);
                        positive cover_va = 0;
                        unsigned int *tile = compositor_gpu_i915_solid_tile(slice_off, COMPOSITOR_I915_COVER, w, h, r, &cover_va, &hit);

                        for (int row = 0; tile && row < h && !hit; row++)
                                canvas_cover_broadcast_u32(tile + (unsigned long)row * tp, g->tables + slice_off + (unsigned int)(row * r), (unsigned long)w);
                        if (tile && g->count + 1 < g->room)
                        {
                                op[0] = 0x20u, op[1] = (unsigned int)cx0, op[2] = (unsigned int)cy0, op[3] = (unsigned int)cx1, op[4] = (unsigned int)cy1;
                                op[5] = (unsigned int)cover_va, op[6] = (unsigned int)(cover_va >> 32), op[7] = tp;
                                op[8] = 0x30u, op[9] = (unsigned int)cx0, op[10] = (unsigned int)cy0, op[11] = (unsigned int)cx1, op[12] = (unsigned int)cy1;
                                op[13] = colour & 0xffffffu, op[14] = op[15] = 0;
                                g->count += 2;
                                return;
                        }
                }
                // A colour through a cover is a tile of that colour made once and kept (the cover's bytes its alpha): laid over.
                else if (r > 0 && !frame)
                {
                        int w = cx1 - cx0, h = cy1 - cy0, hit = 0;
                        unsigned int slice_off = cov_off + (unsigned int)((cy0 - y0) * r + (cx0 - x0)), tp = compositor_gpu_i915_tile_pitch(w);
                        positive tile_va = 0;
                        unsigned int *tile = compositor_gpu_i915_solid_tile(slice_off, colour, w, h, r, &tile_va, &hit);

                        if (tile)
                        {
                                const unsigned char *cov = g->tables + slice_off;
                                unsigned int cr = (colour >> 16) & 255u, cg = (colour >> 8) & 255u, cb = colour & 255u;
                                unsigned int opaque = 0xff000000u | (cr << 16) | (cg << 8) | cb;

                                for (int row = 0; row < h && !hit; row++)
                                        canvas_cover_tint_u32(tile + (unsigned long)row * tp, cov + row * r, (unsigned long)w, opaque);
                                op[0] = 11u, op[1] = (unsigned int)cx0, op[2] = (unsigned int)cy0, op[3] = (unsigned int)cx1, op[4] = (unsigned int)cy1;
                                op[5] = (unsigned int)tile_va, op[6] = (unsigned int)(tile_va >> 32), op[7] = tp;
                                g->count++;
                                return;
                        }
                }
                // A picture through a cover is the card's to make: a cover record (the cover's bytes the alpha of a tile made once and kept), then
                // the picture laid over, which the scene's kernel multiplies by the cover first (gpu_i915_scene.iga's cover; 0x21 for a picture
                // with no alpha of its own, whose alpha is then the cover). No pixel of the picture is read by the processor, so one it has no
                // pixels of (a client's own buffer on the card) has its round corners too. A picture on a pitch the card does not read has its
                // piece copied to a tile first (compositor_gpu_copied).
                if (r > 0 && frame && !frame->tiled_kind && (frame->pixels || frame->gpu_base))
                {
                        int w = cx1 - cx0, h = cy1 - cy0, hit = 0;
                        unsigned int slice_off = cov_off + (unsigned int)((cy0 - y0) * r + (cx0 - x0)), tp = compositor_gpu_i915_tile_pitch(w);
                        unsigned int pitch = (unsigned int)frame->pitch;
                        positive cover_va = 0, at = 0;
                        unsigned int *tile = compositor_gpu_i915_solid_tile(slice_off, COMPOSITOR_I915_COVER, w, h, r, &cover_va, &hit);

                        for (int row = 0; tile && row < h && !hit; row++)
                                canvas_cover_broadcast_u32(tile + (unsigned long)row * tp, g->tables + slice_off + (unsigned int)(row * r), (unsigned long)w);
                        if (tile && compositor_gpu_copied(frame))
                        {
                                unsigned int *piece = compositor_gpu_i915_tile_alloc(tp, (unsigned long)h, &at);

                                if (piece)
                                        memory_copy_rect_u32(piece, (positive)tp, frame->pixels + (unsigned long)(cy0 - frame->y) * frame->pitch + (unsigned long)(cx0 - frame->x),
                                                             (positive)frame->pitch, (positive)w, (positive)h), pitch = tp;
                                else
                                        at = 0;
                        }
                        else if (tile && compositor_gpu_va(frame))
                                at = compositor_gpu_va(frame) + 4ull * ((positive)(cy0 - frame->y) * frame->pitch + (positive)(cx0 - frame->x));
                        if (tile && at && g->count + 1 < g->room)
                        {
                                // (13, an opaque picture's round corner, is the picture mixed through the cover in linear light, as the processor
                                // mixes it: the kernel's mix; 12 and 5 are the picture times the cover laid over)
                                op[0] = kind == 12 || kind == 13 ? 0x20u : 0x21u, op[1] = (unsigned int)cx0, op[2] = (unsigned int)cy0, op[3] = (unsigned int)cx1, op[4] = (unsigned int)cy1;
                                op[5] = (unsigned int)cover_va, op[6] = (unsigned int)(cover_va >> 32), op[7] = tp;
                                op[8] = (kind == 13 ? 0x31u : 11u) | (frame->swap ? 0x80u : 0u), op[9] = (unsigned int)cx0, op[10] = (unsigned int)cy0, op[11] = (unsigned int)cx1, op[12] = (unsigned int)cy1;
                                op[13] = (unsigned int)at, op[14] = (unsigned int)(at >> 32), op[15] = pitch;
                                g->count += 2;
                                return;
                        }
                }
        }
        op[0] = kind, op[1] = (unsigned int)cx0, op[2] = (unsigned int)cy0, op[3] = (unsigned int)cx1, op[4] = (unsigned int)cy1;
        op[5] = colour, op[6] = op[7] = 0;
        if (frame && frame->tiled_kind)
        {
                unsigned int flags = 0x40u | ((frame->tiled_kind & GPU_IMAGE_RAW) ? 0u : 0x20u) | ((frame->tiled_kind & GPU_IMAGE_SWAP) ? 0x80u : 0u);
                unsigned int origin = (unsigned int)((cx0 - frame->x) & 0xffff) | ((unsigned int)((cy0 - frame->y) & 0xffff) << 16);

                op[0] |= flags;
                if (kind == 4 || kind == 11)
                        op[5] = g->frame_desc, op[6] = origin, op[7] = 0;
                else
                        op[6] = g->frame_desc, op[7] = origin;
        }
        else if (frame && (kind == 4 || kind == 11) && compositor_gpu_copied(frame))
        {
                // i915 reads a picture only on a pitch of whole 64-byte lines, and the scene's batch refuses another. A picture on another pitch (one
                // made at its own width: the moon's glow, a menu, a Scene's small wallpaper; a client's buffer of any stride; a wallpaper 1366 wide)
                // has its part of the damage copied to a tile on whole lines, which the card reads: a copy of what the damage holds of it, where the
                // processor composing the present would copy as much to the screen, and the rest of the scene stays the card's. With no room in the
                // pool the record is left as it is: that scene is the processor's, and the pool is larger for the next.
                int w = cx1 - cx0, h = cy1 - cy0;
                unsigned int tp = compositor_gpu_i915_tile_pitch(w);
                positive tile_va = 0;
                unsigned int *tile = compositor_gpu_i915_tile_alloc(tp, (unsigned long)h, &tile_va);

                if (tile)
                {
                        memory_copy_rect_u32(tile, (positive)tp, frame->pixels + (unsigned long)(cy0 - frame->y) * frame->pitch + (unsigned long)(cx0 - frame->x),
                                             (positive)frame->pitch, (positive)w, (positive)h);
                        op[5] = (unsigned int)tile_va, op[6] = (unsigned int)(tile_va >> 32), op[7] = tp;
                        if (frame->swap)
                                op[0] |= 0x80u;
                        g->count++;
                        return;
                }
                {
                        positive at = compositor_gpu_va(frame) + 4ull * ((positive)(cy0 - frame->y) * frame->pitch + (positive)(cx0 - frame->x));

                        op[5] = (unsigned int)at, op[6] = (unsigned int)(at >> 32), op[7] = (unsigned int)frame->pitch;
                        if (frame->swap)
                                op[0] |= 0x80u;
                }
        }
        else if (frame)
        {
                positive at = compositor_gpu_va(frame) + 4ull * ((positive)(cy0 - frame->y) * frame->pitch + (positive)(cx0 - frame->x));

                if (kind == 4 || kind == 11)
                        op[5] = (unsigned int)at, op[6] = (unsigned int)(at >> 32), op[7] = (unsigned int)frame->pitch;
                else
                        op[0] |= (unsigned int)frame->pitch << 16, op[6] = (unsigned int)at, op[7] = (unsigned int)(at >> 32);
                if (frame->swap)
                        op[0] |= 0x80u;
        }
        if (kind == 5 || kind == 12 || kind == 13)
                op[0] |= (unsigned int)r << 8, op[5] = cover + (unsigned int)((cy0 - y0) * r + (cx0 - x0)), op[6] = frame ? op[6] : colour;
        g->count++;
}

// The close button and the minimise button over a window's pixels (compositor_close_draw, compositor_minimize_draw): the X's strokes mix the glyph ink over
// the window's pixels and the dash is a fill of it, nothing round either. A button not wholly in the picture is cut to it, as the processor draws it.
static b32 compositor_gpu_buttons(const struct compositor_frame *f)
{
        int bx, by, side, mx, my, in = COMPOSITOR_MINIMIZE_IN * f->scale / 100, half = compositor_px1(f->scale);
        unsigned int ink = compositor_glyph_ink(f), cross;

        if (!compositor_close_box(f, &bx, &by, &side))
                return true;
        // A button past the picture's edge is cut by compositor_gpu_rect, which moves the cover table's start with the cut, as the processor draws it cut.
        if (side <= 0 || side > 255)
        {
                compositor_gscene.why = COMPOSITOR_GPU_WHY_BUTTON;
                return false;
        }
        cross = compositor_gpu_close_table(side, half);
        if (!cross)
        {
                compositor_gscene.why = COMPOSITOR_GPU_WHY_POOL;
                return false;
        }
        compositor_gpu_rect(5, bx, by, bx + side, by + side, ink, 0, cross, side);
        if (compositor_minimize_box(f, &mx, &my, &side))
                compositor_gpu_rect(0, mx + in, my + side / 2 - half, mx + in + side - 2 * in, my + side / 2 + half, ink, 0, 0, 0);
        return true;
}

// GPU sink callbacks driving canvas_emit_frame for scene record emission.
static void canvas_gpu_fill(void *ctx, int x, int y, int w, int h, unsigned int colour)
{
        (void)ctx;
        compositor_gpu_rect(0, x, y, x + w, y + h, colour, 0, 0, 0);
}

static void canvas_gpu_contents(void *ctx, const struct compositor_frame *f, unsigned int tab, int x, int y, int w, int h)
{
        (void)ctx;
        if (!f->builtin && !f->pixels)
        {
                if (f->fill)
                        compositor_gpu_rect(0, x, y, x + w, y + h, f->fill, 0, 0, 0);
                return;
        }
        if (f->builtin)
                compositor_gpu_rect(0, x, y, x + w, y + h, tab, 0, 0, 0);
        else if (f->glass_under)
        {
                // Glass: its ground copied, its picture laid over (the layers of the composed picture, which the card does not need made).
                struct compositor_frame under = *f, over = *f;

                under.pixels = f->glass_under, under.gpu_base = 0;
                over.pixels = f->glass_over, over.pitch = f->glass_over_pitch, over.gpu_base = 0;
                compositor_gpu_rect(4, x, y, x + w, y + h, 0, &under, 0, 0);
                compositor_gpu_rect(11, x, y, x + w, y + h, 0, &over, 0, 0);
        }
        else
                compositor_gpu_rect(f->blend ? 11 : 4, x, y, x + w, y + h, 0, f, 0, 0);
}

static void compositor_glass_settle_frame_rect(int row, int fx, int fy, const int *c); // glass.c: a glass row's composed picture made over a frame rectangle
static int canvas_gpu_round_corner(void *ctx, const struct compositor_frame *f, int corner, int r, int b, int ri,
                                   int cx, int cy, int sx1, int sy1, int sx2, int sy2, unsigned int edge, unsigned int tab)
{
        struct compositor_gscene *g = (struct compositor_gscene *)ctx;
        int picture = f->builtin || f->pixels != 0 || f->fill != 0;
        unsigned int edge_table = b ? compositor_gpu_table(r, b, corner, !picture ? 2 : f->blend ? 3 : 0) : 0;
        unsigned int content_table = picture && ri ? compositor_gpu_table(r, b, corner, 1) : 0;

        if ((b && !edge_table) || (picture && ri && !content_table))
                return g->why = COMPOSITOR_GPU_WHY_POOL, 0;
        if (b)
                compositor_gpu_rect(13, cx, cy, cx + r, cy + r, edge & 0xffffffu, 0, edge_table, r);
        if (picture && ri && sx2 > sx1 && sy2 > sy1 && f->glass_under && !f->builtin && f->row_plus1)
        {
                // Glass through a corner's cover is its composed picture's pixels through it: the two layers each through the cover are not
                // (what is behind shows twice where the cover is partial). The corner's square of the composed picture is made, a few
                // hundred pixels, and read as any window's.
                int square[4] = {sx1, sy1, sx2, sy2};

                compositor_glass_settle_frame_rect(f->row_plus1 - 1, f->x, f->y, square);
        }
        if (picture && ri && sx2 > sx1 && sy2 > sy1)
                compositor_gpu_rect(f->blend ? 12 : 13, sx1, sy1, sx2, sy2, f->builtin ? tab : f->fill,
                                    (f->builtin || !f->pixels) ? 0 : f,
                                    content_table + (unsigned int)((sy1 - cy) * r + (sx1 - cx)), r);
        return 1;
}

static int canvas_gpu_lit_corner(void *ctx, const struct compositor_frame *f, int corner, int r, int thick,
                                 int cx, int cy, unsigned int ink)
{
        struct compositor_gscene *g = (struct compositor_gscene *)ctx;
        unsigned int ring = compositor_gpu_table(r, thick, corner, 2);

        (void)f;
        if (!ring)
                return g->why = COMPOSITOR_GPU_WHY_POOL, 0;
        compositor_gpu_rect(13, cx, cy, cx + r, cy + r, ink & 0xffffffu, 0, ring, r);
        return 1;
}

static int canvas_gpu_buttons(void *ctx, const struct compositor_frame *f)
{
        (void)ctx;
        return compositor_gpu_buttons(f);
}

static const struct canvas_sink canvas_gpu_sink = {
    canvas_gpu_fill, canvas_gpu_contents, canvas_gpu_round_corner, canvas_gpu_lit_corner, canvas_gpu_buttons,
};

// A frame as compositor_draw_with draws it (a window with a picture at its own size, or a tab of the panel, and nothing over it): false if it is not one, or the pools are full.
static b32 compositor_gpu_frame(const struct compositor_frame *f)
{
        struct compositor_gscene *g = &compositor_gscene;
        int w = f->width, h = f->height, ox, oy, ow, oh, r = compositor_radius(f), b, ri;

        // Off-damage frames contribute zero records to g->clip; skip VA lookup, tiled desc allocation, and emit.
        if (!compositor_frame_meets(f, g->clip))
                return true;
        // A frame of no area has no picture to read (a snap preview's lifted frame is one: its tint is in compositor_gpu_frames).
        if (f->glass_under && !f->builtin && w > 0 && h > 0)
        {
                // (glass is drawn from its layers: both are to be the card's to read)
                struct compositor_frame under = *f, over = *f;

                under.pixels = f->glass_under, under.gpu_base = 0;
                over.pixels = f->glass_over, over.pitch = f->glass_over_pitch, over.gpu_base = 0;
                if (!compositor_gpu_va(&under) || !compositor_gpu_va(&over) || !compositor_gpu_va(f)) // (the composed picture too: its corners are read)
                        return g->why = COMPOSITOR_GPU_WHY_PICTURE, false;
        }
        else if (!f->builtin && !f->tiled_kind && f->pixels && w > 0 && h > 0 && !compositor_gpu_copied(f) && !compositor_gpu_va(f))
                return g->why = COMPOSITOR_GPU_WHY_PICTURE, false;
        if (compositor_scaled(f))
                return g->why = COMPOSITOR_GPU_WHY_SCALED, false;
        g->frame_desc = 0;
        if (!f->builtin && f->tiled_kind && w > 0 && h > 0)
        {
                if (!(g->frame_desc = compositor_gpu_desc(f->tiled_desc)))
                        return g->why = COMPOSITOR_GPU_WHY_POOL, false;
        }
        // The record's pitch is 16 bits (compositor_gpu_frame's op[0]): a wider picture is left to the processor.
        if (f->pitch > 65535)
                return g->why = COMPOSITOR_GPU_WHY_ALIGN, false;
        {
                unsigned int need = f->shaped ? f->shape_count : 40u;

                if (g->room <= 400u || g->count > g->room - 400u || need > g->room - 400u - g->count)
                        return g->why = COMPOSITOR_GPU_WHY_POOL, false;
        }
        compositor_outline(f, &ox, &oy, &ow, &oh);
        b = f->x - ox, ri = r > b ? r - b : 0;
        // The owner's way back (/run/moonwater/gpu-round-off, gpu.c's gpu_round_off): a blended window's round corners on the processor, as before 12.
        if (gpu_round_off && f->blend && ri > 0 && (f->square & 15) != 15)
                return g->why = COMPOSITOR_GPU_WHY_ROUND, false;
        return canvas_emit_frame(&canvas_gpu_sink, g, f, r);
}

static b32 compositor_gpu_tint(const int *rect, unsigned int ink, int radius, int edge_line, unsigned int edge);

/*
        The kept wallpaper as a frame the card's records can copy from (op 4, the ground's whole picture): true when there is one as large as the
        card's columns and rows, so the card's ground is the processor's (compositor_ground_fill) and not the colour.
*/
static b32 compositor_gpu_wall_frame(struct compositor_frame *wall)
{
        memory_zero(wall, sizeof(*wall));
        if (compositor_space_all_fullscreen() || compositor_roll_active() || !compositor_wall ||
            compositor_wall_w < (int)compositor_gscene.width || compositor_wall_h < (int)compositor_gscene.height)
                return false;
        wall->pixels = compositor_wall, wall->pitch = (unsigned long)compositor_wall_pitch, wall->width = compositor_wall_w, wall->height = compositor_wall_h;
        return true;
}

// The frames, in order, over a ground, then the tints as compositor_preview_draw draws them: every frame's snap preview, then every frame's mark, each
// over the scene and the frames it lies under drawn again over it (for the lifted preview, which has no area and draws nothing, from the window it names,
// drawn again whole over the tint, which leaves the pixels compositor_tint leaves by not tinting its contents; from a frame with no area itself, a grid
// region's; from the frame above it for a mark). The scene's records; false (and none) if any is not one the GPU draws.
static b32 compositor_gpu_frames(const struct compositor_frame *frames, unsigned int count, unsigned int ground)
{
        struct compositor_gscene *g = &compositor_gscene;
        int dmg[4];
        unsigned int first = 0;
        int skip_ground = 0, has_tint = 0;

        g->count = 0, g->why = COMPOSITOR_GPU_WHY_DRAWN;
        compositor_gpu_i915_tiles_begin();
        // The tables of the last scenes let go when the pool is half full, by count or by bytes: a scene is under that, so it never finds the pool shut.
        if (g->kept > COMPOSITOR_GPU_TABLES / 2 || g->tables_used > g->tables_size / 2)
                g->kept = 0, g->tables_used = 0, compositor_gpu_i915_tiles.static_used = 0, compositor_gpu_i915_tiles.static_count = 0;
        if (g->damage[2] > g->damage[0] && g->damage[3] > g->damage[1])
                dmg[0] = g->damage[0], dmg[1] = g->damage[1], dmg[2] = g->damage[2], dmg[3] = g->damage[3];
        else
                dmg[0] = 0, dmg[1] = 0, dmg[2] = (int)g->width, dmg[3] = (int)g->height;
        g->clip[0] = dmg[0], g->clip[1] = dmg[1], g->clip[2] = dmg[2], g->clip[3] = dmg[3];
        for (unsigned int k = 0; k < count; k++)
        {
                const int *pr = frames[k].preview, *mr = frames[k].mark;

                if ((pr[2] > 0 && pr[3] > 0 && pr[0] + pr[2] > dmg[0] && pr[1] + pr[3] > dmg[1] && pr[0] < dmg[2] && pr[1] < dmg[3]) ||
                    (mr[2] > 0 && mr[3] > 0 && mr[0] + mr[2] > dmg[0] && mr[1] + mr[3] > dmg[1] && mr[0] < dmg[2] && mr[1] < dmg[3]))
                {
                        has_tint = 1;
                        break;
                }
        }
        if (!has_tint)
                for (unsigned int k = count; k > 0; k--)
                        if (compositor_frame_covers_opaque(&frames[k - 1], dmg))
                        {
                                first = k - 1, skip_ground = 1;
                                break;
                        }
        // The ground: the kept wallpaper copied (a record of its picture, mapped by compositor_gpu_wall), or the colour where there is none.
        if (!skip_ground)
        {
                struct compositor_frame wall;

                if (compositor_gpu_wall_frame(&wall))
                {
                        if (!compositor_gpu_va(&wall))
                        {
                                g->why = COMPOSITOR_GPU_WHY_PICTURE;
                                goto refused;
                        }
                        compositor_gpu_rect(4, 0, 0, (int)g->width, (int)g->height, 0, &wall, 0, 0);
                }
                else
                        compositor_gpu_rect(0, 0, 0, (int)g->width, (int)g->height,
                                            (compositor_space_all_fullscreen() || compositor_roll_active()) ? 0xff000000u : ground, 0, 0, 0);
        }
        for (unsigned int k = first; k < count; k++)
                if (!compositor_gpu_frame(&frames[k]))
                        goto refused;
        if (has_tint)
                for (unsigned int pass = 0; pass < 2; pass++)
                for (unsigned int k = 0; k < count; k++)
                {
                        const struct compositor_frame *f = &frames[k];
                        const int *rect = pass ? f->mark : f->preview;
                        unsigned int from = pass ? k + 1 : f->preview_under > 0 ? (unsigned int)f->preview_under - 1 : k;

                        if (rect[2] <= 0 || rect[3] <= 0)
                                continue;
                        if (rect[0] + rect[2] <= dmg[0] || rect[1] + rect[3] <= dmg[1] || rect[0] >= dmg[2] || rect[1] >= dmg[3])
                                continue;
                        // A window carrying its own snap preview is the owner of its ring and hide (compositor_tint), which these records do not make:
                        // a preview lifted to a frame of no area and no line has its window drawn again whole over the tint instead.
                        if (!pass && !f->builtin && ((f->width > 0 && f->height > 0) || f->line > 0 || compositor_radius(f) > 0))
                        {
                                g->why = COMPOSITOR_GPU_WHY_PREVIEW;
                                goto refused;
                        }
                        if (!compositor_gpu_tint(rect, pass ? f->mark_ink : f->preview_ink, pass ? 0 : f->preview_radius, pass ? 0 : f->preview_line,
                                                 pass ? 0 : f->preview_edge))
                                goto refused;
                        // the frames it lies over are drawn again inside its rectangle alone (compositor_tint's cell), then the scene is whole again
                        g->clip[0] = rect[0] > dmg[0] ? rect[0] : dmg[0], g->clip[1] = rect[1] > dmg[1] ? rect[1] : dmg[1];
                        g->clip[2] = rect[0] + rect[2] < dmg[2] ? rect[0] + rect[2] : dmg[2];
                        g->clip[3] = rect[1] + rect[3] < dmg[3] ? rect[1] + rect[3] : dmg[3];
                        for (unsigned int j = from; j < count; j++)
                                if (!compositor_gpu_frame(&frames[j]))
                                        goto refused;
                        g->clip[0] = dmg[0], g->clip[1] = dmg[1], g->clip[2] = dmg[2], g->clip[3] = dmg[3];
                }
        return true;
refused:
        g->count = 0, g->clip[0] = 0, g->clip[1] = 0, g->clip[2] = (int)g->width, g->clip[3] = (int)g->height;
        g->damage[0] = g->damage[1] = g->damage[2] = g->damage[3] = 0;
        return false;
}
#endif

/*
        The plates of a panel as frames of their own, each a plate's rectangle and nothing of the band round them, its corners as round
        as the panel's values make them (taskbar_plate), each the part of the band's pixels it is. With no font they are shapes the scene draws in one ink each, and then
        each tab is a pill of its own, so the tab with the keys keeps its ink (taskbar_tab_ink). Answers how many.
*/
static unsigned int compositor_panel_tabs_with(const struct taskbar_view *view, const struct compositor_frame *band, struct compositor_frame *tabs)
{
        unsigned int count = 0, own = band->builtin ? band->mark_count : 0;

        // With a font: the band's plates, as many as it has (each task one when they are separate).
        for (int slot = 0; slot <= (int)own + (band->builtin ? 2 : 9 + (int)view->count); slot++)
        {
                int which = slot < (int)own ? slot : slot == (int)own ? TASKBAR_LAUNCHER : slot == (int)own + 1 ? TASKBAR_TABS : -2;
                int x, y, width, height, radius = -1;

                // With a font each plate is a frame (taskbar_plate: the band's plates in order, each with its corners); with none each slot is.
                if (band->builtin ? which == TASKBAR_TABS || !taskbar_slot(view, which, &x, &y, &width, &height)
                                  : !taskbar_plate(view, slot, &which, &x, &y, &width, &height, &radius))
                        continue;
                // A plate is the band's pixels, so it is no larger than the band: the moon's, grown, reached past the band's edge and
                // read rows the band never drew (black) from before or after its buffer.
                if (x < band->x)
                        width -= band->x - x, x = band->x;
                if (y < band->y)
                        height -= band->y - y, y = band->y;
                if (x + width > band->x + band->width)
                        width = band->x + band->width - x;
                if (y + height > band->y + band->height)
                        height = band->y + band->height - y;
                if (width <= 0 || height <= 0)
                        continue;
                tabs[count] = *band;
                tabs[count].x = x;
                tabs[count].y = y;
                tabs[count].width = width;
                tabs[count].height = height;
                tabs[count].slot = which;
                tabs[count].launcher_lit = band->launcher_lit;
                tabs[count].radius = radius >= 0 ? radius : (width < height ? width : height) / 2;
                tabs[count].line = 0;
                tabs[count].square = 0;
                if (!band->builtin)
                        tabs[count].pixels = band->pixels + (unsigned long)(y - band->y) * band->pitch + (unsigned long)(x - band->x);
                count++;
        }
        return count;
}


// What a window fills: nothing, the output, half of it, or a quarter; or the room of its screen, the taskbar left out,
// which only a placement asks for (WINDOW_PLACE_MAXIMIZED) and which follows the taskbar where it is moved.
// The quarters are the four TOP_LEFT..BOTTOM_RIGHT in that order, and compositor_screen_part reads them as such.
#define COMPOSITOR_FLOATING 0
#define COMPOSITOR_MAXIMIZED 1
#define COMPOSITOR_LEFT 2
#define COMPOSITOR_RIGHT 3
#define COMPOSITOR_ROOM 4
#define COMPOSITOR_BOTTOM 5
#define COMPOSITOR_TOP_LEFT 6
#define COMPOSITOR_TOP_RIGHT 7
#define COMPOSITOR_BOTTOM_LEFT 8
#define COMPOSITOR_BOTTOM_RIGHT 9
// The windows, and a tab for each window and a tray and a launcher button for each band (`taskbar display all` is one on every screen).
#define COMPOSITOR_ASSIST_MAX 8
#define COMPOSITOR_GRID_TILES 7
#define COMPOSITOR_CELLS 15u // the four quarters of a screen, a bit each (compositor_tile_cells)
#define COMPOSITOR_OVERLAYS 40 // the snap assist's thumbnails and veils, and the grid's tiles, borders and regions (compositor_overlays)
// A client's surfaces shown as layers of its window, each a frame with no chrome after its window's (wayland_host.c appends them): room for this many in all.
#define COMPOSITOR_LAYERS 64
// The frames a present of `rows` rows may have: two a window (its picture and its line or shadow), the snap preview and the moon's menu a frame
// each, the moon's glow one a band, the overlays and the layers. The arrays sized by it are the rows' (compositor_rows_make), as many as the rows in use.
#define COMPOSITOR_FRAMES_FOR(rows) ((1 + WINDOWS_OUTPUTS) * (unsigned long)(rows) + 4 + 12 * WINDOWS_OUTPUTS + COMPOSITOR_OVERLAYS + COMPOSITOR_LAYERS)
#define COMPOSITOR_PIECES_FOR(rows) (3 * COMPOSITOR_FRAMES_FOR(rows))
#define COMPOSITOR_ROWS_LAYERED(rows) ((unsigned long)(rows) + WINDOWS_OUTPUTS + COMPOSITOR_LAYERS)

static unsigned int compositor_corner_scratch[COMPOSITOR_RADIUS_MOST * COMPOSITOR_RADIUS_MOST];

// A run of the tint's colour and cover, as long as the row routine takes them at a time (compositor_mix_run).
#define COMPOSITOR_TINT_RUN 256

// The pixels the snap preview's tints were made over, all of them since the start: what a drag over a target costs.
unsigned long compositor_tint_pixels;

/*
        A run of a row mixed with one ink: memory_mix_u32_row over it with the colour and cover runs made once for the tint
        (compositor_tint), the rule the card's mix records follow too. Its ends are its own: an ink of alpha 255 is its colour
        filled (the top byte none), and one of alpha 0 leaves every pixel as it is, its top byte with it, so neither is mixed.
*/
HOT static void compositor_mix_run(unsigned int *restrict pixels, long count, unsigned int ink, const unsigned int *restrict colour,
                                   const unsigned char *restrict cover)
{
        if ((ink >> 24) >= 255)
        {
                memory_fill_u32(pixels, (positive)count, ink & 0xffffffu);
                return;
        }
        if ((ink >> 24) == 0)
                return;
        for (long done = 0; done < count; done += COMPOSITOR_TINT_RUN)
        {
                long n = count - done < COMPOSITOR_TINT_RUN ? count - done : COMPOSITOR_TINT_RUN;

                memory_mix_u32_row(pixels + done, colour, cover, (positive)n);
        }
}

/*
        A window's line and round corners drawn again over a tint: its outline less its contents' cross (the pixels
        compositor_tint leaves alone, which hold its contents already), as eight rectangles that meet at no pixel, so each
        pixel is drawn once and a corner is mixed once. The line is four bands, the corners' squares are the ri of the
        radius past the line; a square window, or one with no line, has none.
*/
static void compositor_draw_ring(const struct compositor_target *cell, const struct compositor_frame *f, int r)
{
        int ox, oy, ow, oh, line, ri, x = f->x, y = f->y, w = f->width, h = f->height;

        compositor_outline(f, &ox, &oy, &ow, &oh);
        line = x - ox;
        ri = r > line ? r - line : 0;
        int rects[8][4] = {
                {ox, oy, ow, y - oy},
                {ox, y + h, ow, oy + oh - (y + h)},
                {ox, y, x - ox, h},
                {x + w, y, ox + ow - (x + w), h},
                {x, y, ri, ri},
                {x + w - ri, y, ri, ri},
                {x, y + h - ri, ri, ri},
                {x + w - ri, y + h - ri, ri, ri},
        };
        for (int at = 0; at < 8; at++)
        {
                struct compositor_target part;

                if (rects[at][2] <= 0 || rects[at][3] <= 0)
                        continue;
                part = compositor_clipped(cell, rects[at][0], rects[at][1], rects[at][2], rects[at][3]);
                if (part.x2 > part.x1 && part.y2 > part.y1)
                        compositor_draw_with(&part, f, r);
        }
}

/*
        A tint over a rectangle of the scene, at the ink's own alpha (its top byte), cut to the band being drawn; then
        the frames from `from` up drawn again over it, so what is over the tint is as it is and the tint shows only
        where none of them is. Run after the scene is composed, so what the tint is over is final. Under is the snap
        preview of frames[from], the window it belongs to: its own contents are copied over the tint, so the tint is not
        made where they are (the cross compositor_draw_with copies), and the pixels are the same as with it made.
*/
/*
        A tint's shape, when it has one (a snap preview's: a tile is drawn as the window will be): its corners round at r and
        a line of `line` along its inside in the edge's ink, the rest in the fill's. Each row is a run at one cover between
        two ends drawn a pixel at a time: the corners' squares (the outer mask less the inner one is the line, the inner the
        fill, as a border frame's corner is drawn) on the rows of the corners, and the line's columns on the rest.
*/
struct compositor_shape
{
        int x, y, w, h, r, line;
        unsigned int fill, edge; // 0xaarrggbb
        const unsigned char *outer, *outer_right, *inner, *inner_right;
};

#define COMPOSITOR_SCENE_PLAN_ASM_IMPLEMENTATION
#if defined(__has_include)
# if __has_include("scene_plan.asm.c")
#  include "scene_plan.asm.c"
# elif __has_include("compositor/scene_plan.asm.c")
#  include "compositor/scene_plan.asm.c"
# else
#  include "src/canvas/compositor/scene_plan.asm.c"
# endif
#else
# include "scene_plan.asm.c"
#endif

_Static_assert(COMPOSITOR_RADIUS_MOST == SPLAN_RADIUS_MOST, "COMPOSITOR_RADIUS_MOST != SPLAN_RADIUS_MOST");
_Static_assert(sizeof(struct compositor_shape) == sizeof(struct splan_shape), "compositor_shape != splan_shape size");
_Static_assert(SPLAN_OFFSET(struct compositor_shape, x)           == SPLAN_OFFSET(struct splan_shape, x) &&
               SPLAN_OFFSET(struct compositor_shape, r)           == SPLAN_OFFSET(struct splan_shape, r) &&
               SPLAN_OFFSET(struct compositor_shape, line)        == SPLAN_OFFSET(struct splan_shape, line) &&
               SPLAN_OFFSET(struct compositor_shape, fill)        == SPLAN_OFFSET(struct splan_shape, fill) &&
               SPLAN_OFFSET(struct compositor_shape, edge)        == SPLAN_OFFSET(struct splan_shape, edge) &&
               SPLAN_OFFSET(struct compositor_shape, outer)       == SPLAN_OFFSET(struct splan_shape, outer) &&
               SPLAN_OFFSET(struct compositor_shape, outer_right) == SPLAN_OFFSET(struct splan_shape, outer_right) &&
               SPLAN_OFFSET(struct compositor_shape, inner)       == SPLAN_OFFSET(struct splan_shape, inner) &&
               SPLAN_OFFSET(struct compositor_shape, inner_right) == SPLAN_OFFSET(struct splan_shape, inner_right),
               "compositor_shape != splan_shape layout");
_Static_assert(SPLAN_OFFSET(struct compositor_frame, x)      == 0 &&
               SPLAN_OFFSET(struct compositor_frame, y)      == 4 &&
               SPLAN_OFFSET(struct compositor_frame, width)  == 8 &&
               SPLAN_OFFSET(struct compositor_frame, height) == 12,
               "compositor_frame rect layout");

static void compositor_shape_covers(const struct compositor_shape *s, int px, int my, unsigned int *ce, unsigned int *cf)
{
        splan_shape_covers((const struct splan_shape *)s, px, my, ce, cf);
}

// Unified pure-geometry tint decomposition shared by CPU (compositor_tint) and GPU (compositor_gpu_tint).
struct canvas_tint_sink
{
        int (*corner)(void *ctx, int corner, int cx, int cy, int r, int line, unsigned int ink, unsigned int edge);
        int (*rect)(void *ctx, int x0, int y0, int x1, int y1, unsigned int argb, int is_edge);
};

static void canvas_tint_clamp(int w, int h, int radius, int edge_line, unsigned int edge, int *out_r, int *out_line)
{
        int out[2];

        splan_tint_clamp(w, h, radius, edge_line, edge, out);
        *out_r = out[0];
        *out_line = out[1];
}

static int canvas_emit_tint(const struct canvas_tint_sink *sink, void *ctx, const int *rect, unsigned int ink,
                            int radius, int edge_line, unsigned int edge)
{
        struct splan_tint_plan tp;

        if (!splan_tint_decompose(rect, ink, radius, edge_line, edge, &tp))
                return 0;
        for (unsigned int c = 0; c < tp.corner_count; c++)
                if (!sink->corner(ctx, (int)c, tp.corner_xy[c][0], tp.corner_xy[c][1], tp.r, tp.line, ink, edge))
                        return 0;
        for (unsigned int i = 0; i < tp.rect_count; i++)
                if (!sink->rect(ctx, tp.rect[i].x0, tp.rect[i].y0, tp.rect[i].x1, tp.rect[i].y1,
                                tp.rect[i].argb, tp.rect[i].is_edge))
                        return 0;
        return 1;
}

struct canvas_cpu_tint_ctx
{
        struct compositor_target cell;
        const struct compositor_frame *owner;
        int ri;
        unsigned int colour[COMPOSITOR_TINT_RUN], edge_colour[COMPOSITOR_TINT_RUN];
        unsigned char cover[COMPOSITOR_TINT_RUN], edge_cover[COMPOSITOR_TINT_RUN];
        struct compositor_shape shape;
        unsigned long made;
};

static void canvas_cpu_tint_cut(const struct canvas_cpu_tint_ctx *c, int py, int x2, int *hide_from, int *hide_to)
{
        int out[2], rect[4];

        if (c->owner)
                rect[0] = c->owner->x, rect[1] = c->owner->y, rect[2] = c->owner->width, rect[3] = c->owner->height;
        splan_cpu_tint_cut(c->owner ? rect : 0, c->ri, py, x2, out);
        *hide_from = out[0];
        *hide_to = out[1];
}

static int canvas_cpu_tint_corner(void *raw, int corner, int cx, int cy, int r, int line, unsigned int ink, unsigned int edge)
{
        struct canvas_cpu_tint_ctx *c = (struct canvas_cpu_tint_ctx *)raw;
        int x1, y1, x2, y2;

        (void)line, (void)ink, (void)edge;
        if (!target_clip(&c->cell, cx, cy, r, r, &x1, &y1, &x2, &y2))
                return 1;
        for (int py = y1; py < y2; py++)
        {
                int my = corner & 2 ? cy + r - 1 - py : py - cy, hide_from, hide_to, w = x2 - x1;
                unsigned int *at = c->cell.pixels + (unsigned long)(py - c->cell.oy) * c->cell.pitch + (unsigned long)(x1 - c->cell.ox);
                unsigned char edge_cov[COMPOSITOR_RADIUS_MOST], fill_cov[COMPOSITOR_RADIUS_MOST];
                unsigned int any_edge = 0, any_fill = 0;

                canvas_cpu_tint_cut(c, py, x2, &hide_from, &hide_to);
                for (int k = 0; k < w; k++)
                {
                        int px = x1 + k;
                        unsigned int ce, cf;

                        if (px >= hide_from && px < hide_to)
                        {
                                edge_cov[k] = fill_cov[k] = 0;
                                continue;
                        }
                        compositor_shape_covers(&c->shape, px, my, &ce, &cf);
                        edge_cov[k] = (unsigned char)ce, any_edge |= ce;
                        fill_cov[k] = (unsigned char)cf, any_fill |= cf;
                        c->made++;
                }
                if (any_edge)
                        memory_mix_const_u32_rect(at, c->cell.pitch, edge_cov, (positive)w, (positive)w, 1, c->shape.edge & 0xffffffu, 255);
                if (any_fill)
                        memory_mix_const_u32_rect(at, c->cell.pitch, fill_cov, (positive)w, (positive)w, 1, c->shape.fill & 0xffffffu, 255);
        }
        return 1;
}

static int canvas_cpu_tint_rect(void *raw, int x0, int y0, int x1, int y1, unsigned int argb, int is_edge)
{
        struct canvas_cpu_tint_ctx *c = (struct canvas_cpu_tint_ctx *)raw;
        const unsigned int *col = is_edge ? c->edge_colour : c->colour;
        const unsigned char *cov = is_edge ? c->edge_cover : c->cover;
        int rx1, ry1, rx2, ry2;

        if (!target_clip(&c->cell, x0, y0, x1 - x0, y1 - y0, &rx1, &ry1, &rx2, &ry2))
                return 1;
        for (int py = ry1; py < ry2; py++)
        {
                int hide_from, hide_to, lo, hi;
                unsigned int *at = c->cell.pixels + (unsigned long)(py - c->cell.oy) * c->cell.pitch + (unsigned long)(rx1 - c->cell.ox);

                canvas_cpu_tint_cut(c, py, rx2, &hide_from, &hide_to);
                lo = hide_from < rx2 ? hide_from : rx2;
                hi = hide_to > rx1 ? hide_to : rx1;
                if (lo > rx1)
                {
                        compositor_mix_run(at, lo - rx1, argb, col, cov);
                        c->made += (unsigned long)(lo - rx1);
                }
                if (hi < rx2)
                {
                        compositor_mix_run(at + (hi - rx1), rx2 - hi, argb, col, cov);
                        c->made += (unsigned long)(rx2 - hi);
                }
        }
        return 1;
}

static const struct canvas_tint_sink canvas_cpu_tint_sink = {canvas_cpu_tint_corner, canvas_cpu_tint_rect};

static void compositor_tint(const struct compositor_target *t, const struct compositor_frame *frames, unsigned int count,
                            const int *radii, const int *rect, unsigned int ink, unsigned int from, int under, int radius,
                            int edge_line, unsigned int edge)
{
        struct canvas_cpu_tint_ctx ctx;
        int r, line;

        if (rect[2] <= 0 || rect[3] <= 0)
                return;
        ctx.cell = compositor_clipped(t, rect[0], rect[1], rect[2], rect[3]);
        if (ctx.cell.x2 <= ctx.cell.x1 || ctx.cell.y2 <= ctx.cell.y1)
                return;
        compositor_reading(t);
        ctx.owner = under && from < count && !frames[from].builtin ? &frames[from] : 0;
        ctx.ri = 0;
        ctx.made = 0;
        memory_fill_u32(ctx.colour, COMPOSITOR_TINT_RUN, ink & 0xffffffu);
        memory_fill(ctx.cover, (int)(ink >> 24), COMPOSITOR_TINT_RUN);
        canvas_tint_clamp(rect[2], rect[3], radius, edge_line, edge, &r, &line);
        ctx.shape = (struct compositor_shape){rect[0], rect[1], rect[2], rect[3], r, line, ink, edge, 0, 0, 0, 0};
        if (r || line)
        {
                memory_fill_u32(ctx.edge_colour, COMPOSITOR_TINT_RUN, edge & 0xffffffu);
                memory_fill(ctx.edge_cover, (int)(edge >> 24), COMPOSITOR_TINT_RUN);
                if (r)
                {
                        ctx.shape.outer = compositor_corner_mask(r), ctx.shape.outer_right = compositor_corner_mirror(r);
                        if (r - line > 0)
                        {
                                ctx.shape.inner = compositor_corner_mask(r - line);
                                ctx.shape.inner_right = compositor_corner_mirror(r - line);
                        }
                }
        }
        if (ctx.owner)
        {
                int ox, oy, ow, oh, oline;

                compositor_outline(ctx.owner, &ox, &oy, &ow, &oh);
                oline = ctx.owner->x - ox;
                ctx.ri = radii[from] > oline ? radii[from] - oline : 0;
        }
        canvas_emit_tint(&canvas_cpu_tint_sink, &ctx, rect, ink, radius, edge_line, edge);
        // The bands of a scene are drawn on threads of their own: each adds its own, once.
        if (ctx.made)
                __atomic_fetch_add(&compositor_tint_pixels, ctx.made, __ATOMIC_RELAXED);
        for (unsigned int each = from; each < count; each++)
        {
                int x, y, width, height;

                if (ctx.owner && each == from)
                {
                        compositor_draw_ring(&ctx.cell, ctx.owner, radii[from]);
                        continue;
                }
                compositor_outline(&frames[each], &x, &y, &width, &height);
                if (x < ctx.cell.x2 && x + width > ctx.cell.x1 && y < ctx.cell.y2 && y + height > ctx.cell.y1)
                        compositor_draw_with(&ctx.cell, &frames[each], radii[each]);
        }
}

#ifdef MOONWATER_GPU_C
/*
        A constant cover of the scene's width at one alpha (a mix record of pitch 0 reads its cover from the left edge of its rectangle, so a row of this table
        covers any rectangle of the scene at that alpha). Keyed by the alpha and the width; its place from the buffer's start, 0 for none.
*/
static unsigned int compositor_gpu_const(unsigned int alpha)
{
        struct compositor_gscene *g = &compositor_gscene;
        unsigned char *table;
        unsigned int at = compositor_gpu_slot_tag(-1, (int)alpha, 12, (int)g->width, 0, g->width, &table);

        if (table)
                memory_fill(table, (int)alpha, (positive)g->width);
        return at;
}

// A rectangle of the scene mixed with one colour at one alpha, as compositor_mix_run does it (the colour's own top byte is not the cover: the alpha is).
static b32 compositor_gpu_const_rect(int x0, int y0, int x1, int y1, unsigned int colour, unsigned int alpha)
{
        struct compositor_gscene *g = &compositor_gscene;
        unsigned int at;

        if (x0 < 0)
                x0 = 0;
        if (x1 > (int)g->width)
                x1 = (int)g->width;
        if (x1 <= x0 || y1 <= y0)
                return true;
        at = compositor_gpu_const(alpha);
        if (!at)
                return false;
        compositor_gpu_rect(5, x0, y0, x1, y1, colour, 0, at, 0);
        return true;
}

// The cover of one corner square of a round shape (compositor_shape_cover, read the way the processor reads it in the square's own corner): r by r bytes,
// rows from the square's top, the corner 0 top left, 1 top right, 2 bottom left, 3 bottom right; part 0 = outer edge ring, part 1 = inner fill; its place from the buffer's start, 0 for none.
static unsigned int compositor_gpu_shape(int r, int line, int alpha, int corner, int part)
{
        unsigned char *table;
        unsigned int at = compositor_gpu_slot_tag(r, line, (part ? 24 : 8) + corner, alpha, 0, (unsigned int)(r * r), &table);
        struct compositor_shape s;
        int right = corner & 1, down = (corner & 2) != 0;

        if (!table)
                return at;
        // A square of its own, as the shape's corner: its outer mask (mirrored on the right) and its inner one where the line leaves one.
        memory_zero(&s, sizeof(s));
        s.x = 0, s.y = 0, s.w = 2 * r, s.h = 2 * r, s.r = r, s.line = line;
        s.fill = part ? (unsigned int)alpha << 24 : 0, s.edge = part ? 0 : (unsigned int)alpha << 24;
        s.outer = compositor_corner_mask(r), s.outer_right = compositor_corner_mirror(r);
        if (r - line > 0)
                s.inner = compositor_corner_mask(r - line), s.inner_right = compositor_corner_mirror(r - line);
        for (int row = 0; row < r; row++)
                for (int col = 0; col < r; col++)
                {
                        int my = down ? r - 1 - row : row, px = right ? r + col : col;
                        unsigned int ce, cf;

                        compositor_shape_covers(&s, px, my, &ce, &cf);
                        table[row * r + col] = (unsigned char)(part ? cf : ce);
                }
        return at;
}

static int canvas_gpu_tint_corner(void *ctx, int corner, int cx, int cy, int r, int line, unsigned int ink, unsigned int edge)
{
        struct compositor_gscene *g = (struct compositor_gscene *)ctx;
        int fa = (int)(ink >> 24), ea = (int)(edge >> 24);

        if (line > 0 && ea > 0)
        {
                unsigned int at = compositor_gpu_shape(r, line, ea, corner, 0);

                if (!at)
                        return g->why = COMPOSITOR_GPU_WHY_POOL, 0;
                compositor_gpu_rect(5, cx, cy, cx + r, cy + r, edge & 0xffffffu, 0, at, r);
        }
        if (r - line > 0 && fa > 0)
        {
                unsigned int at = compositor_gpu_shape(r, line, fa, corner, 1);

                if (!at)
                        return g->why = COMPOSITOR_GPU_WHY_POOL, 0;
                compositor_gpu_rect(5, cx, cy, cx + r, cy + r, ink & 0xffffffu, 0, at, r);
        }
        return 1;
}

static int canvas_gpu_tint_rect(void *ctx, int x0, int y0, int x1, int y1, unsigned int argb, int is_edge)
{
        struct compositor_gscene *g = (struct compositor_gscene *)ctx;

        (void)is_edge;
        if (!compositor_gpu_const_rect(x0, y0, x1, y1, argb & 0xffffffu, argb >> 24))
                return g->why = COMPOSITOR_GPU_WHY_POOL, 0;
        return 1;
}

static const struct canvas_tint_sink canvas_gpu_tint_sink = {canvas_gpu_tint_corner, canvas_gpu_tint_rect};

/*
        A tint as compositor_tint draws it over the whole scene, with nothing of it left out (a snap preview lifted into a frame of its own, whose window is
        drawn again over it, or a shared edge's mark), as records via canvas_emit_tint.
*/
static b32 compositor_gpu_tint(const int *rect, unsigned int ink, int radius, int edge_line, unsigned int edge)
{
        struct compositor_gscene *g = &compositor_gscene;

        if (rect[2] <= 0 || rect[3] <= 0)
                return true;
        if (g->count + 64 > g->room - 400)
                return g->why = COMPOSITOR_GPU_WHY_POOL, false;
        return canvas_emit_tint(&canvas_gpu_tint_sink, g, rect, ink, radius, edge_line, edge);
}
#endif

/*
        The tints of a scene, drawn after it is composed: a tint (frame->preview) over what lies under it, from the frame it
        lies under up, so the frames from there on are as they are over the tint (the snap preview is a frame of its own after
        every window and tab that names the window being dragged, so that window, what is over it and the overlays are over
        it, and the windows under it are under it); and a shared edge's indicator (frame->mark) from the frame above its own,
        so the window it is drawn over is under it, not over it.
*/
static void compositor_preview_draw(const struct compositor_target *t, const struct compositor_frame *frames, unsigned int count,
                                    const int *radii)
{
        for (unsigned int at = 0; at < count; at++)
                compositor_tint(t, frames, count, radii, frames[at].preview, frames[at].preview_ink,
                                frames[at].preview_under > 0 ? (unsigned int)frames[at].preview_under - 1 : at, 1, frames[at].preview_radius,
                                frames[at].preview_line, frames[at].preview_edge);
        for (unsigned int at = 0; at < count; at++)
                compositor_tint(t, frames, count, radii, frames[at].mark, frames[at].mark_ink, at + 1, 0, 0, 0, 0);
}

/*
        The snap preview of the frames of the windows, taken off the window it belongs to into a frame of its own, none
        for no preview. The frame goes into the list after the tabs and before the overlays (the grid's tints and the
        assist's thumbnails), and names the window's frame (preview_under), so the tint is drawn under the window being
        dragged, which a press raised over the rest, and under what is over it, the tabs and the overlays; and over every
        window under it, a glass one too. It is not in the windows' frames, so the glass is made from the windows alone,
        and the tint is over a glass window under it once and not also in what it shows.
*/
static int compositor_preview_lift(struct compositor_frame *frames, unsigned int windows, struct compositor_frame *tint)
{
        for (unsigned int at = 0; at < windows; at++)
        {
                if (frames[at].preview[2] <= 0 || frames[at].preview[3] <= 0)
                        continue;
                memory_zero(tint, sizeof(*tint));
                tint->scale = frames[at].scale;
                memory_copy(tint->preview, frames[at].preview, sizeof(tint->preview));
                tint->preview_ink = frames[at].preview_ink;
                tint->preview_radius = frames[at].preview_radius;
                tint->preview_line = frames[at].preview_line;
                tint->preview_edge = frames[at].preview_edge;
                tint->preview_under = (int)at + 1;
                memory_zero(frames[at].preview, sizeof(frames[at].preview));
                return 1;
        }
        return 0;
}

// Every frame's radius, as compositor_radius gives it: made once for the frames of a damage, and read by every band of it.
/*
        Whether the blended frame at has nothing under it in t but the ground: no frame before it whose outline meets its
        own inside t. The frames below are taken cut to t, the damage, the band or the slice being drawn and not the
        screen, so a band that a window under the blended one does not reach draws the blended one over the ground and the
        band that it reaches draws the two as they lie. A frame that does not meet t has nothing to draw there and answers
        yes. The rows where one does meet a frame under it are compositor_blend_under's.
*/
static int compositor_blend_under(const struct compositor_target *t, const struct compositor_frame *frames, unsigned int at,
                                  int *top, int *bottom)
{
        int ax, ay, aw, ah, x1, y1, x2, y2, under = 0;

        compositor_outline(&frames[at], &ax, &ay, &aw, &ah);
        x1 = ax > t->x1 ? ax : t->x1, y1 = ay > t->y1 ? ay : t->y1;
        x2 = ax + aw < t->x2 ? ax + aw : t->x2, y2 = ay + ah < t->y2 ? ay + ah : t->y2;
        if (x2 <= x1 || y2 <= y1)
                return 0;
        for (unsigned int below = 0; below < at; below++)
        {
                int bx, by, bw, bh;

                compositor_outline(&frames[below], &bx, &by, &bw, &bh);
                if (bx >= x2 || bx + bw <= x1 || by >= y2 || by + bh <= y1)
                        continue;
                *top = (by > y1 ? by : y1) < *top ? (by > y1 ? by : y1) : *top;
                *bottom = (by + bh < y2 ? by + bh : y2) > *bottom ? (by + bh < y2 ? by + bh : y2) : *bottom;
                under = 1;
        }
        return under;
}

static int compositor_blend_alone(const struct compositor_target *t, const struct compositor_frame *frames, unsigned int at)
{
        int top = t->y2, bottom = t->y1;

        return !compositor_blend_under(t, frames, at, &top, &bottom);
}

static void compositor_radii(const struct compositor_frame *frames, unsigned int count, int *radii)
{
        for (unsigned int at = 0; at < count; at++)
                radii[at] = compositor_radius(&frames[at]);
}

/*
        The pieces of a damage's frames and the edges they cut the damage at, made once for the damage (compositor_plan_make),
        with each frame's radius (compositor_radii). Every band of the damage draws what lies in its rows from the plan
        (compositor_scene_plan), so none of the bands builds the list again.
*/
struct compositor_plan
{
        int (*box)[4];      // COMPOSITOR_PIECES_FOR the rows in use of each, the rows' (compositor_plan_box and the rest)
        unsigned int *owner;
        unsigned int pieces;
        int *edge;          // the damage's top and bottom, and every piece's top or bottom inside them, sorted
        unsigned int edges;
};

_Static_assert(sizeof(struct compositor_plan) == sizeof(struct splan_plan), "compositor_plan != splan_plan size");
_Static_assert(SPLAN_OFFSET(struct compositor_plan, box)    == SPLAN_OFFSET(struct splan_plan, box) &&
               SPLAN_OFFSET(struct compositor_plan, owner)  == SPLAN_OFFSET(struct splan_plan, owner) &&
               SPLAN_OFFSET(struct compositor_plan, pieces) == SPLAN_OFFSET(struct splan_plan, pieces) &&
               SPLAN_OFFSET(struct compositor_plan, edge)   == SPLAN_OFFSET(struct splan_plan, edge) &&
               SPLAN_OFFSET(struct compositor_plan, edges)  == SPLAN_OFFSET(struct splan_plan, edges),
               "compositor_plan != splan_plan layout");

/*
        The one plan's memory (a plan is made on the loop's thread, one damage at a time), and each band's edges and spans (the band
        threads' COMPOSITOR_BANDS, and the loop's own scene after them): arrays of the rows' reservation (compositor_rows_make), each with
        room for the pieces of every row, where they were arrays on the stack of the pieces of WINDOWS rows.
*/
static int (*compositor_plan_box)[4];
static unsigned int *compositor_plan_owner;
static int *compositor_plan_edge;
static int *compositor_lane_edge[9];
static int (*compositor_lane_span[9])[2];
static int *compositor_scene_radii;

/*
        The scene: inside the target's damage, each window where nothing
        above it covers it and the desktop where nothing is, every pixel
        written once and none read. The frames are bottom first.

        The damage is cut into bands at the top and bottom edge of every
        piece of a window -- a square one is one piece, a round one three,
        its middle and its two sides between the corners -- so in one band
        each piece covers the same columns from the band's top to its
        bottom. The columns are given out from the top piece down: each
        takes what it covers of the spans still unclaimed and leaves the
        rest, which are never more than one more than there are pieces.
        What no piece claims is desktop. The target is drawn on through a
        clip of the cell, so the picture is the one the windows drawn bottom
        to top over a desktop would be, but in the corners of round windows,
        which no piece holds: each of those squares is drawn so, every frame
        bottom to top, into a scratch of its own, and then copied out. The
        target is written and never read.
*/
static void compositor_plan_make(struct compositor_plan *plan, const struct compositor_target *t,
                                 const struct compositor_frame *frames, unsigned int count, const int *radii)
{
        unsigned int piece_cap = 3 * count, edge_cap = 6 * count + 2;

        plan->box = compositor_plan_box;
        plan->owner = compositor_plan_owner;
        plan->edge = compositor_plan_edge;
        plan->pieces = 0;
        plan->edge[0] = t->y1;
        plan->edge[1] = t->y2;
        plan->edges = 2;

        for (unsigned int at = 0; at < count; at++)
        {
                int fx, fy, fw, fh;
                struct splan_add req;

                compositor_outline(&frames[at], &fx, &fy, &fw, &fh);
                req.fx = fx, req.fy = fy, req.x2 = fx + fw, req.y2 = fy + fh;
                req.tx1 = t->x1, req.ty1 = t->y1, req.tx2 = t->x2, req.ty2 = t->y2;
                req.radius = radii[at], req.at = at, req.piece_cap = piece_cap, req.edge_cap = edge_cap;
                splan_plan_add((struct splan_plan *)plan, &req);
        }
}

// The scene of a band (or slice) of a damage, from its plan: the band's edges are its top and bottom and the plan's
// that lie strictly inside them, which are the ones the band would have cut at on its own.
static void compositor_scene_plan(const struct compositor_target *t, const struct compositor_frame *frames,
                                  unsigned int count, const int *radii, const struct compositor_plan *plan, unsigned int lane)
{
        unsigned int *scratch = t->scratch ? t->scratch : compositor_corner_scratch;
        int *edge = compositor_lane_edge[lane];
        const int (*box)[4] = plan->box;
        const unsigned int *owner = plan->owner;
        unsigned int edges = 0, pieces = plan->pieces;

        // A blended frame with a frame under it, a border-only frame (no picture/fill, e.g. snap grid) or a shaped one (whose
        // pieces are not its whole box): draw bottom-to-top so interiors are never left unwritten.
        for (unsigned int at = 0; at < count; at++)
        {
                int border_only = !frames[at].builtin && !frames[at].pixels && !frames[at].fill && frames[at].line > 0;
                int fall_back = (frames[at].blend && !compositor_blend_alone(t, frames, at));

                if (border_only || frames[at].shaped)
                {
                        int fx, fy, fw, fh;

                        compositor_outline(&frames[at], &fx, &fy, &fw, &fh);
                        fall_back |= fx + fw > t->x1 && fx < t->x2 && fy + fh > t->y1 && fy < t->y2;
                }
                if (fall_back)
                {
                        compositor_ground_fill(t, t->x1, t->y1, t->x2 - t->x1, t->y2 - t->y1);
                        for (unsigned int each = 0; each < count; each++)
                                compositor_draw_with(t, &frames[each], radii[each]);
                        compositor_preview_draw(t, frames, count, radii);
                        return;
                }
        }

        edges = splan_band_edges(plan->edge, plan->edges, t->y1, t->y2, edge, plan->edges + 2);

        for (unsigned int band = 0; band + 1 < edges; band++)
        {
                int top = edge[band], bottom = edge[band + 1];
                int (*span)[2] = compositor_lane_span[lane];
                unsigned int spans = 1;

                if (bottom <= top)
                        continue;

                span[0][0] = t->x1;
                span[0][1] = t->x2;

                for (unsigned int at = pieces; at-- && spans;)
                {
                        struct splan_sub_req req;
                        int vis[64][2];

                        if (box[at][1] >= bottom || box[at][3] <= top || box[at][2] <= box[at][0])
                                continue;

                        req.span = span;
                        req.spans = spans;
                        req.span_cap = pieces + 1;
                        req.bx0 = box[at][0];
                        req.bx2 = box[at][2];
                        req.vis = vis;
                        req.vis_cap = 64;
                        req.cursor = 0;
                        while (req.cursor < req.spans)
                        {
                                unsigned int nv = splan_span_subtract(&req);

                                for (unsigned int v = 0; v < nv; v++)
                                {
                                        struct compositor_target cell = *t;

                                        cell.x1 = vis[v][0];
                                        cell.y1 = top;
                                        cell.x2 = vis[v][1];
                                        cell.y2 = bottom;
                                        if (frames[owner[at]].blend)
                                        {
                                                struct compositor_frame alone = frames[owner[at]];

                                                alone.blend = 2;
                                                compositor_draw_with(&cell, &alone, radii[owner[at]]);
                                        }
                                        else
                                                compositor_draw_with(&cell, &frames[owner[at]], radii[owner[at]]);
                                }
                                if (!nv)
                                        break;
                        }
                        spans = req.spans;
                }

                for (unsigned int s = 0; s < spans; s++)
                        compositor_ground_fill(t, span[s][0], top, span[s][1] - span[s][0], bottom - top);
        }

        for (unsigned int at = 0; at < count; at++)
        {
                const struct compositor_frame *f = &frames[at];
                int r = radii[at], fx, fy, fw, fh;

                compositor_outline(f, &fx, &fy, &fw, &fh);
                for (int corner = 0; r && corner < 4; corner++)
                {
                        int cx = corner & 1 ? fx + fw - r : fx, cy = corner & 2 ? fy + fh - r : fy;
                        struct compositor_target square = {scratch, (unsigned long)r, t->width, t->height,
                                                           cx > t->x1 ? cx : t->x1, cy > t->y1 ? cy : t->y1,
                                                           cx + r < t->x2 ? cx + r : t->x2, cy + r < t->y2 ? cy + r : t->y2,
                                                           cx, cy};

                        if (square.x2 <= square.x1 || square.y2 <= square.y1)
                                continue;
                        if (splan_corner_occluded((const struct splan_plan *)plan, at, square.x1, square.y1, square.x2, square.y2))
                                continue;
                        compositor_ground_fill(&square, cx, cy, r, r);
                        for (unsigned int each = 0; each < count; each++)
                                compositor_draw_with(&square, &frames[each], radii[each]);
                        compositor_blit(t, cx, cy, r, r, scratch, (unsigned long)r);
                }
        }
        compositor_preview_draw(t, frames, count, radii);
}

// The scene of a damage with its frames' radii made here, for the callers that have no damage of their own.
static void compositor_scene(const struct compositor_target *t, const struct compositor_frame *frames, unsigned int count)
{
        int *radii = compositor_scene_radii;
        struct compositor_plan plan;

        compositor_radii(frames, count, radii);
        compositor_plan_make(&plan, t, frames, count, radii);
        compositor_scene_plan(t, frames, count, radii, &plan, 8); // the loop's lane, after the bands' (COMPOSITOR_BANDS)
}

/*
        The scene of a large damage, in bands of rows on as many threads: it is
        copies, and one core copies only as fast as its own loads and stores go,
        where the rows of a damage are independent and any core's to write. Each
        band has a corner scratch of its own; the corner masks are made before
        (compositor_corner_masks_ready), so nothing the bands share is written.
        Small damage, under the pool's floor, is drawn here in one band.
*/
#define COMPOSITOR_BANDS 8
_Static_assert(sizeof(compositor_lane_edge) / sizeof(compositor_lane_edge[0]) == COMPOSITOR_BANDS + 1, "a lane a band and the loop's");

// Mapped when the first banded scene is drawn, not kept in the image: 128 KiB of the image's address space is
// what a shell under a 12 MiB cap cannot spare, in every program that links this.
static unsigned int *compositor_band_scratch;

/*
        A scene composed apart: each band a slice of COMPOSITOR_SLICE rows at
        a time, into its own rows of slices (pitch words a row), and each
        slice handed to flush while it is still in cache, which stores it to
        the card and says the rows it changed there, first to last, -1 none.
*/
#define COMPOSITOR_SLICE 16

struct compositor_apart
{
        void (*flush)(const struct compositor_target *slice, int *first, int *last);
        unsigned int *slices;
        unsigned long pitch;
};

struct compositor_banding
{
        const struct compositor_target *target;
        const struct compositor_frame *frames;
        unsigned int count, bands;
        const struct compositor_apart *apart;
        const int *radii;
        const struct compositor_plan *plan;
        int first[COMPOSITOR_BANDS], last[COMPOSITOR_BANDS];
        int read_top, read_bottom; // the rows of a target only written that the scene reads (compositor_scene_reads): composed aside
};

/*
        What of a scene reads the target it is composed into, which a scanout cannot pay for: it is write-combined memory on
        most cards, where a word loaded is a trip across the bus (about ten megabytes a second, compositor_changed_ready).
        A frame blended over another frame (frame->blend, compositor_blend_under) has every frame drawn over the last in the
        target, in each band or slice that holds a row of the two meeting, so those rows read it; one with the ground alone
        under it is laid over a row of the ground and reads nothing. A tint (a snap preview, a shared edge's mark) mixes over
        the target and has the frames over it drawn again over its rectangle, so its rows do. Answers whether any row reads,
        and the rows from *top to *bottom, inside the target's.
*/
static int compositor_scene_reads(const struct compositor_target *t, const struct compositor_frame *frames, unsigned int count,
                                  int *top, int *bottom)
{
        *top = t->y2, *bottom = t->y1;
        for (unsigned int at = 0; at < count; at++)
        {
                if (frames[at].blend)
                        compositor_blend_under(t, frames, at, top, bottom);
                if ((!frames[at].builtin && !frames[at].pixels && !frames[at].fill && frames[at].line > 0) || frames[at].shaped)
                {
                        int fx, fy, fw, fh;

                        compositor_outline(&frames[at], &fx, &fy, &fw, &fh);
                        if (fx + fw > t->x1 && fx < t->x2 && fy + fh > t->y1 && fy < t->y2)
                        {
                                *top = fy < *top ? fy : *top;
                                *bottom = fy + fh > *bottom ? fy + fh : *bottom;
                        }
                }
                for (int k = 0; k < 2; k++)
                {
                        const int *r = k ? frames[at].mark : frames[at].preview;

                        if (r[2] <= 0 || r[3] <= 0)
                                continue;
                        *top = r[1] < *top ? r[1] : *top;
                        *bottom = r[1] + r[3] > *bottom ? r[1] + r[3] : *bottom;
                }
        }
        *top = *top < t->y1 ? t->y1 : *top;
        *bottom = *bottom > t->y2 ? t->y2 : *bottom;
        return *bottom > *top;
}

// The slices of the rows a scene reads, COMPOSITOR_SLICE rows of the damage's width for each band, mapped when a scene first reads
// and grown as the glass's scratch is (compositor_scratch, glass.c).
static unsigned int *compositor_aside;
static unsigned long compositor_aside_bytes;
static unsigned int *compositor_scratch(unsigned int **at, unsigned long *had, unsigned long bytes);

static void compositor_scene_band(address_any context, positive index)
{
        struct compositor_banding *banding = (struct compositor_banding *)context;
        struct compositor_target band = *banding->target;
        long height = band.y2 - band.y1;

        band.y1 = banding->target->y1 + (int)(height * (long)index / banding->bands);
        band.y2 = banding->target->y1 + (int)(height * (long)(index + 1) / banding->bands);
        band.scratch = compositor_band_scratch
                           ? compositor_band_scratch + index * (COMPOSITOR_RADIUS_MOST * COMPOSITOR_RADIUS_MOST)
                           : 0;
        banding->first[index] = banding->last[index] = -1;
        if (band.y2 <= band.y1)
                return;
        // Not composed apart, the band is written straight into the caller's target, which is a scanout (the screen's, a strip of
        // it the card left, an overlay plane's): only written, so its copies stream. The rows of it the scene reads are composed
        // aside, a slice at a time into memory of the band's own, and each slice copied out, so nothing reads the target.
        if (!banding->apart)
        {
                int a = banding->read_top > band.y1 ? banding->read_top : band.y1;
                int b = banding->read_bottom < band.y2 ? banding->read_bottom : band.y2;
                struct compositor_target part = band;

                band.out = 1;
                if (b <= a || !compositor_aside)
                {
                        compositor_scene_plan(&band, banding->frames, banding->count, banding->radii, banding->plan, (unsigned int)index);
                        return;
                }
                part.out = 1, part.y2 = a;
                if (part.y2 > part.y1)
                        compositor_scene_plan(&part, banding->frames, banding->count, banding->radii, banding->plan, (unsigned int)index);
                for (int top = a; top < b; top += COMPOSITOR_SLICE)
                {
                        struct compositor_target slice = band;
                        unsigned long pitch = (unsigned long)(band.x2 - band.x1);

                        slice.y1 = top;
                        slice.y2 = top + COMPOSITOR_SLICE < b ? top + COMPOSITOR_SLICE : b;
                        slice.pixels = compositor_aside + index * COMPOSITOR_SLICE * pitch;
                        slice.pitch = pitch;
                        slice.ox = band.x1, slice.oy = top, slice.out = 0;
                        compositor_scene_plan(&slice, banding->frames, banding->count, banding->radii, banding->plan, (unsigned int)index);
                        compositor_blit(&band, band.x1, top, band.x2 - band.x1, slice.y2 - top, slice.pixels, pitch);
                }
                part.y1 = b, part.y2 = band.y2;
                if (part.y2 > part.y1)
                        compositor_scene_plan(&part, banding->frames, banding->count, banding->radii, banding->plan, (unsigned int)index);
                return;
        }
        for (int top = band.y1; top < band.y2; top += COMPOSITOR_SLICE)
        {
                struct compositor_target slice = band;
                int first, last;

                slice.y1 = top;
                slice.y2 = top + COMPOSITOR_SLICE < band.y2 ? top + COMPOSITOR_SLICE : band.y2;
                slice.pixels = banding->apart->slices + index * COMPOSITOR_SLICE * banding->apart->pitch;
                slice.pitch = banding->apart->pitch;
                slice.ox = 0;
                slice.oy = top;
                compositor_scene_plan(&slice, banding->frames, banding->count, banding->radii, banding->plan, (unsigned int)index);
                banding->apart->flush(&slice, &first, &last);
                if (first < 0)
                        continue;
                banding->first[index] = banding->first[index] < 0 ? first : banding->first[index];
                banding->last[index] = last;
        }
}

// The scene of a damage, in bands where it is large; composed apart (apart not none), the rows it changed on the card
// are rows[0] to rows[1], rows[0] -1 for none.
static void compositor_scene_banded(const struct compositor_target *t, const struct compositor_frame *frames,
                                    unsigned int count, const struct compositor_apart *apart, int rows[2])
{
        positive bytes = (positive)(t->x2 - t->x1) * (positive)(t->y2 - t->y1) * 4;
        positive bands = parallel_width();
        int *radii = compositor_scene_radii;
        struct compositor_plan plan;

        compositor_radii(frames, count, radii);
        compositor_plan_make(&plan, t, frames, count, radii);
        struct compositor_banding banding = {t, frames, count, 1, apart, radii, &plan, {0}, {0}, 0, 0};

        bands = bands < COMPOSITOR_BANDS ? bands : COMPOSITOR_BANDS;
        bands = bands < (positive)(t->y2 - t->y1) / 16 ? bands : (positive)(t->y2 - t->y1) / 16;
        // A target only written that the scene reads: room for each band's slice, as wide as the damage, made here before the bands.
        if (!apart && compositor_scene_reads(t, frames, count, &banding.read_top, &banding.read_bottom))
        {
                compositor_scratch(&compositor_aside, &compositor_aside_bytes,
                                   (unsigned long)COMPOSITOR_BANDS * COMPOSITOR_SLICE * (unsigned long)(t->x2 - t->x1) * 4);
        }
        if (bytes >= PARALLEL_MINIMUM_BYTES && bands >= 2 && !compositor_band_scratch)
                compositor_band_scratch = (unsigned int *)compositor_map_zeroed(
                    (unsigned long)COMPOSITOR_BANDS * COMPOSITOR_RADIUS_MOST * COMPOSITOR_RADIUS_MOST * sizeof(unsigned int));
        if (bytes < PARALLEL_MINIMUM_BYTES || bands < 2 || !compositor_band_scratch)
                compositor_scene_band(&banding, 0);
        else
        {
                banding.bands = (unsigned int)bands;
                parallel_for(compositor_scene_band, &banding, bands, bytes);
        }
        rows[0] = rows[1] = -1;
        for (unsigned int at = 0; at < banding.bands; at++)
                if (banding.first[at] >= 0)
                {
                        rows[0] = rows[0] < 0 ? banding.first[at] : rows[0];
                        rows[1] = banding.last[at];
                }
}

// Every corner mask the frames draw with, made now, so no band makes one while another reads it.
static void compositor_corner_masks_ready(const struct compositor_frame *frames, unsigned int count)
{
        for (unsigned int at = 0; at < count; at++)
        {
                int r = compositor_radius(&frames[at]), ox, oy, ow, oh;

                if (r)
                {
                        compositor_outline(&frames[at], &ox, &oy, &ow, &oh);
                        compositor_corner_mask(r);
                        if (r > frames[at].x - ox)
                                compositor_corner_mask(r - (frames[at].x - ox));
                        if (frames[at].lit && frames[at].lit_w > frames[at].x - ox && r > frames[at].lit_w)
                                compositor_corner_mask(r - frames[at].lit_w);
                }
                if (frames[at].preview[2] > 0 && frames[at].preview[3] > 0 && frames[at].preview_radius > 0)
                {
                        int pr = 0, pl = 0;

                        canvas_tint_clamp(frames[at].preview[2], frames[at].preview[3], frames[at].preview_radius,
                                          frames[at].preview_line, frames[at].preview_edge, &pr, &pl);
                        if (pr > 0)
                        {
                                compositor_corner_mask(pr);
                                if (pl > 0 && pr > pl)
                                        compositor_corner_mask(pr - pl);
                        }
                }
        }
}

/*
        A finger's mark, `moonwater canvas touch on`: a faint disc of the held ink inside a ring of it a logical pixel
        wide, radius COMPOSITOR_SPOT to the scale round the point the finger is on, at alpha 255ths of itself as it fades
        once the finger is up. Over the scene and under the pointer, through the target's clip. The disc is the corner
        masks' quarter circles four times over, mirrored as a window's four corners are: the outer one is the ring's
        outside, and the one a ring's width smaller its inside and the disc. Each pixel is the target's with the disc's
        share mixed over it and the ring's over that, so the target is read here: the scene's slices and the scratch a
        mark is composed into, never the scanout.
*/
#define COMPOSITOR_SPOT 22
#define COMPOSITOR_SPOT_FILL 60  // the disc's alpha at its strongest, of 255
#define COMPOSITOR_SPOT_RING 220 // the ring's

// The radius of a mark at a scale, in device pixels: no more than the masks are made for.
static int compositor_spot_radius(int scale)
{
        int radius = COMPOSITOR_SPOT * compositor_px1(scale);

        return radius > COMPOSITOR_MASK_MOST ? COMPOSITOR_MASK_MOST : radius;
}

static void compositor_spot_draw(const struct compositor_target *t, int cx, int cy, int scale, unsigned int alpha)
{
        int radius = compositor_spot_radius(scale), ring = compositor_px1(scale), inner = radius - ring;
        int x1, y1, x2, y2;
        unsigned int fill = COMPOSITOR_SPOT_FILL * alpha / 255, edge = COMPOSITOR_SPOT_RING * alpha / 255;
        const unsigned char *outer_mask, *inner_mask;

        if (!alpha || inner < 1 || !target_clip(t, cx - radius, cy - radius, 2 * radius, 2 * radius, &x1, &y1, &x2, &y2))
                return;
        compositor_reading(t);
        outer_mask = compositor_corner_mask(radius);
        inner_mask = compositor_corner_mask(inner);
        if (x2 - x1 <= 512)
        {
                int w = x2 - x1;
                unsigned char in_row[512], ring_row[512];

                for (int py = y1; py < y2; py++)
                {
                        int my = py < cy ? py - (cy - radius) : cy + radius - 1 - py;
                        unsigned int *at = t->pixels + (unsigned long)(py - t->oy) * t->pitch + (unsigned long)(x1 - t->ox);
                        unsigned int any_in = 0, any_ring = 0;

                        for (int k = 0; k < w; k++)
                        {
                                int px = x1 + k, mx = px < cx ? px - (cx - radius) : cx + radius - 1 - px;
                                unsigned int out = outer_mask[my * radius + mx];
                                unsigned int in = mx >= ring && my >= ring ? inner_mask[(my - ring) * inner + (mx - ring)] : 0;
                                unsigned int diff = out > in ? out - in : 0;

                                in_row[k] = (unsigned char)in, any_in |= in;
                                ring_row[k] = (unsigned char)diff, any_ring |= diff;
                        }
                        if (any_in && fill)
                                memory_mix_const_u32_rect(at, t->pitch, in_row, (positive)w, (positive)w, 1, COMPOSITOR_INK_LINE_HELD, fill);
                        if (any_ring && edge)
                                memory_mix_const_u32_rect(at, t->pitch, ring_row, (positive)w, (positive)w, 1, COMPOSITOR_INK_LINE_HELD, edge);
                }
                return;
        }
        for (int py = y1; py < y2; py++)
        {
                // The pixel's place in the quarter it is mirrored into: 0 at the disc's outside, radius - 1 at its middle.
                int my = py < cy ? py - (cy - radius) : cy + radius - 1 - py;
                unsigned int *at = t->pixels + (unsigned long)(py - t->oy) * t->pitch + (unsigned long)(x1 - t->ox);

                for (int px = x1; px < x2; px++, at++)
                {
                        int mx = px < cx ? px - (cx - radius) : cx + radius - 1 - px;
                        unsigned int out = outer_mask[my * radius + mx];
                        unsigned int in = mx >= ring && my >= ring ? inner_mask[(my - ring) * inner + (mx - ring)] : 0;
                        unsigned int pixel;

                        if (!out)
                                continue;
                        pixel = *at;
                        if (in)
                                pixel = compositor_mix(pixel, COMPOSITOR_INK_LINE_HELD, in * fill / 255);
                        if (out > in)
                                pixel = compositor_mix(pixel, COMPOSITOR_INK_LINE_HELD, (out - in) * edge / 255);
                        *at = pixel;
                }
        }
}

/*
        Native Canvas external-surface pixel & orientation blitter primitives:
        BT.601 NV12->XRGB decode, premultiplied alpha-over, 8/10-bit FourCC row conversion,
        and unified 8-orientation bit-table crop/scale/y-invert blitter shared across protocols.
*/
#define CANVAS_FOURCC_ARGB8888    0x34325241u
#define CANVAS_FOURCC_XRGB8888    0x34325258u
#define CANVAS_FOURCC_ABGR8888    0x34324241u
#define CANVAS_FOURCC_XBGR8888    0x34324258u
#define CANVAS_FOURCC_ARGB2101010 0x30335241u
#define CANVAS_FOURCC_XRGB2101010 0x30335258u
#define CANVAS_FOURCC_ABGR2101010 0x30334241u
#define CANVAS_FOURCC_XBGR2101010 0x30334258u
#define CANVAS_FOURCC_NV12        0x3231564eu

static unsigned int canvas_ext_yuv_rgb(long yv, long u, long v)
{
        long c = yv < 16 ? 0 : yv - 16, d = u - 128, e = v - 128;
        long r = (298 * c + 409 * e + 128) >> 8;
        long g = (298 * c - 100 * d - 208 * e + 128) >> 8;
        long b = (298 * c + 516 * d + 128) >> 8;

        r = r < 0 ? 0 : r > 255 ? 255 : r;
        g = g < 0 ? 0 : g > 255 ? 255 : g;
        b = b < 0 ? 0 : b > 255 ? 255 : b;
        return 0xff000000u | (unsigned int)r << 16 | (unsigned int)g << 8 | (unsigned int)b;
}

static inline unsigned int canvas_ext_over(unsigned int over, unsigned int under)
{
        return compositor_over_pixel(under, over) | 0xff000000u;
}

#if defined(__has_include)
# if __has_include("compose.asm.c")
#  include "compose.asm.c"
# elif __has_include("compositor/compose.asm.c")
#  include "compositor/compose.asm.c"
# else
#  include "src/canvas/compositor/compose.asm.c"
# endif
#else
# include "compose.asm.c"
#endif

static inline INLINE CONST unsigned int canvas_ext_pixel_argb(unsigned int v, unsigned int fourcc)
{
        unsigned int r, g, b, a;

        switch (fourcc)
        {
        case CANVAS_FOURCC_ABGR8888:
#if defined(__x86_64__) || defined(__aarch64__)
                return canvas_ext_abgr_to_argb(v);
#else
                return (v & 0xff00ff00u) | ((v & 0xffu) << 16) | ((v >> 16) & 0xffu);
#endif
        case CANVAS_FOURCC_XBGR8888:
#if defined(__x86_64__) || defined(__aarch64__)
                return canvas_ext_abgr_to_argb(v) | 0xff000000u;
#else
                return 0xff000000u | (v & 0x0000ff00u) | ((v & 0xffu) << 16) | ((v >> 16) & 0xffu);
#endif
        case CANVAS_FOURCC_ARGB2101010:
        case CANVAS_FOURCC_XRGB2101010:
                r = (v >> 22) & 0xffu, g = (v >> 12) & 0xffu, b = (v >> 2) & 0xffu;
                a = fourcc == CANVAS_FOURCC_XRGB2101010 ? 0xffu : ((v >> 30) * 85u);
                return (a << 24) | (r << 16) | (g << 8) | b;
        case CANVAS_FOURCC_ABGR2101010:
        case CANVAS_FOURCC_XBGR2101010:
                b = (v >> 22) & 0xffu, g = (v >> 12) & 0xffu, r = (v >> 2) & 0xffu;
                a = fourcc == CANVAS_FOURCC_XBGR2101010 ? 0xffu : ((v >> 30) * 85u);
                return (a << 24) | (r << 16) | (g << 8) | b;
        case CANVAS_FOURCC_XRGB8888:
                return v | 0xff000000u;
        default:
                return v;
        }
}

static void canvas_ext_convert_row(unsigned int *dst, const unsigned int *src, long count, unsigned int fourcc, int blend)
{
        if (!blend || fourcc == CANVAS_FOURCC_XRGB8888 || fourcc == CANVAS_FOURCC_XBGR8888 ||
            fourcc == CANVAS_FOURCC_XRGB2101010 || fourcc == CANVAS_FOURCC_XBGR2101010)
        {
                switch (fourcc)
                {
                case CANVAS_FOURCC_ARGB8888:
                        memory_copy_apart(dst, src, (positive)count * 4);
                        return;
                case CANVAS_FOURCC_XRGB8888:
                        memory_or_u32(dst, src, (positive)count, 0xff000000u);
                        return;
                case CANVAS_FOURCC_ABGR8888:
                        memory_swizzle_rb_u32(dst, src, (positive)count, 0u);
                        return;
                case CANVAS_FOURCC_XBGR8888:
                        memory_swizzle_rb_u32(dst, src, (positive)count, 0xff000000u);
                        return;
                case CANVAS_FOURCC_ARGB2101010:
                        memory_pack_2101010_u32(dst, src, (positive)count, 0u);
                        return;
                case CANVAS_FOURCC_XRGB2101010:
                        memory_pack_2101010_u32(dst, src, (positive)count, 2u);
                        return;
                case CANVAS_FOURCC_ABGR2101010:
                        memory_pack_2101010_u32(dst, src, (positive)count, 1u);
                        return;
                case CANVAS_FOURCC_XBGR2101010:
                        memory_pack_2101010_u32(dst, src, (positive)count, 3u);
                        return;
                default:
                        for (long i = 0; i < count; i++)
                                dst[i] = canvas_ext_pixel_argb(src[i], fourcc);
                        return;
                }
        }
        if (fourcc == CANVAS_FOURCC_ARGB8888)
        {
                memory_over_u32_rect(dst, (positive)count, src, (positive)count, (positive)count, 1);
                return;
        }
        if (fourcc == CANVAS_FOURCC_ABGR8888)
        {
                canvas_swizzle_over_u32_row(dst, src, (unsigned long)count);
                return;
        }
        if (fourcc == CANVAS_FOURCC_ABGR2101010)
        {
                canvas_pack_2101010_over_u32_row(dst, src, (unsigned long)count);
                return;
        }
        if (fourcc == CANVAS_FOURCC_ARGB2101010)
        {
                unsigned int chunk[1024];

                for (long off = 0; off < count; off += 1024)
                {
                        long take = count - off < 1024 ? count - off : 1024;

                        memory_pack_2101010_u32(chunk, src + off, (positive)take, 0u);
                        memory_over_u32_rect(dst + off, (positive)take, chunk, (positive)take, (positive)take, 1);
                }
                return;
        }
        for (long i = 0; i < count; i++)
                dst[i] = canvas_ext_over(canvas_ext_pixel_argb(src[i], fourcc), dst[i]);
}

struct canvas_ext_blit
{
        const unsigned char *pixels, *uv_base;
        unsigned long stride, uv_stride;
        long width, height;
        unsigned int fourcc;
        int transform, y_invert, blend, streaming;
        long src_x, src_y, src_w, src_h; // 24.8 fixed-point; src_w <= 0 means full transformed buffer
        long dst_w, dst_h;               // <= 0 means transformed buffer size
        long dest_x, dest_y;
        unsigned int *to;
        unsigned long to_pitch;
        long to_w, to_h;
        const int (*rects)[4];           // optional [x, y, w, h] damage rects (null/0 -> full)
        long rect_count;
};

static int canvas_ext_xform_blit(const struct canvas_ext_blit *b, int out_box[4])
{
        long bw, bh, bw_t, bh_t, tw, th, sx256, sy256, sw256, sh256, dx0, dy0, ox1, oy1, ox2, oy2;
        int tr;

        if (!b || !b->pixels || !b->to || b->width <= 0 || b->height <= 0)
                return 0;
        bw = b->width, bh = b->height, tr = b->transform & 7;
        bw_t = (tr & 1) ? bh : bw, bh_t = (tr & 1) ? bw : bh;
        tw = b->dst_w > 0 ? b->dst_w : bw_t, th = b->dst_h > 0 ? b->dst_h : bh_t;
        sx256 = b->src_w > 0 ? b->src_x : 0, sy256 = b->src_w > 0 ? b->src_y : 0;
        sw256 = b->src_w > 0 ? b->src_w : bw_t * 256, sh256 = b->src_w > 0 ? b->src_h : bh_t * 256;
        dx0 = b->dest_x, dy0 = b->dest_y;
        ox1 = dx0 < 0 ? -dx0 : 0, oy1 = dy0 < 0 ? -dy0 : 0;
        ox2 = dx0 + tw > b->to_w ? b->to_w - dx0 : tw;
        oy2 = dy0 + th > b->to_h ? b->to_h - dy0 : th;
        if (tw <= 0 || th <= 0 || ox2 <= ox1 || oy2 <= oy1)
                return 0;
        if (out_box)
                out_box[0] = (int)(dx0 + ox1), out_box[1] = (int)(dy0 + oy1), out_box[2] = (int)(dx0 + ox2), out_box[3] = (int)(dy0 + oy2);

        // Fast unscaled, untransformed 32-bit RGB path with optional damage-rect clipping and WC streaming row reads.
        if (b->fourcc != CANVAS_FOURCC_NV12 && !tr &&
            sx256 == 0 && sy256 == 0 && sw256 == tw * 256 && sh256 == th * 256 && tw == bw && th == bh)
        {
                long count = b->rects && b->rect_count > 0 ? b->rect_count : 1;
                unsigned int row_buf[4096];
                unsigned long src_pitch = b->stride / 4;
                const unsigned int *src_pixels = (const unsigned int *)b->pixels;
                int touched = 0;

                for (long at = 0; at < count; at++)
                {
                        long left = b->rects && b->rect_count > 0 ? b->rects[at][0] : 0;
                        long top = b->rects && b->rect_count > 0 ? b->rects[at][1] : 0;
                        long right = b->rects && b->rect_count > 0 ? left + b->rects[at][2] : bw;
                        long bottom = b->rects && b->rect_count > 0 ? top + b->rects[at][3] : bh;

                        left = left < 0 ? 0 : left, top = top < 0 ? 0 : top;
                        right = right > bw ? bw : right, bottom = bottom > bh ? bh : bottom;
                        if (dx0 + left < 0)
                                left = -dx0;
                        if (dy0 + top < 0)
                                top = -dy0;
                        if (dx0 + right > b->to_w)
                                right = b->to_w - dx0;
                        if (dy0 + bottom > b->to_h)
                                bottom = b->to_h - dy0;
                        if (right <= left || bottom <= top)
                                continue;
                        {
                                long w = right - left, h = bottom - top;
                                unsigned int *dst_base = b->to + (unsigned long)(dy0 + top) * b->to_pitch + (unsigned long)(dx0 + left);

                                for (long ry = 0; ry < h; ry++)
                                {
                                        long sy = b->y_invert ? (bh - 1 - (top + ry)) : (top + ry);
                                        const unsigned int *src_row = src_pixels + (unsigned long)sy * src_pitch + (unsigned long)left;

                                        if (b->streaming && w <= 4096)
                                        {
                                                memory_copy_rect_stream_u32(row_buf, (positive)w, src_row, src_pitch, (positive)w, 1);
                                                src_row = row_buf;
                                        }
                                        canvas_ext_convert_row(dst_base + (unsigned long)ry * b->to_pitch, src_row, w, b->fourcc, b->blend);
                                }
                        }
                        if (out_box)
                        {
                                int x1 = (int)(dx0 + left), y1 = (int)(dy0 + top), x2 = (int)(dx0 + right), y2 = (int)(dy0 + bottom);

                                if (!touched)
                                        out_box[0] = x1, out_box[1] = y1, out_box[2] = x2, out_box[3] = y2;
                                else
                                {
                                        out_box[0] = x1 < out_box[0] ? x1 : out_box[0], out_box[1] = y1 < out_box[1] ? y1 : out_box[1];
                                        out_box[2] = x2 > out_box[2] ? x2 : out_box[2], out_box[3] = y2 > out_box[3] ? y2 : out_box[3];
                                }
                        }
                        touched = 1;
                }
                return touched;
        }
        // Fast scaled 32-bit RGB (8-bit & 10-bit, opaque or blended) chunked through L1 scratch (no 2-pass WC RMW).
        if ((b->fourcc == CANVAS_FOURCC_ARGB8888 || b->fourcc == CANVAS_FOURCC_XRGB8888 ||
             b->fourcc == CANVAS_FOURCC_ABGR8888 || b->fourcc == CANVAS_FOURCC_XBGR8888 ||
             b->fourcc == CANVAS_FOURCC_ARGB2101010 || b->fourcc == CANVAS_FOURCC_XRGB2101010 ||
             b->fourcc == CANVAS_FOURCC_ABGR2101010 || b->fourcc == CANVAS_FOURCC_XBGR2101010) &&
            !tr && !b->y_invert && !b->streaming &&
            sx256 == 0 && sy256 == 0 && sw256 == bw * 256 && sh256 == bh * 256)
        {
                unsigned int scratch[4096];
                int is_10 = b->fourcc == CANVAS_FOURCC_ARGB2101010 || b->fourcc == CANVAS_FOURCC_XRGB2101010 ||
                            b->fourcc == CANVAS_FOURCC_ABGR2101010 || b->fourcc == CANVAS_FOURCC_XBGR2101010;
                int is_bgr = b->fourcc == CANVAS_FOURCC_ABGR8888 || b->fourcc == CANVAS_FOURCC_XBGR8888 ||
                             b->fourcc == CANVAS_FOURCC_ABGR2101010 || b->fourcc == CANVAS_FOURCC_XBGR2101010;
                int is_x = b->fourcc == CANVAS_FOURCC_XRGB8888 || b->fourcc == CANVAS_FOURCC_XBGR8888 ||
                           b->fourcc == CANVAS_FOURCC_XRGB2101010 || b->fourcc == CANVAS_FOURCC_XBGR2101010;

                if (!b->blend && b->fourcc == CANVAS_FOURCC_ARGB8888)
                {
                        unsigned int *dst_base = b->to + (unsigned long)(dy0 + oy1) * b->to_pitch + (unsigned long)(dx0 + ox1);
                        memory_resample_u32_rect(dst_base, b->to_pitch, (positive)(ox2 - ox1), (positive)(oy2 - oy1),
                                                 (const unsigned int *)b->pixels, (positive)(b->stride / 4),
                                                 (positive)bw, (positive)bh, (positive)tw, (positive)th,
                                                 (positive)ox1, (positive)oy1);
                        return 1;
                }
                for (long cx = ox1; cx < ox2; cx += 1024)
                {
                        long cw = ox2 - cx < 1024 ? ox2 - cx : 1024;
                        long chunk = 4096 / cw;

                        for (long py = oy1; py < oy2; py += chunk)
                        {
                                long rows = oy2 - py < chunk ? oy2 - py : chunk;
                                unsigned int *dst = b->to + (unsigned long)(dy0 + py) * b->to_pitch + (unsigned long)(dx0 + cx);
                                positive count = (positive)cw * (positive)rows;

                                memory_resample_u32_rect(scratch, (positive)cw, (positive)cw, (positive)rows,
                                                         (const unsigned int *)b->pixels, (positive)(b->stride / 4),
                                                         (positive)bw, (positive)bh, (positive)tw, (positive)th,
                                                         (positive)cx, (positive)py);
                                if (is_10)
                                        memory_pack_2101010_u32(scratch, scratch, count, (positive)((is_bgr ? 1u : 0u) | (is_x ? 2u : 0u)));
                                else if (is_bgr)
                                        memory_swizzle_rb_u32(scratch, scratch, count, is_x ? 0xff000000u : 0u);
                                else if (is_x)
                                        memory_or_u32(scratch, scratch, count, 0xff000000u);
                                if (b->blend)
                                        memory_over_u32_rect(dst, b->to_pitch, scratch, (positive)cw, (positive)cw, (positive)rows);
                                else
                                        memory_copy_rect_u32(dst, b->to_pitch, scratch, (positive)cw, (positive)cw, (positive)rows);
                        }
                }
                return 1;
        }
        // Fast 1:1 unscaled NV12 -> XRGB row path via lib.c SIMD (AVX2/SSE2/NEON).
        if (b->fourcc == CANVAS_FOURCC_NV12 && !tr && !b->blend && b->uv_base && b->uv_stride > 0 &&
            sx256 == 0 && sy256 == 0 && sw256 == bw * 256 && sh256 == bh * 256 && tw == bw && th == bh && (ox1 & 1L) == 0)
        {
                for (long oy = oy1; oy < oy2; oy++)
                {
                        long by = b->y_invert ? bh - 1 - oy : oy;
                        unsigned int *dst = b->to + (unsigned long)(dy0 + oy) * b->to_pitch + (unsigned long)(dx0 + ox1);
                        const unsigned char *y_row = b->pixels + (unsigned long)by * b->stride + (unsigned long)ox1;
                        const unsigned char *uv_row = b->uv_base + (unsigned long)(by >> 1) * b->uv_stride + (unsigned long)ox1;

                        memory_nv12_to_xrgb_row(dst, y_row, uv_row, (positive)(ox2 - ox1));
                }
                return 1;
        }
        // Fast scaled/cropped opaque NV12 -> XRGB path: SIMD-convert each unique source row once, then gather.
        if (b->fourcc == CANVAS_FOURCC_NV12 && !tr && !b->blend && b->uv_base && b->uv_stride > 0 && bw > 0 && bw <= 4096 && ox2 <= 4096)
        {
                long tx_buf[4096], min_bx = bw, max_bx = 0, last_by = -1;
                unsigned int nv_row[4096];

                for (long ox = ox1; ox < ox2; ox++)
                {
                        long tx = (sx256 + ((ox * 2 + 1) * sw256) / (2 * tw)) >> 8;

                        tx = tx < 0 ? 0 : tx >= bw ? bw - 1 : tx;
                        tx_buf[ox] = tx;
                        if (tx < min_bx)
                                min_bx = tx;
                        if (tx > max_bx)
                                max_bx = tx;
                }
                if (min_bx <= max_bx)
                {
                        long x_even = min_bx & ~1L, x_len = max_bx - x_even + 1;

                        for (long oy = oy1; oy < oy2; oy++)
                        {
                                unsigned int *dst = b->to + (unsigned long)(dy0 + oy) * b->to_pitch + (unsigned long)dx0;
                                long ty = (sy256 + ((oy * 2 + 1) * sh256) / (2 * th)) >> 8;
                                long by;

                                ty = ty < 0 ? 0 : ty >= bh ? bh - 1 : ty;
                                by = b->y_invert ? bh - 1 - ty : ty;
                                if (by != last_by)
                                {
                                        memory_nv12_to_xrgb_row(nv_row + x_even,
                                                                b->pixels + (unsigned long)by * b->stride + (unsigned long)x_even,
                                                                b->uv_base + (unsigned long)(by >> 1) * b->uv_stride + (unsigned long)x_even,
                                                                (positive)x_len);
                                        last_by = by;
                                }
                                for (long ox = ox1; ox < ox2; ox++)
                                        dst[ox] = nv_row[tx_buf[ox]];
                        }
                }
                return 1;
        }
        // General 8-orientation bit-table blitter (0x36 X-flip / 0x6c Y-flip across Wayland/DRM transforms 0..7) + NV12/10-bit/crop/blend.
        {
                long tx_buf[4096];
                int have_tx = ox2 <= 4096;

                if (have_tx)
                        for (long ox = ox1; ox < ox2; ox++)
                        {
                                long tx = (sx256 + ((ox * 2 + 1) * sw256) / (2 * tw)) >> 8;

                                tx_buf[ox] = tx < 0 ? 0 : tx >= bw_t ? bw_t - 1 : tx;
                        }
                for (long oy = oy1; oy < oy2; oy++)
                {
                        unsigned int *dst = b->to + (unsigned long)(dy0 + oy) * b->to_pitch + (unsigned long)dx0;
                        long ty = (sy256 + ((oy * 2 + 1) * sh256) / (2 * th)) >> 8;

                        ty = ty < 0 ? 0 : ty >= bh_t ? bh_t - 1 : ty;
                        for (long ox = ox1; ox < ox2; ox++)
                        {
                                long tx = have_tx ? tx_buf[ox] : ((sx256 + ((ox * 2 + 1) * sw256) / (2 * tw)) >> 8);
                                long ax, ay, bx, by;
                                unsigned int px;

                                if (!have_tx)
                                        tx = tx < 0 ? 0 : tx >= bw_t ? bw_t - 1 : tx;
                                ax = (tr & 1) ? ty : tx, ay = (tr & 1) ? tx : ty;
                                bx = ((0x36 >> tr) & 1) ? bw - 1 - ax : ax;
                                by = ((0x6c >> tr) & 1) ? bh - 1 - ay : ay;
                                if (b->y_invert)
                                        by = bh - 1 - by;
                                if (b->fourcc == CANVAS_FOURCC_NV12)
                                {
                                        long yv = (long)b->pixels[(unsigned long)by * b->stride + (unsigned long)bx];
                                        long u = 128, v = 128;

                                        if (b->uv_base && b->uv_stride > 0)
                                        {
                                                const unsigned char *uv = b->uv_base + (unsigned long)(by >> 1) * b->uv_stride + (unsigned long)(bx & ~1L);

                                                u = (long)uv[0], v = (long)uv[1];
                                        }
                                        px = canvas_ext_yuv_rgb(yv, u, v);
                                }
                                else
                                {
                                        unsigned int raw;

                                        memory_copy(&raw, b->pixels + (unsigned long)by * b->stride + (unsigned long)bx * 4, sizeof(raw));
                                        px = canvas_ext_pixel_argb(raw, b->fourcc);
                                }
                                dst[ox] = b->blend ? canvas_ext_over(px, dst[ox]) : px;
                        }
                }
        }
        return 1;
}

/*
        The record executor (C2 S6a): scene records of 8 words, run on the processor with lib.c's loops into the target, as the card
        runs them. Kind 0 (fill), 4 (copy) and 11 (over), with the red-blue swap 0x80 on 4 and 11. Any other kind, and any flag but 0x80
        (0x20 tiled, 0x40 DCC: the processor has no detiler), is refused: -1, with the records before it run and the rest not. A
        copy's or an over's picture is at the card address in words 5 and 6, and its pitch in pixels in word 7; resolve gives the
        processor's pointer to a card address, 0 for none. Each record is clipped to the target,
        as the painters are: the same pixels as compositor_fill and compositor_contents on the frame the record stands for.
*/
static int __attribute__((unused)) compositor_records_run(const unsigned int *ops, unsigned int count, const struct compositor_target *t,
                                                          const void *(*resolve)(positive va, positive bytes), const unsigned char *buffer)
{
        for (unsigned int at = 0; at < count; at++)
        {
                const unsigned int *op = ops + 8 * (unsigned long)at;
                unsigned int kind = op[0] & 0x1fu;
                int x0 = (int)op[1], y0 = (int)op[2], x1 = (int)op[3], y1 = (int)op[4], w = x1 - x0, h = y1 - y0;

                if (kind == 0)
                {
                        if (op[0] & ~0x1fu)
                                return -1;
                        if (w > 0 && h > 0)
                                compositor_fill(t, x0, y0, w, h, op[5]);
                        continue;
                }
                if (kind == 1)
                {
                        // Tone over: the colour is premultiplied by its caller (the lowering of a cover-masked fill does so), and is laid over
                        // what the target holds: out = colour + dst * (255 - a) / 255, with the over rounding (compositor_over_pixel).
                        int x2, y2, x3, y3;

                        if (op[0] & ~0x1fu)
                                return -1;
                        if (w > 0 && h > 0 && (op[5] >> 24) && target_clip(t, x0, y0, w, h, &x2, &y2, &x3, &y3))
                        {
                                unsigned int tone = op[5];
                                unsigned long span = (unsigned long)(x3 - x2);

                                if ((tone >> 24) == 255u)
                                {
                                        for (int py = y2; py < y3; py++)
                                                memory_fill_u32(t->pixels + (unsigned long)(py - t->oy) * t->pitch + (unsigned long)(x2 - t->ox), span, tone);
                                }
                                else
                                {
                                        compositor_reading(t);
                                        for (int py = y2; py < y3; py++)
                                                memory_over_tone_u32(t->pixels + (unsigned long)(py - t->oy) * t->pitch + (unsigned long)(x2 - t->ox), span, tone);
                                }
                        }
                        continue;
                }
                if (kind == 5 || kind == 12 || kind == 13)
                {
                        // Mix by a cover table (5), the cover-weighted over (12) and the linear-light mix by a corner table (13). Word 0 holds the
                        // cover table's pitch in bits 8 to 15 and the ink's pitch in bits 16 up (0: the ink is the colour in word 6); word 5 is the
                        // cover byte offset from the card buffer's start, which is buffer here, and the ink, when it is a picture, is at the card
                        // address in words 6 and 7; 0x80 swaps the picture's red and blue. Tiled and DCC (0x20, 0x40) are refused.
                        unsigned int cover_pitch = (op[0] >> 8) & 0xffu, ink_pitch = op[0] >> 16;
                        const unsigned char *cover = buffer ? buffer + op[5] : 0;
                        const unsigned int *picture = 0;
                        unsigned int colour_row[1024], swap_row[1024];
                        int x2, y2, x3, y3;

                        if ((op[0] & 0x60u) || (w > 0 && h > 0 && !cover))
                                return -1;
                        if (ink_pitch && w > 0 && h > 0)
                        {
                                positive va = (positive)op[6] | (positive)op[7] << 32;

                                picture = resolve ? (const unsigned int *)resolve(va, 4 * ((positive)ink_pitch * (positive)(h - 1) + (positive)w)) : 0;
                                if (!picture)
                                        return -1;
                        }
                        if ((op[0] & 0x80u) && !picture)
                                return -1;
                        if (w > 0 && h > 0 && target_clip(t, x0, y0, w, h, &x2, &y2, &x3, &y3))
                        {
                                compositor_reading(t);
                                for (int py = y2; py < y3; py++)
                                        for (int px = x2; px < x3; px += 1024)
                                        {
                                                int n = x3 - px < 1024 ? x3 - px : 1024;
                                                unsigned int *into = t->pixels + (unsigned long)(py - t->oy) * t->pitch + (unsigned long)(px - t->ox);
                                                const unsigned char *mask = cover + (unsigned long)(py - y0) * cover_pitch + (unsigned long)(px - x0);
                                                const unsigned int *ink;

                                                if (picture)
                                                {
                                                        const unsigned int *from = picture + (unsigned long)(py - y0) * ink_pitch + (unsigned long)(px - x0);

                                                        if (op[0] & 0x80u)
                                                                memory_swizzle_rb_u32(swap_row, from, (positive)n, 0), ink = swap_row;
                                                        else
                                                                ink = from;
                                                }
                                                else
                                                {
                                                        memory_fill_u32(colour_row, (positive)n, op[6]);
                                                        ink = colour_row;
                                                }
                                                if (kind == 5)
                                                        memory_mix_u32_row(into, ink, mask, (positive)n);
                                                else if (kind == 13)
                                                        canvas_mix_linear_row(into, ink, mask, (positive)n);
                                                else
                                                        canvas_over_weighted_u32_row(into, ink, mask, (unsigned long)n);
                                        }
                        }
                        continue;
                }
                if ((kind != 4 && kind != 11) || (op[0] & ~0x9fu))
                        return -1;
                if (w > 0 && h > 0)
                {
                        positive va = (positive)op[5] | (positive)op[6] << 32;
                        const unsigned int *picture = resolve ? (const unsigned int *)resolve(va, 4 * ((positive)op[7] * (positive)(h - 1) + (positive)w)) : 0;
                        int x2, y2, x3, y3;

                        if (!picture)
                                return -1;
                        if (!(op[0] & 0x80u))
                        {
                                if (kind == 4)
                                        compositor_blit(t, x0, y0, w, h, picture, op[7]);
                                else
                                        compositor_blit_blend(t, x0, y0, w, h, picture, op[7], 0);
                                continue;
                        }
                        // The swapped copy and over: each run of the picture's red and blue traded, then copied or laid over, as the card loads it.
                        if (!target_clip(t, x0, y0, w, h, &x2, &y2, &x3, &y3))
                                continue;
                        if (kind == 11)
                        {
                                compositor_reading(t);
                                unsigned long row_n = (unsigned long)(x3 - x2);
                                for (int py = y2; py < y3; py++)
                                        canvas_swizzle_over_u32_row(t->pixels + (unsigned long)(py - t->oy) * t->pitch + (unsigned long)(x2 - t->ox),
                                                                    picture + (unsigned long)(py - y0) * op[7] + (unsigned long)(x2 - x0), row_n);
                                continue;
                        }
                        if (t->out)
                        {
                                unsigned long row_n = (unsigned long)(x3 - x2);
                                for (int py = y2; py < y3; py++)
                                        canvas_swizzle_copy_out_u32_row(t->pixels + (unsigned long)(py - t->oy) * t->pitch + (unsigned long)(x2 - t->ox),
                                                                        picture + (unsigned long)(py - y0) * op[7] + (unsigned long)(x2 - x0), row_n);
                                continue;
                        }
                        for (int py = y2; py < y3; py++)
                                for (int px = x2; px < x3; px += 1024)
                                {
                                        int n = x3 - px < 1024 ? x3 - px : 1024;
                                        unsigned int run[1024];
                                        unsigned int *into = t->pixels + (unsigned long)(py - t->oy) * t->pitch + (unsigned long)(px - t->ox);

                                        memory_swizzle_rb_u32(run, picture + (unsigned long)(py - y0) * op[7] + (unsigned long)(px - x0), (positive)n, 0);
                                        if (kind == 11)
                                                memory_over_u32_rect(into, t->pitch, run, (positive)n, (positive)n, 1);
                                        else
                                                (t->out ? memory_copy_rect_out_u32 : memory_copy_rect_u32)(into, t->pitch, run, (positive)n, (positive)n, 1);
                                }
                }
        }
        return (int)count;
}

/* ---- end of the backend ---- */

