/*
        The notices popup: the tray's notices dot, pressed, opens it beside the dot (the machine script starts it with -a, when the compositor
        says notices_button). It lists what the board holds (the kernel's notices and the options' issues, the most urgent first, up to six),
        each with its severity in its colour (the taskbar's dot at its start and the word at its right) and, for a kernel notice, how often
        it came and how long since it last did (once or N times, just now or N min ago); then two rows:
        Open System notices, which starts Settings on its System notices page (-n), and Dismiss all, which dismisses the kernel's notices
        (windows_kernel_dismiss; an option's issue stays until it is cleared by its own program). Choosing an item opens Settings the same
        way, but for a network's sign-in, which opens the sign-in window (signin.c). The menu is the kit's (ui_popmenu_*), drawn in this window, which is put away by a press anywhere but on it, by losing the keys
        and by Escape, as the mixer's popup is. Nothing is shown when the board is empty: the dot is not there then.

        The board is read when the popup opens and when the language changes; it is not followed while the popup is up.

        With -c it is the calendar the panel's clock opens (calendar_button): the notifications above a month. The first well lists
        what the board holds, the programs' notifications first (each its program's name, its summary and its body), then the
        kernel's notices and the options' issues (each with how long ago it last came, for a kernel notice), and Clear all, which
        takes the programs' notifications and the kernel's notices off the board. The second is today's date in full, the month
        with its year and the buttons to the month before and after (Page Up and Page Down too), and the month's page (the kit's,
        ui_month_draw: the week from the language's first day, today on the accent). It takes the keys, so Escape puts it away.

            notices [-a] [-c] [-f FONT.ttf] [-b BOLD.ttf]

        One window: a second start finds the first and lifts it. -a opens it beside the cell that was pressed (the compositor leaves its
        rectangle, the edge its band is along and its screen in the table, as it does for the mixer's popup), kept on the screen.

        Dawn Larsson - Apache-2.0 license
        github.com/dawnlarsson/moonwater
*/
#ifndef MOONWATER_CANVAS_NOTICES
#define MOONWATER_CANVAS_NOTICES

#include "../../audio/control.c"
#include "../jingle.c"

#define NOTICES_SHOWN 6              // the items listed, the most urgent first
#define NOTICES_TEXT 512             // a line's bytes, its null with them
#define NOTICES_ID_ITEM 1            // a listed item is id NOTICES_ID_ITEM + its index: chosen, it opens Settings
#define NOTICES_ID_OPEN (NOTICES_ID_ITEM + NOTICES_SHOWN)
#define NOTICES_ID_DISMISS (NOTICES_ID_OPEN + 1)
#define NOTICES_CALENDAR_W 320       // logical px: the calendar's width
#define NOTICES_GLYPH 20             // logical px: an item's symbol
#define NOTICES_TURN 32              // logical px: the month buttons' side

// The calendar's (-c), mapped when it opens: its view, the month buttons and page, and the board's items as it lists them.
struct notices_calendar
{
        struct ui_view view;
        struct ui_control back, ahead;
        struct ui_month month;
        struct ui_rect page;
        struct windows_issues board;
        int year, month_shown;       // the month the page shows
        int listed, clearable;       // the items, and whether any is the kind Clear all takes
        int glyph[WINDOWS_ISSUES];
        unsigned int ink[WINDOWS_ISSUES];
        char app[WINDOWS_ISSUES][WINDOWS_ISSUE_KEY], when[WINDOWS_ISSUES][48];
        char title[WINDOWS_ISSUES][NOTICES_TEXT], body[WINDOWS_ISSUES][NOTICES_TEXT];
        char date[NOTICES_TEXT], heading[NOTICES_TEXT];
};

static struct
{
        struct window_row own;
        struct ui ui;
        struct ui_popmenu menu;
        struct ui_alert alert;
        int alert_kind;
        const char address_to alert_title;
        const char address_to alert_msg;
        struct windows_issues board;
        char text[NOTICES_SHOWN][NOTICES_TEXT], keys[NOTICES_SHOWN][32];
        unsigned int codes[NOTICES_SHOWN]; // each listed item's issue code: a network's sign-in opens the sign-in window, any other Settings
        int width, height, shown, scale_seen;
        unsigned int ground;
        b32 focused, dirty, calendar;
        struct notices_calendar address_to page;
} notices;

static struct ui_app notices_app; // the app, defined with its runner below: its faces (-f, -b) are the ones the Settings it starts is drawn in

/*
        A kernel notice's line: its key and its message, then how often it came and how long ago it last did, each in the form its
        number takes: once or N times, just now (under a minute) or N min ago. times is its count and seconds the time since its last.
*/
static fn notices_said(char address_to into, positive room, const char address_to key, const char address_to message, unsigned int times,
                       unsigned int seconds)
{
        long minutes = (long)(seconds / 60);

        if (times <= 1)
                language_format(into, room, minutes ? WORDS(notices_item_once) : WORDS(notices_item_once_now), (long)key, (long)message, minutes);
        else
                language_format(into, room, minutes ? WORDS(notices_item_times) : WORDS(notices_item_times_now), (long)key, (long)message,
                                (long)times, minutes);
}

// Reads the board and makes the menu: the items (errors before warnings, the board's order within each), then the two rows, each item
// marked with its severity (the taskbar's dot in its colour, and the word).
static void notices_board(void)
{
        int count = 0;
        unsigned int passes[2] = {WINDOWS_ISSUE_ERROR, WINDOWS_ISSUE_WARNING};

        if (!windows_issues_read(notices.own.table, &notices.board))
                memory_zero(&notices.board, sizeof(notices.board));
        memory_zero(&notices.menu, sizeof(notices.menu));
        notices.menu.hot = -1;
        for (int p = 0; p < 2 && count < NOTICES_SHOWN; p++)
                for (int i = 0; i < WINDOWS_ISSUES && count < NOTICES_SHOWN; i++)
                {
                        struct windows_issue *issue = &notices.board.issue[i];
                        char message[NOTICES_TEXT];
                        const char *key;

                        if (!issue->used || issue->severity != passes[p])
                                continue;
                        settings_issue_text(issue, message, sizeof(message));
                        key = (const char *)language_of(issue->key);
                        if (windows_issue_kernel(issue->code)) // the classes the feeder files; every other issue is an option's
                                notices_said(notices.text[count], sizeof(notices.text[count]), key, message, issue->a, issue->b);
                        else
                                language_format(notices.text[count], sizeof(notices.text[count]), WORDS(notices_item), (long)key, (long)message);
                        language_format(notices.keys[count], sizeof(notices.keys[count]), issue->severity == WINDOWS_ISSUE_ERROR
                                        ? WORDS(settings_badge_error) : WORDS(settings_badge_warning));
                        ui_popmenu_add(&notices.menu, notices.text[count], notices.keys[count],
                                       issue->severity == WINDOWS_ISSUE_ERROR ? UI_MENU_ERROR : UI_MENU_WARNING, NOTICES_ID_ITEM + count);
                        notices.codes[count++] = issue->code;
                }
        {
                const struct ui_menu_spec foot[] = {
                    {null, null, UI_MENU_SEPARATOR, 0, !count},
                    {WORDS(notices_open), null, 0, NOTICES_ID_OPEN, false},
                    {WORDS(notices_dismiss), null, 0, NOTICES_ID_DISMISS, !count},
                };

                ui_popmenu_build(&notices.menu, foot, (int)(sizeof(foot) / sizeof(foot[0])));
        }
}

// How long ago a kernel notice last came, in the form its number takes: just now, N min ago, N h ago.
static fn notices_ago(char address_to into, positive room, unsigned int seconds)
{
        if (seconds < 60)
                language_format(into, room, WORDS(calendar_now));
        else if (seconds < 3600)
                language_format(into, room, WORDS(calendar_minutes), (long)(seconds / 60));
        else
                language_format(into, room, WORDS(calendar_hours), (long)(seconds / 3600));
}

// The calendar's items from the board: the programs' notifications (their name, the summary and the body their detail holds, a dash
// apart), then the errors and the warnings of the kernel and the options, each its key's words, its message and, for a kernel notice,
// how long ago it last came.
static fn notices_calendar_read(void)
{
        struct notices_calendar address_to c = notices.page;

        if (!windows_issues_read(notices.own.table, &c->board))
                memory_zero(&c->board, sizeof(c->board));
        c->listed = c->clearable = 0;
        for (int pass = 0; pass < 3; pass++)
                for (int i = 0; i < WINDOWS_ISSUES; i++)
                {
                        const struct windows_issue address_to issue = &c->board.issue[i];
                        b32 note = issue->code == WINDOWS_ISSUE_NOTIFICATION, kernel = windows_issue_kernel(issue->code);
                        int at = c->listed;

                        if (!issue->used || note != !pass || (pass && issue->severity != (pass == 1 ? WINDOWS_ISSUE_ERROR : WINDOWS_ISSUE_WARNING)))
                                continue;
                        c->when[at][0] = c->body[at][0] = 0;
                        c->glyph[at] = UI_ICON_NOTE, c->ink[at] = 0;
                        if (note)
                        {
                                const char address_to dash = (const char address_to)string_find((string_address)issue->detail, (string_address) " - ");
                                positive cut = dash ? (positive)(dash - issue->detail) : string_length((string_address)issue->detail);

                                string_copy_bounded((string_address)c->app[at], (string_address)issue->key, WINDOWS_ISSUE_KEY);
                                string_copy_bounded((string_address)c->title[at], (string_address)issue->detail, cut + 1 < NOTICES_TEXT ? cut + 1 : NOTICES_TEXT);
                                if (dash)
                                        string_copy_bounded((string_address)c->body[at], (string_address)(dash + 3), NOTICES_TEXT);
                        }
                        else
                        {
                                string_copy_bounded((string_address)c->app[at], (string_address)language_of(issue->key), WINDOWS_ISSUE_KEY);
                                settings_issue_text(issue, c->title[at], NOTICES_TEXT);
                                if (kernel)
                                        notices_ago(c->when[at], sizeof(c->when[at]), issue->b);
                                c->glyph[at] = UI_ICON_SETTINGS;
                                c->ink[at] = ui_role(issue->severity == WINDOWS_ISSUE_ERROR ? UI_ERROR : UI_WARNING) | 0xff000000u;
                        }
                        c->clearable |= note || kernel;
                        c->listed++;
                }
}

// Clear all: the kernel's notices leave the board, and each program's notifications (an option's issue stays until its program clears it).
static b32 notices_clear(int unused)
{
        struct notices_calendar address_to c = notices.page;

        (void)unused;
        windows_kernel_dismiss(notices.own.table, KERNEL_NOTICE_ALL);
        for (int i = 0; i < WINDOWS_ISSUES; i++)
                if (c->board.issue[i].used && c->board.issue[i].code == WINDOWS_ISSUE_NOTIFICATION)
                        windows_issue_clear(notices.own.table, c->board.issue[i].key, WINDOWS_ISSUE_NOTIFICATION);
        notices_calendar_read();
        notices.dirty = true;
        return true;
}

// The month before (-1) or after (1).
static b32 notices_turn(int way)
{
        struct notices_calendar address_to c = notices.page;

        c->month_shown += way;
        c->year += c->month_shown < 1 ? -1 : c->month_shown > 12 ? 1 : 0;
        c->month_shown = c->month_shown < 1 ? 12 : c->month_shown > 12 ? 1 : c->month_shown;
        notices.dirty = true;
        return true;
}

// The calendar as a tree, width wide and limit tall (ui_view_begin's): its height. The month's page is the kit's, drawn where the tree puts it.
static int notices_calendar_lay(int width, int limit)
{
        struct notices_calendar address_to c = notices.page;
        struct ui address_to ui = &notices.ui;
        int year = c->year, month = c->month_shown, day = 0, height;

        ui_today(&year, &month, &day);
        ui_month_lay(&c->month, c->year, c->month_shown, language_week(), year, month, day);
        ui_date_line(c->date, sizeof(c->date), year, month, day);
        ui_month_title(&c->month, c->heading, sizeof(c->heading));
        ui_view_begin(&c->view, ui, width, limit);
        ui_col(.class = "flyout")
        {
                ui_col(.class = "well", .shrink = 1)
                {
                        ui_row(.class = "spread")
                        {
                                ui_text(WORDS(calendar_notifications), .class = "title", .grow = 1);
                                ui_button(WORDS(calendar_clear), .class = "ghost", .hidden = !c->clearable, .on = notices_clear);
                        }
                        if (!c->listed)
                                ui_text(WORDS(calendar_empty), .class = "quiet");
                        ui_col(.class = "scroll.gap2")
                                for (int k = 0; k < c->listed; k++)
                                        ui_row(.class = "gap2")
                                        {
                                                ui_glyph(c->glyph[k], .w = NOTICES_GLYPH, .h = NOTICES_GLYPH, .ink = c->ink[k]);
                                                ui_col(.grow = 1)
                                                {
                                                        ui_row(.class = "spread")
                                                        {
                                                                ui_text(c->app[k], .class = "status", .grow = 1);
                                                                ui_text(c->when[k], .class = "status", .hidden = !c->when[k][0]);
                                                        }
                                                        ui_text(c->title[k], .class = "figure");
                                                        ui_text(c->body[k], .class = "quiet", .hidden = !c->body[k][0]);
                                                }
                                        }
                }
                ui_col(.class = "well")
                {
                        ui_text(c->date, .class = "title");
                        ui_row(.class = "spread")
                        {
                                ui_text(c->heading, .class = "figure", .grow = 1);
                                ui_control(&c->back, .w = NOTICES_TURN, .h = NOTICES_TURN, .on = notices_turn, .arg = -1);
                                ui_control(&c->ahead, .w = NOTICES_TURN, .h = NOTICES_TURN, .on = notices_turn, .arg = 1);
                        }
                        ui_host(&c->page, .h = UI_MONTH_H);
                }
        }
        height = ui_view_end(&c->view);
        return height;
}

static void notices_draw(unsigned int address_to pixels)
{
        struct ui address_to ui = &notices.ui;

        ui_begin(ui, pixels, notices.own.table->stride, notices.width, notices.height);
        if (notices.calendar)
        {
                notices_calendar_lay(notices.width, -notices.height);
                ui_view_draw(ui, &notices.page->view, notices.focused);
                ui_month_draw(ui, &notices.page->month, notices.page->page.x, notices.page->page.y, notices.page->page.w, notices.page->page.h);
                return;
        }
        if (notices.alert_kind)
        {
                int scale = ui->scale ? ui->scale : 100;
                ui_alert_draw(ui, &notices.alert, notices.width * 100 / scale, notices.height * 100 / scale);
        }
        else
        {
                if (notices.scale_seen && notices.scale_seen != ui->scale)
                {
                        notices.scale_seen = ui->scale;
                        ui_popmenu_size(&notices.ui, &notices.menu, ui_app_room(&notices_app));
                        ui_app_place(&notices_app, notices.menu.width, notices.menu.height);
                }
                ui_popmenu_draw(ui, &notices.menu);
        }
}

// Settings on its System notices page: started with -n, which lifts a Settings already up and asks it for that page.
static b32 notices_settings(void)
{
        string_address face = notices_app.font ? notices_app.font : (string_address)UI_FONT_REGULAR;
        string_address words[5] = {(string_address) "/settings", (string_address) "-f", face, (string_address) "-n", null};

        return ui_start_apart(words, 4);
}

// The sign-in window of the network that asks for one (signin.c): it lifts one already up.
static b32 notices_signin(void)
{
        string_address face = notices_app.font ? notices_app.font : (string_address)UI_FONT_REGULAR;
        string_address words[4] = {(string_address) "/signin", (string_address) "-f", face, null};

        return ui_start_apart(words, 3);
}

// Dismiss all: every kernel notice leaves the board, and the feeder starts each class again from nothing.
static void notices_dismiss(void)
{
        windows_kernel_dismiss(notices.own.table, KERNEL_NOTICE_ALL);
}

static b32 notices_event(const struct window_event address_to event)
{
        int answer;

        if (notices.alert_kind)
        {
                int scale = notices.ui.scale ? notices.ui.scale : 100;
                ui_kit.now = (b64)ui_kit_clock();
                ui_alert_event(&notices.ui, &notices.alert, event, notices.width * 100 / scale, notices.height * 100 / scale, &notices.dirty);
                return notices.alert.open;
        }
        if (event->type == WINDOW_EVENT_KEY && (event->flags & WINDOW_KEY_DOWN) && event->a == UI_KEY_ESCAPE)
                return false;
        ui_kit.now = (b64)ui_kit_clock();
        if (notices.calendar)
        {
                p32 asks;

                if (event->type == WINDOW_EVENT_KEY && (event->flags & WINDOW_KEY_DOWN) && (event->a == UI_KEY_PAGE_UP || event->a == UI_KEY_PAGE_DOWN))
                        return notices_turn(event->a == UI_KEY_PAGE_UP ? -1 : 1);
                notices_calendar_lay(notices.width, -notices.height);
                asks = ui_view_event(&notices.ui, &notices.page->view, event);
                notices.dirty |= (asks & UI_VIEW_DRAW) != 0;
                return !(asks & UI_VIEW_QUIT);
        }
        {
                int hot = notices.menu.hot, scroll = notices.menu.scroll.scroll;
                int s_hover = notices.menu.scroll.hover, s_held = notices.menu.scroll.held;

                answer = ui_popmenu_event(&notices.ui, &notices.menu, event, ui_kit.pointer_x, ui_kit.pointer_y);
                if (event->type != WINDOW_EVENT_MOTION || answer != UI_MENU_NOTHING ||
                    notices.menu.hot != hot || notices.menu.scroll.scroll != scroll ||
                    notices.menu.scroll.hover != s_hover || notices.menu.scroll.held != s_held)
                        notices.dirty = true;
        }
        if (answer == UI_MENU_NOTHING || answer == UI_MENU_OPEN)
                return true;
        if (answer == UI_MENU_GONE)
                return false;
        if (answer == NOTICES_ID_DISMISS)
        {
                notices_dismiss();
                return false;
        }
        if (answer >= NOTICES_ID_ITEM && answer < NOTICES_ID_OPEN && notices.codes[answer - NOTICES_ID_ITEM] == WINDOWS_ISSUE_PORTAL)
                notices_signin();
        else if (answer == NOTICES_ID_OPEN || (answer >= NOTICES_ID_ITEM && answer < NOTICES_ID_OPEN))
                notices_settings();
        return false;
}

static fn notices_size(unsigned int width, unsigned int height)
{
        struct windows address_to t = notices.own.table;
        unsigned int most = t->stride && t->stride < t->output_width ? t->stride : t->output_width;

        if (notices.scale_seen && notices.scale_seen != notices.ui.scale)
        {
                notices.scale_seen = notices.ui.scale;
                if (notices.alert_kind)
                {
                        struct window_place place;
                        int w = ui_px(&notices.ui, UI_ALERT_W), h = ui_px(&notices.ui, UI_ALERT_H);
                        ui_app_size(&notices_app, (unsigned int)w, (unsigned int)h);
                        memory_zero(&place, sizeof(place));
                        place.how = WINDOW_PLACE_CENTER | WINDOW_PLACE_SIZE;
                        place.width = (unsigned int)notices.width, place.height = (unsigned int)notices.height;
                        windows_place_set(notices.own.table, notices.own.row, &place);
                        return;
                }
                if (notices.calendar)
                {
                        int cw = ui_px(&notices.ui, NOTICES_CALENDAR_W);
                        ui_app_place(&notices_app, cw, notices_calendar_lay(cw, ui_app_room(&notices_app)));
                        return;
                }
                ui_popmenu_size(&notices.ui, &notices.menu, ui_app_room(&notices_app));
                ui_app_place(&notices_app, notices.menu.width, notices.menu.height);
                return;
        }
        notices.width = (int)(width > most ? most : width);
        notices.height = (int)(height > t->output_height ? t->output_height : height);
        ui_scratch_fit(&notices.ui, (unsigned int)notices.width);
        notices.dirty = true;
}

static fn notices_language(void)
{
        if (notices.alert_kind)
        {
                if (!notices.alert_title)
                        string_copy_bounded((string_address)notices.alert.title,
                                            (string_address)(notices.alert_kind == UI_ALERT_WARNING ? WORDS(settings_badge_warning) : WORDS(settings_badge_error)),
                                            sizeof(notices.alert.title));
                notices.dirty = true;
                return;
        }
        if (notices.calendar)
        {
                notices_calendar_read();
                notices.dirty = true;
                return;
        }
        notices_board();
        ui_popmenu_size(&notices.ui, &notices.menu, ui_app_room(&notices_app));
        ui_app_place(&notices_app, notices.menu.width, notices.menu.height);
        notices.dirty = true;
}

// The popup as large as its menu, beside the dot (-a) or in the middle. A second start finds the popup up and lifts it, and stops.
static int notices_open(void)
{
        if (notices.alert_kind)
        {
                ui_alert_open(&notices.alert, notices.alert_kind, notices.alert_title ? notices.alert_title : (notices.alert_kind == UI_ALERT_WARNING ? WORDS(settings_badge_warning) : WORDS(settings_badge_error)),
                              notices.alert_msg ? notices.alert_msg : "");
                {
                        struct ctl ctl;
                        struct canvas_jingle jingle;
                        memory_zero(&ctl, sizeof(ctl));
                        memory_zero(&jingle, sizeof(jingle));
                        ctl.timeout_ms = 60;
                        canvas_jingle_play(&ctl, &jingle, CTL_SOCKET, CANVAS_JINGLE_NOTICE, CTL_NONE, (long)(ui_kit_clock() / 1000000ll), 0);
                        ctl_disconnect(&ctl);
                }
                {
                        struct window_place place;
                        int w = ui_px(&notices.ui, UI_ALERT_W), h = ui_px(&notices.ui, UI_ALERT_H);
                        notices.scale_seen = notices.ui.scale;
                        ui_app_size(&notices_app, (unsigned int)w, (unsigned int)h);
                        memory_zero(&place, sizeof(place));
                        place.how = WINDOW_PLACE_CENTER | WINDOW_PLACE_SIZE;
                        place.width = (unsigned int)notices.width, place.height = (unsigned int)notices.height;
                        windows_place_set(notices.own.table, notices.own.row, &place);
                }
                return -1;
        }
        if (ui_lift_other(&notices.own, (string_address)notices_app.name, false))
                return 0;
        if (notices.calendar)
        {
                struct notices_calendar address_to c;
                int day = 0;

                if (!(c = notices.page = ui_app_map(&notices_app, sizeof(struct notices_calendar))))
                        return 1;
                notices_app.view = &c->view;
                c->year = 1970, c->month_shown = 1;
                ui_today(&c->year, &c->month_shown, &day);
                c->back.kind = c->ahead.kind = UI_BUTTON, c->back.variant = c->ahead.variant = UI_BUTTON_TEXT;
                c->back.role = UI_ICON_BACK + 1, c->ahead.role = UI_ICON_FORWARD + 1;
                c->back.label = c->ahead.label = ""; // icon buttons: no words, but words the kit measures (ui_control_size)
                ui_control_start(&c->back), ui_control_start(&c->ahead);
                notices_calendar_read();
        }
        else
                notices_board();
        {
                struct ctl ctl;
                struct canvas_jingle jingle;
                memory_zero(&ctl, sizeof(ctl));
                memory_zero(&jingle, sizeof(jingle));
                ctl.timeout_ms = 60;
                canvas_jingle_play(&ctl, &jingle, CTL_SOCKET, CANVAS_JINGLE_POP, CTL_NONE, (long)(ui_kit_clock() / 1000000ll), 0);
                ctl_disconnect(&ctl);
        }
        notices.scale_seen = notices.ui.scale;
        if (notices.calendar)
        {
                int width = ui_px(&notices.ui, NOTICES_CALENDAR_W);

                ui_app_place(&notices_app, width, notices_calendar_lay(width, ui_app_room(&notices_app)));
                return -1;
        }
        ui_popmenu_size(&notices.ui, &notices.menu, ui_app_room(&notices_app));
        ui_app_place(&notices_app, notices.menu.width, notices.menu.height);
        return -1;
}

static struct ui_app notices_app = {
        .own = &notices.own,
        .ui = &notices.ui,
        .missing = (string_address) "notices: no window: the compositor's desktop is not up\n",
        .title = (string_address) "Notices",
        .name = (string_address) "notices",
        .glass = WINDOW_GLASS | WINDOW_DISMISS | WINDOW_NO_TAB | WINDOW_NO_KEYS, // glass over what is under it, put away by a press anywhere but on it, no tab, and never the keys (a passive surface)
        .nofont = (string_address) "notices: no font to draw with (-f FONT.ttf), pid ",
        .dirty = &notices.dirty,
        .focused = &notices.focused,
        .ground = &notices.ground,
        .open = notices_open,
        .language = notices_language,
        .size = notices_size,
        .event = notices_event,
        .dismiss = true, // and by the keys going elsewhere
        .width = &notices.width,
        .height = &notices.height,
        .shown = &notices.shown,
        .draw = notices_draw,
};

static b32 notices_main()
{
        memory_zero(&notices, sizeof(notices));
        for (positive at = 1, took; at < (positive)program_argument_count(); at += took ? took : 1)
        {
                string_address arg = program_argument(at);
                if (string_equals(arg, (string_address) "-E") || string_equals(arg, (string_address) "--error"))
                {
                        notices.alert_kind = UI_ALERT_ERROR;
                        if (at + 1 < (positive)program_argument_count())
                                notices.alert_title = (const char *)program_argument(++at);
                        if (at + 1 < (positive)program_argument_count())
                                notices.alert_msg = (const char *)program_argument(++at);
                        took = 1;
                }
                else if (string_equals(arg, (string_address) "-W") || string_equals(arg, (string_address) "--warn"))
                {
                        notices.alert_kind = UI_ALERT_WARNING;
                        if (at + 1 < (positive)program_argument_count())
                                notices.alert_title = (const char *)program_argument(++at);
                        if (at + 1 < (positive)program_argument_count())
                                notices.alert_msg = (const char *)program_argument(++at);
                        took = 1;
                }
                else if (string_equals(arg, (string_address) "-c"))
                        notices.calendar = true, took = 1;
                else
                        took = ui_app_option(&notices_app, at);
        }
        if (notices.calendar && !notices.alert_kind)
        {
                // the calendar the clock opens: its own window, so the notices dot's popup and it are two, and it takes the keys (Escape)
                notices_app.name = (string_address) "calendar";
                notices_app.glass = WINDOW_GLASS | WINDOW_NO_CLOSE | WINDOW_DISMISS | WINDOW_NO_TAB;
        }
        else
                notices.calendar = false;
        if (notices.alert_kind)
        {
                notices_app.title = (string_address)(notices.alert_kind == UI_ALERT_WARNING ? "Warning" : "Error");
                notices_app.glass = WINDOW_NO_TAB;
                notices_app.dismiss = false;
        }
        return ui_app_run(&notices_app);
}

#endif // MOONWATER_CANVAS_NOTICES
