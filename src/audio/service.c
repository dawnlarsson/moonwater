/*
        The sound server of Moonwater's desktop, `audio`: the process that listens on a socket for programs that play
        sound, mixes them (mix.c, pulse.c) and plays the mix on a sound card (alsa.c).

            audio [-S SOCKET] [-C DIRECTORY] [-d CARD:DEVICE] [-o FILE] [-n] [-r RATE] [-M]
            audio -t [-S SOCKET]

        It is a process of its own and not a part of the compositor: the compositor holds the display and every input
        device, and a parser of what any program may send has no place in it; the compositor's frame can take longer
        than the period of a sound card; and sound should outlive a desktop that is restarted. The machine script
        starts it with the desktop and starts it again when it ends.

        A sound card starts with its own mixer muted (the hardware does, and nothing else sets it here: no alsactl, no
        PulseAudio), so when the card is opened its output controls are put where a sound is heard (alsa.c,
        audio_mixer_prepare: the switches on, the gains at 0 dB, auto-mute on), and what was found and done is on the page
        and in the log. -M leaves the card's mixer as it is (to see what a card does without it). `audio -t` is a client: a
        second of 440 Hz played through the running server and what happened said in words (`moonwater audio test`).

        The socket is /run/moonwater/pulse/native (mode 0666: what a program on the machine is allowed to do there is
        decided by who it is, pulse.c, and by the caps), and a program reaches it with PULSE_SERVER=unix:PATH. The card
        is the first with a playback device that is not an HDMI one, else the first there is; with none the server
        runs on a clock of its own and the programs play to nowhere, so they start and are never told there is no
        sound server. -d names a card and device, -o writes what is played to a file (raw 16-bit stereo) as it plays,
        -n takes no card, -r is the rate it asks of the card.

        One loop and one thread: it waits for the socket, the programs' sockets and the card (or the clock) in one
        poll, and a pass of it does a bounded amount of work, so a program that writes too much, reads too little or
        stops cannot make the sound late for the others. The card is kept filled to three periods of 2.67 ms (a stream with a
        buffer of at most 20 ms gets four periods of 1.33 ms, 5.3 ms in all, and the output keeps the card's rate of the stream); the
        loop asks the system for a real-time priority and says so in its log when it does not get one.

        Programs that record are served by the same loop: every capture device of every card is a source (and the monitor
        of every sink is one), a capture device is opened while a program listens to it and for a second after, and what
        it reads is given to the engine a period at a time. The person's switch /root/audio.capture (on or off) decides
        whether any program may record; /root/audio.source names the default source, and /root/audio.source.volume and
        .mute are its level.
*/
#ifndef MOONWATER_AUDIO_SERVICE
#define MOONWATER_AUDIO_SERVICE

#include "../canvas/machine.h" // machine_handset: whether the card's routing is read (ucm.c)
#include "mix.c"
#include "alsa.c"
#include "ucm.c"
#include "pulse.c"
#include "state.c"
#include "graph.c"

#define AUDIO_SOCKET "/run/moonwater/pulse/native"
#define AUDIO_RUN_DIRECTORY "/run/moonwater"
#define AUDIO_PULSE_DIRECTORY "/run/moonwater/pulse"
#define AUDIO_BACKLOG 16
#define AUDIO_READ 65536              // one read from a client; a client gets AUDIO_READS of them a pass
#define AUDIO_READS 4
#define AUDIO_ACCEPTS 4
#define AUDIO_PERIOD 128              // frames of a period at 48000 Hz (2.67 ms), and the card kept AUDIO_FILL periods ahead of the mixer
#define AUDIO_FILL 3
#define AUDIO_PERIOD_LOW 64           // a low-latency output (its first stream asks for at most AUDIO_LOW_MS of buffer): 1.33 ms periods,
#define AUDIO_FILL_LOW 4              // kept four periods ahead (5.3 ms): two and three underran under full CPU load on the USB card
#define AUDIO_LOW_MS 20               // the buffer of a stream (tlength) at most this many ms makes its output low-latency
#define AUDIO_STALL_NS 10000000000ull // a client that has taken none of what it was sent for this long is dropped
#define AUDIO_RESCAN_NS 2000000000ull
#define AUDIO_GAME_LOOK_NS 250000000ull   // how often a playing output reads whether a game is fullscreen (the compositor's game slice)
#define AUDIO_GAME_HOLD_NS 1000000000ull  // how long that has to hold before the output's periods follow it (an Alt-Tab reopens no card)
#define AUDIO_GAME_XRUNS 3                // underruns in AUDIO_GAME_XRUN_NS of a game's low periods that send it back to the normal ones
#define AUDIO_GAME_XRUN_NS 10000000000ull
#define AUDIO_SETTINGS "/root"
#define AUDIO_APPS 64
#define AUDIO_STATE_NS 16000000ull       // the page is written this often while anything plays
#define AUDIO_STATE_IDLE_NS 500000000ull // and this often when all is quiet
#define AUDIO_SETTINGS_NS 500000000ull   // the settings files are read again this often
#define AUDIO_DEVICES_NS 3000000000ull   // and the cards looked at again
#define AUDIO_SUSPEND_NS 5000000000ull   // the output is released after this long with no stream playing and no program recording
#define AUDIO_SAVE_NS 1000000000ull      // a change is written to the settings this long after the last
#define AUDIO_POLLIN 1
#define AUDIO_POLLOUT 4
#define AUDIO_POLLERR 8
#define AUDIO_POLLHUP 16
#define AUDIO_CAPTURE_LINGER_NS 1000000000ull      // a capture device is kept open this long after the last program stopped listening
#define AUDIO_CAPTURE_RETRY_NS 2000000000ull       // and one that could not be opened is tried again after this
#define AUDIO_CAPTURE_ROUNDS 4                     // blocks one wake of a capture device reads at most
#define AUDIO_JOB_OPEN 1
#define AUDIO_JOB_CLOSE 2
#define AUDIO_JOB_MIRROR_OPEN 3
#define AUDIO_JOB_MIRROR_CLOSE 4
#define AUDIO_MIRROR_SETTLE 10                     // seconds a mirror's fill is brought back to its target over, by the nudge of its step
#define AUDIO_MIRROR_PPM 1000                      // the most the step is nudged, in parts a million: two cards' clocks differ by tens
#define AUDIO_MIRROR_RETRY_NS 5000000000ull        // a mirror that could not be opened is tried again after this
#define AUDIO_LOOPBACK_NAME "moonwater.loopback"     // the loopback microphone's name in the mirror list and the output list
#define AUDIO_LOOPBACK_DESCRIPTION "Loopback microphone"
#define AUDIO_MIC_PREFIX "moonwater.combiner." // a combiner's microphone is this and its name, as programs see it
#define AUDIO_CAPTURE_SLACK 32                 // frames a microphone wired to an output is held beyond the block it is pulled for (its card's pointer moves in steps)

struct audio_poll
{
        int handle;
        short events, returned;
};


static struct
{
        struct pulse pulse;
        int listen, signals, timer;
        int *live, live_count, live_dirty; // the connected clients, in a list the passes visit (rebuilt when one came or went)
        int snd_wd, devices_due, suspended; // the watch on /dev/snd; a device rescan is due; the output is released (no card, no clock)
        positive idle_since, resume_at;     // since when nothing plays (0: something does); the resume being timed (0: none)
        unsigned long long resume_frames;
        int notify, settings_due;       // inotify on the settings directory (-1 when refused: the look is then every half second), and a look it asked for
        // The per-slot tables of the service: as many slots as the engine's (audio_slots_fit), each slot's descriptor, stall mark and texts.
        long slots;
        int *fd;
        positive *stalled;
        struct audio_poll *wanted;      // the descriptors one pass waits on (audio_poll_fit), and whose slot or job each is
        long *owner;
        long poll_slots;
        struct audio_pcm pcm;
        long sink, rate;                // the rate the output runs at now (the card's, or the clock's)
        long asked;                     // the rate the card is opened at next: the first stream's when the card takes it, else default_rate
        int asked_low;                  // and with the low-latency periods (the first stream's buffer is small)
        int low;                        // the output runs with the low-latency periods
        long period;                    // frames of a period of the output (the clock's tick, and the card's period asked for)
        long default_rate;              // 48000 unless -r says otherwise: what the output runs at when no stream asks for another
        long played_rate;               // the rate of the playback stream that plays (the first of them) at the last pass; 0 when none
        int file;
        int no_card;
        long card, device;
        const char *socket_path;
        const char *page_path;
        // What the loop measures of itself: how long a pass takes, how late the clock's wake was, how little the card held when it was
        // refilled; in buckets of a power of two of microseconds (bucket n is under 2^n us), and the worst of each.
        struct
        {
                unsigned long wakes, slips;
                unsigned long pass[16], late[16];
                unsigned long held[32];         // what the card held at a wake, in eighths of a period (the last bucket: four periods or more)
                positive worst_pass, worst_late, due;
                long min_fill, target;
        } stats;
        long budget;                    // bytes of what clients sent that a pass may still read: a flood is taken over several passes, the sound between them
        positive rescan_at, started_at;
        unsigned long long frames_played;
        const char *settings;           // where /root/audio.* are
        struct audio_state *page;
        int page_whole;                 // the next write copies the whole page: a page that was just mapped may hold what an earlier server wrote
        // The texts a stream and a record show, kept while the programs' properties are as they were (their version and their connection's):
        // the page is written every 16 ms, and cleaning three texts a stream each time was most of its cost.
        struct audio_text_cache
        {
                int valid;
                unsigned long owner, of;
                unsigned owner_version, of_version;
                char app[48], media[48], icon[32];
        } *text, *record_text;
        positive state_at, settings_at, devices_at, save_at, dirty_since;
        // A fullscreen game's low-latency periods (audio_game_pass): the last look and what it saw since when, whether the output's low
        // periods are the game's (not a stream's own ask), and the underruns counted from game_xrun_at, after which game_backed holds the
        // normal periods until no game is fullscreen.
        positive game_at, game_since, game_xrun_at;
        int game_seen, game_forced, game_backed;
        unsigned long game_xruns;
        int dirty;                      // a volume, a mute or a program's volume changed and is to be kept
        unsigned long applied_volume;   // what the settings files last said (or the server last wrote), so its own write is not read as a change
        int applied_mute;
        char applied_device[PULSE_NAME];
        char wanted_device[PULSE_NAME]; // the person's choice of card, "" for the first that is not HDMI
        int device_count;
        long device_room;
        struct audio_state_device *devices; // every output of every card (the page's old list shows the first AUDIO_STATE_DEVICES), grown
        struct { char name[PULSE_VALUE + 1]; unsigned long volume; int mute; } apps[AUDIO_APPS];
        int app_count;
        char active_name[PULSE_NAME], active_description[PULSE_DESCRIPTION];
        long active_card;               // the card the output plays on (valid while pcm.fd is open)
        // The capture devices: each is a source of the engine; its PCM is open while a program listens, or while it is wired in the graph.
        // A microphone wired to an output (monitoring) has a resampler of its own the frames it reads are put on, which the mix pulls
        // from at the output's rate, its step nudged by how full it is (from its card's clock to the output's, as a mirror's is).
        struct audio_input
        {
                int used, failed, opening, wired;
                long slot, card, device, route; // route: the UCM route opened first (-1 for a PCM device)
                char name[PULSE_NAME], description[PULSE_DESCRIPTION];
                struct audio_pcm pcm;
                positive idle_since, retry_at;
                struct audio_resampler *fifo;   // while it is wired: what it read, to be pulled at the output's rate
                struct audio_table *fifo_table;
                unsigned long fifo_step;        // the step at the two rates, which the nudge moves
                float fifo_error;               // how full it is less its aim, smoothed
                long fifo_aim, fifo_rin, fifo_rout;
                unsigned long fifo_short;       // pulls it could not fill (its card was late)
        } *input;
        long input_room;
        int inputs_open;
        // The opening and the closing of a capture device are slow on some hardware (a USB device takes 20 ms to prepare and 7 to close),
        // which is longer than the card holds of what is playing: a thread does them, one at a time, and tells the loop on a pipe.
        struct
        {
                int kind, k, running, done;
                struct audio_pcm pcm;
                long card, device, result, rate, period, fill;
                int routed;                    // the card is routed (ucm.c): its mixer is the routing's, and the open leaves it alone
                thread address_to handle;
                positive took;
                struct audio_mixer_report mix; // what the open did to the card's capture controls
        } job;
        int wake[2];
        /*
                Mirrors: the outputs the graph wires something into that are not the output that plays, each its own card at its own rate on
                its own clock. Each block mixed is given to every mirror too, what is wired into its node (audio_mirrors_feed): resampled
                from the output's rate to the mirror's by a table that is never exact, whose step is nudged by how far the mirror's card is
                from its target fill (smoothed), so a card whose clock runs a little fast or slow is followed and never slips. A mirror is
                opened and closed by the job thread, never on the loop (an HDMI pin takes tens of milliseconds to open: the output holds 8),
                for the output's open it was made for (output_gen): an output opened again has its mirrors opened again with it.
        */
        struct audio_mirror
        {
                char name[PULSE_NAME];
                int wanted, opening, open, failed;
                long node;                      // its node in the graph, -1 while none wires into it
                long aim;                       // the fill it is kept at: the output's, less what its resampler holds back
                unsigned int gen;               // the output's open it is for
                long card, device, route;       // route: the UCM route of a phone's output (-1 for a PCM device)
                struct audio_pcm pcm;
                struct audio_table *table;
                unsigned long step;             // the resampler's step at the two rates, which the nudge moves
                float error;                    // the card's fill less its target, in frames, smoothed
                unsigned long xruns, dropped;
                positive retry_at;
                struct audio_resampler rs;
        } *mirror;
        long mirror_room;
        unsigned int output_gen;        // counted up at each open of the output
        int mirrors_live;               // mirrors open for this open of the output, with a table: none costs the output one load a block
        int loopback_wanted;            // the graph wires something into the loopback microphone (AUDIO_LOOPBACK_NAME)
        long loopback;                  // its source's slot while there is one, 0 for none (a loopback is never a monitor's place)
        float mirror_out[2][AUDIO_BLOCK];
        /*
                The sound graph (graph.c): the person's wiring as the file says it (plan), and the nodes there are with their wires (graph),
                built again when a node comes or goes or the file moves (graph_dirty). Each stream's program node is stream_node[slot]; a
                combiner of the person's is offered to programs as a microphone (mic, by its name: a loopback source of the engine).
        */
        struct audio_plan plan;
        struct audio_graph graph;
        int graph_dirty, graph_read, graph_absorbed;
        int graph_keeps;                // something is wired that plays with no stream of the engine's (a microphone, a machine): the output is kept
        long node_main, node_clock, node_loopback, node_capture; // node_capture: the default microphone's (capture:default)
        long *stream_node;
        long stream_node_room;
        unsigned long long *stream_id; // and what that node is, which a stream fading out (no program any more) is still found by
        unsigned long streams_seen;     // the engine's streams freed at the last build: a stream that faded out is a build too
        unsigned long long remote_sum;  // what Waterlink's rows said at the last build
        char *graph_text;               // the file's text as last read
        long graph_text_room;
        struct audio_mic { char name[AUDIO_GRAPH_KEY]; long source; int keep; } *mic;
        long mics, mic_room;
        float graph_scratch[2][AUDIO_BLOCK];
        float silence[AUDIO_BLOCK];
        // The page's graph (state.c, version 5): its rows as this pass makes them and as the page has them, and the file's size.
        struct audio_state_node *page_nodes, *held_nodes;
        struct audio_state_edge *page_edges, *held_edges;
        long page_node_room, page_edge_room;
        unsigned int page_nodes_held, page_edges_held;
        long page_bytes;
        int page_fd;
        unsigned char mirror_bytes[AUDIO_BLOCK * AUDIO_CHANNELS_MAX * 4];
        struct audio_mixer_report hw;   // what was found and done to the output card's mixer when it was opened
        unsigned int pick_why, why;     // why the card last looked at is the best, and why the one open plays (AUDIO_STATE_WHY_*)
        long pick_route;                // the UCM route of the output picked (its index in the card's routing), or -1 for a PCM device
        int hw_done, leave_mixer, test; // the report is of this open; -M leaves the mixer as the card has it; -t is the tone
        int input_internal;             // set while the service itself changes the sources, so the host's notice of it is not taken for the person's choice
        char wanted_source[PULSE_NAME]; // the person's choice of default source, "" for the best there is
        char applied_source[PULSE_NAME];
        unsigned long applied_in_volume; // the level of the input as the settings last said it (or the server last wrote it)
        int applied_in_mute, applied_capture;
        struct
        {
                unsigned long wakes, overruns, opens;
                unsigned long pass[16];
                positive worst_pass, worst_open;
                unsigned long long frames;
        } capture;
        float in_planes[AUDIO_CHANNELS_MAX][AUDIO_BLOCK];
        unsigned char in_block[AUDIO_BLOCK * AUDIO_CHANNELS_MAX * 4];
        unsigned char block[AUDIO_BLOCK * 8 * 4];
        long block_at, block_left;      // the mixed block for the card: frames from block_at not yet taken by the card
        unsigned char read[AUDIO_READ];
        unsigned char file_block[AUDIO_BLOCK * 4];
} audio_service; // zeroes only: an initialiser with a -1 in it would put its 4 MiB in the file

static void audio_rows_fit(void **table, long *room, long want, long size);

// Something plays or something records: the loop looks at the page and the clients sixty times a second, else twice.
static int audio_busy(void)
{
        return audio_service.pulse.streams_made != audio_service.pulse.streams_freed || audio_service.pulse.records_made != audio_service.pulse.records_freed;
}

#define audio_call(number, a, b, c, d, e, f) ((long)system_call_6((number), (a), (b), (c), (d), (e), (f)))

/* The five kernel calls of alsa.c. */
static long audio_sys_open(const char *path, int flags)
{
        return audio_call(syscall(openat), (positive)AT_FDCWD, (positive)path, (positive)(flags | O_CLOEXEC | O_NOFOLLOW), 0, 0, 0);
}

static long audio_sys_close(int fd)
{
        return audio_call(syscall(close), (positive)fd, 0, 0, 0, 0, 0);
}

static long audio_sys_ioctl(int fd, unsigned long request, void *argument)
{
        return audio_call(syscall(ioctl), (positive)fd, request, (positive)argument, 0, 0, 0);
}

static long audio_sys_read(int fd, void *buffer, unsigned long bytes)
{
        return audio_call(syscall(read), (positive)fd, (positive)buffer, bytes, 0, 0, 0);
}

static long audio_sys_write(int fd, const void *buffer, unsigned long bytes)
{
        return audio_call(syscall(write), (positive)fd, (positive)buffer, bytes, 0, 0, 0);
}

/* The host of pulse.c. */
static void *audio_host_alloc(void *context, long bytes)
{
        (void)context;
        if (bytes <= 0)
                return 0;
        return memory_checked((positive)bytes);
}

static void audio_host_release(void *context, void *block, long bytes)
{
        (void)context;
        memory_free(block, (positive)bytes);
}

static long audio_host_now(void *context)
{
        (void)context;
        return (long)(clock_monotonic_nanoseconds() / 1000);
}

// The microseconds the card holds for a stream that asks for asked_us in all (pulse_playback_attributes takes them off what a stream
// that adjusts its latency keeps queued): the target of the card that plays, or of the one a stream that asks for so little would
// open; nothing on the clock, which holds nothing.
static long audio_host_latency(void *context, long sink, long asked_us)
{
        int low = asked_us <= AUDIO_LOW_MS * 1000;

        (void)context;
        (void)sink;
        if (audio_service.no_card || (audio_service.pcm.fd < 0 && !audio_service.suspended))
                return 0;
        if (audio_service.pcm.fd >= 0 && audio_service.played_rate)
                return (long)((positive)audio_service.pcm.target * 1000000ull / (positive)audio_service.pcm.rate); // the output keeps the periods of what plays
        return low ? AUDIO_PERIOD_LOW * AUDIO_FILL_LOW * 1000000l / 48000 : AUDIO_PERIOD * AUDIO_FILL * 1000000l / 48000;
}

static void audio_host_real(void *context, long *seconds, long *microseconds)
{
        timespec at = {0, 0};

        (void)context;
        clock_gettime(CLOCK_REALTIME, address_of at);
        *seconds = (long)at.tv_sec;
        *microseconds = (long)(at.tv_nsec / 1000);
}

// SIGTERM, SIGINT and SIGHUP, as a descriptor that is read.
static int audio_signals(void)
{
        unsigned long mask = 1ul << (15 - 1) | 1ul << (2 - 1) | 1ul << (1 - 1) | 1ul << (10 - 1);

        audio_call(syscall(rt_sigprocmask), 0, (positive)address_of mask, 0, 8, 0, 0);
        return (int)audio_call(syscall(signalfd4), (positive)-1, (positive)address_of mask, 8, 0x800 | 0x80000, 0, 0);
}

// A decimal number, else the fallback.
static positive audio_number(string_address text, positive fallback)
{
        positive value = 0;
        int digits = 0;

        for (; *text >= '0' && *text <= '9' && digits < 9; text++, digits++)
                value = value * 10 + (positive)(*text - '0');
        return digits ? value : fallback;
}

// The sound card's trouble on the board, under the Settings key the audio device row has (window.c's windows_issue_*): a card that would not open,
// and a rate the card did not take. Set and cleared where the open says which; a process without the table (or before the compositor made it)
// has none to write to.
#define AUDIO_BOARD_KEY "audio device"
#ifdef AUDIO_BOARD
#define AUDIO_ISSUE_OPEN WINDOWS_ISSUE_AUDIO_OPEN
#define AUDIO_ISSUE_RATE WINDOWS_ISSUE_AUDIO_RATE
#define AUDIO_WARNING WINDOWS_ISSUE_WARNING
#define AUDIO_ERROR WINDOWS_ISSUE_ERROR
#else
#define AUDIO_ISSUE_OPEN 0u
#define AUDIO_ISSUE_RATE 0u
#define AUDIO_WARNING 0u
#define AUDIO_ERROR 0u
#endif
#ifdef AUDIO_BOARD // the shell has window.c's table and the board's functions in the same program (shell.c defines it)
static void audio_board_set(unsigned int severity, unsigned int code, long a, long b, string_address detail)
{
        struct windows *table = windows_board_map();

        if (table)
                windows_issue_set(table, AUDIO_BOARD_KEY, severity, code, (unsigned int)a, (unsigned int)b, detail);
}

static void audio_board_clear(unsigned int code)
{
        struct windows *table = windows_board_map();

        if (table)
                windows_issue_clear(table, AUDIO_BOARD_KEY, code);
}
#else
static void audio_board_set(unsigned int severity, unsigned int code, long a, long b, string_address detail)
{
        (void)severity, (void)code, (void)a, (void)b, (void)detail;
}

static void audio_board_clear(unsigned int code)
{
        (void)code;
}
#endif

static void audio_say(string_address what, bipolar value)
{
        string_format(log, "audio: %s %b\n", what, value);
        log_flush();
}

static void audio_say_text(string_address what, const char *text)
{
        string_format(log, "audio: %s %s\n", what, text);
        log_flush();
}

/* ---- the card ---- */

// The characters a device's name may have: a letter lowercased, a digit, _ or -, anything else an underscore.
static char audio_name_char(char c)
{
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-' ? c : (c >= 'A' && c <= 'Z') ? (char)(c + 32) : '_';
}

// "<prefix><card id>.<tail>", the tail as given (a device's PCM number, or a UCM device's name).
static void audio_device_label(char *to, long room, const char *prefix, const struct audio_card *card, const char *tail)
{
        long at = 0;

        if (room < 5)
        {
                if (room > 0)
                        to[0] = 0;
                return;
        }
        for (; *prefix && at < room - 4; prefix++)
                to[at++] = *prefix;
        for (long i = 0; card->id[i] && at < room - 4; i++)
                to[at++] = audio_name_char(card->id[i]);
        to[at++] = '.';
        for (; *tail && at < room - 1; tail++)
                to[at++] = audio_name_char(*tail);
        to[at] = 0;
}

// "<prefix><card id>.NN" for a PCM device number NN.
static void audio_device_name(char *to, long room, const char *prefix, const struct audio_card *card, long device)
{
        char digits[3] = {(char)('0' + device / 10 % 10), (char)('0' + device % 10), 0};

        audio_device_label(to, room, prefix, card, digits);
}


static int audio_text_equal(const char *a, const char *b)
{
        return string_compare((string_address)a, (string_address)b) == 0;
}

// "Card - device" as the person is shown it (just the card's name when the device has none).
static void audio_describe(char *to, long room, const char *card, const char *device)
{
        long at = 0;

        for (; *card && at < room - 4; card++)
                to[at++] = *card;
        if (*device && at < room - 6)
        {
                to[at++] = ' ';
                to[at++] = '-';
                to[at++] = ' ';
                for (; *device && at < room - 1; device++)
                        to[at++] = *device;
        }
        to[at] = 0;
}

static int audio_is_hdmi(const char *label)
{
        return string_search_folded((string_address)label, (string_address) "hdmi") != null;
}

// The reason an output of this rank is the one that plays (AUDIO_STATE_WHY_*): the rank is alsa.c's audio_output_rank.
static unsigned int audio_rank_why(long rank)
{
        return rank >= 6 ? AUDIO_STATE_WHY_ANALOG : rank == 5 ? AUDIO_STATE_WHY_DISPLAY : rank == 4 ? AUDIO_STATE_WHY_HDMI : AUDIO_STATE_WHY_NOTHING;
}

// The best output so far: its card (an index in the scan), its PCM device, its UCM route (-1 for a PCM device), its rank and reason,
// and the name and description it is listed by.
struct audio_pick
{
        long card, pcm, route, rank;
        unsigned int why;
        char listed[PULSE_NAME], description[PULSE_DESCRIPTION];
};

// One output as it is offered: its listed name, the names its description is made of, the card and PCM device, its UCM route (or -1),
// the rank the card gives it, and its flags.
struct audio_candidate
{
        const char *listed, *card_name, *label;
        long number, pcm, route, automatic;
        unsigned int flags;
};

/*
        Lists an output (its name, its description and its flags) and offers it to the pick: the one the person chose by name wins,
        then the one -d names, else the rank the card gives it; of equal ranks the first is kept.
*/
static void audio_pick_offer(struct audio_pick *best, long index, const struct audio_candidate *c)
{
        int at = audio_service.device_count;
        long rank = c->automatic;
        unsigned int why = audio_rank_why(c->automatic);

        audio_rows_fit((void **)&audio_service.devices, &audio_service.device_room, at + 2, (long)sizeof(audio_service.devices[0]));
        memory_zero(&audio_service.devices[at], sizeof(audio_service.devices[at]));
        pulse_copy(audio_service.devices[at].name, sizeof(audio_service.devices[at].name), c->listed);
        audio_describe(audio_service.devices[at].description, sizeof(audio_service.devices[at].description), c->card_name, c->label);
        audio_service.devices[at].flags = c->flags;
        audio_service.device_count++;
        if (audio_service.card >= 0 && c->number == audio_service.card && (audio_service.device < 0 || c->pcm == audio_service.device))
                rank = 90, why = AUDIO_STATE_WHY_NAMED;
        if (audio_service.wanted_device[0] && audio_text_equal(audio_service.wanted_device, c->listed))
                rank = 100, why = AUDIO_STATE_WHY_CHOSEN;
        if (rank > best->rank || (rank == best->rank && rank >= 90 && best->card < 0))
        {
                best->rank = rank;
                best->card = index;
                best->pcm = c->pcm;
                best->route = c->route;
                best->why = why;
                pulse_copy(best->listed, sizeof(best->listed), c->listed);
                audio_describe(best->description, sizeof(best->description), c->card_name, c->label);
        }
}

// The flags of a routed output: an earpiece (heard in a call only), or one whose jack says nothing is plugged in.
static unsigned int audio_ucm_flags(long card, long k, long rank)
{
        if (audio_ucm_earpiece(card, k))
                return AUDIO_STATE_DEVICE_EARPIECE;
        return rank > 0 && rank <= 3 ? AUDIO_STATE_DEVICE_UNPLUGGED : 0;
}

// Loads a card's UCM routing (a phone or a tablet's card) and logs once what its file had that was not read. Answers its devices.
static long audio_routing_load(const struct audio_card *card)
{
        long devices = audio_ucm_load(card), first = 0, count = audio_ucm_new_notes(card->number, &first);

        for (long k = first; k < first + count; k++)
                audio_say_text("routing:", audio_ucm_note_text(card->number, k));
        return devices;
}

// A card's PCM playback devices, as they are: each is an output, ranked by what the card says is plugged in.
static void audio_pcm_outputs(struct audio_pick *best, const struct audio_card *card, long index)
{
        struct audio_jacks jacks;
        int looked = 0;

        for (long d = 0; d < card->devices; d++)
        {
                char listed[PULSE_NAME];
                struct audio_candidate c;

                if (!card->device[d].playback)
                        continue;
                if (!looked)
                {
                        audio_jacks_read(card->number, &jacks);
                        looked = 1;
                }
                audio_device_name(listed, sizeof(listed), "alsa_output.", card, card->device[d].device);
                memory_zero(&c, sizeof(c));
                c.listed = listed;
                c.card_name = card->name;
                c.label = card->device[d].name;
                c.number = card->number;
                c.pcm = card->device[d].device;
                c.route = -1;
                c.automatic = audio_output_rank(&jacks, audio_is_hdmi(card->device[d].name), card->device[d].device);
                c.flags = c.automatic <= 3 ? AUDIO_STATE_DEVICE_UNPLUGGED : 0;
                audio_pick_offer(best, index, &c);
        }
}

// A card's UCM outputs: each is listed by its name in the routing, on its PCM, and is routed when it is picked.
static void audio_ucm_outputs(struct audio_pick *best, const struct audio_card *card, long index)
{
        for (long k = 0; audio_ucm_device_of(card->number, k); k++)
        {
                const struct audio_ucm_device *u = audio_ucm_device_of(card->number, k);
                const char *label = audio_ucm_text(card->number, u->name);
                char listed[PULSE_NAME];
                struct audio_candidate c;

                if (!u->output || !audio_ucm_listed(card->number, k))
                        continue;
                audio_device_label(listed, sizeof(listed), "alsa_output.", card, label);
                memory_zero(&c, sizeof(c));
                c.listed = listed;
                c.card_name = card->name;
                c.label = label;
                c.number = card->number;
                c.pcm = u->pcm;
                c.route = k;
                c.automatic = audio_ucm_rank(card->number, k);
                c.flags = audio_ucm_flags(card->number, k, c.automatic);
                audio_pick_offer(best, index, &c);
        }
}

// The outputs of one card: its UCM outputs when its routing has some (a phone), else its PCM playback devices.
static void audio_card_outputs(struct audio_pick *best, const struct audio_card *card, long index)
{
        if (audio_routing_load(card) > 0 && audio_ucm_count(card->number, 1) > 0)
                audio_ucm_outputs(best, card, index);
        else
                audio_pcm_outputs(best, card, index);
}

/*
        Looks at the cards: the list of playback devices is made (what the page shows, and what a choice may name), and
        one is picked: the one the person chose by name, else the one -d names, else the best placed to be heard by what the
        cards say is plugged in (alsa.c, audio_output_rank: an analog or USB output that can be heard, then an HDMI or
        DisplayPort output with a display in it, then one that cannot say, then analog with nothing in any jack, then a pin
        with no display), the first of them. A phone's card lists its UCM outputs instead (ucm.c), and the earpiece among them is
        never picked by itself. The devices with nothing plugged in are marked, and the reason for the pick is kept for the page.
        0 when there is none.
*/
static int audio_card_pick(long *card_out, long *device_out, char *name, long name_room, char *description, long description_room)
{
        static struct audio_card cards[AUDIO_ALSA_CARDS];
        long found = audio_cards_scan(cards, AUDIO_ALSA_CARDS);
        struct audio_pick best;

        memory_zero(&best, sizeof(best));
        best.card = -1;
        best.route = -1;
        audio_service.device_count = 0;
        audio_service.pick_route = -1;
        for (long i = 0; i < found; i++)
                audio_card_outputs(&best, cards + i, i);
        // The loopback microphone is listed with the outputs (it is wired into as an output is), never picked to play on.
        audio_rows_fit((void **)&audio_service.devices, &audio_service.device_room, audio_service.device_count + 1, (long)sizeof(audio_service.devices[0]));
        {
                struct audio_state_device *loop = &audio_service.devices[audio_service.device_count++];

                memory_zero(loop, sizeof(*loop));
                pulse_copy(loop->name, sizeof(loop->name), AUDIO_LOOPBACK_NAME);
                pulse_copy(loop->description, sizeof(loop->description), AUDIO_LOOPBACK_DESCRIPTION);
                loop->flags = AUDIO_STATE_DEVICE_VIRTUAL;
        }
        if (best.card < 0)
                return 0;
        audio_service.pick_why = best.why;
        audio_service.pick_route = best.route;
        // A choice of the person's that is not there (the card is unplugged) is not a reason for no sound: the first is used.
        *card_out = cards[best.card].number;
        *device_out = best.pcm;
        pulse_copy(name, name_room, best.listed);
        pulse_copy(description, description_room, best.description);
        return 1;
}

// A UCM device is routed (its verb and switches are written) before its PCM is opened. A route that does not take is logged, and the
// PCM is opened all the same. A PCM device (route -1) is left as it is.
static void audio_ucm_apply(long card, long route)
{
        long failed;

        if (route < 0)
                return;
        failed = audio_ucm_route(card, route);
        if (failed < 0)
        {
                string_format(log, "audio: the routing of %s is not written (error %p)\n", audio_ucm_name(card, route), (positive)(-failed));
                log_flush();
        }
        else if (failed > 0)
        {
                string_format(log, "audio: %p switches of the routing of %s did not take, the first is %s\n", (positive)failed, audio_ucm_name(card, route), audio_ucm_failed_name(card));
                log_flush();
        }
}

// A meter's 16-bit value of a peak (0 to 1 of full scale), clipped at the top.
static unsigned int audio_peak_16(float peak)
{
        float scaled = peak * 32767.0f;

        return (unsigned int)(scaled > 32767.0f ? 32767.0f : scaled);
}

// The nanoseconds of a period of frames at rate, which is 48000 when the rate is nothing yet.
static positive audio_period_ns(long period, long rate)
{
        return (positive)period * 1000000000ull / (positive)(rate ? rate : 48000);
}

static void audio_timer_set(long rate)
{
        long period_ns = (long)audio_period_ns(audio_service.period, rate);
        long spec[4] = {0, period_ns, 0, period_ns}; // interval, then first expiry

        if (audio_service.timer < 0)
                audio_service.timer = (int)audio_call(syscall(timerfd_create), 1, 0x800 | 0x80000, 0, 0, 0, 0); // CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC
        if (audio_service.timer >= 0)
                audio_call(syscall(timerfd_settime), (positive)audio_service.timer, 0, (positive)spec, 0, 0, 0);
}

static void audio_timer_stop(void)
{
        long spec[4] = {0, 0, 0, 0};

        if (audio_service.timer >= 0)
                audio_call(syscall(timerfd_settime), (positive)audio_service.timer, 0, (positive)spec, 0, 0, 0);
}

// The card, or the clock when there is none: opened, and the sink made or moved to its rate. low takes the low-latency periods (a
// shorter period, kept fewer periods ahead). Answers 1 when a card is open.
static int audio_output_open(long asked_rate, int low)
{
        char name[PULSE_NAME], description[PULSE_DESCRIPTION];
        long card = -1, device = -1;
        long period = low ? AUDIO_PERIOD_LOW : AUDIO_PERIOD, fill = low ? AUDIO_FILL_LOW : AUDIO_FILL;

        audio_service.block_left = 0;
        audio_service.output_gen++; // the mirrors of the last open are let go, and opened again for this one (audio_mirrors_pass)
        audio_service.graph_dirty = 1; // the output that plays, and the rate the graph runs at, may be others

        if (!audio_service.no_card && audio_card_pick(&card, &device, name, sizeof(name), description, sizeof(description)))
        {
                struct audio_pcm pcm;
                long result;

                audio_ucm_apply(card, audio_service.pick_route);
                result = audio_pcm_open_fill(&pcm, card, device, AUDIO_ALSA_PLAYBACK, asked_rate, period, -1, fill);

                if (result == 0)
                {
                        audio_service.pcm = pcm;
                        audio_set_card_bits(pcm.format == AUDIO_FORMAT_S16LE ? 16 : 32);
                        audio_service.why = audio_service.pick_why;
                        audio_service.rate = pcm.rate;
                        audio_board_clear(AUDIO_ISSUE_OPEN);
                        if (pcm.rate != asked_rate)
                                audio_board_set(AUDIO_WARNING, AUDIO_ISSUE_RATE, asked_rate, pcm.rate, "");
                        else
                                audio_board_clear(AUDIO_ISSUE_RATE);
                        audio_service.low = low;
                        audio_service.period = period;
                        pulse_copy(audio_service.active_name, sizeof(audio_service.active_name), name);
                        pulse_copy(audio_service.active_description, sizeof(audio_service.active_description), description);
                        if (audio_service.sink < 0)
                                audio_service.sink = pulse_sink_add(&audio_service.pulse, name, description, pcm.rate);
                        else
                                pulse_sink_reconfigure(&audio_service.pulse, audio_service.sink, name, description, pcm.rate);
                        audio_timer_stop();
                        audio_say_text("playing on", description);
                        string_format(log, "audio: the card runs at %p Hz in %p bytes a frame, a period of %p frames, a buffer of %p, filled to %p\n", (positive)pcm.rate, (positive)pcm.frame_bytes,
                                      (positive)pcm.period, (positive)pcm.buffer, (positive)pcm.target);
                        // The card's own mixer starts muted: its outputs are put where a sound is heard. A card routed by its UCM file has
                        // its mixer set by the route (audio_ucm_apply above), so the step leaves every control of it as the route left it.
                        audio_service.hw_done = 0;
                        audio_service.active_card = card;
                        if (!audio_service.leave_mixer)
                        {
                                long mixed = audio_mixer_prepare(card, 1 | (audio_card_routed(card) ? AUDIO_MIXER_ROUTED : 0), &audio_service.hw);

                                if (mixed == 0 && audio_service.hw.routed)
                                {
                                        audio_service.hw_done = 1;
                                        string_format(log, (string_address)"audio: the card's mixer is its routing's (%p controls): the routing set what plays, and the sound server writes none of them\n", (positive)audio_service.hw.controls);
                                }
                                else if (mixed == 0)
                                {
                                        audio_service.hw_done = 1;
                                        string_format(log, "audio: the card's mixer has %p controls, %p of its outputs; %p were not as a sound needs them and are set, %p would not be%s%s\n", (positive)audio_service.hw.controls,
                                                      (positive)audio_service.hw.output, (positive)audio_service.hw.changed, (positive)audio_service.hw.failed + (positive)audio_service.hw.left_off,
                                                      audio_service.hw.left_off ? ", the first still off is " : "", audio_service.hw.left_off ? audio_service.hw.first_off : "");
                                        if (audio_service.hw.routes_off)
                                                string_format(log, (string_address)"audio: %p of the card's %p playback routing switches are off, the first is %s: a routing that sets it is what makes the card play\n", (positive)audio_service.hw.routes_off,
                                                              (positive)audio_service.hw.routes, audio_service.hw.first_route_off);
                                }
                                else
                                        string_format(log, "audio: the card's mixer could not be opened, error %b\n", (bipolar)mixed);
                        }
                        log_flush();
                        return 1;
                }
                audio_say("the card could not be opened, error", result);
                audio_board_set(AUDIO_ERROR, AUDIO_ISSUE_OPEN, result, 0, "");
        }
        audio_service.pcm.fd = -1;
        audio_service.hw_done = 0;
        audio_service.why = 0;
        audio_service.rate = asked_rate;
        audio_service.low = low;
        audio_service.period = period;
        pulse_copy(audio_service.active_name, sizeof(audio_service.active_name), "auto_null");
        pulse_copy(audio_service.active_description, sizeof(audio_service.active_description), "Dummy Output");
        if (audio_service.sink < 0)
                audio_service.sink = pulse_sink_add(&audio_service.pulse, "auto_null", "Dummy Output", asked_rate);
        else
                pulse_sink_reconfigure(&audio_service.pulse, audio_service.sink, "auto_null", "Dummy Output", asked_rate);
        audio_timer_set(audio_service.rate);
        return 0;
}

// The rate the output should run at for a stream that begins to play while nothing on it does: the stream's own when the card takes
// it (the stream then plays with no resampler, bit for bit), else the default. takes is audio_rate_offered for an open card; a closed
// one is asked for the stream's rate and the open falls back when the card refuses it.
static long audio_rate_target(int takes, long stream, long fallback)
{
        return takes && stream > 0 ? stream : fallback;
}

// Whether a game is fullscreen: the compositor writes the pids of the fullscreen games it gave the game slice to
// /run/moonwater/game-slice, and empties it when there are none (a check points this at a file of its own).
static const char *audio_game_slice = "/run/moonwater/game-slice";

static int audio_game_now(void)
{
        char byte;
        long fd = audio_call(syscall(openat), (positive)AT_FDCWD, (positive)audio_game_slice, O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW, 0, 0, 0);
        int game = 0;

        if (fd >= 0)
        {
                game = audio_call(syscall(read), (positive)fd, (positive)&byte, 1, 0, 0, 0) > 0;
                audio_call(syscall(close), (positive)fd, 0, 0, 0, 0, 0);
        }
        return game;
}

// The first playback stream that plays now: its rate (0 when none plays), and in *low whether the latency it asked for (its tlength
// before the card's share is taken off) is no more than AUDIO_LOW_MS, which asks the output for the low-latency periods.
static long audio_playing_stream(int *low)
{
        struct pulse *p = &audio_service.pulse;

        if (low)
                *low = 0;
        for (long i = 0; i < audio_service.pulse.stream_slots && i < audio_service.slots; i++)
        {
                struct pulse_stream *s = &p->stream[i];
                long frames;

                if (!s->used || s->dying || s->corked)
                        continue;
                frames = s->voice.frame ? (long)(s->asked / s->voice.frame) : 0;
                if (low)
                        *low = frames > 0 && (long long)frames * 1000 <= (long long)s->rate * AUDIO_LOW_MS;
                return s->rate;
        }
        return 0;
}

// A stream began to play while nothing else on the output did, so no sound is in the card: the output takes its rate and its periods
// (the card is closed and opened again, only when either is not what it runs at already). A suspended output takes them at its resume.
static void audio_rate_choose(long stream, int low)
{
        int open = audio_service.pcm.fd >= 0;
        int takes = open ? audio_rate_offered(audio_service.pcm.rates, stream) : 1;
        long target = audio_service.no_card ? stream : audio_rate_target(takes, stream, audio_service.default_rate);

        audio_service.asked = target;
        audio_service.asked_low = low;
        if (audio_service.suspended)
        {
                string_format(log, "audio: a stream at %p Hz begins on an idle output: the output runs at %p Hz on its resume\n", (positive)stream, (positive)target);
                log_flush();
                return;
        }
        if (open && target == audio_service.rate && low == audio_service.low)
                return;
        if (open)
        {
                audio_pcm_close(&audio_service.pcm);
                audio_set_card_bits(0);
                audio_service.pcm.fd = -1;
        }
        audio_output_open(target, low);
        string_format(log, "audio: a stream at %p Hz begins on an idle output: the output runs at %p Hz\n", (positive)stream, (positive)audio_service.rate);
        log_flush();
}

/*
        A fullscreen game plays with the low-latency periods (64 frames, four ahead: 5.3 ms of card against 8) for as long as it is
        one, and the output goes back to the periods its stream asked for when none is: looked at every AUDIO_GAME_LOOK_NS while a
        stream plays, followed once it has held AUDIO_GAME_HOLD_NS, so an Alt-Tab and back reopens no card. The underruns of a game's
        low periods are counted; AUDIO_GAME_XRUNS of them within AUDIO_GAME_XRUN_NS send it back to the normal periods, said in the log,
        until no game is fullscreen.
*/
static void audio_game_pass(positive now)
{
        int game, stream_low = 0, want;

        if (now - audio_service.game_at < AUDIO_GAME_LOOK_NS)
                return;
        audio_service.game_at = now;
        game = audio_game_now();
        if (!game)
                audio_service.game_backed = 0;
        if (game != audio_service.game_seen)
                audio_service.game_seen = game, audio_service.game_since = now;
        if (!audio_service.played_rate || audio_service.suspended || now - audio_service.game_since < AUDIO_GAME_HOLD_NS)
                return;
        if (audio_service.game_forced && audio_service.low && !audio_service.game_backed)
        {
                if (!audio_service.game_xrun_at || now - audio_service.game_xrun_at >= AUDIO_GAME_XRUN_NS)
                        audio_service.game_xrun_at = now, audio_service.game_xruns = audio_service.pcm.xruns;
                else if (audio_service.pcm.xruns - audio_service.game_xruns >= AUDIO_GAME_XRUNS)
                {
                        audio_service.game_backed = 1;
                        string_format(log, "audio: %p underruns in a game's low-latency periods: the output goes back to its normal periods while a game is fullscreen\n",
                                      (positive)(audio_service.pcm.xruns - audio_service.game_xruns));
                        log_flush();
                }
        }
        audio_playing_stream(&stream_low);
        want = stream_low || (game && !audio_service.game_backed);
        if (want == audio_service.low)
                return;
        if (audio_service.pcm.fd >= 0)
        {
                audio_pcm_close(&audio_service.pcm);
                audio_set_card_bits(0);
                audio_service.pcm.fd = -1;
        }
        audio_service.asked = audio_service.rate, audio_service.asked_low = want;
        audio_service.game_forced = want && !stream_low;
        audio_service.game_xrun_at = 0;
        audio_output_open(audio_service.rate, want);
        if (want)
                string_format(log, "audio: a game is fullscreen: the output takes the low-latency periods\n");
        else
                string_format(log, "audio: no game is fullscreen: the output goes back to the periods its stream asked for\n");
        log_flush();
}

/* ---- what is kept: the settings files, the memory of programs' volumes, the page ---- */

static long audio_text_length(const char *s);

static void audio_path(char *to, long room, const char *name)
{
        long at = 0;

        for (const char *d = audio_service.settings; *d && at < room - 2; d++)
                to[at++] = *d;
        to[at++] = '/';
        for (; *name && at < room - 1; name++)
                to[at++] = *name;
        to[at] = 0;
}

// A small file's text (up to room - 1 bytes), or an empty string.
static long audio_file_read(const char *name, char *text, long room)
{
        char path[160];
        long fd, got;

        if (room <= 0)
                return 0;
        text[0] = 0;
        audio_path(path, sizeof(path), name);
        // O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK: a link is not followed and a FIFO is not waited for (the server would wait for ever in a read of it).
        fd = audio_call(syscall(openat), (positive)AT_FDCWD, (positive)path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0, 0, 0);
        if (fd < 0)
                return 0;
        got = audio_call(syscall(read), (positive)fd, (positive)text, (positive)(room - 1), 0, 0, 0);
        audio_call(syscall(close), (positive)fd, 0, 0, 0, 0, 0);
        if (got < 0)
                got = 0;
        text[got] = 0;
        return got;
}

// Background SCHED_OTHER settings saver so fsync() never stalls the SCHED_FIFO audio mixing loop.
#define AUDIO_SAVE_SLOTS 6
#define AUDIO_SAVE_BUF (AUDIO_APPS * (PULSE_VALUE + 24))
static struct
{
        thread address_to handle;
        int running;
        int done;
        int count;
        int queuing;
        char name[AUDIO_SAVE_SLOTS][24];
        long offset[AUDIO_SAVE_SLOTS];
        long length[AUDIO_SAVE_SLOTS];
        char data[AUDIO_SAVE_BUF + 512];
        long used;
} audio_save;

static void audio_file_write_sync(const char *name, const char *text, long length)
{
        char path[160], temporary[168];
        long fd, put;

        audio_path(path, sizeof(path), name);
        pulse_copy(temporary, sizeof(temporary), path);
        pulse_copy(temporary + (long)string_length((string_address)temporary), (long)sizeof(temporary) - (long)string_length((string_address)temporary), ".new");

        fd = audio_call(syscall(openat), (positive)AT_FDCWD, (positive)temporary, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0644, 0, 0);
        if (fd < 0)
                return;
        put = audio_call(syscall(write), (positive)fd, (positive)text, (positive)length, 0, 0, 0);
        // The data is on the disk before the name moves to it, and the name is on the disk before the save is over: a crash keeps the old
        // volume or the new one, never an empty file (the person's volume is what these are for).
        if (put == length)
                audio_call(syscall(fsync), (positive)fd, 0, 0, 0, 0, 0);
        audio_call(syscall(close), (positive)fd, 0, 0, 0, 0, 0);
        // A short or failed write is not put over the file that is there: the new one is taken away and the old one stays.
        if (put != length)
        {
                audio_call(syscall(unlinkat), (positive)AT_FDCWD, (positive)temporary, 0, 0, 0, 0);
                return;
        }
        // A rename that fails leaves the old file in place, and the new one is taken away rather than left beside it.
        if (audio_call(syscall(renameat2), (positive)AT_FDCWD, (positive)temporary, (positive)AT_FDCWD, (positive)path, 0, 0) < 0)
        {
                audio_call(syscall(unlinkat), (positive)AT_FDCWD, (positive)temporary, 0, 0, 0, 0);
                return;
        }
        // The directory's entry for the new name: O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW, fsync, close.
        fd = audio_call(syscall(openat), (positive)AT_FDCWD, (positive)audio_service.settings, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW, 0, 0, 0);
        if (fd >= 0)
        {
                audio_call(syscall(fsync), (positive)fd, 0, 0, 0, 0, 0);
                audio_call(syscall(close), (positive)fd, 0, 0, 0, 0, 0);
        }
}

static fn audio_save_entry(address_any argument)
{
        int ordinary = 0;

        (void)argument;
        audio_call(syscall(sched_setscheduler), 0, 0, (positive)&ordinary, 0, 0, 0);
        for (int i = 0; i < audio_save.count; i++)
                audio_file_write_sync(audio_save.name[i], audio_save.data + audio_save.offset[i], audio_save.length[i]);
        __atomic_store_n(&audio_save.done, 1, __ATOMIC_RELEASE);
}

static void audio_save_reap(int wait)
{
        if (!audio_save.running)
                return;
        if (!wait && !__atomic_load_n(&audio_save.done, __ATOMIC_ACQUIRE))
                return;
        thread_join(audio_save.handle);
        audio_save.running = 0;
}

static void audio_file_write(const char *name, const char *text, long length)
{
        if (audio_save.queuing)
        {
                if (audio_save.count < AUDIO_SAVE_SLOTS && length >= 0 && audio_save.used + length <= (long)sizeof(audio_save.data))
                {
                        int slot = audio_save.count++;

                        pulse_copy(audio_save.name[slot], sizeof(audio_save.name[slot]), name);
                        audio_save.offset[slot] = audio_save.used;
                        audio_save.length[slot] = length;
                        if (length > 0)
                                memory_copy(audio_save.data + audio_save.used, text, (unsigned long)length);
                        audio_save.used += length;
                }
                return;
        }
        audio_file_write_sync(name, text, length);
}

// "65" and "100%" and " 40\n": a percent from 0 to 200, or -1.
static long audio_percent(const char *text)
{
        long value = 0, digits = 0;

        while (*text == ' ' || *text == '\t')
                text++;
        for (; *text >= '0' && *text <= '9' && digits < 4; text++, digits++)
                value = value * 10 + (*text - '0');
        return digits && value <= 200 ? value : -1;
}

static void audio_inputs_choose(void);
static void audio_input_fifo(long j);
static void audio_input_put(long j, const float *left, const float *right, long frames);
static void audio_graph_read(int first);
static void audio_mirrors_feed(long frames);
static void audio_inputs_levels(int bits);
static void audio_inputs_pass(int first);

// A settings file's stamp: its inode, size and times, as stat says them (the same offsets on x86_64 and arm64). Each save is a rename, a new
// inode, and a write in place changes a time or the size. Timestamps are coarse (a few milliseconds), so a file changed in the last two
// seconds is read whatever its stamp says: a change in the tick the last look was in is not missed.
struct audio_stamp
{
        unsigned long long inode, size;
        long long mtime_s, mtime_ns, ctime_s, ctime_ns;
        int there;
};

// 1 when the file is not the one the last look saw (or on the first look, or it changed a moment ago): it is read then, and not otherwise.
static int audio_file_moved(int slot, const char *name, int first)
{
        static struct audio_stamp stamps[8];
        unsigned char st[144]; // struct stat, 144 bytes on x86_64 and arm64
        struct audio_stamp now;
        timespec at = {0, 0};
        char path[160];

        memory_zero(&now, sizeof now);
        audio_path(path, sizeof(path), name);
        if (audio_call(syscall(newfstatat), (positive)AT_FDCWD, (positive)path, (positive)st, 0x100, 0, 0) == 0) // AT_SYMLINK_NOFOLLOW
        {
                now.there = 1;
                memory_copy(&now.inode, st + 8, 8);
                memory_copy(&now.size, st + 48, 8);
                memory_copy(&now.mtime_s, st + 88, 8);
                memory_copy(&now.mtime_ns, st + 96, 8);
                memory_copy(&now.ctime_s, st + 104, 8);
                memory_copy(&now.ctime_ns, st + 112, 8);
        }
        if (!first && now.there)
        {
                clock_gettime(CLOCK_REALTIME, address_of at);
                if (now.mtime_s + 2 > (long long)at.tv_sec && now.ctime_s + 2 > (long long)at.tv_sec)
                        return 1; // changed a moment ago: not trusted to be the same as the look before
        }
        if (!first && memory_compare(&now, &stamps[slot], sizeof now) == 0)
                return 0;
        stamps[slot] = now;
        return 1;
}

// The master volume and mute, and the choice of card, from the settings files: what is new in them is applied. The server's own writes are not read back as changes.
static void audio_settings_read(int first)
{
        char text[128];
        struct pulse_sink *sink = audio_service.sink >= 0 ? audio_service.pulse.sink + audio_service.sink : 0;
        long percent;

        // The choice of card is read before there is a sink; the volume and the mute need one.
        if (audio_file_moved(0, "audio.device", first) && audio_file_read("audio.device", text, sizeof(text)))
        {
                char wanted[PULSE_NAME];
                long n = 0;

                while (text[n] && text[n] != '\n' && n < PULSE_NAME - 1)
                {
                        wanted[n] = text[n];
                        n++;
                }
                wanted[n] = 0;
                if (audio_text_equal(wanted, "default"))
                        wanted[0] = 0;
                if (!audio_text_equal(wanted, audio_service.applied_device))
                {
                        pulse_copy(audio_service.applied_device, sizeof(audio_service.applied_device), wanted);
                        pulse_copy(audio_service.wanted_device, sizeof(audio_service.wanted_device), wanted);
                        if (!first && !audio_service.no_card)
                                audio_service.devices_at = 1; // looked at again at once
                }
        }
        // The person's wiring (the graph's file; the old list of mirrors is taken in once where there is none).
        if (audio_file_moved(7, AUDIO_GRAPH_FILE, first))
                audio_graph_read(first);
        // The person's switch for capture: on unless the file says off (and a file taken away is on).
        if (audio_file_moved(1, "audio.capture", first))
        {
                int on = 1;

                if (audio_file_read("audio.capture", text, sizeof(text)))
                        on = !(text[0] == 'o' && text[1] == 'f');
                if (first || on != audio_service.applied_capture)
                {
                        audio_service.applied_capture = on;
                        pulse_capture_allow(&audio_service.pulse, on);
                }
        }
        // The default source: the person's choice of it by name, and its level.
        if (audio_file_moved(2, "audio.source", first) && audio_file_read("audio.source", text, sizeof(text)))
        {
                char wanted[PULSE_NAME];
                long n = 0;

                while (text[n] && text[n] != '\n' && n < PULSE_NAME - 1)
                {
                        wanted[n] = text[n];
                        n++;
                }
                wanted[n] = 0;
                if (audio_text_equal(wanted, "default"))
                        wanted[0] = 0;
                if (!audio_text_equal(wanted, audio_service.applied_source))
                {
                        pulse_copy(audio_service.applied_source, sizeof(audio_service.applied_source), wanted);
                        pulse_copy(audio_service.wanted_source, sizeof(audio_service.wanted_source), wanted);
                        if (!first)
                                audio_inputs_choose();
                }
        }
        if (audio_file_moved(3, "audio.source.volume", first) && audio_file_read("audio.source.volume", text, sizeof(text)) && (percent = audio_percent(text)) >= 0)
        {
                unsigned long volume = (unsigned long)percent * AUDIO_VOLUME_NORM / 100;

                if (first || volume != audio_service.applied_in_volume)
                {
                        audio_service.applied_in_volume = volume;
                        audio_inputs_levels(1);
                        if (!first && audio_service.pulse.default_source >= 0)
                                pulse_event(&audio_service.pulse, PULSE_FACILITY_SOURCE, PULSE_EVENT_CHANGE, (unsigned long)audio_service.pulse.default_source);
                }
        }
        if (audio_file_moved(4, "audio.source.mute", first) && audio_file_read("audio.source.mute", text, sizeof(text)))
        {
                int mute = text[0] == 'o' && text[1] == 'n';

                if (first || mute != audio_service.applied_in_mute)
                {
                        audio_service.applied_in_mute = mute;
                        audio_inputs_levels(2);
                        if (!first && audio_service.pulse.default_source >= 0)
                                pulse_event(&audio_service.pulse, PULSE_FACILITY_SOURCE, PULSE_EVENT_CHANGE, (unsigned long)audio_service.pulse.default_source);
                }
        }
        if (!sink)
                return;
        if (audio_file_moved(5, "audio.volume", first) && audio_file_read("audio.volume", text, sizeof(text)) && (percent = audio_percent(text)) >= 0)
        {
                unsigned long volume = (unsigned long)percent * AUDIO_VOLUME_NORM / 100;

                if (first || volume != audio_service.applied_volume)
                {
                        sink->volume[0] = sink->volume[1] = volume;
                        audio_service.applied_volume = volume;
                        if (!first)
                                pulse_event(&audio_service.pulse, PULSE_FACILITY_SINK, PULSE_EVENT_CHANGE, (unsigned long)audio_service.sink);
                }
        }
        if (audio_file_moved(6, "audio.mute", first) && audio_file_read("audio.mute", text, sizeof(text)))
        {
                int mute = text[0] == 'o' && text[1] == 'n';

                if (first || mute != audio_service.applied_mute)
                {
                        sink->muted = mute;
                        audio_service.applied_mute = mute;
                        if (!first)
                                pulse_event(&audio_service.pulse, PULSE_FACILITY_SINK, PULSE_EVENT_CHANGE, (unsigned long)audio_service.sink);
                }
        }
}

// What a program changed (the master volume, the mute) is written to the settings, a second after the last change.
static void audio_settings_write(void)
{
        struct pulse_sink *sink = audio_service.pulse.sink + audio_service.sink;
        unsigned long percent = (sink->volume[0] * 100 + AUDIO_VOLUME_NORM / 2) / AUDIO_VOLUME_NORM; // rounded, as the mixer and the tray show it
        char text[16];
        long length;

        // The file keeps whole percents and the read takes them back as percent * NORM / 100: that is what the server last said, so the read is not a change.
        audio_service.applied_volume = percent * AUDIO_VOLUME_NORM / 100;
        audio_service.applied_mute = sink->muted;
        length = (long)positive_into_string((p8 *)text, (positive)percent);
        text[length++] = '\n';
        audio_file_write("audio.volume", text, length);
        audio_file_write("audio.mute", sink->muted ? "on\n" : "off\n", sink->muted ? 3 : 4);
}

// The default source's level, and which source it is, as a program left them (a program's change of either is kept; the service's own is not).
static void audio_inputs_save(int bits)
{
        struct pulse *p = &audio_service.pulse;
        char text[16];
        long length;

        if (p->default_source < 0)
                return;
        if (bits & 4)
        {
                unsigned long percent = (p->source[p->default_source].volume[0] * 100 + AUDIO_VOLUME_NORM / 2) / AUDIO_VOLUME_NORM; // rounded, as audio_settings_write

                audio_service.applied_in_volume = percent * AUDIO_VOLUME_NORM / 100; // what the file says, read back (as audio_settings_write)
                audio_service.applied_in_mute = p->source[p->default_source].muted;
                length = (long)positive_into_string((p8 *)text, (positive)percent);
                text[length++] = '\n';
                audio_file_write("audio.source.volume", text, length);
                audio_file_write("audio.source.mute", p->source[p->default_source].muted ? "on\n" : "off\n", p->source[p->default_source].muted ? 3 : 4);
        }
        if (bits & 8)
        {
                char line[PULSE_NAME + 18];
                long n;

                pulse_copy(audio_service.applied_source, sizeof(audio_service.applied_source), p->source[p->default_source].name);
                pulse_copy(audio_service.wanted_source, sizeof(audio_service.wanted_source), p->source[p->default_source].name);
                pulse_copy(line, (long)sizeof(line) - 1, p->source[p->default_source].name);
                n = (long)string_length((string_address)line);
                line[n] = '\n';
                line[n + 1] = 0;
                audio_file_write("audio.source", line, n + 1);
        }
}

/* The memory of programs' volumes: a line a program, "name TAB volume TAB mute". */
static void audio_apps_load(void)
{
        static char text[AUDIO_APPS * (PULSE_VALUE + 24)];
        long length = audio_file_read("audio.apps", text, sizeof(text)), at = 0;

        audio_service.app_count = 0;
        while (at < length && audio_service.app_count < AUDIO_APPS)
        {
                long start = at, tab1 = -1, tab2 = -1;

                while (at < length && text[at] != '\n')
                {
                        if (text[at] == '\t')
                        {
                                if (tab1 < 0)
                                        tab1 = at;
                                else if (tab2 < 0)
                                        tab2 = at;
                        }
                        at++;
                }
                // A name is "uid/name" (the engine's key, from pulse_app_key). A line from before the key carried no user: it belongs to
                // no user, no program can have it, so it is not loaded, and the next save drops it.
                long slash = start;

                while (slash < tab1 && text[slash] != '/')
                        slash++;
                if (tab1 > start && tab2 > tab1 && tab1 - start <= PULSE_VALUE && slash < tab1)
                {
                        long entry = audio_service.app_count++;

                        for (long i = start; i < tab1; i++)
                                audio_service.apps[entry].name[i - start] = text[i];
                        audio_service.apps[entry].name[tab1 - start] = 0;
                        audio_service.apps[entry].volume = (unsigned long)audio_number(text + tab1 + 1, AUDIO_VOLUME_NORM);
                        audio_service.apps[entry].mute = text[tab2 + 1] == '1';
                }
                at++;
        }
}

static void audio_apps_save(void)
{
        static char text[AUDIO_APPS * (PULSE_VALUE + 24)];
        long length = 0;

        for (int i = 0; i < audio_service.app_count; i++)
        {
                long n = (long)string_length((string_address)audio_service.apps[i].name);

                if (length + n + 24 > (long)sizeof(text))
                        break;
                memory_copy(text + length, audio_service.apps[i].name, (positive)n);
                length += n;
                text[length++] = '\t';
                length += (long)positive_into_string((p8 *)(text + length), (positive)audio_service.apps[i].volume);
                text[length++] = '\t';
                text[length++] = audio_service.apps[i].mute ? '1' : '0';
                text[length++] = '\n';
        }
        audio_file_write("audio.apps", text, length);
}

static int audio_host_recall(void *context, const char *name, unsigned long *volume, int *mute)
{
        (void)context;
        for (int i = 0; i < audio_service.app_count; i++)
                if (audio_text_equal(audio_service.apps[i].name, name))
                {
                        *volume = audio_service.apps[i].volume;
                        *mute = audio_service.apps[i].mute;
                        return 1;
                }
        return 0;
}

static void audio_host_remember(void *context, const char *name, unsigned long volume, int mute)
{
        int at = -1;

        (void)context;
        if ((long)string_length((string_address)name) > PULSE_VALUE)
                return;
        for (int i = 0; i < audio_service.app_count; i++)
                if (audio_text_equal(audio_service.apps[i].name, name))
                        at = i;
        if (at >= 0)
        {
                // Moved to the end: the table is a list in the order the volumes were last changed, and the oldest is the one let go when it is full.
                __typeof__(audio_service.apps[0]) kept = audio_service.apps[at];

                for (int i = at + 1; i < audio_service.app_count; i++)
                        audio_service.apps[i - 1] = audio_service.apps[i];
                audio_service.apps[audio_service.app_count - 1] = kept;
                at = audio_service.app_count - 1;
        }
        else
        {
                if (audio_service.app_count == AUDIO_APPS)
                {
                        for (int i = 1; i < AUDIO_APPS; i++)
                                audio_service.apps[i - 1] = audio_service.apps[i];
                        audio_service.app_count--;
                }
                at = audio_service.app_count++;
                pulse_copy(audio_service.apps[at].name, sizeof(audio_service.apps[at].name), name);
        }
        audio_service.apps[at].volume = volume;
        audio_service.apps[at].mute = mute;
        audio_service.dirty |= 2;
        if (!audio_service.dirty_since)
                audio_service.dirty_since = clock_monotonic_nanoseconds();
}

static void audio_host_changed(void *context, int what, long sink)
{
        (void)context;
        // A stream began or ended, or the default source moved (what a machine listening here hears): the graph is built again.
        if (what == PULSE_CHANGED_STREAMS || what == PULSE_CHANGED_DEFAULT_SOURCE)
                audio_service.graph_dirty = 1;
        if (what == PULSE_CHANGED_SINK_VOLUME)
                audio_service.dirty |= 1;
        // A program changed the default source's level, or which source is the default: kept. (What the service does to the sources itself is not.)
        else if (what == PULSE_CHANGED_SOURCE_VOLUME && sink == audio_service.pulse.default_source && !audio_service.input_internal)
                audio_service.dirty |= 4;
        else if (what == PULSE_CHANGED_DEFAULT_SOURCE && !audio_service.input_internal)
                audio_service.dirty |= 8;
        else
                return;
        if (!audio_service.dirty_since)
                audio_service.dirty_since = clock_monotonic_nanoseconds();
}

// The page: the sink's state, the devices and every stream, under the sequence number. The writer keeps two copies: build, the page as
// this pass sees it, and held, the page as the last write left it. A pass that changes nothing writes nothing (the sequence number stays);
// a pass that changes something copies the pieces of the page that differ from held, inside the sequence number, and no others. The rows
// past a list's count are free places: a place that was used and is not any more is cleared once, when the count goes down.
// The three texts of a row: kept from the last write while the connection and the properties are the same (a change of either is a new
// version, and a new connection or stream is a new index), else cleaned again. The texts are what pulse_props_text makes of them.
static void audio_page_text(struct audio_text_cache *k, const struct pulse_client *c, const struct pulse_props *own, unsigned long own_index,
                            struct audio_state_stream *out)
{
        if (!k->valid || k->owner != c->index || k->owner_version != c->props.version || k->of != own_index || k->of_version != own->version)
        {
                pulse_props_text(&c->props, "application.name", k->app, sizeof(k->app));
                pulse_props_text(own, "media.name", k->media, sizeof(k->media));
                pulse_props_text(&c->props, "application.icon_name", k->icon, sizeof(k->icon));
                k->valid = 1;
                k->owner = c->index;
                k->owner_version = c->props.version;
                k->of = own_index;
                k->of_version = own->version;
        }
        memory_copy(out->app, k->app, sizeof(out->app));
        memory_copy(out->media, k->media, sizeof(out->media));
        memory_copy(out->icon, k->icon, sizeof(out->icon));
}

#define AUDIO_PAGE_PIECE 64 // the page is compared and copied in pieces this long

/*
        The graph's rows for the page into the service's own tables (grown to fit): a node's kind, names and flags with what it does now (a
        program with a stream that plays, a card that is open, a microphone that is read), an edge's ends, level (the master volume's for
        Main to the output that plays) and flags, and whether it carried sound since the last write. The fixed part's counts are set.
        Answers whether a row or a count differs from what the page holds.
*/
static int audio_page_graph(struct audio_state *build)
{
        const struct audio_graph *g = &audio_service.graph;
        struct pulse *p = &audio_service.pulse;
        long nodes = g->nodes, edges = g->edges;
        int moved = nodes != (long)audio_service.page_nodes_held || edges != (long)audio_service.page_edges_held;
        unsigned long master = audio_service.sink >= 0 ? (p->sink[audio_service.sink].volume[0] * 100 + AUDIO_VOLUME_NORM / 2) / AUDIO_VOLUME_NORM : 100;

        {
                long node_room = audio_service.page_node_room, edge_room = audio_service.page_edge_room;

                audio_rows_fit((void **)&audio_service.page_nodes, &audio_service.page_node_room, nodes + 1, (long)sizeof(struct audio_state_node));
                audio_rows_fit((void **)&audio_service.held_nodes, &node_room, audio_service.page_node_room, (long)sizeof(struct audio_state_node));
                audio_rows_fit((void **)&audio_service.page_edges, &audio_service.page_edge_room, edges + 1, (long)sizeof(struct audio_state_edge));
                audio_rows_fit((void **)&audio_service.held_edges, &edge_room, audio_service.page_edge_room, (long)sizeof(struct audio_state_edge));
        }
        for (long k = 0; k < nodes; k++)
        {
                struct audio_state_node row;
                unsigned int flags = g->flags[k];

                memory_zero(&row, sizeof(row));
                pulse_copy(row.name, sizeof(row.name), g->name[k]);
                pulse_copy(row.description, sizeof(row.description), g->description[k]);
                pulse_copy(row.machine, sizeof(row.machine), g->machine[k]);
                pulse_copy(row.allow, sizeof(row.allow), g->allow[k]);
                if (g->kind[k] == AUDIO_NODE_OUTPUT)
                {
                        if (k == audio_service.node_clock && audio_service.pcm.fd >= 0)
                                flags |= AUDIO_NODE_PLAYING;
                        for (long m = 0; m < audio_service.mirror_room; m++)
                                if (audio_service.mirror[m].node == k)
                                        flags |= (audio_service.mirror[m].open && audio_service.mirror[m].table ? AUDIO_NODE_PLAYING : 0) | (audio_service.mirror[m].failed ? AUDIO_NODE_FAILED : 0);
                }
                else if (g->kind[k] == AUDIO_NODE_LOOPBACK)
                        flags |= audio_service.loopback ? AUDIO_NODE_PLAYING : 0;
                else if (g->kind[k] == AUDIO_NODE_CAPTURE)
                        flags |= g->slot[k] >= 0 && g->slot[k] < audio_service.input_room && audio_service.input[g->slot[k]].pcm.fd >= 0 ? AUDIO_NODE_PLAYING : 0;
                row.kind = g->kind[k], row.flags = flags, row.latency_us = g->latency_us[k], row.lost = g->lost[k];
                audio_service.page_nodes[k] = row;
        }
        for (long i = 0; i < p->stream_slots && i < audio_service.stream_node_room; i++)
        {
                const struct pulse_stream *s = p->stream + i;
                long k = audio_service.stream_node[i];

                if (s->used && !s->dying && !s->underrun && !s->corked && k >= 0 && k < nodes)
                        audio_service.page_nodes[k].flags |= AUDIO_NODE_PLAYING;
        }
        for (long e = 0; e < edges; e++)
        {
                struct audio_state_edge row = {g->from[e], g->to[e], (g->eflags[e] & AUDIO_EDGE_PLAYING) ? (unsigned int)master : g->level[e], g->eflags[e]};

                row.flags |= g->peak[e] > 1e-5f ? AUDIO_EDGE_LIVE : 0;
                g->peak[e] = 0;
                audio_service.page_edges[e] = row;
        }
        for (long k = 0; k < nodes && !moved; k++)
                moved = memory_compare(&audio_service.page_nodes[k], &audio_service.held_nodes[k], sizeof(struct audio_state_node));
        for (long e = 0; e < edges && !moved; e++)
                moved = memory_compare(&audio_service.page_edges[e], &audio_service.held_edges[e], sizeof(struct audio_state_edge));
        build->graph_at = AUDIO_STATE_BYTES;
        build->graph_nodes = (unsigned int)nodes, build->graph_edges = (unsigned int)edges, build->graph_gen = g->gen, build->refused = (unsigned int)g->refused;
        build->total = (unsigned int)(AUDIO_STATE_BYTES + nodes * (long)sizeof(struct audio_state_node) + edges * (long)sizeof(struct audio_state_edge));
        return moved;
}

// The page's file and map made at least bytes long (rounded up to a page, doubling): 0 when it could not grow.
static int audio_page_fit(unsigned long bytes)
{
        long next = audio_service.page_bytes ? audio_service.page_bytes : AUDIO_STATE_BYTES, got;

        if ((long)bytes <= audio_service.page_bytes)
                return 1;
        if (audio_service.page_fd < 0)
                return 0;
        while (next < (long)bytes)
                next *= 2;
        if (audio_call(syscall(ftruncate), (positive)audio_service.page_fd, (positive)next, 0, 0, 0, 0) < 0)
                return 0;
        got = audio_call(syscall(mremap), (positive)audio_service.page, (positive)audio_service.page_bytes, (positive)next, 1, 0, 0); // MREMAP_MAYMOVE
        if (got < 0 && got > -4096)
                return 0;
        audio_service.page = (struct audio_state *)got, audio_service.page_bytes = next;
        return 1;
}

static void audio_page_write(void)
{
        struct audio_state *page = audio_service.page;
        struct pulse *p = &audio_service.pulse;
        struct pulse_sink *sink;
        static struct audio_state build, held;
        static int primed;
        long streams = 0, records = 0, devices = 0, inputs = 0, off;
        unsigned int seq;
        int graph_moved;

        if (!page || audio_service.sink < 0) // no sink (the sink could not be made): nothing to show, and no sink to index
                return;
        sink = p->sink + audio_service.sink;
        if (!primed)
        {
                for (int i = 0; i < AUDIO_STATE_STREAMS; i++)
                        build.stream[i].index = 0xffffffffu;
                for (int i = 0; i < AUDIO_STATE_RECORDS; i++)
                        build.record[i].index = 0xffffffffu;
                primed = 1;
        }
        build.magic = AUDIO_STATE_MAGIC;
        build.version = AUDIO_STATE_VERSION;
        build.bytes = sizeof(build);
        build.volume = (unsigned int)sink->volume[0];
        build.muted = (unsigned int)sink->muted;
        build.peak_left = audio_peak_16(sink->mix.peak[0]);
        build.peak_right = audio_peak_16(sink->mix.peak[1]);
        sink->mix.peak[0] = sink->mix.peak[1] = 0;
        build.clips = (unsigned int)sink->mix.clips;
        build.underruns = (unsigned int)audio_service.pcm.xruns;
        build.rate = (unsigned int)audio_service.rate;
        build.period = audio_service.pcm.fd >= 0 ? (unsigned int)audio_service.pcm.period : AUDIO_PERIOD;
        build.latency_us = (unsigned int)pulse_delay_us(sink->delay_frames, sink->rate);
        pulse_copy(build.device, sizeof(build.device), audio_service.active_description);
        pulse_copy(build.name, sizeof(build.name), audio_service.active_name);
        // The old list of outputs (the mixer's): an output Main is wired to that is not the one that plays is mirrored to, at that wire's level.
        devices = audio_service.device_count < AUDIO_STATE_DEVICES ? audio_service.device_count : AUDIO_STATE_DEVICES;
        for (long i = 0; i < devices; i++)
        {
                const struct audio_graph *g = &audio_service.graph;
                long node = -1, main = audio_service.node_main;

                build.device_list[i] = audio_service.devices[i];
                if (audio_text_equal(build.device_list[i].name, audio_service.active_name))
                        build.device_list[i].flags |= AUDIO_STATE_DEVICE_ACTIVE;
                build.device_list[i].level = 0;
                for (long k = 0; k < g->nodes && node < 0; k++)
                        if ((g->kind[k] == AUDIO_NODE_OUTPUT || g->kind[k] == AUDIO_NODE_LOOPBACK) && g->slot[k] == i)
                                node = k;
                for (long e = main >= 0 && main < g->nodes ? g->first[main] : 0; node >= 0 && main >= 0 && main < g->nodes && e < g->first[main + 1]; e++)
                        if (g->to[e] == (unsigned int)node && node != audio_service.node_clock)
                                build.device_list[i].flags |= AUDIO_STATE_DEVICE_MIRROR, build.device_list[i].level = g->level[e];
                if (build.device_list[i].flags & AUDIO_STATE_DEVICE_VIRTUAL)
                        build.device_list[i].flags |= audio_service.loopback ? AUDIO_STATE_DEVICE_MIRRORING : 0;
                for (long k = 0; k < audio_service.mirror_room; k++)
                        if (audio_service.mirror[k].wanted && audio_text_equal(build.device_list[i].name, audio_service.mirror[k].name) && audio_service.mirror[k].open &&
                            audio_service.mirror[k].table && audio_service.mirror[k].gen == audio_service.output_gen)
                                build.device_list[i].flags |= AUDIO_STATE_DEVICE_MIRRORING;
        }
        for (long i = devices; i < (long)build.devices; i++)
                memory_zero(build.device_list + i, sizeof(build.device_list[0]));
        build.devices = (unsigned int)devices;
        for (long i = 0; i < audio_service.pulse.stream_slots && i < audio_service.slots; i++)
        {
                struct pulse_stream *s = p->stream + i;
                struct pulse_client *c;
                struct audio_state_stream *out;
                unsigned long sum = 0;

                if (!s->used || s->dying || s->client < 0 || !(c = p->client[s->client]) || streams >= AUDIO_STATE_STREAMS)
                        continue;
                out = build.stream + streams++;
                out->index = (unsigned int)s->index;
                out->client = (unsigned int)c->index;
                for (long k = 0; k < s->map_channels; k++)
                        sum += s->volume[k];
                out->volume = (unsigned int)(s->map_channels ? sum / (unsigned long)s->map_channels : 0);
                out->flags = (s->muted ? AUDIO_STATE_MUTED : 0) | (s->corked ? AUDIO_STATE_CORKED : 0) | (!s->underrun && !s->corked ? AUDIO_STATE_PLAYING : 0);
                out->peak_left = audio_peak_16(s->voice.peak[0]);
                out->peak_right = audio_peak_16(s->voice.peak[1]);
                s->voice.peak[0] = s->voice.peak[1] = 0;
                out->pid = (int)c->pid;
                out->uid = (unsigned int)c->uid;
                audio_page_text(audio_service.text + i, c, &s->props, s->index, out);
        }
        for (long i = streams; i < (long)build.streams; i++)
        {
                memory_zero(build.stream + i, sizeof(build.stream[0]));
                build.stream[i].index = 0xffffffffu;
        }
        build.streams = (unsigned int)streams;
        // The output: a card or a clock, and what the card's mixer was found to be.
        build.output_state = audio_service.suspended ? (AUDIO_STATE_OUT_SUSPENDED | (audio_service.no_card ? AUDIO_STATE_OUT_CLOCK : AUDIO_STATE_OUT_CARD))
                                                     : (audio_service.pcm.fd >= 0 ? AUDIO_STATE_OUT_CARD : AUDIO_STATE_OUT_CLOCK);
        build.output_why = audio_service.why;
        if (audio_service.hw_done)
        {
                build.hw_controls = (unsigned int)audio_service.hw.output;
                build.hw_changed = (unsigned int)audio_service.hw.changed;
                build.hw_off = (unsigned int)audio_service.hw.left_off;
                pulse_copy(build.hw_note, sizeof(build.hw_note), audio_service.hw.first_off);
                build.output_state |= (audio_service.hw.changed ? AUDIO_STATE_OUT_HW_SET : 0) | (audio_service.hw.left_off ? AUDIO_STATE_OUT_HW_OFF : 0) | (audio_service.hw.output ? 0 : AUDIO_STATE_OUT_NO_MIXER);
        }
        // The input half: the default source's level and peak, the capture devices, and the programs that record.
        {
                struct pulse_source *in = p->default_source >= 0 ? p->source + p->default_source : 0;

                build.capture = !p->capture_off;
                if (in)
                {
                        build.input_volume = (unsigned int)in->volume[0];
                        build.input_muted = (unsigned int)in->muted;
                        build.input_peak_left = audio_peak_16(in->peak[0]);
                        build.input_peak_right = audio_peak_16(in->peak[1]);
                        in->peak[0] = in->peak[1] = 0;
                        pulse_copy(build.input, sizeof(build.input), in->description);
                        pulse_copy(build.input_name, sizeof(build.input_name), in->name);
                }
                for (long i = 0; i < p->source_slots && inputs < AUDIO_STATE_INPUTS; i++)
                        if (p->source[i].used)
                        {
                                pulse_copy(build.input_list[inputs].name, sizeof(build.input_list[0].name), p->source[i].name);
                                pulse_copy(build.input_list[inputs].description, sizeof(build.input_list[0].description), p->source[i].description);
                                build.input_list[inputs].flags = (i == p->default_source ? AUDIO_STATE_DEVICE_ACTIVE : 0) | (p->source[i].capture ? 0 : AUDIO_STATE_DEVICE_MONITOR);
                                inputs++;
                        }
                for (long i = inputs; i < (long)build.inputs; i++)
                        memory_zero(build.input_list + i, sizeof(build.input_list[0]));
                build.inputs = (unsigned int)inputs;
                for (long i = 0; i < audio_service.pulse.record_slots && i < audio_service.slots; i++)
                {
                        struct pulse_record *r = p->record + i;
                        struct pulse_client *c;
                        struct audio_state_stream *out;
                        unsigned long sum = 0;

                        if (!r->used || r->client < 0 || !(c = p->client[r->client]) || records >= AUDIO_STATE_RECORDS)
                                continue;
                        out = build.record + records++;
                        out->index = (unsigned int)r->index;
                        out->client = (unsigned int)c->index;
                        for (long k = 0; k < r->map_channels; k++)
                                sum += r->volume[k];
                        out->volume = (unsigned int)(r->map_channels ? sum / (unsigned long)r->map_channels : 0);
                        out->flags = (r->muted ? AUDIO_STATE_MUTED : 0) | (r->corked ? AUDIO_STATE_CORKED : AUDIO_STATE_PLAYING) | (!p->source[r->source].capture ? AUDIO_STATE_MONITOR : 0);
                        out->peak_left = audio_peak_16(r->peak[0]);
                        out->peak_right = audio_peak_16(r->peak[1]);
                        r->peak[0] = r->peak[1] = 0;
                        out->pid = (int)c->pid;
                        out->uid = (unsigned int)c->uid;
                        audio_page_text(audio_service.record_text + i, c, &r->props, r->index, out);
                }
                for (long i = records; i < (long)build.records; i++)
                {
                        memory_zero(build.record + i, sizeof(build.record[0]));
                        build.record[i].index = 0xffffffffu;
                }
                build.records = (unsigned int)records;
        }
        // The graph's rows, and whether any differs from what the page holds (a count that changed is a difference).
        graph_moved = audio_page_graph(&build);
        // Nothing differs from what the page holds: nothing is written, and the sequence number is the same as it was.
        if (!audio_service.page_whole && !graph_moved && memory_compare((char *)&build + 16, (char *)&held + 16, sizeof(build) - 16) == 0)
                return;
        // A graph that outgrew the file: the file and the map grown first (a reader's map of the old size stays good: it never shrinks).
        if (!audio_page_fit(build.total))
                build.graph_nodes = build.graph_edges = 0, build.total = AUDIO_STATE_BYTES;
        page = audio_service.page;
        //      Even before the write begins whatever the page holds: a server killed mid-write left it odd, and a page
        //      reused (audio_page_open) kept it odd for good, which every reader takes as a write that never ends.
        seq = __atomic_load_n(&page->seq, __ATOMIC_RELAXED) & ~1u;
        __atomic_store_n(&page->seq, seq + 1, __ATOMIC_RELAXED); // odd: being written
        // A release store orders what is before it, not what follows: the copy's stores could be moved above the odd mark (or land before it
        // on arm64), and a reader that copied a torn page would find the same even number at both ends. The fence keeps them after it.
        __atomic_thread_fence(__ATOMIC_RELEASE);
        for (off = 16; off < (long)sizeof(build); off += AUDIO_PAGE_PIECE)
        {
                long length = (long)sizeof(build) - off < AUDIO_PAGE_PIECE ? (long)sizeof(build) - off : AUDIO_PAGE_PIECE;

                if (audio_service.page_whole || memory_compare((char *)&build + off, (char *)&held + off, length))
                {
                        memory_copy((char *)page + off, (char *)&build + off, length);
                        memory_copy((char *)&held + off, (char *)&build + off, length);
                }
        }
        // The rows that differ from what the page holds (all of them when the page is new or a count moved).
        {
                struct audio_state_node *rows = (struct audio_state_node *)(void *)((char *)page + build.graph_at);
                struct audio_state_edge *wires = (struct audio_state_edge *)(void *)(rows + build.graph_nodes);
                int whole = audio_service.page_whole || build.graph_nodes != audio_service.page_nodes_held || build.graph_edges != audio_service.page_edges_held;

                for (unsigned int k = 0; k < build.graph_nodes; k++)
                        if (whole || memory_compare(&audio_service.page_nodes[k], &audio_service.held_nodes[k], sizeof(rows[0])))
                        {
                                memory_copy(&rows[k], &audio_service.page_nodes[k], sizeof(rows[0]));
                                memory_copy(&audio_service.held_nodes[k], &audio_service.page_nodes[k], sizeof(rows[0]));
                        }
                for (unsigned int e = 0; e < build.graph_edges; e++)
                        if (whole || memory_compare(&audio_service.page_edges[e], &audio_service.held_edges[e], sizeof(wires[0])))
                        {
                                memory_copy(&wires[e], &audio_service.page_edges[e], sizeof(wires[0]));
                                memory_copy(&audio_service.held_edges[e], &audio_service.page_edges[e], sizeof(wires[0]));
                        }
                audio_service.page_nodes_held = build.graph_nodes, audio_service.page_edges_held = build.graph_edges;
        }
        audio_service.page_whole = 0;
        page->magic = build.magic;
        page->version = build.version;
        page->bytes = build.bytes;
        __atomic_store_n(&page->seq, seq + 2, __ATOMIC_RELEASE);
}

static void audio_page_open(void)
{
        audio_service.page_whole = 1;
        // Replace any pre-existing state file so we never reuse a stale inode with looser permissions or an external open handle.
        audio_call(syscall(unlinkat), (positive)AT_FDCWD, (positive)audio_service.page_path, 0, 0, 0, 0);
        long fd = audio_call(syscall(openat), (positive)AT_FDCWD, (positive)audio_service.page_path, O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600, 0, 0), got;

        audio_service.page_fd = -1;
        if (fd < 0)
                return;
        audio_call(syscall(fchmod), (positive)fd, 0600, 0, 0, 0, 0);
        if (audio_call(syscall(ftruncate), (positive)fd, AUDIO_STATE_BYTES, 0, 0, 0, 0) < 0)
        {
                audio_call(syscall(close), (positive)fd, 0, 0, 0, 0, 0);
                return;
        }
        got = audio_call(syscall(mmap), 0, AUDIO_STATE_BYTES, 3, 1, (positive)fd, 0); // PROT_READ | PROT_WRITE, MAP_SHARED
        if (got < 0 && got > -4096)
        {
                audio_call(syscall(close), (positive)fd, 0, 0, 0, 0, 0);
                return;
        }
        // The descriptor is kept: the file grows with the graph (audio_page_fit).
        audio_service.page = (struct audio_state *)got;
        audio_service.page_fd = (int)fd, audio_service.page_bytes = AUDIO_STATE_BYTES;
}

// The choice of card changed, or one came or went: the list is made again, and the card that is the person's choice, else the best, is the one played on.
static void audio_devices_pass(void)
{
        char name[PULSE_NAME], description[PULSE_DESCRIPTION];
        long card = -1, device = -1;
        int have;

        if (audio_service.no_card)
                return;
        if (audio_service.suspended) // a card is opened by the stream that plays, not by a look at the cards
        {
                audio_inputs_pass(0);
                return;
        }
        audio_inputs_pass(0);
        have = audio_card_pick(&card, &device, name, sizeof(name), description, sizeof(description));
        if (!have)
                return;
        // The one in use is still the one wanted: nothing to do (and a card that went is the clock's job, below).
        if (audio_service.pcm.fd >= 0 && audio_text_equal(name, audio_service.active_name))
                return;
        if (audio_service.pcm.fd >= 0)
        {
                audio_pcm_close(&audio_service.pcm);
                audio_set_card_bits(0);
                audio_service.pcm.fd = -1;
        }
        audio_output_open(audio_service.asked, audio_service.asked_low);
}

/* ---- the loop's own numbers ---- */

// The bucket of a time: the bit length of its microseconds (bucket n is under 2^n us), the last bucket for anything longer.
static void audio_bucket(unsigned long *counts, positive ns)
{
        positive us = ns / 1000;
        long at = us ? 64 - bits_leading_zeros(us) : 0; // one bit-scan (lib.c, every machine), not a shift a bit at a time

        counts[at > 15 ? 15 : at]++;
}

static void audio_stats_say(const char *why)
{
        static const char *names[16] = {"<1", "<2", "<4", "<8", "<16", "<32", "<64", "<128", "<256", "<512", "<1k", "<2k", "<4k", "<8k", "<16k", "more"};

        string_format(log, "audio: %s: %p wakes, the worst pass %p us, the worst lateness of the clock %p us, the least the card held at a wake %b of %b frames (a period is %b, %p wakes were more than half a period late), %p underruns\n", why,
                      (positive)audio_service.stats.wakes, (positive)(audio_service.stats.worst_pass / 1000), (positive)(audio_service.stats.worst_late / 1000),
                      (bipolar)audio_service.stats.min_fill, (bipolar)audio_service.stats.target, (bipolar)audio_service.pcm.period, (positive)audio_service.stats.slips,
                      (positive)audio_service.pcm.xruns);
        for (int kind = 0; kind < 2; kind++)
        {
                unsigned long *counts = kind ? audio_service.stats.late : audio_service.stats.pass;

                string_format(log, "audio:   %s (us):", kind ? "lateness" : "pass");
                for (int at = 0; at < 16; at++)
                        if (counts[at])
                                string_format(log, " %s=%p", names[at], (positive)counts[at]);
                string_format(log, "\n");
        }
        string_format(log, "audio:   held at a wake (eighths of a period):");
        for (int at = 0; at < 32; at++)
                if (audio_service.stats.held[at])
                        string_format(log, " %p=%p", (positive)at, (positive)audio_service.stats.held[at]);
        string_format(log, "\n");
        if (audio_service.capture.opens)
        {
                string_format(log, "audio: capture: %p opens (the longest %p us), %p wakes, the worst pass %p us, %p overruns, %p frames\n", (positive)audio_service.capture.opens,
                              (positive)(audio_service.capture.worst_open / 1000), (positive)audio_service.capture.wakes, (positive)(audio_service.capture.worst_pass / 1000),
                              (positive)audio_service.capture.overruns, (positive)audio_service.capture.frames);
                string_format(log, "audio:   capture pass (us):");
                for (int at = 0; at < 16; at++)
                        if (audio_service.capture.pass[at])
                                string_format(log, " %s=%p", names[at], (positive)audio_service.capture.pass[at]);
                string_format(log, "\n");
        }
        log_flush();
}

/* ---- the clients ---- */

// Memory for a service table: zeroed, the old table's bytes at its start and the old block let go. The server cannot go on without
// the table, so it says so and ends rather than serve a client it has no slot for.
static void *audio_table_grow(void *old, long old_bytes, long bytes)
{
        void *memory = audio_host_alloc(0, bytes);

        if (!memory)
        {
                audio_say_text("out of memory for the client tables; stopping", "");
                audio_call(syscall(exit_group), 1, 0, 0, 0, 0, 0);
        }
        if (old)
        {
                memory_copy_apart(memory, old, (unsigned long)old_bytes);
                audio_host_release(0, old, old_bytes);
        }
        return memory;
}

// The service's per-slot tables hold as many slots as the engine's: the engine grows its tables when a client, a stream or a record
// needs one, and the service fits its own right after each call that can do so (the accept, the read and the start). Doubling, so a
// growth is not made for every slot.
static void audio_slots_fit(void)
{
        long want = audio_service.pulse.client_slots, at;

        if (audio_service.pulse.stream_slots > want)
                want = audio_service.pulse.stream_slots;
        if (audio_service.pulse.record_slots > want)
                want = audio_service.pulse.record_slots;
        if (want <= audio_service.slots)
                return;
        if (want < audio_service.slots * 2)
                want = audio_service.slots * 2;
        if (want > (1l << 18))
                want = (1l << 18);
        audio_service.live = audio_table_grow(audio_service.live, audio_service.slots * (long)sizeof(int), want * (long)sizeof(int));
        audio_service.fd = audio_table_grow(audio_service.fd, audio_service.slots * (long)sizeof(int), want * (long)sizeof(int));
        audio_service.stalled = audio_table_grow(audio_service.stalled, audio_service.slots * (long)sizeof(positive), want * (long)sizeof(positive));
        audio_service.text = audio_table_grow(audio_service.text, audio_service.slots * (long)sizeof *audio_service.text, want * (long)sizeof *audio_service.text);
        audio_service.record_text = audio_table_grow(audio_service.record_text, audio_service.slots * (long)sizeof *audio_service.record_text,
                                                     want * (long)sizeof *audio_service.record_text);
        for (at = audio_service.slots; at < want; at++)
                audio_service.fd[at] = -1;
        audio_service.slots = want;
}

// The descriptors one pass waits on: room for count of them (the fixed ones, the capture devices and a client each), doubled.
static void audio_poll_fit(long count)
{
        long want = count * 2;

        if (count <= audio_service.poll_slots)
                return;
        audio_service.wanted = audio_table_grow(audio_service.wanted, audio_service.poll_slots * (long)sizeof(struct audio_poll), want * (long)sizeof(struct audio_poll));
        audio_service.owner = audio_table_grow(audio_service.owner, audio_service.poll_slots * (long)sizeof(long), want * (long)sizeof(long));
        audio_service.poll_slots = want;
}

// The connected clients as a list: a pass visits these and not all the slots. A change (a client came or went) makes it dirty, and the loop
// makes it again before the next pass.
static void audio_live_relist(void)
{
        audio_service.live_count = 0;
        audio_slots_fit();
        for (long slot = 0; slot < audio_service.pulse.client_slots; slot++)
                if (audio_service.fd[slot] >= 0)
                        audio_service.live[audio_service.live_count++] = slot;
        audio_service.live_dirty = 0;
}

static void audio_client_drop(long slot)
{
        audio_service.live_dirty = 1;
        if (audio_service.fd[slot] >= 0)
                system_close(audio_service.fd[slot]);
        audio_service.fd[slot] = -1;
        audio_service.stalled[slot] = 0;
        pulse_client_close(&audio_service.pulse, slot);
}

// A client the server cannot take is told why, in the one frame it can read before its own first command, and let go.
static void audio_refuse(long fd)
{
        unsigned char frame[36];
        long bytes = pulse_refusal(frame, PULSE_ERR_INTERNAL);

        audio_call(syscall(sendto), (positive)fd, (positive)frame, (positive)bytes, 0x4000, 0, 0); // MSG_NOSIGNAL
        system_close((int)fd);
}

/*
        Who a client is, for the server's root: the machine's root alone. A program of a bowl is uid 0 too, as SO_PEERCRED says it
        here (a bowl maps its own user to the machine's root, in a user namespace of its own, without root's powers), so it is told
        apart by its user namespace: a client whose namespace is not this server's is given an id of that namespace's instead
        (AUDIO_UID_BOWL and the namespace's inode), which is no uid of the machine's and never root. So the loopback, the monitors,
        another program's streams and the server's defaults stay root's, and a bowl's program records a capture device and plays
        as any user does. 1 when the namespace could not be read: such a client is not root either.
*/
#define AUDIO_UID_BOWL 0x40000000u // window.c's WINDOWS_UID_BOWL, the same: a share's sound is granted by it

// The inode of the outermost user namespace under the server's own that holds pid (the bowl's, whatever a sandbox in it made under it:
// window.c's windows_userns, the same walk), the server's own for pid <= 0 or a process of it, 1 when it cannot be read.
static unsigned long audio_userns(long pid)
{
        char path[48];
        unsigned long st[18], own = 0, inode = 1;
        long fd, n = 6;

        if ((fd = audio_call(syscall(openat), (positive)AT_FDCWD, (positive) "/proc/self/ns/user", O_RDONLY | O_CLOEXEC, 0, 0, 0)) < 0)
                return 1;
        if (audio_call(syscall(fstat), (positive)fd, (positive)st, 0, 0, 0, 0) >= 0)
                own = st[1];
        system_close((int)fd);
        if (pid <= 0 || !own)
                return own ? own : 1;
        {
                char digits[24];
                int k = 0;

                memory_copy(path, "/proc/", 6);
                for (unsigned long v = (unsigned long)pid; v || !k; v /= 10)
                        digits[k++] = (char)('0' + v % 10);
                while (k)
                        path[n++] = digits[--k];
                memory_copy(path + n, "/ns/user", 9);
        }
        if ((fd = audio_call(syscall(openat), (positive)AT_FDCWD, (positive)path, O_RDONLY | O_CLOEXEC, 0, 0, 0)) < 0)
                return 1;
        for (int depth = 0; depth < 32; depth++)
        {
                long parent;

                if (audio_call(syscall(fstat), (positive)fd, (positive)st, 0, 0, 0, 0) < 0)
                        break;
                inode = st[1];
                if (inode == own || (parent = audio_call(syscall(ioctl), (positive)fd, 0xb702, 0, 0, 0, 0)) < 0) // NS_GET_PARENT
                        break;
                if (audio_call(syscall(fstat), (positive)parent, (positive)st, 0, 0, 0, 0) < 0 || st[1] == own)
                {
                        system_close((int)parent);
                        break;
                }
                system_close((int)fd);
                fd = parent;
        }
        system_close((int)fd);
        return inode;
}

static unsigned int audio_peer_uid(int pid, int uid)
{
        static unsigned long own;
        unsigned long theirs;

        if (uid != 0)
                return (unsigned int)uid;
        if (!own)
                own = audio_userns(0);
        theirs = audio_userns(pid);
        return theirs == own && own != 1 ? 0u : AUDIO_UID_BOWL | (unsigned int)(theirs & 0x3fffffffu);
}

static void audio_accept(void)
{
        for (int tries = 0; tries < AUDIO_ACCEPTS; tries++)
        {
                int credentials[3] = {-1, -1, -1};
                unsigned int size = sizeof credentials;
                long fd = audio_call(syscall(accept4), (positive)audio_service.listen, 0, 0, 0x800 | 0x80000, 0, 0), slot;

                if (fd < 0)
                        return;
                // SOL_SOCKET, SO_PEERCRED: the kernel's word for who is on the other limit.
                if (audio_call(syscall(getsockopt), (positive)fd, 1, 17, (positive)credentials, (positive)&size, 0) < 0 ||
                    size != sizeof credentials || credentials[1] == -1)
                {
                        system_close((int)fd);
                        continue;
                }
                slot = pulse_client_open(&audio_service.pulse, audio_peer_uid(credentials[0], credentials[1]), credentials[0]);
                if (slot < 0)
                {
                        // No memory for the client: it is told so (an error to its first command, which is its AUTH) and let go.
                        audio_refuse(fd);
                        continue;
                }
                audio_slots_fit();
                audio_service.fd[slot] = (int)fd;
                audio_service.stalled[slot] = 0;
                audio_service.live_dirty = 1;
        }
}

// What a client sent, up to a budget; false when it is to be dropped.
static int audio_client_read(long slot)
{
        for (int reads = 0; reads < AUDIO_READS && audio_service.budget > 0; reads++)
        {
                long got = audio_call(syscall(recvfrom), (positive)audio_service.fd[slot], (positive)audio_service.read, AUDIO_READ, 0x40, 0, 0); // MSG_DONTWAIT

                if (got == 0)
                        return 0;
                if (got < 0)
                        return got == -11 || got == -4; // EAGAIN, EINTR
                audio_service.budget -= got;
                {
                        int fed = pulse_client_feed(&audio_service.pulse, slot, audio_service.read, got);

                        audio_slots_fit();
                        if (fed < 0)
                                return 0;
                }
                if (got < AUDIO_READ)
                        break;
        }
        return 1;
}

// What is queued for a client, as far as its socket takes it. A client that takes nothing for too long is dropped.
static int audio_client_write(long slot, positive now)
{
        for (int rounds = 0; rounds < 8; rounds++)
        {
                const unsigned char *bytes;
                long count = pulse_client_out(&audio_service.pulse, slot, &bytes), put;

                if (count <= 0)
                {
                        audio_service.stalled[slot] = 0;
                        return 1;
                }
                // MSG_DONTWAIT | MSG_NOSIGNAL
                put = audio_call(syscall(sendto), (positive)audio_service.fd[slot], (positive)bytes, (positive)count, 0x40 | 0x4000, 0, 0);
                if (put < 0)
                {
                        if (put != -11 && put != -4)
                                return 0;
                        if (!audio_service.stalled[slot])
                                audio_service.stalled[slot] = now;
                        return now - audio_service.stalled[slot] < AUDIO_STALL_NS;
                }
                audio_service.stalled[slot] = 0;
                pulse_client_sent(&audio_service.pulse, slot, put);
        }
        return 1;
}

// The clients that are connected: a late one (it never said who it is) is dropped, and what each has queued is sent as far as its socket takes it.
static void audio_clients_pass(positive now)
{
        for (int k = 0; k < audio_service.live_count; k++)
        {
                long slot = audio_service.live[k];

                if (audio_service.fd[slot] >= 0 &&
                    (!audio_service.pulse.client[slot] || pulse_client_late(&audio_service.pulse, slot, (long)(now / 1000)) || !audio_client_write(slot, now)))
                        audio_client_drop(slot);
        }
}

/* ---- the sound ---- */

// The clock's file, every byte of it: a write that is short is written again, and a file that cannot be written is let go (with a line
// in the log), so a full disk stops the file and not the sound.
static void audio_file_put(const unsigned char *bytes, long count)
{
        while (count > 0)
        {
                long put = audio_call(syscall(write), (positive)audio_service.file, (positive)bytes, (positive)count, 0, 0, 0);

                if (put == -4) // EINTR
                        continue;
                if (put <= 0)
                {
                        audio_say("the output file cannot be written, error", put ? put : -5);
                        audio_call(syscall(close), (positive)audio_service.file, 0, 0, 0, 0, 0);
                        audio_service.file = -1;
                        return;
                }
                bytes += put;
                count -= put;
        }
}

// A block of the graph (audio_graph_mix) as the output's bytes: the block the output that plays is given, held to full scale (what passed
// it counted in the sink's clips) and in its format.
static void audio_graph_mix(long frames, float **left, float **right);
static void audio_graph_after(long frames);
static void audio_block_make(unsigned char *into, long format, long channels, long frames)
{
        float *left, *right;

        audio_graph_mix(frames, &left, &right);
        if (left != audio_service.silence && audio_service.sink >= 0)
                audio_service.pulse.sink[audio_service.sink].mix.clips += f32_pair_clip(left, right, (unsigned long)frames);
        audio_encode(format, into, frames, channels, left, right);
}

// Mixes frames of the sink and plays them: to the card, or the clock's file. A block the card does not take in full is kept (block_at,
// block_left) and its rest is written first, before anything more is mixed: a short write is the card being full, so it delays the sound
// and does not lose any of it.
static void audio_produce(long frames)
{
        struct audio_pcm *pcm = &audio_service.pcm;

        if (pcm->fd < 0)
                audio_service.block_left = 0; // what was kept was for a card that is gone
        while (frames > 0 || audio_service.block_left > 0)
        {
                if (pcm->fd >= 0)
                {
                        long written, mixed = 0;

                        if (audio_service.block_left == 0)
                        {
                                long n = frames < AUDIO_BLOCK ? frames : AUDIO_BLOCK;

                                audio_block_make(audio_service.block, pcm->format, pcm->channels, n);
                                audio_service.block_at = 0;
                                audio_service.block_left = n;
                                frames -= n;
                                mixed = n;
                        }
                        written = audio_pcm_write(pcm, audio_service.block + audio_service.block_at * pcm->frame_bytes, audio_service.block_left);
                        if (mixed)
                                audio_graph_after(mixed); // the output's card has its frames first
                        if (written < 0)
                        {
                                audio_service.block_left = 0; // refused (an underrun): what was mixed for it is dropped, not played late
                                return;
                        }
                        audio_service.frames_played += (unsigned long long)written;
                        audio_service.block_at += written;
                        audio_service.block_left -= written;
                        if (audio_service.block_left > 0)
                                return; // the card is full: the rest waits for the next wake
                }
                else
                {
                        long n = frames < AUDIO_BLOCK ? frames : AUDIO_BLOCK;

                        audio_block_make(audio_service.file_block, AUDIO_FORMAT_S16LE, 2, n);
                        if (audio_service.file >= 0)
                                audio_file_put(audio_service.file_block, (long)n * 4);
                        audio_graph_after(n);
                        audio_service.frames_played += (unsigned long long)n;
                        frames -= n;
                }
        }
}

// The card wants more: filled to its target, or recovered, or given up on.
static void audio_card_pass(void)
{
        struct audio_pcm *pcm = &audio_service.pcm;
        long avail = audio_pcm_avail(pcm), fill, want;
        positive began = clock_monotonic_nanoseconds();

        if (avail < 0)
        {
                long error = audio_pcm_recover(pcm, avail);

                if (error == 0)
                        return; // empty and ready: the next wake fills it
                if (pcm->broken)
                {
                        audio_say("the card is gone, error", error);
                        audio_pcm_close(pcm);
                        audio_set_card_bits(0);
                        pcm->fd = -1;
                        audio_timer_set(audio_service.rate);
                        audio_service.rescan_at = clock_monotonic_nanoseconds() + AUDIO_RESCAN_NS;
                }
                return;
        }
        fill = pcm->buffer - avail;
        want = pcm->target - fill;
        audio_service.stats.wakes++;
        audio_service.stats.target = pcm->target;
        if (audio_service.stats.wakes > 8 && (audio_service.stats.min_fill == 0 || fill < audio_service.stats.min_fill))
                audio_service.stats.min_fill = fill ? fill : 1;
        // A wake that came more than half a period after it was due: the card had played a period and a half or more since the last refill.
        if (audio_service.stats.wakes > 8 && fill + pcm->period + pcm->period / 2 < pcm->target)
                audio_service.stats.slips++;
        if (audio_service.stats.wakes > 8)
        {
                long eighths = fill * 8 / pcm->period;

                audio_service.stats.held[eighths < 0 ? 0 : eighths > 31 ? 31 : eighths]++;
        }
        if (want > 0)
                audio_produce(want);
        {
                long delay = audio_pcm_delay(pcm);
                positive took = clock_monotonic_nanoseconds() - began;

                // What was mixed and not yet taken by the card plays after what it holds.
                if (delay >= 0)
                        pulse_sink_delay(&audio_service.pulse, audio_service.sink, delay + audio_service.block_left);
                audio_bucket(audio_service.stats.pass, took);
                if (took > audio_service.stats.worst_pass)
                        audio_service.stats.worst_pass = took;
        }
}

// The clock ticked: as many periods as passed since the last pass, within reason.
static void audio_clock_pass(void)
{
        unsigned long long expirations = 0;
        long got = audio_call(syscall(read), (positive)audio_service.timer, (positive)&expirations, 8, 0, 0, 0);
        positive began = clock_monotonic_nanoseconds(), period_ns = audio_period_ns(audio_service.period, audio_service.rate), took;

        if (got != 8 || !expirations)
                return;
        // How late this wake is: the clock's first expiry of the ones it counted was due at the deadline before the ones it counts now.
        if (audio_service.stats.due)
        {
                positive due = audio_service.stats.due;
                positive late = began > due ? began - due : 0;

                audio_bucket(audio_service.stats.late, late);
                if (late > audio_service.stats.worst_late)
                        audio_service.stats.worst_late = late;
        }
        audio_service.stats.due = (audio_service.stats.due ? audio_service.stats.due : began) + (positive)expirations * period_ns;
        audio_service.stats.wakes++;
        if (expirations > 16)
                expirations = 16;
        // A tick is one period, AUDIO_PERIOD frames at the rate (period_ns above is that many frames of it): the frames are not scaled from 48000.
        audio_produce((long)expirations * audio_service.period);
        pulse_sink_delay(&audio_service.pulse, audio_service.sink, 0);
        took = clock_monotonic_nanoseconds() - began;
        audio_bucket(audio_service.stats.pass, took);
        if (took > audio_service.stats.worst_pass)
                audio_service.stats.worst_pass = took;
}

/* ---- the capture devices ---- */

/*
        Every capture device of every card is a source of the engine (a program picks its microphone from the list), and its
        PCM is opened only while a program listens to it, and a second after: a microphone nobody records from is not
        running, powers nothing, and is free for another program of the machine that wants the card itself.
*/

struct audio_found
{
        long card, device, route;
        char name[PULSE_NAME], description[PULSE_DESCRIPTION];
};

// A card's PCM capture devices, as they are.
static int audio_pcm_inputs(struct audio_found *found, int room, int count, const struct audio_card *card)
{
        for (long d = 0; d < card->devices && count < room; d++)
                if (card->device[d].capture)
                {
                        found[count].card = card->number;
                        found[count].device = card->device[d].device;
                        found[count].route = -1;
                        audio_device_name(found[count].name, sizeof(found[count].name), "alsa_input.", card, card->device[d].device);
                        audio_describe(found[count].description, sizeof(found[count].description), card->name, card->device[d].name);
                        count++;
                }
        return count;
}

// A card's UCM capture devices: each is listed by its name in the routing, on its PCM, and is routed when it is opened.
static int audio_ucm_inputs(struct audio_found *found, int room, int count, const struct audio_card *card)
{
        for (long k = 0; audio_ucm_device_of(card->number, k) && count < room; k++)
        {
                const struct audio_ucm_device *u = audio_ucm_device_of(card->number, k);
                const char *label = audio_ucm_text(card->number, u->name);

                if (u->output || !audio_ucm_listed(card->number, k))
                        continue;
                found[count].card = card->number;
                found[count].device = u->pcm;
                found[count].route = k;
                audio_device_label(found[count].name, sizeof(found[count].name), "alsa_input.", card, label);
                audio_describe(found[count].description, sizeof(found[count].description), card->name, label);
                count++;
        }
        return count;
}

// The capture devices there are, at most room of them, in the order of the cards.
static int audio_inputs_scan(struct audio_found *found, int room)
{
        static struct audio_card cards[AUDIO_ALSA_CARDS];
        long n = audio_cards_scan(cards, AUDIO_ALSA_CARDS);
        int count = 0;

        for (long i = 0; i < n; i++)
        {
                if (audio_routing_load(cards + i) > 0 && audio_ucm_count(cards[i].number, 0) > 0)
                        count = audio_ucm_inputs(found, room, count, cards + i);
                else
                        count = audio_pcm_inputs(found, room, count, cards + i);
        }
        return count;
}


static void audio_input_close(int k)
{
        if (audio_service.input[k].pcm.fd >= 0)
        {
                audio_pcm_close(&audio_service.input[k].pcm);
                audio_service.inputs_open--;
        }
        audio_service.input[k].pcm.fd = -1;
}

// The person's levels for the input (the files /root/audio.source.volume and .mute), put on the default source: bits 1 the volume, 2 the
// mute. A change of one file puts only its own value, so a level a program changed (not yet kept) is not put back by a change of the other.
static void audio_inputs_levels(int bits)
{
        struct pulse *p = &audio_service.pulse;

        if (p->default_source < 0)
                return;
        if (bits & 1)
                p->source[p->default_source].volume[0] = p->source[p->default_source].volume[1] = audio_service.applied_in_volume;
        if (bits & 2)
                p->source[p->default_source].muted = audio_service.applied_in_mute;
}

/*
        The default source: the one the person named (audio.source) if there is such a source, else the capture device on the
        card the sound is played on (a laptop's own microphone is on its own card), else the first. Programs that follow the
        default are moved to it.
*/
static void audio_inputs_choose(void)
{
        struct pulse *p = &audio_service.pulse;
        long pick = -1, rank = 0;

        audio_service.input_internal++;
        if (audio_service.wanted_source[0])
                pick = pulse_source_named(p, audio_service.wanted_source);
        for (long k = 0; k < audio_service.input_room && pick < 0; k++)
                if (audio_service.input[k].used)
                {
                        long this = audio_service.pcm.fd >= 0 && audio_service.input[k].card == audio_service.pcm.card ? 2 : 1;

                        if (this > rank)
                        {
                                rank = this;
                                pick = audio_service.input[k].slot;
                        }
                }
        if (pick >= 0 && pick != p->default_source)
        {
                pulse_source_default(p, pick);
                audio_inputs_levels(3);
        }
        audio_service.input_internal--;
}

// The cards were looked at again: a capture device that came is a source, one that went is not, and the default is chosen if anything changed.
static void audio_inputs_pass(int first)
{
        static struct audio_found *found;
        static long found_room;
        int count, changed = first;

        if (audio_service.no_card)
                return;
        audio_rows_fit((void **)&found, &found_room, AUDIO_ALSA_CARDS * AUDIO_ALSA_DEVICES, (long)sizeof(found[0]));
        count = audio_inputs_scan(found, (int)found_room);
        audio_service.input_internal++;
        for (long k = 0; k < audio_service.input_room; k++)
        {
                int still = 0;

                if (!audio_service.input[k].used)
                        continue;
                for (int f = 0; f < count; f++)
                        still |= audio_text_equal(found[f].name, audio_service.input[k].name);
                if (!still)
                {
                        audio_say_text("a capture device is gone:", audio_service.input[k].description);
                        audio_input_close((int)k);
                        audio_service.input[k].opening = 0;
                        pulse_source_remove(&audio_service.pulse, audio_service.input[k].slot);
                        audio_service.input[k].used = 0;
                        audio_input_fifo(k);
                        changed = 1;
                }
        }
        for (int f = 0; f < count; f++)
        {
                long present = 0, free_at = -1;

                for (long k = 0; k < audio_service.input_room; k++)
                {
                        present |= audio_service.input[k].used && audio_text_equal(found[f].name, audio_service.input[k].name);
                        if (!audio_service.input[k].used && !audio_service.input[k].opening && free_at < 0)
                                free_at = k;
                }
                if (!present && free_at < 0)
                {
                        free_at = audio_service.input_room;
                        audio_rows_fit((void **)&audio_service.input, &audio_service.input_room, free_at + 1, (long)sizeof(audio_service.input[0]));
                        for (long k = free_at; k < audio_service.input_room; k++)
                                audio_service.input[k].pcm.fd = -1;
                }
                if (!present)
                {
                        long slot = pulse_source_add(&audio_service.pulse, found[f].name, found[f].description, 48000);

                        if (slot < 0)
                                continue;
                        memory_zero(&audio_service.input[free_at], sizeof(audio_service.input[free_at]));
                        audio_service.input[free_at].used = 1;
                        audio_service.input[free_at].slot = slot;
                        audio_service.input[free_at].card = found[f].card;
                        audio_service.input[free_at].device = found[f].device;
                        audio_service.input[free_at].route = found[f].route;
                        audio_service.input[free_at].pcm.fd = -1;
                        pulse_copy(audio_service.input[free_at].name, sizeof(audio_service.input[free_at].name), found[f].name);
                        pulse_copy(audio_service.input[free_at].description, sizeof(audio_service.input[free_at].description), found[f].description);
                        string_format(log, "audio: a capture device: %s\n", found[f].description);
                        log_flush();
                        changed = 1;
                }
        }
        audio_service.input_internal--;
        if (changed)
        {
                audio_inputs_choose();
                audio_service.graph_dirty = 1;
        }
}

/* ---- mirrors ---- */

static fn audio_job_entry(address_any argument);

// The output a name is (as audio_card_outputs lists them), on its card: 1 when it is there. A card routed by its UCM file lists its UCM
// outputs and no PCM devices, so the name is looked for among them: the route is the output's, and its PCM the device.
static int audio_output_named(const char *name, long *card, long *device, long *route)
{
        static struct audio_card cards[AUDIO_ALSA_CARDS];
        long found = audio_cards_scan(cards, AUDIO_ALSA_CARDS);

        for (long i = 0; i < found; i++)
        {
                if (audio_routing_load(cards + i) > 0 && audio_ucm_count(cards[i].number, 1) > 0)
                {
                        for (long k = 0; audio_ucm_device_of(cards[i].number, k); k++)
                        {
                                const struct audio_ucm_device *u = audio_ucm_device_of(cards[i].number, k);
                                char listed[PULSE_NAME];

                                if (!u->output || !audio_ucm_listed(cards[i].number, k))
                                        continue;
                                audio_device_label(listed, sizeof(listed), "alsa_output.", cards + i, audio_ucm_text(cards[i].number, u->name));
                                if (audio_text_equal(listed, name))
                                        return *card = cards[i].number, *device = u->pcm, *route = k, 1;
                        }
                        continue;
                }
                for (long d = 0; d < cards[i].devices; d++)
                {
                        char listed[PULSE_NAME];

                        if (!cards[i].device[d].playback)
                                continue;
                        audio_device_name(listed, sizeof(listed), "alsa_output.", cards + i, cards[i].device[d].device);
                        if (audio_text_equal(listed, name))
                                return *card = cards[i].number, *device = cards[i].device[d].device, *route = -1, 1;
                }
        }
        return 0;
}

// A mirror's job for the thread, if it has none: 1 when started. A close gives the thread the card, and the mirror has none.
static int audio_mirror_job(int kind, int k)
{
        struct audio_mirror *m = &audio_service.mirror[k];

        if (audio_service.job.running)
                return 0;
        audio_service.job.kind = kind, audio_service.job.k = k;
        __atomic_store_n(&audio_service.job.done, 0, __ATOMIC_RELEASE);
        if (kind == AUDIO_JOB_MIRROR_OPEN)
        {
                // A UCM output is routed here, on the loop, before its PCM is opened (as the output's and an input's are).
                audio_ucm_apply(m->card, m->route);
                audio_service.job.card = m->card, audio_service.job.device = m->device, audio_service.job.rate = audio_service.rate,
                audio_service.job.period = audio_service.period, audio_service.job.fill = audio_service.low ? AUDIO_FILL_LOW : AUDIO_FILL;
                audio_service.job.routed = audio_card_routed(m->card);
        }
        else
                audio_service.job.pcm = m->pcm;
        audio_service.job.handle = thread_start(audio_job_entry, null);
        if (!audio_service.job.handle)
                return 0;
        audio_service.job.running = 1;
        if (kind == AUDIO_JOB_MIRROR_OPEN)
                m->opening = 1, m->gen = audio_service.output_gen;
        else
        {
                m->open = 0;
                audio_table_give(m->table);
                m->table = 0;
        }
        return 1;
}

// A mirror's card given silence to its target, so its first writes do not find it empty.
static void audio_mirror_prime(struct audio_mirror *m)
{
        long left = m->aim > 0 ? m->aim : m->pcm.target;

        memory_fill(audio_service.mirror_bytes, audio_format_silence(m->pcm.format), sizeof(audio_service.mirror_bytes));
        while (left > 0)
        {
                long written = audio_pcm_write(&m->pcm, audio_service.mirror_bytes, left < AUDIO_BLOCK ? left : AUDIO_BLOCK);

                if (written <= 0)
                        break;
                left -= written;
        }
        m->error = 0;
}

// The thread opened a mirror's card: it plays what the output plays from the next block, through its resampler.
static void audio_mirror_opened(int k)
{
        struct audio_mirror *m = &audio_service.mirror[k];

        m->opening = 0;
        if (audio_service.job.result == 0 && audio_service.job.pcm.channels > AUDIO_CHANNELS_MAX)
        {
                audio_pcm_close(&audio_service.job.pcm);
                audio_service.job.result = -22;
        }
        if (audio_service.job.result < 0)
        {
                if (!m->failed)
                        audio_say_text("a mirror could not be opened:", m->name), audio_say("error", audio_service.job.result);
                m->failed = 1, m->retry_at = clock_monotonic_nanoseconds() + AUDIO_MIRROR_RETRY_NS;
                return;
        }
        m->pcm = audio_service.job.pcm, m->open = 1, m->failed = 0;
        m->table = audio_table_take_adapting(audio_service.rate, m->pcm.rate);
        if (!m->table)
        {
                audio_say_text("no resampler is free for the mirror", m->name);
                m->failed = 1, m->retry_at = clock_monotonic_nanoseconds() + AUDIO_MIRROR_RETRY_NS;
                return; // open with no table: the pass closes it
        }
        audio_rs_open(&m->rs, m->table);
        m->step = m->rs.step;
        // The output's fill, less the half of the filter its resampler holds (what comes out lags what goes in by that): heard together.
        m->aim = m->pcm.target - m->table->taps / 2;
        m->aim = m->aim < 2 * m->pcm.period ? 2 * m->pcm.period : m->aim;
        audio_mirror_prime(m);
        string_format(log, "audio: mirroring to %s at %p Hz (the output at %p), a period of %p frames, filled to %p; opened in %p us\n", m->name, (positive)m->pcm.rate,
                      (positive)audio_service.rate, (positive)m->pcm.period, (positive)m->pcm.target, (positive)(audio_service.job.took / 1000));
        log_flush();
}

// Each pass: a mirror wanted, not the output itself, with the output open, is opened for this open of it; one that is not, or was for an
// earlier open, or has no table, is closed. One job at a time, as the inputs' are.
static void audio_mirrors_pass(positive now)
{
        // The loopback microphone is a source of the engine, made and let go here: no card, no job.
        if (audio_service.loopback_wanted && !audio_service.loopback)
        {
                long slot = pulse_loopback_add(&audio_service.pulse, AUDIO_LOOPBACK_NAME, AUDIO_LOOPBACK_DESCRIPTION);

                audio_service.loopback = slot > 0 ? slot : 0;
                audio_say_text(slot > 0 ? "a loopback microphone plays what plays:" : "no place for the loopback microphone:", AUDIO_LOOPBACK_NAME);
        }
        else if (!audio_service.loopback_wanted && audio_service.loopback)
        {
                pulse_source_remove(&audio_service.pulse, audio_service.loopback);
                audio_service.loopback = 0;
        }
        audio_service.mirrors_live = 0;
        for (long k = 0; k < audio_service.mirror_room; k++)
                audio_service.mirrors_live += audio_service.mirror[k].open && audio_service.mirror[k].table && audio_service.mirror[k].gen == audio_service.output_gen;
        for (long k = 0; k < audio_service.mirror_room && !audio_service.job.running; k++)
        {
                struct audio_mirror *m = &audio_service.mirror[k];
                int keep = m->wanted && audio_service.pcm.fd >= 0 && !audio_text_equal(m->name, audio_service.active_name);

                if (m->open && (!keep || m->gen != audio_service.output_gen || !m->table || m->pcm.broken))
                        audio_mirror_job(AUDIO_JOB_MIRROR_CLOSE, (int)k);
                else if (!m->open && !m->opening && keep && now >= m->retry_at)
                {
                        if (!audio_output_named(m->name, &m->card, &m->device, &m->route))
                                m->retry_at = now + AUDIO_MIRROR_RETRY_NS; // not plugged in now: looked for again in a while
                        else if (m->route >= 0 && m->card == audio_service.active_card)
                        {
                                // A card has one route: the output's own is on it, and another would take its place. Not mirrored.
                                if (!m->failed)
                                        audio_say_text((string_address)"a mirror of the output's own card has one route, so it is not mirrored:", m->name);
                                m->failed = 1, m->retry_at = now + AUDIO_MIRROR_RETRY_NS;
                        }
                        else
                                audio_mirror_job(AUDIO_JOB_MIRROR_OPEN, (int)k);
                }
        }
}

// One mirror given frames of the output: its step nudged by where its card's fill is, the frames resampled, and what the card takes written.
static void audio_mirror_feed(struct audio_mirror *m, const float *left, const float *right, long frames)
{
        struct audio_resampler *rs = &m->rs;
        long avail = audio_pcm_avail(&m->pcm), ppm;

        if (avail < 0)
        {
                if (audio_pcm_recover(&m->pcm, avail) < 0 || m->pcm.broken)
                        return; // gone: the pass closes it
                m->xruns++;
                audio_mirror_prime(m);
                if ((avail = audio_pcm_avail(&m->pcm)) < 0)
                        return;
        }
        // Fuller than its aim, the card plays slower than the output: an output frame takes more of the input. What it holds once this block
        // is in it (as the output's target is what the output holds after its write), smoothed over 32 blocks (the fill moves by a period
        // between two wakes), and brought back over AUDIO_MIRROR_SETTLE seconds.
        m->error += ((float)(m->pcm.buffer - avail + frames - m->aim) - m->error) / 32.0f;
        ppm = (long)(m->error * 1000000.0f / (float)(m->pcm.rate * AUDIO_MIRROR_SETTLE));
        ppm = ppm > AUDIO_MIRROR_PPM ? AUDIO_MIRROR_PPM : ppm < -AUDIO_MIRROR_PPM ? -AUDIO_MIRROR_PPM : ppm;
        rs->step = (unsigned long)((long long)m->step + (long long)m->step / 1000000 * ppm);
        if (audio_rs_room(rs) < frames)
                audio_rs_reset(rs);
        // Its level is its wires' in the graph: its bus has them already.
        memory_copy(rs->buf[0] + rs->have, left, (unsigned long)frames * sizeof(float));
        memory_copy(rs->buf[1] + rs->have, right, (unsigned long)frames * sizeof(float));
        rs->have += frames;
        for (;;)
        {
                long made = audio_rs_run(rs, audio_service.mirror_out[0], audio_service.mirror_out[1], AUDIO_BLOCK), written;

                if (made <= 0)
                        break;
                audio_encode(m->pcm.format, audio_service.mirror_bytes, made, m->pcm.channels, audio_service.mirror_out[0], audio_service.mirror_out[1]);
                written = audio_pcm_write(&m->pcm, audio_service.mirror_bytes, made);
                if (written < 0)
                        break; // an underrun: recovered at the next block
                m->dropped += (unsigned long)(made - written);
        }
}

/*
        The block just mixed, given to every mirror open for this open of the output: its node's bus in the graph (what is wired into it, at
        the wires' levels, the mixer's own floats and not the card's bytes decoded again), and after the output's card has its frames, so a
        mirror's resampling and writes are never between the output's wake and its write.
*/
static void audio_mirrors_feed(long frames)
{
        const struct audio_graph *g = &audio_service.graph;

        if (!audio_service.mirrors_live || audio_service.sink < 0 || frames < 1 || frames > AUDIO_BLOCK)
                return;
        for (long k = 0; k < audio_service.mirror_room; k++)
        {
                struct audio_mirror *m = &audio_service.mirror[k];

                if (m->open && m->table && m->gen == audio_service.output_gen && !m->pcm.broken && m->node >= 0 && m->node < g->nodes && g->bus[2 * m->node])
                        audio_mirror_feed(m, g->bus[2 * m->node], g->bus[2 * m->node + 1], frames);
        }
}

// What the thread does: opens a capture device, or closes one, and says so on the pipe.
static fn audio_job_entry(address_any argument)
{
        positive began = clock_monotonic_nanoseconds();
        char byte = 'x';
        int ordinary = 0;

        (void)argument;
        // The thread is made by the loop, which is real time (SCHED_FIFO), and a new thread takes its policy: a device's open or close is
        // waiting on the hardware, and a spinning job at the loop's priority would hold the core the sound is mixed on. Ordinary scheduling.
        audio_call(syscall(sched_setscheduler), 0, 0, (positive)&ordinary, 0, 0, 0); // pid 0: this thread
        if (audio_service.job.kind == AUDIO_JOB_OPEN)
        {
                audio_service.job.result = audio_pcm_open(&audio_service.job.pcm, audio_service.job.card, audio_service.job.device, AUDIO_ALSA_CAPTURE, 48000, AUDIO_PERIOD, -1);
                memory_zero(&audio_service.job.mix, sizeof(audio_service.job.mix));
                if (audio_service.job.result == 0 && !audio_service.leave_mixer)
                        audio_mixer_prepare(audio_service.job.card, 2 | (audio_service.job.routed ? AUDIO_MIXER_ROUTED : 0), &audio_service.job.mix);
        }
        else if (audio_service.job.kind == AUDIO_JOB_MIRROR_OPEN)
        {
                // A mirror asks for the output's rate, periods and fill: it plays as far behind as the output does, so two outputs in one
                // room are one sound and not an echo, and a card that takes the rate has no resampling but the nudge.
                audio_service.job.result = audio_pcm_open_fill(&audio_service.job.pcm, audio_service.job.card, audio_service.job.device, AUDIO_ALSA_PLAYBACK,
                                                               audio_service.job.rate, audio_service.job.period, -1, audio_service.job.fill);
                memory_zero(&audio_service.job.mix, sizeof(audio_service.job.mix));
                if (audio_service.job.result == 0 && !audio_service.leave_mixer)
                        audio_mixer_prepare(audio_service.job.card, 1 | (audio_service.job.routed ? AUDIO_MIXER_ROUTED : 0), &audio_service.job.mix);
        }
        else
        {
                audio_pcm_close(&audio_service.job.pcm);
                audio_service.job.result = 0;
        }
        audio_service.job.took = clock_monotonic_nanoseconds() - began;
        __atomic_store_n(&audio_service.job.done, 1, __ATOMIC_RELEASE);
        audio_call(syscall(write), (positive)audio_service.wake[1], (positive)&byte, 1, 0, 0, 0);
}

// A job for the thread, if it has none; 1 when it was started. For a close the descriptor goes to the thread and the input has none.
static int audio_job_start(int kind, int k)
{
        if (audio_service.job.running)
                return 0;
        audio_service.job.kind = kind;
        audio_service.job.k = k;
        __atomic_store_n(&audio_service.job.done, 0, __ATOMIC_RELEASE);
        if (kind == AUDIO_JOB_OPEN)
        {
                audio_service.job.card = audio_service.input[k].card;
                audio_service.job.device = audio_service.input[k].device;
                audio_ucm_apply(audio_service.job.card, audio_service.input[k].route);
                audio_service.job.routed = audio_card_routed(audio_service.job.card);
        }
        else
                audio_service.job.pcm = audio_service.input[k].pcm;
        audio_service.job.handle = thread_start(audio_job_entry, null);
        if (!audio_service.job.handle)
                return 0;
        audio_service.job.running = 1;
        if (kind == AUDIO_JOB_CLOSE)
        {
                audio_service.input[k].pcm.fd = -1;
                audio_service.inputs_open--;
        }
        else
                audio_service.input[k].opening = 1;
        return 1;
}

// The thread has done its job: joined, and what it opened is the input's.
static void audio_job_finish(void)
{
        char junk[16];
        int k;

        audio_call(syscall(read), (positive)audio_service.wake[0], (positive)junk, sizeof(junk), 0, 0, 0);
        if (!audio_service.job.running || !__atomic_load_n(&audio_service.job.done, __ATOMIC_ACQUIRE))
                return;
        thread_join(audio_service.job.handle);
        audio_service.job.running = 0;
        audio_service.job.handle = null;
        if (audio_service.job.kind == AUDIO_JOB_MIRROR_OPEN)
        {
                audio_mirror_opened(audio_service.job.k);
                return;
        }
        if (audio_service.job.kind != AUDIO_JOB_OPEN)
                return;
        k = audio_service.job.k;
        audio_service.input[k].opening = 0;
        if (audio_service.job.result == 0 && audio_service.job.pcm.channels > AUDIO_CHANNELS_MAX)
        {
                audio_pcm_close(&audio_service.job.pcm);
                audio_service.job.result = -22;
        }
        if (audio_service.job.result < 0)
        {
                audio_service.input[k].retry_at = clock_monotonic_nanoseconds() + AUDIO_CAPTURE_RETRY_NS;
                if (!audio_service.input[k].failed && audio_service.input[k].used)
                        audio_say("a capture device could not be opened, error", audio_service.job.result);
                audio_service.input[k].failed = 1;
                return;
        }
        if (!audio_service.input[k].used || audio_service.input[k].card != audio_service.job.card || audio_service.input[k].device != audio_service.job.device)
        {
                audio_pcm_close(&audio_service.job.pcm); // the device went while it was being opened (and another may have its place)
                return;
        }
        audio_service.input[k].failed = 0;
        audio_service.input[k].pcm = audio_service.job.pcm;
        audio_service.inputs_open++;
        audio_service.capture.opens++;
        if (audio_service.job.took > audio_service.capture.worst_open)
                audio_service.capture.worst_open = audio_service.job.took;
        string_format(log, "audio: capturing from %s at %p Hz, %p channels, a period of %p frames; opened in %p us; the card's capture controls: %p, %p set, %p still off\n", audio_service.input[k].description,
                      (positive)audio_service.job.pcm.rate, (positive)audio_service.job.pcm.channels, (positive)audio_service.job.pcm.period, (positive)(audio_service.job.took / 1000),
                      (positive)audio_service.job.mix.capture, (positive)audio_service.job.mix.changed, (positive)audio_service.job.mix.left_off);
        log_flush();
        if (audio_service.job.pcm.rate != audio_service.pulse.source[audio_service.input[k].slot].rate)
        {
                audio_service.input_internal++;
                pulse_source_reconfigure(&audio_service.pulse, audio_service.input[k].slot, audio_service.input[k].name, audio_service.input[k].description, audio_service.job.pcm.rate);
                audio_service.input_internal--;
        }
        audio_input_fifo(k); // a wired one's resampler, at the rate it opened at
}

// A capture device opened here, when no thread could be made for it.
static void audio_input_open_now(int k, positive now)
{
        struct audio_pcm pcm;
        long result = audio_pcm_open(&pcm, audio_service.input[k].card, audio_service.input[k].device, AUDIO_ALSA_CAPTURE, 48000, AUDIO_PERIOD, -1);

        if (result == 0 && pcm.channels > AUDIO_CHANNELS_MAX)
        {
                audio_pcm_close(&pcm);
                result = -22;
        }
        if (result < 0)
        {
                audio_service.input[k].retry_at = now + AUDIO_CAPTURE_RETRY_NS;
                audio_service.input[k].failed = 1;
                return;
        }
        audio_service.input[k].pcm = pcm;
        audio_service.inputs_open++;
        audio_service.capture.opens++;
        audio_input_fifo(k);
}

// A capture device that has data: read, decoded to the pair, and given to the engine, a few blocks at most so the sound waits for nothing.
static void audio_capture_pass(int k)
{
        struct audio_pcm *pcm = &audio_service.input[k].pcm;
        long slot = audio_service.input[k].slot;
        positive began = clock_monotonic_nanoseconds(), took;
        float *planes[AUDIO_CHANNELS_MAX];

        for (int rounds = 0; rounds < AUDIO_CAPTURE_ROUNDS; rounds++)
        {
                long avail = audio_pcm_avail(pcm), want, got;

                if (avail < 0)
                {
                        long error = audio_pcm_recover(pcm, avail);

                        if (pcm->broken)
                        {
                                audio_say("a capture device is gone, error", error);
                                audio_input_close(k);
                                audio_service.input[k].retry_at = began + AUDIO_CAPTURE_RETRY_NS;
                                return;
                        }
                        if (avail == AUDIO_EPIPE)
                                audio_service.capture.overruns++;
                        return;
                }
                if (avail == 0)
                        break;
                want = avail < AUDIO_BLOCK ? avail : AUDIO_BLOCK;
                got = audio_pcm_read(pcm, audio_service.in_block, want);
                if (got <= 0)
                {
                        if (pcm->broken)
                        {
                                audio_input_close(k);
                                audio_service.input[k].retry_at = began + AUDIO_CAPTURE_RETRY_NS;
                        }
                        break;
                }
                for (long c = 0; c < pcm->channels; c++)
                        planes[c] = audio_service.in_planes[c];
                audio_decode(pcm->format, audio_service.in_block, got, pcm->channels, planes);
                pulse_source_feed(&audio_service.pulse, slot, planes[0], pcm->channels > 1 ? planes[1] : planes[0], got);
                audio_input_put(k, planes[0], pcm->channels > 1 ? planes[1] : planes[0], got);
                audio_service.capture.frames += (unsigned long long)got;
                if (got < want)
                        break;
        }
        if (pcm->fd >= 0)
        {
                long delay = audio_pcm_delay(pcm);

                if (delay >= 0)
                        pulse_source_delay(&audio_service.pulse, slot, delay);
        }
        took = clock_monotonic_nanoseconds() - began;
        audio_service.capture.wakes++;
        audio_bucket(audio_service.capture.pass, took);
        if (took > audio_service.capture.worst_pass)
                audio_service.capture.worst_pass = took;
}

// Every pass: a capture device that a program has begun to listen to is opened, one that none has listened to for a second is closed.
static void audio_inputs_run(positive now)
{
        struct pulse *p = &audio_service.pulse;

        int wired = 0;

        for (long k = 0; k < audio_service.input_room; k++)
                wired |= audio_service.input[k].used && audio_service.input[k].wired;
        if (p->records_made == p->records_freed && !audio_service.inputs_open && !wired)
                return;
        for (int k = 0; k < audio_service.input_room; k++)
        {
                long wanted;

                if (!audio_service.input[k].used)
                        continue;
                wanted = pulse_source_wanted(p, audio_service.input[k].slot) || audio_service.input[k].wired;
                if (wanted)
                {
                        audio_service.input[k].idle_since = 0;
                        if (audio_service.input[k].pcm.fd < 0 && !audio_service.input[k].opening && now >= audio_service.input[k].retry_at && !audio_job_start(AUDIO_JOB_OPEN, k) && !audio_service.job.running)
                                audio_input_open_now(k, now);
                }
                else if (audio_service.input[k].pcm.fd >= 0)
                {
                        if (!audio_service.input[k].idle_since)
                                audio_service.input[k].idle_since = now;
                        else if (now - audio_service.input[k].idle_since >= AUDIO_CAPTURE_LINGER_NS)
                        {
                                if (audio_job_start(AUDIO_JOB_CLOSE, k))
                                {
                                        audio_service.input[k].idle_since = 0;
                                        audio_say_text("stopped capturing from", audio_service.input[k].description);
                                }
                                else if (!audio_service.job.running)
                                {
                                        audio_input_close(k);
                                        audio_service.input[k].idle_since = 0;
                                }
                        }
                }
        }
}

/*
        Waterlink's half of the server: another machine's microphone, what it plays and its speakers as nodes of the graph (remote.c, the
        Waterlink agent's: a table of struct audio_remote_row it keeps, sound pulled from a source and pushed to an output, and its own
        descriptors in the loop). Until it is in the build there is no machine's device: the hooks below do nothing.
*/
// remote.c is included here (it defines AUDIO_REMOTE_INCLUDED): after the service's helpers it calls, before the graph that calls it.
#include "remote.c"
#ifndef AUDIO_REMOTE_INCLUDED
static long audio_remote_rows(const struct audio_remote_row **rows)
{
        *rows = 0;
        return 0;
}

static long remote_pull(long dev, float *left, float *right, long frames, long rate)
{
        (void)dev, (void)rate;
        memory_fill(left, 0, (positive)frames * sizeof(float));
        memory_fill(right, 0, (positive)frames * sizeof(float));
        return frames;
}

static void remote_push(long dev, const float *left, const float *right, long frames, long rate)
{
        (void)dev, (void)left, (void)right, (void)frames, (void)rate;
}

static int audio_remote_poll(struct audio_poll *into, int room)
{
        (void)into, (void)room;
        return 0;
}

static void audio_remote_ready(const struct audio_poll *polled, int count, positive now)
{
        (void)polled, (void)count, (void)now;
}

static void audio_remote_pass(positive now)
{
        (void)now;
}

static void audio_remote_wired(long dev, int wired)
{
        (void)dev, (void)wired;
}

static void audio_remote_graph_moved(void)
{
}
#endif

/* ---- the sound graph ---- */

// The graph's memory (graph.c): the host's blocks, zeroed; a block of no bytes is one let go.
static void *audio_graph_memory(void *context, void *old, long old_bytes, long bytes)
{
        (void)context;
        if (old && old_bytes > 0)
                audio_host_release(0, old, old_bytes);
        return bytes > 0 ? audio_host_alloc(0, bytes) : 0;
}

// A table of the service's made room for want rows of size bytes (doubling), the new rows zeroed (the server stops when it cannot).
static void audio_rows_fit(void **table, long *room, long want, long size)
{
        long next = *room ? *room : 8;

        if (want <= *room)
                return;
        while (next < want)
                next *= 2;
        *table = audio_table_grow(*table, *room * size, next * size);
        *room = next;
}

// The key of a stream's program ("uid/name", what its volume is remembered by) and the name it is shown: 0 for a stream of no program
// (a sample, or a stream whose connection has gone).
static int audio_stream_program(const struct pulse_stream *s, char *key, long key_room, char *shown, long shown_room)
{
        struct pulse *p = &audio_service.pulse;
        const struct pulse_client *c;

        if (s->client < 0 || s->client >= p->client_slots || !(c = p->client[s->client]))
                return 0;
        if (!pulse_app_key(c, key, key_room))
        {
                long n = 7;

                memory_copy(key, "client:", 7);
                n += (long)positive_into_string((p8 *)(key + n), (positive)c->index);
                key[n] = 0;
        }
        if (!pulse_props_text(&c->props, "application.name", shown, shown_room) || !shown[0])
                if (!pulse_props_text(&s->props, "media.name", shown, shown_room) || !shown[0])
                        pulse_copy(shown, shown_room, "?");
        return 1;
}

// A node of the graph a key names: output:default is the output that plays, capture:default the default microphone.
static long audio_graph_key_node(const char *key)
{
        if (audio_text_equal(key, AUDIO_GRAPH_DEFAULT_OUTPUT))
                return audio_service.node_clock;
        if (audio_text_equal(key, AUDIO_GRAPH_DEFAULT_CAPTURE))
                return audio_service.node_capture;
        return audio_graph_named(&audio_service.graph, key);
}

// A combiner's microphone's name as programs see it: the prefix and its name, a byte a source name may not have an underscore.
static void audio_mic_name(char *to, long room, const char *name)
{
        long n = (long)string_length((string_address)AUDIO_MIC_PREFIX);

        pulse_copy(to, room, AUDIO_MIC_PREFIX);
        for (; *name && n < room - 1; name++)
        {
                char c = *name;

                to[n++] = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.' ? c : '_';
        }
        to[n] = 0;
}

// A capture device's resampler while it is wired (its frames pulled at the output's rate), let go while it is not; taken again when
// either rate is not what it was made for.
static void audio_input_fifo(long j)
{
        struct audio_input *in = &audio_service.input[j];
        const struct pulse *p = &audio_service.pulse;
        // A device that is not open yet is taken to open at its source's rate; its open takes the table again if it does not.
        long rin = in->pcm.fd >= 0 ? in->pcm.rate : in->slot >= 0 && in->slot < p->source_slots ? p->source[in->slot].rate : 0, rout = audio_service.rate;

        if (!in->wired || !in->used)
        {
                audio_table_give(in->fifo_table);
                in->fifo_table = 0;
                if (in->fifo)
                        audio_host_release(0, in->fifo, (long)sizeof(*in->fifo));
                in->fifo = 0;
                return;
        }
        if (!in->fifo && !(in->fifo = audio_host_alloc(0, (long)sizeof(*in->fifo))))
                return;
        if (rin <= 0 || rout <= 0 || (in->fifo_table && in->fifo_rin == rin && in->fifo_rout == rout))
                return;
        audio_table_give(in->fifo_table);
        if (!(in->fifo_table = audio_table_take_adapting(rin, rout)))
                return;
        audio_rs_open(in->fifo, in->fifo_table);
        in->fifo_step = in->fifo->step, in->fifo_error = 0, in->fifo_rin = rin, in->fifo_rout = rout;
}

// What a capture device read, put on its resampler (where it is wired): a resampler that has no room starts over.
static void audio_input_put(long j, const float *left, const float *right, long frames)
{
        struct audio_resampler *rs = audio_service.input[j].fifo;

        if (!rs || !audio_service.input[j].fifo_table || frames < 1)
                return;
        if (audio_rs_room(rs) < frames)
                audio_rs_reset(rs);
        if (audio_rs_room(rs) < frames)
                return;
        memory_copy(rs->buf[0] + rs->have, left, (positive)frames * sizeof(float));
        memory_copy(rs->buf[1] + rs->have, right, (positive)frames * sizeof(float));
        rs->have += frames;
}

/*
        A wired capture device's frames for the output's block: what its card has is read first (so the sound waits for no wake of the
        microphone's own), and frames are made from its resampler at the output's rate. It is held at the block and AUDIO_CAPTURE_SLACK
        frames beyond what the filter needs (in the microphone's frames), the step nudged by how far it is from that, smoothed, as a
        mirror's is; held much fuller (the loop was late) it starts over at its aim. A block it cannot fill is silence where it ran short.
*/
static void audio_input_pull(long j, float *left, float *right, long frames)
{
        struct audio_input *in = &audio_service.input[j];
        struct audio_resampler *rs = in->fifo;
        long made = 0, held, aim, ppm;

        if (in->pcm.fd >= 0)
                audio_capture_pass((int)j);
        if (rs && in->fifo_table && in->fifo_rout == audio_service.rate)
        {
                held = rs->have - rs->table->taps;
                aim = (long)((frames + AUDIO_CAPTURE_SLACK) * in->fifo_rin / in->fifo_rout);
                in->fifo_aim = aim;
                if (held > aim + 4 * AUDIO_BLOCK)
                {
                        long drop = held - aim;

                        for (int c = 0; c < 2; c++)
                                memory_copy(rs->buf[c], rs->buf[c] + drop, (positive)(rs->have - drop) * sizeof(float));
                        rs->have -= drop, rs->pos = rs->pos > ((unsigned long)drop << 32) ? rs->pos - ((unsigned long)drop << 32) : 0;
                        held = aim, in->fifo_error = 0;
                }
                in->fifo_error += ((float)(held - aim) - in->fifo_error) / 32.0f;
                ppm = (long)(in->fifo_error * 1000000.0f / (float)(in->fifo_rin * AUDIO_MIRROR_SETTLE));
                ppm = ppm > AUDIO_MIRROR_PPM ? AUDIO_MIRROR_PPM : ppm < -AUDIO_MIRROR_PPM ? -AUDIO_MIRROR_PPM : ppm;
                rs->step = (unsigned long)((long long)in->fifo_step + (long long)in->fifo_step / 1000000 * ppm);
                if (audio_rs_ready(rs) >= frames)
                        made = audio_rs_run(rs, left, right, frames);
        }
        if (made < frames)
        {
                in->fifo_short += rs != 0;
                memory_fill(left + made, 0, (positive)(frames - made) * sizeof(float));
                memory_fill(right + made, 0, (positive)(frames - made) * sizeof(float));
        }
}

// The engine's host: a stream the graph routes has its block given along its program's edges.
static void audio_host_routed(void *context, long stream, const float *left, const float *right, long frames)
{
        (void)context;
        if (stream >= 0 && stream < audio_service.stream_node_room && audio_service.stream_node[stream] >= 0)
                audio_graph_spread(&audio_service.graph, audio_service.stream_node[stream], left, right, frames, 1.0f);
}

/*
        What the wires ask of the server, after a build: an output wired to that is not the one that plays is a mirror (its own card on its
        own clock, audio_mirrors_pass opens it), the loopback microphone is made while something is wired into it, each combiner of the
        person's is offered as a microphone (a loopback source of the engine by its name; one let go has its source let go), and a capture
        device wired out is kept open with a resampler of its own.
*/
static void audio_graph_apply(void)
{
        struct audio_graph *g = &audio_service.graph;
        struct pulse *p = &audio_service.pulse;

        for (long m = 0; m < audio_service.mirror_room; m++)
                audio_service.mirror[m].wanted = 0, audio_service.mirror[m].node = -1;
        for (long k = 0; k < g->nodes; k++)
        {
                long m, free = -1;

                if (g->kind[k] != AUDIO_NODE_OUTPUT || !g->ins[k] || k == audio_service.node_clock)
                        continue;
                for (m = 0; m < audio_service.mirror_room && !audio_text_equal(audio_service.mirror[m].name, g->name[k]); m++)
                        if (free < 0 && !audio_service.mirror[m].open && !audio_service.mirror[m].opening && !audio_service.mirror[m].name[0])
                                free = m;
                if (m == audio_service.mirror_room)
                {
                        if (free < 0)
                        {
                                free = audio_service.mirror_room;
                                audio_rows_fit((void **)&audio_service.mirror, &audio_service.mirror_room, free + 1, (long)sizeof(audio_service.mirror[0]));
                        }
                        m = free;
                        pulse_copy(audio_service.mirror[m].name, sizeof(audio_service.mirror[m].name), g->name[k]);
                        audio_service.mirror[m].failed = 0, audio_service.mirror[m].retry_at = 0;
                }
                audio_service.mirror[m].wanted = 1, audio_service.mirror[m].node = k;
        }
        // A mirror slot no output wants and that holds no card is free again.
        for (long m = 0; m < audio_service.mirror_room; m++)
                if (!audio_service.mirror[m].wanted && !audio_service.mirror[m].open && !audio_service.mirror[m].opening)
                        audio_service.mirror[m].name[0] = 0;
        audio_service.loopback_wanted = audio_service.node_loopback >= 0 && g->ins[audio_service.node_loopback] > 0;
        // The combiners' microphones.
        for (long c = 0; c < audio_service.mics; c++)
                audio_service.mic[c].keep = 0;
        for (long k = 0; k < g->nodes; k++)
        {
                long c;

                if (g->kind[k] != AUDIO_NODE_COMBINER || k == audio_service.node_main)
                        continue;
                for (c = 0; c < audio_service.mics && !audio_text_equal(audio_service.mic[c].name, g->name[k]); c++)
                        ;
                if (c == audio_service.mics)
                {
                        char name[PULSE_NAME];
                        long slot;

                        audio_mic_name(name, sizeof(name), g->name[k]);
                        audio_service.input_internal++;
                        slot = pulse_loopback_add(p, name, g->name[k]);
                        audio_service.input_internal--;
                        if (slot < 0)
                                continue;
                        audio_rows_fit((void **)&audio_service.mic, &audio_service.mic_room, c + 1, (long)sizeof(audio_service.mic[0]));
                        pulse_copy(audio_service.mic[c].name, sizeof(audio_service.mic[c].name), g->name[k]);
                        audio_service.mic[c].source = slot;
                        audio_service.mics++;
                        audio_say_text("a combiner is a microphone:", g->name[k]);
                }
                audio_service.mic[c].keep = 1;
                g->slot[k] = audio_service.mic[c].source;
        }
        for (long c = audio_service.mics - 1; c >= 0; c--)
                if (!audio_service.mic[c].keep)
                {
                        audio_service.input_internal++;
                        pulse_source_remove(p, audio_service.mic[c].source);
                        audio_service.input_internal--;
                        audio_service.mic[c] = audio_service.mic[--audio_service.mics];
                }
        // What keeps the output from being released while nothing of the engine's plays: a microphone wired out, a machine's sound wired
        // in from it or out to it (sound across machines goes on with no program playing here).
        audio_service.graph_keeps = 0;
        for (long k = 0; k < g->nodes; k++)
                if (((g->kind[k] == AUDIO_NODE_CAPTURE || g->kind[k] == AUDIO_NODE_REMOTE_SOURCE) && g->first[k + 1] > g->first[k]) ||
                    (g->kind[k] == AUDIO_NODE_REMOTE_OUTPUT && g->ins[k]))
                        audio_service.graph_keeps |= !(g->flags[k] & (AUDIO_NODE_DENIED | AUDIO_NODE_AWAY));
        // The capture devices wired out.
        for (long j = 0; j < audio_service.input_room; j++)
                audio_service.input[j].wired = 0;
        for (long k = 0; k < g->nodes; k++)
                if (g->kind[k] == AUDIO_NODE_CAPTURE && g->first[k + 1] > g->first[k] && g->slot[k] >= 0 && g->slot[k] < audio_service.input_room)
                        audio_service.input[g->slot[k]].wired = 1;
        for (long j = 0; j < audio_service.input_room; j++)
                audio_input_fifo(j);
}

/*
        The graph built again from what there is: Main and the person's combiners, a node for each program that has a stream (its streams
        are its node's), each capture device, each output and the loopback microphone, and each of Waterlink's devices; then the server's
        own wires (each program into Main, Main to the output that plays, a machine that plays here into Main, Main and the default
        microphone to a machine that listens here) less the ones the file cuts, and the file's wires over them.
*/
static void audio_graph_build(void)
{
        struct audio_graph *g = &audio_service.graph;
        struct pulse *p = &audio_service.pulse;
        const struct audio_remote_row *rows = 0;
        long remotes = audio_remote_rows(&rows), main, capture_default = -1, programs_at;
        char key[AUDIO_GRAPH_KEY], shown[96];

        audio_service.graph_dirty = 0;
        audio_service.streams_seen = p->streams_freed;
        g->grow = audio_graph_memory;
        audio_graph_begin(g);
        audio_service.node_clock = audio_service.node_loopback = audio_service.node_capture = -1;
        main = audio_service.node_main = audio_graph_add(g, AUDIO_NODE_COMBINER, AUDIO_GRAPH_MAIN, AUDIO_GRAPH_MAIN);
        for (long c = 0; c < audio_service.plan.combiners; c++)
        {
                long k = audio_graph_add(g, AUDIO_NODE_COMBINER, audio_service.plan.combiner[c], audio_service.plan.combiner[c]);

                if (k >= 0)
                        g->flags[k] |= AUDIO_NODE_MIC;
        }
        // The programs: a node a program, its streams its node's. A stream that is fading out has no program any more: it is its node's
        // still while the node is there (by what the node is, kept from the build it was made in).
        {
                long room = audio_service.stream_node_room;

                audio_rows_fit((void **)&audio_service.stream_node, &audio_service.stream_node_room, p->stream_slots + 1, (long)sizeof(long));
                audio_rows_fit((void **)&audio_service.stream_id, &room, audio_service.stream_node_room, 8);
        }
        programs_at = g->nodes;
        for (long i = 0; i < p->stream_slots; i++)
        {
                struct pulse_stream *s = p->stream + i;
                long k = -1;

                audio_service.stream_node[i] = -1;
                if (!s->used)
                        audio_service.stream_id[i] = 0;
                if (!s->used || s->dying || !audio_stream_program(s, key, sizeof(key), shown, sizeof(shown)))
                        continue;
                for (long j = programs_at; j < g->nodes && k < 0; j++)
                        if (audio_text_equal(g->name[j], key))
                                k = j;
                if (k < 0)
                        k = audio_graph_add(g, AUDIO_NODE_PROGRAM, key, shown);
                audio_service.stream_node[i] = k;
                audio_service.stream_id[i] = k >= 0 ? g->id[k] : 0;
        }
        for (long i = 0; i < p->stream_slots; i++)
                if (p->stream[i].used && p->stream[i].dying && audio_service.stream_id[i])
                        for (long j = programs_at; j < g->nodes && audio_service.stream_node[i] < 0; j++)
                                if (g->id[j] == audio_service.stream_id[i])
                                        audio_service.stream_node[i] = j;
        // The capture devices (a node's slot is its place in the inputs).
        for (long j = 0; j < audio_service.input_room; j++)
                if (audio_service.input[j].used)
                {
                        long k = audio_graph_add(g, AUDIO_NODE_CAPTURE, audio_service.input[j].name, audio_service.input[j].description);

                        if (k < 0)
                                continue;
                        g->slot[k] = j;
                        if (audio_service.input[j].slot == p->default_source)
                                capture_default = audio_service.node_capture = k;
                }
        // The outputs (a node's slot is its place in the list of devices), the one that plays marked, and the loopback microphone.
        for (long d = 0; d < audio_service.device_count; d++)
        {
                const struct audio_state_device *device = &audio_service.devices[d];
                int loop = (device->flags & AUDIO_STATE_DEVICE_VIRTUAL) != 0;
                long k = audio_graph_add(g, loop ? AUDIO_NODE_LOOPBACK : AUDIO_NODE_OUTPUT, device->name, device->description);

                if (k < 0)
                        continue;
                g->slot[k] = d;
                if (loop)
                        audio_service.node_loopback = k;
                else
                {
                        g->flags[k] |= device->flags & AUDIO_STATE_DEVICE_UNPLUGGED ? AUDIO_NODE_UNPLUGGED : 0;
                        if (audio_service.pcm.fd >= 0 && audio_text_equal(device->name, audio_service.active_name))
                                g->flags[k] |= AUDIO_NODE_CLOCK, audio_service.node_clock = k;
                }
        }
        // Waterlink's devices.
        for (long r = 0; r < remotes && rows; r++)
        {
                long k = audio_graph_add(g, rows[r].way == AUDIO_NODE_REMOTE_OUTPUT ? AUDIO_NODE_REMOTE_OUTPUT : AUDIO_NODE_REMOTE_SOURCE, rows[r].name, rows[r].description);

                if (k < 0)
                        continue;
                audio_graph_copy(g->machine[k], 32, rows[r].machine);
                audio_graph_copy(g->allow[k], 64, rows[r].allow);
                g->flags[k] |= rows[r].flags & (AUDIO_NODE_DENIED | AUDIO_NODE_AWAY | AUDIO_NODE_LIVE | AUDIO_NODE_HEARD | AUDIO_NODE_MONITOR);
                g->slot[k] = rows[r].dev, g->latency_us[k] = rows[r].latency_us, g->lost[k] = rows[r].lost;
        }
        // The server's own wires.
        for (long k = programs_at; k < g->nodes; k++)
                if (g->kind[k] == AUDIO_NODE_PROGRAM)
                        audio_graph_wire(g, k, main, 100, AUDIO_EDGE_DEFAULT);
        if (audio_service.node_clock >= 0)
                audio_graph_wire(g, main, audio_service.node_clock, 100, AUDIO_EDGE_DEFAULT | AUDIO_EDGE_PLAYING);
        // (Their levels are the routes', applied at the machine that asked: AUDIO_EDGE_FAR, graph.c's routes.)
        for (long k = 0; k < g->nodes; k++)
                if (g->flags[k] & AUDIO_NODE_HEARD)
                {
                        if (g->kind[k] == AUDIO_NODE_REMOTE_SOURCE)
                                audio_graph_wire(g, k, main, 100, AUDIO_EDGE_DEFAULT | AUDIO_EDGE_FAR);
                        else if (g->flags[k] & AUDIO_NODE_MONITOR)
                                audio_graph_wire(g, main, k, 100, AUDIO_EDGE_DEFAULT | AUDIO_EDGE_FAR);
                        else
                                audio_graph_wire(g, capture_default, k, 100, AUDIO_EDGE_DEFAULT | AUDIO_EDGE_FAR);
                }
        // The person's: a cut takes a wire of the server's off, a wire is made (or its level and mute set).
        for (long w = 0; w < audio_service.plan.wires; w++)
        {
                long from = audio_graph_key_node(audio_service.plan.from[w]), to = audio_graph_key_node(audio_service.plan.to[w]);

                if (from < 0 || to < 0)
                        continue;
                if (audio_service.plan.flags[w] & AUDIO_EDGE_CUT)
                        audio_graph_unwire(g, from, to);
                else
                        audio_graph_wire(g, from, to, audio_service.plan.level[w],
                                         (audio_service.plan.flags[w] & AUDIO_EDGE_MUTED) |
                                             (from == main && to == audio_service.node_clock && audio_text_equal(audio_service.plan.to[w], AUDIO_GRAPH_DEFAULT_OUTPUT) ? AUDIO_EDGE_PLAYING : 0));
        }
        if (!audio_graph_end(g))
        {
                audio_say_text("no memory for the sound graph's buses; it is built again at the next change", "");
                return;
        }
        // Waterlink's rows told whether a wire is on them: one wired to a machine that is away is wanted all the same (the link dials it).
        for (long k = 0; k < g->nodes; k++)
                if (g->kind[k] == AUDIO_NODE_REMOTE_SOURCE || g->kind[k] == AUDIO_NODE_REMOTE_OUTPUT)
                        audio_remote_wired(g->slot[k], g->kind[k] == AUDIO_NODE_REMOTE_SOURCE ? g->first[k + 1] > g->first[k] : g->ins[k] > 0);
        if (main >= 0 && audio_service.sink >= 0)
                audio_graph_own(g, main, p->sink[audio_service.sink].mix.bus[0], p->sink[audio_service.sink].mix.bus[1]);
        audio_graph_apply();
}

// Waterlink's rows, summed: a sum that is not the last build's is a build (a device came, went, or was allowed).
static unsigned long long audio_remote_sum(void)
{
        const struct audio_remote_row *rows = 0;
        long count = audio_remote_rows(&rows);
        unsigned long long sum = (unsigned long long)count;

        for (long r = 0; r < count && rows; r++)
        {
                sum = (sum ^ audio_graph_hash((int)rows[r].way, rows[r].name)) * 1099511628211ull;
                sum = (sum ^ (rows[r].flags & (AUDIO_NODE_DENIED | AUDIO_NODE_AWAY | AUDIO_NODE_HEARD | AUDIO_NODE_MONITOR))) * 1099511628211ull;
                sum = (sum ^ (unsigned long long)rows[r].dev) * 1099511628211ull;
        }
        return sum;
}

/*
        One block of the graph: the buses silenced, the programs' streams mixed (each into Main's bus where its program goes only there
        at a whole, along its program's edges where it does not), then in the graph's order each microphone and machine that is wired out
        and each combiner given along its edges (Main at the master volume, its monitor fed; a person's combiner's microphone fed with
        what it is). The block the output that plays is given is in *left and *right: its bus, Main's own mix when there is no card, or
        silence when nothing is wired to it. The sinks that are not it are fed after the card has its frames (audio_graph_after).
*/
static void audio_graph_mix(long frames, float **left, float **right)
{
        struct audio_graph *g = &audio_service.graph;
        struct pulse *p = &audio_service.pulse;
        long sink = audio_service.sink, main = audio_service.node_main;
        float *scratch0 = audio_service.graph_scratch[0], *scratch1 = audio_service.graph_scratch[1];

        *left = *right = audio_service.silence;
        if (sink < 0 || frames < 1)
                return;
        if (!g->gen)
                audio_graph_build();
        audio_graph_clear(g, frames);
        for (long k = 0; k < g->nodes; k++)
                g->mark[k] = g->kind[k] == AUDIO_NODE_PROGRAM && audio_graph_straight(g, k, main);
        for (long i = 0; i < p->stream_slots; i++)
                if (p->stream[i].used)
                {
                        long k = i < audio_service.stream_node_room ? audio_service.stream_node[i] : -1;

                        p->stream[i].routed = k >= 0 && k < g->nodes && !g->mark[k];
                }
        pulse_sink_streams(p, sink, frames);
        for (long o = 0; o < g->ordered; o++)
        {
                long k = g->order[o];

                if (g->kind[k] == AUDIO_NODE_CAPTURE)
                {
                        const struct pulse_source *source = audio_service.input[g->slot[k]].used ? &p->source[audio_service.input[g->slot[k]].slot] : 0;

                        audio_input_pull(g->slot[k], scratch0, scratch1, frames);
                        audio_graph_spread(g, k, scratch0, scratch1, frames, !source || source->muted ? 0.0f : pulse_mean_gain(source->volume, 2));
                }
                else if (g->kind[k] == AUDIO_NODE_REMOTE_SOURCE)
                {
                        if (g->flags[k] & (AUDIO_NODE_DENIED | AUDIO_NODE_AWAY))
                                continue;
                        remote_pull(g->slot[k], scratch0, scratch1, frames, audio_service.rate);
                        audio_graph_spread(g, k, scratch0, scratch1, frames, 1.0f);
                }
                else if (k == main)
                {
                        pulse_sink_master(p, sink, frames);
                        audio_graph_spread(g, k, p->sink[sink].mix.mix[0], p->sink[sink].mix.mix[1], frames, 1.0f);
                }
                else if (g->kind[k] == AUDIO_NODE_COMBINER && g->bus[2 * k])
                {
                        audio_graph_spread(g, k, g->bus[2 * k], g->bus[2 * k + 1], frames, 1.0f);
                        if (g->slot[k] > 0 && g->slot[k] < p->source_slots && p->source[g->slot[k]].used)
                        {
                                if (p->source[g->slot[k]].rate != audio_service.rate)
                                        p->source[g->slot[k]].rate = audio_service.rate, pulse_source_retable(p, g->slot[k]);
                                pulse_source_feed(p, g->slot[k], g->bus[2 * k], g->bus[2 * k + 1], frames);
                        }
                }
        }
        // Main not in the order (a build that could not end): its mix is made all the same, for the card and the monitor.
        if (main < 0 || main >= g->nodes || !g->ordered)
                pulse_sink_master(p, sink, frames);
        pulse_sink_finish(p, sink, frames);
        if (audio_service.node_clock >= 0 && audio_service.node_clock < g->nodes && g->bus[2 * audio_service.node_clock])
                *left = g->bus[2 * audio_service.node_clock], *right = g->bus[2 * audio_service.node_clock + 1];
        else if (audio_service.node_clock < 0)
                *left = p->sink[sink].mix.mix[0], *right = p->sink[sink].mix.mix[1];
}

// After the card has the block: the mirrors, the loopback microphone and Waterlink's outputs are given what is wired into them.
static void audio_graph_after(long frames)
{
        struct audio_graph *g = &audio_service.graph;
        struct pulse *p = &audio_service.pulse;

        if (frames < 1 || frames > AUDIO_BLOCK)
                return;
        audio_mirrors_feed(frames);
        if (audio_service.loopback > 0 && audio_service.node_loopback >= 0 && audio_service.node_loopback < g->nodes && g->bus[2 * audio_service.node_loopback])
        {
                if (p->source[audio_service.loopback].rate != audio_service.rate)
                        p->source[audio_service.loopback].rate = audio_service.rate, pulse_source_retable(p, audio_service.loopback);
                pulse_source_feed(p, audio_service.loopback, g->bus[2 * audio_service.node_loopback], g->bus[2 * audio_service.node_loopback + 1], frames);
        }
        for (long k = 0; k < g->nodes; k++)
                if (g->kind[k] == AUDIO_NODE_REMOTE_OUTPUT && g->bus[2 * k] && !(g->flags[k] & (AUDIO_NODE_DENIED | AUDIO_NODE_AWAY)))
                        remote_push(g->slot[k], g->bus[2 * k], g->bus[2 * k + 1], frames, audio_service.rate);
}

/*
        The person's wiring read (audio.graph, whole, whatever its size): the graph is built again. With no file the old list of mirrors
        (audio.mirror) is taken in once, at the start, and written as the graph's file: what was mirrored is wired from Main.
*/
static void audio_graph_read(int first)
{
        char path[160];
        unsigned char st[144];
        long size = 0, got = 0, fd;

        audio_service.plan.grow = audio_graph_memory;
        audio_path(path, sizeof(path), AUDIO_GRAPH_FILE);
        if (audio_call(syscall(newfstatat), (positive)AT_FDCWD, (positive)path, (positive)st, 0x100, 0, 0) == 0)
                memory_copy(&size, st + 48, 8);
        if (size < 0)
                size = 0;
        audio_rows_fit((void **)&audio_service.graph_text, &audio_service.graph_text_room, size + 2, 1);
        fd = audio_call(syscall(openat), (positive)AT_FDCWD, (positive)path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0, 0, 0);
        if (fd >= 0)
        {
                for (long n; got < audio_service.graph_text_room - 1; got += n)
                        if ((n = audio_call(syscall(read), (positive)fd, (positive)(audio_service.graph_text + got), (positive)(audio_service.graph_text_room - 1 - got), 0, 0, 0)) <= 0)
                                break;
                audio_call(syscall(close), (positive)fd, 0, 0, 0, 0, 0);
        }
        audio_service.graph_text[got] = 0;
        if (fd < 0 && first && !audio_service.graph_absorbed)
        {
                char list[4096];
                long length = audio_file_read("audio.mirror", list, sizeof(list));

                audio_service.graph_absorbed = 1;
                audio_plan_clear(&audio_service.plan);
                if (length > 0 && audio_plan_mirrors(&audio_service.plan, list, length) > 0)
                {
                        long need = audio_plan_format(&audio_service.plan, 0, 0);

                        audio_rows_fit((void **)&audio_service.graph_text, &audio_service.graph_text_room, need + 2, 1);
                        audio_plan_format(&audio_service.plan, audio_service.graph_text, audio_service.graph_text_room);
                        audio_file_write_sync(AUDIO_GRAPH_FILE, audio_service.graph_text, need);
                        audio_say_text("the mirrors are wires of the sound graph now:", AUDIO_GRAPH_FILE);
                }
                audio_service.graph_dirty = 1;
                return;
        }
        if (audio_plan_parse(&audio_service.plan, audio_service.graph_text, got) < 0)
                audio_say_text("no memory for all of the sound graph's file; what fitted is used", "");
        audio_service.graph_read = 1;
        audio_service.graph_dirty = 1;
        audio_remote_graph_moved(); // the link keeps the routes across machines the same at both ends (graph.c)
}

/* ---- a tone, to hear ---- */

/*
        `audio -t` (and `moonwater audio test`): a second of 440 Hz played through the server as a program of the desktop plays
        its sound, and what happened said in words. It is a client like any other: it connects to the socket, makes a
        playback stream, sends the samples, drains, and reads the server's page for what the server says of the output. Its
        exit is 0 when a tone was sent and played out, and 1 when it could not be: the verdict is for the person, and says
        what to look at.
*/
int audio_test_page(struct audio_state *copy)
{
        static unsigned char raw[AUDIO_STATE_BYTES];
        //      The server sets its page's path when it starts; a program that only reads the page (the link asks whether the
        //      modem's card is open) has none set, and reads the page the server writes.
        const char *path = audio_service.page_path ? audio_service.page_path : AUDIO_STATE_PATH;
        long fd = audio_call(syscall(openat), (positive)AT_FDCWD, (positive)path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0, 0, 0), got;

        if (fd < 0)
                return 0;
        //      Read again while the server is writing it (the sequence odd, or moved between two reads), a few times:
        //      one read taken mid-write said the modem's card was not open.
        for (int tries = 0; tries < 16; tries++)
        {
                unsigned int before;

                got = audio_call(syscall(pread64), (positive)fd, (positive)raw, sizeof(raw), 0, 0, 0);
                if (got < (long)sizeof(*copy))
                        break;
                memory_copy(copy, raw, sizeof(*copy));
                before = copy->seq;
                if (before & 1u)
                        continue;
                got = audio_call(syscall(pread64), (positive)fd, (positive)raw, sizeof(raw), 0, 0, 0);
                if (got >= (long)sizeof(*copy) && ((struct audio_state *)raw)->seq == before)
                {
                        audio_call(syscall(close), (positive)fd, 0, 0, 0, 0, 0);
                        audio_state_trust(copy);
                        return copy->magic == AUDIO_STATE_MAGIC && copy->version == AUDIO_STATE_VERSION && copy->bytes == sizeof(*copy);
                }
        }
        audio_call(syscall(close), (positive)fd, 0, 0, 0, 0, 0);
        return 0;
}

/*
        A playback stream on the server c is connected to: 16 bits, two channels, at rate Hz, a second of buffer which starts when it
        is full, and the properties name it for the mixer. Answers 1 with its channel in *channel, or 0 when the server refused it,
        and says so in words. The tone plays at 48000 Hz; the modem (src/waterlink/modem.c) plays at MODEM_RATE, its symbols being
        timed for that rate, so a stream at any other would play them out of time.
*/
b32 audio_stream_open(struct ctl *c, const char *name, const char *role, long rate, unsigned long *channel, unsigned long *missing)
{
        struct wire_w w;
        struct wire_r r;
        long got, total = rate * 4;
        static const unsigned long both[2] = {0x10000, 0x10000};

        ctl_begin(c, &w, 3);
        wire_w_byte(&w, 'a');
        wire_w_byte(&w, 3);
        wire_w_byte(&w, 2);
        wire_w_be32(&w, (unsigned long)rate);
        wire_w_byte(&w, 'm');
        wire_w_byte(&w, 2);
        wire_w_byte(&w, 1);
        wire_w_byte(&w, 2);
        wire_w_u32(&w, CTL_NONE);
        wire_w_string(&w, 0);
        wire_w_u32(&w, CTL_NONE);
        wire_w_bool(&w, 0);
        wire_w_u32(&w, (unsigned long)total);
        wire_w_u32(&w, (unsigned long)total);
        wire_w_u32(&w, CTL_NONE);
        wire_w_u32(&w, 0);
        wire_w_cvolume(&w, both, 2);
        for (int i = 0; i < 7; i++)
                wire_w_bool(&w, 0);
        wire_w_bool(&w, 0);
        wire_w_bool(&w, 0);
        wire_w_byte(&w, 'P');
        wire_w_string(&w, "media.name");
        wire_w_u32(&w, (unsigned long)aw_strlen(name));
        wire_w_byte(&w, 'x');
        wire_w_be32(&w, (unsigned long)aw_strlen(name));
        wire_w_raw(&w, name, (long)aw_strlen(name));
        wire_w_string(&w, "media.role");
        wire_w_u32(&w, (unsigned long)aw_strlen(role));
        wire_w_byte(&w, 'x');
        wire_w_be32(&w, (unsigned long)aw_strlen(role));
        wire_w_raw(&w, role, (long)aw_strlen(role));
        wire_w_byte(&w, 'N');
        wire_w_bool(&w, 1);
        wire_w_bool(&w, 0);
        wire_w_bool(&w, 0);
        wire_w_bool(&w, 0);
        wire_w_bool(&w, 0);
        wire_w_bool(&w, 0);
        wire_w_bool(&w, 0);
        wire_w_byte(&w, 'B');
        wire_w_byte(&w, 0);
        got = w.bad ? CTL_FAILED : ctl_exchange(c, w.len);
        if (got < 10)
        {
                string_format(log, "audio: the sound server refused a stream (%s): nothing can be heard.\n", got == CTL_ACCESS ? "access denied" : got == CTL_INVALID ? "not understood" : "no answer");
                log_flush();
                return 0;
        }
        r = (struct wire_r){c->frame + 20 + 10, got - 10, 0, 0};
        *channel = wire_r_u32(&r);
        // The answer goes on: the stream's index, and the bytes the server asks for first (its buffer's length).
        (void)wire_r_u32(&r);
        if (missing)
                *missing = wire_r_u32(&r);
        return !r.bad;
}

static b32 audio_test(void)
{
        static struct ctl c;
        static struct audio_state page;
        static unsigned char frame[20 + 65536];
        static short samples[48000 * 2];
        struct wire_w w;
        unsigned long channel;
        long got, sent = 0, total = 48000 * 4;
        short *tone = (short *)(frame + 20);
        int have_page;

        c.timeout_ms = 4000;
        if (ctl_connect(&c, audio_service.socket_path) < 0)
        {
                string_format(log, "audio: no sound server answers on %s: nothing can be heard. Start it with the desktop, or `moonwater audio server on`.\n", audio_service.socket_path);
                log_flush();
                return 1;
        }
        if (!audio_stream_open(&c, "Test", "test", 48000, &channel, 0))
        {
                ctl_disconnect(&c);
                return 1;
        }
        // The tone: a quarter of full scale, with a short rise and fall so that it begins and ends without a click.
        for (long i = 0; i < 48000; i++)
        {
                double amplitude = 8192.0, edge = i < 480 ? (double)i / 480.0 : i > 48000 - 480 ? (double)(48000 - i) / 480.0 : 1.0;
                short v = (short)(amplitude * edge * audio_sin(2.0 * 3.14159265358979323846 * 440.0 * (double)i / 48000.0));

                samples[2 * i] = v;
                samples[2 * i + 1] = v;
        }
        ctl_budget(&c);
        while (sent < total)
        {
                long n = total - sent < 65536 ? total - sent : 65536;

                aw_put_be32(frame, (aw_u32)n);
                aw_put_be32(frame + 4, (aw_u32)channel);
                aw_put_be32(frame + 8, 0), aw_put_be32(frame + 12, 0), aw_put_be32(frame + 16, 0);
                memory_copy(tone, (unsigned char *)samples + sent, (unsigned long)n);
                if (c.transport.send(c.transport.context, frame, 20 + n, ctl_left(&c)) < 0)
                {
                        string_format(log, "audio: the connection to the sound server broke while the tone was sent.\n");
                        log_flush();
                        ctl_disconnect(&c);
                        return 1;
                }
                sent += n;
        }
        // Wait until it has been played out (drained), at most the connection's timeout.
        ctl_begin(&c, &w, 12);
        wire_w_u32(&w, channel);
        got = ctl_exchange(&c, w.len);
        have_page = audio_test_page(&page);
        ctl_begin(&c, &w, 4);
        wire_w_u32(&w, channel);
        ctl_exchange(&c, w.len);
        ctl_disconnect(&c);
        if (got < 0)
        {
                string_format(log, "audio: the tone was sent but the server did not say it had played it (%s).\n", got == CTL_FAILED ? "no answer in time" : "refused");
                log_flush();
                return 1;
        }
        if (have_page)
        {
                if (page.output_state & AUDIO_STATE_OUT_CLOCK)
                {
                        string_format(log, "audio: the tone went to NOTHING: the server has no sound card open (it plays to a clock, \"%s\"), so there is no sound to hear. A card that is there but could not be opened is named in the server's log.\n",
                                      (string_address)page.device);
                        log_flush();
                        return 1;
                }
                if (page.output_state & AUDIO_STATE_OUT_HW_OFF)
                {
                        string_format(log, "audio: the tone was played on %s, but the card's own mixer has \"%s\" off and would not take it on: nothing may be heard.\n", (string_address)page.device,
                                      (string_address)page.hw_note);
                        log_flush();
                        return 1;
                }
                for (unsigned int at = 0; at < page.devices && at < AUDIO_STATE_DEVICES; at++)
                        if ((page.device_list[at].flags & AUDIO_STATE_DEVICE_ACTIVE) && (page.device_list[at].flags & AUDIO_STATE_DEVICE_UNPLUGGED))
                        {
                                string_format(log, "audio: the tone was played on %s, but its card says nothing is plugged into it (no speakers or headphones in the jack, no display on the output): plug something in, or play on another output with `moonwater audio device`.\n",
                                              (string_address)page.device);
                                log_flush();
                                return 1;
                        }
                if (page.muted || page.volume == 0)
                {
                        string_format(log, "audio: the tone was played on %s, but its volume is %s: nothing can be heard until `moonwater audio %s`.\n", (string_address)page.device,
                                      page.muted ? "muted" : "0 percent", page.muted ? (string_address) "mute off" : (string_address) "volume 100");
                        log_flush();
                        return 1;
                }
                string_format(log, "audio: played a second of 440 Hz on %s (%s), at %p percent%s. If nothing was heard, look at the speakers or the monitor: their power, their cable and their own volume.\n",
                              (string_address)page.device, (string_address)page.name, ((positive)page.volume * 100 + 32768) / 65536,
                              (page.output_state & AUDIO_STATE_OUT_HW_SET) ? (string_address) "; the card's own switches were set on when it was opened" : (string_address) "");
                log_flush();
                return 0;
        }
        string_format(log, "audio: played a second of 440 Hz through the sound server (its page is not readable here, so what it plays on is not said: ask `moonwater audio` as root).\n");
        log_flush();
        return 0;
}

/*
        A source played as a stream of the sound server's (a CD's audio, which disc.c reads from the drive): fill gives frames of
        16-bit stereo at rate, as many as asked or fewer, 0 at the end (or -1 when it failed, said by it). What is sent is what the
        server asks for: its answer to the stream's opening asks for its buffer's length (a second), and each REQUEST after it for
        what it has played since, so a source of any length (a CD's hour) is never ahead of what is heard by more than the buffer,
        and the server's memory holds no more than that. The server's frames are read as they come: a client that leaves them
        unread fills its queue at the server, which drops it (pulse.c's threat model), and a CD stopped after ten seconds so. Answers
        0 when it played to the end, 1 when it could not (said in words). The stream ends with what is sent drained.
*/
#define AUDIO_COMMAND_REQUEST 61  // the server asks a playback stream for bytes: its channel and how many (pulse.c PULSE_COMMAND_REQUEST)
#define AUDIO_STREAM_WAIT_MS 10000 // the longest the server may go without asking for more while it plays: a stream not asked is stuck

// One frame from the server, into the connection's frame: its size, or -1 when the connection broke or nothing came in wait_ms.
// A command's frame says its command and tag, and its next two numbers where it has them (a REQUEST's channel and bytes).
static long audio_stream_frame(struct ctl *c, long wait_ms, unsigned long *command, unsigned long *tag, unsigned long *first, unsigned long *second)
{
        unsigned char *frame = c->frame;
        unsigned long size, channel;
        *command = *tag = *first = *second = CTL_NONE;
        if (c->transport.receive(c->transport.context, frame, 20, wait_ms) < 0)
                return -1;
        size = (unsigned long)aw_be32(frame), channel = (unsigned long)aw_be32(frame + 4);
        if (size > CTL_FRAME || (size && c->transport.receive(c->transport.context, frame + 20, (long)size, wait_ms) < 0))
                return -1;
        if (channel == CTL_NONE && size >= 10 && frame[20] == 'L' && frame[25] == 'L')
        {
                *command = (unsigned long)aw_be32(frame + 21), *tag = (unsigned long)aw_be32(frame + 26);
                if (size >= 15 && frame[30] == 'L')
                        *first = (unsigned long)aw_be32(frame + 31);
                if (size >= 20 && frame[35] == 'L')
                        *second = (unsigned long)aw_be32(frame + 36);
        }
        return (long)size;
}

// A command on the stream and its answer, the server's REQUESTs read past while it is played out (a drain's second).
static b32 audio_stream_command(struct ctl *c, unsigned long command, unsigned long channel)
{
        struct wire_w w;
        unsigned long got, tag, first, second, mine;
        ctl_begin(c, &w, command);
        wire_w_u32(&w, channel);
        mine = c->tag;
        aw_put_be32(c->frame, (aw_u32)w.len);
        aw_put_be32(c->frame + 4, (aw_u32)CTL_NONE);
        aw_put_be32(c->frame + 8, 0), aw_put_be32(c->frame + 12, 0), aw_put_be32(c->frame + 16, 0);
        if (c->transport.send(c->transport.context, c->frame, 20 + w.len, AUDIO_STREAM_WAIT_MS) < 0)
                return 0;
        for (;;)
        {
                if (audio_stream_frame(c, AUDIO_STREAM_WAIT_MS, &got, &tag, &first, &second) < 0)
                        return 0;
                if (tag == mine && (got == CTL_COMMAND_REPLY || got == CTL_COMMAND_ERROR))
                        return got == CTL_COMMAND_REPLY;
        }
}

b32 audio_play_stream(const char *name, long rate, long (*fill)(void *context, short *into, long frames), void *context)
{
        static struct ctl c;
        static unsigned char frame[20 + 65536];
        unsigned long channel, missing = 0, command, tag, asked_on, asked;
        long credit, got = 0;

        audio_service.socket_path = AUDIO_SOCKET;
        c.timeout_ms = 4000;
        if (ctl_connect(&c, audio_service.socket_path) < 0)
        {
                string_format(log, "audio: no sound server answers on %s: nothing can be heard. Start it with the desktop, or `moonwater audio server on`.\n", audio_service.socket_path);
                log_flush();
                return 1;
        }
        if (!audio_stream_open(&c, name, "music", rate, &channel, &missing))
        {
                ctl_disconnect(&c);
                return 1;
        }
        credit = (long)(missing - missing % 4);
        for (;;)
        {
                long frames;
                // Until the server asks for a frame's bytes at least, its frames are read: a REQUEST of this stream's is what it asks.
                while (credit < 4)
                {
                        if (audio_stream_frame(&c, AUDIO_STREAM_WAIT_MS, &command, &tag, &asked_on, &asked) < 0)
                        {
                                string_format(log, "audio: the sound server stopped asking for %s (the connection broke, or nothing came for %p seconds).\n", name,
                                              (positive)(AUDIO_STREAM_WAIT_MS / 1000));
                                log_flush();
                                ctl_disconnect(&c);
                                return 1;
                        }
                        if (command == AUDIO_COMMAND_REQUEST && asked_on == channel && asked != CTL_NONE)
                                credit += (long)(asked - asked % 4);
                }
                frames = credit / 4 < (long)(65536 / 4) ? credit / 4 : (long)(65536 / 4);
                got = fill(context, (short *)(frame + 20), frames);
                if (got <= 0)
                        break;
                aw_put_be32(frame, (aw_u32)(got * 4));
                aw_put_be32(frame + 4, (aw_u32)channel);
                aw_put_be32(frame + 8, 0), aw_put_be32(frame + 12, 0), aw_put_be32(frame + 16, 0);
                if (c.transport.send(c.transport.context, frame, 20 + got * 4, AUDIO_STREAM_WAIT_MS) < 0)
                {
                        string_format(log, "audio: the connection to the sound server broke while %s played.\n", name);
                        log_flush();
                        ctl_disconnect(&c);
                        return 1;
                }
                credit -= got * 4;
        }
        // What was sent is played out (drained), then the stream is let go.
        audio_stream_command(&c, 12, channel);
        audio_stream_command(&c, 4, channel);
        ctl_disconnect(&c);
        return got < 0;
}

// `moonwater audio test`: the tone, to the server at its own socket and page.
b32 audio_test_run(void)
{
        audio_service.socket_path = AUDIO_SOCKET;
        audio_service.page_path = AUDIO_STATE_PATH;
        return audio_test();
}

/*
        The loop's memory is locked (mlockall, current and future pages), so no page is faulted in while the card is refilled: the
        mixing path touches only what is resident. The real-time priority is audio_start's. A refusal (a user with no memory
        limit to speak of) is logged and the loop is the same without the lock.

        Locked as each page is first touched (MCL_ONFAULT), not populated whole: the server maps the window table to say its
        issues on the board (windows_board_map), and that table is sparse, as large as every window could draw (21.8 TB with
        its 1,048,576 rows). Locked whole at its mapping, every page of it was faulted in, until the machine ran out: the OOM
        killer took the sound server, the compositor, the terminal and the shells within twenty seconds of a boot.
*/
static void audio_lock_memory(void)
{
        long locked = audio_call(syscall(mlockall), 1 | 2 | 4, 0, 0, 0, 0, 0); // MCL_CURRENT | MCL_FUTURE | MCL_ONFAULT

        if (locked != 0)
                audio_say("memory is not locked, error", locked);
}

/*
        Whether the person shares what plays with the programs of uid (a share of a screen or a Scene with its sound, picked in the share
        app, and live): the table's casts, from the compositor's own table only (windows_board_trusted). 0 with no desktop.
*/
static int audio_host_shared(void *context, unsigned int uid)
{
        (void)context;
#ifdef AUDIO_BOARD
        struct windows *table = windows_board_trusted();

        for (unsigned int at = 0; table && at < WINDOWS_CASTS; at++)
                if (__atomic_load_n(&table->casts[at].state, __ATOMIC_ACQUIRE) == WINDOWS_CAST_LIVE && table->casts[at].sound &&
                    table->casts[at].uid == uid)
                        return 1;
#else
        (void)uid;
#endif
        return 0;
}

static void audio_start(void)
{
        struct pulse_host host = {0};
        unsigned long long param = 45;
        char directory[2][24] = {AUDIO_RUN_DIRECTORY, AUDIO_PULSE_DIRECTORY};

        host.alloc = audio_host_alloc;
        host.release = audio_host_release;
        host.now = audio_host_now;
        host.latency = audio_host_latency;
        host.shared = audio_host_shared;
        host.real = audio_host_real;
        host.recall = audio_host_recall;
        host.remember = audio_host_remember;
        host.changed = audio_host_changed;
        host.routed = audio_host_routed;
        pulse_open(&audio_service.pulse, &host);
        audio_slots_fit();
        audio_service.sink = -1;
        // The server's own scheduling: real time at the lowest priority, when allowed.
        if (audio_call(syscall(sched_setscheduler), 0, 1, (positive)&param, 0, 0, 0) < 0)
                audio_say_text("no real-time priority, playing at the ordinary one", "");
        audio_service.signals = audio_signals();
        audio_service.wake[0] = audio_service.wake[1] = -1;
        audio_call(syscall(pipe2), (positive)audio_service.wake, 0x800 | 0x80000, 0, 0, 0, 0); // O_NONBLOCK | O_CLOEXEC
        // A client that has gone is an error of the write, not a signal that ends the server.
        system_signal_install(13, 1, 0, 0, null);
        for (int i = 0; i < 2; i++)
                audio_call(syscall(mkdirat), (positive)AT_FDCWD, (positive)directory[i], 0755, 0, 0, 0);
}

static void audio_listen(void)
{
        unsigned char address[110];
        long length = 0, got, old_mask, bound;

        memory_zero(address, sizeof address);
        address[0] = 1; // AF_UNIX
        while (audio_service.socket_path[length] && length < 100)
        {
                address[2 + length] = (unsigned char)audio_service.socket_path[length];
                length++;
        }
        // A path that does not fit sun_path is not cut short: the socket would be bound under a name the server did not ask for.
        if (audio_service.socket_path[length])
        {
                audio_say_text("the socket path is too long", audio_service.socket_path);
                return;
        }
        audio_call(syscall(unlinkat), (positive)AT_FDCWD, (positive)audio_service.socket_path, 0, 0, 0, 0);
        got = audio_call(syscall(socket), 1, 1 | 0x800 | 0x80000, 0, 0, 0, 0);
        if (got < 0)
                return;
        // Set the socket mode atomically at bind() via umask instead of a post-bind fchmodat() symlink race.
        old_mask = audio_call(syscall(umask), 0111, 0, 0, 0, 0, 0);
        bound = audio_call(syscall(bind), (positive)got, (positive)address, (positive)(2 + length + 1), 0, 0, 0);
        audio_call(syscall(umask), (positive)old_mask, 0, 0, 0, 0, 0);
        if (bound < 0 || audio_call(syscall(listen), (positive)got, AUDIO_BACKLOG, 0, 0, 0, 0) < 0)
        {
                system_close((int)got);
                audio_say_text("cannot listen on", audio_service.socket_path);
                return;
        }
        audio_service.listen = (int)got;
}

/* ---- the settings directory is watched: the look happens when a file of theirs is moved or written, not every half second ---- */

// The directory's events: 1 when one names a settings file (audio.*), or when the queue overflowed (then every file is looked at).
static int audio_notify_drain(void)
{
        static unsigned char buffer[4096];
        int hit = 0;

        for (;;)
        {
                long got = audio_call(syscall(read), (positive)audio_service.notify, (positive)buffer, sizeof(buffer), 0, 0, 0);

                if (got <= 0)
                        break; // EAGAIN: nothing more is queued
                for (long at = 0; at + 16 <= got;)
                {
                        unsigned int mask = 0, length = 0;
                        int wd = 0;
                        long next;

                        memory_copy(&wd, buffer + at, 4);
                        memory_copy(&mask, buffer + at + 4, 4);
                        memory_copy(&length, buffer + at + 12, 4);
                        if (length > (unsigned int)(got - at - 16))
                                break;
                        next = at + 16 + (long)length;
                        if (mask & 0x4000) // IN_Q_OVERFLOW
                                hit |= 3;
                        else if (wd == audio_service.snd_wd && audio_service.snd_wd >= 0)
                                hit |= 2; // a device node came or went: the cards are looked at
                        else if (length >= 6 && memory_compare(buffer + at + 16, "audio.", 6) == 0)
                                hit |= 1;
                        at = next;
                }
        }
        return hit;
}

// The watch on the settings directory: files moved in or written or removed (inotify, IN_NONBLOCK | IN_CLOEXEC). Refused, it is -1 and the
// loop looks at the settings every half second as it did before.
static void audio_notify_open(const char *directory)
{
        long fd = audio_call(syscall(inotify_init1), 0x800 | 0x80000, 0, 0, 0, 0, 0);
        unsigned long mask = 0x8 | 0x40 | 0x80 | 0x100 | 0x200; // IN_CLOSE_WRITE, IN_MOVED_FROM, IN_MOVED_TO, IN_CREATE, IN_DELETE
        long snd;

        audio_service.snd_wd = -1;
        if (fd < 0)
                return;
        if (audio_call(syscall(inotify_add_watch), (positive)fd, (positive)directory, mask, 0, 0, 0) < 0)
        {
                system_close((int)fd);
                return;
        }
        // The device nodes too, for a node that comes or goes (IN_CREATE, IN_DELETE) and nothing else: the server opens and closes
        // these nodes itself to look at the cards, and a close of a node written to is IN_CLOSE_WRITE, which made every look
        // another look (the loop never slept). An open and a close are not events here.
        snd = audio_call(syscall(inotify_add_watch), (positive)fd, (positive)"/dev/snd", 0x100 | 0x200, 0, 0, 0);
        if (snd >= 0)
                audio_service.snd_wd = (int)snd;
        audio_service.notify = (int)fd;
}

/* ---- the output's power: released after five seconds with no stream playing and no program recording (PulseAudio's suspend on idle).
        Playing is a stream that is made and not corked, or a program that records; a corked stream is not running, as in PulseAudio.
        Suspended, the card is closed (or the clock's timer stopped), the loop sleeps on its descriptors alone, and the first stream
        that plays opens the output again. ---- */
enum { AUDIO_POWER_KEEP, AUDIO_POWER_SUSPEND, AUDIO_POWER_RESUME };

// A stream plays or a program records: the output is wanted.
static int audio_playing_now(void)
{
        struct pulse *p = &audio_service.pulse;

        if (p->records_made != p->records_freed || audio_service.graph_keeps)
                return 1;
        if (p->streams_made == p->streams_freed)
                return 0;
        for (long i = 0; i < audio_service.pulse.stream_slots && i < audio_service.slots; i++)
                if (p->stream[i].used && !p->stream[i].dying && !p->stream[i].corked)
                        return 1;
        return 0;
}

// What the output should do: a stream that plays resumes a suspended one, and an output idle for five seconds is suspended. Pure of the
// card: the apply below does the work.
static int audio_power_decide(positive now, int busy)
{
        if (busy)
        {
                audio_service.idle_since = 0;
                return audio_service.suspended ? AUDIO_POWER_RESUME : AUDIO_POWER_KEEP;
        }
        if (!audio_service.idle_since)
                audio_service.idle_since = now;
        if (!audio_service.suspended && now - audio_service.idle_since >= AUDIO_SUSPEND_NS)
                return AUDIO_POWER_SUSPEND;
        return AUDIO_POWER_KEEP;
}

static void audio_power_apply(int action)
{
        if (action == AUDIO_POWER_SUSPEND)
        {
                if (audio_service.pcm.fd >= 0)
                {
                        audio_pcm_close(&audio_service.pcm);
                        audio_set_card_bits(0);
                        audio_service.pcm.fd = -1;
                }
                audio_timer_stop();
                audio_service.suspended = 1;
                audio_service.asked = audio_service.default_rate; // nothing asks for a rate now: the next stream that plays asks again
                audio_service.asked_low = 0;
                audio_service.stats.due = 0;
                string_format(log, "audio: no stream for five seconds: the output is suspended, and the card is released\n");
                log_flush();
                audio_page_write();
        }
        else if (action == AUDIO_POWER_RESUME)
        {
                positive began = clock_monotonic_nanoseconds();

                audio_service.suspended = 0;
                audio_service.resume_at = began;
                audio_service.resume_frames = audio_service.frames_played;
                audio_service.stats.due = 0;
                // The card, or the clock, at the rate and periods the stream asked for; the sink follows (audio_output_open does both).
                audio_output_open(audio_service.asked, audio_service.asked_low);
                string_format(log, "audio: a stream plays: the output resumes\n");
                log_flush();
                audio_page_write();
        }
}

// The first sound after a resume, said in the log: from the resume to the first frames the output took (the open, the prepare and the
// first fill of the card, or the clock's first tick).
static void audio_resume_said(void)
{
        if (audio_service.resume_at && audio_service.frames_played > audio_service.resume_frames)
        {
                positive took = clock_monotonic_nanoseconds() - audio_service.resume_at;

                string_format(log, "audio: the first sound after the resume: %p us (%s)\n", (positive)(took / 1000),
                              audio_service.pcm.fd >= 0 ? "a card" : "the clock");
                log_flush();
                audio_service.resume_at = 0;
        }
}

b32 audio_main()
{
        positive rate = 48000;
        int running = 1;

        claim_standard_descriptors();
        audio_service.listen = audio_service.signals = audio_service.timer = audio_service.file = -1;
        audio_service.notify = audio_service.page_fd = -1;
        audio_service.card = audio_service.device = -1;
        audio_service.applied_in_volume = AUDIO_VOLUME_NORM;
        audio_service.applied_capture = 1;
        audio_service.socket_path = AUDIO_SOCKET;
        audio_service.settings = AUDIO_SETTINGS;
        audio_service.page_path = AUDIO_STATE_PATH;
        for (positive at = 1; at < program_argument_count(); at++)
        {
                static const struct
                {
                        string_address name;
                        p8 kind, needs_arg;
                } audio_opts[] = {
                    {(string_address) "-S", 1, 1}, {(string_address) "-C", 2, 1}, {(string_address) "-P", 3, 1},
                    {(string_address) "-o", 4, 1}, {(string_address) "-r", 5, 1}, {(string_address) "-d", 6, 1},
                    {(string_address) "-n", 7, 0}, {(string_address) "-M", 8, 0}, {(string_address) "-t", 9, 0},
                };
                string_address option = program_argument(at);
#ifdef STANDARD_MODERN_C_LIBRARY_COMMON
                positive idx = string_table_lookup(option, audio_opts);
#else
                positive idx = 0;

                while (idx < sizeof(audio_opts) / sizeof(audio_opts[0]) && !string_equals(option, audio_opts[idx].name))
                        idx++;
#endif
                if (idx >= sizeof(audio_opts) / sizeof(audio_opts[0]))
                        continue;
                if (audio_opts[idx].needs_arg && at + 1 >= program_argument_count())
                        continue;
                switch (audio_opts[idx].kind)
                {
                case 1:
                        audio_service.socket_path = (const char *)program_argument(++at);
                        break;
                case 2:
                        audio_service.settings = (const char *)program_argument(++at);
                        break;
                case 3:
                        audio_service.page_path = (const char *)program_argument(++at);
                        break;
                case 4:
                        if (audio_service.file >= 0)
                                system_close(audio_service.file);
                        audio_service.file = (int)audio_call(syscall(openat), (positive)AT_FDCWD, (positive)program_argument(++at),
                                                             O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0644, 0, 0);
                        if (audio_service.file < 0)
                                audio_say("the output file could not be opened, error", audio_service.file);
                        break;
                case 5:
                        rate = audio_number(program_argument(++at), 48000);
                        break;
                case 6:
                {
                        string_address spec = program_argument(++at);

                        audio_service.card = (long)audio_number(spec, 0);
                        for (; *spec && *spec != ':'; spec++)
                                ;
                        audio_service.device = *spec == ':' ? (long)audio_number(spec + 1, 0) : -1;
                        break;
                }
                case 7:
                        audio_service.no_card = 1;
                        break;
                case 8:
                        audio_service.leave_mixer = 1;
                        break;
                case 9:
                        audio_service.test = 1;
                        break;
                }
        }
        if (rate < 8000 || rate > 384000)
                rate = 48000;
        if (audio_service.test)
                return audio_test();
        audio_lock_memory();
        audio_start();
        audio_listen();
        audio_notify_open(audio_service.settings);
        if (audio_service.listen < 0 || audio_service.signals < 0)
                return 1;
        audio_settings_read(1); // the person's choice of card first, so it is the one opened
        audio_service.default_rate = audio_service.asked = (long)rate;
        audio_service.period = AUDIO_PERIOD;
        audio_output_open(audio_service.asked, 0);
        audio_settings_read(1); // and the volume and the mute, now that there is a sink to put them on
        audio_inputs_pass(1);   // the capture devices, and which of them is the default
        audio_apps_load();
        audio_page_open();
        audio_service.started_at = clock_monotonic_nanoseconds();
        string_format(log, "audio: serving %s, sink %s at %p Hz\n", audio_service.socket_path, audio_service.pulse.sink[audio_service.sink].name,
                      (positive)audio_service.rate);
        log_flush();

        while (running)
        {
                struct audio_poll *wanted;
                long *owner;
                unsigned int count = 0;
                int remote_count, remote_at;
                if (audio_service.live_dirty) // a client that came in the last pass is polled from here on (as the slots were: a newer one waits for the next pass)
                        audio_live_relist();
                remote_count = audio_remote_poll(0, 0);
                audio_poll_fit(6 + audio_service.input_room + remote_count + audio_service.live_count + audio_ucm_watch_count());
                wanted = audio_service.wanted;
                owner = audio_service.owner;
                positive now;
                long awaited, wait[2] = {0, audio_busy() ? 16000000 : 250000000};
                int forever = 0;

                if (audio_service.suspended && audio_service.notify >= 0)
                {
                        if (audio_service.dirty && audio_service.dirty_since)
                        {
                                positive at = clock_monotonic_nanoseconds(), due = audio_service.dirty_since + AUDIO_SAVE_NS;
                                positive rem = due > at ? due - at : (audio_save.running ? 10000000ull : 0);

                                wait[0] = (long)(rem / 1000000000ull);
                                wait[1] = (long)(rem % 1000000000ull);
                        }
                        else
                                forever = 1; // the poll sleeps until a descriptor is ready
                }

                // The card (or the clock) is first in the list and so first in the pass: whatever the clients have sent waits behind the sound.
                if (audio_service.pcm.fd >= 0)
                {
                        wanted[count] = (struct audio_poll){audio_service.pcm.fd, AUDIO_POLLOUT, 0};
                        owner[count++] = -3;
                }
                else if (audio_service.timer >= 0)
                {
                        wanted[count] = (struct audio_poll){audio_service.timer, AUDIO_POLLIN, 0};
                        owner[count++] = -4;
                }
                // A microphone that is listened to is next: what it has is as late as it is made to wait.
                for (long k = 0; k < audio_service.input_room; k++)
                        if (audio_service.input[k].used && audio_service.input[k].pcm.fd >= 0)
                        {
                                wanted[count] = (struct audio_poll){audio_service.input[k].pcm.fd, AUDIO_POLLIN, 0};
                                owner[count++] = -10 - k;
                        }
                wanted[count] = (struct audio_poll){audio_service.signals, AUDIO_POLLIN, 0};
                owner[count++] = -1;
                // The jacks of a routed card (ucm.c): a change of one is a look at the cards, which picks the output again.
                for (long k = 0, watches = audio_ucm_watch_count(); k < watches; k++)
                {
                        wanted[count] = (struct audio_poll){audio_ucm_watch_fd(k), AUDIO_POLLIN, 0};
                        owner[count++] = -8;
                }
                if (audio_service.job.running && audio_service.wake[0] >= 0)
                {
                        wanted[count] = (struct audio_poll){audio_service.wake[0], AUDIO_POLLIN, 0};
                        owner[count++] = -5;
                }
                if (audio_service.notify >= 0)
                {
                        wanted[count] = (struct audio_poll){audio_service.notify, AUDIO_POLLIN, 0};
                        owner[count++] = -7;
                }
                // Waterlink's descriptors (remote.c), together, as many as it said it has.
                remote_at = (int)count;
                remote_count = audio_remote_poll(wanted + count, remote_count);
                remote_count = remote_count < 0 ? 0 : remote_count;
                for (int k = 0; k < remote_count; k++)
                        owner[count++] = -6;
                wanted[count] = (struct audio_poll){audio_service.listen, AUDIO_POLLIN, 0};
                owner[count++] = -2;
                for (int k = 0; k < audio_service.live_count; k++)
                {
                        long slot = audio_service.live[k];

                        if (audio_service.fd[slot] >= 0)
                        {
                                wanted[count] = (struct audio_poll){audio_service.fd[slot], (short)(AUDIO_POLLIN | (pulse_client_pending(&audio_service.pulse, slot) ? AUDIO_POLLOUT : 0)), 0};
                                owner[count++] = slot;
                        }
                }
                awaited = audio_call(syscall(ppoll), (positive)wanted, count, (positive)(forever ? 0 : wait), 0, 0, 0);
                now = clock_monotonic_nanoseconds();
                audio_service.budget = 4 * AUDIO_READ;
                if (awaited >= 0)
                        for (unsigned int at = 0; at < count; at++)
                        {
                                if (!wanted[at].returned)
                                        continue;
                                if (owner[at] == -1)
                                {
                                        unsigned char info[128];

                                        // SIGUSR1 (10) says the numbers and goes on; the others end it.
                                        if (audio_call(syscall(read), (positive)audio_service.signals, (positive)info, sizeof(info), 0, 0, 0) >= 4 && info[0] == 10)
                                                audio_stats_say("numbers");
                                        else
                                                running = 0;
                                }
                                else if (owner[at] == -2)
                                        audio_accept();
                                else if (owner[at] == -3)
                                        audio_card_pass();
                                else if (owner[at] == -4)
                                        audio_clock_pass();
                                else if (owner[at] == -5)
                                        audio_job_finish();
                                else if (owner[at] == -7)
                                {
                                        int hit = audio_notify_drain();

                                        audio_service.settings_due |= (hit & 1) != 0;
                                        audio_service.devices_due |= (hit & 2) != 0;
                                }
                                else if (owner[at] == -8)
                                        audio_service.devices_due |= audio_ucm_events() != 0;
                                else if (owner[at] == -6)
                                        continue; // Waterlink's, given to it together below
                                else if (owner[at] <= -10)
                                        audio_capture_pass((int)(-10 - owner[at]));
                                else if (audio_service.fd[owner[at]] >= 0)
                                {
                                        long slot = owner[at];

                                        if (!audio_service.pulse.client[slot] ||
                                            ((wanted[at].returned & (AUDIO_POLLIN | AUDIO_POLLHUP | AUDIO_POLLERR)) && !audio_client_read(slot)))
                                                audio_client_drop(slot);
                                }
                        }
                if (awaited >= 0 && remote_count)
                        audio_remote_ready(wanted + remote_at, remote_count, now);
                // A stream that begins while nothing plays picks the output's rate (passed through when the card takes it) and its
                // periods (low-latency for a short buffer); then the output follows the streams: one that plays resumes it, and none
                // for five seconds suspends it.
                {
                        int low = 0;
                        long playing = audio_playing_stream(audio_service.played_rate ? 0 : &low);

                        if (playing && !audio_service.played_rate)
                        {
                                int game = !low && audio_game_now() && !audio_service.game_backed;

                                audio_rate_choose(playing, low || game);
                                audio_service.game_forced = game;
                        }
                        audio_service.played_rate = playing;
                }
                audio_game_pass(now);
                audio_power_apply(audio_power_decide(now, audio_playing_now()));
                audio_resume_said();
                // Whatever the pass queued is sent, the drains are answered, and a client that never says who it is, or never reads, is dropped.
                pulse_tick(&audio_service.pulse);
                // The graph built again when a node came or went: a stream (one that faded out too), a device of Waterlink's, the file.
                audio_remote_pass(now);
                {
                        unsigned long long sum = audio_remote_sum();

                        if (sum != audio_service.remote_sum)
                                audio_service.remote_sum = sum, audio_service.graph_dirty = 1;
                }
                if (audio_service.pulse.streams_freed != audio_service.streams_seen || audio_service.graph_dirty)
                        audio_graph_build();
                audio_inputs_run(now);
                audio_mirrors_pass(now);
                if (audio_service.live_dirty)
                        audio_live_relist();
                audio_clients_pass(now);
                // The page, the settings, the cards, and what a program changed that is kept.
                if (now - audio_service.state_at >= (audio_busy() ? AUDIO_STATE_NS : AUDIO_STATE_IDLE_NS))
                {
                        audio_service.state_at = now;
                        audio_page_write();
                }
                // A look when the directory said a settings file moved; with no watch, every half second.
                if (audio_service.settings_due || (audio_service.notify < 0 && now - audio_service.settings_at >= AUDIO_SETTINGS_NS))
                {
                        audio_service.settings_due = 0;
                        audio_service.settings_at = now;
                        audio_settings_read(0);
                }
                if (audio_service.devices_at == 1 || audio_service.devices_due || now - audio_service.devices_at >= AUDIO_DEVICES_NS)
                {
                        audio_service.devices_at = now;
                        audio_service.devices_due = 0;
                        audio_devices_pass();
                }
                audio_save_reap(0);
                if (audio_service.dirty && audio_service.dirty_since && !audio_save.running && now - audio_service.dirty_since >= AUDIO_SAVE_NS)
                {
                        audio_save.count = 0;
                        audio_save.used = 0;
                        audio_save.queuing = 1;
                        if (audio_service.dirty & 1)
                                audio_settings_write();
                        if (audio_service.dirty & 2)
                                audio_apps_save();
                        if (audio_service.dirty & 12)
                                audio_inputs_save(audio_service.dirty);
                        audio_save.queuing = 0;
                        audio_service.dirty = 0;
                        audio_service.dirty_since = 0;
                        if (audio_save.count > 0)
                        {
                                __atomic_store_n(&audio_save.done, 0, __ATOMIC_RELEASE);
                                audio_save.handle = thread_start(audio_save_entry, null);
                                if (audio_save.handle)
                                        audio_save.running = 1;
                                else
                                        for (int i = 0; i < audio_save.count; i++)
                                                audio_file_write_sync(audio_save.name[i], audio_save.data + audio_save.offset[i], audio_save.length[i]);
                        }
                }
                // A card that went is looked for again.
                if (audio_service.pcm.fd < 0 && !audio_service.no_card && !audio_service.suspended && audio_service.rescan_at && now >= audio_service.rescan_at)
                {
                        audio_service.rescan_at = now + AUDIO_RESCAN_NS;
                        if (audio_output_open(audio_service.asked, audio_service.asked_low))
                                audio_service.rescan_at = 0;
                }
        }
        for (long slot = 0; slot < audio_service.pulse.client_slots; slot++)
                if (audio_service.fd[slot] >= 0)
                        audio_client_drop(slot);
        audio_save_reap(1);
        if (audio_service.dirty & 1)
                audio_settings_write();
        if (audio_service.dirty & 2)
                audio_apps_save();
        if (audio_service.dirty & 12)
                audio_inputs_save(audio_service.dirty);
        if (audio_service.job.running)
        {
                thread_join(audio_service.job.handle);
                audio_service.job.running = 0;
                if (audio_service.job.kind == AUDIO_JOB_OPEN && audio_service.job.result == 0)
                        audio_pcm_close(&audio_service.job.pcm);
        }
        for (long k = 0; k < audio_service.input_room; k++)
                audio_input_close((int)k);
        if (audio_service.page)
                audio_call(syscall(munmap), (positive)audio_service.page, (positive)audio_service.page_bytes, 0, 0, 0, 0);
        if (audio_service.page_fd >= 0)
                system_close(audio_service.page_fd);
        audio_call(syscall(unlinkat), (positive)AT_FDCWD, (positive)audio_service.page_path, 0, 0, 0, 0);
        audio_pcm_close(&audio_service.pcm);
        audio_set_card_bits(0);
        for (long k = 0; k < audio_service.mirror_room; k++)
                if (audio_service.mirror[k].open)
                        audio_pcm_close(&audio_service.mirror[k].pcm);
        if (audio_service.file >= 0)
                system_close(audio_service.file);
        if (audio_service.notify >= 0)
                system_close(audio_service.notify);
        if (audio_service.timer >= 0)
                system_close(audio_service.timer);
        if (audio_service.signals >= 0)
                system_close(audio_service.signals);
        if (audio_service.wake[0] >= 0)
                system_close(audio_service.wake[0]);
        if (audio_service.wake[1] >= 0)
                system_close(audio_service.wake[1]);
        system_close(audio_service.listen);
        audio_call(syscall(unlinkat), (positive)AT_FDCWD, (positive)audio_service.socket_path, 0, 0, 0, 0);
        audio_stats_say("at the end");
        string_format(log, "audio: ended after %p frames, %p underruns\n", (positive)audio_service.frames_played, (positive)audio_service.pcm.xruns);
        log_flush();
        return 0;
}

#endif // MOONWATER_AUDIO_SERVICE
