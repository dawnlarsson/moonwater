/* The panel: its values and layouts, layout, hit test, damage, painting, menus, force-stop and pins (interface declared in ui.c). */

#define TASKBAR_MOON_IDLE (120ull * 1000000000ull) // a hand last about this long ago: the wallpaper's moon rests
#define TASKBAR_SLIDE_NS UI_WINDOW_NS
#define TASKBAR_ICON_GAP UI_GAP2
#define TASKBAR_TAB_CHUNK 256
#define TASKBAR_LIT_MS 350
#define TASKBAR_LIT_FADE_MS 200
#define TASKBAR_PIN_TITLE 32
#define TASKBAR_PIN_AGAIN (3ull * 1000000000ull)
#define TASKBAR_STARTING_FRAME 33000000ull

/*
        Each layout's values (TASKBAR_SPEC_* in ui.c), in logical pixels at the taskbar's scale where they are lengths. band: one plate
        as long as the screen, the launcher and the tasks with their titles at its start, the tray at its end. centred: the same plate,
        the launcher and the tasks' icons in the middle of the screen. dock: a round plate floating in from the edge, as long as what it
        holds and in the middle of the screen, each task with its title, a dot under each that runs.
*/
static const short taskbar_layouts[TASKBAR_LAYOUTS][TASKBAR_SPECS] = {
    //  size inset icon tile text labels label gap radius round align fill edge mark date desktop ends
    {48, 4, 20, 44, 13, 1, 200, 4, UI_RADIUS, 0, 0, 1, 0, 0, 1, 1, 4},
    {48, 4, 20, 44, 13, 0, 200, 4, UI_RADIUS, 0, 1, 1, 0, 0, 1, 1, 4},
    {34, 5, 22, 36, 14, 1, 200, 4, 32, 48, 2, 0, 8, 1, 0, 0, 10},
};

/*
        Mobile mode's status bar (taskbar_mobile_set): one plate across the whole top of the screen, flush with its edge, with no
        launcher and no tasks (each app is a screen of its own and the home is the way to them); the clock at its start and the tray,
        the cells that come and go and the status cell at its end, each kept out of the span a cutout of the screen takes. It is never
        the person's to arrange: their values are the desktop's panel's.
*/
static const short taskbar_status_specs[TASKBAR_SPECS] = {28, 4, 16, 28, 13, 0, 0, 4, 6, 0, 0, 1, 0, 2, 0, 0, 12};

static struct taskbar_state
{
        int stale;
        unsigned int minute, language, position_default, position;
        int all;
        char battery[BATTERY_NAME];
        int battery_item, battery_percent, battery_charging, edge;
        int launcher, hide_fullscreen, scenes;
        // mobile: the band is mobile mode's status bar (the compositor's mobile.c), at least least device pixels thick (the depth of a
        // cutout at the top of the screen); net: the link the bar shows, TASKBAR_NET_*, and a radio's bars of four.
        int mobile, least, net, net_bars;
        int captive; // the network the machine is on asks for a sign-in (src/sh/host/portal.c's verdict): the link's mark says so
        b64 shift, slide_from, slide_to;
        positive slide_at;
        int volume_item, volume_percent, volume_muted, volume_flash, mic_item, mic_muted, notices_item, keyboard_item, share_item;
        unsigned int notices_severity;
        int scale, padding, glides, layout;
        unsigned int owned;     // the values the person set of their own: a bit each, TASKBAR_SPEC_*
        int own[TASKBAR_SPECS]; // and what they set them to
        char clock_format[SETTING_TRAY_MOST + 1], clock_text[SETTING_TRAY_MOST * 4];
        char date_format[SETTING_TRAY_MOST + 1], date_text[SETTING_TRAY_MOST * 4];
        int clock_chars, date_chars, clock_12h;
        long long moon_at;
        positive moon_seen; // when a hand was last about (a key, the pointer): the wallpaper's moon turns while it is
        int down_tab, down_on;
} taskbar = {.stale = 1, .position_default = TASKBAR_BOTTOM, .position = TASKBAR_BOTTOM, .scale = TASKBAR_SCALE_STANDARD,
             .padding = TASKBAR_PADDING_STANDARD, .glides = 1};

_Static_assert(TASKBAR_TAB_BITS + 2 <= 64, "a redo bit a tab, the cells' and the launcher's, in a word");
_Static_assert(TASKBAR_SPECS <= 32, "the values the person set are a bit each in a word");

static unsigned int taskbar_tint[TASKBAR_TAB_CHUNK];
static const unsigned int taskbar_clear[TASKBAR_TAB_CHUNK];

static void compositor_meet(int *into, const int *other);
static void compositor_union(int *into, const int *other);
static const unsigned int *compositor_grain_row(unsigned int light, int x, int y);
static unsigned int compositor_vivid(unsigned int pixel);
static unsigned int compositor_band_tint(void);
static inline b32 language_rtl(void);
static inline INLINE CONST int taskbar_inset(int scale);
static void taskbar_pins_read(void);
static int taskbar_format_render(const char *format, char *into, int room);

static inline INLINE CONST int taskbar_clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
// A value of the panel's: the person's own when they set one, else their layout's.
static inline INLINE PURE int taskbar_v(int which)
{
        return taskbar.mobile ? taskbar_status_specs[which] : taskbar.owned >> which & 1 ? taskbar.own[which] : taskbar_layouts[taskbar.layout][which];
}
static inline INLINE CONST int taskbar_vertical(unsigned int pos) { return pos == TASKBAR_LEFT || pos == TASKBAR_RIGHT; }
static inline INLINE PURE int taskbar_scaled(int scale) { return scale * taskbar.scale / 100; }
// A length of the panel's in device pixels on a screen of this scale (the taskbar's own scale applied).
static inline INLINE PURE int taskbar_px(int which, int scale) { return taskbar_v(which) * taskbar_scaled(scale) / 100; }
// The band: the plate and the room it floats in from the edge, which windows do not fill; the status bar as deep as a cutout at least.
static inline INLINE PURE int taskbar_thick(int scale)
{
        int thick = taskbar_px(TASKBAR_SPEC_SIZE, scale) + taskbar_px(TASKBAR_SPEC_EDGE, scale);

        return taskbar.mobile && taskbar.least > thick ? taskbar.least : thick;
}
static inline INLINE CONST int taskbar_inset(int scale) { int n = 2 * scale / 100; return n < 1 ? 1 : n; }
static inline INLINE PURE b64 taskbar_tween_goal(const struct ui_tween address_to t) { return t->pending ? t->want : t->to; }
static inline INLINE PURE int taskbar_tween_moving(const struct ui_tween address_to t, positive now) { return t->pending || (t->start && (b64)now - t->start < t->duration); }

static long long taskbar_now_sec(long long fixed)
{
        timespec now = {0, 0};

        if (fixed)
                return fixed;
        clock_gettime(CLOCK_REALTIME, address_of now);
        return now.tv_sec;
}

static int taskbar_broken_time(long long fixed, tm *broken)
{
        time_t seconds = (time_t)taskbar_now_sec(fixed);
        return localtime_r(&seconds, broken) != 0;
}

static inline INLINE PURE int taskbar_fits(const struct ui_node address_to outer, const struct ui_node address_to inner)
{
        return inner && inner->x >= outer->x && inner->y >= outer->y &&
               inner->x + inner->w <= outer->x + outer->w && inner->y + inner->h <= outer->y + outer->h;
}

static unsigned int address_to taskbar_remap(unsigned int address_to old, positive old_bytes, positive bytes)
{
        if (old)
                compositor_call(syscall(munmap), (positive)old, old_bytes, 0, 0, 0, 0);
        long got = ui_map(bytes);
        return got < 0 && got > -4096 ? null : (unsigned int address_to)got;
}

static inline INLINE void taskbar_blit_square(unsigned int *restrict dst, long dst_pitch, const unsigned int *restrict src, long src_pitch, int size)
{
        if (size > 0)
                memory_copy_rect_u32(dst, (positive)dst_pitch, src, (positive)src_pitch, (positive)size, (positive)size);
}

static const char *taskbar_line_value(const char *text, const char *key, char sep)
{
        positive size = string_length((string_address)key);

        for (string_address line = (string_address)text; line && *line;)
        {
                if (!string_compare_max(line, (string_address)key, size) && (!sep || line[size] == sep))
                        return (const char *)(line + size + (sep != 0));
                string_address nl = string_first_of(line, '\n');
                line = nl ? nl + 1 : null;
        }
        return null;
}

static unsigned int taskbar_minute_now(void)
{
        tm broken;

        if (taskbar_broken_time(0, &broken))
                return (unsigned int)((((broken.tm_year & 0x3ff) * 366 + broken.tm_yday) * 1440) + broken.tm_hour * 60 + broken.tm_min);
        return (unsigned int)(taskbar_now_sec(0) / 60);
}

static int taskbar_clock_stale(void)
{
        unsigned int language_now = compositor.table ? compositor.table->language : 0;
        return taskbar_minute_now() != taskbar.minute || language_now != taskbar.language;
}

// How far the band has slid off its edge, shift a share of its thickness: toward the edge, so a share of one is wholly off.
static int taskbar_off(const struct taskbar_view *view, b64 shift)
{
        int off = (int)(((long long)taskbar_thick(view->scale) * (long long)shift) / (long long)UI_ONE);
        return view->position == TASKBAR_BOTTOM || view->position == TASKBAR_RIGHT ? off : -off;
}

static b64 taskbar_shift_at(positive now)
{
        if (!taskbar.slide_at)
                return taskbar.slide_to;
        if (now <= taskbar.slide_at)
                return taskbar.slide_from;
        b64 done = ui_bezier_at(&ui_ease, ui_progress((b64)(now - taskbar.slide_at), ui_paced(TASKBAR_SLIDE_NS)));
        return (b64)((long long)taskbar.slide_from + ((long long)taskbar.slide_to - (long long)taskbar.slide_from) * (long long)done / (long long)UI_ONE);
}

static int taskbar_slide_now(int fullscreen, positive now, int animate, b64 *before)
{
        b64 target = !taskbar.mobile && taskbar.hide_fullscreen && fullscreen ? UI_ONE : 0, was = taskbar.shift;

        *before = was;
        taskbar.glides = animate != 0;
        if (target != taskbar.slide_to)
        {
                taskbar.slide_from = was, taskbar.slide_to = target;
                taskbar.slide_at = animate ? now : 0;
        }
        taskbar.shift = taskbar_shift_at(now);
        return taskbar.shift != was;
}

static int taskbar_sliding(positive now) { return taskbar.slide_at && now > taskbar.slide_at && now - taskbar.slide_at < (positive)ui_paced(TASKBAR_SLIDE_NS); }
static b64 taskbar_shift(void) { return taskbar.shift; }

static int taskbar_icon_side(int high, int scale)
{
        int side = taskbar_v(TASKBAR_SPEC_ICON) * scale / 100;
        return taskbar_clamp(side > high ? high : side, 1, UI_ICON_MOST);
}

#ifdef COMPOSITOR_ROWS
#define taskbar_tray_items_count() compositor_tray_count()
#define taskbar_tray_items_gen() compositor_tray_gen()
#define taskbar_tray_items_icon(i, want, side) compositor_tray_icon((i), (want), (side))
#define taskbar_tray_items_flags(i) compositor_tray_flags(i)
#define taskbar_tray_hidden() compositor_tray_hidden_count()
#define taskbar_tray_hidden_flags() compositor_tray_hidden_flags()
#define taskbar_spaces_count() compositor_spaces_count_on(compositor.band_at)
#define taskbar_spaces_active() compositor_spaces_active_index(compositor.band_at)
#define taskbar_spaces_kind(i) compositor_spaces_kind_at(compositor.band_at, (i))
#define taskbar_spaces_gen() compositor_spaces_gen()
#else
#define taskbar_tray_items_count() 0
#define taskbar_tray_items_gen() 0
#define taskbar_tray_items_icon(i, want, side) ((void)(i), (void)(want), *(side) = 0, (const unsigned int *)0)
#define taskbar_tray_items_flags(i) ((void)(i), 0u)
#define taskbar_tray_hidden() 0
#define taskbar_tray_hidden_flags() 0u
#define taskbar_spaces_count() 0
#define taskbar_spaces_active() 0
#define taskbar_spaces_kind(i) 0
#define taskbar_spaces_gen() 0u
#endif

/*
        The plate's lengths on a screen, in device pixels: m the axis the band runs along; high a button's thickness (the plate's less
        its inset at both sides); side a task's icon; tile a button that shows its icon alone; glyph a cell's mark and cell the cell; line
        the height a line of the titles' letters takes; label the longest a task with its title is; size the plate's thickness.
*/
struct taskbar_metrics { int m, scale, pad, high, side, icon_gap, gap, tile, glyph, cell, line, label, labels, size; };

static void taskbar_metrics_make(const struct taskbar_view *view, struct taskbar_metrics *M)
{
        int scale = taskbar_scaled(view->scale);

        M->m = taskbar_vertical(view->position), M->scale = scale, M->pad = taskbar.padding * scale / 100;
        M->size = taskbar_clamp(taskbar_px(TASKBAR_SPEC_SIZE, view->scale), 1, UI_TREE_FAR);
        M->high = taskbar_clamp(M->size - 2 * taskbar_px(TASKBAR_SPEC_INSET, view->scale), 1, M->size);
        // The status bar's plate is as deep as the bar, its cells the spec's height in the middle of it.
        M->size = taskbar.mobile ? taskbar_clamp(taskbar_thick(view->scale), M->size, UI_TREE_FAR) : M->size;
        M->side = taskbar_icon_side(M->high, scale);
        M->icon_gap = TASKBAR_ICON_GAP * scale / 100, M->gap = taskbar_px(TASKBAR_SPEC_GAP, view->scale);
        M->tile = taskbar_clamp(taskbar_px(TASKBAR_SPEC_TILE, view->scale), M->side, UI_TREE_FAR);
        M->glyph = taskbar_clamp(M->side * 4 / 5, 1, M->high), M->cell = M->glyph + M->pad;
        M->line = taskbar_clamp((taskbar_px(TASKBAR_SPEC_TEXT, view->scale) * 20 + 10) / 11, 1, M->high);
        M->label = taskbar_px(TASKBAR_SPEC_LABEL, view->scale), M->labels = taskbar_v(TASKBAR_SPEC_LABELS);
        /*
                The status bar's cells are as deep as the bar, and its marks and words are shares of that depth: the bar is its density's
                depth or a cutout's, whichever is deeper, so the clock, the link, the battery, the bell and the tray's icons grow
                together with the screen's density and a deep notch, and stay in the bar.
        */
        if (taskbar.mobile)
        {
                M->high = M->size;
                M->glyph = taskbar_clamp(M->size * 5 / 8, 1, M->high), M->cell = M->glyph + M->pad;
                M->line = taskbar_clamp(M->size * 7 / 8, 1, M->high);
        }
}

// How wide a run of text is in a line height tall (ui_cell_line's letters): measured in the face, or near it with none.
static int taskbar_text_px(const struct taskbar_view *view, const char *text, int line)
{
        positive length = text ? string_length((string_address)text) : 0;

        if (!length)
                return 0;
        if (!view->engine || !view->face)
                return (int)length * line * 308 / 1000;
        const font_face *faces[1] = {view->face};
        return (int)((font_extent(view->engine, faces, 1, (const p8 address_to)text, length, (p32)(line * 11 / 20) << 6, 0) + 65535) >> 16);
}

static struct ui_node address_to taskbar_open(struct ui_tree address_to t, int which, int m, int gap, int length, int high)
{
        struct ui_node address_to n = ui_tree_open(t);

        n->id = which + 1, n->dir = m, n->margin[2 * m] = gap;
        n->size[m] = (struct ui_size){UI_FIXED, length, 0, UI_TREE_MOST, 0};
        n->size[!m] = (struct ui_size){UI_FIXED, high, 0, UI_TREE_MOST, 0};
        return n;
}

// A button of its own: a mark (mark above 0) of that side in its middle, or its text in the middle along it (below 0), or nothing.
static fn taskbar_leaf(struct ui_tree address_to t, int which, int m, int gap, int length, int high, int mark)
{
        struct ui_node address_to n = taskbar_open(t, which, m, gap, length, high);

        if (mark > 0)
        {
                n->justify = n->align = UI_CENTER;
                struct ui_node address_to c = ui_tree_open(t);
                c->size[0] = c->size[1] = (struct ui_size){UI_FIXED, mark, 0, UI_TREE_MOST, 0};
                ui_tree_close(t);
        }
        else if (mark < 0)
                n->justify = UI_CENTER;
        ui_tree_close(t);
}

static void taskbar_put(struct ui_tree address_to t, int which, const struct taskbar_metrics *M, int length, int across, int mark, int *sum)
{
        *sum += length;
        if (t)
                taskbar_leaf(t, which, M->m, 0, length, across, mark);
}

static inline const char *taskbar_time_text(void) { return taskbar.clock_chars > 0 ? taskbar.clock_text : null; }
static inline b32 taskbar_dated(const struct taskbar_metrics *M) { return taskbar_v(TASKBAR_SPEC_DATE) && !M->m && taskbar.date_chars > 0; }
// A line of the clock: the time alone fills a line, the time and the date share the button's thickness.
static inline int taskbar_clock_line(const struct taskbar_metrics *M) { return taskbar_dated(M) && M->line > M->high / 2 ? M->high / 2 : M->line; }

/*
        The end of the plate, in its order: the hidden icons' arrow (while any is hidden), the Scenes' cells, the tray's icons, the cells
        that come and go (share, keyboard, microphone), the bell (the quick settings with the notices and the volume in them; a dot on it
        while the board holds a notice), the clock (its time, the date under it) and the strip that shows the desktop. Its length; laid into t as well when t is given.
*/
// The clock's button: its time, and the date under it while the date is shown. Its length; laid into t as well when t is given.
static int taskbar_clock_put(struct ui_tree address_to t, const struct taskbar_view *view, const struct taskbar_metrics *M)
{
        int m = M->m, line = taskbar_clock_line(M);
        int tw = taskbar_text_px(view, taskbar_time_text(), line), dw = taskbar_dated(M) ? taskbar_text_px(view, taskbar.date_text, line) : 0;
        int wide = tw > dw ? tw : dw, clock = wide + 2 * M->pad;

        if (tw <= 0)
                return 0;
        if (t)
        {
                struct ui_node address_to n = taskbar_open(t, TASKBAR_CLOCK, m, 0, clock, M->high);
                n->dir = !m, n->justify = n->align = UI_CENTER;
                for (int k = 0; k < 1 + (dw > 0); k++)
                {
                        struct ui_node address_to c = ui_tree_open(t);
                        c->size[m] = (struct ui_size){UI_FIXED, wide, 0, UI_TREE_MOST, 0};
                        c->size[!m] = (struct ui_size){UI_FIXED, line, 0, UI_TREE_MOST, 0};
                        ui_tree_close(t);
                }
                ui_tree_close(t);
        }
        return clock;
}

// The status bar's status cell: a mark for the link while there is one, the battery's while there is one, and the bell.
static int taskbar_status_marks(void) { return (taskbar.mobile && taskbar.net) + (taskbar.mobile && taskbar.battery_item) + 1; }

/*
        The end's tray holds at most tray_most of the tray's icons (below 0: all of them); the status bar's end has no clock, which is at
        its start (taskbar_status_lay).
*/
static int taskbar_end_lay(struct ui_tree address_to t, const struct taskbar_view *view, const struct taskbar_metrics *M, int tray_most)
{
        int sum = 0, dot = (UI_DOT * M->scale + 50) / 100;
        int spaces = taskbar.scenes && taskbar_spaces_count() > 0 ? taskbar_spaces_count() : 0, add = spaces > 0;
        int tray = taskbar_clamp(taskbar_tray_items_count(), 0, TASKBAR_TRAY_ITEM_MAX);

        tray = tray_most >= 0 && tray > tray_most ? tray_most : tray;
        if (taskbar_tray_hidden() > 0)
                taskbar_put(t, TASKBAR_OVERFLOW, M, M->cell, M->high, M->glyph, &sum);
        for (int i = 0; i < spaces; i++)
                taskbar_put(t, TASKBAR_SPACE_BASE - i, M, M->cell, M->high, 0, &sum);
        if (add)
                taskbar_put(t, TASKBAR_SPACE_ADD, M, M->cell, M->high, 0, &sum);
        for (int i = 0; i < tray; i++)
                taskbar_put(t, TASKBAR_TRAY_ITEM_BASE - i, M, M->cell, M->high, M->glyph, &sum);
        if (taskbar.share_item)
                taskbar_put(t, TASKBAR_SHARE, M, M->cell, M->high, dot, &sum);
        if (taskbar.keyboard_item)
                taskbar_put(t, TASKBAR_KEYBOARD, M, M->cell, M->high, M->glyph, &sum);
        if (taskbar.mic_item)
                taskbar_put(t, TASKBAR_MIC, M, M->cell, M->high, M->glyph, &sum);
        if (taskbar.mobile) // the marks drawn side by side across the cell (taskbar_status_cell)
                taskbar_put(t, TASKBAR_STATUS, M, taskbar_status_marks() * M->cell, M->high, 0, &sum);
        else
                taskbar_put(t, TASKBAR_STATUS, M, M->cell, M->high, M->glyph, &sum);
        if (!taskbar.mobile)
                sum += taskbar_clock_put(t, view, M);
        if (taskbar_v(TASKBAR_SPEC_DESKTOP))
                taskbar_put(t, TASKBAR_DESKTOP, M, M->pad > 1 ? M->pad : 1, M->size, 0, &sum);
        return sum;
}

static inline b32 taskbar_ghost(const struct taskbar_view *view, int at);

/*
        The gap before the k-th listed task: the pinned programs that do not run sit close, a group of their own, and the programs that
        run stand apart from them by a wider gap, so what is open reads at a glance from what is only pinned.
*/
static int taskbar_pair_gap(const struct taskbar_view *view, const int *list, int k, const struct taskbar_metrics *M)
{
        b32 was = taskbar_ghost(view, list[k - 1]), is = taskbar_ghost(view, list[k]);

        if (was && is)
                return M->gap / 3;
        return was != is ? M->gap + M->tile / 2 : M->gap;
}

struct taskbar_strip_state { int from, ends[2], shown, listed, unfollow, lit_id; };
static struct taskbar_strip_state *taskbar_strip_cur(void);
static struct taskbar_strip_state *taskbar_strip_hit(void);
static int taskbar_strip_from[2], taskbar_strip_shown[2], taskbar_strip_listed[2];
static int taskbar_strip_follow = 1, taskbar_strip_lit[2] = {-1, -1};
static inline void taskbar_strip_sync(const struct taskbar_strip_state *s)
{
        taskbar_strip_from[0] = s->from, taskbar_strip_shown[0] = s->shown, taskbar_strip_listed[0] = s->listed;
        taskbar_strip_shown[1] = taskbar_strip_listed[1] = 0;
        taskbar_strip_follow = !s->unfollow, taskbar_strip_lit[0] = s->lit_id - 1;
}
static int taskbar_pin_rank(const struct taskbar_view *view, int at);
static struct ui_grown taskbar_lay_room;

/*
        The tasks laid into the plate: each its icon, and its title after it when it has one shown; the strip's arrows either side. The task
        at split (listed when there is none) has apart before it in place of the gap: the open programs in the middle, past the pinned ones.
*/
static fn taskbar_tasks_lay(struct ui_tree address_to t, const struct taskbar_view *view, const int *list, int listed, const int *widths, const int *titled,
                            const struct taskbar_metrics *M, int margin, int split, int apart)
{
        const struct taskbar_strip_state *strip = taskbar_strip_cur();
        if (strip->ends[0])
                taskbar_leaf(t, TASKBAR_STRIP_BACK, M->m, margin, M->tile, M->high, -1), margin = M->gap;
        for (int k = 0; k < listed; k++)
        {
                int at = list[k];
                struct ui_node address_to n = taskbar_open(t, at, M->m, k == split ? apart : k ? taskbar_pair_gap(view, list, k, M) : margin, widths[at], M->high), address_to p;

                n->align = UI_CENTER;
                if (titled[at])
                        n->pad[2 * M->m] = M->pad;
                else
                        n->justify = UI_CENTER;
                p = ui_tree_open(t);
                p->size[0] = p->size[1] = (struct ui_size){UI_FIXED, M->side, 0, UI_TREE_MOST, 0};
                ui_tree_close(t);
                if (titled[at])
                {
                        p = ui_tree_open(t);
                        p->margin[2 * M->m] = M->icon_gap, p->margin[2 * M->m + 1] = M->pad;
                        p->size[M->m] = (struct ui_size){UI_GROW, 1, 0, UI_TREE_MOST, 0};
                        p->size[!M->m] = (struct ui_size){UI_FIXED, M->line, 0, UI_TREE_MOST, 0};
                        ui_tree_close(t);
                }
                ui_tree_close(t);
        }
        if (strip->ends[1])
                taskbar_leaf(t, TASKBAR_STRIP_ON, M->m, listed ? M->gap : margin, M->tile, M->high, -1);
}

/*
        The tasks that are shown when there is room for no more than some: as many as fit with an arrow either side to page through them,
        each a tile and a gap, the strip following the task with the keys until an arrow is pressed.
*/
static int taskbar_strip(const struct taskbar_view *view, int *list, int listed, int room, int each)
{
        struct taskbar_strip_state *s = taskbar_strip_cur();
        int shown, from, lit = -1;

        s->ends[0] = s->ends[1] = 0;
        s->listed = listed;
        if (listed <= 0 || each <= 0 || (long)listed * each <= room)
        {
                s->from = 0, s->unfollow = 0, s->shown = listed;
                taskbar_strip_sync(s);
                return listed;
        }
        shown = taskbar_clamp((room - 2 * each) / each, 1, listed);
        for (int k = 0; k < listed && view->marks; k++)
                if (view->marks[list[k]] & COMPOSITOR_TAB_LIT)
                        lit = k;
        if (lit >= 0)
        {
                int id = (view->rows ? (int)view->rows[list[lit]] : list[lit]) + 1;
                if (id != s->lit_id)
                        s->lit_id = id, s->unfollow = 0;
        }
        from = s->from;
        if (lit >= 0 && !s->unfollow)
                from = lit < from ? lit : lit >= from + shown ? lit - shown + 1 : from;
        from = taskbar_clamp(from, 0, listed - shown);
        s->from = from;
        s->ends[0] = from > 0, s->ends[1] = from + shown < listed;
        for (int k = 0; k < shown; k++)
                list[k] = list[from + k];
        s->shown = shown;
        taskbar_strip_sync(s);
        return shown;
}

static b32 taskbar_strip_step(int by)
{
        struct taskbar_strip_state *s = taskbar_strip_hit();
        int to = taskbar_clamp(s->from + by, 0, s->listed - s->shown);
        b32 moved = to != s->from;

        s->from = to, s->unfollow = 1;
        taskbar_strip_sync(s);
        return moved;
}

static b32 taskbar_strip_page(int dir)
{
        const struct taskbar_strip_state *s = taskbar_strip_hit();
        return taskbar_strip_step(dir * (s->shown > 1 ? s->shown : 1));
}

static inline b32 taskbar_ghost(const struct taskbar_view *view, int at) { return view->rows && view->rows[at] == TASKBAR_GHOST; }

/*
        How long each task is, in room: a task that runs is its icon and its title, as long as the title wants and no longer than a label
        may be, while titles are shown; one only pinned, or any while they are not, a tile. When they do not fit, the titles share what is
        left, and go when a share is less than two tiles; and when tiles do not fit either, the strip pages through them. Answers the
        tasks' length, their gaps and the strip's arrows with them.
*/
static int taskbar_tasks_fit(const struct taskbar_view *view, int *list, int *listed_at, int room, const struct taskbar_metrics *M,
                             int *widths, int *titled)
{
        int listed = *listed_at, sum = 0, labelled = 0, longest = M->label > M->tile ? M->label : M->tile;

        for (int k = 0; k < listed; k++)
        {
                int at = list[k];
                const char *title = view->titles ? view->titles[at] : null;
                titled[at] = M->labels && !taskbar_ghost(view, at) && title && title[0] && (!view->lengths || view->lengths[at] > 0);
                widths[at] = titled[at] ? taskbar_clamp(2 * M->pad + M->side + M->icon_gap + taskbar_text_px(view, title, M->line), M->tile, longest)
                                        : M->tile;
                sum += widths[at] + (k ? taskbar_pair_gap(view, list, k, M) : 0), labelled += titled[at];
        }
        if (sum > room && labelled)
        {
                int gaps = 0;
                for (int k = 1; k < listed; k++)
                        gaps += taskbar_pair_gap(view, list, k, M);
                int share = (room - (listed - labelled) * M->tile - gaps) / labelled;
                sum = 0;
                for (int k = 0; k < listed; k++)
                {
                        int at = list[k];
                        if (titled[at] && share < 2 * M->tile)
                                titled[at] = 0, widths[at] = M->tile;
                        else if (titled[at] && widths[at] > share)
                                widths[at] = share;
                        sum += widths[at] + (k ? taskbar_pair_gap(view, list, k, M) : 0);
                }
        }
        const struct taskbar_strip_state *strip = taskbar_strip_cur();
        if (sum > room)
        {
                int extra = 0;
                for (int k = 1; k < listed; k++)
                        if (taskbar_ghost(view, list[k - 1]) != taskbar_ghost(view, list[k]))
                                extra += M->tile / 2;
                listed = taskbar_strip(view, list, listed, room > extra ? room - extra : 0, M->tile + M->gap), sum = 0;
                for (int k = 0; k < listed; k++)
                        sum += widths[list[k]] + (k ? taskbar_pair_gap(view, list, k, M) : 0);
                sum += (strip->ends[0] + strip->ends[1]) * (M->tile + M->gap);
        }
        else
                taskbar_strip(view, list, listed, UI_TREE_FAR, 1);
        *listed_at = listed;
        return listed || strip->ends[0] || strip->ends[1] ? sum : 0;
}

/*
        How far in from the screen's side a round corner of this radius cuts a line this far down from the screen's edge: the room the
        status bar's cells keep from its ends, so none is cut by the corner (device pixels, rounded up).
*/
static int taskbar_corner_in(int radius, int down)
{
        f64 rise;

        if (radius <= 0 || down >= radius)
                return 0;
        down = down < 0 ? 0 : down;
        rise = (f64)(radius - down);
        return radius - (int)square_root((f64)radius * radius - rise * rise);
}

/*
        Mobile mode's status bar (taskbar_status_specs): the plate across the whole top of the output, as deep as the bar, and on it the
        clock at the start and the end's cells at the end, each kept out of the cutout's span (view->cut, with a gap's room each side of
        it) and in from the round corners where a cell's top meets them. The end gives up its tray's icons from the last while it does
        not fit its side; a clock that does not fit its side is not shown.
*/
static fn taskbar_status_lay(struct ui_tree address_to t, const struct taskbar_view *view, struct taskbar_metrics *M)
{
        int m = M->m, c = !m, length = m ? view->height : view->width, thick = taskbar_thick(view->scale);
        int ends = taskbar_px(TASKBAR_SPEC_ENDS, view->scale), in = taskbar_corner_in(view->corner, (thick - M->glyph) / 2);
        int notched = view->cut[1] > view->cut[0], tray = taskbar_clamp(taskbar_tray_items_count(), 0, TASKBAR_TRAY_ITEM_MAX);
        int clock, tail, left, right, both;

        ends = ends > in ? ends : in;
        // Each side's room: from its end to the cutout less a gap, or with none the whole bar between the ends, which the two share.
        left = (notched ? view->cut[0] - M->gap : length - ends) - ends;
        right = length - ends - (notched ? view->cut[1] + M->gap : ends);
        both = length - 2 * ends;
        clock = taskbar_clock_put(null, view, M);
        while ((tail = taskbar_end_lay(null, view, M, tray)) > right && tray > 0)
                tray--;
        if (!notched)
                while (clock + M->gap + tail > both && tray > 0)
                        tail = taskbar_end_lay(null, view, M, --tray);
        clock = clock > left || (!notched && clock + M->gap + tail > both) ? 0 : clock;
        tail = tail > right ? 0 : tail;

        ui_tree_begin(t);
        struct ui_node address_to n = ui_tree_open(t);
        n->dir = c, n->justify = UI_START, n->size[0].kind = n->size[1].kind = UI_GROW;
        n->x = view->x, n->y = view->y;
        n = ui_tree_open(t);
        n->dir = m, n->justify = UI_START, n->align = UI_START;
        n->size[c] = (struct ui_size){UI_FIXED, thick, 0, UI_TREE_MOST, 0};
        n->size[m] = (struct ui_size){UI_GROW, 1, 0, UI_TREE_MOST, 0};
        n = taskbar_open(t, TASKBAR_TABS, m, 0, length, thick);
        n->align = UI_CENTER;
        n = ui_tree_open(t);
        n->size[m] = (struct ui_size){UI_FIXED, ends, 0, UI_TREE_MOST, 0};
        n->size[c] = (struct ui_size){UI_FIXED, 1, 0, UI_TREE_MOST, 0};
        ui_tree_close(t);
        if (clock)
                taskbar_clock_put(t, view, M);
        n = ui_tree_open(t);
        n->size[m] = (struct ui_size){UI_GROW, 1, 0, UI_TREE_MOST, 0};
        n->size[c] = (struct ui_size){UI_FIXED, 1, 0, UI_TREE_MOST, 0};
        ui_tree_close(t);
        if (tail)
                taskbar_end_lay(t, view, M, tray);
        n = ui_tree_open(t);
        n->size[m] = (struct ui_size){UI_FIXED, ends, 0, UI_TREE_MOST, 0};
        n->size[c] = (struct ui_size){UI_FIXED, 1, 0, UI_TREE_MOST, 0};
        ui_tree_close(t);
        ui_tree_close(t);
        ui_tree_close(t);
        ui_tree_close(t);
        ui_tree_run(t, view->width, view->height);
        if (!m && language_rtl())
                ui_tree_mirror(t);
        for (int at = 2; at < t->count; at++)
                if (!(t->node[at].w > 0 && t->node[at].h > 0 && taskbar_fits(&t->node[1], &t->node[at])))
                        t->node[at].id = 0, t->node[at].w = t->node[at].h = 0;
}

/*
        The band: along the edge it is on, the plate in it (floating in from the edge by the edge value), and on the plate the launcher, the
        tasks, room, and the end, with the ends' room before the launcher and after the end. The pinned programs that do not run come
        first, beside the launcher, in the order they were pinned, and the programs that run after them. A plate that fills is as long as
        the screen less its edge at both ends, its tasks after the launcher at its start, or, aligned to the middle, with the launcher in
        the middle of the screen as far as the end leaves room, or, split, the pinned ones at its start and the running ones in the middle
        of the screen; one that does not fill is as long as what it holds, in the middle of the screen.
*/
static fn taskbar_lay(struct ui_tree address_to t, const struct taskbar_view *view)
{
        struct taskbar_metrics M;

        ui_tree_ready(t);
        taskbar_metrics_make(view, &M);
        if (taskbar.mobile)
        {
                taskbar_status_lay(t, view, &M);
                return;
        }
        int m = M.m, c = !m, far = view->position == TASKBAR_BOTTOM || view->position == TASKBAR_RIGHT;
        int length = m ? view->height : view->width, edge = taskbar_px(TASKBAR_SPEC_EDGE, view->scale), fill = taskbar_v(TASKBAR_SPEC_FILL);
        int ends = taskbar_px(TASKBAR_SPEC_ENDS, view->scale), launcher = taskbar.launcher ? M.tile : 0, count = (int)view->count, most = length - 2 * edge;
        int tail = taskbar_end_lay(null, view, &M, -1), lead = ends;

        count = count > 0 && ui_grown_room(&taskbar_lay_room, 4 * sizeof(int), UI_TREE_GROWN, count) ? count : 0;
        int *widths = (int *)taskbar_lay_room.at, *titled = widths + count, *list = titled + count, *rank = list + count, listed = count, pinned = 0;
        for (int i = 0; i < count; i++)
                rank[i] = taskbar_pin_rank(view, i), pinned += rank[i] >= 0;
        for (int i = 0, p = 0, o = pinned; i < count; i++)
                if (rank[i] < 0)
                        list[o++] = i;
                else
                {
                        int k = p++;
                        for (; k > 0 && rank[list[k - 1]] > rank[i]; k--)
                                list[k] = list[k - 1];
                        list[k] = i;
                }
        if (2 * ends + launcher + tail > most)
                tail = 0;
        if (2 * ends + launcher > most)
                launcher = 0;
        int room = most - 2 * ends - launcher - (launcher ? M.gap : 0) - (tail ? tail + M.gap : 0);
        int tabs = taskbar_tasks_fit(view, list, &listed, room > 0 ? room : 0, &M, widths, titled);
        int group = launcher + (launcher && tabs ? M.gap : 0) + tabs;
        int plate = fill ? most : 2 * ends + group + (tail ? (group ? M.gap : 0) + tail : 0), align = taskbar_v(TASKBAR_SPEC_ALIGN);
        int split = listed, apart = M.gap;
        if (fill && align == 1)
                lead = taskbar_clamp((length - group) / 2 - edge, ends, plate - ends - group - (tail ? tail + M.gap : 0));
        lead = lead < ends ? ends : lead;
        if (fill && align == 2 && tabs)
        {
                // Where the running programs start: in the middle of the screen, past the pinned ones and before the end.
                int before = launcher ? M.gap : lead, past = launcher ? lead + launcher : 0, any = 0, rest = 0, low, high;
                for (split = 0; split < listed && rank[list[split]] >= 0; split++)
                        ;
                const struct taskbar_strip_state *strip = taskbar_strip_cur();
                if (strip->ends[0])
                        past += before + M.tile, any = 1;
                for (int k = 0; k < split; k++)
                        past += (any ? (k ? taskbar_pair_gap(view, list, k, &M) : M.gap) : before) + widths[list[k]], any = 1;
                for (int k = split; k < listed; k++)
                        rest += (k > split ? taskbar_pair_gap(view, list, k, &M) : 0) + widths[list[k]];
                rest += strip->ends[1] ? M.gap + M.tile : 0;
                low = past + (any ? (split ? M.gap + M.tile / 2 : M.gap) : before), high = plate - ends - (tail ? tail + M.gap : 0) - rest;
                apart = taskbar_clamp((length - rest) / 2 - edge, low, high > low ? high : low) - past;
        }

        ui_tree_begin(t);
        struct ui_node address_to n = ui_tree_open(t);
        n->dir = c, n->justify = far ? UI_END : UI_START, n->size[0].kind = n->size[1].kind = UI_GROW;
        n->x = view->x, n->y = view->y, *ui_tree_at(n, c) += taskbar_off(view, taskbar.shift);
        n = ui_tree_open(t);
        n->dir = m, n->justify = fill ? UI_START : UI_CENTER, n->align = far ? UI_END : UI_START;
        n->size[c] = (struct ui_size){UI_FIXED, taskbar_thick(view->scale), 0, UI_TREE_MOST, 0};
        n->size[m] = (struct ui_size){UI_GROW, 1, 0, UI_TREE_MOST, 0};
        n = taskbar_open(t, TASKBAR_TABS, m, fill ? edge : 0, plate > 0 ? plate : 0, M.size);
        n->align = UI_CENTER, n->margin[2 * c + (far ? 1 : 0)] = edge;
        if (launcher)
                taskbar_leaf(t, TASKBAR_LAUNCHER, m, lead, launcher, M.high, taskbar_clamp(M.side, 1, launcher));
        if (tabs)
                taskbar_tasks_lay(t, view, list, listed, widths, titled, &M, launcher ? M.gap : lead, split, apart);
        n = ui_tree_open(t);
        n->size[m] = (struct ui_size){UI_GROW, 1, 0, UI_TREE_MOST, 0};
        n->size[c] = (struct ui_size){UI_FIXED, 1, 0, UI_TREE_MOST, 0};
        ui_tree_close(t);
        if (tail)
                taskbar_end_lay(t, view, &M, -1);
        n = ui_tree_open(t);
        n->size[m] = (struct ui_size){UI_FIXED, tail && taskbar_v(TASKBAR_SPEC_DESKTOP) ? 0 : ends, 0, UI_TREE_MOST, 0};
        n->size[c] = (struct ui_size){UI_FIXED, 1, 0, UI_TREE_MOST, 0};
        ui_tree_close(t);
        ui_tree_close(t);
        ui_tree_close(t);
        ui_tree_close(t);
        ui_tree_run(t, view->width, view->height);
        if (!m && language_rtl())
                ui_tree_mirror(t);
        for (int at = 2; at < t->count; at++)
                if (!(t->node[at].w > 0 && t->node[at].h > 0 && taskbar_fits(&t->node[1], &t->node[at])))
                        t->node[at].id = 0, t->node[at].w = t->node[at].h = 0;
}

struct taskbar_key
{
        b64 shift;
        int width, height, scale, x, y, position, count, titled, padding, launcher, rtl, cells, layout, taskbar_scale;
        unsigned int owned, own, lengths, marks, clock;
        int strip, follow, tray_gen, hidden;
        unsigned int spaces_gen, apps_gen, pictures; // the registry read and the apps' pictures made
};
_Static_assert(sizeof(struct taskbar_key) == 8 + 26 * 4, "a key is compared as bytes, so it has no padding");

struct taskbar_lit { struct ui_tween at, length, shown; int row; };

static struct taskbar_band
{
        struct taskbar_key key;
        struct ui_tree tree;
        struct taskbar_lit lit;
        struct taskbar_strip_state strip;
} taskbar_bands[WINDOWS_OUTPUTS];

static inline struct taskbar_band address_to taskbar_band_cur(void)
{
        return &taskbar_bands[(unsigned int)compositor.band_at < WINDOWS_OUTPUTS ? compositor.band_at : 0];
}
static struct taskbar_strip_state *taskbar_strip_cur(void) { return &taskbar_band_cur()->strip; }
static struct taskbar_strip_state *taskbar_strip_hit(void)
{
        return &taskbar_bands[(unsigned int)compositor.band_hit < WINDOWS_OUTPUTS ? compositor.band_hit : 0].strip;
}

static struct ui_tree address_to taskbar_tree(const struct taskbar_view *view)
{
        struct taskbar_band address_to band = taskbar_band_cur();
        struct taskbar_key key = {taskbar.shift, view->width, view->height, view->scale, view->x, view->y, (int)view->position, (int)view->count,
                                  view->lengths != null, taskbar.padding, taskbar.launcher != 0, language_rtl(),
                                  (taskbar.share_item != 0) | (taskbar.keyboard_item != 0) << 1 | (taskbar.notices_item != 0) << 2 |
                                      (taskbar.mic_item != 0) << 3 | (taskbar.volume_item != 0) << 4 | (taskbar.battery_item != 0) << 5 |
                                      (taskbar.net != 0) << 6 | (taskbar.scenes != 0) << 7,
                                  taskbar.layout | taskbar.mobile << 8, taskbar.scale, taskbar.owned,
                                  hash_fnv1a(hash_fnv1a(hash_fnv1a(2166136261u, taskbar.own, sizeof(taskbar.own)), view->cut, sizeof(view->cut)),
                                             &view->corner, sizeof(view->corner)) ^ (unsigned int)taskbar.least,
                                  2166136261u, 2166136261u, 0, band->strip.from, !band->strip.unfollow, taskbar_tray_items_gen(),
                                  taskbar_tray_hidden(), taskbar_spaces_gen(), ui_apps.generation, ui_apps_pictures_made};

        key.clock = hash_fnv1a(hash_fnv1a(2166136261u, taskbar.clock_text, string_length((string_address)taskbar.clock_text)), taskbar.date_text,
                                 string_length((string_address)taskbar.date_text));
        for (unsigned int at = 0; at < view->count; at++)
        {
                unsigned int row = view->rows ? view->rows[at] : at;
                const char *title = view->titles ? view->titles[at] : null;
                key.lengths = (key.lengths ^ (view->lengths ? view->lengths[at] : 0)) * 16777619u;
                if (title)
                        key.lengths = hash_fnv1a(key.lengths, title, string_length((string_address)title) + 1);
                key.lengths = (key.lengths ^ (row == TASKBAR_GHOST)) * 16777619u;
                key.lengths = (key.lengths ^ (unsigned int)(taskbar_pin_rank(view, (int)at) + 1)) * 16777619u;
                key.marks = (key.marks ^ (view->marks ? view->marks[at] : 0)) * 16777619u;
        }
        if (!band->tree.count || memory_compare(&band->key, &key, sizeof(key)))
        {
                taskbar_lay(&band->tree, view);
                key.strip = band->strip.from, key.follow = !band->strip.unfollow;
                band->key = key;
        }
        taskbar_strip_sync(&band->strip);
        return &band->tree;
}

static struct ui_node address_to taskbar_node(const struct taskbar_view *view, int which) { return ui_tree_find(taskbar_tree(view), which + 1); }
static inline fn taskbar_rect(const struct ui_node address_to n, int *x, int *y, int *w, int *h) { *x = n->x, *y = n->y, *w = n->w, *h = n->h; }
static void taskbar_band(const struct taskbar_view *view, int *x, int *y, int *w, int *h) { taskbar_rect(&taskbar_tree(view)->node[1], x, y, w, h); }

static void taskbar_slide_rect(const struct taskbar_view *view, b64 before, int *x, int *y, int *w, int *h)
{
        int r[4], c = !taskbar_vertical(view->position), came = taskbar_off(view, before) - taskbar_off(view, taskbar.shift);

        taskbar_band(view, &r[0], &r[1], &r[2], &r[3]);
        r[c] += came < 0 ? came : 0, r[2 + c] += came < 0 ? -came : came;
        *x = r[0], *y = r[1], *w = r[2], *h = r[3];
}

static int taskbar_slot(const struct taskbar_view *view, int which, int *x, int *y, int *w, int *h)
{
        const struct ui_node address_to n = taskbar_node(view, which);
        if (n)
                taskbar_rect(n, x, y, w, h);
        return n != null;
}

// The band's plates in order, each a frame of its own (compose.c): its rectangle and its corners' radius.
static int taskbar_plate(const struct taskbar_view *view, int at, int *which, int *x, int *y, int *w, int *h, int *radius)
{
        const struct ui_tree address_to t = taskbar_tree(view);

        for (int k = t->count > 1 ? t->node[1].first : -1; k >= 0; k = t->node[k].next)
                if (t->node[k].id && !at--)
                {
                        *which = t->node[k].id - 1;
                        taskbar_rect(&t->node[k], x, y, w, h);
                        *radius = taskbar_clamp(taskbar_px(TASKBAR_SPEC_ROUND, view->scale), 0, (*w < *h ? *w : *h) / 2);
                        return 1;
                }
        return 0;
}

static int taskbar_hit_reach(const struct taskbar_view *view, int px, int py, int reach)
{
        if (taskbar.shift >= UI_ONE)
                return TASKBAR_HIT_NONE;
        const struct ui_tree address_to t = taskbar_tree(view);
        const struct ui_node address_to band = &t->node[1];
        int grown[2] = {0, 0}, at, which;

        if (band->dir ? (px < band->x - reach || px >= band->x + band->w + reach)
                      : (py < band->y - reach || py >= band->y + band->h + reach))
                return TASKBAR_HIT_NONE;
        grown[!band->dir] = reach + taskbar_px(TASKBAR_SPEC_INSET, view->scale) + taskbar_px(TASKBAR_SPEC_EDGE, view->scale);
        if ((at = ui_tree_hit(t, px, py, grown)) < 0)
                return TASKBAR_HIT_NONE;
        which = t->node[at].id - 1;
        return which == TASKBAR_TABS ? TASKBAR_HIT_NONE : which;
}

static int taskbar_slot_band(const struct taskbar_view *view, int which, int *x, int *y, int *w, int *h)
{
        const struct ui_node address_to n = taskbar_node(view, which), address_to band = &taskbar_tree(view)->node[1];

        if (!n)
                return 0;
        taskbar_rect(n, x, y, w, h);
        if (band->dir)
                *x = band->x, *w = band->w;
        else
                *y = band->y, *h = band->h;
        return 1;
}

static int taskbar_anchor(const struct taskbar_view *view, int which, int *x, int *y, int *w, int *h)
{
        if (!taskbar_slot_band(view, which, x, y, w, h))
                return 0;
        // Where the slot is with the band shown: a band slid away over a fullscreen window has its slots off the screen, and the
        // launcher the logo key opens there (the band comes back while it is up, compositor_taskbar_slide) would be anchored off it.
        if (taskbar_vertical(view->position))
                *x -= taskbar_off(view, taskbar.shift);
        else
                *y -= taskbar_off(view, taskbar.shift);
        return 1;
}

static unsigned long taskbar_bit(int which)
{
        return which == TASKBAR_LAUNCHER ? 1ul << (TASKBAR_TAB_BITS + 1) : which < 0 ? 1ul << TASKBAR_TAB_BITS : 1ul << (which % TASKBAR_TAB_BITS);
}

/*
        What of the band a frame's damage asks to be drawn again: every bit when anything meets the plate or the reach of its glass, the
        plate being one glass drawn whole.
*/
static unsigned long taskbar_meets(const struct taskbar_view *view, int (*damage)[4], unsigned int damages, int solid)
{
        int reach[4];

        if (solid || !taskbar_slot(view, TASKBAR_TABS, &reach[0], &reach[1], &reach[2], &reach[3]))
                return 0;
        reach[2] += reach[0] + COMPOSITOR_GLASS_REACH, reach[3] += reach[1] + COMPOSITOR_GLASS_REACH;
        reach[0] -= COMPOSITOR_GLASS_REACH, reach[1] -= COMPOSITOR_GLASS_REACH;
        for (unsigned int at = 0; at < damages; at++)
        {
                int meet[4];
                memory_copy(meet, damage[at], sizeof(meet));
                compositor_meet(meet, reach);
                if (meet[2] > meet[0] && meet[3] > meet[1])
                        return ~0ul;
        }
        return 0;
}

static unsigned int taskbar_tab_ink(int slot, unsigned int mark)
{
        return slot < 0 && slot != TASKBAR_LAUNCHER ? compositor_ink_shadow()
               : mark & COMPOSITOR_TAB_AWAY ? COMPOSITOR_INK_PANEL
               : mark & COMPOSITOR_TAB_LIT ? COMPOSITOR_INK_BUTTON_LIT : compositor_ink_shadow();
}

static unsigned int taskbar_ink_on(unsigned int ground, unsigned int mark)
{
        unsigned int ink = window_contrast(ground);
        return mark & COMPOSITOR_TAB_LIT ? ink : window_mix(ground, ink, mark & COMPOSITOR_TAB_AWAY ? 110 : 170);
}

static struct ui taskbar_cell_ui;

// The band's pixels as a cell's ui: bw by bh, which ui_cell_line and ui_cell_turned hold a cell inside (b9ec9629c).
static struct ui address_to taskbar_cell(const struct taskbar_view *view, int bw, int bh)
{
        taskbar_cell_ui.pixels = view->pixels, taskbar_cell_ui.pitch = (unsigned long)bw, taskbar_cell_ui.scale = taskbar_scaled(view->scale);
        taskbar_cell_ui.width = bw, taskbar_cell_ui.height = bh, taskbar_cell_ui.bottom = bh;
        taskbar_cell_ui.engine = view->engine, taskbar_cell_ui.regular = view->face;
        return &taskbar_cell_ui;
}

static unsigned int taskbar_turn(unsigned int position)
{
        return !taskbar_vertical(position) ? 0 : (position == TASKBAR_LEFT) != (taskbar.edge != 0) ? FONT_TOPS_RIGHT : FONT_TOPS_LEFT;
}

static void taskbar_say(const struct taskbar_view *view, const struct ui_tree address_to t, const struct ui_node address_to n, const char *text,
                        unsigned int ink, unsigned int ground)
{
        ui_tree_ready(t);
        const struct ui_node address_to band = &t->node[1];
        if (band->dir)
                ui_cell_turned(taskbar_cell(view, band->w, band->h), n->x - band->x, n->y - band->y, n->w, n->h, text, taskbar_turn(view->position), ink, ground);
        else
                ui_cell_line(taskbar_cell(view, band->w, band->h), n->x - band->x, n->y - band->y, n->w, n->h, text, ink, ground);
}

static void taskbar_band_ui(struct ui *ui, const struct taskbar_view *view, const struct ui_tree address_to t)
{
        ui_tree_ready(t);
        const struct ui_node address_to band = &t->node[1];

        memory_zero(ui, sizeof(*ui));
        ui->pixels = view->pixels, ui->pitch = (unsigned long)band->w, ui->width = band->w, ui->height = band->h, ui->bottom = band->h;
        ui->scale = taskbar_scaled(view->scale), ui->scene = view->scene, ui->engine = view->engine, ui->regular = view->face;
}

static const struct ui_node address_to taskbar_ui(struct ui *ui, const struct taskbar_view *view, const struct ui_tree address_to t,
                                                  const struct ui_node address_to n, int *x, int *y)
{
        taskbar_band_ui(ui, view, t);
        const struct ui_node address_to band = &t->node[1], address_to mark = &t->node[n->first];
        *x = mark->x - band->x, *y = mark->y - band->y;
        return mark;
}

static unsigned int taskbar_glass_tab_clamped(const struct taskbar_view *view, int gx, int gy, int gw, int gh, int bx, int by, int bw, int x, int y, int width, int height)
{
        unsigned int amount = compositor_band_tint(), target = compositor_tab_target(0); // 179 at the standard glass opacity (glass.c)
        int mx, my, c0, c1;

        if (view->scene)
                view->scene->lost = UI_LOST_GLASS;
        if (gw <= 0 || width <= 0 || height <= 0)
                return target;
        mx = x - gx + width / 2, my = y + height / 2 - gy;
        if (mx < 0) mx = 0;
        else if (mx >= gw) mx = gw - 1;
        if (my < 0) my = 0;
        else if (gh > 0 && my >= gh) my = gh - 1;
        unsigned int middle = compositor_vivid(view->glass[(long)my * gw + mx]);

        c0 = x < gx ? gx - x : 0;
        c1 = x + width > gx + gw ? gx + gw - x : width;
        if (c0 < c1)
                for (int row = y; row < y + height; row++)
                {
                        if (row < gy || (gh > 0 && row >= gy + gh))
                                continue;
                        const unsigned int *from = view->glass + (long)(row - gy) * gw + (x - gx);
                        unsigned int *into = view->pixels + (long)(row - by) * bw + (x - bx);
                        for (int at = c0; at < c1; at += TASKBAR_TAB_CHUNK)
                        {
                                int count = c1 - at < TASKBAR_TAB_CHUNK ? c1 - at : TASKBAR_TAB_CHUNK;
                                memory_saturate_u32(taskbar_tint, from + at, (positive)count);
                                memory_tint_u32(taskbar_tint, taskbar_tint, (positive)count, target, amount, 255, 0);
                                memory_glass_over_u32(into + at, taskbar_clear, taskbar_tint, (positive)count,
                                                      compositor_grain_row(target != 0, (x - bx) + at, row - by));
                        }
                }
        return window_mix(middle, target, amount);
}

static unsigned int taskbar_glass_tab(const struct taskbar_view *view, int gx, int gy, int gw, int bx, int by, int bw, int x, int y, int width, int height)
{
        return taskbar_glass_tab_clamped(view, gx, gy, gw, 0, bx, by, bw, x, y, width, height);
}

static fn taskbar_glass_ui(struct ui *ui, const struct taskbar_view *view, const struct ui_tree address_to t, unsigned int ground)
{
        taskbar_band_ui(ui, view, t);
        ui->glass = 1;
        ui_inks(ui, ground);
}

static struct ui_box taskbar_face(const struct ui_tree address_to t, const struct ui_node address_to n, b64 at, b64 length)
{
        ui_tree_ready(t);
        const struct ui_node address_to band = &t->node[1];
        int x = n->x - band->x, y = n->y - band->y;
        struct ui_box face = {x * 256, y * 256, (x + n->w) * 256, (y + n->h) * 256, 0, 0};

        if (length > 0)
        {
                b32 from = (b32)(at >> (UI_Q - 8)), to = (b32)((at + length) >> (UI_Q - 8));
                if (band->dir)
                        face.y0 = from, face.y1 = to;
                else
                        face.x0 = from, face.x1 = to;
        }
        face.rx = face.ry = (n->w < n->h ? n->w : n->h) * 128;
        return face;
}

static fn taskbar_lit_to(struct taskbar_lit address_to lit, const struct ui_tree address_to t, const struct taskbar_view *view)
{
        ui_tree_ready(t);
        const struct ui_node address_to band = &t->node[1], address_to tab = null;
        b32 motion = ui_kit.motion, live = 0;
        int chosen = -1, m = band->dir;

        ui_kit.now = ui_kit_clock(), ui_kit.motion = !taskbar.glides;
        for (int at = 0; view->marks && at < (int)view->count && chosen < 0; at++)
                if (view->marks[at] & COMPOSITOR_TAB_LIT)
                        chosen = at, tab = ui_tree_find((struct ui_tree address_to)t, at + 1);
        if (tab)
        {
                int row = (view->rows ? (int)view->rows[chosen] : chosen) + 1;
                b64 at = ui_q(m ? tab->y - band->y : tab->x - band->x), length = ui_q(m ? tab->h : tab->w), shown = ui_tween_at(&lit->shown, &live);
                if (at != taskbar_tween_goal(&lit->at) || length != taskbar_tween_goal(&lit->length) || !lit->at.placed)
                {
                        if (lit->at.placed && shown > 0)
                                ui_kit_number_to(&lit->at, at, TASKBAR_LIT_MS, &ui_ease), ui_kit_number_to(&lit->length, length, TASKBAR_LIT_MS, &ui_ease);
                        else
                                ui_tween_put(&lit->at, at, UI_TWEEN_NUMBER), ui_tween_put(&lit->length, length, UI_TWEEN_NUMBER);
                }
                if (!lit->shown.placed)
                        ui_tween_put(&lit->shown, UI_ONE, UI_TWEEN_NUMBER);
                ui_kit_number_to(&lit->shown, UI_ONE, TASKBAR_LIT_FADE_MS, &ui_ease);
                lit->row = row;
        }
        else if (lit->shown.placed)
                ui_kit_number_to(&lit->shown, 0, TASKBAR_LIT_FADE_MS, &ui_ease);
        ui_kit.motion = motion;
}

static void taskbar_moon_seen(positive now) { taskbar.moon_seen = now; }
static int taskbar_motion_about(positive now) { return taskbar.glides && !taskbar.moon_at && taskbar.moon_seen && now - taskbar.moon_seen < TASKBAR_MOON_IDLE; }

static int taskbar_moving(positive now)
{
        for (int at = 0; at < WINDOWS_OUTPUTS; at++)
        {
                const struct taskbar_lit address_to lit = &taskbar_bands[at].lit;
                if (taskbar_tween_moving(&lit->at, now) || taskbar_tween_moving(&lit->length, now) || taskbar_tween_moving(&lit->shown, now))
                        return 1;
        }
        return 0;
}

/* Tray formatting, battery, and /proc|/sys readers. */
static void taskbar_digits(char *into, int value) { into[positive_into_string((string_address)into, (positive)taskbar_clamp(value, 0, 9999))] = 0; }

static void taskbar_battery_text(char *into, int charging, int percent)
{
        int at = charging ? (into[0] = '+', 1) : 0;
        at += (int)positive_into_string((string_address)(into + at), (positive)taskbar_clamp(percent, 0, 9999));
        into[at++] = '%', into[at] = 0;
}

static void taskbar_tray_put(char *into, int *at, int room, const char *text)
{
        for (int i = 0; text[i] && *at + 1 < room; i++)
                into[(*at)++] = text[i];
        into[*at] = 0;
}

static void taskbar_path_num(char *into, int room, const char *a, const char *b, positive num, const char *c)
{
        int at = 0;
        char digits[24];
        digits[positive_into_string((string_address)digits, num)] = 0;
        taskbar_tray_put(into, &at, room, a), taskbar_tray_put(into, &at, room, b);
        taskbar_tray_put(into, &at, room, digits), taskbar_tray_put(into, &at, room, c);
}

static void taskbar_tray_two(char *into, int *at, int room, int v)
{
        char two[3] = {(char)('0' + v / 10 % 10), (char)('0' + v % 10), 0};
        taskbar_tray_put(into, at, room, two);
}

static void taskbar_tray_file(const char *path, char *into, int room)
{
        bipolar got = file_slurp_once_at(AT_FDCWD, (string_address)path, (p8 address_to)into, (positive)room - 1);
        int at = 0;
        while (at < got && into[at] != '\n' && (unsigned char)into[at] >= 0x20)
                at++;
        into[at] = 0;
}

static const char *taskbar_host_file = "/proc/sys/kernel/hostname";

static long taskbar_tray_number(const char *text)
{
        positive used = 0, value;
        while (*text == ' ')
                text++;
        value = string_digits((string_address)text, &used);
        return used ? (long)value : 0;
}

static void taskbar_tray_one(char *into, int *at, int room, int which, const tm *broken)
{
        static const unsigned short days[7] = {LANGUAGE_tray_day_sun, LANGUAGE_tray_day_mon, LANGUAGE_tray_day_tue, LANGUAGE_tray_day_wed,
                                               LANGUAGE_tray_day_thu, LANGUAGE_tray_day_fri, LANGUAGE_tray_day_sat};
        static const unsigned short months[12] = {LANGUAGE_tray_month_jan, LANGUAGE_tray_month_feb, LANGUAGE_tray_month_mar, LANGUAGE_tray_month_apr,
                                                  LANGUAGE_tray_month_may, LANGUAGE_tray_month_jun, LANGUAGE_tray_month_jul, LANGUAGE_tray_month_aug,
                                                  LANGUAGE_tray_month_sep, LANGUAGE_tray_month_oct, LANGUAGE_tray_month_nov, LANGUAGE_tray_month_dec};
        char word[64] = {0};

        switch (which)
        {
        case 0: if (taskbar.battery_item && taskbar.battery_percent >= 0) taskbar_battery_text(word, taskbar.battery_charging, taskbar.battery_percent); break;
        case 1: if (taskbar.battery_item && taskbar.battery_percent >= 0) taskbar_digits(word, taskbar.battery_percent); break;
        case 2: if (taskbar.battery_item) taskbar_tray_put(into, at, room, taskbar.battery_charging ? WORDS(tray_charging) : WORDS(tray_discharging)); return;
        case 3: case 4: case 8: case 9:
                taskbar_tray_two(into, at, room, which == 3 ? broken->tm_hour : which == 4 ? broken->tm_min : which == 8 ? broken->tm_mon + 1 : broken->tm_mday); return;
        case 5: taskbar_digits(word, broken->tm_hour % 12 ? broken->tm_hour % 12 : 12); break;
        case 6: taskbar_tray_put(into, at, room, broken->tm_hour < 12 ? WORDS(tray_am) : WORDS(tray_pm)); return;
        case 7: taskbar_tray_two(into, at, room, (broken->tm_year + 1900) / 100); taskbar_tray_two(into, at, room, (broken->tm_year + 1900) % 100); return;
        case 10: taskbar_tray_put(into, at, room, language_text(days[(unsigned)broken->tm_wday % 7])); return;
        case 11: taskbar_tray_put(into, at, room, language_text(months[(unsigned)broken->tm_mon % 12])); return;
        case 12:
                taskbar_tray_file("/proc/loadavg", word, (int)sizeof(word));
                for (int i = 0; word[i]; i++)
                        if (word[i] == ' ')
                                word[i] = 0;
                break;
        case 13:
        {
                char info[1024];
                bipolar got = file_slurp_once_at(AT_FDCWD, (string_address) "/proc/meminfo", (p8 address_to)info, sizeof(info) - 1);
                info[got > 0 ? got : 0] = 0;
                const char *tv = taskbar_line_value(info, "MemTotal:", 0), *fv = taskbar_line_value(info, "MemAvailable:", 0);
                long total = tv ? taskbar_tray_number(tv) : 0, free = fv ? taskbar_tray_number(fv) : 0;
                if (total > 0 && free <= total)
                        taskbar_digits(word, (int)((total - free) * 100 / total));
                break;
        }
        case 14:
        {
                long hottest = 0;
                for (int z = 0; z < 32; z++)
                {
                        char path[64], reading[24];
                        taskbar_path_num(path, (int)sizeof(path), "/sys/class/thermal/thermal_zone", "", (positive)z, "/temp");
                        taskbar_tray_file(path, reading, (int)sizeof(reading));
                        long milli = taskbar_tray_number(reading);
                        if (milli > hottest)
                                hottest = milli;
                }
                if (hottest > 0 && hottest < 1000000)
                        taskbar_digits(word, (int)(hottest / 1000));
                break;
        }
        case 15: taskbar_tray_file(taskbar_host_file, word, 33); break;
        default: break;
        }
        taskbar_tray_put(into, at, room, word);
}

// The clock's words in their formats (the time's and the date's, `time format` and `date format`), at the minute and in the language now.
static void taskbar_clock_render(void)
{
        language_take(compositor.table ? compositor.table->language : 0);
        taskbar.clock_text[0] = taskbar.date_text[0] = 0;
        taskbar.clock_chars = taskbar.clock_format[0] ? taskbar_format_render(taskbar.clock_format, taskbar.clock_text, (int)sizeof(taskbar.clock_text)) : 0;
        taskbar.date_chars = taskbar.date_format[0] ? taskbar_format_render(taskbar.date_format, taskbar.date_text, (int)sizeof(taskbar.date_text)) : 0;
}

static int taskbar_format_render(const char *format, char *into, int room)
{
        int at = 0, chars = 0;
        tm broken;

        into[0] = 0;
        if (!taskbar_broken_time(0, &broken))
                return 0;
        for (int i = 0; format[i];)
        {
                if (format[i] == '{' && format[i + 1] != '{')
                {
                        int close = i + 1;
                        while (format[close] && format[close] != '}')
                                close++;
                        taskbar_tray_one(into, &at, room, setting_tray_name(format + i + 1, (positive)(close - i - 1)), &broken);
                        i = format[close] ? close + 1 : close;
                }
                else
                {
                        if (at + 1 < room)
                                into[at++] = format[i];
                        into[at] = 0;
                        i += ((format[i] == '{' || format[i] == '}') && format[i + 1] == format[i]) ? 2 : 1;
                }
        }
        for (int i = 0; into[i]; i++)
                chars += ((unsigned char)into[i] & 0xc0) != 0x80;
        return chars;
}

static void taskbar_clock_set(const char *time, const char *date, int twelve)
{
        string_copy_bounded((p8 *)taskbar.clock_format, (string_address)time, sizeof(taskbar.clock_format));
        string_copy_bounded((p8 *)taskbar.date_format, (string_address)date, sizeof(taskbar.date_format));
        taskbar.clock_12h = twelve != 0;
        taskbar_clock_render(), taskbar.stale = 1;
}

static void taskbar_battery_refresh(void)
{
        struct battery_state state = {0};
        const char *name = taskbar.battery;

        taskbar.battery_item = 0;
        if (string_equals((string_address)name, (string_address) "none"))
                return;
        if (string_equals((string_address)name, (string_address) "auto"))
                name = "";
        // The status bar shows a battery whose gauge has no level yet (an empty cell) as it shows one with a level; the tray's words want one.
        if (!battery_read(name[0] ? (string_address)name : null, &state) || !state.present || (state.percent < 0 && !taskbar.mobile))
                return;
        taskbar.battery_item = 1, taskbar.battery_percent = state.percent, taskbar.battery_charging = state.charging == BATTERY_CHARGING;
}

/*
        The battery's notices on the board, each a line in the notices popup and a dot on the bell, with the chime a new notice plays:
        a low one at 15 percent and a very low one at 5 (each a Settings switch, on by default), and at critical (3 percent, or the
        kernel's level Critical, not charging) a countdown to the orderly power-off. The power-off itself is rules.c's, armed by the
        kernel's own read of the same test, so a desktop that is wedged still stops; this is the notice the person sees. The board
        is written when the state or the countdown's second changes, and cleared when the battery charges or is above the thresholds.
*/
#define TASKBAR_BATTERY_LOW 15
#define TASKBAR_BATTERY_VERY_LOW 5
#define TASKBAR_BATTERY_GRACE_S 30 // rules.c's RULES_BATTERY_GRACE, in seconds
#define TASKBAR_BATTERY_EVERY_NS 1000000000ull

enum taskbar_battery_state
{
        TASKBAR_BATTERY_NONE,
        TASKBAR_BATTERY_LOW_STATE,
        TASKBAR_BATTERY_VERY_LOW_STATE,
        TASKBAR_BATTERY_CRITICAL_STATE
};

static struct taskbar_battery_watch
{
        b64 next_ns;     // the next look
        b64 critical_ns; // when the battery was first read critical (0: it is not)
        int state;       // enum taskbar_battery_state, as it was last posted
        int shown_s;     // the countdown's seconds as they were last posted
} taskbar_battery_watch;

// A Settings switch read: off is off; on, and no file yet, are on.
static b32 taskbar_battery_wanted(const char *path)
{
        char word[8];

        compositor_word(path, word, sizeof(word));
        return !string_equals((string_address)word, (string_address) "off");
}

// The level the battery reads now, as the watch sees it: the state it is in, and the percent.
static int taskbar_battery_level(const struct battery_state address_to state)
{
        if (!state->present || state->percent < 0 || state->charging == BATTERY_CHARGING)
                return TASKBAR_BATTERY_NONE;
        if (battery_critical(state))
                return TASKBAR_BATTERY_CRITICAL_STATE;
        //      The low notices read the percent alone: a battery with no voltage has no gauge behind its percent, so it raises none.
        if (!state->voltage)
                return TASKBAR_BATTERY_NONE;
        if (state->percent <= TASKBAR_BATTERY_VERY_LOW && taskbar_battery_wanted(SETTING_BATTERY_VERY_LOW_PATH))
                return TASKBAR_BATTERY_VERY_LOW_STATE;
        if (state->percent <= TASKBAR_BATTERY_LOW && taskbar_battery_wanted(SETTING_BATTERY_LOW_PATH))
                return TASKBAR_BATTERY_LOW_STATE;
        return TASKBAR_BATTERY_NONE;
}

// The seconds left of the countdown at now, from the moment the battery first read critical.
static int taskbar_battery_seconds(b64 now)
{
        b64 spent = (now - taskbar_battery_watch.critical_ns) / TASKBAR_BATTERY_EVERY_NS;

        return spent >= TASKBAR_BATTERY_GRACE_S ? 0 : (int)(TASKBAR_BATTERY_GRACE_S - spent);
}

static void taskbar_battery_post(int level, int percent, int seconds)
{
        char detail[WINDOWS_ISSUE_DETAIL];
        unsigned int severity = level == TASKBAR_BATTERY_LOW_STATE ? WINDOWS_ISSUE_WARNING : WINDOWS_ISSUE_ERROR;

        if (level == TASKBAR_BATTERY_CRITICAL_STATE)
                language_format(detail, sizeof(detail), WORDS(battery_off_detail), (long)seconds);
        else if (level == TASKBAR_BATTERY_VERY_LOW_STATE)
                language_format(detail, sizeof(detail), WORDS(battery_very_low_detail), (long)percent);
        else
                language_format(detail, sizeof(detail), WORDS(battery_low_detail), (long)percent);
        windows_issue_set(compositor.table, WINDOWS_KEY_BATTERY, severity, WINDOWS_ISSUE_BATTERY, (unsigned int)(percent < 0 ? 0 : percent),
                          (unsigned int)seconds, detail);
}

// One look at the battery, for the board: what it is now against what was posted, which is changed only where it has moved.
static void taskbar_battery_look(b64 now)
{
        struct battery_state state = {0};
        const char *name = taskbar.battery;
        int level = TASKBAR_BATTERY_NONE, seconds = 0;

        if (!compositor.table || string_equals((string_address)name, (string_address) "none"))
                return;
        if (string_equals((string_address)name, (string_address) "auto"))
                name = "";
        if (battery_read(name[0] ? (string_address)name : null, &state))
                level = taskbar_battery_level(&state);
        if (level == TASKBAR_BATTERY_CRITICAL_STATE)
        {
                if (!taskbar_battery_watch.critical_ns)
                        taskbar_battery_watch.critical_ns = now;
                seconds = taskbar_battery_seconds(now);
        }
        else
                taskbar_battery_watch.critical_ns = 0;
        if (level == TASKBAR_BATTERY_NONE)
        {
                if (taskbar_battery_watch.state != TASKBAR_BATTERY_NONE)
                        windows_issue_clear(compositor.table, WINDOWS_KEY_BATTERY, WINDOWS_ISSUE_BATTERY);
                taskbar_battery_watch.state = TASKBAR_BATTERY_NONE, taskbar_battery_watch.shown_s = 0;
                return;
        }
        if (level == taskbar_battery_watch.state && (level != TASKBAR_BATTERY_CRITICAL_STATE || seconds == taskbar_battery_watch.shown_s))
                return;
        taskbar_battery_post(level, state.percent, seconds);
        taskbar_battery_watch.state = level, taskbar_battery_watch.shown_s = seconds;
}

// The compositor's loop asks when the battery is next to be looked at (the timer it arms), and looks when it is due.
static b64 taskbar_battery_due(void) { return taskbar_battery_watch.next_ns; }

/*
        The link the status bar shows: a radio's (an interface up that has the kernel's wireless directory), its bars of four from the
        link quality /proc/net/wireless gives it out of 70; else a wire's (any other interface up but the loopback); else none.
*/
#define TASKBAR_NET_WIRE 1
#define TASKBAR_NET_RADIO 2
#define TASKBAR_NET_QUALITY 70 // the most of a link's quality as the kernel's wireless extensions count it

struct taskbar_net_look { int net; char radio[64]; };

static b32 taskbar_net_visit(const char address_to name, address_any with)
{
        struct taskbar_net_look address_to look = (struct taskbar_net_look address_to)with;
        char path[sizeof("/sys/class/net/") + 256 + sizeof("/operstate")], word[8];
        bipolar handle;

        if (string_equals((string_address)name, (string_address) "lo") ||
            !string_join((p8 address_to)path, sizeof(path), "/sys/class/net/", (string_address)name, "/operstate") ||
            file_slurp_once_at(AT_FDCWD, (string_address)path, (p8 address_to)word, sizeof(word)) < 2 || memory_compare(word, "up", 2))
                return true;
        if (!string_join((p8 address_to)path, sizeof(path), "/sys/class/net/", (string_address)name, "/wireless"))
                return true;
        handle = system_open_at(AT_FDCWD, (string_address)path, FILE_READ | O_DIRECTORY | O_CLOEXEC);
        if (handle < 0)
        {
                look->net = look->net ? look->net : TASKBAR_NET_WIRE;
                return true;
        }
        system_close(handle);
        look->net = TASKBAR_NET_RADIO;
        string_copy_bounded((string_address)look->radio, (string_address)name, sizeof(look->radio));
        return false;
}

// The radio's bars from its line of /proc/net/wireless ("NAME: status quality. level. noise. ..."), 1 to 4 for a link that is up.
static int taskbar_net_bars(const char address_to radio)
{
        char text[4096];
        positive length = string_length((string_address)radio);
        bipolar got = file_slurp_once_at(AT_FDCWD, (string_address) "/proc/net/wireless", (p8 address_to)text, sizeof(text));

        for (bipolar at = 0; got > 0 && at < got; at++)
        {
                const char address_to line = text + at;
                long quality = 0;
                int field = 0;

                while (*line == ' ')
                        line++;
                if (!memory_compare(line, radio, length) && line[length] == ':')
                {
                        for (line += length + 1; *line && *line != '\n' && field < 2; field += *line == ' ' && line[1] != ' ', line++)
                                ;
                        for (; *line >= '0' && *line <= '9'; line++)
                                quality = quality * 10 + (*line - '0');
                        quality = quality > TASKBAR_NET_QUALITY ? TASKBAR_NET_QUALITY : quality;
                        return (int)(1 + quality * 3 / TASKBAR_NET_QUALITY);
                }
                while (at < got && text[at] != '\n')
                        at++;
        }
        return 1;
}

// The status bar's link and battery looked at again: true when what it shows changed.
static b32 taskbar_status_look(void)
{
        struct taskbar_net_look look = {0, {0}};
        int was[5] = {taskbar.net, taskbar.net_bars, taskbar.battery_item, taskbar.battery_percent, taskbar.battery_charging};

        feedback_each("/sys/class/net", taskbar_net_visit, &look);
        taskbar.net = look.net, taskbar.net_bars = look.net == TASKBAR_NET_RADIO ? taskbar_net_bars(look.radio) : 0;
        taskbar_battery_refresh();
        return was[0] != taskbar.net || was[1] != taskbar.net_bars || was[2] != taskbar.battery_item || was[3] != taskbar.battery_percent ||
               was[4] != taskbar.battery_charging;
}

/*
        A network that asks for a sign-in: the portal's prober (src/sh/host/portal.c) says "captive" on the first line of its state, with
        the network's name on a line "network NAME" (escaped %XX). While it does the board holds a warning (WINDOWS_ISSUE_PORTAL, the
        name its detail), which the notices popup opens the sign-in window from, and the status bar's link has the warning's dot; it goes
        as the prober says anything else. True when the mark changed.
*/
static b32 taskbar_portal_look(void)
{
        char text[1024], name[WINDOWS_ISSUE_DETAIL];
        bipolar got = file_slurp_once_at(AT_FDCWD, (string_address) "/run/moonwater/portal", (p8 address_to)text, sizeof(text) - 1);
        b32 captive = got >= 8 && !memory_compare(text, "captive\n", 8), was = taskbar.captive != 0;
        const char address_to line;
        positive used = 0;

        if (!compositor.table)
                return false;
        if (!captive)
        {
                if (was)
                        windows_issue_clear(compositor.table, WINDOWS_KEY_PORTAL, WINDOWS_ISSUE_PORTAL);
                taskbar.captive = 0;
                return was;
        }
        text[got] = 0;
        line = (const char address_to)string_find((string_address)text, (string_address) "\nnetwork ");
        for (line = line ? line + 9 : ""; *line && *line != '\n' && used + 1 < sizeof(name); line++)
        {
                int high = *line == '%' ? ui_hex_digit((p8)line[1]) : 0, low = high >= 0 && *line == '%' ? ui_hex_digit((p8)line[2]) : 0;

                if (*line == '%' && high >= 0 && low >= 0)
                        name[used++] = (char)(high << 4 | low), line += 2;
                else if (!(*line == '-' && !used && (!line[1] || line[1] == '\n'))) // "-" alone is the empty name
                        name[used++] = *line;
        }
        name[used] = 0;
        for (positive at = 0; at < used; at++) // shown as words: a control byte of a hostile name is a blank
                if ((unsigned char)name[at] < 0x20 || name[at] == 0x7f)
                        name[at] = ' ';
        windows_issue_set(compositor.table, WINDOWS_KEY_PORTAL, WINDOWS_ISSUE_WARNING, WINDOWS_ISSUE_PORTAL, 0, 0, name);
        taskbar.captive = 1;
        return !was;
}

// Each second: the battery's notices, the network's sign-in, and the status bar's link and battery. True when the band shows another picture.
static int taskbar_battery_tick(b64 now)
{
        b32 portal;

        if (now < taskbar_battery_watch.next_ns)
                return 0;
        taskbar_battery_watch.next_ns = now + TASKBAR_BATTERY_EVERY_NS;
        taskbar_battery_look(now);
        portal = taskbar_portal_look();
        return taskbar.mobile && (taskbar_status_look() || portal);
}

/* The wallpaper's accent and its moon drawn for the compositor. */
static unsigned int taskbar_wall_accent(void)
{
        unsigned int accent = compositor.table && compositor.table->themed ? compositor.table->accent & 0xffffffu : 0;
        int r = (int)(accent >> 16 & 255), g = (int)(accent >> 8 & 255), b = (int)(accent & 255);
        int most = r > g ? (r > b ? r : b) : (g > b ? g : b), least = r < g ? (r < b ? r : b) : (g < b ? g : b);
        return most - least < 40 ? 0x5b7fa6u : accent;
}

void taskbar_wall_draw(unsigned int *pixels, int pitch, int width, int height, int dark, int dimmed, int maria, int glow, unsigned int accent,
                              b64 turn, int moon_alone, int rect[4])
{
        struct ui ui = {0};
        ui.pixels = pixels, ui.pitch = (unsigned long)pitch, ui.width = width, ui.height = height, ui.bottom = height, ui.scale = 100;
        ui_moon_night_part(&ui, turn, dark ? UI_MOON_PAPER_DARK | UI_MOON_PAPER_STARS | (dimmed ? UI_MOON_PAPER_DIM : 0) : 0, accent, glow ? 1 : 0,
                           glow > 1 ? 1 : 0, moon_alone, rect, maria / 100.0);
}

// A ring round a button, in its ink at that alpha: a cell whose program failed to start.
static void taskbar_ring(const struct taskbar_view *view, const struct ui_tree address_to t, const struct ui_node address_to n,
                         unsigned int ground, unsigned int ink, unsigned int alpha)
{
        int s = taskbar_scaled(view->scale);
        struct ui grip;
        struct ui_box ring = taskbar_face(t, n, 0, 0);
        b32 in = (b32)(s / 100 > 1 ? s / 100 : 1) * 512;

        taskbar_glass_ui(&grip, view, t, ground);
        ring.x0 += in, ring.y0 += in, ring.x1 -= in, ring.y1 -= in;
        ring.rx = ring.ry = (ring.x1 - ring.x0 < ring.y1 - ring.y0 ? ring.x1 - ring.x0 : ring.y1 - ring.y0) / 2;
        ui_kit_ring(&grip, &ring, (b32)(s * 256 / 100 > 256 ? s * 256 / 100 : 256), (ink & 0xffffffu) | alpha);
}

// The launcher's mark: a crescent in the band's ink, as large as a task's icon.
static void taskbar_launcher_cell(const struct taskbar_view *view, const struct ui_tree address_to t, const struct ui_node address_to n, unsigned int ink)
{
        const struct ui_node address_to band = &t->node[1], address_to mark = n->first >= 0 ? &t->node[n->first] : null;
        struct ui ui;

        if (!mark)
                return;
        taskbar_band_ui(&ui, view, t);
        ui_icon(&ui, UI_ICON_MOON, mark->x - band->x, mark->y - band->y, mark->w < mark->h ? mark->w : mark->h, 0, ink | 0xff000000u);
}

/* Tab icons, the end's cells, and the plate drawn whole. */
struct taskbar_picture { const unsigned int *from; unsigned int seq; int side; unsigned int pixels[UI_ICON_MOST * UI_ICON_MOST]; };
static struct ui_grown taskbar_pictures;

static int taskbar_in_band(struct ui *ui, const struct taskbar_view *view, const struct ui_tree address_to t, const struct ui_node address_to n, int *x, int *y)
{
        ui_tree_ready(t);
        const struct ui_node address_to band = &t->node[1];
        int side = n->w < n->h ? n->w : n->h;
        *x = n->x - band->x, *y = n->y - band->y;
        if (side <= 0 || *x < 0 || *y < 0 || *x + side > band->w || *y + side > band->h)
                return 0;
        taskbar_band_ui(ui, view, t);
        return side;
}

static void taskbar_tab_turning(const struct taskbar_view *view, const struct ui_tree address_to t, const struct ui_node address_to n)
{
        int x, y, side, scale = taskbar_scaled(view->scale);
        struct ui ui;
        b32 motion = ui_kit.motion;

        if (scale <= 0 || !(side = taskbar_in_band(&ui, view, t, n, &x, &y)))
                return;
        struct ui_control spin = {.kind = UI_SPINNER, .w = side * 100 / scale, .x = x * 100 / scale, .y = y * 100 / scale};
        ui_kit.now = ui_kit_clock(), ui_kit.motion = !taskbar.glides;
        ui_spinner_draw(&ui, &spin);
        ui_kit.motion = motion;
}

// A task's icon: its app's picture, the picture its window gave, or the kit's mark for it.
static void taskbar_tab_icon(const struct taskbar_view *view, const struct ui_tree address_to t, const struct ui_node address_to n, int which, unsigned int ink)
{
        const char *app = view->apps ? view->apps[which] : null;
        int x, y, side;
        struct ui ui;

        if (!(side = taskbar_in_band(&ui, view, t, n, &x, &y)))
                return;
        const unsigned int address_to picture = side <= UI_PICTURE_MOST ? ui_apps_picture_kept(ui_apps_match(app), side) : null;
        if (picture)
        {
                ui_icon_picture(&ui, x, y, side, picture);
                return;
        }
        if (view->icons && view->icon_seqs && view->icons[which] && view->icon_seqs[which] && side <= UI_ICON_MOST)
        {
                unsigned int row = view->rows ? view->rows[which] : (unsigned int)which;
                if (!ui_grown_room(&taskbar_pictures, sizeof(struct taskbar_picture), WINDOWS, (long)row + 1))
                        return;
                struct taskbar_picture address_to kept = (struct taskbar_picture address_to)taskbar_pictures.at + row;
                if (kept->from != view->icons[which] || kept->seq != view->icon_seqs[which] || kept->side != side)
                        ui_icon_scale(kept->pixels, side, view->icons[which]), kept->from = view->icons[which], kept->seq = view->icon_seqs[which], kept->side = side;
                ui_icon_picture(&ui, x, y, side, kept->pixels);
                return;
        }
        int symbol = ui_icon_of(app);
        if (symbol < 0 && app && app[0])
                ui_icon_tile(&ui, x, y, side, app);
        else
                ui_icon(&ui, symbol < 0 ? UI_ICON_WINDOW : symbol, x, y, side, 0, ink | 0xff000000u);
}

static void taskbar_mic_cell(const struct taskbar_view *view, const struct ui_tree address_to t, const struct ui_node address_to n)
{
        struct ui ui;
        int x, y;
        const struct ui_node address_to mark = taskbar_ui(&ui, view, t, n, &x, &y);
        ui_microphone(&ui, x, y, mark->w, taskbar.mic_muted, compositor_ink_role(UI_ERROR) | 0xff000000u);
}

// The share cell: a dot in the error's ink, as a recording's is, while anything of the screen is seen by a program or asked for.
static void taskbar_share_cell(const struct taskbar_view *view, const struct ui_tree address_to t, const struct ui_node address_to n)
{
        struct ui ui;
        int x, y;

        taskbar_ui(&ui, view, t, n, &x, &y);
        ui_kit_dot(&ui, x, y, compositor_ink_role(UI_ERROR) | 0xff000000u);
}

// The keyboard cell: the keyboard's mark in the band's ink.
static void taskbar_keyboard_cell(const struct taskbar_view *view, const struct ui_tree address_to t, const struct ui_node address_to n, unsigned int ink)
{
        struct ui ui;
        int x, y;
        const struct ui_node address_to mark = taskbar_ui(&ui, view, t, n, &x, &y);
        ui_icon(&ui, UI_ICON_KEYBOARD, x, y, mark->w, 0, ink | 0xff000000u);
}

// The status cell, the quick settings': the bell, and at its top right a dot in the worst notice's colour while the board holds one.
static void taskbar_status_cell(const struct taskbar_view *view, const struct ui_tree address_to t, const struct ui_node address_to n, unsigned int ink)
{
        const struct ui_node address_to band = &t->node[1], address_to mark = n->first >= 0 ? &t->node[n->first] : null;
        struct ui ui;

        // The status bar's: the link's mark (a radio's bars, or a wire), the battery's (as full as it is) and the bell, a cell each.
        if (taskbar.mobile)
        {
                struct taskbar_metrics M;
                int at = 0, x, y;

                taskbar_metrics_make(view, &M);
                taskbar_band_ui(&ui, view, t);
                x = n->x - band->x + (M.cell - M.glyph) / 2, y = n->y - band->y + (n->h - M.glyph) / 2;
                if (taskbar.net)
                {
                        ui_icon(&ui, taskbar.net == TASKBAR_NET_RADIO ? UI_ICON_NETWORK : UI_ICON_WIRED, x + at * M.cell, y, M.glyph,
                                taskbar.net == TASKBAR_NET_RADIO ? taskbar.net_bars : 0, ink | 0xff000000u);
                        if (taskbar.captive) // a sign-in needed: the link's mark with the warning's dot, as the bell's for a notice
                                ui_kit_dot(&ui, x + at * M.cell + M.glyph - ui_px(&ui, UI_DOT), y, compositor_ink_role(UI_WARNING) | 0xff000000u);
                        at++;
                }
                if (taskbar.battery_item)
                        ui_icon(&ui, taskbar.battery_charging ? UI_ICON_BATTERY_CHARGING : UI_ICON_BATTERY, x + at++ * M.cell, y, M.glyph,
                                taskbar.battery_percent, ink | 0xff000000u);
                ui_icon(&ui, UI_ICON_BELL, x + at * M.cell, y, M.glyph, 0, ink | 0xff000000u);
                if (taskbar.notices_item)
                        ui_kit_dot(&ui, x + at * M.cell + M.glyph - ui_px(&ui, UI_DOT), y,
                                   compositor_ink_role(taskbar.notices_severity == WINDOWS_ISSUE_ERROR ? UI_ERROR : UI_WARNING) | 0xff000000u);
                return;
        }
        if (!mark)
                return;
        taskbar_band_ui(&ui, view, t);
        ui_icon(&ui, UI_ICON_BELL, mark->x - band->x, mark->y - band->y, mark->w, 0, ink | 0xff000000u);
        if (taskbar.notices_item)
                ui_kit_dot(&ui, mark->x - band->x + mark->w - ui_px(&ui, UI_DOT), mark->y - band->y,
                           compositor_ink_role(taskbar.notices_severity == WINDOWS_ISSUE_ERROR ? UI_ERROR : UI_WARNING) | 0xff000000u);
}

// A tray icon: the picture its program gave nearest the mark's size, laid over the plate at the mark's size; a dot while it asks to be looked at.
static void taskbar_tray_blit(unsigned int *dst, unsigned long pitch, int dst_w, int dst_h, int mx, int my, int mw, int mh,
                              const unsigned int *px, int side)
{
        if (!px || side <= 0 || mw <= 0 || mh <= 0)
                return;
        int yy0 = my < 0 ? -my : 0, yy1 = my + mh > dst_h ? dst_h - my : mh;
        int xx0 = mx < 0 ? -mx : 0, xx1 = mx + mw > dst_w ? dst_w - mx : mw;
        if (xx1 <= xx0 || yy1 <= yy0)
                return;
        if (mw == side && mh == side)
                memory_over_u32_rect(dst + (long)(my + yy0) * (long)pitch + mx + xx0, (positive)pitch, px + (long)yy0 * side + xx0, (positive)side,
                                     (positive)(xx1 - xx0), (positive)(yy1 - yy0));
        else
        {
                unsigned int step_x = ((unsigned int)side << 16) / (unsigned int)mw;
                for (int yy = yy0; yy < yy1; yy++)
                {
                        const unsigned int *src_row = px + (long)(yy * side / mh) * side;
                        unsigned int *dst_row = dst + (long)(my + yy) * (long)pitch + mx;
                        unsigned int sx = (unsigned int)xx0 * step_x;
                        for (int xx = xx0; xx < xx1; xx++, sx += step_x)
                        {
                                unsigned int src = src_row[sx >> 16], a = src >> 24;
                                if (a)
                                        dst_row[xx] = window_mix(dst_row[xx], src & 0xffffffu, (int)(a + (a >> 7)));
                        }
                }
        }
}

static void taskbar_tray_cell(const struct taskbar_view *view, const struct ui_tree address_to t, const struct ui_node address_to n, int index)
{
        const struct ui_node address_to band = &t->node[1], address_to mark = n->first >= 0 ? &t->node[n->first] : null;
        int side = 0;
        const unsigned int *px = mark ? taskbar_tray_items_icon(index, mark->w, &side) : null;

        if (!px || side <= 0 || mark->w <= 0 || mark->h <= 0)
                return;
        int mx = mark->x - band->x, my = mark->y - band->y, mw = mark->w, mh = mark->h;
        if (mx >= band->w || mx + mw <= 0)
                return;
        taskbar_tray_blit(view->pixels, (unsigned long)band->w, band->w, band->h, mx, my, mw, mh, px, side);
        if (taskbar_tray_items_flags(index) & COMPOSITOR_TRAY_ATTENTION)
        {
                struct ui ui;
                taskbar_band_ui(&ui, view, t);
                ui_kit_dot(&ui, mx + mw - (UI_DOT * taskbar_scaled(view->scale) / 100) / 2, my, compositor_ink_role(UI_WARNING) | 0xff000000u);
        }
}

// The hidden icons' arrow: a chevron pointing away from the screen's edge, with a dot while a hidden icon asks to be looked at.
static void taskbar_overflow_cell(const struct taskbar_view *view, const struct ui_tree address_to t, const struct ui_node address_to n, unsigned int ink,
                                  unsigned int ground)
{
        const struct ui_node address_to band = &t->node[1];
        struct ui address_to cell = taskbar_cell(view, band->w, band->h);
        int x = n->x - band->x, y = n->y - band->y;
        static const char back[] = "\xe2\x80\xb9", on[] = "\xe2\x80\xba";

        if (taskbar_vertical(view->position))
                ui_cell_line(cell, x, y, n->w, n->h, view->position == TASKBAR_LEFT ? on : back, ink, ground);
        else
                ui_cell_turned(cell, x, y, n->w, n->h, back, view->position == TASKBAR_TOP ? FONT_TOPS_LEFT : FONT_TOPS_RIGHT, ink, ground);
        if (taskbar_tray_hidden_flags() & COMPOSITOR_TRAY_ATTENTION)
        {
                struct ui ui;
                taskbar_band_ui(&ui, view, t);
                ui_kit_dot(&ui, x + n->w - n->w / 3, y + n->h / 4, compositor_ink_role(UI_WARNING) | 0xff000000u);
        }
}

// The clock: the time, and the date under it while the date is shown.
static void taskbar_clock_cell(const struct taskbar_view *view, const struct ui_tree address_to t, const struct ui_node address_to n, unsigned int ink,
                               unsigned int ground)
{
        int k = n->first;

        if (k >= 0 && taskbar_time_text())
                taskbar_say(view, t, &t->node[k], taskbar_time_text(), ink, ground), k = t->node[k].next;
        if (k >= 0 && taskbar.date_chars > 0)
                taskbar_say(view, t, &t->node[k], taskbar.date_text, window_mix(ground, ink, 200), ground);
}

// The desktop's strip: a hairline at its start, across the middle of the plate.
static void taskbar_desktop_cell(const struct taskbar_view *view, const struct ui_tree address_to t, const struct ui_node address_to n, unsigned int ink)
{
        const struct ui_node address_to band = &t->node[1];
        int m = band->dir, hair = taskbar_scaled(view->scale) / 100 > 1 ? taskbar_scaled(view->scale) / 100 : 1;
        int x = n->x - band->x, y = n->y - band->y, across = m ? n->w : n->h;
        b32 near = language_rtl() && !m;
        struct ui ui;
        struct ui_box line;

        taskbar_band_ui(&ui, view, t);
        if (m)
                line = (struct ui_box){(x + across / 5) * 256, y * 256, (x + across - across / 5) * 256, (y + hair) * 256, 0, 0};
        else
                line = (struct ui_box){(near ? x + n->w - hair : x) * 256, (y + across / 5) * 256, (near ? x + n->w : x + hair) * 256,
                                       (y + across - across / 5) * 256, 0, 0};
        ui_kit_fill(&ui, &line, (ink & 0xffffffu) | 0x30000000u, null);
}

/*
        What shows a task runs, on its side toward the screen's edge: a line along it, long while its window has the keys, or a dot past
        it; in the theme's accent while it has the keys, the warning's while it asks to be looked at, the outline's else. None for a task
        that is only pinned.
*/
static void taskbar_running(struct ui address_to ui, const struct taskbar_view *view, const struct ui_tree address_to t, const struct ui_node address_to n,
                            unsigned int mark)
{
        const struct ui_node address_to band = &t->node[1];
        int kind = taskbar_v(TASKBAR_SPEC_MARK), s = taskbar_scaled(view->scale), m = band->dir;
        int far = view->position == TASKBAR_BOTTOM || view->position == TASKBAR_RIGHT;
        int thick = taskbar_clamp(UI_DOT * s / 200, 1, UI_TREE_FAR), dot = taskbar_clamp(UI_DOT * s * 2 / 300, 1, UI_TREE_FAR);
        int along = kind == 1 ? dot : (mark & COMPOSITOR_TAB_LIT ? 3 : 1) * UI_DOT * s / 100, across = kind == 1 ? dot : thick;
        int x = n->x - band->x, y = n->y - band->y, w = n->w, h = n->h, start = (m ? h : w) / 2 - along / 2;
        int at = far ? (m ? w : h) - 2 * thick : thick;
        unsigned int ink = compositor_ink_role(mark & COMPOSITOR_TAB_ATTENTION ? UI_WARNING : mark & COMPOSITOR_TAB_LIT ? UI_PRIMARY : UI_OUTLINE);
        struct ui_box box;

        if (kind == 2 || along <= 0)
                return;
        if (kind == 1)
        {
                const struct ui_node address_to plate = n->parent >= 0 ? &t->node[n->parent] : band;
                int p0 = m ? plate->x - band->x : plate->y - band->y, p1 = p0 + (m ? plate->w : plate->h);
                int n0 = m ? x : y, n1 = n0 + (m ? w : h), hi = p1 - dot > p0 ? p1 - dot : p0;
                int pos = far ? n1 + (p1 - n1 - dot) / 2 : p0 + (n0 - p0 - dot) / 2;
                at = taskbar_clamp(pos, p0, hi) - n0;
        }
        box = m ? (struct ui_box){(x + at) * 256, (y + start) * 256, (x + at + across) * 256, (y + start + along) * 256, 0, 0}
                : (struct ui_box){(x + start) * 256, (y + at) * 256, (x + start + along) * 256, (y + at + across) * 256, 0, 0};
        box.rx = box.ry = (b32)(across < along ? across : along) * 128;
        ui_kit_fill(ui, &box, ink | 0xff000000u, null);
}

// The count a task's program gives (its unread, its waiting): a badge at the icon's corner, in the warning's ink.
static void taskbar_badge(const struct taskbar_view *view, const struct ui_tree address_to t, const struct ui_node address_to icon, unsigned int count)
{
        const struct ui_node address_to band = &t->node[1];
        char text[8];
        int high = icon->h * 4 / 5, x, y, wide;
        unsigned int ground = compositor_ink_role(UI_WARNING) & 0xffffffu;
        struct ui ui;
        struct ui_box box;

        if (count > 99)
                text[0] = '9', text[1] = '9', text[2] = '+', text[3] = 0;
        else
                text[positive_into_string((string_address)text, (positive)count)] = 0;
        wide = taskbar_text_px(view, text, high) + high / 2;
        wide = wide < high ? high : wide;
        x = icon->x - band->x + icon->w + high / 2 - wide, y = icon->y - band->y - high / 3;
        x = taskbar_clamp(x, 0, band->w - wide), y = taskbar_clamp(y, 0, band->h - high);
        taskbar_band_ui(&ui, view, t);
        box = (struct ui_box){x * 256, y * 256, (x + wide) * 256, (y + high) * 256, high * 128, high * 128};
        ui_kit_fill(&ui, &box, ground | 0xff000000u, null);
        ui_cell_line(taskbar_cell(view, band->w, band->h), x, y, wide, high, text, window_contrast(ground), ground);
}

static inline struct ui_box taskbar_button(const struct taskbar_view *view, const struct ui_tree address_to t, const struct ui_node address_to n)
{
        struct ui_box face = taskbar_face(t, n, 0, 0);
        b32 most = (b32)(n->w < n->h ? n->w : n->h) * 128, radius = (b32)taskbar_px(TASKBAR_SPEC_RADIUS, view->scale) * 256;
        face.rx = face.ry = radius < most ? radius : most;
        return face;
}

/*
        A task: its button (the lit face is under it already), red while its program failed, amber while it asks to be looked at, pressed
        while a hand holds it; the share of its program's progress filled from its start; its icon, and a turn over it while it starts;
        its title; its program's count; and what shows it runs.
*/
static void taskbar_task(const struct taskbar_view *view, const struct ui_tree address_to t, const struct ui_node address_to n, int which,
                         unsigned int ground)
{
        unsigned int mark = view->marks ? view->marks[which] : 0, ink;
        const struct ui_node address_to icon = n->first >= 0 ? &t->node[n->first] : null;
        const struct ui_node address_to label = icon && icon->next >= 0 ? &t->node[icon->next] : null;
        struct ui_box face = taskbar_button(view, t, n);
        struct ui ui;

        taskbar_glass_ui(&ui, view, t, ground);
        if (mark & COMPOSITOR_TAB_FAILED)
        {
                unsigned int err = compositor_ink_role(UI_ERROR);
                ui_kit_fill(&ui, &face, (72u << 24) | (err & 0xffffffu), null), ground = window_mix(ground, err & 0xffffffu, 72);
        }
        else if (mark & COMPOSITOR_TAB_ATTENTION)
        {
                unsigned int warn = compositor_ink_role(UI_WARNING);
                ui_kit_fill(&ui, &face, (56u << 24) | (warn & 0xffffffu), null), ground = window_mix(ground, warn & 0xffffffu, 56);
        }
        else if (taskbar.down_on && which == taskbar.down_tab)
                ground = ui_glass_button(&ui, &face, UI_ONE, null);
        if (mark & COMPOSITOR_TAB_LIT)
        {
                unsigned int full = ui_kit_lit(&ui);
                ground = window_mix(ground, full & 0xffffffu, (full >> 24) + (full >> 31));
        }
        if (view->progress && view->progress[which] >= 0)
        {
                struct ui_box done = face;
                b32 span = taskbar_vertical(view->position) ? face.y1 - face.y0 : face.x1 - face.x0;
                b32 filled = (b32)((long long)span * taskbar_clamp(view->progress[which], 0, 1000) / 1000);
                unsigned int ok = compositor_ink_role(UI_SUCCESS) & 0xffffffu;
                if (taskbar_vertical(view->position))
                        done.y1 = done.y0 + filled;
                else if (language_rtl())
                        done.x0 = done.x1 - filled;
                else
                        done.x1 = done.x0 + filled;
                if (filled > 0)
                        ui_kit_fill(&ui, &done, (66u << 24) | ok, &face);
        }
        ink = mark & COMPOSITOR_TAB_FAILED ? compositor_ink_role(UI_ERROR) : taskbar_ink_on(ground, mark);
        if (taskbar_fits(n, icon))
        {
                taskbar_tab_icon(view, t, icon, which, ink);
                if (mark & COMPOSITOR_TAB_STARTING)
                        taskbar_tab_turning(view, t, icon);
                else if (mark & COMPOSITOR_TAB_FAILED)
                {
                        struct ui eui;
                        int ex, ey, eside;
                        if ((eside = taskbar_in_band(&eui, view, t, icon, &ex, &ey)) > 0)
                                ui_icon(&eui, UI_ICON_REMOVE, ex, ey, eside, 0, compositor_ink_role(UI_ERROR) | 0xff000000u);
                }
                if (view->counts && view->counts[which])
                        taskbar_badge(view, t, icon, view->counts[which]);
        }
        if (taskbar_fits(n, label) && label->w > 0 && label->h > 0 && view->titles && view->titles[which] && view->titles[which][0])
                taskbar_say(view, t, label, view->titles[which], ink, ground);
        if (!taskbar_ghost(view, which))
                taskbar_running(&ui, view, t, n, mark);
}

static int taskbar_cell_state(int slot); // below: a cell's state (its launch waiting, failed)

// The plate: the node of the band's that holds the rest.
static const struct ui_node address_to taskbar_plate_node(const struct ui_tree address_to t)
{
        ui_tree_ready(t);
        int k = t->count > 1 ? t->node[1].first : -1;
        return k >= 0 && t->node[k].id == TASKBAR_TABS + 1 && t->node[k].w > 0 && t->node[k].h > 0 ? &t->node[k] : null;
}

/*
        Draws the plate: the launcher alone when its bit is all redo asks for, its square of the glass and its mark; else the whole plate, the glass over all of it, the lit face where the tab with the keys is (sliding from the one that had
        them), and every button on it. rect is what was drawn, on the output. Answers 0 when nothing was, the glass refused.
*/
static int taskbar_draw(const struct taskbar_view *view, unsigned long redo, taskbar_glass_fn glass, void *context, int *rect)
{
        const struct ui_tree address_to t = taskbar_tree(view);
        const struct ui_node address_to band = &t->node[1], address_to plate = taskbar_plate_node(t);
        struct taskbar_band address_to cur = taskbar_band_cur();
        struct taskbar_lit address_to lit = &cur->lit;
        b32 live = 0;
        int gw;

        if (!view->pixels || !plate || !redo || (unsigned long)band->w * (unsigned long)band->h * 4 > view->band_bytes)
                return 0;
        const struct ui_node address_to only = redo == taskbar_bit(TASKBAR_LAUNCHER) ? taskbar_node(view, TASKBAR_LAUNCHER) : null;
        const struct ui_node address_to whole = only ? only : plate;
        rect[0] = whole->x, rect[1] = whole->y, rect[2] = whole->w, rect[3] = whole->h;
        /* No glass this frame (the card is busy, a frost is refused, a timeout): nothing of the band is written, so the pixels it
           had stay, and nothing is damaged. The stale flag is kept, so the next pass draws it all again (present.c). */
        if (rect[2] <= 0 || rect[3] <= 0 || !(gw = glass(context, rect[0], rect[1], rect[2], rect[3])))
                return 0;
        // The draw paints what the band holds and reads nothing: the battery, the clock's words and the minute are taskbar_tick's.
        if (!only)
                taskbar.stale = 0;
        unsigned int ground = taskbar_glass_tab_clamped(view, rect[0], rect[1], gw, rect[3], band->x, band->y, band->w, whole->x, whole->y, whole->w, whole->h);
        taskbar_lit_to(lit, t, view);
        b64 lit_at = ui_tween_at(&lit->at, &live), lit_length = ui_tween_at(&lit->length, &live), lit_shown = ui_tween_at(&lit->shown, &live);
        if (!only && lit_length > 0 && lit_shown > 0 && lit->row > 0)
        {
                const struct ui_node address_to tab = null;
                struct ui_box face;
                for (int at = 0; view->marks && at < (int)view->count && !tab; at++)
                        if (view->marks[at] & COMPOSITOR_TAB_LIT)
                                tab = ui_tree_find((struct ui_tree address_to)t, at + 1);
                if (tab)
                {
                        struct ui_box slid = taskbar_face(t, tab, lit_at, lit_length);
                        face = taskbar_button(view, t, tab);
                        face.x0 = slid.x0, face.x1 = slid.x1, face.y0 = slid.y0, face.y1 = slid.y1;
                }
                else
                {
                        int inset = taskbar_px(TASKBAR_SPEC_INSET, view->scale), px = plate->x - band->x, py = plate->y - band->y;
                        int span = taskbar_clamp((band->dir ? plate->w : plate->h) - 2 * inset, 1, band->dir ? plate->w : plate->h);
                        int off = ((band->dir ? plate->w : plate->h) - span) / 2;
                        b32 from = (b32)(lit_at >> (UI_Q - 8)), to = (b32)((lit_at + lit_length) >> (UI_Q - 8));
                        face = band->dir ? (struct ui_box){(px + off) * 256, from, (px + off + span) * 256, to, 0, 0}
                                         : (struct ui_box){from, (py + off) * 256, to, (py + off + span) * 256, 0, 0};
                        b32 bw = face.x1 - face.x0, bh = face.y1 - face.y0;
                        b32 most = (bw < bh ? bw : bh) / 2, radius = (b32)taskbar_px(TASKBAR_SPEC_RADIUS, view->scale) * 256;
                        face.rx = face.ry = radius < most ? radius : most;
                }
                if (face.x1 > face.x0 && face.y1 > face.y0)
                {
                        struct ui ui;
                        taskbar_glass_ui(&ui, view, t, ground);
                        ui_glass_button(&ui, &face, lit_shown, null);
                }
        }
        for (int at = plate->first; at >= 0; at = t->node[at].next)
        {
                const struct ui_node address_to n = &t->node[at];
                int which = n->id - 1;
                b32 tray_item = which <= TASKBAR_TRAY_ITEM_BASE && which > TASKBAR_TRAY_ITEM_BASE - TASKBAR_TRAY_ITEM_MAX;
                b32 space_item = which <= TASKBAR_SPACE_BASE || which == TASKBAR_SPACE_ADD;
                unsigned int under = ground, ink;
                struct ui ui;

                if (!n->id || n->w <= 0 || n->h <= 0 || (only && n != only))
                        continue;
                if (which >= 0)
                {
                        taskbar_task(view, t, n, which, ground);
                        continue;
                }
                taskbar_glass_ui(&ui, view, t, ground);
                if ((taskbar.down_on && which == taskbar.down_tab) || (which == TASKBAR_LAUNCHER && view->launcher_lit))
                {
                        struct ui_box face = taskbar_button(view, t, n);
                        under = ui_glass_button(&ui, &face, UI_ONE, null);
                }
                ink = window_contrast(under);
                switch (which)
                {
                case TASKBAR_LAUNCHER:
                {
                        int cstate = taskbar_cell_state(TASKBAR_LAUNCHER);
                        taskbar_launcher_cell(view, t, n, ink);
                        if (cstate == 1)
                                taskbar_tab_turning(view, t, n);
                        else if (cstate == 2)
                                taskbar_ring(view, t, n, under, compositor_ink_role(UI_ERROR), 0xcc000000u);
                        break;
                }
                case TASKBAR_STRIP_BACK: case TASKBAR_STRIP_ON:
                        taskbar_say(view, t, n, (which == TASKBAR_STRIP_BACK) != (band->dir == 0 && language_rtl()) ? "\xe2\x80\xb9" : "\xe2\x80\xba", ink, under);
                        break;
                case TASKBAR_OVERFLOW: taskbar_overflow_cell(view, t, n, ink, under); break;
                case TASKBAR_STATUS: taskbar_status_cell(view, t, n, ink); break;
                case TASKBAR_CLOCK: taskbar_clock_cell(view, t, n, ink, under); break;
                case TASKBAR_DESKTOP: taskbar_desktop_cell(view, t, n, ink); break;
#define TASKBAR_CELL(slot, paint)                                                                                                     \
        case slot:                                                                                                                    \
        {                                                                                                                             \
                int cs = taskbar_cell_state(slot);                                                                                    \
                if (cs == 1)                                                                                                          \
                        taskbar_tab_turning(view, t, n);                                                                              \
                else                                                                                                                  \
                {                                                                                                                     \
                        if (cs == 2)                                                                                                  \
                                taskbar_ring(view, t, n, under, compositor_ink_role(UI_ERROR), 0xcc000000u);                         \
                        paint;                                                                                                        \
                }                                                                                                                     \
                break;                                                                                                                \
        }
                TASKBAR_CELL(TASKBAR_SHARE, taskbar_share_cell(view, t, n))
                TASKBAR_CELL(TASKBAR_KEYBOARD, taskbar_keyboard_cell(view, t, n, ink))
                TASKBAR_CELL(TASKBAR_MIC, taskbar_mic_cell(view, t, n))
#undef TASKBAR_CELL
                default:
                        if (space_item)
                        {
                                char label[12] = {0};
                                if (which == TASKBAR_SPACE_ADD)
                                        label[0] = '+';
                                else
                                {
                                        int idx = TASKBAR_SPACE_BASE - which;
                                        if (idx == taskbar_spaces_active())
                                        {
                                                struct ui_box face = taskbar_button(view, t, n);
                                                under = ui_glass_button(&ui, &face, UI_ONE, null), ink = window_contrast(under);
                                        }
                                        if (taskbar_spaces_kind(idx))
                                                label[0] = 'F';
                                        else
                                        {
                                                // Its number, from 1: as many digits as it has.
                                                int digits = 1;

                                                for (unsigned int left = (unsigned int)idx + 1; left >= 10; left /= 10)
                                                        digits++;
                                                for (unsigned int left = (unsigned int)idx + 1, at = (unsigned int)digits; at--; left /= 10)
                                                        label[at] = (char)('0' + left % 10);
                                        }
                                }
                                taskbar_say(view, t, n, label, ink, under);
                        }
                        else if (tray_item)
                                taskbar_tray_cell(view, t, n, TASKBAR_TRAY_ITEM_BASE - which);
                }
        }
        return 1;
}

/* Clock tick, sizing, and settings setters/getters. */
static int taskbar_tick(void)
{
        unsigned int now = taskbar_minute_now(), language_now = compositor.table ? compositor.table->language : 0;

        if (now == taskbar.minute && language_now == taskbar.language)
                return 0;
        taskbar.language = language_now, taskbar.minute = now;
        taskbar_battery_refresh();
        taskbar_clock_render();
        return 1;
}

static void taskbar_changed(void) { taskbar.stale = 1; }
static int taskbar_stale(void) { return taskbar.stale; }
static unsigned int taskbar_position(void) { return taskbar.mobile ? TASKBAR_TOP : taskbar.position; }
static void taskbar_position_default(unsigned int pos) { taskbar.position_default = taskbar.position = pos; }
static int taskbar_display_all(void) { return taskbar.all; }
static void taskbar_text_set(int edge) { taskbar.edge = edge != 0, taskbar.stale = 1; }
static void taskbar_launcher_set(int on) { taskbar.launcher = on != 0, taskbar.stale = 1; }
static int taskbar_launcher_on(void) { return taskbar.launcher; }
static void taskbar_scenes_set(int on) { taskbar.scenes = on != 0, taskbar.stale = 1; }
static int taskbar_scenes_on(void) { return taskbar.scenes; }
static void taskbar_hide_set(int on) { taskbar.hide_fullscreen = on != 0; }
// Mobile mode's status bar on or off (the compositor's mobile.c), at least least device pixels thick: a cutout's depth at the top.
static void taskbar_mobile_set(int on, int least)
{
        least = on && least > 0 ? least : 0;
        if ((on != 0) != (taskbar.mobile != 0) || least != taskbar.least)
                taskbar.mobile = on != 0, taskbar.least = least, taskbar.stale = 1;
}
static void taskbar_scale_set(int p) { taskbar.scale = p >= TASKBAR_SCALE_LEAST && p <= TASKBAR_SCALE_MOST ? p : TASKBAR_SCALE_STANDARD, taskbar.stale = 1; }
static void taskbar_padding_set(int p) { taskbar.padding = p >= 0 && p <= TASKBAR_PADDING_MOST ? p : TASKBAR_PADDING_STANDARD, taskbar.stale = 1; }
static const char *taskbar_clock_other(void) { return taskbar.clock_12h ? "24h" : "12h"; }
static void taskbar_clock_turn(void) { taskbar.clock_12h = !taskbar.clock_12h, taskbar.stale = 1; }

/*
        The layout (TASKBAR_LAYOUT_*) and the values the person set of their own over it: a bit of owned for each, its value in own. A
        layout that is none is the band; a value is taken as it is (the rows hold each in its range).
*/
static void taskbar_layout_set(int layout, unsigned int owned, const int own[TASKBAR_SPECS])
{
        taskbar.layout = layout >= 0 && layout < TASKBAR_LAYOUTS ? layout : TASKBAR_LAYOUT_BAND;
        taskbar.owned = owned & ((1u << TASKBAR_SPECS) - 1);
        for (int k = 0; k < TASKBAR_SPECS; k++)
                taskbar.own[k] = taskbar.owned >> k & 1 ? (own[k] < 0 ? 0 : own[k]) : 0;
        taskbar.stale = 1;
}

static void taskbar_bytes(int width, int height, int scale, unsigned long *band, unsigned long *glass)
{
        int px = (scale + 99) / 100, thick = taskbar_thick(scale);
        int across = COMPOSITOR_GLASS_ACROSS * px, down = COMPOSITOR_GLASS_DOWN * px;
        long wide = (long)(width + 2 * across) * (long)(thick + 2 * down), tall = (long)(thick + 2 * across) * (long)(height + 2 * down);
        *band = (unsigned long)(width > height ? width : height) * (unsigned long)thick * 4;
        *glass = (unsigned long)(wide > tall ? wide : tall) * 4;
}

static void taskbar_settings_set(const char *position, const char *display, const char *tune)
{
        static const struct { const char *word; unsigned int pos; } edges[4] = {{"bottom", TASKBAR_BOTTOM}, {"top", TASKBAR_TOP}, {"left", TASKBAR_LEFT}, {"right", TASKBAR_RIGHT}};
        unsigned int want = taskbar.position_default;
        const char *val = taskbar_line_value(tune, "battery", ' ');
        int len = 0;

        for (int i = 0; i < 4; i++)
                if (string_equals((string_address)position, (string_address)edges[i].word))
                        want = edges[i].pos;
        taskbar.position = want, taskbar.all = string_equals((string_address)display, (string_address) "all");
        while (val && val[len] && val[len] != '\n' && len < (int)sizeof(taskbar.battery) - 1)
                taskbar.battery[len] = val[len], len++;
        taskbar.battery[len] = 0;
        taskbar_battery_refresh(), taskbar_pins_read(), taskbar.stale = 1;
}

static int taskbar_volume_set(int present, int percent, int muted, int flash)
{
        present = present != 0, muted = muted != 0, flash = flash != 0, percent = taskbar_clamp(percent, 0, 100);
        int changed = present != taskbar.volume_item || (present && (percent != taskbar.volume_percent || muted != taskbar.volume_muted || flash != taskbar.volume_flash));
        taskbar.volume_item = present, taskbar.volume_percent = percent, taskbar.volume_muted = muted, taskbar.volume_flash = flash;
        return taskbar.stale |= changed, changed;
}

static int taskbar_mic_set(int present, int muted)
{
        present = present != 0, muted = muted != 0;
        int changed = present != taskbar.mic_item || (present && muted != taskbar.mic_muted);
        taskbar.mic_item = present, taskbar.mic_muted = muted;
        return taskbar.stale |= changed, changed;
}

// The share cell there or not: while a share is asked, picked or live (compositor_cast_look).
static int taskbar_share_set(int present)
{
        int changed = (present != 0) != taskbar.share_item;
        taskbar.share_item = present != 0;
        return taskbar.stale |= changed, changed;
}

// The keyboard cell there or not: while the keyboard on the screen can be asked for by touch or a controller (compositor_osk_sync).
static int taskbar_keyboard_set(int present)
{
        int changed = (present != 0) != taskbar.keyboard_item;
        taskbar.keyboard_item = present != 0;
        return taskbar.stale |= changed, changed;
}

static int taskbar_notices_set(int present, unsigned int severity)
{
        present = present != 0;
        severity = present && severity == WINDOWS_ISSUE_ERROR ? WINDOWS_ISSUE_ERROR : present ? WINDOWS_ISSUE_WARNING : 0;
        int changed = present != taskbar.notices_item || severity != taskbar.notices_severity;
        taskbar.notices_item = present, taskbar.notices_severity = severity;
        return taskbar.stale |= changed, changed;
}

/* Pins, the launcher's and the tabs' context menus, and popup menu plumbing. */
struct taskbar_pin
{
        char app[WINDOWS_APP_ID], key[WINDOWS_APP_ID], title[TASKBAR_PIN_TITLE];
        unsigned short count, at[SETTING_PINS_WORDS];
        char text[SETTING_PINS_MOST + SETTING_PINS_WORDS];
};

static struct
{
        struct ui ui;
        struct ui_popmenu menu;
        int open, x, y, width, height;
        b32 dirty;
        int row;
        unsigned int pid;
        char stop[96];
        struct taskbar_pin pin;
} taskbar_menu;

#ifdef COMPOSITOR_ROWS
// A tray item's menu or the hidden icons (below, taskbar_tray_menu_open and taskbar_tray_grid_open), while this menu is one of them.
static struct
{
        char label[UI_MENU_ITEMS][TRAY_LABEL];
        int row[UI_MENU_ITEMS];             // the dbusmenu id of the item's row a spec is
        unsigned int flags[UI_MENU_ITEMS];  // and its TRAY_ROW_*
        int from, rows;                     // the item's rows are the specs from to rows (their ids TASKBAR_MENU_TRAY + k); 0 the row back's label
        int grid, cells, across, side, cell, pad, hot, held, button;
} taskbar_tray_menu;
#endif

/* The kit's theme is one state for the whole process: the menu takes the table's theme for its own draw, and the theme it
   found is put back after, so the windows drawn after it in the pass keep theirs. */
static fn taskbar_menu_ui(const struct taskbar_view *view, unsigned int address_to pixels, unsigned long pitch)
{
        struct ui address_to ui = &taskbar_menu.ui;
        struct windows address_to table = compositor.table;
        unsigned int themed = table && table->themed;
        unsigned int address_to scratch = ui->scratch;
        int sw = ui->scratch_width, ss = ui->scratch_scale;

        ui_kit_theme(themed ? table->theme : UI_THEME_LIGHT, themed ? table->accent : UI_ACCENT_STANDARD, 1);
        memory_zero(ui, sizeof(*ui));
        ui->engine = view->engine, ui->regular = view->face, ui->bold = view->bold ? view->bold : view->face;
        ui->scale = taskbar_scaled(view->scale), ui->opaque = 1;
        ui->pixels = pixels, ui->pitch = pitch, ui->width = taskbar_menu.width;
        ui->height = ui->bottom = taskbar_menu.height;
        ui_inks(ui, compositor_tab_target(0) & 0xffffffu);
        ui->scratch = scratch, ui->scratch_width = sw, ui->scratch_scale = ss;
        if (pixels)
                ui_scratch_fit(ui, (unsigned int)taskbar_menu.width);
}

static int taskbar_menu_begin(const struct taskbar_view *view, int slot, int row, unsigned int pid, int rect[4])
{
        if (!view->engine || !view->face || !taskbar_anchor(view, slot, &rect[0], &rect[1], &rect[2], &rect[3]))
                return 0;
        taskbar_menu.row = row, taskbar_menu.pid = pid;
        memory_zero(&taskbar_menu.menu, sizeof(taskbar_menu.menu));
        taskbar_menu.menu.hot = -1;
        return 1;
}

// The menu's items laid out in the view's face and scale, at most half its height: its width and height; 0 with nothing to show.
static int taskbar_menu_size(const struct taskbar_view *view, const struct ui_menu_spec *specs, int count)
{
        struct ui_card_theme theme;

#ifdef COMPOSITOR_ROWS
        taskbar_tray_menu.grid = 0; // a menu of rows, whoever's it is
#endif
        ui_popmenu_build(&taskbar_menu.menu, specs, count);
        taskbar_menu.width = taskbar_menu.height = 1;
        ui_kit_theme_keep(&theme);
        taskbar_menu_ui(view, null, (unsigned long)taskbar_menu.width);
        ui_popmenu_size(&taskbar_menu.ui, &taskbar_menu.menu, view->height / 2);
        ui_kit_theme_give(&theme);
        taskbar_menu.width = taskbar_menu.menu.width, taskbar_menu.height = taskbar_menu.menu.height;
        return taskbar_menu.width > 0 && taskbar_menu.height > 0;
}

static int taskbar_menu_build(const struct taskbar_view *view, const int rect[4], const struct ui_menu_spec *specs, int count)
{
        if (!taskbar_menu_size(view, specs, count))
                return 0;
        int gap = taskbar_scaled(view->scale) * 6 / 100;
        struct ui_anchor anchor = {.anchored = true, .button = {rect[0] - gap, rect[1] - gap, rect[2] + 2 * gap, rect[3] + 2 * gap},
                                   .screen = {view->x, view->y, view->width, view->height}, .edge = (unsigned int)view->position};
        ui_anchor_beside(&anchor, taskbar_menu.width, taskbar_menu.height, &taskbar_menu.x, &taskbar_menu.y);
        return taskbar_menu.open = 1, taskbar_menu.dirty = 1, 1;
}

static int taskbar_menu_open(const struct taskbar_view *view)
{
        int rect[4];
        const char *meridiem = null;
        tm broken;

        if (!taskbar_menu_begin(view, TASKBAR_LAUNCHER, -1, 0, rect))
                return 0;
        if (taskbar.clock_12h && taskbar_broken_time(taskbar.moon_at, &broken))
                meridiem = broken.tm_hour < 12 ? WORDS(tray_am) : WORDS(tray_pm);
        const struct ui_menu_spec specs[] = {
            {meridiem, null, UI_MENU_HEADER, 0, !meridiem},
            {WORDS(tray_settings), null, 0, TASKBAR_MENU_SETTINGS, false},
            {null, null, UI_MENU_SEPARATOR, 0, false},
            {taskbar.clock_12h ? WORDS(tray_clock_24h) : WORDS(tray_clock_12h), null, 0, TASKBAR_MENU_CLOCK, false}};
        return taskbar_menu_build(view, rect, specs, (int)(sizeof(specs) / sizeof(specs[0])));
}

/*
        The desktop's menu, at the point x, y of a screen (its rectangle): its top left at the point, or reading from the right its top
        right, and turned back over the point at an edge it would pass (above it at the foot, to its other side at the end), as a menu
        opened under the hand is. Change wallpaper, then Settings, then New shortcut (a shortcut on the desktop to what Files' picker is
        given). touch: opened by a finger's long press, its rows a finger's height.
*/
static int taskbar_desk_menu_place(const struct taskbar_view *view, const struct ui_menu_spec *specs, int count, int x, int y, const int screen[4], int touch)
{
        int left = screen[0], width = screen[2], at[4] = {x, y, 0, 0};

        if (!view->engine || !view->face || width <= 0 || screen[3] <= 0)
                return 0;
        taskbar_menu.row = -1, taskbar_menu.pid = 0;
        memory_zero(&taskbar_menu.menu, sizeof(taskbar_menu.menu));
        taskbar_menu.menu.hot = -1, taskbar_menu.menu.touch = touch != 0;
        if (!taskbar_menu_size(view, specs, count))
                return 0;
        // Reading from the right the screen is placed in mirror, so the menu goes the other way from the point and turns back the same.
        at[0] = ui_rtl() ? 2 * left + width - x : x;
        ui_anchor_place(UI_BELOW, UI_FLIP_SIDE | UI_FLIP_CROSS, at, screen, taskbar_menu.width, taskbar_menu.height, &taskbar_menu.x, &taskbar_menu.y);
        if (ui_rtl())
                taskbar_menu.x = 2 * left + width - taskbar_menu.x - taskbar_menu.width;
        return taskbar_menu.open = 1, taskbar_menu.dirty = 1, 1;
}

static int taskbar_desk_menu_open(const struct taskbar_view *view, int x, int y, const int screen[4], int touch)
{
        const struct ui_menu_spec specs[] = {{WORDS(icons_new_shortcut), null, UI_MENU_ICON, TASKBAR_MENU_SHORTCUT, false, UI_ICON_PLUS},
                                             {null, null, UI_MENU_SEPARATOR, 0, false},
                                             {WORDS(wallpaper_change), null, UI_MENU_ICON, TASKBAR_MENU_WALLPAPER, false, UI_ICON_BRUSH},
                                             {WORDS(tray_settings), null, UI_MENU_ICON, TASKBAR_MENU_SETTINGS, false, UI_ICON_SETTINGS}};
        return taskbar_desk_menu_place(view, specs, (int)(sizeof(specs) / sizeof(specs[0])), x, y, screen, touch);
}

static int taskbar_icon_menu_open(const struct taskbar_view *view, int x, int y, const int screen[4], int touch, int is_drive, int can_open)
{
        struct ui_menu_spec specs[6];
        int count = 0;

        if (can_open)
                specs[count++] = (struct ui_menu_spec){WORDS(icons_open), null, UI_MENU_ICON, TASKBAR_MENU_ICON_OPEN, false, UI_ICON_FILES};
        if (is_drive)
                specs[count++] = (struct ui_menu_spec){WORDS(icons_eject), null, UI_MENU_ICON, TASKBAR_MENU_ICON_EJECT, false, UI_ICON_EJECT};
        else
                specs[count++] = (struct ui_menu_spec){WORDS(icons_remove), null, UI_MENU_ICON, TASKBAR_MENU_ICON_REMOVE, false, UI_ICON_REMOVE};
        specs[count++] = (struct ui_menu_spec){null, null, UI_MENU_SEPARATOR, 0, false};
        specs[count++] = (struct ui_menu_spec){WORDS(icons_new_shortcut), null, UI_MENU_ICON, TASKBAR_MENU_SHORTCUT, false, UI_ICON_PLUS};
        return taskbar_desk_menu_place(view, specs, count, x, y, screen, touch);
}

#ifdef COMPOSITOR_ROWS
/*
        The tray's menus (compositor/tray.c opens them; this one menu of the band's shows them). An item's menu is a level of its rows at
        a time, as the bus wrote them (src/dbus/tray.c, depth first): the rows under the row parent (0: its own), in a submenu a row back
        to the level above first, at the top the person's row last, Hide icon for an item on the panel or Show on taskbar for a hidden
        one. Its labels and each row's dbusmenu id are kept here while it is up; a level longer than the kit's menu holds is cut there.

        The hidden icons are the same menu as a grid: a cell an item, its picture at the panel's side, in lines of as many cells as make
        it square, wider while it would be taller than half the screen. A press of a cell is its item's, with its button.
*/
static int taskbar_tray_menu_open(const struct taskbar_view *view, const int rect[4], const unsigned char *rows, unsigned long bytes, int parent, int hidden)
{
        struct ui_menu_spec specs[UI_MENU_ITEMS];
        const unsigned char *walk = rows, *limit = rows + bytes, *first = rows;
        struct tray_row row;
        const char *label;
        int count = 0, room = UI_MENU_ITEMS - 2, level = 0, answer = 1, k = 0;

        if (!view->engine || !view->face)
                return 0;
        memory_zero(&taskbar_tray_menu, sizeof taskbar_tray_menu);
        while (parent && rows && tray_row_read(&walk, limit, &row, &label))
                if (row.id == parent && (row.flags & TRAY_ROW_SUBMENU))
                {
                        string_copy_bounded((p8 *)taskbar_tray_menu.label[0], (string_address)label, TRAY_LABEL);
                        specs[count++] = (struct ui_menu_spec){taskbar_tray_menu.label[0], null, UI_MENU_ICON | UI_MENU_LITERAL, TASKBAR_MENU_TRAY_BACK, false, UI_ICON_BACK};
                        specs[count++] = (struct ui_menu_spec){null, null, UI_MENU_SEPARATOR, 0, false};
                        level = row.depth + 1, first = walk, k = 1;
                        break;
                }
        if (parent && !level) // the row is gone from its menu: its own rows instead
                parent = 0, answer = 2;
        walk = first;
        while (rows && count < room && tray_row_read(&walk, limit, &row, &label))
        {
                p32 flags = UI_MENU_LITERAL;

                if (row.depth < level)
                        break;
                if (row.depth != level)
                        continue;
                flags |= (row.flags & TRAY_ROW_SEPARATOR ? UI_MENU_SEPARATOR : 0) | (row.flags & TRAY_ROW_DISABLED ? UI_MENU_DISABLED : 0) |
                         (row.flags & TRAY_ROW_CHECK ? UI_MENU_CHECK : 0) | (row.flags & TRAY_ROW_RADIO ? UI_MENU_RADIO : 0) |
                         (row.flags & TRAY_ROW_ON ? UI_MENU_ON : 0) | (row.flags & TRAY_ROW_SUBMENU ? UI_MENU_SUBMENU : 0);
                string_copy_bounded((p8 *)taskbar_tray_menu.label[k], (string_address)label, TRAY_LABEL);
                taskbar_tray_menu.row[k] = row.id, taskbar_tray_menu.flags[k] = row.flags;
                specs[count++] = (struct ui_menu_spec){taskbar_tray_menu.label[k], null, flags, TASKBAR_MENU_TRAY + k, false};
                k++;
        }
        taskbar_tray_menu.from = parent ? 1 : 0, taskbar_tray_menu.rows = k;
        if (!parent)
        {
                specs[count++] = (struct ui_menu_spec){null, null, UI_MENU_SEPARATOR, 0, false};
                specs[count++] = (struct ui_menu_spec){hidden ? WORDS(tray_icon_show) : WORDS(tray_icon_hide), null, 0, TASKBAR_MENU_TRAY_PLACE, false};
        }
        taskbar_menu.row = -1, taskbar_menu.pid = 0;
        memory_zero(&taskbar_menu.menu, sizeof(taskbar_menu.menu));
        taskbar_menu.menu.hot = -1;
        return taskbar_menu_build(view, rect, specs, count) ? answer : 0;
}

// The row of the item's a chosen id is (TASKBAR_MENU_TRAY + k): its dbusmenu id and its TRAY_ROW_*; 0 for an id that is none.
static int taskbar_tray_menu_row(int id, int *row, unsigned int *flags)
{
        int k = id - TASKBAR_MENU_TRAY;

        if (!taskbar_menu.open || taskbar_tray_menu.grid || k < taskbar_tray_menu.from || k >= taskbar_tray_menu.rows)
                return 0;
        *row = taskbar_tray_menu.row[k], *flags = taskbar_tray_menu.flags[k];
        return 1;
}

// A cell of the hidden icons in the menu's own pixels (in the order a line is read).
static void taskbar_tray_grid_box(int cell, int box[4])
{
        int size = taskbar_tray_menu.cell, across = taskbar_tray_menu.across > 0 ? taskbar_tray_menu.across : 1;

        box[0] = taskbar_tray_menu.pad + cell % across * size, box[1] = taskbar_tray_menu.pad + cell / across * size, box[2] = box[3] = size;
        if (ui_rtl())
                box[0] = taskbar_menu.width - box[0] - size;
}

static int taskbar_tray_grid_open(const struct taskbar_view *view, const int rect[4], int count)
{
        int scale = taskbar_scaled(view->scale), across = 1, gap = scale * 6 / 100;

        if (!view->engine || !view->face || count <= 0)
                return 0;
        memory_zero(&taskbar_tray_menu, sizeof taskbar_tray_menu);
        taskbar_tray_menu.side = TASKBAR_TRAY_ITEM_PX * scale / 100 > 0 ? TASKBAR_TRAY_ITEM_PX * scale / 100 : 1;
        taskbar_tray_menu.pad = 8 * scale / 100 > 0 ? 8 * scale / 100 : 1;
        taskbar_tray_menu.cell = taskbar_tray_menu.side + 2 * taskbar_tray_menu.pad;
        while (across < count && (long)across * across < count)
                across++;
        while (across < count && (long)((count + across - 1) / across) * taskbar_tray_menu.cell > view->height / 2 && (long)across * taskbar_tray_menu.cell < view->width)
                across++;
        taskbar_tray_menu.grid = 1, taskbar_tray_menu.cells = count, taskbar_tray_menu.across = across, taskbar_tray_menu.hot = taskbar_tray_menu.held = -1;
        taskbar_menu.row = -1, taskbar_menu.pid = 0;
        memory_zero(&taskbar_menu.menu, sizeof(taskbar_menu.menu));
        taskbar_menu.menu.hot = -1;
        taskbar_menu.width = across * taskbar_tray_menu.cell + 2 * taskbar_tray_menu.pad;
        taskbar_menu.height = (count + across - 1) / across * taskbar_tray_menu.cell + 2 * taskbar_tray_menu.pad;
        struct ui_anchor anchor = {.anchored = true, .button = {rect[0] - gap, rect[1] - gap, rect[2] + 2 * gap, rect[3] + 2 * gap},
                                   .screen = {view->x, view->y, view->width, view->height}, .edge = (unsigned int)view->position};
        ui_anchor_beside(&anchor, taskbar_menu.width, taskbar_menu.height, &taskbar_menu.x, &taskbar_menu.y);
        return taskbar_menu.open = 1, taskbar_menu.dirty = 1, 1;
}

// The hidden icons' cell under a point of the desktop, or -1.
static int taskbar_tray_grid_at(int x, int y)
{
        int box[4];

        for (int cell = 0; taskbar_menu.open && taskbar_tray_menu.grid && cell < taskbar_tray_menu.cells; cell++)
        {
                taskbar_tray_grid_box(cell, box);
                if (x - taskbar_menu.x >= box[0] && x - taskbar_menu.x < box[0] + box[2] && y - taskbar_menu.y >= box[1] && y - taskbar_menu.y < box[1] + box[3])
                        return cell;
        }
        return -1;
}

// A cell's rectangle on the desktop: 1, or 0 when the hidden icons are not up or have no such cell.
static int taskbar_tray_grid_cell(int cell, int rect[4])
{
        if (!taskbar_menu.open || !taskbar_tray_menu.grid || cell < 0 || cell >= taskbar_tray_menu.cells)
                return 0;
        taskbar_tray_grid_box(cell, rect);
        rect[0] += taskbar_menu.x, rect[1] += taskbar_menu.y;
        return 1;
}

// The hidden icons drawn: the ground, the cell under the hand lit, each item's picture, and its dot while it asks to be looked at.
static void taskbar_tray_grid_draw(const struct taskbar_view *view, unsigned int address_to pixels, unsigned long pitch)
{
        struct ui_card_theme theme;
        struct ui address_to ui = &taskbar_menu.ui;
        int box[4], side = taskbar_tray_menu.side, pad = taskbar_tray_menu.pad, dot = UI_DOT * taskbar_scaled(view->scale) / 100;

        ui_kit_theme_keep(&theme);
        taskbar_menu_ui(view, pixels, pitch);
        ui_clear(ui);
        for (int cell = 0; cell < taskbar_tray_menu.cells; cell++)
        {
                int got = 0;
                const unsigned int *picture = compositor_tray_hidden_icon(cell, side, &got);

                taskbar_tray_grid_box(cell, box);
                if (cell == taskbar_tray_menu.hot)
                        ui_round(ui, box[0], box[1], box[2], box[3], ui_px(ui, UI_RADIUS), ui_premultiplied(ui_kit_lit(ui), UI_FULL));
                if (picture && got > 0)
                        taskbar_tray_blit(pixels, pitch, taskbar_menu.width, taskbar_menu.height, box[0] + pad, box[1] + pad, side, side, picture, got);
                if (compositor_tray_hidden_flag(cell) & COMPOSITOR_TRAY_ATTENTION)
                        ui_kit_dot(ui, box[0] + box[2] - pad - dot / 2, box[1] + pad / 2, compositor_ink_role(UI_WARNING) | 0xff000000u);
        }
        ui_kit_theme_give(&theme);
        taskbar_menu.dirty = 0;
}

// The hand and the keys on the hidden icons: a press let go on the cell it went down on is that cell's (its id), Escape puts them away.
static int taskbar_tray_grid_hand(unsigned int type, unsigned int flags, int a, int x, int y)
{
        int cell = taskbar_tray_grid_at(x, y), was = taskbar_tray_menu.hot, held = taskbar_tray_menu.held, across = taskbar_tray_menu.across;

        if (type == WINDOW_EVENT_MOTION)
        {
                if (cell != was)
                        taskbar_tray_menu.hot = cell, taskbar_menu.dirty = 1;
                return 0;
        }
        if (type == WINDOW_EVENT_BUTTON && a >= UI_POINTER_LEFT && a <= UI_POINTER_MIDDLE)
        {
                if (flags & WINDOW_KEY_DOWN)
                {
                        if (held != cell || was != cell)
                                taskbar_menu.dirty = 1;
                        return taskbar_tray_menu.held = cell, taskbar_tray_menu.button = a, taskbar_tray_menu.hot = cell, 0;
                }
                if (held >= 0)
                        taskbar_menu.dirty = 1;
                taskbar_tray_menu.held = -1;
                if (cell < 0 || cell != held || a != taskbar_tray_menu.button || (flags & WINDOW_KEY_CANCEL))
                        return 0;
                return TASKBAR_MENU_TRAY_CELL + 4 * cell + (a == UI_POINTER_LEFT ? 1 : a == UI_POINTER_MIDDLE ? 2 : 3);
        }
        if (type != WINDOW_EVENT_KEY || !(flags & WINDOW_KEY_DOWN))
                return 0;
        if (a == 1)
                return -1;
        if ((a == 28 || a == 96 || a == 57) && was >= 0)
                return TASKBAR_MENU_TRAY_CELL + 4 * was + 1;
        if (a == 105 || a == 106 || a == 103 || a == 108 || a == 102 || a == 107)
        {
                int step = a == 103 ? -across : a == 108 ? across : (a == 105) != (ui_rtl() != 0) ? -1 : 1;
                int next = was < 0 ? 0 : a == 102 ? 0 : a == 107 ? taskbar_tray_menu.cells - 1 : was + step;

                next = next < 0 ? 0 : next >= taskbar_tray_menu.cells ? taskbar_tray_menu.cells - 1 : next;
                if (next != was)
                        taskbar_tray_menu.hot = next, taskbar_menu.dirty = 1;
        }
        return 0;
}
#endif

static fn taskbar_menu_draw(const struct taskbar_view *view, unsigned int address_to pixels, unsigned long pitch)
{
#ifdef COMPOSITOR_ROWS
        if (taskbar_tray_menu.grid)
                return taskbar_tray_grid_draw(view, pixels, pitch);
#endif
        struct ui_card_theme theme;

        ui_kit_theme_keep(&theme);
        taskbar_menu_ui(view, pixels, pitch);
        ui_clear(&taskbar_menu.ui);
        ui_kit.now = (b64)ui_kit_clock();
        ui_popmenu_draw(&taskbar_menu.ui, &taskbar_menu.menu);
        ui_kit_theme_give(&theme);
        taskbar_menu.dirty = taskbar_menu.menu.moving;
}

static int taskbar_menu_hand(unsigned int type, unsigned int flags, int a, int b, int x, int y)
{
        if (!taskbar_menu.open)
                return -1;
#ifdef COMPOSITOR_ROWS
        if (taskbar_tray_menu.grid)
                return taskbar_tray_grid_hand(type, flags, a, x, y);
#endif
        struct ui_popmenu *m = &taskbar_menu.menu;
        ui_tree_ready(&m->tree);
        int hot = m->hot, offset = m->tree.node[0].offset, hover = m->scroll.hover, held = m->scroll.held, down = m->press.down;
        struct window_event event = {type, flags, a, b, 0};
        ui_kit.now = (b64)ui_kit_clock();
        int answer = ui_popmenu_event(&taskbar_menu.ui, m, &event, x - taskbar_menu.x, y - taskbar_menu.y);
        if (m->hot != hot || m->tree.node[0].offset != offset || m->scroll.hover != hover || m->scroll.held != held ||
            m->press.down != down || type == WINDOW_EVENT_BUTTON || answer != UI_MENU_NOTHING)
                taskbar_menu.dirty = 1;
        // A submenu's row chosen (the kit says it is to open): its own id, for its owner to open it (a tray item's menu, a level at a time).
        if (answer == UI_MENU_OPEN && m->hot >= 0 && m->hot < m->count)
                answer = m->items[m->hot].id;
        return answer == UI_MENU_GONE ? -1 : answer > 0 ? answer : 0;
}

static int taskbar_menu_rect(int r[4]) { r[0] = taskbar_menu.x, r[1] = taskbar_menu.y, r[2] = taskbar_menu.width, r[3] = taskbar_menu.height; return taskbar_menu.open && r[2] > 0 && r[3] > 0; }
static int taskbar_menu_redraw(void) { return taskbar_menu.dirty; }
static void taskbar_menu_shut(void) { taskbar_menu.open = 0; }

/* The Scenes overview's title of the window under the hand (declared in ui.c, drawn by compositor/scenes.c): the title in the band's face,
   centred and fitted (its ellipsis past width), on the ground, height high, into pixels whose pitch is width. Answers the width of the
   plate that holds it (the title's and half the height each side, width at the most), which the overview draws round at half its height;
   0 with no face or no title. */
static int taskbar_scenes_title(const struct taskbar_view *view, unsigned int *pixels, unsigned long pitch, int width, int height, const char *title, unsigned int ink,
                                unsigned int ground)
{
        struct ui ui;
        const font_face *faces[1];
        int plate, pad = height / 2;

        if (!pixels || width <= 0 || height <= 0 || !title || !title[0] || !view->engine || !view->face)
                return 0;
        faces[0] = view->face;
        plate = (int)(font_extent(view->engine, faces, 1, (const p8 address_to)title, string_length((string_address)title), (p32)(height * 11 / 20) << 6, 0) >> 16) +
                2 * pad;
        plate = plate > width ? width : plate;
        memory_zero(&ui, sizeof(ui));
        ui.pixels = pixels, ui.pitch = pitch, ui.width = plate, ui.height = height, ui.bottom = height;
        ui.scale = view->scale, ui.engine = view->engine, ui.regular = view->face;
        ui_fill(&ui, 0, 0, plate, height, 0xff000000u | ground);
        ui_cell_line(&ui, pad, 0, plate - 2 * pad, height, title, 0xff000000u | ink, 0xff000000u | ground);
        return plate;
}

/* Force stop: process-tree discovery and SIGSTOP/SIGKILL sweep. */
#define TASKBAR_PROC_MOST 8192
enum
{
        TASKBAR_PROC_PLAIN = 0u, TASKBAR_PROC_DESKTOP, TASKBAR_PROC_SYSTEM, TASKBAR_PROC_LAUNCHER, TASKBAR_PROC_LAUNCHER_HELPER, TASKBAR_PROC_REAPER,
        TASKBAR_WIN_SAME = 1u, TASKBAR_WIN_FOREIGN = 2u, TASKBAR_SIGKILL = 9u, TASKBAR_SIGSTOP = 19u
};

struct taskbar_proc { int pid, ppid; unsigned int kind; };

static const char *taskbar_proc_root = "/proc";
static struct taskbar_proc taskbar_procs[TASKBAR_PROC_MOST];
static int taskbar_stop_members[TASKBAR_PROC_MOST];

static void taskbar_signal_send(int pid, unsigned int sig) { if (pid > 2) compositor_call(syscall(kill), (positive)pid, sig, 0, 0, 0, 0); }
static void (*taskbar_signal)(int pid, unsigned int signal) = taskbar_signal_send;

static unsigned int taskbar_proc_kind(int self, int pid, const char *comm)
{
        static const struct { const char *name; unsigned char kind; } known[] = {
            {"init", TASKBAR_PROC_SYSTEM}, {"moonwater", TASKBAR_PROC_SYSTEM}, {"compositor", TASKBAR_PROC_SYSTEM}, {"audio", TASKBAR_PROC_SYSTEM},
            {"sessionbus", TASKBAR_PROC_SYSTEM}, {"bowl", TASKBAR_PROC_SYSTEM}, {"osk", TASKBAR_PROC_SYSTEM}, {"kthreadd", TASKBAR_PROC_SYSTEM},
            {"terminal", TASKBAR_PROC_DESKTOP}, {"settings", TASKBAR_PROC_DESKTOP}, {"launcher", TASKBAR_PROC_DESKTOP}, {"klog", TASKBAR_PROC_DESKTOP},
            {"mixer", TASKBAR_PROC_DESKTOP}, {"notices", TASKBAR_PROC_DESKTOP}, {"files", TASKBAR_PROC_DESKTOP}, {"gallery", TASKBAR_PROC_DESKTOP},
            {"editor", TASKBAR_PROC_DESKTOP}, {"identify", TASKBAR_PROC_DESKTOP}, {"software", TASKBAR_PROC_DESKTOP}, {"signin", TASKBAR_PROC_DESKTOP},
            {"steam", TASKBAR_PROC_LAUNCHER}, {"lutris", TASKBAR_PROC_LAUNCHER}, {"heroic", TASKBAR_PROC_LAUNCHER}, {"bottles", TASKBAR_PROC_LAUNCHER},
            {"prismlauncher", TASKBAR_PROC_LAUNCHER}, {"itch", TASKBAR_PROC_LAUNCHER}, {"legendary", TASKBAR_PROC_LAUNCHER},
            {"steamwebhelper", TASKBAR_PROC_LAUNCHER_HELPER}, {"steamerrorrepor", TASKBAR_PROC_LAUNCHER_HELPER},
            {"reaper", TASKBAR_PROC_REAPER}, {"steam-launch-wr", TASKBAR_PROC_REAPER}, {"pv-bwrap", TASKBAR_PROC_REAPER},
            {"pressure-vessel", TASKBAR_PROC_REAPER}, {"gamescope", TASKBAR_PROC_REAPER}, {"srt-bwrap", TASKBAR_PROC_REAPER}, {"gamemoderun", TASKBAR_PROC_REAPER}};
        static const char x[] = "xwayland";
        int same = 1;

        if (pid <= 2 || pid == self)
                return TASKBAR_PROC_SYSTEM;
        for (int i = 0; same && x[i]; i++)
                same = (comm[i] | 32) == x[i];
        if (same)
                return TASKBAR_PROC_SYSTEM;
        for (int i = 0; i < (int)(sizeof(known) / sizeof(known[0])); i++)
                if (string_equals((string_address)comm, (string_address)known[i].name))
                        return known[i].kind;
        return TASKBAR_PROC_PLAIN;
}

static inline int taskbar_is_launcher(unsigned int k) { return k == TASKBAR_PROC_LAUNCHER || k == TASKBAR_PROC_LAUNCHER_HELPER; }

static int taskbar_proc_at(const struct taskbar_proc *t, int n, int pid)
{
        for (int i = 0; i < n; i++)
                if (t[i].pid == pid)
                        return i;
        return -1;
}

static int taskbar_apps_differ(const char *a, const char *b)
{
        if (!a || !a[0] || !b || !b[0])
                return 0;
        if ((ui_apps_same(a, "steam") || ui_apps_same(a, "steamwebhelper")) && (ui_apps_same(b, "steam") || ui_apps_same(b, "steamwebhelper")))
                return 0;
        return !ui_apps_same(a, b);
}

static int taskbar_pid_in_subtree(const struct taskbar_proc *t, int n, int pid, int root_pid)
{
        for (int at = taskbar_proc_at(t, n, pid), steps = 0; at >= 0 && steps++ < n; at = taskbar_proc_at(t, n, t[at].ppid))
                if (t[at].pid == root_pid)
                        return 1;
        return 0;
}

static unsigned int taskbar_subtree_window_flags(const struct taskbar_proc *t, int n, int sub_pid, int skip_pid, const char *target_app, int target_is_launcher)
{
        unsigned int flags = 0;
        if (!compositor.table || !compositor.showing || !compositor_popup_parent || !compositor.app_id)
                return 0;
        for (int row = 0; row < COMPOSITOR_ROWS; row++)
        {
                if (!compositor.showing[row] || compositor_popup_parent[row] >= 0)
                        continue;
                unsigned int wpid = __atomic_load_n(&compositor.table->pid[row], __ATOMIC_ACQUIRE);
                if (wpid <= 2 || wpid > 0x7fffffffu || !taskbar_pid_in_subtree(t, n, (int)wpid, sub_pid) ||
                    (skip_pid > 0 && taskbar_pid_in_subtree(t, n, (int)wpid, skip_pid)))
                        continue;
                const char *wapp = compositor.app_id[row];
                int wat = taskbar_proc_at(t, n, (int)wpid);
                if (taskbar_apps_differ(wapp, target_app) || (target_is_launcher && (!wapp || !wapp[0]) && wat >= 0 && !taskbar_is_launcher(t[wat].kind)))
                        flags |= TASKBAR_WIN_FOREIGN;
                else if (target_app && target_app[0] && wapp && wapp[0])
                        flags |= TASKBAR_WIN_SAME;
        }
        return flags;
}

static int taskbar_stop_root_for(const struct taskbar_proc *t, int n, int pid, const char *target_app)
{
        int at = taskbar_proc_at(t, n, pid), below = at, steps = 0;
        if (at < 0 || t[at].kind == TASKBAR_PROC_SYSTEM)
                return 0;
        int is_launcher = taskbar_is_launcher(t[at].kind);
        while (steps++ < n)
        {
                int up = taskbar_proc_at(t, n, t[at].ppid);
                if (up < 0 || t[up].kind == TASKBAR_PROC_SYSTEM)
                        break;
                if (t[up].kind == TASKBAR_PROC_DESKTOP)
                {
                        at = below != at ? below : at;
                        break;
                }
                if (!is_launcher && ((t[at].kind == TASKBAR_PROC_REAPER && t[up].kind != TASKBAR_PROC_REAPER) || taskbar_is_launcher(t[up].kind) ||
                                     (target_app && target_app[0] && (taskbar_subtree_window_flags(t, n, t[up].pid, t[at].pid, target_app, 0) & TASKBAR_WIN_FOREIGN))))
                        break;
                below = at, at = up;
        }
        return t[at].pid;
}

static int taskbar_stop_has(const int *members, int count, unsigned int pid)
{
        for (int i = 0; i < count; i++)
                if ((unsigned int)members[i] == pid)
                        return 1;
        return 0;
}

static int taskbar_stop_root(const struct taskbar_proc *t, int n, int pid) { return taskbar_stop_root_for(t, n, pid, null); }

static int taskbar_stop_tree_for(const struct taskbar_proc *t, int n, int root, int target_pid, const char *target_app, int *members, int most)
{
        int root_at = taskbar_proc_at(t, n, root), count = 0, grown = 1;
        if (root_at < 0 || t[root_at].kind == TASKBAR_PROC_SYSTEM || most <= 0)
                return 0;
        int target_at = target_pid > 0 ? taskbar_proc_at(t, n, target_pid) : root_at;
        int root_is_reaper = t[root_at].kind == TASKBAR_PROC_REAPER;
        int target_is_launcher = taskbar_is_launcher(t[root_at].kind) || (target_at >= 0 && taskbar_is_launcher(t[target_at].kind));

        members[count++] = root;
        while (grown)
        {
                grown = 0;
                for (int at = 0; at < n && count < most; at++)
                {
                        if (t[at].kind == TASKBAR_PROC_SYSTEM || !taskbar_stop_has(members, count, (unsigned int)t[at].ppid) ||
                            taskbar_stop_has(members, count, (unsigned int)t[at].pid) || (!root_is_reaper && t[at].kind == TASKBAR_PROC_REAPER))
                                continue;
                        if ((target_app && target_app[0]) || target_is_launcher)
                        {
                                unsigned int flags = taskbar_subtree_window_flags(t, n, t[at].pid, 0, target_app, target_is_launcher);
                                if ((flags & TASKBAR_WIN_FOREIGN) && !((target_pid > 0 && taskbar_pid_in_subtree(t, n, target_pid, t[at].pid)) || (flags & TASKBAR_WIN_SAME)))
                                        continue;
                        }
                        members[count++] = t[at].pid, grown = 1;
                }
        }
        return count;
}

static int taskbar_stop_tree(const struct taskbar_proc *t, int n, int root, int *members, int most) { return taskbar_stop_tree_for(t, n, root, 0, null, members, most); }

static int taskbar_proc_read(struct taskbar_proc *into, int most)
{
        char path[96], buffer[4096], text[512];
        int count = 0, self = (int)compositor_call(syscall(getpid), 0, 0, 0, 0, 0, 0);
        bipolar handle = system_open_at(AT_FDCWD, (string_address)taskbar_proc_root, FILE_READ | O_DIRECTORY | O_CLOEXEC);

        if (handle < 0)
                return 0;
        for (bipolar got; (got = system_read_directory(handle, buffer, sizeof(buffer))) > 0;)
                for (positive at = 0; at < (positive)got;)
                {
                        const struct linux_dirent64 address_to rec = (const struct linux_dirent64 address_to)(buffer + at);
                        int pid = 0, ok = rec->d_name[0] >= '0' && rec->d_name[0] <= '9', open = -1, close = -1, ppid = 0;
                        char comm[24];
                        if (rec->d_reclen <= 19 || at + rec->d_reclen > (positive)got)
                                break;
                        at += rec->d_reclen;
                        for (int d = 0; ok && rec->d_name[d]; d++)
                                ok = rec->d_name[d] >= '0' && rec->d_name[d] <= '9' && d < 9, pid = pid * 10 + rec->d_name[d] - '0';
                        if (!ok || !pid)
                                continue;
                        taskbar_path_num(path, (int)sizeof(path), taskbar_proc_root, "/", (positive)pid, "/stat");
                        bipolar slurped = file_slurp_once_at(AT_FDCWD, (string_address)path, (p8 address_to)text, sizeof(text) - 1);

                        if (slurped <= 0)
                                continue;
                        text[slurped] = 0;
                        for (int i = 0; text[i]; i++)
                                open = open < 0 && text[i] == '(' ? i : open, close = text[i] == ')' ? i : close;
                        if (open < 0 || close < open || !text[close + 1] || !text[close + 2] || !text[close + 3])
                                continue;
                        int clen = close - open - 1 < (int)sizeof(comm) - 1 ? close - open - 1 : (int)sizeof(comm) - 1;
                        memory_copy(comm, text + open + 1, (unsigned long)clen), comm[clen] = 0;
                        for (int i = close + 4; text[i] >= '0' && text[i] <= '9' && i < close + 14; i++)
                                ppid = ppid * 10 + text[i] - '0';
                        if (count >= most)
                                return system_close(handle), -1;
                        into[count++] = (struct taskbar_proc){pid, ppid, taskbar_proc_kind(self, pid, comm)};
                }
        system_close(handle);
        return count;
}

static int taskbar_stop_plan_for(unsigned int pid, const char *target_app, int *root)
{
        *root = 0;
        if (pid <= 2 || pid > 0x7fffffffu)
                return 0;
        int n = taskbar_proc_read(taskbar_procs, TASKBAR_PROC_MOST);
        if (n <= 0)
                return 0;
        *root = taskbar_stop_root_for(taskbar_procs, n, (int)pid, target_app);
        return *root ? taskbar_stop_tree_for(taskbar_procs, n, *root, (int)pid, target_app, taskbar_stop_members, TASKBAR_PROC_MOST) : 0;
}

static int taskbar_stop_rows(int count)
{
        int windows = 0;
        for (int row = 0; compositor.table && row < COMPOSITOR_ROWS; row++)
                if (compositor.showing[row] && compositor_popup_parent[row] < 0)
                        windows += taskbar_stop_has(taskbar_stop_members, count, __atomic_load_n(&compositor.table->pid[row], __ATOMIC_ACQUIRE));
        return windows;
}

static int taskbar_stop_run_for(unsigned int pid, const char *target_app)
{
        static int stopped[TASKBAR_PROC_MOST];
        int count = 0, root;

        for (int pass = 0; pass < 8; pass++)
        {
                int members = taskbar_stop_plan_for(pid, target_app, &root), fresh = 0;
                for (int at = 0; at < members && count < TASKBAR_PROC_MOST; at++)
                        if (!taskbar_stop_has(stopped, count, (unsigned int)taskbar_stop_members[at]))
                                stopped[count++] = taskbar_stop_members[at], fresh++, taskbar_signal(taskbar_stop_members[at], TASKBAR_SIGSTOP);
                if (!members || !fresh)
                        break;
        }
        for (int at = 0; at < count; at++)
                taskbar_signal(stopped[at], TASKBAR_SIGKILL);
        return count;
}

/* Pinned apps, starting spinners, and tab context menu. */
static struct
{
        int count, ghosts, ghost_tab[SETTING_PINS_ENTRIES], ghost_pin[SETTING_PINS_ENTRIES];
        struct taskbar_pin pin[SETTING_PINS_ENTRIES];
        positive started[SETTING_PINS_ENTRIES];
        unsigned int runs;
} taskbar_pins;

static const char *taskbar_run_root = "/run/moonwater";

static const char *taskbar_pin_word(const struct taskbar_pin *pin, int at) { return pin->text + pin->at[at]; }
static inline bool taskbar_pin_runs(const struct taskbar_pin *p, const char *app) { return app && app[0] && (ui_apps_same(app, p->key) || ui_apps_same(app, p->app)); }

static bool taskbar_pin_put(struct taskbar_pin *pin, positive *used, const char *word)
{
        positive length = string_length((string_address)word) + 1;
        if (pin->count >= SETTING_PINS_WORDS || *used + length > sizeof(pin->text) ||
            string_first_of((string_address)word, '\n') || string_first_of((string_address)word, '\r'))
                return false;
        pin->at[pin->count++] = (unsigned short)*used;
        memory_copy(pin->text + *used, word, length), *used += length;
        return true;
}

/* A window of the app is up. The keyboard on the screen put away is none: its program stays up with its window minimized and no tab,
   so its pin stands in for it there, and a start of it (the pin's, the launcher's) turns until it is up. */
static bool taskbar_app_showing(const char *key, const char *id)
{
        for (int row = 0; row < COMPOSITOR_ROWS; row++)
                if (compositor.showing[row] && (ui_apps_same(compositor.app_id[row], key) || ui_apps_same(compositor.app_id[row], id)) &&
                    !((compositor.asks[row] & WINDOW_KEYBOARD) && (compositor.state[row] & WINDOW_MINIMIZED)))
                        return true;
        return false;
}

static bool taskbar_pin_of(int which, struct taskbar_pin *pin)
{
        positive used = 0;
        memory_zero(pin, sizeof(*pin));
        if (!ui_apps_pinnable(which))
                return false;
        const struct ui_app_entry *app = &ui_apps.app[which];
        string_copy_bounded((p8 *)pin->app, (string_address)app->id, sizeof(pin->app));
        string_copy_bounded((p8 *)pin->key, (string_address)app->key, sizeof(pin->key));
        string_copy_bounded((p8 *)pin->title, (string_address)ui_apps_name(which), sizeof(pin->title));
        return taskbar_pin_put(pin, &used, app->id) && taskbar_pin_put(pin, &used, app->source) && taskbar_pin_put(pin, &used, app->launch);
}

static int taskbar_pin_find(const char *app)
{
        for (int i = 0; i < taskbar_pins.count; i++)
                if (string_equals((string_address)taskbar_pins.pin[i].app, (string_address)app))
                        return i;
        return -1;
}

/* The pins file is read by the kit's registry (ui_apps_pinned_list): each pinned entry, in the file's order, once. The registry is
   looked at only when the file names something, as it was before the parse was the registry's: a file of none or none at all leaves it
   as it is. */
static void taskbar_pins_read(void)
{
        char path[160], line[SETTING_PINS_MOST + 16];
        int which[SETTING_PINS_ENTRIES], listed;

        taskbar_pins.count = 0, taskbar.stale = 1;
        if (!ui_apps_pins_read(compositor_settings_root, path, sizeof(path), line, sizeof(line)) || !line[0] ||
            string_equals((string_address)line, (string_address) "none"))
                return;
        ui_apps_fresh((b64)ui_kit_time());
        listed = ui_apps_pinned_list(compositor_settings_root, which, SETTING_PINS_ENTRIES);
        for (int i = 0; i < listed; i++)
                if (taskbar_pin_find(ui_apps.app[which[i]].id) < 0 && taskbar_pin_of(which[i], &taskbar_pins.pin[taskbar_pins.count]))
                        taskbar_pins.count++;
}

static void taskbar_pin_keep(int which, bool on)
{
        if (ui_apps_pin(compositor_settings_root, which, on) > 0)
                taskbar_pins_read(), compositor_tabs_changed();
}

static struct
{
        int count, failed_count;
        char id[WINDOWS_STARTING][WINDOWS_APP_ID], title[WINDOWS_STARTING][TASKBAR_PIN_TITLE];
        char failed_id[WINDOWS_STARTING][WINDOWS_APP_ID], failed_title[WINDOWS_STARTING][TASKBAR_PIN_TITLE];
        b32 pinned[WINDOWS_STARTING], failed_pinned[WINDOWS_STARTING];
        positive drawn;
} taskbar_starting;

#define TASKBAR_CELL_WAITS 6
#define TASKBAR_CELL_WAIT_NS 6000000000ull
#define TASKBAR_CELL_FAIL_NS 3000000000ull
static struct
{
        int slot[TASKBAR_CELL_WAITS];
        const char *window[TASKBAR_CELL_WAITS];
        positive until[TASKBAR_CELL_WAITS];
        b32 failed[TASKBAR_CELL_WAITS];
        int count;
} taskbar_cells_wait;

static void taskbar_down_set(int tab, int on)
{
        if (taskbar.down_on == on && (!on || taskbar.down_tab == tab))
                return;
        taskbar.down_on = on, taskbar.down_tab = tab;
        taskbar.stale = 1;
}

static void taskbar_cell_waiting(int slot, const char *window_name, positive now)
{
        for (int i = 0; i < taskbar_cells_wait.count; i++)
                if (taskbar_cells_wait.slot[i] == slot)
                {
                        taskbar_cells_wait.window[i] = window_name;
                        taskbar_cells_wait.until[i] = now + TASKBAR_CELL_WAIT_NS;
                        taskbar_cells_wait.failed[i] = false;
                        taskbar.stale = 1;
                        return;
                }
        if (taskbar_cells_wait.count < TASKBAR_CELL_WAITS)
        {
                int i = taskbar_cells_wait.count++;
                taskbar_cells_wait.slot[i] = slot;
                taskbar_cells_wait.window[i] = window_name;
                taskbar_cells_wait.until[i] = now + TASKBAR_CELL_WAIT_NS;
                taskbar_cells_wait.failed[i] = false;
                taskbar.stale = 1;
        }
}

static int taskbar_cell_state(int slot)
{
        for (int i = 0; i < taskbar_cells_wait.count; i++)
                if (taskbar_cells_wait.slot[i] == slot)
                        return taskbar_cells_wait.failed[i] ? 2 : 1;
        return 0;
}

static bool taskbar_starting_take(positive now)
{
        char ids[WINDOWS_STARTING][WINDOWS_APP_ID], fids[WINDOWS_STARTING][WINDOWS_APP_ID], held[WINDOWS_APP_ID];
        int app_idx[WINDOWS_STARTING], fail_idx[WINDOWS_STARTING];
        int count = 0, fcount = 0;

        for (unsigned int slot = 0; compositor.table && slot < WINDOWS_STARTING; slot++)
        {
                int is_failed = 0;
                unsigned long long stamp = windows_starting_read_state(compositor.table, slot, held, &is_failed);
                if (!stamp)
                        continue;
                int which = ui_apps_find(held);
                if (which < 0)
                {
                        windows_starting_done(compositor.table, slot);
                        continue;
                }
                if (taskbar_app_showing(ui_apps.app[which].key, ui_apps.app[which].id) ||
                    (ui_apps.app[which].terminal && taskbar_app_showing("terminal", "terminal")))
                {
                        windows_starting_done(compositor.table, slot);
                        continue;
                }
                {
                        const char *aname = ui_apps_name(which);
                        bool title_hit = false;
                        for (int row = 0; row < COMPOSITOR_ROWS && !title_hit; row++)
                                if (compositor.showing[row] &&
                                    (ui_apps_same(compositor.title[row], ui_apps.app[which].key) ||
                                     ui_apps_same(compositor.title[row], ui_apps.app[which].id) ||
                                     (aname && aname[0] && ui_apps_same(compositor.title[row], aname)) ||
                                     ui_apps_same(compositor.name[row], ui_apps.app[which].key) ||
                                     ui_apps_same(compositor.name[row], ui_apps.app[which].id)))
                                        title_hit = true;
                        if (title_hit)
                        {
                                windows_starting_done(compositor.table, slot);
                                continue;
                        }
                }
                if (is_failed)
                {
                        if (now - stamp > WINDOWS_FAILED_NS)
                                windows_starting_done(compositor.table, slot);
                        else
                        {
                                fail_idx[fcount] = which;
                                string_copy_bounded((p8 *)fids[fcount++], (string_address)held, WINDOWS_APP_ID);
                        }
                }
                // A start with no window of its own after WINDOWS_STARTING_NS is no failure (a game through Steam and Proton takes longer, and
                // its window is often no window of its app's): the task stops turning, and nothing is said over what the person is doing.
                else if (now - stamp > WINDOWS_STARTING_NS)
                        windows_starting_done(compositor.table, slot);
                else
                {
                        app_idx[count] = which;
                        string_copy_bounded((p8 *)ids[count++], (string_address)held, WINDOWS_APP_ID);
                }
        }
        bool changed = count != taskbar_starting.count || fcount != taskbar_starting.failed_count;
        for (int i = 0; i < count && !changed; i++)
                changed = !string_equals((string_address)ids[i], (string_address)taskbar_starting.id[i]);
        for (int i = 0; i < fcount && !changed; i++)
                changed = !string_equals((string_address)fids[i], (string_address)taskbar_starting.failed_id[i]);
        for (int i = 0; i < taskbar_cells_wait.count;)
        {
                int up = taskbar_cells_wait.window[i] ? compositor_row_named(taskbar_cells_wait.window[i]) : -1;
                if (up >= 0)
                {
                        taskbar_cells_wait.slot[i] = taskbar_cells_wait.slot[--taskbar_cells_wait.count];
                        taskbar_cells_wait.window[i] = taskbar_cells_wait.window[taskbar_cells_wait.count];
                        taskbar_cells_wait.until[i] = taskbar_cells_wait.until[taskbar_cells_wait.count];
                        taskbar_cells_wait.failed[i] = taskbar_cells_wait.failed[taskbar_cells_wait.count];
                        changed = true;
                        continue;
                }
                if (now >= taskbar_cells_wait.until[i])
                {
                        if (!taskbar_cells_wait.failed[i])
                        {
                                taskbar_cells_wait.failed[i] = true;
                                taskbar_cells_wait.until[i] = now + TASKBAR_CELL_FAIL_NS;
                                changed = true;
                        }
                        else
                        {
                                taskbar_cells_wait.slot[i] = taskbar_cells_wait.slot[--taskbar_cells_wait.count];
                                taskbar_cells_wait.window[i] = taskbar_cells_wait.window[taskbar_cells_wait.count];
                                taskbar_cells_wait.until[i] = taskbar_cells_wait.until[taskbar_cells_wait.count];
                                taskbar_cells_wait.failed[i] = taskbar_cells_wait.failed[taskbar_cells_wait.count];
                                changed = true;
                                continue;
                        }
                }
                i++;
        }
        if (!changed)
                return false;
        taskbar_starting.count = count;
        taskbar_starting.failed_count = fcount;
        for (int i = 0; i < count; i++)
        {
                string_copy_bounded((p8 *)taskbar_starting.id[i], (string_address)ids[i], WINDOWS_APP_ID);
                string_copy_bounded((p8 *)taskbar_starting.title[i], (string_address)ui_apps_name(app_idx[i]), TASKBAR_PIN_TITLE);
        }
        for (int i = 0; i < fcount; i++)
        {
                string_copy_bounded((p8 *)taskbar_starting.failed_id[i], (string_address)fids[i], WINDOWS_APP_ID);
                string_copy_bounded((p8 *)taskbar_starting.failed_title[i], (string_address)ui_apps_name(fail_idx[i]), TASKBAR_PIN_TITLE);
        }
        return true;
}

static void taskbar_starting_clear_app(const char *app_id, const char *name, const char *title)
{
        char held[WINDOWS_APP_ID];
        int cleared = 0;
        bool is_term = (app_id && ui_apps_same(app_id, "terminal")) || (name && ui_apps_same(name, "terminal"));

        if (!compositor.table || ((!app_id || !app_id[0]) && (!name || !name[0]) && (!title || !title[0])))
                return;
        for (unsigned int slot = 0; slot < WINDOWS_STARTING; slot++)
        {
                int is_failed = 0;
                if (!windows_starting_read_state(compositor.table, slot, held, &is_failed))
                        continue;
                int which = ui_apps_find(held);
                bool match = (app_id && app_id[0] && ui_apps_same(app_id, held)) ||
                             (name && name[0] && ui_apps_same(name, held)) ||
                             (title && title[0] && ui_apps_same(title, held));
                if (!match && which >= 0)
                {
                        const char *aname = ui_apps_name(which);
                        match = (is_term && ui_apps.app[which].terminal) ||
                                (app_id && app_id[0] && (ui_apps_same(app_id, ui_apps.app[which].key) || ui_apps_same(app_id, ui_apps.app[which].id))) ||
                                (name && name[0] && (ui_apps_same(name, ui_apps.app[which].key) || ui_apps_same(name, ui_apps.app[which].id))) ||
                                (title && title[0] && (ui_apps_same(title, ui_apps.app[which].key) || ui_apps_same(title, ui_apps.app[which].id) ||
                                                       (aname && aname[0] && ui_apps_same(title, aname))));
                }
                if (match)
                        windows_starting_done(compositor.table, slot), cleared = 1;
        }
        if (cleared)
                taskbar_starting_take(clock_monotonic_nanoseconds());
}

static positive taskbar_pictures_looked; // the loop's last pass while an app's picture was made off the draw (ui_apps_picture_kept)
static positive taskbar_spin_due(void)
{
        if (taskbar_starting.count)
                return taskbar_starting.drawn + TASKBAR_STARTING_FRAME;
        for (int i = 0; i < taskbar_cells_wait.count; i++)
                if (!taskbar_cells_wait.failed[i])
                        return taskbar_starting.drawn + TASKBAR_STARTING_FRAME;
        if (taskbar_starting.failed_count || taskbar_cells_wait.count)
                return taskbar_starting.drawn + 1000000000ull;
        return 0;
}
// When the loop is to pass again: the next frame of a starting app's turn, and a frame on while an app's picture is being made.
static positive taskbar_starting_due(void)
{
        positive due = taskbar_spin_due(), look = ui_apps_picture_making() ? taskbar_pictures_looked + TASKBAR_STARTING_FRAME : 0;
        return !due || (look && look < due) ? look : due;
}
// Asked on every pass of the loop before a frame: true when the band is to be made again, for a start shown or turned, or for an
// app's picture made off the draw and taken now (its task is laid out with it: the tree keys on ui_apps_pictures_made).
static bool taskbar_starting_keep(positive now)
{
        b32 picture = ui_apps_picture_take();
        ui_apps_picture_tend(false); // a kept picture the band used checked against its icon, and the pictures made written for the next process
        taskbar_pictures_looked = now;
        if (!picture && !taskbar_starting_take(now) && !((taskbar_starting.count || taskbar_starting.failed_count || taskbar_cells_wait.count) && now >= taskbar_spin_due()))
                return false;
        return taskbar_starting.drawn = now, true;
}

static void taskbar_ghost_add(struct taskbar_view *view, unsigned char *marks, unsigned char *lengths, unsigned int *rows,
                              unsigned int at, const char *title, const char *app, unsigned char mark)
{
        view->titles[at] = title, view->apps[at] = app, view->icons[at] = null, view->icon_seqs[at] = 0;
        marks[at] = mark, lengths[at] = compositor_title_length(title, TASKBAR_PIN_TITLE), rows[at] = TASKBAR_GHOST;
}

static unsigned int taskbar_pins_tabs(struct taskbar_view *view, unsigned int room, unsigned char *marks, unsigned char *lengths, unsigned int *rows)
{
        unsigned int added = 0;

        if (compositor.band_at != 0 || !compositor.table)
                return 0;
        taskbar_pins.ghosts = 0;
        if (ui_apps_fresh((b64)ui_kit_time()))
                taskbar_pins_read();
        if (taskbar_starting.count)
                memory_zero(taskbar_starting.pinned, sizeof(taskbar_starting.pinned));
        if (taskbar_starting.failed_count)
                memory_zero(taskbar_starting.failed_pinned, sizeof(taskbar_starting.failed_pinned));
        for (int i = 0; i < taskbar_pins.count && added < room; i++)
        {
                const struct taskbar_pin *pin = &taskbar_pins.pin[i];
                if (taskbar_app_showing(pin->key, pin->app))
                        continue;
                bool starting = false, failed = false;
                for (int s = 0; s < taskbar_starting.count && !starting; s++)
                        if (string_equals((string_address)taskbar_starting.id[s], (string_address)pin->app))
                                starting = taskbar_starting.pinned[s] = true;
                for (int s = 0; s < taskbar_starting.failed_count && !failed; s++)
                        if (string_equals((string_address)taskbar_starting.failed_id[s], (string_address)pin->app))
                                failed = taskbar_starting.failed_pinned[s] = true;
                unsigned int at = view->count + added++;
                taskbar_ghost_add(view, marks, lengths, rows, at, pin->title, pin->app,
                                  (unsigned char)(COMPOSITOR_TAB_AWAY | (starting ? COMPOSITOR_TAB_STARTING : 0) | (failed ? COMPOSITOR_TAB_FAILED : 0)));
                taskbar_pins.ghost_tab[taskbar_pins.ghosts] = (int)at, taskbar_pins.ghost_pin[taskbar_pins.ghosts++] = i;
        }
        for (int i = 0; i < taskbar_starting.count && added < room; i++)
                if (!taskbar_starting.pinned[i])
                        taskbar_ghost_add(view, marks, lengths, rows, view->count + added++, taskbar_starting.title[i],
                                          taskbar_starting.id[i], COMPOSITOR_TAB_AWAY | COMPOSITOR_TAB_STARTING);
        for (int i = 0; i < taskbar_starting.failed_count && added < room; i++)
                if (!taskbar_starting.failed_pinned[i])
                        taskbar_ghost_add(view, marks, lengths, rows, view->count + added++, taskbar_starting.failed_title[i],
                                          taskbar_starting.failed_id[i], COMPOSITOR_TAB_AWAY | COMPOSITOR_TAB_FAILED);
        return added;
}

static int taskbar_pin_of_tab(int tab)
{
        for (int i = 0; i < taskbar_pins.ghosts; i++)
                if (taskbar_pins.ghost_tab[i] == tab)
                        return taskbar_pins.ghost_pin[i];
        return -1;
}

// The place among the pins of a pinned program that does not run (a ghost): its pin's; -1 for a task that runs.
static int taskbar_pin_rank(const struct taskbar_view *view, int at) { return view->rows && view->rows[at] == TASKBAR_GHOST ? taskbar_pin_of_tab(at) : -1; }

static void taskbar_pin_start(int tab, positive now)
{
        int which = taskbar_pin_of_tab(tab);
        if (which < 0 || (taskbar_pins.started[which] && now - taskbar_pins.started[which] < TASKBAR_PIN_AGAIN))
                return;
        const struct taskbar_pin *pin = &taskbar_pins.pin[which];
        for (unsigned int attempt = 0; attempt < 4; attempt++)
        {
                char path[96], name[32] = "pin_start_";
                positive number = ((now / 1000000ull) & 0x7fffffu) << 6 | (taskbar_pins.runs++ & 63u);
                taskbar_path_num(path, (int)sizeof(path), taskbar_run_root, "/pin.", number, "");
                bipolar handle = system_open_at_mode(AT_FDCWD, (string_address)path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
                if (handle < 0)
                        continue;
                for (int w = 2; w < pin->count; w++)
                {
                        const char *t = taskbar_pin_word(pin, w);
                        system_write_all((b32)handle, t, string_length((string_address)t));
                        system_write_all((b32)handle, "\n", 1);
                }
                system_close(handle);
                positive at = 10 + positive_into_string((p8 *)name + 10, number);
                name[at++] = ' ', name[at + positive_into_string((p8 *)name + at, (positive)which)] = 0;
                taskbar_pins.started[which] = now;
                windows_starting_set(compositor.table, pin->app, now);
                compositor_script_say(name);
                return;
        }
}

static int taskbar_tab_menu_open(const struct taskbar_view *view, int tab)
{
        int rect[4], root, pinned = -1, pin_id = 0;
        const char *pin_label = null;

        if (!view->rows || tab < 0 || tab >= (int)view->count)
                return 0;
        int ghost = view->rows[tab] == TASKBAR_GHOST, row = ghost ? -1 : (int)view->rows[tab];
        if (ghost ? taskbar_pin_of_tab(tab) < 0 : (row < 0 || row >= COMPOSITOR_ROWS || !compositor.table))
                return 0;
        unsigned int pid = ghost ? 0 : __atomic_load_n(&compositor.table->pid[row], __ATOMIC_ACQUIRE);
        if (!taskbar_menu_begin(view, tab, row, pid, rect))
                return 0;
        memory_zero(&taskbar_menu.pin, sizeof(taskbar_menu.pin));
        if (ghost)
        {
                const struct ui_menu_spec specs[] = {{WORDS(taskbar_tab_unpin), null, 0, TASKBAR_MENU_UNPIN, false}};
                string_copy_bounded((p8 *)taskbar_menu.pin.app, (string_address)taskbar_pins.pin[taskbar_pin_of_tab(tab)].app, sizeof(taskbar_menu.pin.app));
                return taskbar_menu_build(view, rect, specs, 1);
        }
        /* The row's pid is a client's claim: a tree is planned only for the process the compositor took for this row. */
        int members = windows_owner_ok(&windows_owner_held[row], pid) ? taskbar_stop_plan_for(pid, compositor.app_id[row], &root) : 0;
        int windows = members ? taskbar_stop_rows(members) : 0;
        int which = ui_apps_match(compositor.app_id[row]);
        if (windows > 1)
                language_format(taskbar_menu.stop, sizeof(taskbar_menu.stop), WORDS(taskbar_tab_stop_windows), (long)windows);
        for (int i = 0; i < taskbar_pins.count && pinned < 0; i++)
                if (taskbar_pin_runs(&taskbar_pins.pin[i], compositor.app_id[row]))
                        pinned = i;
        if (pinned >= 0)
                string_copy_bounded((p8 *)taskbar_menu.pin.app, (string_address)taskbar_pins.pin[pinned].app, sizeof(taskbar_menu.pin.app)),
                    pin_label = WORDS(taskbar_tab_unpin), pin_id = TASKBAR_MENU_UNPIN;
        else if (which >= 0 && taskbar_pins.count < SETTING_PINS_ENTRIES && taskbar_pin_of(which, &taskbar_menu.pin))
                pin_label = WORDS(taskbar_tab_pin), pin_id = TASKBAR_MENU_PIN;
        else
                memory_zero(&taskbar_menu.pin, sizeof(taskbar_menu.pin));
        const struct ui_menu_spec specs[] = {
            {WORDS(taskbar_tab_exit), null, 0, TASKBAR_MENU_EXIT, false},
            {windows > 1 ? taskbar_menu.stop : WORDS(taskbar_tab_stop), null, 0, TASKBAR_MENU_STOP, !members},
            {null, null, UI_MENU_SEPARATOR, 0, false},
            {pin_label, null, 0, pin_id, !pin_label},
            {WORDS(taskbar_tab_uninstall), null, 0, TASKBAR_MENU_UNINSTALL, !(which >= 0 && ui_apps_uninstallable(which))}};
        return taskbar_menu_build(view, rect, specs, (int)(sizeof(specs) / sizeof(specs[0])));
}

static void taskbar_tab_chose(int id)
{
        int row = taskbar_menu.row;
        unsigned int pid = taskbar_menu.pid;

        if (id == TASKBAR_MENU_UNPIN)
        {
                taskbar_pin_keep(ui_apps_find(taskbar_menu.pin.app), false);
                return;
        }
        if (row < 0 || row >= COMPOSITOR_ROWS || !compositor.table || !compositor.showing[row] ||
            __atomic_load_n(&compositor.table->pid[row], __ATOMIC_ACQUIRE) != pid)
                return;
        int which = ui_apps_match(compositor.app_id[row]);
        if (id == TASKBAR_MENU_EXIT)
                compositor_close(row);
        else if (id == TASKBAR_MENU_STOP)
        {
                /* Stop signals processes: only the one the compositor took for this row (its owner, by start time) may be the root. */
                if (windows_owner_ok(&windows_owner_held[row], pid))
                        taskbar_stop_run_for(pid, compositor.app_id[row]);
        }
        else if (id == TASKBAR_MENU_PIN && taskbar_menu.pin.app[0] && which >= 0 && which == ui_apps_find(taskbar_menu.pin.app))
                taskbar_pin_keep(which, true);
        else if (id == TASKBAR_MENU_UNINSTALL && which >= 0 && ui_apps_uninstallable(which))
        {
                if (row >= 0 && row < COMPOSITOR_ROWS && compositor.showing[row] && compositor.table)
                {
                        unsigned int pid = __atomic_load_n(&compositor.table->pid[row], __ATOMIC_ACQUIRE);
                        if (pid)
                                compositor_call(syscall(kill), (positive)pid, 9, 0, 0, 0, 0);
                        taskbar_stop_run_for(pid, compositor.app_id[row]);
                }
                taskbar_pin_keep(which, false), ui_apps_uninstall(compositor_settings_root, which, ui_faces()->face, ui_faces()->bold);
        }
}
