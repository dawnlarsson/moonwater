#ifndef MOONWATER_CANVAS_CHARGE
#define MOONWATER_CANVAS_CHARGE

/*
        charge: the charging screen, the one window of a machine a charger started (canvas/machine.h
        machine_charging_only), which the runner opens once the compositor is up. The battery's percent,
        how it charges, and that a hold of the power key starts the machine in full; mobile mode gives it
        the whole screen. The compositor puts the screen out a few seconds after it lights and a tap of
        the power key lights it again; the kernel powers the machine off when the charger is taken away.
        It reads the battery again every CHARGE_LOOK_NS. Its tree and its words are ui.c's.
*/

#define CHARGE_W 360                  // the window's width, in the kit's pixels before the screen's scale, where nothing makes it the screen's
#define CHARGE_LOOK_NS 10000000000ull // how often the battery is read again

struct ui_charge_big
{
        struct ui_view view;
};

static struct
{
        struct window_row own;
        struct ui ui;
        struct ui_charge_big address_to big;
        struct ui_charge_words words;
        int width, height, shown;
        unsigned int ground;
        positive next_look;
        b32 focused, dirty;
} charge;

static struct ui_app charge_app; // defined below, with its callbacks

static fn charge_draw(unsigned int address_to pixels)
{
        struct windows address_to table = charge.own.table;

        ui_begin(&charge.ui, pixels, table->stride, charge.width, charge.height);
        ui_charge_lay(&charge.big->view, &charge.ui, &charge.words, charge.width, -charge.height);
        ui_view_draw(&charge.ui, &charge.big->view, charge.focused);
}

// Nothing on it is pressed, and nothing puts it away: it is the machine's screen until the machine stops.
static b32 charge_event(const struct window_event address_to event)
{
        (void)event;
        return true;
}

static fn charge_language(void)
{
        ui_charge_read(&charge.words);
        charge.dirty = true;
}

// The battery read again when it is due: a picture only when a word changed.
static long charge_tick(long timeout, long address_to other)
{
        positive now = ui_kit_clock();

        (void)other;
        if (now >= charge.next_look)
        {
                struct ui_charge_words before = charge.words;

                ui_charge_read(&charge.words);
                charge.dirty |= !string_equals((string_address)before.percent, (string_address)charge.words.percent) ||
                                !string_equals((string_address)before.state, (string_address)charge.words.state);
                charge.next_look = now + CHARGE_LOOK_NS;
        }
        timeout = ui_deadline_wait(timeout, (b64)now, (b64)charge.next_look);
        return timeout == 0 ? 1 : timeout;
}

static int charge_open(void)
{
        int width = ui_px(&charge.ui, CHARGE_W);

        if (ui_lift_other(&charge.own, (string_address) "charge", false))
                return 0;
        if (!(charge.big = ui_app_map(&charge_app, sizeof(struct ui_charge_big))))
                return 1;
        charge_app.view = &charge.big->view;
        ui_charge_read(&charge.words);
        charge.next_look = ui_kit_clock() + CHARGE_LOOK_NS;
        ui_app_place(&charge_app, width, ui_charge_lay(&charge.big->view, &charge.ui, &charge.words, width, ui_app_room(&charge_app)));
        return -1;
}

static struct ui_app charge_app = {
        .own = &charge.own,
        .ui = &charge.ui,
        .missing = (string_address) "charge: no window: the compositor's desktop is not up\n",
        .title = (string_address) "Charging",
        .name = (string_address) "charge",
        .glass = WINDOW_NO_CLOSE | WINDOW_NO_TAB, // the kit's surface, no close button, no tab
        .nofont = (string_address) "charge: no font to draw with (-f FONT.ttf), pid ",
        .dirty = &charge.dirty,
        .focused = &charge.focused,
        .ground = &charge.ground,
        .open = charge_open,
        .language = charge_language,
        .event = charge_event,
        .tick = charge_tick,
        .width = &charge.width,
        .height = &charge.height,
        .shown = &charge.shown,
        .draw = charge_draw,
};

static b32 charge_main()
{
        memory_zero(&charge, sizeof(charge));
        for (positive at = 1, took; at < (positive)program_argument_count(); at += took ? took : 1)
                took = ui_app_option(&charge_app, at);
        return ui_app_run(&charge_app);
}

#endif // MOONWATER_CANVAS_CHARGE
