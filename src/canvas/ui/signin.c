#ifndef MOONWATER_CANVAS_SIGNIN
#define MOONWATER_CANVAS_SIGNIN

/*
        signin: the window of a network that asks for a sign-in before the internet (a café's, a hotel's). The portal's prober
        (src/sh/host/portal.c) reads the network's sign-in page into its record (PORTAL_RECORD) and says the network is captive in
        its state (PORTAL_STATE); the notices popup's item for it, or the tool by name, opens this. It shows the network's name, the
        page's own words and its terms as plain text, a field for each word the form asks to type (a password's masked), the boxes
        the form has ticked for accepting, and one button that carries the form's own label. The button runs moonwater wifi sign-in
        with what was typed on its standard input (never in argv), which sends the form as the page would and asks the probe again;
        the window goes as the network lets the internet through, and says why where it does not. A page built by script, one
        with no form, or one that asks for a card is the browser's: the window offers to open it there, and sends nothing.

        Nothing dims or blocks: it is a window of its own, put away with its close button or Escape, and it goes by itself when the
        prober no longer says the network is captive. Its words are English where the language has none for them.

            signin [-f FONT.ttf] [-b BOLD.ttf]

        Dawn Larsson - Apache-2.0 license
        github.com/dawnlarsson/moonwater
*/

#define SIGNIN_W 440                  // the window's width, in the kit's pixels before the screen's scale
#define SIGNIN_LOOK_NS 2000000000ull  // how often the prober's word is read again while the window is up
#define SIGNIN_SAID 1024              // the bytes of what the sign-in said that are kept: its last line is shown

#define SIGNIN_LINE_TEXT 0            // a paragraph of the page
#define SIGNIN_LINE_TERMS 1           // a paragraph of its terms page
#define SIGNIN_LINE_TICK 2            // a box the form has ticked for accepting: its label

// A field the form asks to type: its widget, its control in the view, its well, and its name as the form sends it.
struct signin_field
{
        struct ui_text edit;
        struct ui_control control;
        struct ui_rect box;
        byte_store name;
        positive label;               // its words' place in signin.words
};

// A paragraph shown: its words' place in signin.words and its kind (SIGNIN_LINE_*).
struct signin_line
{
        positive at;
        int kind;
};

struct signin_big
{
        struct ui_view view;
};

static struct
{
        struct window_row own;
        struct ui ui;
        struct signin_big address_to big;
        struct ui_job job;
        byte_store words;             // every word shown, each ended by a NUL: the places below are into it
        positive heading, title, button, page;
        struct signin_line address_to lines;
        positive line_count, line_room;
        struct signin_field address_to fields;
        positive field_count;
        b32 form, browser, read;      // a form to send; the browser's way to offer; the record was read
        char said[SIGNIN_SAID], shown[SIGNIN_SAID];
        positive next_look;
        int width, height, shown_buffer;
        unsigned int ground;
        b32 focused, dirty, over, terms_said;
} signin;

static struct ui_app signin_app; // defined below, with its callbacks

static const char address_to signin_word(positive at) { return (const char address_to)signin.words.bytes + at; }

// A word kept (length bytes, a NUL after it): its place, or 0 (the empty word every store starts with) when it is not kept.
static positive signin_keep(const p8 address_to bytes, positive length)
{
        positive at = signin.words.used;

        if (!portal_put(&signin.words, bytes, length) || !portal_put(&signin.words, "", 1))
                return signin.words.used = at, 0;
        // A hostile page's control bytes are blanks on the screen.
        for (positive k = at; k < at + length; k++)
                if (signin.words.bytes[k] < 0x20 || signin.words.bytes[k] == 0x7f)
                        signin.words.bytes[k] = ' ';
        return at;
}

// A paragraph added, the words at place at (none for 0, a word that was not kept).
static fn signin_line_add(positive at, int kind)
{
        if (at && array_store_reserve(signin.lines, signin.line_room, signin.line_count, signin.line_count + 1, 16))
                signin.lines[signin.line_count++] = (struct signin_line){at, kind};
}

// The fields let go: their widgets closed (a password's bytes wiped) and their names.
static fn signin_fields_free(void)
{
        for (positive k = 0; k < signin.field_count; k++)
        {
                ui_field_close(&signin.fields[k].edit);
                byte_store_release(&signin.fields[k].name);
        }
        if (signin.fields)
                memory_free(signin.fields, signin.field_count * sizeof(*signin.fields));
        signin.fields = null, signin.field_count = 0;
}

// What the record has, read again: the words, the paragraphs and the fields. Everything kept before is let go first.
static fn signin_read(void)
{
        byte_store state = {0}, record = {0}, value = {0}, network = {0};
        portal_line_field field = {0};
        portal_form_facts facts = {0};
        positive cursor = 0, length, typed = 0, index = 0, button = PORTAL_NONE;
        const p8 address_to line;
        p8 shown[RADIO_SSID_MOST * 4 + 1];
        char heading[RADIO_SSID_MOST * 4 + 96];
        b32 believed;

        signin_fields_free();
        signin.words.used = 0, signin.line_count = 0;
        (void)portal_put(&signin.words, "", 1); // place 0: the empty word
        signin.title = signin.button = signin.page = 0, signin.form = signin.browser = false;

        shown[0] = 0;
        if (portal_file(PORTAL_STATE, &state) && portal_record_get(&state, "network", &network) && network.used &&
            network.used <= RADIO_SSID_MOST)
                radio_display(shown, sizeof(shown), network.bytes, network.used);
        if (shown[0])
                language_format(heading, sizeof(heading), language_of("Sign in to %s"), (const char address_to)shown);
        else
                string_copy_bounded((string_address)heading, (string_address)language_of("Sign in to the network"), sizeof(heading));
        signin.heading = signin_keep((const p8 address_to)heading, string_length((string_address)heading));
        if (portal_record_get(&state, "page", &value) && portal_url_web(value.bytes, value.used))
                signin.page = signin_keep(value.bytes, value.used);

        believed = portal_file(PORTAL_RECORD, &record) && portal_record_believed(&record);
        signin.read = believed;
        if (believed && portal_record_get(&record, "page", &value) && portal_url_web(value.bytes, value.used))
                signin.page = signin_keep(value.bytes, value.used);
        if (believed && portal_record_get(&record, "title", &value) && value.used)
                signin.title = signin_keep(value.bytes, value.used);
        if (believed && portal_record_get(&record, "button", &value))
                button = string_to_positive(value.bytes);
        // The fields first, to know how many widgets to make.
        while (believed && portal_line_next(&record, &cursor, &line, &length))
                if (portal_line_is(line, length, "field") && portal_line_field_read(line, length, &field) && portal_field_typed_word(&field))
                        typed++;
        if (typed && (signin.fields = (struct signin_field address_to)memory_checked(typed * sizeof(*signin.fields))))
        {
                memory_zero(signin.fields, typed * sizeof(*signin.fields));
                signin.field_count = typed;
        }
        cursor = 0, typed = 0;
        while (believed && portal_line_next(&record, &cursor, &line, &length))
        {
                positive at = 0;
                int kind = -1;

                if (portal_line_is(line, length, "text"))
                        at = 5, kind = SIGNIN_LINE_TEXT;
                else if (portal_line_is(line, length, "terms-text"))
                        at = 11, kind = SIGNIN_LINE_TERMS;
                if (kind >= 0)
                {
                        if (portal_token(line, length, &at, &value) && value.used)
                                signin_line_add(signin_keep(value.bytes, value.used), kind);
                        continue;
                }
                if (portal_line_is(line, length, "form"))
                        signin.form = true;
                if (portal_line_is(line, length, "scripted"))
                        signin.browser = true;
                if (!portal_line_is(line, length, "field") || !portal_line_field_read(line, length, &field))
                        continue;
                if (portal_field_typed_word(&field) && typed < signin.field_count)
                {
                        struct signin_field address_to f = &signin.fields[typed++];
                        const byte_store address_to label = field.label.used ? &field.label : &field.name;

                        f->label = signin_keep(label->bytes, label->used);
                        (void)portal_put(&f->name, field.name.bytes, field.name.used);
                        ui_field_open(&f->edit, &signin.own, field.value.used ? (const char address_to)field.value.bytes : "");
                        ui_field_focus(&f->edit, false);
                        f->edit.masked = portal_store_is(&field.kind, "password");
                        f->edit.cancels = false;
                }
                else if (portal_store_is(&field.kind, "checkbox") && (portal_flag(&field, 'c') || portal_flag(&field, 't')) && field.label.used)
                        signin_line_add(signin_keep(field.label.bytes, field.label.used), SIGNIN_LINE_TICK);
                if (index == button)
                        signin.button = field.label.used ? signin_keep(field.label.bytes, field.label.used)
                                        : field.value.used ? signin_keep(field.value.bytes, field.value.used) : 0;
                index++;
        }
        // A card is never typed here, and a page with no form or one built by script is the browser's.
        (void)portal_form_body(&record, null, &value, &facts);
        crypto_forget(value.bytes, value.used);
        if (facts.payment || !signin.form || !believed)
                signin.browser = true, signin.form = signin.form && !facts.payment && believed;
        if (signin.browser)
                signin.form = false;
        portal_line_field_forget(&field);
        byte_store_release(&state);
        byte_store_release(&record);
        byte_store_release(&value);
        byte_store_release(&network);
        signin.dirty = true;
}

// The last line the sign-in said, shown under the fields.
static fn signin_last_line(void)
{
        positive stop = signin.job.length < sizeof(signin.said) ? signin.job.length : sizeof(signin.said) - 1, from;

        while (stop && (signin.said[stop - 1] == '\n' || signin.said[stop - 1] == ' '))
                stop--;
        for (from = stop; from && signin.said[from - 1] != '\n'; from--)
                ;
        memory_copy(signin.shown, signin.said + from, stop - from);
        signin.shown[stop - from] = 0;
}

static fn signin_done(struct ui_job address_to j, b32 killed, positive status)
{
        (void)j;
        signin.dirty = true;
        if (!killed && (status & 0x7f) == 0 && ((status >> 8) & 0xff) == 0)
        {
                signin.over = true; // the network lets the internet through: the window's work is done
                return;
        }
        signin_last_line();
        if (!signin.shown[0])
                string_copy_bounded((string_address)signin.shown, (string_address)language_of("The sign-in could not be made"), sizeof(signin.shown));
        signin_read(); // the prober reads the page again after a sign-in that did not go through: the form may have changed
}

// The button: the form sent with what was typed, by moonwater wifi sign-in, its words on its standard input.
static b32 signin_send(int unused)
{
        byte_store values = {0};
        string_address words[5] = {(string_address) "/moonwater", (string_address) "wifi", (string_address) "sign-in", (string_address) "-", null};
        b32 ok = true;

        (void)unused;
        if (signin.job.child > 0 || !signin.form)
                return true;
        for (positive k = 0; ok && k < signin.field_count; k++)
        {
                struct signin_field address_to f = &signin.fields[k];
                positive length = doc_length(&f->edit.doc);
                p8 address_to text = length ? (p8 address_to)memory_checked(length + 1) : null;

                if (length && !text)
                        ok = false;
                if (!ok)
                        break;
                if (text)
                        ui_text_string(&f->edit, text, length + 1);
                ok = portal_put_escaped(&values, f->name.bytes, f->name.used) && portal_puts(&values, " ") &&
                     portal_put_escaped(&values, text ? text : (p8 address_to) "", length) && portal_puts(&values, "\n");
                if (text)
                        crypto_forget(text, length), memory_free(text, length + 1);
        }
        ok = ok && portal_put(&values, "", 1);
        signin.job.done = signin_done, signin.job.data = null;
        if (ok && ui_job_start(&signin.job, words, 4, (const char address_to)values.bytes, signin.said, sizeof(signin.said), 0))
                string_copy_bounded((string_address)signin.shown, (string_address)language_of("Signing in..."), sizeof(signin.shown));
        else
                string_copy_bounded((string_address)signin.shown, (string_address)language_of("The sign-in could not be started"), sizeof(signin.shown));
        crypto_forget(values.bytes, values.used);
        byte_store_release(&values);
        signin.dirty = true;
        return true;
}

// The page in the browser: for a page built by script, one with no form, or one that asks for a card.
static b32 signin_browser(int unused)
{
        (void)unused;
        if (signin.page)
                ui_open_apart(signin_word(signin.page));
        return true;
}

// The window as a tree, width wide and limit tall (ui_view_begin's): its height.
static int signin_lay(int width, int limit)
{
        struct ui address_to ui = &signin.ui;
        b32 terms = false;

        ui_view_begin(&signin.big->view, ui, width, limit);
        ui_col(.grow = 1)
        {
                ui_row(.class = "pathbar")
                        ui_text(signin_word(signin.heading), .class = "title", .grow = 1);
                ui_col(.class = "inset", .grow = 1)
                {
                        ui_col(.class = "scroll.gap2", .grow = 1)
                        {
                                if (signin.title)
                                        ui_text(signin_word(signin.title), .class = "figure");
                                if (!signin.read)
                                        ui_text(language_of("The sign-in page could not be read yet. It is read again in a moment."), .class = "quiet");
                                for (positive k = 0; k < signin.line_count; k++)
                                {
                                        int kind = signin.lines[k].kind;

                                        if (kind == SIGNIN_LINE_TERMS && !terms)
                                                ui_text(language_of("Terms"), .class = "title"), terms = true;
                                        ui_text(signin_word(signin.lines[k].at), .class = kind == SIGNIN_LINE_TICK ? "figure" : "quiet",
                                                .size = kind == SIGNIN_LINE_TICK ? 14 : 0);
                                }
                                if (signin.browser)
                                        ui_text(language_of("This page needs a browser to sign in."), .class = "quiet");
                        }
                        for (positive k = 0; signin.form && k < signin.field_count; k++)
                                ui_view_field(&signin.fields[k].control, &signin.fields[k].edit, signin_word(signin.fields[k].label), 48, true,
                                              &signin.fields[k].box);
                        ui_text(signin.shown, .class = "error", .hidden = !signin.shown[0]);
                        ui_row(.class = "foot")
                        {
                                ui_button(language_of("Open in browser"), .class = "ghost", .hidden = !signin.browser || !signin.page,
                                          .on = signin_browser);
                                ui_button(signin.button ? signin_word(signin.button) : language_of("Sign in"), .class = "primary",
                                          .hidden = !signin.form, .on = signin_send);
                        }
                }
        }
        return ui_view_end(&signin.big->view);
}

static fn signin_draw(unsigned int address_to pixels)
{
        struct ui address_to ui = &signin.ui;
        struct windows address_to table = signin.own.table;

        ui_begin(ui, pixels, table->stride, signin.width, signin.height);
        for (positive k = 0; k < signin.field_count; k++)
                signin.fields[k].box.w = 0;
        signin_lay(signin.width, -signin.height);
        for (positive k = 0; signin.form && k < signin.field_count; k++)
        {
                struct ui_rect r = signin.fields[k].box;
                struct ui_box box = {r.x * 256, r.y * 256, (r.x + r.w) * 256, (r.y + r.h) * 256, ui_dev(ui, 10) * 256, ui_dev(ui, 10) * 256};
                b32 on = signin.fields[k].edit.focused;

                if (r.w <= 0)
                        continue;
                ui_kit_fill(ui, &box, ui_role(UI_SURFACE_LOWEST), null);
                ui_kit_ring(ui, &box, ui_q8(ui, on ? 2 : 1), on ? ui_role(UI_PRIMARY) : ui_role(UI_OUTLINE_VARIANT));
        }
        ui_view_draw(ui, &signin.big->view, signin.focused);
        for (positive k = 0; signin.form && k < signin.field_count; k++)
                if (signin.fields[k].edit.focused)
                        ui_text_overlay(ui, &signin.fields[k].edit);
}

// A field's events first (a press on one gives it the keys, Enter goes to the next or sends the form), then the view's.
static b32 signin_event(const struct window_event address_to event)
{
        struct ui address_to ui = &signin.ui;
        b32 down = (event->flags & WINDOW_KEY_DOWN) != 0;
        p32 asks;

        ui_kit.now = (b64)ui_kit_clock();
        signin_lay(signin.width, -signin.height);
        if (signin.form && event->type == WINDOW_EVENT_BUTTON && event->a == UI_POINTER_LEFT && down && !(event->flags & WINDOW_KEY_CANCEL))
        {
                b32 hit = false;

                for (positive k = 0; k < signin.field_count; k++)
                {
                        struct ui_text address_to t = &signin.fields[k].edit;
                        b32 on = t->doc.selections && ui_text_inside(t, ui_kit.pointer_x, ui_kit.pointer_y);

                        if (t->doc.selections)
                        {
                                if (on != t->focused)
                                        signin.dirty = true;
                                ui_field_focus(t, on);
                                hit |= on;
                        }
                }
                if (hit)
                        ui_view_let_go(&signin.big->view);
        }
        if (signin.form && signin.field_count && event->type == WINDOW_EVENT_KEY && down && event->a == UI_KEY_TAB &&
            !(event->flags & (WINDOW_KEY_CONTROL | WINDOW_KEY_ALT)))
        {
                b32 back = (event->flags & WINDOW_KEY_SHIFT) != 0;
                int focused = -1;

                for (positive k = 0; k < signin.field_count; k++)
                        if (signin.fields[k].edit.doc.selections && signin.fields[k].edit.focused)
                        {
                                focused = (int)k;
                                break;
                        }
                if (focused >= 0)
                {
                        int next = focused + (back ? -1 : 1);

                        ui_field_focus(&signin.fields[focused].edit, false);
                        while (next >= 0 && next < (int)signin.field_count && !signin.fields[next].edit.doc.selections)
                                next += back ? -1 : 1;
                        if (next >= 0 && next < (int)signin.field_count)
                                ui_field_focus(&signin.fields[next].edit, true), ui_text_wake(&signin.fields[next].edit);
                        else
                        {
                                int to = ui_view_next(&signin.big->view, back ? signin.big->view.tree.count : -1, back ? -1 : 1);
                                if (to >= 0)
                                        ui_view_put(ui, &signin.big->view, to, null, 0);
                                else
                                {
                                        int wrap = back ? (int)signin.field_count - 1 : 0;
                                        if (signin.fields[wrap].edit.doc.selections)
                                                ui_field_focus(&signin.fields[wrap].edit, true), ui_text_wake(&signin.fields[wrap].edit);
                                }
                        }
                        return signin.dirty = true;
                }
                if (signin.big->view.keys || signin.big->view.group.keys)
                {
                        asks = ui_view_event(ui, &signin.big->view, event);
                        signin.dirty |= (asks & UI_VIEW_DRAW) != 0;
                        if (!signin.big->view.keys && !signin.big->view.group.keys)
                        {
                                int target = back ? (int)signin.field_count - 1 : 0;
                                while (target >= 0 && target < (int)signin.field_count && !signin.fields[target].edit.doc.selections)
                                        target += back ? -1 : 1;
                                if (target >= 0 && target < (int)signin.field_count)
                                        ui_field_focus(&signin.fields[target].edit, true), ui_text_wake(&signin.fields[target].edit), signin.dirty = true;
                        }
                        return !(asks & UI_VIEW_QUIT);
                }
                if (!back)
                {
                        for (positive k = 0; k < signin.field_count; k++)
                                if (signin.fields[k].edit.doc.selections)
                                        return ui_field_focus(&signin.fields[k].edit, true), ui_text_wake(&signin.fields[k].edit), signin.dirty = true;
                }
                else
                {
                        int to = ui_view_next(&signin.big->view, signin.big->view.tree.count, -1);
                        if (to >= 0)
                                return ui_view_put(ui, &signin.big->view, to, null, 0), signin.dirty = true;
                }
        }
        for (positive k = 0; signin.form && k < signin.field_count; k++)
        {
                struct ui_text address_to t = &signin.fields[k].edit;

                if (!t->doc.selections)
                        continue;
                asks = event->type != WINDOW_EVENT_KEY || t->focused ? ui_field_event(ui, t, null, event, ui_kit.pointer_x, ui_kit.pointer_y) : 0;
                if (event->type == WINDOW_EVENT_BUTTON && (asks == UI_TEXT_COMMIT || asks == UI_TEXT_CANCEL))
                        asks = 0;
                if (asks & UI_TEXT_SUBMIT)
                {
                        ui_field_focus(t, false);
                        if (k + 1 < signin.field_count && signin.fields[k + 1].edit.doc.selections)
                                ui_field_focus(&signin.fields[k + 1].edit, true);
                        else
                                signin_send(0);
                }
                if (asks & UI_TEXT_CANCEL)
                        ui_field_focus(t, false);
                if (asks)
                        return signin.dirty = true;
        }
        if (event->type == WINDOW_EVENT_KEY && down && event->a == UI_KEY_ESCAPE)
                return false;
        asks = ui_view_event(ui, &signin.big->view, event);
        signin.dirty |= (asks & UI_VIEW_DRAW) != 0;
        return !(asks & UI_VIEW_QUIT);
}

static fn signin_language(void)
{
        signin.dirty = true;
}

// The prober's word read again when it is due: a network that no longer asks for a sign-in ends the window. A field's caret blinks.
static long signin_tick(long timeout, long address_to other)
{
        positive now = ui_kit_clock();

        (void)other;
        ui_kit.now = (b64)now;
        if (now >= signin.next_look)
        {
                if (portal_verdict() != PORTAL_CAPTIVE)
                        signin.over = true;
                else if (!signin.read)
                        signin_read();
                signin.next_look = now + SIGNIN_LOOK_NS;
        }
        for (positive k = 0; k < signin.field_count; k++)
                if (signin.fields[k].edit.focused && signin.fields[k].edit.doc.selections)
                {
                        b32 redraw = false;

                        timeout = ui_text_timeout(&signin.ui, &signin.fields[k].edit, timeout, &redraw);
                        signin.dirty |= redraw;
                }
        timeout = ui_deadline_wait(timeout, (b64)now, (b64)signin.next_look);
        return timeout == 0 ? 1 : timeout;
}

static b32 signin_over(void) { return signin.over; }

static fn signin_close(void)
{
        ui_job_kill(&signin.job);
        signin_fields_free();
        array_store_release(signin.lines, signin.line_room, signin.line_count);
        byte_store_release(&signin.words);
}

static int signin_open(void)
{
        int width = ui_px(&signin.ui, SIGNIN_W);

        if (ui_lift_other(&signin.own, (string_address) "signin", false))
                return 0;
        if (!(signin.big = signin_app.view ? signin.big : ui_app_map(&signin_app, sizeof(struct signin_big))))
                return 1;
        signin_app.view = &signin.big->view;
        signin_read();
        signin.next_look = ui_kit_clock() + SIGNIN_LOOK_NS;
        ui_app_place(&signin_app, width, signin_lay(width, ui_app_room(&signin_app)));
        return -1;
}

static struct ui_app signin_app = {
        .own = &signin.own,
        .ui = &signin.ui,
        .missing = (string_address) "signin: no window: the compositor's desktop is not up\n",
        .title = (string_address) "Sign in",
        .name = (string_address) "signin",
        .glass = 0, // the kit's surface, as every window that stays is
        .nofont = (string_address) "signin: no font to draw with (-f FONT.ttf), pid ",
        .dirty = &signin.dirty,
        .focused = &signin.focused,
        .ground = &signin.ground,
        .open = signin_open,
        .language = signin_language,
        .event = signin_event,
        .tick = signin_tick,
        .done = signin_over,
        .close = signin_close,
        .width = &signin.width,
        .height = &signin.height,
        .shown = &signin.shown_buffer,
        .draw = signin_draw,
        .job = &signin.job,
};

static b32 signin_main()
{
        memory_zero(&signin, sizeof(signin));
        signin.job.output = -1;
        for (positive at = 1, took; at < (positive)program_argument_count(); at += took ? took : 1)
                took = ui_app_option(&signin_app, at);
        return ui_app_run(&signin_app);
}

#endif // MOONWATER_CANVAS_SIGNIN
