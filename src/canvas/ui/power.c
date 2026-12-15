#ifndef MOONWATER_CANVAS_POWER
#define MOONWATER_CANVAS_POWER

/*
        moonwater power: the power window the long press opens (the phone's power key held; its
        line is /moonwater display on; /powerwin, so a dark screen is lit first). Power off, Restart
        and Cancel, on the desktop's glass: nothing dims or blocks, Esc and Cancel put it away, and
        a press outside it puts it away too. Its tree and its ways are ui.c's.
*/

#define POWER_W 260 // the window's width, in the kit's pixels before the screen's scale (the tool is powerwin)

struct ui_power_big
{
        struct ui_view view;
};

static struct
{
        struct window_row own;
        struct ui ui;
        struct ui_power_big address_to big;
        int width, height, shown;
        unsigned int ground;
        b32 focused, dirty, moved;
} powerwin;

static struct ui_app power_app; // defined below, with its callbacks

static fn power_draw(unsigned int address_to pixels)
{
        struct windows address_to table = powerwin.own.table;

        ui_begin(&powerwin.ui, pixels, table->stride, powerwin.width, powerwin.height);
        ui_power_lay(&powerwin.big->view, &powerwin.ui, powerwin.width, -powerwin.height);
        ui_view_draw(&powerwin.ui, &powerwin.big->view, powerwin.focused);
        if (powerwin.moved)
        {
                ui_anchor_set(&power_app.anchor, table, powerwin.own.row, powerwin.width, powerwin.height);
                __atomic_add_fetch(&table->moved[powerwin.own.row], 1u, __ATOMIC_RELEASE);
                powerwin.moved = false;
        }
}

static b32 power_event(const struct window_event address_to event)
{
        p32 asks;

        if (event->type == WINDOW_EVENT_KEY && (event->flags & WINDOW_KEY_DOWN) && event->a == UI_KEY_ESCAPE)
                return false;
        ui_kit.now = (b64)ui_kit_clock();
        ui_power_lay(&powerwin.big->view, &powerwin.ui, powerwin.width, -powerwin.height);
        asks = ui_view_event(&powerwin.ui, &powerwin.big->view, event);
        powerwin.dirty |= (asks & UI_VIEW_DRAW) != 0;
        return !(asks & UI_VIEW_QUIT);
}

static fn power_language(void)
{
        powerwin.dirty = true;
}

static int power_open(void)
{
        int width = ui_px(&powerwin.ui, POWER_W);

        if (ui_lift_other(&powerwin.own, (string_address) "powerwin", false))
                return 0;
        if (!(powerwin.big = ui_app_map(&power_app, sizeof(struct ui_power_big))))
                return 1;
        power_app.view = &powerwin.big->view;
        ui_app_place(&power_app, width, ui_power_lay(&powerwin.big->view, &powerwin.ui, width, ui_app_room(&power_app)));
        return -1;
}

static struct ui_app power_app = {
        .own = &powerwin.own,
        .ui = &powerwin.ui,
        .missing = (string_address) "powerwin: no window: the compositor's desktop is not up\n",
        .title = (string_address) "Power",
        .name = (string_address) "powerwin",
        .glass = WINDOW_GLASS | WINDOW_NO_CLOSE | WINDOW_DISMISS | WINDOW_NO_TAB, // glass over what is under it, no close button, no tab
        .nofont = (string_address) "powerwin: no font to draw with (-f FONT.ttf), pid ",
        .dirty = &powerwin.dirty,
        .focused = &powerwin.focused,
        .ground = &powerwin.ground,
        .open = power_open,
        .language = power_language,
        .event = power_event,
        .dismiss = true, // and by the keys going elsewhere
        .width = &powerwin.width,
        .height = &powerwin.height,
        .shown = &powerwin.shown,
        .draw = power_draw,
};

static b32 power_main()
{
        memory_zero(&powerwin, sizeof(powerwin));
        for (positive at = 1, took; at < (positive)program_argument_count(); at += took ? took : 1)
                took = ui_app_option(&power_app, at);
        return ui_app_run(&power_app);
}

#endif // MOONWATER_CANVAS_POWER
