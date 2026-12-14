/*
        Mobile mode (the Canvas row Mobile mode, /root/canvas.mobile: auto, on or off). On, the desktop works as a phone does: every app's
        window is a fullscreen Scene of its own (the fullscreen Spaces a game takes, manage.c), there is no taskbar and the room of a
        window is the whole screen, and a screen with no scale of its own set is drawn at its density's (kms.c compositor_density_scale).

        Auto is on where the firmware says the machine is a handset: the device tree's chassis-type, which the tree of every phone the
        arm.mobile kernel boots names (mobile/devices), and which no PC has (a PC's firmware has no device tree, and a board's says
        desktop, embedded or none). It is read once: a machine does not become another.
*/

#define COMPOSITOR_MOBILE_CHASSIS "/sys/firmware/devicetree/base/chassis-type"

static void compositor_headless_scale(void); // compositor.c: a headless screen's scale

static struct compositor_mobile
{
        int handset; // the device tree says handset: -1 before it is read
        int on;      // what the desktop was last made for (compositor.mobile is what is asked)
} compositor_mobile = {-1, 0};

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

// A window taken (its first frame, manage.c compositor_take_first, or an X window made a toplevel): an app's is a Scene of its own.
static void compositor_mobile_took(int row)
{
        if (row < 0 || row >= COMPOSITOR_ROWS)
                return;
        compositor_mobile_made[row] = 0;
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
        }
        compositor_tabs_changed();
        compositor_damage(0, 0, compositor.width, compositor.height);
}
