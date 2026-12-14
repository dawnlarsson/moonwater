/*
        Mobile mode (the Canvas row Mobile mode, /root/canvas.mobile: auto, on or off). On, the desktop works as a phone does: every app's
        window is a fullscreen Scene of its own (the fullscreen Spaces a game takes, manage.c), there is no taskbar and the room of a
        window is the whole screen, and a screen with no scale of its own set is drawn at its density's (kms.c compositor_density_scale).
        The home is the launcher kept up (launcher -k, WINDOW_RESIDENT) made the desktop's ground: the background layer over the whole
        screen, its apps laid out for a finger (launcher.c's home form, which it takes from the layer), never put away; it is what the
        desktop's Scene shows, and the logo key, the launcher's asks and a swipe up go to it.

        Auto is on where the firmware says the machine is a handset: the device tree's chassis-type, which the tree of every phone the
        arm.mobile kernel boots names (mobile/devices), and which no PC has (a PC's firmware has no device tree, and a board's says
        desktop, embedded or none). It is read once: a machine does not become another.
*/

#define COMPOSITOR_MOBILE_CHASSIS "/sys/firmware/devicetree/base/chassis-type"

static void compositor_headless_scale(void); // compositor.c: a headless screen's scale
static void compositor_menu_close(void);     // input.c: the desktop's menu shut

static struct compositor_mobile
{
        int handset;            // the device tree says handset: -1 before it is read
        int on;                 // what the desktop was last made for (compositor.mobile is what is asked)
        int home;               // the launcher's row that is the home, COMPOSITOR_NONE for none
        unsigned int home_made; // and its compositor.made, so a row taken again by another window is not taken for it
        unsigned int home_asks; // what of its asks the home form put aside (WINDOW_DISMISS, WINDOW_NO_TAB), given back as it is let go
} compositor_mobile = {-1, 0, COMPOSITOR_NONE, 0, 0};

// The rows mobile mode made fullscreen, put back as they were when it is turned off; a window fullscreen of its own stays so.
static unsigned char compositor_mobile_made[WINDOWS];

static int compositor_mobile_handset(void)
{
        char kind[16];

        if (compositor_mobile.handset < 0)
        {
                compositor_text(COMPOSITOR_MOBILE_CHASSIS, kind, sizeof(kind));
                // A device tree string ends in its NUL; a line end is taken as its end too.
                compositor_mobile.handset = !memory_compare(kind, "handset", 7) && (!kind[7] || kind[7] == '\n');
        }
        return compositor_mobile.handset;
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
        which gives it no tab and puts it in no Space), which its program reads as the home's form.
*/
static void compositor_mobile_home_take(int row)
{
        int screen = compositor_screen_of(row);

        compositor_mobile.home = row, compositor_mobile.home_made = compositor.made[row];
        compositor_mobile.home_asks = compositor.asks[row] & (WINDOW_DISMISS | WINDOW_NO_TAB);
        compositor.asks[row] &= ~WINDOW_DISMISS;
        if (compositor.state[row] & WINDOW_MINIMIZED)
                compositor.state[row] &= ~WINDOW_MINIMIZED, compositor.table->state[row] = compositor.state[row], compositor.stack_gen++;
        compositor_layer_set(row, WINDOW_LAYER_BACKGROUND, screen < 0 ? 0 : screen);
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
        compositor_float(row);
        compositor_put_away(row);
}

/*
        Home: the screen's desktop Scene shown, which the home is the ground of. Answers whether mobile mode took the ask; with no home up
        (no launcher kept), the launcher is started as without it, and becomes the home as it is taken.
*/
static int compositor_mobile_home(int screen)
{
        unsigned int scene;

        if (!compositor.mobile || compositor_mobile_home_row() < 0)
                return 0;
        compositor_menu_close(), compositor_popups_close(-1, -1);
        screen = screen >= 0 && screen < compositor_output_count() ? screen : 0;
        if ((scene = compositor_space_scene_on(screen)))
                compositor_space_activate(screen, scene);
        return 1;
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
        The row read again (its group, session.c COMPOSITOR_SET_MOBILE, and at the start once the table is made): turned on, the band
        slides away, the windows' room is the screen, the screens take their density's scale and every app's window is made fullscreen;
        turned off, each is put back as it was and the band comes back.
*/
static void compositor_mobile_settings(void)
{
        compositor_mobile_read();
        if (compositor.mobile == compositor_mobile.on)
                return;
        compositor_mobile.on = compositor.mobile;
        taskbar_gone_set(compositor.mobile);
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
                if (compositor.mobile && compositor_mobile_home_row() < 0 && compositor_mobile_launcher(row))
                        compositor_mobile_home_take(row);
        }
        compositor_tabs_changed();
        compositor_damage(0, 0, compositor.width, compositor.height);
}
