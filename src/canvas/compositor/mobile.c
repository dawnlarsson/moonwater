/*
        Mobile mode (the Canvas row Mobile mode, /root/canvas.mobile: auto, on or off). On, the desktop works as a phone does: every app's
        window is a fullscreen Scene of its own (the fullscreen Spaces a game takes, manage.c), the taskbar is a status bar always across
        the top of the screen (taskbar.c's status bar, at least as deep as the cutout there), the room of a window is the screen less that
        bar and the panel's cutouts (the safe area, below), and a screen with no scale of its own set is drawn at its
        density's (kms.c compositor_density_scale).
        The home is the launcher kept up (launcher -k, WINDOW_RESIDENT) made the desktop's ground: the background layer over the whole
        screen, its apps laid out for a finger (launcher.c's home form, which it takes from the layer), never put away; it is what the
        desktop's Scene shows, and the logo key, the launcher's asks and a swipe up go to it.

        The bottom edge is the way home and between apps (the switcher, below). A finger that comes up from it takes the app with it:
        the app shrinks toward its card as the finger rises, its bottom edge under the finger, and the home shows under it, dimmed.
        Let go high enough or with a flick up, the app goes on shrinking into the home; let go low, or coming back down, it grows back.
        Held still on the way up, the switcher opens: every app a card, the one used last first, laid out on the screen as the
        overview lays a Scene's windows (compositor_scenes_grid). A card tapped is its app, grown back to the whole screen from where it
        is; a card swiped up flies off the top and its app is asked to close as a window's close button asks (compositor_close), the
        others closing up; a tap on the ground or a swipe up from the edge goes home. The overview's keys, its chords and its three
        fingers on a pad open and shut the same switcher; a pointer drags a card up as a finger does, and the middle button sends one
        away. Every motion is the kit's spring (ui_body_spring_step), from the speed the hand had, and is its end at once with motion
        reduced; the finger's own motion is followed either way.

        Auto is on where the firmware says the machine is a handset or a tablet: the device tree's chassis-type, which the tree of every
        phone the arm.mobile kernel boots names (mobile/devices) and a tablet's names tablet, and which no PC has (a PC's firmware has no
        device tree, and a board's says desktop, embedded or none). It is read once: a machine does not become another.
*/

#include "../machine.h" // machine_handset: the device tree's chassis-type, read once

static void compositor_headless_scale(void); // compositor.c: a headless screen's scale
static void compositor_menu_close(void);     // input.c: the desktop's menu shut

static struct compositor_mobile
{
        int on;                 // what the desktop was last made for (compositor.mobile is what is asked)
        int home;               // the launcher's row that is the home, COMPOSITOR_NONE for none
        unsigned int home_made; // and its compositor.made, so a row taken again by another window is not taken for it
        unsigned int home_asks; // what of its asks the home form put aside (WINDOW_DISMISS, WINDOW_NO_TAB), given back as it is let go
        // An app's each (the rows' arrays, compositor.c COMPOSITOR_ROWS_SCENES): the place on the home it was started from, in the home's
        // pixels, and the row's compositor.made and the home's start_moves it was kept at (compositor_mobile_place).
        int (*place)[4];
        unsigned int *place_made, *place_moves;
} compositor_mobile = {0, COMPOSITOR_NONE, 0, 0, 0, 0, 0};

// The rows mobile mode made fullscreen, put back as they were when it is turned off; a window fullscreen of its own stays so.
static unsigned char compositor_mobile_made[WINDOWS];

// The device tree's chassis-type says handset or tablet (canvas/machine.h, read once for every program that asks).
static int compositor_mobile_handset(void)
{
        return machine_handset();
}

/* ---- the safe area: the screen less its cutouts and the status bar ---- */

/*
        A phone's panel may have a cutout (a camera's notch, a hole) and round corners, and Linux says neither: its panel drivers and
        the device tree's panel bindings describe the mode alone. So the phone's device tree says them in Moonwater's own properties
        on its panel's node (mobile/devices): moonwater,cutout, four cells for each cutout, x, y, width and height in the panel's
        pixels as it is scanned out unturned, and moonwater,corner-radius, one cell, the radius of its corners in those pixels. They are
        read once from the node of the panel on the DSI bus (/sys/bus/mipi-dsi/devices/NAME/of_node), else from the tree's root, for a
        panel the kernel shows as a plain framebuffer. A panel whose tree says nothing has no cutout and square corners.

        The panel is the built-in screen's (outputs.c compositor_builtin_panel), or a handset's only screen. Each cutout belongs to the
        edge of the screen nearest it, as the screen is turned now, and takes its depth from that edge. The corners take no room: a
        window reaches the screen's sides and foot, its ground clipped by the arcs as the wallpaper is, where taking the r(1 - 1/sqrt 2)
        that keeps a rectangle inside them from every edge left a band of the Scene's black ground round each app. The status bar is at
        least as deep as the cutouts at the top (taskbar_mobile_set) and keeps its cells in from the corners (taskbar.c), and the room
        of every window, the home's and the switcher's is the screen less the bar and the cutouts (compositor_mobile_room).
*/
#define COMPOSITOR_MOBILE_DSI "/sys/bus/mipi-dsi/devices"
#define COMPOSITOR_MOBILE_ROOT "/sys/firmware/devicetree/base"
#define COMPOSITOR_MOBILE_CUTOUT "moonwater,cutout"
#define COMPOSITOR_MOBILE_CORNER "moonwater,corner-radius"
// A node's path and a property's: the bus's folder, a directory entry's name (255 bytes at most) and the rest.
#define COMPOSITOR_MOBILE_PATH (sizeof(COMPOSITOR_MOBILE_DSI) + 256 + sizeof("/of_node/" COMPOSITOR_MOBILE_CORNER))

static struct compositor_mobile_panel
{
        int read;       // looked for (once)
        int cuts, radius;
        int (*cut)[4];  // each cutout: x0, y0, x1, y1 in the unturned panel's pixels
        unsigned long cut_bytes;
} compositor_mobile_panel;

// The screen's edges, as it is drawn: their order in the insets.
enum { COMPOSITOR_MOBILE_TOP, COMPOSITOR_MOBILE_RIGHT, COMPOSITOR_MOBILE_BOTTOM, COMPOSITOR_MOBILE_LEFT };

struct compositor_mobile_safe
{
        int inset[4]; // device pixels in from each edge (COMPOSITOR_MOBILE_TOP ...)
        int notch;    // the depth of the cutouts at the top alone
        int cut[2];   // their span along the top, from the screen's left (the same for none)
        int radius;   // the corners' radius
};

static p32 compositor_mobile_cell(const p8 *bytes) { return (p32)bytes[0] << 24 | (p32)bytes[1] << 16 | (p32)bytes[2] << 8 | bytes[3]; }

// A node's properties read: its cutouts, each four big-endian cells, and its corners' radius. True when it has either.
static int compositor_mobile_panel_take(const char *node)
{
        struct compositor_mobile_panel *panel = &compositor_mobile_panel;
        char path[COMPOSITOR_MOBILE_PATH];
        p8 cells[16];
        bipolar handle;

        if (string_join((p8 *)path, sizeof(path), (string_address)node, "/", COMPOSITOR_MOBILE_CORNER) &&
            file_read_once_at(AT_FDCWD, (string_address)path, cells, 4) == 4)
                panel->radius = (int)(compositor_mobile_cell(cells) & 0xffffu);
        if (!string_join((p8 *)path, sizeof(path), (string_address)node, "/", COMPOSITOR_MOBILE_CUTOUT) ||
            (handle = system_open_at(AT_FDCWD, (string_address)path, FILE_READ | O_CLOEXEC)) < 0)
                return panel->radius > 0;
        while (system_read_retry((positive)handle, cells, sizeof(cells)) == (bipolar)sizeof(cells))
        {
                void *p = panel->cut;
                p32 x = compositor_mobile_cell(cells), y = compositor_mobile_cell(cells + 4), w = compositor_mobile_cell(cells + 8),
                    h = compositor_mobile_cell(cells + 12);

                if (!w || !h || x > 0xffffu || y > 0xffffu || w > 0xffffu || h > 0xffffu)
                        continue;
                if (!mem_buf_grow(&p, &panel->cut_bytes, (unsigned long)(panel->cuts + 1) * sizeof(*panel->cut), MEM_BUF_GROW_2X))
                        break;
                panel->cut = (int (*)[4])p;
                panel->cut[panel->cuts][0] = (int)x, panel->cut[panel->cuts][1] = (int)y;
                panel->cut[panel->cuts][2] = (int)(x + w), panel->cut[panel->cuts][3] = (int)(y + h);
                panel->cuts++;
        }
        system_close(handle);
        return 1;
}

static b32 compositor_mobile_panel_visit(const char address_to name, address_any with)
{
        char node[COMPOSITOR_MOBILE_PATH];

        (void)with;
        return !(string_join((p8 *)node, sizeof(node), COMPOSITOR_MOBILE_DSI "/", (string_address)name, "/of_node") &&
                 compositor_mobile_panel_take(node));
}

static void compositor_mobile_panel_read(void)
{
        struct compositor_mobile_panel *panel = &compositor_mobile_panel;

        if (panel->read)
                return;
        panel->read = 1;
        feedback_each(COMPOSITOR_MOBILE_DSI, compositor_mobile_panel_visit, null);
        if (!panel->cuts && !panel->radius)
                compositor_mobile_panel_take(COMPOSITOR_MOBILE_ROOT);
        if (panel->cuts || panel->radius)
        {
                string_format(log, "compositor: the panel has %b cutouts and corners of %b pixels\n", (bipolar)panel->cuts, (bipolar)panel->radius);
                log_flush();
        }
}

// The screen the panel is: the built-in one, or a handset's only screen; -1 for none.
static int compositor_mobile_panel_at(void)
{
        int count = compositor_output_count();

        for (int at = 0; compositor.outputs && at < count; at++)
                if (compositor_builtin_panel(compositor_output_name(at)))
                        return at;
        return count == 1 && compositor_mobile_handset() ? 0 : -1;
}

/*
        A point of the unturned panel (pw by ph) where the screen turned by degrees shows it: windows_rotate_at's way back (it takes the
        screen's point to the panel's).
*/
static void compositor_mobile_unturn(int pw, int ph, unsigned int degrees, int px, int py, int *x, int *y)
{
        if (degrees == 90)
                *x = py, *y = pw - 1 - px;
        else if (degrees == 180)
                *x = pw - 1 - px, *y = ph - 1 - py;
        else if (degrees == 270)
                *x = ph - 1 - py, *y = px;
        else
                *x = px, *y = py;
}

// The safe area of screen at in mobile mode (none elsewhere, and none for a screen that is not the panel).
static void compositor_mobile_safe_of(int at, struct compositor_mobile_safe *safe)
{
        const struct compositor_mobile_panel *panel = &compositor_mobile_panel;
        unsigned int degrees;
        int x, y, w, h, pw, ph;

        memory_zero(safe, sizeof(*safe));
        if (!compositor.mobile || at < 0 || at != compositor_mobile_panel_at())
                return;
        compositor_mobile_panel_read();
        compositor_output_rect(at, &x, &y, &w, &h);
        degrees = compositor.outputs && at < (int)compositor.outputs ? compositor.output[at].degrees : 0;
        pw = degrees == 90 || degrees == 270 ? h : w, ph = degrees == 90 || degrees == 270 ? w : h;
        safe->radius = panel->radius; // for the status bar's ends alone: the corners take no room of a window's
        for (int k = 0; k < panel->cuts; k++)
        {
                int a[2], b[2], r[4], far[4], edge = 0;

                compositor_mobile_unturn(pw, ph, degrees, panel->cut[k][0], panel->cut[k][1], &a[0], &a[1]);
                compositor_mobile_unturn(pw, ph, degrees, panel->cut[k][2] - 1, panel->cut[k][3] - 1, &b[0], &b[1]);
                r[0] = a[0] < b[0] ? a[0] : b[0], r[1] = a[1] < b[1] ? a[1] : b[1];
                r[2] = (a[0] > b[0] ? a[0] : b[0]) + 1, r[3] = (a[1] > b[1] ? a[1] : b[1]) + 1;
                r[0] = clamp(r[0], 0, w), r[2] = clamp(r[2], 0, w), r[1] = clamp(r[1], 0, h), r[3] = clamp(r[3], 0, h);
                if (r[2] <= r[0] || r[3] <= r[1])
                        continue;
                // How far it is from each edge, and how deep it reaches from the one nearest it.
                far[COMPOSITOR_MOBILE_TOP] = r[1], far[COMPOSITOR_MOBILE_RIGHT] = w - r[2];
                far[COMPOSITOR_MOBILE_BOTTOM] = h - r[3], far[COMPOSITOR_MOBILE_LEFT] = r[0];
                for (int e = 1; e < 4; e++)
                        edge = far[e] < far[edge] ? e : edge;
                {
                        int depth = edge == COMPOSITOR_MOBILE_TOP ? r[3] : edge == COMPOSITOR_MOBILE_RIGHT ? w - r[0]
                                    : edge == COMPOSITOR_MOBILE_BOTTOM ? h - r[1] : r[2];

                        safe->inset[edge] = depth > safe->inset[edge] ? depth : safe->inset[edge];
                        if (edge != COMPOSITOR_MOBILE_TOP)
                                continue;
                        safe->notch = depth > safe->notch ? depth : safe->notch;
                        safe->cut[0] = safe->cut[1] > safe->cut[0] && safe->cut[0] < r[0] ? safe->cut[0] : r[0];
                        safe->cut[1] = r[2] > safe->cut[1] ? r[2] : safe->cut[1];
                }
        }
}

// The screen at the rectangle screen (one of compositor_screens), -1 for none.
static int compositor_mobile_screen_at(const int *screen)
{
        for (int at = 0, x, y, w, h; at < compositor_output_count(); at++)
        {
                compositor_output_rect(at, &x, &y, &w, &h);
                if (x == screen[0] && y == screen[1] && w == screen[2] && h == screen[3])
                        return at;
        }
        return -1;
}

/*
        The room of a window in mobile mode (manage.c compositor_room and every whole-screen place there): the screen less its safe
        area's insets, and less the status bar at the top on a screen that has one, whichever is deeper.
*/
static void compositor_mobile_room(const int *screen, int *room)
{
        struct compositor_mobile_safe safe;
        int at = compositor_mobile_screen_at(screen), top, thick;

        compositor_mobile_safe_of(at, &safe);
        top = safe.inset[COMPOSITOR_MOBILE_TOP];
        if (at >= 0 && at < compositor_bands() && (thick = taskbar_thick(compositor.scale)) > top)
                top = thick;
        room[0] = screen[0] + safe.inset[COMPOSITOR_MOBILE_LEFT], room[1] = screen[1] + top;
        room[2] = screen[2] - safe.inset[COMPOSITOR_MOBILE_LEFT] - safe.inset[COMPOSITOR_MOBILE_RIGHT];
        room[3] = screen[3] - top - safe.inset[COMPOSITOR_MOBILE_BOTTOM];
        if (room[2] <= 0 || room[3] <= 0)
                memory_copy(room, screen, 4 * sizeof(int));
}

// What a band's view is told of its screen's safe area (damage.c compositor_taskbar_view_for): the cutout's span and the corners.
static void compositor_mobile_view(int band, struct taskbar_view *view)
{
        struct compositor_mobile_safe safe;

        compositor_mobile_safe_of(band, &safe);
        view->cut[0] = safe.cut[0], view->cut[1] = safe.cut[1], view->corner = safe.radius;
}

// The status bar told of mobile mode and of the depth of the cutout at the top of its screen (the first band's), and the band's
// pixels made as large as it now is.
static void compositor_mobile_bar(void)
{
        struct compositor_mobile_safe safe;

        compositor_mobile_safe_of(0, &safe);
        taskbar_mobile_set(compositor.mobile, safe.notch);
        compositor_band_room();
        compositor_tabs_changed();
        compositor_table_outputs(); // the rooms the keyboard on the screen is docked in
}

// What the row asks (auto, on or off; auto when none is kept), into compositor.mobile. Read before the screens are taken, for their scale.
static void compositor_mobile_read(void)
{
        char word[16];

        compositor_word(SETTING_MOBILE_PATH, word, sizeof(word));
        compositor.mobile = string_equals((string_address)word, (string_address) "on")    ? 1
                            : string_equals((string_address)word, (string_address) "off") ? 0
                                                                                          : compositor_mobile_handset();
}

/*
        A window mobile mode holds fullscreen: an app's own window, showing and not on its way out. A popup, a window of another's (a
        dialog over its app, which shares the app's Scene), the launcher, the keyboard, a window of the background or over the others
        (a notice, a panel) and one with no tab are left as they are.
*/
static int compositor_mobile_holds(int row)
{
        return compositor.mobile && row >= 0 && row < COMPOSITOR_ROWS && compositor.showing[row] && compositor_popup_parent[row] < 0 &&
               !compositor_owner[row] && compositor.layer[row] == WINDOW_LAYER_NORMAL && !compositor_row_space_exempt(row) &&
               !(compositor.state[row] & WINDOW_CLOSING);
}

// The home's row, while it is the window it was made of; COMPOSITOR_NONE for none.
static int compositor_mobile_home_row(void)
{
        int row = compositor_mobile.home;

        return row >= 0 && row < COMPOSITOR_ROWS && compositor.showing[row] && compositor.made[row] == compositor_mobile.home_made ? row
                                                                                                                                  : COMPOSITOR_NONE;
}

static int compositor_mobile_is_home(int row) { return row >= 0 && row == compositor_mobile_home_row(); }

// The launcher kept up (launcher -k): a window that is put away where it would go, by a press elsewhere, and has no close button.
static int compositor_mobile_launcher(int row)
{
        const unsigned int asks = WINDOW_DISMISS | WINDOW_NO_CLOSE | WINDOW_RESIDENT;

        return row >= 0 && row < COMPOSITOR_ROWS && compositor.showing[row] && compositor_popup_parent[row] < 0 &&
               !(compositor.state[row] & WINDOW_CLOSING) && (compositor.asks[row] & asks) == asks;
}

/*
        The launcher made the home: it no longer asks to be put away by a press elsewhere (WINDOW_DISMISS, which compositor_launcher_row
        and the presses' dismissal read), it is shown, and it is the background layer over the whole of its screen (compositor_layer_set,
        which gives it no tab and puts it in no Space), which its program reads as the home's form. It is no glass while it is the home:
        its picture, clear but for its symbols, names and wells, lies over the wallpaper as it is (compositor_frame_of blends it).
*/
static void compositor_mobile_home_take(int row)
{
        int screen = compositor_screen_of(row);

        compositor_mobile.home = row, compositor_mobile.home_made = compositor.made[row];
        if (compositor.table) // another home's places are none of this one's
                __atomic_add_fetch(&compositor.table->start_moves, 1u, __ATOMIC_RELEASE);
        compositor_mobile.home_asks = compositor.asks[row] & (WINDOW_DISMISS | WINDOW_NO_TAB);
        compositor.asks[row] &= ~WINDOW_DISMISS;
        if (compositor.state[row] & WINDOW_MINIMIZED)
                compositor.state[row] &= ~WINDOW_MINIMIZED, compositor.table->state[row] = compositor.state[row], compositor.stack_gen++;
        compositor_layer_set(row, WINDOW_LAYER_BACKGROUND, screen < 0 ? 0 : screen);
        if (compositor.glassy[row])
                compositor_glass_turn(row, 0);
        rows_add(&compositor.woken, row);
}

// The home let go (mobile mode turned off): the launcher again, put away as the start menu is, to be shown by its button.
static void compositor_mobile_home_let_go(void)
{
        int row = compositor_mobile_home_row();

        compositor_mobile.home = COMPOSITOR_NONE;
        if (row < 0)
                return;
        compositor.asks[row] |= compositor_mobile.home_asks & WINDOW_DISMISS;
        if (!(compositor_mobile.home_asks & WINDOW_NO_TAB))
                compositor_row_tabbed(row, 1);
        compositor_layer_set(row, WINDOW_LAYER_NORMAL, -1);
        if (compositor.table)
                compositor_glass_turn(row, compositor.table->glass[row] & WINDOW_GLASS);
        compositor_float(row);
        compositor_put_away(row);
}

// The screen's desktop Scene shown, which the home is the ground of.
static void compositor_mobile_go_home(int screen)
{
        unsigned int scene;

        compositor_menu_close(), compositor_popups_close(-1, -1);
        if ((scene = compositor_space_scene_on(screen)))
                compositor_space_activate(screen, scene);
}

/* ---- the switcher ---- */

/*
        The switcher is the overview's (scenes.c: its open, its share shown and the spring that takes the share to its end, its frames
        put where the screen's windows would be drawn, the screen composed while it is shown) with mobile mode's layout, frames and
        hands in place of the Scene strip's. Its cards are compositor.scenes.row and rect; what is mobile's own is here:

        Each card's place at share 0 (from): with an app shown (the anchor) the anchor is its whole screen and the others are where the
        same zoom puts them, off its edges, so the share takes the screen out to the cards; from the home they are below the screen's
        foot and rise. A card is drawn between its from and its place by the share: the finger's (t, which goes past all of it for the
        anchor as the finger goes past its card) while a finger brings the switcher up, the spring's after.

        A leave (to an app, or home) is drawn from where the cards were (left) to where they go (to) by a share of its own, the app it
        leaves to growing to its place on the screen and the others with it, or every card shrinking to nothing where it is with the
        home coming up under them. The app's Scene, or the desktop's, is shown as the leave starts (with no roll: the switcher is
        shown), so what the leave ends on is the screen as it is.

        The ground under the switcher is the desktop's, the home and the wallpaper, dimmed, even over an app's fullscreen Scene
        (compositor_mobile_ground, which manage.c's compositor_space_screen_fullscreen reads).
*/
#define COMPOSITOR_MOBILE_HOLD_NS 150000000ull // a finger held still this long on its way up opens the switcher
#define COMPOSITOR_MOBILE_PIN_LEAST (UI_ONE / 4) // as far up as it must be for that: a quarter of the way to the cards
#define COMPOSITOR_MOBILE_HOME_LEAST (UI_ONE / 3) // let go past a third of the way, the app goes home (less, it comes back)
#define COMPOSITOR_MOBILE_OVER (UI_ONE * 7 / 4) // the anchor shrinks on past its card with the finger as far as this share
#define COMPOSITOR_MOBILE_FLICK_DP 400 // dp a second: a hand let go faster than this up is a flick (home, or a card away)
#define COMPOSITOR_MOBILE_SPEED_MOST 6 // the most of a share a second a flick gives a spring
#define COMPOSITOR_MOBILE_STALE_NS 60000000ull // a hand that has not moved for this long is let go still
#define COMPOSITOR_MOBILE_SAMPLE_NS 4000000ull // the least time between two of the hand's samples for its speed
#define COMPOSITOR_MOBILE_DIM 153 // the ground under the switcher all the way up: black at 60 percent over the home

static struct compositor_mobile_switch
{
        int anchor; // the app the switcher grew from (its row), COMPOSITOR_NONE from the home
        int laid;   // the cards are laid out and shown: a new layout glides them from where they were
        // An app's each (the rows' arrays, compositor.c COMPOSITOR_ROWS_SCENES): each card's from place, and its place before the
        // last layout and the row it was of (old_rect, old_row, made as the layout is).
        int (*from)[4], (*was)[4], (*old_rect)[4], *old_row;
        unsigned int *order; // the cards in the order they are drawn
        b64 glide, glide_speed; // from was to the new layout, 0 to COMPOSITOR_SCENES_FULL
        positive glide_stepped;
        b64 over, over_speed, aside, aside_speed; // the anchor past its card (the share's units) and aside of it (Q30 pixels)
        positive over_stepped, aside_stepped;
        // The leave: 1 to an app (target), 2 home; the cards' rows, their places in the layout, where they were and where they go.
        int leaving, target, leave_count, *leave_row, (*cell)[4], (*left)[4], (*to)[4];
        b64 leave, leave_speed, dim;
        positive leave_stepped;
        // The finger from the bottom edge: where it landed, where it is, the share it has brought up, how far that share is in
        // pixels, where it last came to rest and when, and its speed up (pixels a second) from its last samples; pinned once it
        // has been held still on its way (compositor_mobile_pin), so its letting go opens the switcher.
        int tracking, pinned, x0, y0, x, y, span, rest_y, last_y, speed;
        b64 t;
        positive rest_at, last_at;
        // The card in hand (a finger, or the pointer with its button down): its row (COMPOSITOR_NONE: the ground), where the hand
        // landed and is, whether it has moved past the slop; the card lifted (its row while it is off its place) by lift (Q30
        // pixels), on its way back or, flying, off the top past fly_reach to its close.
        int hand, hand_mouse, hand_row, hand_x0, hand_y0, hand_moved, lift_row, flying, fly_reach;
        b64 lift, lift_speed, lift_goal;
        positive lift_stepped;
} compositor_mobile_switch = {.anchor = COMPOSITOR_NONE, .glide = COMPOSITOR_SCENES_FULL, .target = COMPOSITOR_NONE, .hand_row = COMPOSITOR_NONE,
                              .lift_row = COMPOSITOR_NONE};

// The switcher's or the finger's motion under way: the overview is drawn (scenes.c compositor_scenes_shown).
static int compositor_mobile_shown(void) { return compositor.mobile && (compositor_mobile_switch.tracking || compositor_mobile_switch.leaving); }

// The ground under the switcher is the desktop's, over an app's fullscreen Scene too (manage.c compositor_space_screen_fullscreen).
static int compositor_mobile_ground(int screen) { return compositor.mobile && screen == compositor.scenes.screen && compositor_scenes_shown(); }

// An app the switcher has a card for: its own window on the screen, shown and laid out by the overview, and not the home.
static int compositor_mobile_card(int row, int screen)
{
        return compositor_scenes_member(row) && compositor_screen_of(row) == screen && !compositor_owner[row] &&
               compositor.layer[row] == WINDOW_LAYER_NORMAL && !compositor_mobile_is_home(row);
}

// The app shown on the screen (its fullscreen Scene the screen's), COMPOSITOR_NONE at the home.
static int compositor_mobile_front(int screen)
{
        struct compositor_space *sp;

        if (!compositor.spaces.ready || screen < 0 || screen >= WINDOWS_OUTPUTS || !(sp = compositor_space_find(compositor.spaces.active[screen])))
                return COMPOSITOR_NONE;
        return sp->kind == COMPOSITOR_SPACE_FULLSCREEN && compositor_mobile_card(sp->fs_row, screen) ? sp->fs_row : COMPOSITOR_NONE;
}

static int compositor_mobile_index(int row)
{
        for (unsigned int i = 0; row >= 0 && i < compositor.scenes.windows; i++)
                if (compositor.scenes.row[i] == row)
                        return (int)i;
        return -1;
}

// The switcher's room: its screen's less the status bar and the safe area (compositor_mobile_room), where its cards and its apps are.
static int compositor_mobile_screen(int s[4])
{
        unsigned int count = 0;
        const int (*screens)[4] = compositor_screens(&count);
        int screen = compositor.scenes.screen;

        if (screen < 0 || (unsigned int)screen >= count || screens[screen][2] <= 0 || screens[screen][3] <= 0)
                return 0;
        compositor_mobile_room(screens[screen], s);
        return 1;
}

static void compositor_mobile_damage(void)
{
        int s[4];

        if (compositor_mobile_screen(s))
                compositor_damage(s[0], s[1], s[2], s[3]);
}

static int compositor_mobile_scale(void)
{
        int scale = compositor_output_scale(compositor.scenes.screen);

        return scale > 0 ? scale : compositor.scale;
}

// A spring of the kit's a step toward goal over the time since its last step, in steps of a millisecond at the kit's pace (as the
// overview's, compositor_scenes_step); at the goal at once with motion reduced. Answers whether it moved.
static int compositor_mobile_spring(b64 *pos, b64 *speed, positive *stepped, b64 goal, positive now)
{
        positive gone = *stepped && now > *stepped ? now - *stepped : 0;
        b64 left = ui_paced_elapsed((b64)(gone > 500 * UI_MS ? 500 * UI_MS : gone));

        if (*pos == goal && !*speed)
                return *stepped = 0, 0;
        if (!compositor_glides())
                return *pos = goal, *speed = 0, *stepped = 0, 1;
        while (left > 0)
        {
                b64 ns = left > UI_MS ? UI_MS : left;

                left -= ns;
                if (!ui_body_spring_step(pos, speed, goal, ns * UI_ONE / 1000000000))
                        break;
        }
        *stepped = now;
        return 1;
}

// A hand's speed in pixels a second (up is more), from where it is now and where it was at its last sample.
static void compositor_mobile_sample(int *speed, int *last_y, positive *last_at, int y, positive now)
{
        long long was = *speed, quick;

        if (now < *last_at + COMPOSITOR_MOBILE_SAMPLE_NS)
                return;
        quick = (long long)(*last_y - y) * 1000000000ll / (long long)(now - *last_at);
        quick = quick > 1000000 ? 1000000 : quick < -1000000 ? -1000000 : quick;
        *speed = (int)((was + quick) / 2), *last_y = y, *last_at = now;
}

// A speed of pixels a second as a share's (COMPOSITOR_SCENES_FULL over span pixels), as much as COMPOSITOR_MOBILE_SPEED_MOST shares.
static b64 compositor_mobile_share_speed(int speed, int span)
{
        b64 most = COMPOSITOR_MOBILE_SPEED_MOST * COMPOSITOR_SCENES_FULL, share = (b64)speed * COMPOSITOR_SCENES_FULL / (span > 0 ? span : 1);

        return share > most ? most : share < -most ? -most : share;
}

// Card i's place in the layout: its rect, or on its way there from where the last layout had it.
static void compositor_mobile_base(unsigned int i, int out[4])
{
        if (compositor_mobile_switch.glide < COMPOSITOR_SCENES_FULL)
                canvas_tween_rect(out, compositor_mobile_switch.was[i], compositor.scenes.rect[i], compositor_mobile_switch.glide / 1000);
        else
                memory_copy(out, compositor.scenes.rect[i], 4 * sizeof(int));
}

// Card i where it is drawn: between its from and its place by the share (the anchor past it with the finger, and aside with the
// finger or on its way back), and lifted by the hand.
static void compositor_mobile_drawn(unsigned int i, int out[4])
{
        struct compositor_mobile_switch *sw = &compositor_mobile_switch;
        int base[4], row = compositor.scenes.row[i];
        b64 t = sw->tracking ? sw->t : compositor_scenes_t();

        compositor_mobile_base(i, base);
        if (row == sw->anchor)
                t += sw->over / 1000;
        else if (t > UI_ONE)
                t = UI_ONE;
        canvas_tween_rect(out, sw->from[i], base, t);
        if (row == sw->anchor)
                out[0] += (sw->tracking ? sw->x - sw->x0 : 0) + (int)(sw->aside >> UI_Q);
        if (row == sw->lift_row)
                out[1] += (int)(sw->lift >> UI_Q);
}

// The share of the dim over the ground, Q30.
static b64 compositor_mobile_dim(void)
{
        struct compositor_mobile_switch *sw = &compositor_mobile_switch;
        b64 t = sw->tracking ? sw->t : compositor_scenes_t();

        if (sw->leaving)
                return (sw->dim * (UI_ONE - (sw->leave > COMPOSITOR_SCENES_FULL ? UI_ONE : sw->leave / 1000))) >> UI_Q;
        return t > UI_ONE ? UI_ONE : t < 0 ? 0 : t;
}

/*
        The cards laid out (scenes.c compositor_scenes_relayout asks here in mobile mode): the screen's apps, the one used last (the
        highest in the stack) first, each at three fifths of its size at the most, in the grid the overview lays a Scene's windows in,
        inside the screen less two gaps round it; their from places (above); and, while the switcher is shown, a glide from where the
        last layout had each card (a card gone, the others close up).
*/
static void compositor_mobile_relayout(void)
{
        struct compositor_mobile_switch *sw = &compositor_mobile_switch;
        int s[4], area[4], gap = compositor_scenes_gap(), screen = compositor.scenes.screen, a, (*sizes)[2] = compositor_scenes_kept.sizes;
        int *old_row = sw->old_row, (*old_rect)[4] = sw->old_rect;
        unsigned int n = 0, old = 0;
        int glide = sw->laid && compositor_scenes_shown();

        if (!compositor_mobile_screen(s))
                return;
        if (glide)
                for (; old < compositor.scenes.windows; old++)
                        old_row[old] = compositor.scenes.row[old], compositor_mobile_base(old, old_rect[old]);
        compositor_scenes_kept.stack_gen = compositor.stack_gen, compositor_scenes_kept.spaces_gen = compositor.spaces.gen;
        memory_copy(compositor_scenes_kept.room, s, sizeof(s));
        compositor_scenes_kept.at_x = compositor_scenes_kept.at_y = -(1 << 30), compositor_scenes_kept.key_brush = -1;
        compositor.scenes.cards = 0;
        for (unsigned int k = compositor.stacked; k--;)
        {
                int row = (int)compositor.stack[k];

                if (!compositor_mobile_card(row, screen))
                        continue;
                compositor.scenes.row[n] = row;
                sizes[n][0] = (int)compositor.w[row] * 3 / 5, sizes[n][1] = (int)compositor.h[row] * 3 / 5;
                n++;
        }
        area[0] = s[0] + 2 * gap, area[1] = s[1] + 2 * gap, area[2] = s[2] - 4 * gap, area[3] = s[3] - 4 * gap;
        compositor.scenes.windows = n ? compositor_scenes_grid((const int (*)[2])sizes, n, area, gap, compositor.scenes.rect) : 0;
        if ((a = compositor_mobile_index(sw->anchor)) >= 0)
        {
                int r[4] = {compositor.x[sw->anchor], compositor.y[sw->anchor], (int)compositor.w[sw->anchor], (int)compositor.h[sw->anchor]};

                for (unsigned int i = 0; i < compositor.scenes.windows; i++)
                        compositor_scenes_in_card(compositor.scenes.rect[a], r, compositor.scenes.rect[i], sw->from[i]);
        }
        else
        {
                int top = s[1] + s[3];

                for (unsigned int i = 0; i < compositor.scenes.windows; i++)
                        top = compositor.scenes.rect[i][1] < top ? compositor.scenes.rect[i][1] : top;
                for (unsigned int i = 0; i < compositor.scenes.windows; i++)
                        memory_copy(sw->from[i], compositor.scenes.rect[i], sizeof(sw->from[i])), sw->from[i][1] += s[1] + s[3] - top;
        }
        sw->glide = COMPOSITOR_SCENES_FULL, sw->glide_speed = 0, sw->glide_stepped = 0;
        if (glide && old)
        {
                for (unsigned int i = 0; i < compositor.scenes.windows; i++)
                {
                        memory_copy(sw->was[i], compositor.scenes.rect[i], sizeof(sw->was[i]));
                        for (unsigned int j = 0; j < old; j++)
                                if (old_row[j] == compositor.scenes.row[i])
                                        memory_copy(sw->was[i], old_rect[j], sizeof(sw->was[i]));
                }
                sw->glide = 0;
        }
        sw->laid = 1;
}

// The switcher about to be shown on a screen, from an app (anchor) or the home: what else was over the screen shut, a leave still
// under way ended where it goes, and the cards laid out at share 0, the app where it is.
static void compositor_mobile_left(void);
static void compositor_mobile_begin(int screen, int anchor)
{
        struct compositor_mobile_switch *sw = &compositor_mobile_switch;

        if (sw->leaving)
                compositor_mobile_left();
        if (compositor_scenes_shown() && compositor.scenes.screen != screen)
                compositor_scenes_shut();
        compositor_spaces_ensure();
        compositor_moon_menu_damage(), taskbar_menu_shut(), compositor_menu_close();
        compositor_wall_edit(-1, 0);
        compositor_roll.on = 0, compositor_roll_wall_drop();
        compositor.scenes.screen = screen;
        sw->anchor = anchor, sw->laid = 0;
        sw->over = sw->over_speed = sw->aside = sw->aside_speed = 0;
        compositor_mobile_relayout();
        compositor_mobile_damage();
}

// The overview opened in mobile mode (scenes.c compositor_scenes_open: the overview's keys and chords, three fingers up on a pad):
// from the app shown, or from the home. False while a finger has it.
static int compositor_mobile_opening(int screen)
{
        if (compositor_mobile_switch.tracking)
                return 0;
        if (!compositor.scenes.open || compositor.scenes.screen != screen)
                compositor_mobile_begin(screen, compositor_mobile_front(screen)), compositor_mobile_switch.laid = 0; // the open lays out again
        return 1;
}

// The switcher open: the overview's open, the press and the hover cleared (as compositor_scenes_open clears them).
static void compositor_mobile_opened(void)
{
        compositor.scenes.open = 1, compositor.scenes.drag = 0, compositor.scenes.pressed = 0, compositor.scenes.press_row = COMPOSITOR_NONE;
        compositor_scenes_kept.hover_row = compositor_scenes_kept.hover_card = compositor_scenes_kept.drop_card = COMPOSITOR_NONE;
        compositor_scenes_kept.hover_close = compositor_scenes_kept.held = compositor_scenes_kept.auto_opened = 0;
        compositor_scenes_kept.hover_brush = compositor_scenes_kept.key_brush = -1;
        compositor_scenes_kept.stepped = 0;
}

// The leave over: the screen is the app's or the home's as it is.
static void compositor_mobile_left(void)
{
        struct compositor_mobile_switch *sw = &compositor_mobile_switch;

        compositor_mobile_damage();
        sw->leaving = 0, sw->leave_count = 0, sw->target = COMPOSITOR_NONE, sw->laid = 0;
        sw->leave = sw->leave_speed = 0, sw->leave_stepped = 0;
}

// The hand let go of with no more to do: a card it held goes back to its place.
static void compositor_mobile_hand_drop(void)
{
        struct compositor_mobile_switch *sw = &compositor_mobile_switch;

        if (sw->hand && compositor.swipe.state == COMPOSITOR_SWIPE_CARD)
                compositor.swipe.state = COMPOSITOR_SWIPE_SWIPED;
        sw->hand = 0, sw->hand_row = COMPOSITOR_NONE;
        if (!sw->flying)
                sw->lift_goal = 0, sw->lift_stepped = 0;
}

/*
        The place on the home an app was started from, on the screen (compositor_mobile_open kept it): while the row is the window it was
        kept for, the home is up and its places have not moved since (start_moves: the home's apps scrolled or laid out anew).
*/
static int compositor_mobile_place(int row, int out[4])
{
        int home = compositor_mobile_home_row();

        if (row < 0 || row >= COMPOSITOR_ROWS || home < 0 || !compositor.table || !compositor_mobile.place || compositor_mobile.place[row][2] <= 0 ||
            compositor_mobile.place_made[row] != compositor.made[row] ||
            compositor_mobile.place_moves[row] != __atomic_load_n(&compositor.table->start_moves, __ATOMIC_ACQUIRE))
                return 0;
        memory_copy(out, compositor_mobile.place[row], 4 * sizeof(int));
        out[0] += compositor.x[home], out[1] += compositor.y[home];
        return 1;
}

/*
        An app shown from the home (manage.c compositor_space_activate: the screen's desktop Scene to the app's fullscreen one): started
        from the home a moment ago (the launcher's ui_app_started_from, which the table keeps until it is taken here), it grows out of the
        symbol it was started from over the home, as a leave to an app grows its card, in place of the roll; a tile's place is kept as
        the app's, to go back into as it goes home. Answers whether it grows.
*/
static int compositor_mobile_open(int screen, int row)
{
        struct compositor_mobile_switch *sw = &compositor_mobile_switch;
        int box[4], s[4], home = compositor_mobile_home_row();
        unsigned int from = 0, stays = 0;
        unsigned long long at;
        positive now;

        // A leave to an app is under way and shows it (its reveal is what asks); a finger has the switcher.
        if (!compositor.mobile || home < 0 || !compositor_mobile_holds(row) || sw->leaving == 1 || sw->tracking ||
            !(at = windows_start_from_take(compositor.table, box, &from, &stays)) || (int)from - 1 != home)
                return 0;
        now = clock_monotonic_nanoseconds();
        if (now < at || now - at > WINDOWS_STARTING_NS || compositor_screen_of(home) != screen)
                return 0;
        memory_copy(compositor_mobile.place[row], box, sizeof(box));
        compositor_mobile.place[row][2] = stays ? box[2] : 0, compositor_mobile.place_made[row] = compositor.made[row];
        compositor_mobile.place_moves[row] = __atomic_load_n(&compositor.table->start_moves, __ATOMIC_ACQUIRE);
        if (sw->leaving) // the way home of the app before, ended where it goes
                compositor_mobile_left();
        if (!compositor_glides() || compositor_scenes_shown())
                return 0;
        compositor.scenes.screen = screen;
        if (!compositor_mobile_screen(s))
                return 0;
        box[0] += compositor.x[home], box[1] += compositor.y[home];
        sw->anchor = COMPOSITOR_NONE, sw->laid = 0, sw->leave_row[0] = row;
        memory_copy(sw->left[0], box, sizeof(box)), memory_copy(sw->cell[0], box, sizeof(box)), memory_copy(sw->to[0], s, sizeof(s));
        sw->leaving = 1, sw->target = row, sw->leave_count = 1, sw->dim = 0;
        sw->leave = 0, sw->leave_speed = 0, sw->leave_stepped = 0;
        compositor_mobile_damage();
        return 1;
}

/*
        Leave the switcher (or the finger's way up) to an app's row, or home (COMPOSITOR_NONE), the leave's share starting at speed (its
        units a second, a flick's). The app's Scene or the desktop's is shown at once, under the leave.
*/
static void compositor_mobile_leave(int row, b64 speed)
{
        struct compositor_mobile_switch *sw = &compositor_mobile_switch;
        unsigned int n = compositor.scenes.windows;
        int screen = compositor.scenes.screen, a = -1;

        if (sw->leaving)
                compositor_mobile_left();
        compositor_mobile_hand_drop();
        sw->dim = compositor_mobile_dim();
        for (unsigned int i = 0; i < n; i++)
        {
                compositor_mobile_drawn(i, sw->left[i]);
                compositor_mobile_base(i, sw->cell[i]);
                sw->leave_row[i] = compositor.scenes.row[i];
                if (compositor.scenes.row[i] == row)
                        a = (int)i;
        }
        if (a >= 0)
        {
                int r[4] = {compositor.x[row], compositor.y[row], (int)compositor.w[row], (int)compositor.h[row]};

                for (unsigned int i = 0; i < n; i++)
                        compositor_scenes_in_card(sw->left[a], r, sw->left[i], sw->to[i]);
        }
        else
                for (unsigned int i = 0; i < n; i++)
                {
                        const int *l = sw->left[i];

                        // The app the switcher grew from goes back into its tile where it has one; any other shrinks to nothing.
                        if (sw->leave_row[i] == sw->anchor && compositor_mobile_place(sw->anchor, sw->to[i]))
                                continue;
                        sw->to[i][0] = l[0] + l[2] / 2, sw->to[i][1] = l[1] + l[3] / 4, sw->to[i][2] = sw->to[i][3] = 0;
                }
        sw->leaving = a >= 0 ? 1 : 2, sw->target = a >= 0 ? row : COMPOSITOR_NONE, sw->leave_count = (int)n;
        sw->leave = 0, sw->leave_speed = speed < 0 ? 0 : speed, sw->leave_stepped = 0;
        sw->tracking = 0, sw->over = sw->over_speed = sw->aside = sw->aside_speed = 0;
        sw->lift_row = COMPOSITOR_NONE, sw->flying = 0, sw->lift = sw->lift_speed = 0;
        if (compositor.swipe.state == COMPOSITOR_SWIPE_TRACK || compositor.swipe.state == COMPOSITOR_SWIPE_CARD)
                compositor.swipe.state = COMPOSITOR_SWIPE_SWIPED;
        compositor_scenes_close();
        compositor.scenes.open = 0, compositor.scenes.drag = 0;
        compositor_scenes_kept.shown = 0, compositor_scenes_kept.speed = 0, compositor_scenes_kept.stepped = 0;
        if (sw->target >= 0)
                compositor_reveal(sw->target);
        else
                compositor_mobile_go_home(screen);
        if (!compositor_glides() || !n)
                compositor_mobile_left();
        compositor_mobile_damage();
}

/*
        Home: the screen's desktop Scene shown, which the home is the ground of: from an app, the app shrinks into it; from the switcher,
        its cards do. Answers whether mobile mode took the ask; with no home up (no launcher kept), the launcher is started as without
        it, and becomes the home as it is taken.
*/
static int compositor_mobile_home(int screen)
{
        int front;

        if (!compositor.mobile || compositor_mobile_home_row() < 0)
                return 0;
        feedback_feel(FEEDBACK_TICK);
        // Home puts the keyboard on the screen away and lets its field go: it does not come back with the app, nor up in the home.
        if (compositor.osk_shown)
                compositor_osk_dismiss(-1);
        screen = screen >= 0 && screen < compositor_output_count() ? screen : 0;
        if (compositor_scenes_shown() && compositor.scenes.screen == screen && !compositor_mobile_switch.leaving)
                return compositor_mobile_leave(COMPOSITOR_NONE, 0), 1;
        if (compositor_glides() && (front = compositor_mobile_front(screen)) >= 0)
        {
                compositor_mobile_begin(screen, front);
                compositor_mobile_leave(COMPOSITOR_NONE, 0);
                return 1;
        }
        if (compositor_mobile_switch.leaving)
                compositor_mobile_left();
        compositor_mobile_go_home(screen);
        return 1;
}

/* ---- the finger from the bottom edge ---- */

static int compositor_mobile_track_move(int x, int y, positive now);

/*
        A swipe up from the bottom edge decided (input.c compositor_swipe_act): the finger brings the switcher up from the app shown, or
        from the home. Answers 1 while the finger has it, 2 when the swipe was done at once (from the switcher open: home; from a home with
        no app to show: nothing), 0 outside mobile mode.
*/
static int compositor_mobile_track_begin(int screen, int x0, int y0, int x, int y, positive now)
{
        struct compositor_mobile_switch *sw = &compositor_mobile_switch;
        int s[4], a;

        feedback_feel(FEEDBACK_TICK);

        if (!compositor.mobile || screen < 0 || screen >= compositor_output_count())
                return 0;
        // The way to another app or home: the keyboard on the screen goes and its field lets the keys go (compositor_mobile_home).
        if (compositor.osk_shown)
                compositor_osk_dismiss(-1);
        if (compositor.scenes.open && compositor.scenes.screen == screen)
                return compositor_mobile_leave(COMPOSITOR_NONE, 0), 2;
        compositor_mobile_begin(screen, compositor_mobile_front(screen));
        if (!compositor.scenes.windows || !compositor_mobile_screen(s))
                return 2;
        a = compositor_mobile_index(sw->anchor);
        // How far the finger goes for all of the share: the anchor's foot to its card's foot, or a third of the screen from the home.
        sw->span = a >= 0 ? compositor.y[sw->anchor] + (int)compositor.h[sw->anchor] - (compositor.scenes.rect[a][1] + compositor.scenes.rect[a][3]) : s[3] / 3;
        sw->span = sw->span > 0 ? sw->span : 1;
        sw->tracking = 1, sw->pinned = 0, sw->x0 = x0, sw->y0 = y0, sw->x = x, sw->y = y;
        sw->rest_y = sw->last_y = y, sw->rest_at = sw->last_at = now, sw->speed = 0;
        compositor.scenes.drag = 1, compositor.scenes.progress = 0, compositor.scenes.velocity = 0;
        compositor_scenes_kept.speed = 0, compositor_scenes_kept.stepped = 0;
        compositor_mobile_track_move(x, y, now);
        return 1;
}

// The finger moved: the share it has brought up, the anchor with it, and where it last came to rest. False once it has no more to do
// (the switcher opened under it).
static int compositor_mobile_track_move(int x, int y, positive now)
{
        struct compositor_mobile_switch *sw = &compositor_mobile_switch;
        long long t;
        int slop = ui_touch_slop(compositor.scale);

        if (!sw->tracking)
                return 0;
        compositor_mobile_sample(&sw->speed, &sw->last_y, &sw->last_at, y, now);
        t = (long long)(sw->y0 - y) * UI_ONE / sw->span;
        t = t < 0 ? 0 : t > COMPOSITOR_MOBILE_OVER ? COMPOSITOR_MOBILE_OVER : t;
        sw->t = (b64)t, sw->x = x, sw->y = y;
        if (y - sw->rest_y > slop || sw->rest_y - y > slop)
                sw->rest_y = y, sw->rest_at = now;
        compositor_scenes_kept.shown = (sw->t > UI_ONE ? UI_ONE : sw->t) * 1000;
        compositor.scenes.progress = (int)((sw->t > UI_ONE ? UI_ONE : sw->t) * COMPOSITOR_SCENES_PROGRESS_ONE / UI_ONE);
        compositor_mobile_damage();
        return 1;
}

// The finger's share handed to the springs: the overview's share from where the finger left it at speed, and the anchor's way past
// its card and aside of it from where they are, back to none.
static void compositor_mobile_track_hand_on(b64 speed)
{
        struct compositor_mobile_switch *sw = &compositor_mobile_switch;
        b64 t = sw->t;

        sw->tracking = sw->pinned = 0, compositor.scenes.drag = 0;
        compositor_scenes_kept.shown = (t > UI_ONE ? UI_ONE : t) * 1000, compositor_scenes_kept.speed = speed, compositor_scenes_kept.stepped = 0;
        sw->over = t > UI_ONE ? (t - UI_ONE) * 1000 : 0, sw->over_speed = 0, sw->over_stepped = 0;
        sw->aside = (b64)(sw->x - sw->x0) << UI_Q, sw->aside_speed = 0, sw->aside_stepped = 0;
        compositor_mobile_damage();
}

/*
        The finger held still on its way up: the switcher is what its letting go opens (compositor_mobile_track_end), and a tick says
        so. The finger keeps the cards: they go on following it, up, down and aside, at each of its reports, where they were handed to
        the springs at the hold and the finger's way on was no more its, so a slow hand's cards stopped under it and went their own way.
*/
static void compositor_mobile_pin(void)
{
        compositor_mobile_switch.pinned = 1;
        feedback_feel(FEEDBACK_TICK);
}

// The finger let go on its way up (or lost): a flick up, or let go high and not coming down, goes home from an app; from the home, a
// finger let go past half the way opens the switcher; a finger held on its way (pinned) opens it unless it is flung back down;
// anything else goes back.
static void compositor_mobile_track_end(positive now, int lost)
{
        struct compositor_mobile_switch *sw = &compositor_mobile_switch;
        int flick = COMPOSITOR_MOBILE_FLICK_DP * compositor.scale / 100, speed = now > sw->last_at + COMPOSITOR_MOBILE_STALE_NS ? 0 : sw->speed, s[4];

        if (!sw->tracking)
                return;
        if (lost)
                speed = 0;
        if (sw->pinned && (lost || speed > -flick) && !(compositor_mobile_index(sw->anchor) >= 0 && speed > flick))
        {
                compositor_mobile_track_hand_on(compositor_mobile_share_speed(speed, sw->span));
                compositor_mobile_opened();
                return;
        }
        if (lost)
                ;
        else if (compositor_mobile_index(sw->anchor) >= 0 && (speed > flick || (sw->t >= COMPOSITOR_MOBILE_HOME_LEAST && speed > -flick / 2)))
        {
                compositor_mobile_leave(COMPOSITOR_NONE, compositor_mobile_share_speed(speed, compositor_mobile_screen(s) ? s[3] / 2 : sw->span));
                return;
        }
        else if (compositor_mobile_index(sw->anchor) < 0 && (speed > flick || (sw->t >= UI_ONE / 2 && speed > -flick / 2)))
        {
                compositor_mobile_track_hand_on(compositor_mobile_share_speed(speed, sw->span));
                compositor_mobile_opened();
                return;
        }
        compositor_mobile_track_hand_on(compositor_mobile_share_speed(speed, sw->span));
}

/* ---- the card in hand ---- */

// The card drawn under a point, the topmost (the lifted one, then the anchor, then the others): its row, or COMPOSITOR_NONE.
static int compositor_mobile_card_at(int x, int y)
{
        int found = COMPOSITOR_NONE, r[4];

        for (unsigned int i = 0; i < compositor.scenes.windows; i++)
        {
                int row = compositor.scenes.row[i];

                compositor_mobile_drawn(i, r);
                if (x < r[0] || y < r[1] || x >= r[0] + r[2] || y >= r[1] + r[3])
                        continue;
                if (found == COMPOSITOR_NONE || row == compositor_mobile_switch.lift_row ||
                    (row == compositor_mobile_switch.anchor && found != compositor_mobile_switch.lift_row))
                        found = row;
        }
        return found;
}

// A card's close: asked of its app as a window's close button asks (compositor_close), and the others close up; none left, home.
static void compositor_mobile_card_close(int row)
{
        struct compositor_mobile_switch *sw = &compositor_mobile_switch;

        sw->flying = 0, sw->lift_row = COMPOSITOR_NONE, sw->lift = sw->lift_speed = sw->lift_goal = 0, sw->lift_stepped = 0;
        if (row >= 0 && row < COMPOSITOR_ROWS && compositor.showing[row])
                compositor_close(row);
        compositor_mobile_relayout();
        compositor_mobile_damage();
        if (!compositor.scenes.windows && compositor.scenes.open)
                compositor_mobile_leave(COMPOSITOR_NONE, 0);
}

// A card sent off the top at speed (Q30 pixels a second, up is less), to be closed as it leaves the screen.
static void compositor_mobile_card_fly(int row, b64 speed)
{
        struct compositor_mobile_switch *sw = &compositor_mobile_switch;
        int i = compositor_mobile_index(row), s[4], r[4];

        if (sw->flying && sw->lift_row != row)
                compositor_mobile_card_close(sw->lift_row), i = compositor_mobile_index(row);
        if (i < 0 || !compositor_mobile_screen(s))
                return;
        compositor_mobile_base((unsigned int)i, r);
        sw->fly_reach = r[1] + r[3] - s[1];
        if (!compositor_glides())
        {
                compositor_mobile_card_close(row);
                return;
        }
        sw->lift_row = row, sw->flying = 1;
        sw->lift_goal = -((b64)(sw->fly_reach + sw->fly_reach / 4) << UI_Q), sw->lift_speed = speed, sw->lift_stepped = 0;
        compositor_mobile_damage();
}

// A hand lands on the open switcher: a card, or the ground between them. A finger at the bottom edge is the edge's (home). Answers
// whether the switcher took it.
static int compositor_mobile_card_press(int x, int y, positive now, int mouse)
{
        struct compositor_mobile_switch *sw = &compositor_mobile_switch;
        int s[4], band = UI_EDGE_BAND * compositor.scale / 100;

        if (!compositor.mobile || !compositor.scenes.open || sw->leaving || sw->tracking || !compositor_mobile_screen(s) || x < s[0] || y < s[1] ||
            x >= s[0] + s[2] || y >= s[1] + s[3] || (!mouse && y >= s[1] + s[3] - band))
                return 0;
        if (sw->flying)
                compositor_mobile_card_close(sw->lift_row);
        sw->hand = 1, sw->hand_mouse = mouse, sw->hand_row = compositor_mobile_card_at(x, y);
        sw->hand_x0 = sw->x = x, sw->hand_y0 = sw->y = y, sw->hand_moved = 0;
        sw->last_y = y, sw->last_at = now, sw->speed = 0;
        if (sw->hand_row != COMPOSITOR_NONE)
        {
                // A card caught on its way back is held from where it is.
                if (sw->lift_row == sw->hand_row)
                        sw->hand_y0 -= (int)(sw->lift >> UI_Q) * (sw->lift < 0 ? 1 : 4);
                else
                        sw->lift = 0;
                sw->lift_row = sw->hand_row, sw->lift_speed = 0, sw->lift_stepped = 0;
        }
        return 1;
}

// The hand moved: past the slop, the card it holds follows it up (and down a quarter as far, held back).
static int compositor_mobile_card_move(int x, int y, positive now)
{
        struct compositor_mobile_switch *sw = &compositor_mobile_switch;
        int dy = y - sw->hand_y0, slop = ui_touch_slop(compositor.scale);

        if (!sw->hand)
                return 0;
        compositor_mobile_sample(&sw->speed, &sw->last_y, &sw->last_at, y, now);
        sw->x = x, sw->y = y;
        if (!sw->hand_moved && (x - sw->hand_x0 > slop || sw->hand_x0 - x > slop || dy > slop || -dy > slop))
                sw->hand_moved = 1;
        if (sw->hand_moved && sw->hand_row != COMPOSITOR_NONE && sw->lift_row == sw->hand_row)
        {
                sw->lift = (b64)(dy < 0 ? dy : dy / 4) << UI_Q;
                compositor_mobile_damage();
        }
        return 1;
}

// The hand let go: a tap on a card is its app, a tap on the ground or a swipe up it is home; a card lifted a third of its height or
// flicked up flies off and its app closes, and otherwise goes back to its place.
static void compositor_mobile_card_release(positive now)
{
        struct compositor_mobile_switch *sw = &compositor_mobile_switch;
        int row = sw->hand_row, i = compositor_mobile_index(row), r[4], flick = COMPOSITOR_MOBILE_FLICK_DP * compositor.scale / 100;
        int speed = now > sw->last_at + COMPOSITOR_MOBILE_STALE_NS ? 0 : sw->speed, slop = ui_touch_slop(compositor.scale);

        if (!sw->hand)
                return;
        sw->hand = 0, sw->hand_row = COMPOSITOR_NONE;
        if (!sw->hand_moved)
        {
                compositor_mobile_leave(i >= 0 ? row : COMPOSITOR_NONE, 0);
                return;
        }
        if (i < 0)
        {
                if (sw->hand_y0 - sw->y > 4 * slop || speed > flick)
                        compositor_mobile_leave(COMPOSITOR_NONE, 0);
                return;
        }
        compositor_mobile_base((unsigned int)i, r);
        if (-(int)(sw->lift >> UI_Q) > r[3] / 3 || speed > flick)
                compositor_mobile_card_fly(row, -((b64)speed << UI_Q));
        else
                sw->lift_goal = 0, sw->lift_speed = -((b64)speed << UI_Q), sw->lift_stepped = 0;
        compositor_mobile_damage();
}

// The overview's button in mobile mode (scenes.c compositor_scenes_button): the left button is a hand as a finger is, the middle
// button sends the card under it away, and the right button goes back.
static void compositor_mobile_button(unsigned int code, int down)
{
        positive now = clock_monotonic_nanoseconds();
        int row;

        if (code == COMPOSITOR_BTN_LEFT)
        {
                if (down)
                        compositor_mobile_card_press(compositor.pointer_x, compositor.pointer_y, now, 1);
                else if (compositor_mobile_switch.hand && compositor_mobile_switch.hand_mouse)
                        compositor_mobile_card_move(compositor.pointer_x, compositor.pointer_y, now), compositor_mobile_card_release(now);
        }
        else if (down && code == COMPOSITOR_BTN_MIDDLE)
        {
                if ((row = compositor_mobile_card_at(compositor.pointer_x, compositor.pointer_y)) != COMPOSITOR_NONE && !compositor_mobile_switch.hand)
                        compositor_mobile_card_fly(row, 0);
        }
        else if (down)
                compositor_scenes_close();
}

// The pointer each pass while the switcher is open: a card held by it follows it.
static void compositor_mobile_pointer(positive now)
{
        struct compositor_mobile_switch *sw = &compositor_mobile_switch;

        if (sw->hand && sw->hand_mouse && (compositor.pointer_x != sw->x || compositor.pointer_y != sw->y))
                compositor_mobile_card_move(compositor.pointer_x, compositor.pointer_y, now);
}

// A finger lost (the touch screen dropped its reports): a finger's way up goes back, a card in hand goes back to its place.
static void compositor_mobile_touch_lost(positive now)
{
        if (compositor_mobile_switch.tracking)
                compositor_mobile_track_end(now, 1);
        if (compositor_mobile_switch.hand && !compositor_mobile_switch.hand_mouse)
                compositor_mobile_hand_drop();
}

// Everything of the switcher let go at once (scenes.c compositor_scenes_shut: the screens changed, or mobile mode turned off).
static void compositor_mobile_reset(void)
{
        struct compositor_mobile_switch *sw = &compositor_mobile_switch;

        if (compositor.swipe.state == COMPOSITOR_SWIPE_TRACK || compositor.swipe.state == COMPOSITOR_SWIPE_CARD)
                compositor.swipe.state = COMPOSITOR_SWIPE_SWIPED;
        if (sw->flying && sw->lift_row >= 0 && sw->lift_row < COMPOSITOR_ROWS && compositor.showing[sw->lift_row])
                compositor_close(sw->lift_row);
        sw->tracking = sw->pinned = sw->leaving = sw->hand = sw->flying = sw->laid = 0, sw->leave_count = 0;
        sw->anchor = sw->target = sw->hand_row = sw->lift_row = COMPOSITOR_NONE;
        sw->over = sw->over_speed = sw->aside = sw->aside_speed = sw->lift = sw->lift_speed = sw->lift_goal = sw->leave = sw->leave_speed = 0;
        sw->glide = COMPOSITOR_SCENES_FULL, sw->glide_speed = 0;
        sw->over_stepped = sw->aside_stepped = sw->lift_stepped = sw->leave_stepped = sw->glide_stepped = 0;
}

/* ---- the switcher's motion and its frames ---- */

// Before a frame, every pass while mobile mode is on (scenes.c compositor_scenes_tick): a finger held still opens the switcher, and
// the springs step: the glide, the anchor's way back, the card lifted (its close as it leaves the top), the leave.
static void compositor_mobile_step(positive now)
{
        struct compositor_mobile_switch *sw = &compositor_mobile_switch;
        int moved = 0;

        if (sw->tracking && !sw->pinned && sw->t >= COMPOSITOR_MOBILE_PIN_LEAST && now >= sw->rest_at + COMPOSITOR_MOBILE_HOLD_NS)
                compositor_mobile_pin();
        moved |= compositor_mobile_spring(&sw->glide, &sw->glide_speed, &sw->glide_stepped, COMPOSITOR_SCENES_FULL, now);
        moved |= compositor_mobile_spring(&sw->over, &sw->over_speed, &sw->over_stepped, 0, now);
        moved |= compositor_mobile_spring(&sw->aside, &sw->aside_speed, &sw->aside_stepped, 0, now);
        if (sw->lift_row != COMPOSITOR_NONE && !(sw->hand && sw->hand_row == sw->lift_row))
        {
                moved |= compositor_mobile_spring(&sw->lift, &sw->lift_speed, &sw->lift_stepped, sw->lift_goal, now);
                if (sw->flying && (-(int)(sw->lift >> UI_Q) >= sw->fly_reach || sw->lift == sw->lift_goal))
                        compositor_mobile_card_close(sw->lift_row);
                else if (!sw->flying && !sw->lift && !sw->lift_speed)
                        sw->lift_row = COMPOSITOR_NONE;
        }
        if (sw->leaving)
        {
                moved = 1;
                if (!compositor_mobile_spring(&sw->leave, &sw->leave_speed, &sw->leave_stepped, COMPOSITOR_SCENES_FULL, now) || sw->leave >= COMPOSITOR_SCENES_FULL)
                        compositor_mobile_left();
        }
        if (moved)
                compositor_mobile_damage();
}

// When the loop is owed its next pass for the switcher: a frame after the last present while a spring is on its way, and the moment a
// finger at rest would open the switcher.
static positive compositor_mobile_due(positive now)
{
        struct compositor_mobile_switch *sw = &compositor_mobile_switch;
        positive period = compositor.period ? compositor.period : 16666667ull, frame = compositor.presented + period > now ? compositor.presented + period : now;

        if (sw->leaving || sw->glide != COMPOSITOR_SCENES_FULL || sw->glide_speed || sw->over || sw->over_speed || sw->aside || sw->aside_speed ||
            (sw->lift_row != COMPOSITOR_NONE && !(sw->hand && sw->hand_row == sw->lift_row)))
                return frame;
        if (sw->tracking && !sw->pinned)
                return sw->rest_at + COMPOSITOR_MOBILE_HOLD_NS > now ? sw->rest_at + COMPOSITOR_MOBILE_HOLD_NS : now;
        return 0;
}

/*
        A card's frames at r (the app's, then its own windows' over it, a dialog's, cut to it): the app's picture moved and scaled by the
        overview's put. Its corners are none at the whole screen and the kit's radius at its size in the layout (cell), less as it is
        smaller, and its line is the kit's unlit line once it is off the screen's edges. Answers how many frames.
*/
static unsigned int compositor_mobile_card_frames(int row, const int r[4], const int cell[4], const int s[4], const int clip[4], int scale,
                                                  struct compositor_frame *frames, unsigned int *rows, unsigned int at, unsigned int room)
{
        unsigned int own = at, made;
        int from[4], cut[4], radius = UI_RADIUS * scale / 100, rad;
        long long k;

        if (row < 0 || row >= COMPOSITOR_ROWS || !compositor.showing[row] || r[2] <= 0 || r[3] <= 0 ||
            !(made = compositor_scenes_own(row, frames, rows, at, room)))
                return 0;
        // The window's place is what the card is drawn from, so a picture shown at its own size inside it (manage.c's ask not yet
        // answered, compositor_picture_stale) or fitted in it keeps its place and its proportions on the card, and is never stretched.
        from[0] = compositor.x[row], from[1] = compositor.y[row], from[2] = (int)compositor.w[row], from[3] = (int)compositor.h[row];
        k = s[2] > cell[2] ? (long long)(s[2] - r[2]) * 1024 / (s[2] - cell[2]) : 1024;
        k = k < 0 ? 0 : k > 1024 ? 1024 : k;
        rad = r[2] < cell[2] && cell[2] > 0 ? (int)((long long)radius * r[2] / cell[2]) : (int)(radius * k / 1024);
        at = own + compositor_scenes_put(&frames[own], made, from, r, clip, rad, k && !compositor_bare() ? compositor_line_px(scale) : 0);
        cut[0] = r[0] > clip[0] ? r[0] : clip[0], cut[1] = r[1] > clip[1] ? r[1] : clip[1];
        cut[2] = r[0] + r[2] < clip[2] ? r[0] + r[2] : clip[2], cut[3] = r[1] + r[3] < clip[3] ? r[1] + r[3] : clip[3];
        for (unsigned int k2 = 0; k2 < compositor.stacked && at < room && cut[2] > cut[0] && cut[3] > cut[1]; k2++)
        {
                int child = (int)compositor.stack[k2];
                unsigned int sub = at, more;

                if (child == row || !compositor.showing[child] || compositor_owner[child] != row + 1 ||
                    (compositor.state[child] & (WINDOW_MINIMIZED | WINDOW_CLOSING)) || !(more = compositor_scenes_own(child, frames, rows, at, room)))
                        continue;
                at = sub + compositor_scenes_put(&frames[sub], more, from, r, cut, 0, 0);
        }
        return at - own;
}

/*
        The dim over the ground under the switcher, laid as the ground and the home are (compose.c compositor_dim) where the processor
        composes the present: the frames under the switcher's on its room (frames before at) are the home alone, or none, and lie
        inside it. Answers whether it is laid so; where it is not (the card composes, or something else lies under the cards), the
        dim is a tint over the room as it was, the cards drawn again over it.
*/
static int compositor_mobile_dim_under(struct compositor_frame *frames, unsigned int at, const int s[4], unsigned int dark)
{
        int under = -1;

#ifdef MOONWATER_GPU_C
        if (compositor_gpu_state.up)
                return 0;
#endif
        if (!dark)
                return 0;
        for (unsigned int i = 0; i < at; i++)
        {
                int x, y, w, h;

                compositor_outline(&frames[i], &x, &y, &w, &h);
                if (w <= 0 || h <= 0 || x >= s[0] + s[2] || y >= s[1] + s[3] || x + w <= s[0] || y + h <= s[1])
                        continue;
                if (under >= 0 || x < s[0] || y < s[1] || x + w > s[0] + s[2] || y + h > s[1] + s[3] || frames[i].layer || frames[i].shaped ||
                    !compositor_mobile_is_home(frames[i].row_plus1 - 1))
                        return 0;
                under = (int)i;
        }
        if (under >= 0)
                frames[under].dim = 1;
        compositor_dim.dark = dark > 255 ? 255 : dark;
        compositor_dim.rect[0] = s[0], compositor_dim.rect[1] = s[1], compositor_dim.rect[2] = s[0] + s[2], compositor_dim.rect[3] = s[1] + s[3];
        return 1;
}

/*
        The switcher's frames (scenes.c compositor_scenes_frames asks here in mobile mode): the dim over the ground, then the cards, the
        oldest first, the anchor (or the app a leave goes to) over them and the card lifted over all.
*/
static unsigned int compositor_mobile_frames(struct compositor_frame *frames, unsigned int *rows, unsigned int at, unsigned int room)
{
        struct compositor_mobile_switch *sw = &compositor_mobile_switch;
        unsigned int start = at, n = sw->leaving ? (unsigned int)sw->leave_count : compositor.scenes.windows, *order = sw->order, k = 0;
        int s[4], clip[4], scale = compositor_mobile_scale(), top = sw->leaving ? sw->target : sw->anchor, lifted = sw->leaving ? COMPOSITOR_NONE : sw->lift_row;
        b64 dim = compositor_mobile_dim(), h = sw->leave >= COMPOSITOR_SCENES_FULL ? UI_ONE : sw->leave / 1000;
        unsigned int filler = n ? (unsigned int)(sw->leaving ? sw->leave_row[0] : compositor.scenes.row[0]) : 0;

        if (!compositor_mobile_screen(s))
                return 0;
        clip[0] = s[0], clip[1] = s[1], clip[2] = s[0] + s[2], clip[3] = s[1] + s[3];
        if (dim > 0 && compositor_mobile_dim_under(frames, at, s, (unsigned int)((COMPOSITOR_MOBILE_DIM * dim) >> UI_Q)))
                ;
        else if (dim > 0 && at < room)
        {
                struct compositor_frame *f = &frames[at];

                memory_zero(f, sizeof(*f));
                f->scale = scale, f->layer = 1;
                memory_copy(f->preview, s, sizeof(f->preview));
                f->preview_ink = (unsigned int)((COMPOSITOR_MOBILE_DIM * dim) >> UI_Q) << 24;
                rows[at++] = filler;
        }
        for (unsigned int i = n; i--;)
        {
                int row = sw->leaving ? sw->leave_row[i] : compositor.scenes.row[i];

                if (row != top && row != lifted)
                        order[k++] = i;
        }
        for (unsigned int i = 0; i < n; i++)
        {
                int row = sw->leaving ? sw->leave_row[i] : compositor.scenes.row[i];

                if (row == top && row != lifted)
                        order[k++] = i;
        }
        for (unsigned int i = 0; i < n; i++)
                if (!sw->leaving && compositor.scenes.row[i] == lifted)
                        order[k++] = i;
        for (unsigned int j = 0; j < k; j++)
        {
                unsigned int i = order[j];
                int r[4], cell[4];

                if (sw->leaving)
                {
                        canvas_tween_rect(r, sw->left[i], sw->to[i], h);
                        at += compositor_mobile_card_frames(sw->leave_row[i], r, sw->cell[i], s, clip, scale, frames, rows, at, room);
                        continue;
                }
                compositor_mobile_drawn(i, r);
                compositor_mobile_base(i, cell);
                at += compositor_mobile_card_frames(compositor.scenes.row[i], r, cell, s, clip, scale, frames, rows, at, room);
        }
        return at - start;
}

// A window's new picture while the switcher is drawn (scenes.c compositor_scenes_took): its card is drawn again, or all of the
// screen while anything of the switcher moves. True when the switcher draws the row or hides it.
static int compositor_mobile_drew(int row)
{
        struct compositor_mobile_switch *sw = &compositor_mobile_switch;
        int app = row >= 0 && row < COMPOSITOR_ROWS && compositor_owner[row] > 0 ? compositor_owner[row] - 1 : row, i = compositor_mobile_index(app), r[4];
        int line = 2 * compositor_line_px(compositor_mobile_scale());

        if (!compositor_scenes_shown() || row < 0 || row >= COMPOSITOR_ROWS)
                return 0;
        if (sw->leaving || sw->tracking || compositor_mobile_due(clock_monotonic_nanoseconds()) || compositor_scenes_kept.speed ||
            compositor_scenes_kept.shown != (compositor.scenes.open ? COMPOSITOR_SCENES_FULL : 0))
                compositor_mobile_damage();
        else if (i >= 0)
                compositor_mobile_drawn((unsigned int)i, r), compositor_damage(r[0] - line, r[1] - line, r[2] + 2 * line, r[3] + 2 * line);
        return compositor_scenes_hides(row);
}

// A window taken (its first frame, manage.c compositor_take_first, or an X window made a toplevel): an app's is a Scene of its own,
// and the launcher kept up is the home where there is none.
static void compositor_mobile_took(int row)
{
        if (row < 0 || row >= COMPOSITOR_ROWS)
                return;
        compositor_mobile_made[row] = 0;
        if (compositor.mobile && compositor_mobile_home_row() < 0 && compositor_mobile_launcher(row))
        {
                compositor_mobile_home_take(row);
                return;
        }
        if (!compositor_mobile_holds(row) || compositor.fullscreen[row])
                return;
        compositor_fullscreen_on(row, compositor_screen_of(row));
        compositor_mobile_made[row] = compositor.fullscreen[row];
}

/*
        The row read again (its group, session.c COMPOSITOR_SET_MOBILE, and at the start once the table is made): turned on, the band is
        the status bar at the top, the windows' room is the screen's safe area under it, the screens take their density's scale and every
        app's window is made fullscreen in that room; turned off, each is put back as it was (a window fullscreen of its own fills its
        screen again) and the band is the desktop's again.
*/
static void compositor_mobile_settings(void)
{
        compositor_mobile_read();
        if (compositor.mobile == compositor_mobile.on)
                return;
        compositor_mobile.on = compositor.mobile;
        // The kit reads it from the window table: its buttons' reserved inset at a window's top right is none in mobile mode.
        if (compositor.table)
                compositor_table_publish(&compositor.table->undecorated, compositor.mobile != 0, 0, 0);
        compositor_sense_settings(); // the device turns the built-in screen, and the backlight follows the light, in mobile mode only
        compositor_mobile_bar();
        if (compositor_scenes_shown())
                compositor_scenes_shut();
        if (!compositor.mobile)
                compositor_mobile_home_let_go();
        if (compositor.card >= 0)
                compositor_scales_take();
        else
                compositor_headless_scale();
        compositor_table_outputs();
        compositor_room_follow();
        for (int row = 0; row < (int)compositor_rows_in_use; row++)
        {
                if (compositor.mobile && compositor_mobile_holds(row) && !compositor.fullscreen[row])
                {
                        compositor_fullscreen_on(row, compositor_screen_of(row));
                        compositor_mobile_made[row] = compositor.fullscreen[row];
                }
                else if (!compositor.mobile && compositor_mobile_made[row])
                {
                        compositor_mobile_made[row] = 0;
                        if (compositor.showing[row] && compositor.fullscreen[row])
                                compositor_fullscreen_off(row);
                }
                else if (!compositor.mobile && compositor.showing[row] && compositor.fullscreen[row])
                        compositor_fullscreen_on(row, compositor_screen_of(row)); // fullscreen of its own: the whole screen again, not the room
                if (compositor.mobile && compositor_mobile_home_row() < 0 && compositor_mobile_launcher(row))
                        compositor_mobile_home_take(row);
        }
        compositor_tabs_changed();
        compositor_damage(0, 0, compositor.width, compositor.height);
}
