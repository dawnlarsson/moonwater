/*
        The mixer, a window of the sound server's volumes in two pages (the kit's segmented tabs along its top): Playback, the
        output device first and then a strip for every program that has a sound, and Recording, the microphone programs are
        given first and then a strip for every program that records from one (a program that records what plays is none), and Outputs, a
        table of the outputs the server can play on, Automatic first, whose Plays check is the one that plays: Automatic while nobody chose,
        the server picking by what is plugged in; checked on an output, that output (/root/audio.device, which `moonwater audio device` writes);
        and a Mirror check on every other output, which then plays what Main plays too (a wire from Main in the sound graph, /root/audio.graph), the last of
        them the Loopback microphone: mirrored to, it is a microphone programs can choose that records what plays (a virtual cable);
        the kit's strips, ui.c: every channel its name on end beside a level meter and a vertical slider, and under them its volume and the glyph that mutes it. It says
        what each strip is, hands the strips its events and acts on the one that changed; the sliders,
        the keys, the wheel, the meters' fall and hold, the scrolling when there are more strips than room and the
        mirroring of a window that reads from the right are the kit's.

        What it shows is the sound server's page of memory (src/audio/state.c, read without a call: the page is mapped
        read-only and copied whole), at the pace the page is written while anything plays and twice a second when all is quiet.
        What it changes goes the other way over the server's socket (src/audio/control.c): a program's volume or mute is
        the program's streams' (the streams of one program, by the name it gave, are one strip), and the device's volume
        and mute are the sink's, which the server keeps in /root/audio.volume and /root/audio.mute for the next boot (the
        microphone's, on the Recording page, are the source's, in /root/audio.source.volume and .mute). A
        strip the person is moving is the person's for a moment whatever the page says meanwhile (ui.c), and what is
        changed is sent once a pass of the loop however many events came, so a drag costs a request a frame.

        With the server not running, or no page, the window says so, and the strips come when the page does. On the Recording
        page, with recording turned off (/root/audio.capture, `moonwater audio capture`), it says so and has a button, Allow,
        that turns it on; with no microphone it says that.

            mixer [-q [-a]] [-i | -o] [-f FONT.ttf] [-b BOLD.ttf] [-p PAGE] [-s SOCKET]

        One window: a second start finds the first and lifts it. Escape closes it.

        -i starts it on the Recording page, -o on the Outputs page (quick settings' Output row).

        -q is the tray's popup (a press on the tray's volume cell, the machine script starts it): the device's strip alone, in a window
        that is put away by a press anywhere but on it, by losing the keys and by Escape, with a row under it, Mixer, that starts the
        whole mixer and puts the popup away. With -i (the tray's microphone cell: recording is never silent) it is the Recording page's
        strips instead, the microphone and the programs that record, up to four wide. -a opens it beside the cell that was pressed (the compositor leaves its rectangle, the edge
        its band is along and its screen in the table, as it does for the launcher's button), above a bottom band, below a top one and
        beside a side one, kept on the screen.

        Dawn Larsson - Apache-2.0 license
        github.com/dawnlarsson/moonwater
*/
#ifndef MOONWATER_CANVAS_MIXER
#define MOONWATER_CANVAS_MIXER

#include "../../audio/state.c"
#include "../../audio/control.c"
#include "../jingle.c"

#define MIXER_WIDTH 640   // logical pixels, times the scale
#define MIXER_HEIGHT 400
#define MIXER_SOCKET "/run/moonwater/pulse/native"
#define MIXER_POLL_NS 16000000ll       // the page is looked at this often while anything plays,
#define MIXER_QUIET_NS 100000000ll     // this often when nothing does,
#define MIXER_HIDDEN_NS 1000000000ll   // and this when the window is put away
#define MIXER_REMAP_NS 2000000000ll    // a page that has not moved for this long is looked for again by its name
#define MIXER_MEMBERS 16               // the streams of one program that are one strip
#define MIXER_VOLUME 65536u
#define MIXER_NONE 0xffffffffu
#define MIXER_QUICK_H 380              // the popup: as wide as its strips (mixer_open) and this tall, the last of it the Mixer row
#define MIXER_PAGE_OUTPUTS 2           // the third tab: the outputs' table
#define MIXER_COLUMN_PLAYS 2           // the Outputs table's columns: the output, its state, the check of the one that plays,
#define MIXER_COLUMN_MIRROR 3          // and the check of each that plays it too

struct mixer_group
{
        unsigned int member[MIXER_MEMBERS];
        int count;
};

// Everything that is large: one mapping, not the image's bss.
struct mixer_big
{
        struct ui_strips strips;
        struct mixer_group group[UI_STRIPS_MOST];
        struct audio_state copy;
        struct ctl ctl;
        unsigned char send[UI_STRIPS_MOST]; // what is to be sent for a strip: 1 its volume, 2 its mute
        char sink[64];                      // the output device as programs name it, for its volume
        char source[64];                    // and the microphone
        int device;                         // 1 when strip 0 is the device's: the programs' groups follow it
        struct ui_view view;                // the window as a tree: the tabs, Allow on the Recording page with recording turned off, and the popup's Mixer row
        struct ui_list outputs;             // the Outputs page: Automatic (row 0), then the page's outputs (row k is device k - 1)
        struct ui_columns columns;
};

static struct
{
        struct window_row own;
        struct ui ui;
        struct mixer_big address_to big;
        struct canvas_jingle jingle;
        const volatile struct audio_state address_to page;
        const char address_to page_path;
        const char address_to socket_path;
        int width, height, shown;
        unsigned int ground;
        b32 focused, dirty, have, connected, listed, recording, capture_off, outputs;
        b64 next_poll, seen_at, connect_again;
        b32 quick;                           // the tray's popup (-q)
        struct ui_rect strips_box;           // what the tree gave the strips
        const char address_to note;          // what the window's foot says of the output that plays, or null: nothing is plugged into it
        struct ui_control tabs;              // the two pages: an element of the tree
        const char address_to capture_path;
} mixer;

static struct ui_app mixer_app; // the app, defined with its runner below: its face (-f) is the one the mixer it starts is drawn in

/* ---- the page ---- */

static fn mixer_unmap(void)
{
        if (mixer.page)
                compositor_call(syscall(munmap), (positive)mixer.page, (positive)((sizeof(struct audio_state) + 4095) & ~4095ul), 0, 0, 0, 0);
        mixer.page = null;
}

// The page of the server mapped read-only: false when the server has none (it is not running, or not yet).
static b32 mixer_map(void)
{
        long fd, size, got;

        if (mixer.page)
                return true;
        fd = compositor_call(syscall(openat), (positive)AT_FDCWD, (positive)mixer.page_path, FILE_READ | O_NOFOLLOW | O_CLOEXEC, 0, 0, 0);
        if (fd < 0)
                return false;
        size = compositor_call(syscall(lseek), (positive)fd, 0, 2, 0, 0, 0);
        got = size < (long)sizeof(struct audio_state) ? -1
              : compositor_call(syscall(mmap), 0, (positive)((sizeof(struct audio_state) + 4095) & ~4095ul), 1, 1, (positive)fd, 0);
        compositor_call(syscall(close), (positive)fd, 0, 0, 0, 0, 0);
        if (got < 0 && got > -4096)
                return false;
        mixer.page = (const volatile struct audio_state address_to)got;
        return true;
}

// A program's name on a strip: what it called itself, else what it plays, else its icon's name, else a question mark.
static const char address_to mixer_name(const struct audio_state_stream address_to stream)
{
        return stream->app[0] ? stream->app : stream->media[0] ? stream->media : stream->icon[0] ? stream->icon : "?";
}

// Whether two streams are one program's: the same name from the same user; a stream with no name is its connection's alone.
static b32 mixer_same(const struct audio_state_stream address_to a, const struct audio_state_stream address_to b)
{
        if (!a->app[0] || !b->app[0])
                return a->client == b->client && !a->app[0] && !b->app[0];
        return a->uid == b->uid && string_equals((string_address)a->app, (string_address)b->app);
}

static int mixer_percent(unsigned int volume)
{
        unsigned long percent = ((unsigned long)volume * 100 + MIXER_VOLUME / 2) / MIXER_VOLUME;

        return percent > 100 ? 100 : (int)percent;
}

/*
        What the page says of the output that plays: nothing is plugged into it, and then its strip is dim and the window's foot says so
        (mixer.note: one line under the strips, in the window, there only while it has something to say). Nothing is written in a strip,
        whose height is its slider's. Why a plugged output is the one that plays is not said: it always has a reason.
*/
static fn mixer_device_notes(const struct audio_state address_to page)
{
        b32 unplugged = false;

        for (unsigned int k = 0; k < page->devices && k < AUDIO_STATE_DEVICES; k++)
                unplugged |= (page->device_list[k].flags & AUDIO_STATE_DEVICE_ACTIVE) && (page->device_list[k].flags & AUDIO_STATE_DEVICE_UNPLUGGED);
        ui_strips_dim(&mixer.big->strips, unplugged);
        mixer.note = unplugged ? WORDS(mixer_unplugged) : null;
}

/*
        The strips from the page copied: the device, then the programs in the order the page has them, the streams of one
        program together as one strip with the loudest of their volumes, muted when all of them are and playing when
        any is, and the greatest of their peaks. The members of each are kept for what is sent.
*/
static fn mixer_list(b64 now)
{
        struct mixer_big address_to big = mixer.big;
        const struct audio_state address_to page = &big->copy;
        const struct audio_state_stream address_to streams = mixer.recording ? page->record : page->stream;
        int most = mixer.recording ? AUDIO_STATE_RECORDS : AUDIO_STATE_STREAMS;
        b32 off = mixer.have && mixer.recording && !page->capture, programs = mixer.have && (!mixer.quick || mixer.recording) && !off;
        struct
        {
                int first, percent;
                b32 muted, playing;
                unsigned int left, right;
        } agg[UI_STRIPS_MOST];
        int groups = 0;

        ui_strips_begin(&big->strips);
        mixer.note = null;
        // The Allow button has the keys when it appears: nothing else is on the page to have them. Once recording is on it lets them
        // go (a press on it left them with it), or the strips never show their focus again.
        if (off && !mixer.capture_off)
                big->view.group.keys = 1;
        else if (!off && mixer.capture_off)
                big->view.group.keys = 0;
        mixer.capture_off = off;
        if (mixer.have && !mixer.recording)
        {
                ui_strips_add(&big->strips, 0xfffffffffffffffeul, page->device[0] ? page->device : page->name[0] ? page->name : "?", mixer_percent(page->volume),
                              page->muted != 0, 1, 0, page->peak_left, page->peak_right, now);
                string_copy_bounded((string_address)big->sink, (string_address)page->name, sizeof(big->sink));
                mixer_device_notes(page);
        }
        else if (programs && page->input[0])
        {
                ui_strips_add(&big->strips, 0xfffffffffffffffdul, page->input, mixer_percent(page->input_volume), page->input_muted != 0, 2, 0, page->input_peak_left,
                              page->input_peak_right, now);
                string_copy_bounded((string_address)big->source, (string_address)page->input_name, sizeof(big->source));
        }
        big->device = big->strips.count;
        for (int slot = 0; programs && slot < most && groups + 1 < UI_STRIPS_MOST; slot++)
        {
                const struct audio_state_stream address_to stream = &streams[slot];
                struct mixer_group address_to group;
                int at = -1;

                // A program that records what plays is no microphone's: it is not shown, and it is not the person's to be told of.
                if (stream->index == MIXER_NONE || (mixer.recording && (stream->flags & AUDIO_STATE_MONITOR)))
                        continue;
                for (int k = 0; k < groups; k++)
                        if (mixer_same(&streams[agg[k].first], stream))
                                at = k;
                if (at < 0)
                {
                        at = groups++;
                        agg[at].first = slot, agg[at].percent = 0, agg[at].muted = 1, agg[at].playing = 0, agg[at].left = agg[at].right = 0;
                        big->group[at].count = 0;
                }
                group = &big->group[at];
                if (group->count < MIXER_MEMBERS)
                        group->member[group->count++] = stream->index;
                agg[at].percent = mixer_percent(stream->volume) > agg[at].percent ? mixer_percent(stream->volume) : agg[at].percent;
                agg[at].muted = agg[at].muted && (stream->flags & AUDIO_STATE_MUTED) != 0;
                agg[at].playing = agg[at].playing || ((stream->flags & AUDIO_STATE_PLAYING) && !(stream->flags & AUDIO_STATE_CORKED));
                agg[at].left = stream->peak_left > agg[at].left ? stream->peak_left : agg[at].left;
                agg[at].right = stream->peak_right > agg[at].right ? stream->peak_right : agg[at].right;
        }
        for (int k = 0; k < groups; k++)
        {
                const struct audio_state_stream address_to first = &streams[agg[k].first];

                // A program's number is its name's and its user's, else its connection's: the same through every listing.
                unsigned long id = 0x100000000ul + first->client;

                if (first->app[0])
                {
                        unsigned int hash = hash_fnv1a(2166136261u, first->app, string_length(first->app));

                        id = ((unsigned long)first->uid << 32 | hash) | 0x8000000000000000ul;
                }
                ui_strips_add(&big->strips, id, mixer_name(first), agg[k].percent, agg[k].muted, 0, agg[k].playing, agg[k].left, agg[k].right, now);
        }
        ui_strips_end(&big->strips);
}

/* ---- the outputs ---- */

static struct ui_columns address_to mixer_columns(void)
{
        struct ui_columns address_to c = &mixer.big->columns;

        if (!c->count)
                c->sorted = c->hover = c->held = -1, c->count = 4, c->width[1] = 160, c->width[MIXER_COLUMN_PLAYS] = 60, c->width[MIXER_COLUMN_MIRROR] = 64;
        c->title[0] = WORDS(mixer_column_output), c->title[1] = WORDS(settings_column_status), c->title[MIXER_COLUMN_PLAYS] = WORDS(mixer_column_plays);
        c->title[MIXER_COLUMN_MIRROR] = WORDS(mixer_column_mirror);
        return c;
}

// The Outputs table's rows: Automatic, its state the output the server picked, checked while nobody chose one; then each output, its
// state whether it plays or has nothing plugged in (dim then), checked when it is the one chosen.
static fn mixer_output_describe(int id, struct ui_row address_to row)
{
        const struct audio_state address_to page = &mixer.big->copy;
        b32 chosen = page->output_why == AUDIO_STATE_WHY_CHOSEN;
        const struct audio_state_device address_to device;

        row->columns = mixer_columns(), row->cell_check = 1u << MIXER_COLUMN_PLAYS;
        if (!id)
        {
                row->label = language_of("Automatic");
                row->cells[1] = chosen ? null : page->device[0] ? page->device : null;
                row->cell_on = chosen ? 0 : 1u << MIXER_COLUMN_PLAYS;
                return;
        }
        if (id < 1 || (unsigned int)id > page->devices || id > AUDIO_STATE_DEVICES)
                return;
        device = &page->device_list[id - 1];
        row->label = device->flags & AUDIO_STATE_DEVICE_VIRTUAL ? WORDS(mixer_loopback) : device->description[0] ? device->description : device->name;
        if (device->flags & AUDIO_STATE_DEVICE_VIRTUAL)
        {
                row->cell_check = 1u << MIXER_COLUMN_MIRROR;
                row->cell_on = device->flags & AUDIO_STATE_DEVICE_MIRROR ? 1u << MIXER_COLUMN_MIRROR : 0;
                row->cells[1] = device->flags & AUDIO_STATE_DEVICE_MIRRORING ? WORDS(mixer_state_mirrored) : null;
                return;
        }
        row->cells[1] = device->flags & AUDIO_STATE_DEVICE_ACTIVE ? WORDS(mixer_state_playing) : device->flags & AUDIO_STATE_DEVICE_MIRRORING ? WORDS(mixer_state_mirrored)
                        : device->flags & AUDIO_STATE_DEVICE_UNPLUGGED ? WORDS(mixer_unplugged) : null;
        row->dim = (device->flags & AUDIO_STATE_DEVICE_UNPLUGGED) && !(device->flags & (AUDIO_STATE_DEVICE_ACTIVE | AUDIO_STATE_DEVICE_MIRRORING));
        row->cell_check |= 1u << MIXER_COLUMN_MIRROR;
        row->cell_on = (chosen && (device->flags & AUDIO_STATE_DEVICE_ACTIVE) ? 1u << MIXER_COLUMN_PLAYS : 0) |
                       (device->flags & AUDIO_STATE_DEVICE_MIRROR ? 1u << MIXER_COLUMN_MIRROR : 0);
        // The output that plays is no mirror of itself: its check stands as the list has it, and a press says nothing.
        row->cell_dim = device->flags & AUDIO_STATE_DEVICE_ACTIVE ? 1u << MIXER_COLUMN_MIRROR : 0;
}

// The Outputs table's rows from the page copied.
static fn mixer_outputs_list(void)
{
        struct ui_list address_to l = &mixer.big->outputs;
        const struct audio_state address_to page = &mixer.big->copy;

        if (!l->ids)
                l->ids = AUDIO_STATE_DEVICES + 1, l->describe = mixer_output_describe, l->dirty = &mixer.dirty, l->hover = l->down = -1, l->focus = -1;
        ui_list_begin(l);
        for (unsigned int k = 0; mixer.have && k <= page->devices && k <= AUDIO_STATE_DEVICES; k++)
                if (!ui_list_add(l, (int)k))
                        break;
        ui_list_end(l);
        l->revision++;
}

// A Plays check pressed: that output is the one that plays from now on, or Automatic is; the server reads the file within half a second,
// and the page says so.
static fn mixer_output_choose(int id)
{
        const struct audio_state address_to page = &mixer.big->copy;
        char line[sizeof(page->device_list[0].name) + 2];

        if (id < 0 || (unsigned int)id > page->devices || id > AUDIO_STATE_DEVICES || (id && (page->device_list[id - 1].flags & AUDIO_STATE_DEVICE_VIRTUAL)))
                return;
        string_copy_bounded((string_address)line, (string_address)(id ? page->device_list[id - 1].name : "default"), sizeof(line) - 1);
        string_append_bounded((string_address)line, (string_address) "\n", sizeof(line));
        compositor_volume_write(SETTING_AUDIO_DEVICE_PATH, line);
}

// A Mirror check pressed: Main is wired to the output in the sound graph's file, or the wire is taken off (control.c's ctl_graph_*: the file
// is read and written whole, so the rest of the person's wiring stays as it was); the server reads it when it moves.
static fn mixer_mirror_turn(int id)
{
        const struct audio_state address_to page = &mixer.big->copy;
        const struct audio_state_device address_to device;
        char main[AUDIO_GRAPH_KEY], to[AUDIO_GRAPH_KEY];

        if (id < 1 || (unsigned int)id > page->devices || id > AUDIO_STATE_DEVICES || (page->device_list[id - 1].flags & AUDIO_STATE_DEVICE_ACTIVE))
                return;
        device = &page->device_list[id - 1];
        audio_node_key(main, sizeof(main), AUDIO_NODE_COMBINER, AUDIO_GRAPH_MAIN);
        audio_node_key(to, sizeof(to), device->flags & AUDIO_STATE_DEVICE_VIRTUAL ? AUDIO_NODE_LOOPBACK : AUDIO_NODE_OUTPUT, device->name);
        if (device->flags & AUDIO_STATE_DEVICE_MIRROR)
                ctl_graph_unwire(main, to, 0);
        else
                ctl_graph_wire(main, to, 100, 0, 0);
}

// The page read again: true when what is shown changed. The strips follow it.
static b32 mixer_poll(b64 now)
{
        unsigned int before = mixer.big->copy.seq;
        b32 had = mixer.have, changed;

        if (!mixer.page && !mixer_map())
                mixer.have = false;
        else
                mixer.have = audio_state_read(mixer.page, &mixer.big->copy);
        changed = !mixer.listed || mixer.have != had || (mixer.have && mixer.big->copy.seq != before);
        // A page that was read is seen at its time, changed or not: it is remapped only once it has truly stopped (not read for MIXER_REMAP_NS).
        if (changed || mixer.have)
                mixer.seen_at = now;
        // A server that was started again has a page of its own: the old one is let go when it has not moved for a while.
        if (mixer.page && now - mixer.seen_at > MIXER_REMAP_NS)
        {
                mixer_unmap();
                mixer.seen_at = now;
        }
        if (changed)
                mixer_list(now);
        if (changed && mixer.outputs)
                mixer_outputs_list();
        mixer.listed = true;
        return changed;
}

/* ---- what is sent ---- */

static fn mixer_disconnect(void)
{
        if (mixer.big)
                ctl_disconnect(&mixer.big->ctl);
        mixer.connected = false;
}

// The volume and the mute that were changed, sent: once a pass of the loop, whatever number of events there were.
static fn mixer_flush(void)
{
        struct mixer_big address_to big = mixer.big;
        b32 failed = false;

        for (int k = 0; k < big->strips.count && !failed; k++)
        {
                struct ui_strip address_to strip = &big->strips.item[k];
                unsigned long volume = (unsigned long)strip->percent * MIXER_VOLUME / 100;
                long answer = 0;

                if (!big->send[k])
                        continue;
                if (!mixer.connected)
                {
                        if (ui_kit.now < mixer.connect_again)
                                break;
                        mixer.connected = ctl_connect(&big->ctl, mixer.socket_path) == 0;
                        if (!mixer.connected)
                        {
                                mixer.connect_again = ui_kit.now + 500000000ll;
                                break;
                        }
                }
                if (strip->master && !mixer.recording)
                {
                        if (big->send[k] & 1)
                                answer = ctl_set_sink_volume(&big->ctl, big->sink, volume);
                        if (answer >= 0 && (big->send[k] & 2))
                                answer = ctl_set_sink_mute(&big->ctl, big->sink, strip->muted);
                        if (answer >= 0 && (big->send[k] & 1) && !strip->muted && strip->percent > 0)
                        {
                                canvas_jingle_play(&big->ctl, &mixer.jingle, mixer.socket_path, CANVAS_JINGLE_VOLUME, CTL_NONE, (long)(ui_kit.now / 1000000ll), 60);
                                if (!big->ctl.open)
                                        mixer.connected = false;
                        }
                }
                else if (strip->master)
                {
                        if (big->send[k] & 1)
                                answer = ctl_set_source_volume(&big->ctl, big->source, volume);
                        if (answer >= 0 && (big->send[k] & 2))
                                answer = ctl_set_source_mute(&big->ctl, big->source, strip->muted);
                }
                else if (k >= big->device && k - big->device < UI_STRIPS_MOST)
                        for (int member = 0; member < big->group[k - big->device].count && answer >= 0; member++)
                        {
                                unsigned long number = big->group[k - big->device].member[member];

                                if (big->send[k] & 1)
                                        answer = mixer.recording ? ctl_set_output_volume(&big->ctl, number, volume) : ctl_set_input_volume(&big->ctl, number, volume);
                                if (answer >= 0 && (big->send[k] & 2))
                                        answer = mixer.recording ? ctl_set_output_mute(&big->ctl, number, strip->muted) : ctl_set_input_mute(&big->ctl, number, strip->muted);
                        }
                // A connection that broke is made again at the next pass, and what was to be sent stays to be; what the server
                // refused or no longer has is not asked again.
                if (answer == CTL_FAILED)
                {
                        mixer_disconnect();
                        failed = true;
                        break;
                }
                big->send[k] = 0;
        }
}

/* ---- the window ---- */

// The other page shown: what was to be sent is sent first, and the strips are listed again from nothing (their keys, their scroll and what they
// held are the other page's). The Outputs page (MIXER_PAGE_OUTPUTS) is a table, listed from the page as it is.
static fn mixer_show(int page)
{
        struct ui_strips address_to strips = &mixer.big->strips;
        b32 recording = page == 1;

        if (page == MIXER_PAGE_OUTPUTS)
        {
                if (mixer.outputs)
                        return;
                mixer_flush();
                mixer.outputs = true;
                mixer_outputs_list();
                mixer.dirty = true;
                return;
        }
        if (!mixer.outputs && mixer.recording == recording)
                return;
        mixer_flush();
        mixer.outputs = false;
        mixer.recording = recording;
        strips->ready = 0, strips->count = 0, strips->before_count = 0, strips->focus_id = 0;
        memory_zero(mixer.big->send, sizeof(mixer.big->send));
        mixer.capture_off = false;
        mixer_list(ui_kit.now);
        mixer.dirty = true;
}

// A button of the window acted. Allow (0): recording is turned on, where the server reads it; its page follows within a moment. The Mixer row (1):
// the whole mixer is started, in the face this one is drawn in, and the popup goes (false) once it has.
static b32 mixer_act(int which)
{
        string_address face = mixer_app.font ? mixer_app.font : (string_address)UI_FONT_REGULAR;
        string_address words[5] = {(string_address) "/mixer", (string_address) "-f", face, null, null};

        if (!which)
        {
                compositor_volume_write(mixer.capture_path, "on\n");
                mixer.dirty = true;
                return true;
        }
        if (mixer.recording)
                words[1] = (string_address) "-i", words[2] = (string_address) "-f", words[3] = face;
        return !ui_start_apart(words, mixer.recording ? 4 : 3);
}

static int mixer_page_now(void)
{
        return mixer.outputs ? MIXER_PAGE_OUTPUTS : mixer.recording ? 1 : 0;
}

// A tab was chosen: its page is shown.
static b32 mixer_tabbed(int which)
{
        return (void)which, mixer_show(mixer.tabs.at), true;
}

// The window as a tree, every size and place the tree's: the tabs (the full window; they take no press while there is no page to show), the
// strips' area, the line that says what there is to say of the output (the window; the popup is a strip wide), and the Mixer row at the foot
// of the popup, a button as wide as a strip. With recording off the strips have no height: the line that says so is above Allow, the two in
// the middle. The strips are put where the tree says.
static fn mixer_layout(void)
{
        struct ui address_to ui = &mixer.ui;
        struct ui_control address_to c = &mixer.tabs;

        if (c->kind != UI_TABS)
                c->kind = UI_TABS, c->variant = UI_TABS_SEGMENTED, ui_control_start(c);
        c->count = 3;
        c->items[0] = WORDS(mixer_playback), c->items[1] = WORDS(mixer_recording), c->items[2] = WORDS(mixer_outputs);
        c->at = mixer_page_now(), c->disabled = !mixer.have;
        ui_view_begin(&mixer.big->view, ui, mixer.width, -mixer.height);
        ui_control(c, .class = "tabs", .hidden = mixer.quick, .on = mixer_tabbed);
        if (mixer.outputs && mixer.have)
                ui_rows(&mixer.big->outputs, .class = "list", .grow = 1);
        else ui_col(.class = "middle", .grow = 1)
        {
                ui_host(&mixer.strips_box, .grow = !mixer.capture_off, .keys = 1); // the strips' own keys: the kit's arrows hand them over
                if (mixer.capture_off)
                        ui_row(.class = "foot.middle")
                                ui_button(WORDS(mixer_allow), .class = "action.outlined", .on = mixer_act);
        }
        if (mixer.note && !mixer.quick && !mixer.outputs)
                ui_row(.class = "bar")
                        ui_text(mixer.note, .class = "warning");
        if (mixer.quick)
                ui_row(.class = "foot.middle")
                        ui_button(language_of("Mixer"), .class = "outlined", .w = UI_STRIP_W, .h = UI_BUTTONS_H, .on = mixer_act, .arg = 1);
        ui_view_end(&mixer.big->view);
        if (mixer.outputs && mixer.have)
                mixer.strips_box.w = mixer.strips_box.h = 0;
        ui_strips_place(ui, &mixer.big->strips, mixer.strips_box.x, mixer.strips_box.y, mixer.strips_box.w, mixer.strips_box.h);
}

static fn mixer_draw(unsigned int address_to pixels)
{
        struct ui address_to ui = &mixer.ui;
        struct ui_strips address_to strips = &mixer.big->strips;
        const struct audio_state address_to page = &mixer.big->copy;

        ui_begin(ui, pixels, mixer.own.table->stride, mixer.width, mixer.height);
        mixer_layout();
        if (!mixer.have)
        {
                ui_strips_message(ui, strips, WORDS(mixer_off), false);
                return;
        }
        if (mixer.outputs)
        {
                struct ui_list address_to l = &mixer.big->outputs;
                l->lit = l->focus >= 0;
                l->keys = mixer.focused && !mixer.big->view.keys && !mixer.big->view.group.keys;
                return ui_view_draw(ui, &mixer.big->view, mixer.focused);
        }
        ui_strips_draw(ui, strips, mixer.focused && !mixer.big->view.group.keys && !mixer.big->view.keys);
        ui_view_draw(ui, &mixer.big->view, mixer.focused);
        // What there is to say instead of strips or beside them.
        if (mixer.capture_off)
                ui_strips_message(ui, strips, WORDS(mixer_recording_off), false);
        else if (mixer.recording && !page->input[0] && !strips->count)
                ui_strips_message(ui, strips, WORDS(mixer_no_mic), false);
        else if (mixer.recording && strips->count <= 1)
                ui_strips_message(ui, strips, WORDS(mixer_nobody), true);
        else if (!mixer.recording && !mixer.quick && strips->count <= 1)
                ui_strips_message(ui, strips, WORDS(mixer_empty), true);
}

static b32 mixer_event(const struct window_event address_to event)
{
        struct ui address_to ui = &mixer.ui;
        b32 down = (event->flags & WINDOW_KEY_DOWN) != 0;
        p32 bits, asks;

        if (event->type == WINDOW_EVENT_KEY && down && event->a == UI_KEY_ESCAPE)
                return !mixer.quick;
        // The pages: Control with Page Up and Page Down, or Tab (a press on a tab is the view's, below).
        if (!mixer.quick && mixer.have && event->type == WINDOW_EVENT_KEY && down && (event->flags & WINDOW_KEY_CONTROL) &&
            (event->a == UI_KEY_PAGE_UP || event->a == UI_KEY_PAGE_DOWN || event->a == UI_KEY_TAB))
        {
                int page = mixer_page_now(), back = event->a == UI_KEY_PAGE_UP || (event->a == UI_KEY_TAB && (event->flags & WINDOW_KEY_SHIFT));

                mixer_show((page + (back ? MIXER_PAGE_OUTPUTS : 1)) % (MIXER_PAGE_OUTPUTS + 1));
                return true;
        }
        mixer_layout();
        // The view's: the tabs (a press on one and its release show its page), Allow (recording is off) and the popup's Mixer row. A strip's held
        // control is released by the strips' own call below: the kit reports a release only to the call whose controls hold the press.
        asks = ui_view_event(ui, &mixer.big->view, event);
        if (asks & UI_VIEW_QUIT)
                return false;
        mixer.dirty |= (asks & UI_VIEW_DRAW) != 0;
        if (asks & UI_VIEW_TAKEN)
                return true;
        if (mixer.outputs)
        {
                struct ui_list address_to l = &mixer.big->outputs;

                if (event->type == WINDOW_EVENT_KEY && down && l->count > 0)
                {
                        b32 moved = false;
                        int key = (int)event->a;

                        if ((key == UI_KEY_ENTER || key == UI_KEY_ENTER_PAD || key == UI_KEY_SPACE) && !(event->flags & WINDOW_KEY_REPEAT))
                        {
                                if (l->focus < 0)
                                        l->focus = l->id[0];
                                if (l->focus >= 0)
                                {
                                        const struct audio_state address_to page = &mixer.big->copy;
                                        b32 virt = l->focus > 0 && (unsigned int)l->focus <= page->devices &&
                                                   (page->device_list[l->focus - 1].flags & AUDIO_STATE_DEVICE_VIRTUAL) != 0;
                                        if (key == UI_KEY_SPACE && l->focus > 0 && (unsigned int)l->focus <= page->devices &&
                                            !(page->device_list[l->focus - 1].flags & AUDIO_STATE_DEVICE_ACTIVE))
                                                mixer_mirror_turn(l->focus);
                                        else if (virt)
                                                mixer_mirror_turn(l->focus);
                                        else
                                                mixer_output_choose(l->focus);
                                        mixer.dirty = true;
                                }
                                return true;
                        }
                        if (ui_view_list_key(ui, &mixer.big->view, l, key, &moved))
                                mixer.dirty = true;
                        return true;
                }
                if (event->type == WINDOW_EVENT_MOTION || event->type == WINDOW_EVENT_BUTTON)
                {
                        int hover = l->hover, down_row = l->down, scroll = l->scroll.scroll;
                        int s_hover = l->scroll.hover, s_held = l->scroll.held, cell_down = l->cell_down;

                        ui_view_list_click(ui, &mixer.big->view, event, ui_kit.pointer_x, ui_kit.pointer_y, null);
                        if (l->toggled)
                        {
                                if (l->toggled_cell == MIXER_COLUMN_PLAYS)
                                        mixer_output_choose(l->toggled - 1);
                                else if (l->toggled_cell == MIXER_COLUMN_MIRROR)
                                        mixer_mirror_turn(l->toggled - 1);
                                l->toggled = 0;
                                mixer.dirty = true;
                        }
                        else if (event->type == WINDOW_EVENT_BUTTON || l->hover != hover || l->down != down_row ||
                                 l->scroll.scroll != scroll || l->scroll.hover != s_hover || l->scroll.held != s_held ||
                                 l->cell_down != cell_down)
                                mixer.dirty = true;
                }
                return true;
        }
        bits = ui_strips_event(ui, &mixer.big->strips, event);
        if (mixer.big->strips.changed >= 0 && mixer.big->strips.changed < UI_STRIPS_MOST)
        {
                if (bits & UI_STRIPS_VOLUME)
                        mixer.big->send[mixer.big->strips.changed] |= 1;
                if (bits & UI_STRIPS_MUTE)
                        mixer.big->send[mixer.big->strips.changed] |= 2;
        }
        if (bits & UI_STRIPS_DRAW)
                mixer.dirty = true;
        return true;
}

// The timer: what is to be sent, then the page looked at as often as it is written, and the time to the next look.
static long mixer_tick(long timeout, long address_to other)
{
        b64 now = (b64)ui_kit.now;
        b32 away = (mixer.own.table->state[mixer.own.row] & WINDOW_MINIMIZED) != 0;

        (void)other;
        mixer_flush();
        if (now >= mixer.next_poll)
        {
                b32 playing = false;

                if (mixer_poll(now) && !away)
                        mixer.dirty = true;
                for (int k = 0; k < mixer.big->strips.count; k++)
                        playing |= mixer.big->strips.item[k].playing;
                mixer.next_poll = now + (away ? MIXER_HIDDEN_NS : playing ? MIXER_POLL_NS : MIXER_QUIET_NS);
        }
        return ui_deadline_wait(timeout, now, mixer.next_poll);
}

// How many strips wide the recording popup is: the microphone and up to three programs, and room for a line beside the microphone at least.
static int mixer_quick_shown(int count)
{
        return count < 3 ? 3 : count > 4 ? 4 : count;
}

static int mixer_open(void)
{
        int width = ui_px(&mixer.ui, MIXER_WIDTH), height = ui_px(&mixer.ui, mixer.quick ? MIXER_QUICK_H : MIXER_HEIGHT);

        // The popup is not lifted by a second start: pressed again, the cell puts it away.
        // The same, and the other window is asked to show page (0 up) as well: the window's page hook (ui_app) is told.
        if (!mixer.quick && (mixer.recording || mixer.outputs ? ui_lift_row(&mixer.own, (string_address) "mixer", false, (unsigned int)mixer_page_now() + 1)
                                                              : ui_lift_other(&mixer.own, (string_address) "mixer", false)))
                return 0;
        if (!(mixer.big = ui_app_map(&mixer_app, sizeof(struct mixer_big))))
                return 1;
        mixer_app.view = &mixer.big->view;
        // The page is read first: the popup is as wide as the strips it shows come to in the kit's row (ui_strips_tree), the output's one, or on the
        // Recording page the microphone and up to three programs (room for a line beside one at least).
        mixer_poll((b64)ui_kit.now);
        if (mixer.quick)
                width = ui_strips_tree(&mixer.ui, &mixer.big->strips, mixer.recording ? mixer_quick_shown(mixer.big->strips.count) : 1, 0);
        ui_app_place(&mixer_app, width, height);
        return -1;
}

// A second start of the mixer with -i or -o asked this one for the Recording or the Outputs page: the page a press on its tab shows.
static fn mixer_asked(unsigned int page)
{
        if (!mixer.quick)
                mixer_show(page == 1 || page == MIXER_PAGE_OUTPUTS ? (int)page : 0);
}

static fn mixer_close(void)
{
        mixer_disconnect();
        mixer_unmap();
}

static struct ui_app mixer_app = {
        .own = &mixer.own,
        .ui = &mixer.ui,
        .missing = (string_address) "mixer: no window: the compositor's desktop is not up\n",
        .title = (string_address) "Mixer",
        .name = (string_address) "mixer",
        .glass = 0, // the kit's surface, as every window that stays is
        .nofont = (string_address) "mixer: no font to draw with (-f FONT.ttf), pid ",
        .dirty = &mixer.dirty,
        .focused = &mixer.focused,
        .ground = &mixer.ground,
        .open = mixer_open,
        .event = mixer_event,
        .tick = mixer_tick,
        .close = mixer_close,
        .page = mixer_asked,
        .width = &mixer.width,
        .height = &mixer.height,
        .shown = &mixer.shown,
        .draw = mixer_draw,
};

static b32 mixer_main()
{
        memory_zero(&mixer, sizeof(mixer));
        mixer.page_path = AUDIO_STATE_PATH;
        mixer.socket_path = MIXER_SOCKET;
        mixer.capture_path = SETTING_AUDIO_CAPTURE_PATH;
        for (positive at = 1, took; at < (positive)program_argument_count(); at += took)
        {
                string_address value;

                if ((took = ui_app_option(&mixer_app, at)))
                        continue;
                took = 1;
                if (string_equals(program_argument(at), (string_address) "-i"))
                        mixer.recording = true;
                else if (string_equals(program_argument(at), (string_address) "-o"))
                        mixer.outputs = true; // its first look at the page lists them (mixer_poll)
                else if (string_equals(program_argument(at), (string_address) "-q"))
                {
                        mixer.quick = true;
                        mixer_app.glass = WINDOW_GLASS | WINDOW_DISMISS | WINDOW_NO_TAB; // glass over what is under it, put away by a press anywhere but on it, and no tab
                        mixer_app.dismiss = true;                          // and by the keys going elsewhere
                        mixer_app.name = (string_address) "mixer-quick";
                }
                else if ((value = ui_argument(at, (string_address) "-p")))
                        mixer.page_path = (const char address_to)value, took = 2;
                else if ((value = ui_argument(at, (string_address) "-s")))
                        mixer.socket_path = (const char address_to)value, took = 2;
        }
        return ui_app_run(&mixer_app);
}

#endif // MOONWATER_CANVAS_MIXER
