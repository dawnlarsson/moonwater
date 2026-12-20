/*
        Input handling: report latency, DMA/EPP/CCD0 tuning, desktop key chords, tray volume/mic/notices,
        pointer motion/buttons/wheel/pad gestures, frame-ahead prediction, chips, touch, and reader thread.
*/

#define COMPOSITOR_INPUT_SCAN_ASM_IMPLEMENTATION
#if defined(__has_include)
# if __has_include("input_scan.asm.c")
#  include "input_scan.asm.c"
# elif __has_include("compositor/input_scan.asm.c")
#  include "compositor/input_scan.asm.c"
# else
#  include "src/canvas/compositor/input_scan.asm.c"
# endif
#else
# include "input_scan.asm.c"
#endif

_Static_assert(sizeof(struct compositor_input_event) == sizeof(struct inscan_event), "compositor_input_event != inscan_event size");
_Static_assert(INSCAN_OFFSET(struct compositor_input_event, seconds) == INSCAN_OFFSET(struct inscan_event, seconds) &&
               INSCAN_OFFSET(struct compositor_input_event, microseconds) == INSCAN_OFFSET(struct inscan_event, microseconds) &&
               INSCAN_OFFSET(struct compositor_input_event, type) == INSCAN_OFFSET(struct inscan_event, type) &&
               INSCAN_OFFSET(struct compositor_input_event, code) == INSCAN_OFFSET(struct inscan_event, code) &&
               INSCAN_OFFSET(struct compositor_input_event, value) == INSCAN_OFFSET(struct inscan_event, value),
               "compositor_input_event != inscan_event layout");
_Static_assert(sizeof(struct compositor_predict) == sizeof(struct inscan_predict), "compositor_predict != inscan_predict size");
_Static_assert(INSCAN_OFFSET(struct compositor_predict, x) == INSCAN_OFFSET(struct inscan_predict, x) &&
               INSCAN_OFFSET(struct compositor_predict, y) == INSCAN_OFFSET(struct inscan_predict, y) &&
               INSCAN_OFFSET(struct compositor_predict, when) == INSCAN_OFFSET(struct inscan_predict, when) &&
               INSCAN_OFFSET(struct compositor_predict, arrived) == INSCAN_OFFSET(struct inscan_predict, arrived) &&
               INSCAN_OFFSET(struct compositor_predict, count) == INSCAN_OFFSET(struct inscan_predict, count) &&
               INSCAN_OFFSET(struct compositor_predict, last) == INSCAN_OFFSET(struct inscan_predict, last) &&
               INSCAN_OFFSET(struct compositor_predict, lead_x) == INSCAN_OFFSET(struct inscan_predict, lead_x) &&
               INSCAN_OFFSET(struct compositor_predict, lead_y) == INSCAN_OFFSET(struct inscan_predict, lead_y),
               "compositor_predict != inscan_predict layout");
_Static_assert(INSCAN_OFFSET(struct compositor_device, wheel_streamed) == INSCAN_OFFSET(struct inscan_wheel_dev, wheel_streamed) &&
               INSCAN_OFFSET(struct compositor_device, wheel_run) == INSCAN_OFFSET(struct inscan_wheel_dev, wheel_run) &&
               INSCAN_OFFSET(struct compositor_device, wheel_at) == INSCAN_OFFSET(struct inscan_wheel_dev, wheel_at) &&
               INSCAN_OFFSET(struct compositor_device, wheel_stream_at) == INSCAN_OFFSET(struct inscan_wheel_dev, wheel_stream_at),
               "compositor_device != inscan_wheel_dev prefix layout");
_Static_assert(COMPOSITOR_PREDICT_HISTORY == INSCAN_PREDICT_HISTORY && COMPOSITOR_PREDICT_FX == INSCAN_PREDICT_FX &&
               COMPOSITOR_PREDICT_CAP == INSCAN_PREDICT_CAP && COMPOSITOR_PREDICT_WINDOW_NS == INSCAN_PREDICT_WINDOW_NS &&
               COMPOSITOR_PREDICT_SPAN_NS == INSCAN_PREDICT_SPAN_NS &&
               COMPOSITOR_PREDICT_STRAIGHT_LO == INSCAN_PREDICT_STRAIGHT_LO &&
               COMPOSITOR_PREDICT_STRAIGHT_SPAN == INSCAN_PREDICT_STRAIGHT_SPAN &&
               COMPOSITOR_PREDICT_STILL_LO == INSCAN_PREDICT_STILL_LO &&
               COMPOSITOR_PREDICT_STILL_HI == INSCAN_PREDICT_STILL_HI &&
               UI_HAND_GAP_NS == INSCAN_HAND_GAP_NS && COMPOSITOR_WHEEL_MEMORY_NS == INSCAN_WHEEL_MEMORY_NS &&
               COMPOSITOR_WHEEL_STREAMS == INSCAN_WHEEL_STREAMS && COMPOSITOR_GAIN_BASE == INSCAN_GAIN_BASE &&
               COMPOSITOR_STREAM_HIST == INSCAN_STREAM_HIST && COMPOSITOR_GAIN_TURN == INSCAN_GAIN_TURN,
               "compositor input_scan constants mismatch");

static void compositor_latency(unsigned int which, positive reported, positive now)
{
        positive took = reported && now > reported ? now - reported : 0;

        compositor.latency[which].count++;
        compositor.latency[which].total += took;
        if (took > compositor.latency[which].worst)
                compositor.latency[which].worst = took;
}

static inline INLINE CONST long long compositor_abs64(long long v) { return v < 0 ? -v : v; }
static inline INLINE CONST long long compositor_clamp64(long long v, long long lo, long long hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline INLINE PURE int compositor_in_row(int row, int x, int y)
{
        return x >= compositor.x[row] && x < compositor.x[row] + (int)compositor.w[row] &&
               y >= compositor.y[row] && y < compositor.y[row] + (int)compositor.h[row];
}

static int compositor_qos_keep(int input, int game); // below: the wakeup latency held for an input or a game
static void compositor_access_let_go(void);      // access.c: a mouse, a pen or a touch moved the pointer, not a controller
// access.c's aids of the keys and the pointer: the kind of hand that acted last, a key while a feature of the keys is on, the pointer moved
// while dwell is on. The word is 1 while a feature of the keys is on: then every key is the loop's (the reader sends none to a client), and
// the loop's goes through compositor_access_key. The loop writes it, the reader reads it with one relaxed load of a key's report.
static void compositor_access_seen(unsigned int modality);
static void compositor_access_key(unsigned int at, unsigned int code, int value, positive now);
static void compositor_access_dwell_moved(void);
static __attribute__((aligned(64))) unsigned int compositor_access_gate;
static unsigned int compositor_access_dwells; // the loop's: dwell is on

static void compositor_hold_touch(positive now)
{
        compositor.hold_until = now + UI_HOLD_NS;
        if (compositor.hold >= 0 || compositor.holds == ~0ul)
                return;
        if (!compositor_qos_keep(1, compositor.game >= 0))
                { compositor.holds = ~0ul; return; }
        compositor.hold = 1;
        compositor.holds++;
}

static void compositor_hold_drop(positive now)
{
        if (compositor.hold >= 0 && now >= compositor.hold_until)
                compositor.hold = -1, compositor_qos_keep(0, compositor.game >= 0);
}

static int compositor_write_sysfs(const char *path, const void *data, unsigned long len)
{
        long fd = system_open_at(AT_FDCWD, (string_address)path, O_WRONLY | O_TRUNC | O_CLOEXEC); // as a shell's > (a file of the checks' trees is cut)

        if (fd < 0)
                return 0;
        system_write_once((int)fd, data, len);
        system_close((int)fd);
        return 1;
}

static struct
{
        int ready, multi, has_bg;
        unsigned long ccd0[2], ccd1[2];
        char ccd0_hex[17];
} compositor_ccd;

static int compositor_cpu_list_mask(const char *path, unsigned long mask[2])
{
        char list[64];
        const char *p = list;

        mask[0] = mask[1] = 0;
        compositor_word(path, list, sizeof(list));
        while (*p)
        {
                unsigned int lo = 0, hi = 0;

                while (*p >= '0' && *p <= '9')
                        lo = lo * 10 + (unsigned int)(*p++ - '0');
                hi = lo;
                if (*p == '-')
                {
                        p++, hi = 0;
                        while (*p >= '0' && *p <= '9')
                                hi = hi * 10 + (unsigned int)(*p++ - '0');
                }
                for (unsigned int c = lo; c <= hi && c < 128; c++)
                        mask[c >> 6] |= 1ul << (c & 63);
                if (*p == ',')
                        p++;
                else
                        break;
        }
        return (mask[0] | mask[1]) != 0;
}

static void compositor_ccd_init(void)
{
        char l3[64], pkg_str[64];
        unsigned long pkg[2] = {0, 0};

        if (compositor_ccd.ready)
                return;
        compositor_ccd.ready = 1;
        compositor_word("/sys/devices/system/cpu/cpu0/cache/index3/shared_cpu_list", l3, sizeof(l3));
        compositor_word("/sys/devices/system/cpu/cpu0/topology/package_cpus_list", pkg_str, sizeof(pkg_str));
        compositor_ccd.multi = l3[0] && pkg_str[0] && !string_equals((string_address)l3, (string_address)pkg_str);
        if (!compositor_ccd.multi)
                return;
        if (!compositor_cpu_list_mask("/sys/devices/system/cpu/cpu0/cache/index3/shared_cpu_list", compositor_ccd.ccd0))
        {
                compositor_ccd.multi = 0;
                return;
        }
        if (compositor_cpu_list_mask("/sys/devices/system/cpu/cpu0/topology/package_cpus_list", pkg))
        {
                compositor_ccd.ccd1[0] = pkg[0] & ~compositor_ccd.ccd0[0];
                compositor_ccd.ccd1[1] = pkg[1] & ~compositor_ccd.ccd0[1];
                compositor_ccd.has_bg = (compositor_ccd.ccd1[0] | compositor_ccd.ccd1[1]) != 0;
        }
        {
                static const char hex[] = "0123456789abcdef";
                unsigned long lo = compositor_ccd.ccd0[0];

                for (int i = 7; i >= 0; i--)
                        compositor_ccd.ccd0_hex[7 - i] = hex[(lo >> (i * 4)) & 15u];
                compositor_ccd.ccd0_hex[8] = 0;
        }
}

static int compositor_multi_ccd(void)
{
        compositor_ccd_init();
        return compositor_ccd.multi;
}

static int compositor_ccd0_mask(unsigned long mask[2])
{
        compositor_ccd_init();
        if (!compositor_ccd.multi)
                return 0;
        mask[0] = compositor_ccd.ccd0[0], mask[1] = compositor_ccd.ccd0[1];
        return 1;
}

static void compositor_pin_ccd0(void)
{
        compositor_ccd_init();
        if (compositor_ccd.multi)
                compositor_call(syscall(sched_setaffinity), 0, sizeof(compositor_ccd.ccd0), (positive)compositor_ccd.ccd0, 0, 0, 0);
}

// The input core: one CCD0 core takes the USB controllers' interrupts and the reader thread, and that core and its SMT sibling are the
// only ones held out of the deep C-states (resume latency 2 us: polling or C1). A report after a quiet spell then wakes one shallow core
// where it woke two (the interrupt's CPU and the reader's, each anywhere in CCD0 and each possibly in C3, 350 us declared), with a
// cross-core wake between them, and the rest of the machine may sleep. The game's threads are kept off it, so the reader at FIFO 50
// never preempts one. cpu0 is skipped: the loop and the boot's housekeeping start there. The hold is sysfs, so it outlives a
// compositor that dies, as the game mode's EPP does; the next start writes it again.
static struct
{
        int cpu, sibling;
        unsigned long mask[2];
        char hex[10];
} compositor_input_core = {-1, -1, {0, 0}, {0}};
static const char *compositor_qos_root = "/sys/devices/system/cpu"; // the CPUs' files (the checks' own tree in their place)

// A CPU's file under compositor_qos_root: cpuN/`leaf`.
static void compositor_cpu_path(char *path, unsigned int room, unsigned int cpu, const char *leaf)
{
        unsigned int at = 0;

        windows_buf_str(path, room, &at, compositor_qos_root), windows_buf_kv(path, room, &at, "/cpu", (long)cpu), windows_buf_str(path, room, &at, leaf);
}

// Taken once, by the display's start only (compositor_pin_irqs_ccd0; a headless compositor writes nothing of the machine's).
static void compositor_input_core_take(void)
{
        static const char digits[] = "0123456789abcdef";
        char path[96];
        unsigned long siblings[2];
        int cpu = -1, sibling = -1;

        if (compositor_input_core.cpu >= 0 || !compositor_multi_ccd())
                return;
        for (int c = 1; c < 32 && cpu < 0; c++)
                if (compositor_ccd.ccd0[0] >> c & 1)
                        cpu = c;
        if (cpu < 0)
                return;
        compositor_input_core.mask[0] = 1ul << cpu;
        for (int i = 7; i >= 0; i--)
                compositor_input_core.hex[7 - i] = digits[(compositor_input_core.mask[0] >> (i * 4)) & 15u];
        compositor_input_core.hex[8] = '\n', compositor_input_core.hex[9] = 0;
        compositor_cpu_path(path, sizeof path, (unsigned int)cpu, "/topology/thread_siblings_list");
        if (compositor_cpu_list_mask(path, siblings))
                for (int c = 0; c < 64 && sibling < 0; c++)
                        if (c != cpu && (siblings[0] >> c & 1) && (compositor_ccd.ccd0[0] >> c & 1))
                                sibling = c, compositor_input_core.mask[0] |= 1ul << c;
        for (unsigned int at = 0; at < 2; at++)
        {
                int c = at ? sibling : cpu;

                if (c < 0)
                        continue;
                compositor_cpu_path(path, sizeof path, (unsigned int)c, "/power/pm_qos_resume_latency_us");
                compositor_write_sysfs(path, "2\n", 2);
        }
        compositor_input_core.sibling = sibling, compositor_input_core.cpu = cpu;
}

// Where a game's threads go: CCD0, less the input core and its sibling (the reader at FIFO 50 never preempts one). 0 on a one-CCD machine.
static int compositor_game_mask(unsigned long mask[2])
{
        if (!compositor_ccd0_mask(mask))
                return 0;
        if (compositor_input_core.cpu >= 0 && (mask[0] & ~compositor_input_core.mask[0]))
                mask[0] &= ~compositor_input_core.mask[0];
        return 1;
}

/*
        Where game mode puts a game's threads (compositor_game_mask), in Wine's own words for the steam session: /run/moonwater/game-cpus holds
        COUNT:CPU,CPU,... (WINE_CPU_TOPOLOGY), so Wine, DXVK and the game size their pools by the CPUs they get. The session listed the whole
        first CCD, 16 CPUs on the box, where the threads got 14 (the input core and its sibling are kept out). Written at the display's start on
        a machine of two CCDs or more, none on one, where the threads go anywhere.
*/
#define COMPOSITOR_GAME_CPUS_FILE "/run/moonwater/game-cpus"
static const char *compositor_game_cpus_file = COMPOSITOR_GAME_CPUS_FILE;
static void compositor_game_cpus_note(void)
{
        unsigned long mask[2];
        char text[128 * 4 + 16], list[128 * 4];
        positive at = 0, count = 0, used = 0;
        bipolar handle;

        if (!compositor_game_mask(mask))
                return;
        for (unsigned int cpu = 0; cpu < 128; cpu++)
                if (mask[cpu >> 6] >> (cpu & 63) & 1)
                {
                        if (used)
                                list[used++] = ',';
                        used += positive_into_string((string_address)list + used, cpu), count++;
                }
        at = positive_into_string((string_address)text, count), text[at++] = ':';
        memory_copy(text + at, list, used), at += used, text[at++] = '\n';
        if ((handle = system_open_at_mode(AT_FDCWD, (string_address)compositor_game_cpus_file, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0644)) >= 0)
                system_write_once(handle, text, at), system_close(handle);
}

// The reader goes to the input core when the display's start took one, else to CCD0 as before.
static void compositor_pin_input_core(void)
{
        unsigned long one[2] = {0, 0};

        if (compositor_input_core.cpu < 0)
        {
                compositor_pin_ccd0();
                return;
        }
        one[0] = 1ul << compositor_input_core.cpu;
        compositor_call(syscall(sched_setaffinity), 0, sizeof(one), (positive)one, 0, 0, 0);
}

static void compositor_pin_irqs_ccd0(void)
{
        static char buf[65536];
        long fd, got = 0, n;

        if (!compositor_multi_ccd() || (fd = system_open_at(AT_FDCWD, (string_address) "/proc/interrupts", FILE_READ | O_CLOEXEC)) < 0)
                return;
        compositor_input_core_take(), compositor_game_cpus_note();
        // The loop (this thread, and each it starts from here on) off the input core, as a game's threads are: the reader at FIFO 50 never
        // preempts the loop there while the loop holds the direct lock (compositor_wl_flush), which the reader would spin on for nothing
        // for COMPOSITOR_WL_DIRECT_TRIES and then give its report to the loop all the same (input-path #7).
        {
                unsigned long mask[2];

                if (compositor_game_mask(mask))
                        compositor_call(syscall(sched_setaffinity), 0, sizeof(mask), (positive)mask, 0, 0, 0);
        }
        while (got < (long)sizeof(buf) - 1 &&
               (n = (long)compositor_call(syscall(read), (positive)fd, (positive)(buf + got), (positive)(sizeof(buf) - 1 - (unsigned long)got), 0, 0, 0)) > 0)
                got += n;
        system_close((int)fd);
        if (got <= 0)
                return;
        buf[got] = 0;
        for (long at = 0; at < got;)
        {
                char *nl = (char *)memory_first_of(buf + at, '\n', (positive)(got - at));
                long line = at, stop = nl ? nl - buf : got;
                char saved = buf[stop];

                at = stop + 1, buf[stop] = 0;
                if (string_find((string_address)buf + line, (string_address) "xhci_hcd") ||
                    string_find((string_address)buf + line, (string_address) "amdgpu"))
                {
                        long p = line + (long)string_span_of_set((string_address)buf + line, (string_address) " ");
                        positive used = 0, irq = string_digits((string_address)buf + p, &used);
                        char path[64], mask[10];

                        if (used > 0 && buf[p + (long)used] == ':' && irq > 0 && irq < 4096)
                        {
                                memory_copy(mask, compositor_input_core.cpu >= 0 && string_find((string_address)buf + line, (string_address) "xhci_hcd")
                                                      ? compositor_input_core.hex : compositor_ccd.ccd0_hex, 8);
                                mask[8] = '\n', mask[9] = 0;
                                windows_num_path(path, sizeof(path), "/proc/irq/", (unsigned int)irq, "/smp_affinity");
                                compositor_write_sysfs(path, mask, 9);
                        }
                }
                buf[stop] = saved;
        }
}

/*
        The wakeup latency held while a fullscreen game is up and for UI_HOLD_NS after an input: COMPOSITOR_QOS_HOLD_US on each CPU of the
        compositor's CCD (its loop, its reader, the input and card interrupts and the game are all pinned there; every CPU where there is one
        CCD), each CPU's own resume-latency QoS, and the rest of the machine idles as deep as it likes. It was /dev/cpu_dma_latency at 0, the whole
        machine's: every idle CPU of 32 spun in POLL for the whole game (75 W against 52-63 W on the box), the SMT siblings of the game's cores
        too. 20 us keeps C1 and C2 (18 us out) and forbids C3 (350 us), the one that matters at frame scale. The files keep their value after
        the compositor, so each is put back as it was at the start (a value of ours, left by a compositor that died holding it, as no limit);
        with no such files (a kernel without them) the whole machine's QoS is held at the same 20 us.
*/
#define COMPOSITOR_QOS_HOLD_US "20"
#define COMPOSITOR_QOS_CPUS 128
static struct
{
        int ready, count, held, global;      // the files found (count of them, open in fd), the hold written, and the fallback's fd (-1: none)
        int fd[COMPOSITOR_QOS_CPUS];
        unsigned char saved_length[COMPOSITOR_QOS_CPUS];
        char saved[COMPOSITOR_QOS_CPUS][12]; // each file's value at the start, put back when nothing holds
} compositor_qos = {.global = -1};

static void compositor_qos_open(void)
{
        unsigned long mask[2] = {~0ul, ~0ul};

        compositor_qos.ready = 1, compositor_qos.count = 0;
        compositor_ccd0_mask(mask); // one CCD: every CPU
        for (unsigned int cpu = 0; cpu < COMPOSITOR_QOS_CPUS && compositor_qos.count < COMPOSITOR_QOS_CPUS; cpu++)
        {
                char path[128];
                bipolar handle, got;
                int slot = compositor_qos.count;
                unsigned int limit = 0;

                if (!(mask[cpu >> 6] >> (cpu & 63) & 1))
                        continue;
                compositor_cpu_path(path, sizeof path, cpu, "/power/pm_qos_resume_latency_us");
                if ((handle = system_open_at(AT_FDCWD, (string_address)path, O_RDWR | O_CLOEXEC | O_NOFOLLOW)) < 0)
                        continue;
                got = system_read_once(handle, compositor_qos.saved[slot], sizeof compositor_qos.saved[slot] - 1);
                while (got > 0 && (compositor_qos.saved[slot][got - 1] == '\n' || compositor_qos.saved[slot][got - 1] == ' '))
                        got--;
                if (got <= 0 || (got == 2 && !memory_compare(compositor_qos.saved[slot], COMPOSITOR_QOS_HOLD_US, 2)))
                        compositor_qos.saved[slot][0] = '0', got = 1; // "0" is no limit (and "n/a" none at all)
                for (bipolar k = 0; k < got && compositor_qos.saved[slot][k] >= '0' && compositor_qos.saved[slot][k] <= '9'; k++)
                        limit = limit * 10 + (unsigned int)(compositor_qos.saved[slot][k] - '0');
                // A limit stricter than the hold's (the input core's 2 us, compositor_input_core_take; "n/a", none at all) is left as it is.
                if (compositor_qos.saved[slot][0] == 'n' || (limit && limit < 20))
                {
                        system_close(handle);
                        continue;
                }
                compositor_qos.saved_length[slot] = (unsigned char)got, compositor_qos.fd[slot] = (int)handle, compositor_qos.count++;
        }
}

// Hold for an input, for a game, both or neither: 0 where nothing can be held (no files and no /dev/cpu_dma_latency).
static int compositor_qos_keep(int input, int game)
{
        int want = input || game;

        if (!want && !compositor_qos.ready)
                return 1;
        if (!compositor_qos.ready)
                compositor_qos_open();
        if (want == compositor_qos.held)
                return compositor_qos.count || compositor_qos.global >= 0 || !want;
        for (int at = 0; at < compositor_qos.count; at++)
                compositor_call(syscall(pwrite64), (positive)compositor_qos.fd[at], (positive)(want ? COMPOSITOR_QOS_HOLD_US : compositor_qos.saved[at]),
                                want ? sizeof COMPOSITOR_QOS_HOLD_US - 1 : compositor_qos.saved_length[at], 0, 0, 0);
        if (!compositor_qos.count && want)
        {
                int us = 20;

                if ((compositor_qos.global = (int)system_open_at(AT_FDCWD, (string_address) "/dev/cpu_dma_latency", O_WRONLY | O_CLOEXEC | O_NOFOLLOW)) < 0)
                        return compositor_qos.global = -1, 0;
                system_write_once(compositor_qos.global, &us, sizeof us);
        }
        else if (!want && compositor_qos.global >= 0)
                system_close(compositor_qos.global), compositor_qos.global = -1;
        compositor_qos.held = want;
        return 1;
}

/*
        A game's threads: the EEVDF custom 100 us runtime slice, uclamp.min and the game's CCD; the background's window processes while it runs:
        uclamp.max and the other CCD. uclamp moves no clock under amd-pstate's active mode, where the CPU's firmware picks the clock from the
        energy preference, nor any thread where every core is the same size: on the box a busy loop ran at 5.13 GHz with uclamp.max 0 as with
        none (2026-11-23), so the CCDs' preferences do that work (compositor_game_epp). It is kept for machines whose cores differ in size,
        where it places a thread.
*/
#define COMPOSITOR_GAME_SLICE_NS 100000ull
#define COMPOSITOR_GAME_UCLAMP_MIN 512u
#define COMPOSITOR_BG_UCLAMP_MAX 256u
#define COMPOSITOR_SCHED_FLAG_UCLAMP_MIN 0x20ull
#define COMPOSITOR_SCHED_FLAG_UCLAMP_MAX 0x40ull
#define COMPOSITOR_GAME_SLICE_FILE "/run/moonwater/game-slice"
static b32 compositor_game_off;
struct compositor_sched_attr
{
        unsigned int size, policy;
        unsigned long long flags;
        int nice;
        unsigned int priority;
        unsigned long long runtime, deadline, period;
        unsigned int util_min, util_max;
};
_Static_assert(sizeof(struct compositor_sched_attr) == 56, "sched_attr: SCHED_ATTR_SIZE_VER1");

static unsigned int compositor_game_slice_of(unsigned int pid, unsigned long long slice)
{
        char path[40];
        p8 buffer[2048];
        bipolar handle, got;
        unsigned int asked = 0;
        unsigned long ccd_mask[2] = {0, 0}, all_mask[2] = {~0ul, ~0ul};
        int pin_ccd = compositor_game_mask(ccd_mask);

        windows_num_path(path, sizeof(path), "/proc/", pid, "/task");
        if ((handle = system_open_at(AT_FDCWD, (string_address)path, FILE_READ | O_DIRECTORY | O_CLOEXEC)) < 0)
                return 0;
        while ((got = system_call_3(syscall(getdents64), (positive)handle, (positive)buffer, sizeof(buffer))) > 0)
                for (bipolar at = 0; at < got;)
                {
                        string_address name = (string_address)(buffer + at + 19);
                        struct compositor_sched_attr attr = {0};
                        positive tid = 0;

                        at += memory_load_unaligned(p16, buffer + at + 16);
                        for (; *name >= '0' && *name <= '9'; name++)
                                tid = tid * 10 + (positive)(*name - '0');
                        if (!tid || *name || compositor_call(syscall(sched_getattr), tid, (positive)&attr, sizeof(attr), 0, 0, 0) != 0 ||
                            (attr.policy != 0 && attr.policy != 3) || (attr.runtime == COMPOSITOR_GAME_SLICE_NS) == !!slice)
                                continue;
                        attr.size = sizeof(attr), attr.runtime = slice;
                        attr.flags = COMPOSITOR_SCHED_FLAG_UCLAMP_MIN;
                        attr.util_min = slice ? COMPOSITOR_GAME_UCLAMP_MIN : 0;
                        if (compositor_call(syscall(sched_setattr), tid, (positive)&attr, 0, 0, 0, 0) != 0)
                        {
                                attr.flags = 0, attr.util_min = 0;
                                asked += compositor_call(syscall(sched_setattr), tid, (positive)&attr, 0, 0, 0, 0) == 0;
                        }
                        else
                                asked++;
                        if (pin_ccd)
                                compositor_call(syscall(sched_setaffinity), tid, sizeof(ccd_mask),
                                                (positive)(slice ? ccd_mask : all_mask), 0, 0, 0);
                }
        system_close(handle);
        return asked;
}

static void compositor_bg_throttle_of(unsigned int pid, int throttle)
{
        char path[40], comm[32];
        p8 buffer[2048];
        bipolar handle, got;
        unsigned long all_mask[2] = {~0ul, ~0ul};
        int pin_bg;

        if (throttle)
        {
                windows_num_path(path, sizeof(path), "/proc/", pid, "/comm");
                compositor_word(path, comm, sizeof(comm));
                if (string_equals((string_address)comm, (string_address) "Xwayland") ||
                    string_equals((string_address)comm, (string_address) "wineserver") ||
                    string_equals((string_address)comm, (string_address) "audio") ||
                    string_equals((string_address)comm, (string_address) "dbus"))
                        return;
        }
        compositor_ccd_init();
        pin_bg = compositor_ccd.has_bg;
        windows_num_path(path, sizeof(path), "/proc/", pid, "/task");
        if ((handle = system_open_at(AT_FDCWD, (string_address)path, FILE_READ | O_DIRECTORY | O_CLOEXEC)) < 0)
                return;
        while ((got = system_call_3(syscall(getdents64), (positive)handle, (positive)buffer, sizeof(buffer))) > 0)
                for (bipolar at = 0; at < got;)
                {
                        string_address name = (string_address)(buffer + at + 19);
                        struct compositor_sched_attr attr = {0};
                        positive tid = 0;

                        at += memory_load_unaligned(p16, buffer + at + 16);
                        for (; *name >= '0' && *name <= '9'; name++)
                                tid = tid * 10 + (positive)(*name - '0');
                        if (!tid || *name || compositor_call(syscall(sched_getattr), tid, (positive)&attr, sizeof(attr), 0, 0, 0) != 0 ||
                            (attr.policy != 0 && attr.policy != 3))
                                continue;
                        attr.size = sizeof(attr);
                        attr.flags = COMPOSITOR_SCHED_FLAG_UCLAMP_MAX;
                        attr.util_max = throttle ? COMPOSITOR_BG_UCLAMP_MAX : 1024u;
                        (void)compositor_call(syscall(sched_setattr), tid, (positive)&attr, 0, 0, 0, 0);
                        if (pin_bg)
                                (void)compositor_call(syscall(sched_setaffinity), tid, sizeof(compositor_ccd.ccd1),
                                                      (positive)(throttle ? compositor_ccd.ccd1 : all_mask), 0, 0, 0);
                }
        system_close(handle);
}

#ifdef CONFIG_MOONWATER_WAYLAND
static unsigned int compositor_xwm_row_owner(int row, unsigned int *server); // xwm.c: the X client behind a row (XRes), and its X server
#endif

/*
        The processes a row's frames are made by, as the compositor can vouch for them, into out (room for two): the row's claim (windows_owner_ok);
        or, for an X window, the X client its X server named for it (XRes), and, with `server`, that X server, which every frame and every input of
        the client goes through. compositor_xwm_owned rewrites an X window's table pid to the client's, which the claim (the X server's, the Wayland
        client's) then refused: no X game (HL2, every Proton game) ever had the game's slice, nor Xwayland. The client is taken where the table's
        pid is the one the X window manager has and the claim is the very server it heard it from.
*/
static unsigned int compositor_row_pids(int row, unsigned int me, int server, unsigned int *out)
{
        const struct windows_owner *held = &windows_owner_held[row];
        unsigned int pid = __atomic_load_n(&compositor.table->pid[row], __ATOMIC_ACQUIRE), n = 0;

        if (!pid || pid == me)
                return 0;
        if (windows_owner_ok(held, pid))
                out[n++] = pid;
#ifdef CONFIG_MOONWATER_WAYLAND
        else
        {
                unsigned int x_server = 0, client = compositor_xwm_row_owner(row, &x_server);

                if (client == pid && x_server == held->pid && x_server != me && windows_owner_ok(held, x_server))
                {
                        out[n++] = client;
                        if (server)
                                out[n++] = x_server;
                }
        }
#endif
        return n;
}

/*
        The value of `key` (its name and the '=') in a process's environment, into value (NUL-terminated, at most room - 1 bytes): its length, 0
        for none. Read as it comes, a piece at a time, so an environment of any size is read to its end (it was read whole into 128 KiB, and a
        key past that was none).
*/
static unsigned int compositor_environ_word(unsigned int pid, const char *key, char *value, unsigned int room)
{
        char chunk[4096], path[40];
        unsigned int length = (unsigned int)string_length((string_address)key), matched = 0, size = 0;
        int state = 0; // 0: an entry's start, matched bytes of the key so far; 1: in the key's value; 2: in another entry
        bipolar handle, got;

        windows_num_path(path, sizeof(path), "/proc/", pid, "/environ");
        if (!room || !length || (handle = system_open_at(AT_FDCWD, (string_address)path, FILE_READ | O_CLOEXEC)) < 0)
                return 0;
        while (state != 3 && (got = system_read_once(handle, chunk, sizeof chunk)) > 0)
                for (bipolar at = 0; at < got && state != 3; at++)
                {
                        char c = chunk[at];

                        if (!c)
                                state = state == 1 ? 3 : 0, matched = 0;
                        else if (state == 0)
                                state = c != key[matched] ? 2 : ++matched == length ? 1 : 0;
                        else if (state == 1 && size < room - 1)
                                value[size++] = c;
                }
        system_close(handle);
        value[size] = 0;
        return state == 1 || state == 3 ? size : 0;
}

static int compositor_pid_in(const unsigned int *list, unsigned int n, unsigned int pid)
{
        for (unsigned int i = 0; i < n; i++)
                if (list[i] == pid)
                        return 1;
        return 0;
}

/*
        Game mode's workaround switches, each on unless /root/workarounds has "NAME off" as a line (tune.c's table: `moonwater workaround NAME
        off`). Read again each time the fullscreen windows are weighed (compositor_game_up), so a switch turned takes at the next game, with no
        restart of the compositor.
*/
#define COMPOSITOR_WA_STEAM_ONLY 1u // game-steam-only: game mode for a game (compositor_game_id), not for every fullscreen window
#define COMPOSITOR_WA_CCD_EPP 2u    // game-ccd-epp: the CPUs past the game's CCD at balance_power while it runs
#define COMPOSITOR_WA_NVME 4u       // game-nvme: the NVMe drives out of their deep power states while it runs
#define COMPOSITOR_WA_GROUP 8u      // game-group: every process of the game's Steam launch on its slice and its CCD
static const char *const compositor_wa_names[] = {"game-steam-only", "game-ccd-epp", "game-nvme", "game-group"};
static const char *compositor_wa_file = "/root/workarounds";
static unsigned int compositor_wa = ~0u;

// The switch a line "NAME off" turns off (its bit), 0 for any other line.
static unsigned int compositor_wa_line(const char *line, unsigned int length)
{
        for (unsigned int k = 0; k < sizeof compositor_wa_names / sizeof compositor_wa_names[0]; k++)
        {
                unsigned int size = (unsigned int)string_length((string_address)compositor_wa_names[k]);

                if (length == size + 4 && !memory_compare(line, compositor_wa_names[k], size) && !memory_compare(line + size, " off", 4))
                        return 1u << k;
        }
        return 0;
}

static void compositor_wa_read(void)
{
        char chunk[512], line[sizeof "game-steam-only off" + 4]; // a line longer than every "NAME off" is no switch's
        unsigned int off = 0, length = 0;
        bipolar handle = system_open_at(AT_FDCWD, (string_address)compositor_wa_file, FILE_READ | O_NOFOLLOW | O_CLOEXEC), got;

        compositor_wa = ~0u;
        if (handle < 0)
                return;
        while ((got = system_read_once(handle, chunk, sizeof chunk)) > 0)
                for (bipolar at = 0; at < got; at++)
                        if (chunk[at] == '\n')
                                off |= length <= sizeof line ? compositor_wa_line(line, length) : 0, length = 0;
                        else if (++length <= sizeof line)
                                line[length - 1] = chunk[at];
        off |= length <= sizeof line ? compositor_wa_line(line, length) : 0;
        system_close(handle);
        compositor_wa = ~off;
}

/*
        The CPUs' energy preference while a game runs: performance on the game's CCD, where its threads, the compositor's loop and reader and the
        card's and the USB's interrupts are pinned, and, with game-ccd-epp, balance_power on the others, which run only the background then
        (compositor_bg_throttle_of pins it there): uclamp.max did nothing for that (above). The others are lowered only from the machine's
        default (balance_performance): a preference the person set, higher or lower, is left. Every CPU is the game's where there is one CCD.
        Each CPU takes cpu0's preference from before the game back at its end.
*/
static char compositor_game_epp_saved[32];
static char compositor_game_dpm_saved[4][32];
static int compositor_game_epp_active;
static const char *compositor_drm_root = "/sys/class/drm"; // the cards' files (the checks' own tree in their place)

static void compositor_game_epp(int on)
{
        static const char leaf[] = "/cpufreq/energy_performance_preference";
        unsigned long game[2] = {~0ul, ~0ul};
        char path[128];
        const char *rest;

        if (on == compositor_game_epp_active)
                return;
        compositor_cpu_path(path, sizeof path, 0, leaf);
        if (on && !compositor_game_epp_saved[0])
                compositor_word(path, compositor_game_epp_saved, sizeof(compositor_game_epp_saved));
        compositor_ccd0_mask(game); // one CCD: every CPU
        rest = !(compositor_wa & COMPOSITOR_WA_CCD_EPP) ? "performance"
               : string_equals((string_address)compositor_game_epp_saved, (string_address) "balance_performance") ||
                         string_equals((string_address)compositor_game_epp_saved, (string_address) "default")
                   ? "balance_power"
                   : null;
        // Every CPU the machine has (an offline one has a directory and no preference): no count of them is assumed.
        for (unsigned int cpu = 0; compositor_game_epp_saved[0]; cpu++)
        {
                const char *want = !on ? compositor_game_epp_saved : cpu < 128 && (game[cpu >> 6] >> (cpu & 63) & 1) ? "performance" : rest;

                compositor_cpu_path(path, sizeof path, cpu, "");
                if (compositor_call(syscall(faccessat), (positive)AT_FDCWD, (positive)path, 0, 0, 0, 0) != 0)
                        break;
                compositor_cpu_path(path, sizeof path, cpu, leaf);
                if (want)
                        compositor_write_sysfs(path, want, (unsigned long)string_length((string_address)want));
        }
        for (unsigned int card = 0; card < 4; card++)
        {
                const char *dpm_want;
                unsigned int at = 0;

                windows_buf_str(path, sizeof path, &at, compositor_drm_root), windows_buf_kv(path, sizeof path, &at, "/card", (long)card);
                windows_buf_str(path, sizeof path, &at, "/device/power_dpm_force_performance_level");
                if (on && !compositor_game_dpm_saved[card][0])
                        compositor_word(path, compositor_game_dpm_saved[card], sizeof(compositor_game_dpm_saved[card]));
                if (!compositor_game_dpm_saved[card][0] ||
                    (on && string_equals((string_address)compositor_game_dpm_saved[card], (string_address) "high")))
                        continue;
                dpm_want = on ? "high" : compositor_game_dpm_saved[card];
                compositor_write_sysfs(path, dpm_want, (unsigned long)string_length((string_address)dpm_want));
        }
        compositor_game_epp_active = on;
}

/*
        The NVMe drives held out of their non-operational power states while a game runs (game-nvme), for the reads a game streams after a
        quiet spell. At the kernel's default tolerance (100 ms) APST puts a drive in its deepest state 100 ms after its last command, and the
        box's Kingstons declare 2.5 + 7.5 ms to come out of it: a 4 KiB read after 200 ms of quiet took 5.42 ms (median of 30, O_DIRECT, the
        idle nvme1, 2026-11-23), and 0.42 ms with a tolerance of 1000 us, which leaves a drive only the states within a millisecond of use.
        Each drive's own value is put back at the end; ours, left by a compositor that died holding it, is put back as the kernel's default.
*/
#define COMPOSITOR_GAME_NVME_US "1000"
static const char *compositor_nvme_root = "/sys/class/nvme";
static const char *compositor_nvme_default = "/sys/module/nvme_core/parameters/default_ps_max_latency_us";
struct compositor_nvme_kept
{
        unsigned int index, length;
        char value[16];
};
static struct
{
        int active;
        unsigned int count;
        unsigned long bytes;
        struct compositor_nvme_kept *kept;
} compositor_game_nvme_state;

static void compositor_nvme_path(char *path, unsigned int room, unsigned int index)
{
        unsigned int at = 0;

        windows_buf_str(path, room, &at, compositor_nvme_root), windows_buf_kv(path, room, &at, "/nvme", (long)index);
        windows_buf_str(path, room, &at, "/power/pm_qos_latency_tolerance_us");
}

static void compositor_game_nvme(int on)
{
        char path[192];
        p8 buffer[2048];
        bipolar handle, got;

        if (on == compositor_game_nvme_state.active)
                return;
        compositor_game_nvme_state.active = on;
        if (!on)
        {
                for (unsigned int k = 0; k < compositor_game_nvme_state.count; k++)
                {
                        const struct compositor_nvme_kept *drive = &compositor_game_nvme_state.kept[k];

                        compositor_nvme_path(path, sizeof path, drive->index);
                        compositor_write_sysfs(path, drive->value, drive->length);
                }
                compositor_game_nvme_state.count = 0;
                return;
        }
        if ((handle = system_open_at(AT_FDCWD, (string_address)compositor_nvme_root, FILE_READ | O_DIRECTORY | O_CLOEXEC)) < 0)
                return;
        while ((got = system_call_3(syscall(getdents64), (positive)handle, (positive)buffer, sizeof(buffer))) > 0)
                for (bipolar at = 0; at < got;)
                {
                        string_address name = (string_address)(buffer + at + 19);
                        struct compositor_nvme_kept drive = {0, 0, {0}};

                        at += memory_load_unaligned(p16, buffer + at + 16);
                        if (memory_compare(name, "nvme", 4) || name[4] < '0' || name[4] > '9')
                                continue;
                        for (name += 4; *name >= '0' && *name <= '9' && drive.index < 100000000u; name++)
                                drive.index = drive.index * 10 + (unsigned int)(*name - '0');
                        compositor_nvme_path(path, sizeof path, drive.index);
                        compositor_word(path, drive.value, sizeof drive.value);
                        if (*name || !drive.value[0])
                                continue;
                        if (string_equals((string_address)drive.value, (string_address)COMPOSITOR_GAME_NVME_US))
                                compositor_word(compositor_nvme_default, drive.value, sizeof drive.value);
                        drive.length = (unsigned int)string_length((string_address)drive.value);
                        if (!drive.length || !mem_buf_grow((void **)&compositor_game_nvme_state.kept, &compositor_game_nvme_state.bytes,
                                                           (compositor_game_nvme_state.count + 1ul) * sizeof drive, MEM_BUF_KEEP | MEM_BUF_GROW_2X))
                                continue;
                        compositor_game_nvme_state.kept[compositor_game_nvme_state.count++] = drive;
                        compositor_write_sysfs(path, COMPOSITOR_GAME_NVME_US, sizeof COMPOSITOR_GAME_NVME_US - 1);
                }
        system_close(handle);
}

/*
        A process is a game's: Steam started it for one (SteamGameId in its environment, which every process of the launch inherits) or it says
        it is one (MOONWATER_GAME=1, for a game Steam did not start). A fullscreen video, terminal or browser is neither: game mode (performance
        clocks on the CPUs and the card, the wakeup hold, the NVMe hold, the slice and the CCD) came for every fullscreen window. Its SteamGameId
        into id, empty for MOONWATER_GAME; 0 for neither.
*/
#define COMPOSITOR_GAME_ID 24 // a SteamGameId: a decimal of 64 bits at most
static int compositor_game_id(unsigned int pid, char *id)
{
        char word[4];

        if (compositor_environ_word(pid, "SteamGameId=", id, COMPOSITOR_GAME_ID))
                return 1;
        id[0] = 0;
        return compositor_environ_word(pid, "MOONWATER_GAME=", word, sizeof word) && word[0] != '0';
}

/*
        The fullscreen windows weighed: each screen's top one, the processes its frames are made by (compositor_row_pids: an X window's client and
        its X server), and whether it is a game's (its process, an X window's client). Weighed again when the top windows or the stack change, and
        once a second besides, for an owner the X window manager learns after the window is up; a process's environment is read once while it
        stays a top window's. gen counts the changes of the game's processes, for compositor_game_slice.
*/
static struct
{
        unsigned int gen, stack_gen, tops, roots, game;
        positive next;
        int rows[WINDOWS_OUTPUTS];
        unsigned int root[2 * WINDOWS_OUTPUTS], weighed[WINDOWS_OUTPUTS];
        unsigned char root_game[2 * WINDOWS_OUTPUTS], weighed_game[WINDOWS_OUTPUTS];
        char root_id[2 * WINDOWS_OUTPUTS][COMPOSITOR_GAME_ID], weighed_id[WINDOWS_OUTPUTS][COMPOSITOR_GAME_ID];
} compositor_games;

static int compositor_game_up(positive now)
{
        __typeof__(compositor_games) *g = &compositor_games;
        int rows[WINDOWS_OUTPUTS];
        unsigned int tops = compositor_fullscreen_tops(rows, WINDOWS_OUTPUTS), me, roots = 0, game = 0, weighed = 0, root[2 * WINDOWS_OUTPUTS];
        unsigned int weighed_pid[WINDOWS_OUTPUTS];
        unsigned char root_game[2 * WINDOWS_OUTPUTS], weighed_game[WINDOWS_OUTPUTS];
        char root_id[2 * WINDOWS_OUTPUTS][COMPOSITOR_GAME_ID], weighed_id[WINDOWS_OUTPUTS][COMPOSITOR_GAME_ID];

        if (tops == g->tops && !memory_compare(rows, g->rows, tops * sizeof rows[0]) && g->stack_gen == compositor.stack_gen && (!tops || now < g->next))
                return g->game;
        g->tops = tops, memory_copy(g->rows, rows, tops * sizeof rows[0]), g->stack_gen = compositor.stack_gen, g->next = now + 1000000000ull;
        if (tops)
                compositor_wa_read();
        me = (unsigned int)compositor_call(syscall(getpid), 0, 0, 0, 0, 0, 0);
        for (unsigned int k = 0; k < tops && compositor.table; k++)
        {
                unsigned int got[2], n = compositor_row_pids(rows[k], me, 1, got), w = 0;
                int known = 0;

                if (!n)
                        continue;
                // The table's pid is the client's word: its scheduling is changed only for a process the compositor can vouch for (B2)
                for (unsigned int c = 0; c < WINDOWS_OUTPUTS && !known; c++)
                        if (g->weighed[c] == got[0])
                                known = 1, w = c;
                weighed_pid[weighed] = got[0];
                if (known)
                        weighed_game[weighed] = g->weighed_game[w], memory_copy(weighed_id[weighed], g->weighed_id[w], COMPOSITOR_GAME_ID);
                else
                        weighed_game[weighed] = (unsigned char)compositor_game_id(got[0], weighed_id[weighed]);
                if (weighed_game[weighed] || !(compositor_wa & COMPOSITOR_WA_STEAM_ONLY))
                        for (unsigned int j = 0; j < n; j++)
                                if (!compositor_pid_in(root, roots, got[j]))
                                {
                                        root_game[roots] = j == 0 && weighed_game[weighed]; // the X server is every X window's, no game's
                                        memory_copy(root_id[roots], weighed_id[weighed], COMPOSITOR_GAME_ID);
                                        root[roots++] = got[j];
                                }
                game |= weighed_game[weighed];
                weighed++;
        }
        // Every fullscreen window is a game's when game-steam-only is off, as before it (one whose processes are not known too)
        game = (compositor_wa & COMPOSITOR_WA_STEAM_ONLY) ? game != 0 : tops != 0;
        memory_copy(g->weighed, weighed_pid, weighed * sizeof weighed_pid[0]), memory_copy(g->weighed_game, weighed_game, weighed);
        memory_copy(g->weighed_id, weighed_id, weighed * sizeof weighed_id[0]);
        for (unsigned int c = weighed; c < WINDOWS_OUTPUTS; c++)
                g->weighed[c] = 0;
        if (roots != g->roots || memory_compare(root, g->root, roots * sizeof root[0]))
                g->gen++;
        g->roots = roots, g->game = game;
        memory_copy(g->root, root, roots * sizeof root[0]), memory_copy(g->root_game, root_game, roots);
        memory_copy(g->root_id, root_id, roots * sizeof root_id[0]);
        return game;
}

static void compositor_game_watch(positive now)
{
        struct battery_state state;
        int game = compositor.games != ~0ul && compositor_game_up(now), battery = 0;

        if (game == (compositor.game >= 0))
                return;
        if (game)
                compositor_late_reset();
        if (!game)
        {
                compositor_gpu_game_clocks(0), compositor_game_epp(0), compositor_game_nvme(0);
                compositor.game = -1, compositor_qos_keep(compositor.hold >= 0, 0);
                return;
        }
        if (!compositor_qos_keep(compositor.hold >= 0, 1))
                { compositor.game = -1, compositor.games = ~0ul; return; }
        compositor.game = 1;
        battery = battery_read(null, &state) && state.present && state.charging == BATTERY_DISCHARGING;
        if (!battery)
        {
                compositor_game_epp(1), compositor_gpu_game_clocks(1);
                if (compositor_wa & COMPOSITOR_WA_NVME)
                        compositor_game_nvme(1);
        }
        compositor.games++;
}

// A list of pids that grows as it needs (the game's processes, the background's): 0 where there was no memory for one more.
struct compositor_pids
{
        unsigned int count;
        unsigned long bytes;
        unsigned int *pid;
};

static int compositor_pids_add(struct compositor_pids *list, unsigned int pid)
{
        if (!pid || compositor_pid_in(list->pid, list->count, pid))
                return 1;
        if (!mem_buf_grow((void **)&list->pid, &list->bytes, (list->count + 1ul) * sizeof list->pid[0], MEM_BUF_KEEP | MEM_BUF_GROW_2X))
                return 0;
        list->pid[list->count++] = pid;
        return 1;
}

/*
        Every process of a game's Steam launch (game-group): its environment has the game's SteamGameId, which Steam sets for the launch and every
        process of it inherits. Proton's wineserver, which every wait, message and window call of the game goes through, as Xwayland is (it was
        the only one taken, by its name); services.exe, winedevice.exe, explorer.exe and the game's other Wine processes; and the reaper's and
        pressure-vessel's, which only wait. A walk of /proc reading each process's environment, once a game's process, as it first goes
        fullscreen; a process the game starts later inherits its slice and its CPUs.
*/
static void compositor_game_group(const char *id, unsigned int me, struct compositor_pids *list)
{
        char other[COMPOSITOR_GAME_ID];
        p8 buffer[4096];
        bipolar handle, got;

        if (!id[0] || (handle = system_open_at(AT_FDCWD, (string_address) "/proc", FILE_READ | O_DIRECTORY | O_CLOEXEC)) < 0)
                return;
        while ((got = system_call_3(syscall(getdents64), (positive)handle, (positive)buffer, sizeof(buffer))) > 0)
                for (bipolar at = 0; at < got;)
                {
                        string_address name = (string_address)(buffer + at + 19);
                        unsigned int pid = 0;

                        at += memory_load_unaligned(p16, buffer + at + 16);
                        for (; *name >= '0' && *name <= '9' && pid < 100000000u; name++)
                                pid = pid * 10 + (unsigned int)(*name - '0');
                        if (pid && !*name && pid != me && compositor_environ_word(pid, "SteamGameId=", other, sizeof other) &&
                            string_equals((string_address)other, (string_address)id))
                                compositor_pids_add(list, pid);
                }
        system_close(handle);
}

// The game's processes as the slice left them, for the next compositor to put back (one a line).
static void compositor_game_slice_note(const struct compositor_pids *list)
{
        bipolar handle = system_open_at_mode(AT_FDCWD, (string_address)COMPOSITOR_GAME_SLICE_FILE, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
        char text[512];
        positive at = 0;

        if (handle < 0)
                return;
        for (unsigned int k = 0; k < list->count; k++)
        {
                at += positive_into_string((string_address)text + at, (positive)list->pid[k]), text[at++] = '\n';
                if (at + 12 > sizeof text || k + 1 == list->count)
                        system_write_once(handle, text, at), at = 0;
        }
        system_close(handle);
}

// What a compositor that went before left on its game's processes (compositor_game_slice_note's file), taken off and the file emptied.
static void compositor_game_slice_undo(unsigned int me)
{
        char text[512];
        bipolar handle = system_open_at(AT_FDCWD, (string_address)COMPOSITOR_GAME_SLICE_FILE, FILE_READ | O_NOFOLLOW | O_CLOEXEC), got;
        b32 any = false;
        unsigned int value = 0;

        if (handle < 0)
                return;
        while ((got = system_read_once(handle, text, sizeof text)) > 0)
                for (bipolar k = (any = true, 0); k < got; k++)
                        if (text[k] >= '0' && text[k] <= '9')
                        {
                                unsigned int d = (unsigned int)(text[k] - '0');

                                value = value <= (0x7fffffffu - d) / 10u ? value * 10u + d : 0x80000000u;
                        }
                        else
                        {
                                if (value && value <= 0x7fffffffu && value != me)
                                        compositor_game_slice_of(value, 0);
                                value = 0;
                        }
        system_close(handle);
        if (any)
        {
                struct compositor_pids none = {0, 0, null};

                compositor_game_slice_note(&none);
        }
}

static void compositor_game_slice(void)
{
        static struct compositor_pids applied, next, bg_applied, bg_next, group;
        static unsigned int last_stack_gen, last_gen, group_of;
        static int last_game;
        static char group_id[COMPOSITOR_GAME_ID];
        static b32 started;
        const __typeof__(compositor_games) *g = &compositor_games;
        unsigned int me, roots = compositor_game_off || compositor.game < 0 ? 0 : g->roots;
        b32 changed = false;

        if (started && last_stack_gen == compositor.stack_gen && last_gen == g->gen && last_game == (compositor.game >= 0))
                return;
        last_stack_gen = compositor.stack_gen, last_gen = g->gen, last_game = compositor.game >= 0;
        me = (unsigned int)compositor_call(syscall(getpid), 0, 0, 0, 0, 0, 0);
        if (!started)
        {
                started = 1;
                if (compositor.table_giver)
                        compositor_game_slice_undo(me);
        }
        next.count = 0;
        for (unsigned int k = 0; k < roots; k++)
        {
                compositor_pids_add(&next, g->root[k]);
                if (!g->root_game[k] || !(compositor_wa & COMPOSITOR_WA_GROUP))
                        continue;
                if (group_of != g->root[k] || !string_equals((string_address)group_id, (string_address)g->root_id[k]))
                        group.count = 0, compositor_game_group(g->root_id[k], me, &group), group_of = g->root[k],
                        memory_copy(group_id, g->root_id[k], COMPOSITOR_GAME_ID);
                for (unsigned int j = 0; j < group.count; j++)
                        compositor_pids_add(&next, group.pid[j]);
        }
        for (unsigned int k = 0; k < applied.count; k++)
                if (!compositor_pid_in(next.pid, next.count, applied.pid[k]))
                        compositor_game_slice_of(applied.pid[k], 0), changed = true;
        for (unsigned int j = 0; j < next.count; j++)
                if (!compositor_pid_in(applied.pid, applied.count, next.pid[j]))
                        compositor_game_slice_of(next.pid[j], COMPOSITOR_GAME_SLICE_NS), changed = true;
        bg_next.count = 0;
        if (next.count && compositor.table)
                for (int r = 0; r < (int)compositor_rows_in_use; r++)
                {
                        unsigned int got[2], pid = compositor_row_pids(r, me, 0, got) ? got[0] : 0;

                        if (pid && !compositor_pid_in(next.pid, next.count, pid))
                                compositor_pids_add(&bg_next, pid);
                }
        for (unsigned int k = 0; k < bg_applied.count; k++)
                if (!compositor_pid_in(bg_next.pid, bg_next.count, bg_applied.pid[k]))
                        compositor_bg_throttle_of(bg_applied.pid[k], 0);
        for (unsigned int j = 0; j < bg_next.count; j++)
                if (!compositor_pid_in(bg_applied.pid, bg_applied.count, bg_next.pid[j]))
                        compositor_bg_throttle_of(bg_next.pid[j], 1);
        {
                struct compositor_pids swap = bg_applied;

                bg_applied = bg_next, bg_next = swap;
        }
        if (!changed)
                return;
        {
                struct compositor_pids swap = applied;

                applied = next, next = swap;
        }
        if (compositor.table_giver)
                compositor_game_slice_note(&applied);
}

// Desktop chords from /run/moonwater/keys -> FIFO /run/moonwater/keys.fire (runner starts everything).
#define COMPOSITOR_KEYS 32
#define COMPOSITOR_KEYS_FILE "/run/moonwater/keys"
#define COMPOSITOR_KEYS_FIRE "/run/moonwater/keys.fire"
static const char *compositor_keys_fire = COMPOSITOR_KEYS_FIRE;

static struct
{
        unsigned int count;
        unsigned short modifiers[COMPOSITOR_KEYS], code[COMPOSITOR_KEYS];
        char chord[COMPOSITOR_KEYS][32];
} compositor_keys;

static unsigned int compositor_key_word(const char *word, unsigned int length, unsigned int *code)
{
        static const struct { const char *name; unsigned int flag; } modifiers[] = {
            {"control", WINDOW_KEY_CONTROL}, {"ctrl", WINDOW_KEY_CONTROL}, {"shift", WINDOW_KEY_SHIFT},
            {"alt", WINDOW_KEY_ALT}, {"super", WINDOW_KEY_SUPER}};
        unsigned int number = 0;

        for (unsigned int at = 0; at < sizeof(modifiers) / sizeof(modifiers[0]); at++)
                if (string_length((string_address)modifiers[at].name) == length && !memory_compare(modifiers[at].name, word, length))
                        return modifiers[at].flag;
        if (!length || length > 3)
                return ~0u;
        for (unsigned int at = 0; at < length; at++)
        {
                if (word[at] < '0' || word[at] > '9')
                        return ~0u;
                number = number * 10 + (unsigned int)(word[at] - '0');
        }
        return number && number < 256 ? (*code = number, 0u) : ~0u;
}

static void compositor_keys_read(void)
{
        static char text[4096];
        bipolar handle = system_open_at(AT_FDCWD, (string_address)COMPOSITOR_KEYS_FILE, COMPOSITOR_SETTING_OPEN);
        bipolar got = handle < 0 ? 0 : system_read_once(handle, text, sizeof(text) - 1);
        unsigned int at = 0;

        compositor_keys.count = 0;
        if (handle >= 0)
                system_close(handle);
        text[got > 0 ? got : 0] = 0;
        while (text[at] && compositor_keys.count < COMPOSITOR_KEYS)
        {
                unsigned int start = at, close, modifiers = 0, code = 0, bad;

                while (text[at] && text[at] != '\n')
                        at++;
                close = at, at += text[at] != 0;
                while (start < close && (text[start] == ' ' || text[start] == '\t'))
                        start++;
                while (close > start && (text[close - 1] == ' ' || text[close - 1] == '\t' || text[close - 1] == '\r'))
                        close--;
                if (close == start)
                        continue;
                bad = close - start < 5 || memory_compare(text + start, "key_", 4);
                for (unsigned int word = start + 4; word < close && !bad;)
                {
                        unsigned int stop = word, flag;

                        while (stop < close && text[stop] != '_')
                                stop++;
                        flag = compositor_key_word(text + word, stop - word, &code);
                        bad = flag == ~0u, modifiers |= bad ? 0 : flag, word = stop + 1;
                }
                if (bad || !code || code >= 256 || close - start >= sizeof(compositor_keys.chord[0]))
                {
                        p8 name[48];
                        positive length = close - start < sizeof(name) - 1 ? close - start : sizeof(name) - 1;

                        memory_copy(name, text + start, length), name[length] = 0;
                        compositor_kmsg((string_address) "compositor: no chord in the rules' keys line ", 0, (string_address)name);
                        continue;
                }
                memory_copy(compositor_keys.chord[compositor_keys.count], text + start, close - start);
                compositor_keys.chord[compositor_keys.count][close - start] = 0;
                compositor_keys.code[compositor_keys.count] = (unsigned short)code;
                compositor_keys.modifiers[compositor_keys.count++] = (unsigned short)modifiers;
        }
}

static void compositor_script_say(const char *name)
{
        bipolar handle;
        char line[COMPOSITOR_DOOR_LINE];
        positive length = string_length((string_address)name);
        unsigned int head = compositor_doors.line_head;

        if (length > sizeof(line) - 2)
                length = sizeof(line) - 2;
        if (compositor_doors.threads)
        {
                if (head - __atomic_load_n(&compositor_doors.line_tail, __ATOMIC_ACQUIRE) >= 16)
                        { compositor_kmsg((string_address) "compositor: a line for the rules is dropped, sixteen wait unread: ", 0, (string_address)name); return; }
                memory_copy(compositor_doors.lines[head % 16], name, length);
                compositor_doors.lines[head % 16][length] = '\n', compositor_doors.lines[head % 16][length + 1] = 0;
                __atomic_store_n(&compositor_doors.line_head, head + 1, __ATOMIC_RELEASE);
                compositor_door_ask(COMPOSITOR_DOOR_MISC, COMPOSITOR_DOOR_LINES);
                return;
        }
        if ((handle = system_open_at(AT_FDCWD, (string_address)compositor_keys_fire, O_WRONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW)) < 0)
                { compositor_kmsg((string_address) "compositor: nothing reads /run/moonwater/keys.fire, error ", (positive)-handle, (string_address) ""); return; }
        memory_copy(line, name, length), line[length] = '\n';
        system_write_once(handle, line, length + 1);
        system_close(handle);
}

// Sound server master volume & mic controls: shm state page + control socket + /root/audio.* persistence.
#define COMPOSITOR_VOLUME_STEP 5
#define COMPOSITOR_VOLUME_WAIT_MS 20
#define COMPOSITOR_VOLUME_AGAIN_NS 2000000000ull
#define COMPOSITOR_VOLUME_LOOK_NS 500000000ull
#define COMPOSITOR_VOLUME_FIND_NS 2000000000ull
#define COMPOSITOR_VOLUME_FLASH_NS 1500000000ull
#define COMPOSITOR_VOLUME_HOLD_NS 800000000ull
#define COMPOSITOR_VOLUME_STALE_NS 4000000000ull

static const char *compositor_volume_path[5] = {AUDIO_STATE_PATH, SETTING_AUDIO_VOLUME_PATH, SETTING_AUDIO_MUTE_PATH, CTL_SOCKET, SETTING_AUDIO_SOURCE_MUTE_PATH};
static struct ctl compositor_ctl;
static positive compositor_ctl_again;
static struct canvas_jingle compositor_jingle;
static int compositor_welcome_played;
static unsigned int compositor_notices_seen;

static struct
{
        const volatile struct audio_state *page;
        struct audio_state copy;
        positive look_at, flash_until, hold_until, seen_at, mic_flash_until;
        unsigned int seen_seq;
        int percent, muted, present, recording, mic_muted;
} compositor_volume;

static void compositor_volume_unmap(void)
{
        if (compositor_volume.page)
                compositor_call(syscall(munmap), (positive)compositor_volume.page, 4096ul * ((sizeof(struct audio_state) + 4095) / 4096), 0, 0, 0, 0);
        compositor_volume.page = null;
}

static int compositor_volume_map(void)
{
        long fd, size, got;

        if (compositor_volume.page)
                return 1;
        if ((fd = compositor_call(syscall(openat), (positive)AT_FDCWD, (positive)compositor_volume_path[0], COMPOSITOR_SETTING_OPEN, 0, 0, 0)) < 0)
                return 0;
        size = compositor_call(syscall(lseek), (positive)fd, 0, 2, 0, 0, 0);
        got = size < (long)sizeof(struct audio_state) ? -1
              : compositor_call(syscall(mmap), 0, 4096ul * ((sizeof(struct audio_state) + 4095) / 4096), 1, 1, (positive)fd, 0);
        compositor_call(syscall(close), (positive)fd, 0, 0, 0, 0, 0);
        if (got < 0 && got > -4096)
                return 0;
        compositor_volume.page = (const volatile struct audio_state *)got;
        return 1;
}

static int compositor_row_named(const char *word)
{
        if (!compositor.table || !word)
                return COMPOSITOR_NONE;
        for (unsigned int row = 0; row < compositor_rows_in_use; row++)
        {
                const volatile char *name = compositor.table->name[row];
                unsigned int at = 0;

                if (!compositor.showing[row])
                        continue;
                while (at < WINDOWS_NAME && word[at] && name[at] == word[at])
                        at++;
                if (at < WINDOWS_NAME && !word[at] && !name[at])
                        return (int)row;
        }
        return COMPOSITOR_NONE;
}

static int compositor_quick_row(void) { return compositor_row_named("mixer-quick"); }

static void compositor_table_button_set(int x, int y, int w, int h, unsigned int edge, unsigned int screen)
{
        struct windows *table = compositor.table;

        if (!table)
                return;
        table->button_x = x, table->button_y = y;
        table->button_w = (unsigned int)w, table->button_h = (unsigned int)h;
        table->button_edge = edge, table->button_screen = screen;
}

static void compositor_button_rect(int x, int y, int which)
{
        int reach = compositor.touching ? COMPOSITOR_FINGER_TARGET * compositor.scale / 100 : 0, found = 0;

        for (compositor.band_at = 0; compositor.table && compositor.band_at < compositor_bands(); compositor.band_at++)
        {
                struct taskbar_view view = compositor_band_view();
                int rect[4];

                if (taskbar_hit_reach(&view, x, y, reach) != which)
                        continue;
                found = taskbar_anchor(&view, which, &rect[0], &rect[1], &rect[2], &rect[3]);
                if (!found)
                        continue;
                compositor_table_button_set(rect[0], rect[1], rect[2], rect[3], view.position, (unsigned int)compositor.band_at);
                break;
        }
        // Fallback so stale popup/window coordinates never offset the launcher when invoked via Super or edge hit.
        if (!found && which == TASKBAR_LAUNCHER && compositor.table)
        {
                for (compositor.band_at = 0; compositor.band_at < compositor_bands(); compositor.band_at++)
                {
                        struct taskbar_view view = compositor_band_view();
                        int rect[4];

                        if (taskbar_anchor(&view, which, &rect[0], &rect[1], &rect[2], &rect[3]))
                        {
                                compositor_table_button_set(rect[0], rect[1], rect[2], rect[3], view.position, (unsigned int)compositor.band_at);
                                break;
                        }
                }
        }
        compositor.band_at = 0;
}

static void compositor_alert_show(int warn, const char *title, const char *message)
{
        bipolar child;

        if (!title || !title[0])
                return;
        child = system_fork();
        if (child < 0)
                return;
        if (child == 0)
        {
                bipolar grandchild = system_fork();
                if (grandchild == 0)
                {
                        string_address argv[6];
                        int argc = 0;
                        bipolar quiet;
                        system_call(syscall(setsid));
                        quiet = system_open_at(AT_FDCWD, (string_address) "/dev/null", FILE_READ_WRITE | O_CLOEXEC);
                        for (positive at = 0; quiet >= 0 && at < 3; at++)
                                system_call_3(syscall(dup3), (positive)quiet, at, 0);
                        if (quiet > 2)
                                system_close(quiet);
                        argv[argc++] = (string_address) "/notices";
                        argv[argc++] = (string_address)(warn ? "-W" : "-E");
                        argv[argc++] = (string_address)title;
                        if (message && message[0])
                                argv[argc++] = (string_address)message;
                        argv[argc] = null;
                        system_call_3(syscall(execve), (positive)argv[0], (positive)argv, (positive)program_environment_list());
                        system_call_1(syscall(exit_group), 127);
                }
                system_call_1(syscall(exit_group), 0);
        }
        (void)system_wait4_retry(child, null, 0, null);
}

static void compositor_popup_trigger(const char *named, const char *say, int x, int y, int slot)
{
        if (named)
        {
                int up = compositor_row_named(named);
                if (up >= 0)
                {
                        compositor_close(up), compositor_tabs_changed();
                        return;
                }
        }
        compositor_button_rect(x, y, slot);
        taskbar_cell_waiting(slot, named, clock_monotonic_nanoseconds());
        compositor_script_say(say);
}

static void compositor_volume_open(int x, int y) { compositor_popup_trigger("mixer-quick", "volume_button", x, y, TASKBAR_VOLUME); }
static void compositor_mic_open(int x, int y) { compositor_popup_trigger("mixer-quick", "mic_button", x, y, TASKBAR_MIC); }
static void compositor_notices_open(int x, int y) { compositor_popup_trigger("notices", "notices_button", x, y, TASKBAR_NOTICES); }
static void compositor_share_open(int x, int y) { compositor_popup_trigger("share", "share_button", x, y, TASKBAR_SHARE); }
// The panel's quick settings and its calendar, each a program of the desktop the machine script starts beside its cell; the hidden
// tray icons and the desktop strip are the compositor's own. The calendar is the notices program's (-c) in a window of its own name,
// so the notices dot's popup and it are two flyouts, one at a time as every popup is (a press elsewhere puts the other away).
static void compositor_quick_open(int x, int y) { compositor_popup_trigger("quick", "quick_button", x, y, TASKBAR_STATUS); }
static void compositor_calendar_open(int x, int y) { compositor_popup_trigger("calendar", "calendar_button", x, y, TASKBAR_CLOCK); }
static void compositor_overflow_open(int x, int y) { (void)x, (void)y, compositor_tray_overflow(compositor.band_hit); }

/*
        The desktop's strip: every window with a tab that shows is put away, and a press again, while all it put away are still away,
        brings them back in the order they were stacked and gives the keys to the window that had them. A window shown since, or one
        closed, ends that: the next press puts away what shows then.
*/
static struct { int *rows; unsigned long bytes; unsigned int count; int focus; } compositor_desktop;

static void compositor_desktop_show(void)
{
        unsigned int away = 0;

        for (unsigned int at = 0; at < compositor_desktop.count; at++)
        {
                int row = compositor_desktop.rows[at];
                away += row >= 0 && row < COMPOSITOR_ROWS && compositor.showing[row] && (compositor.state[row] & WINDOW_MINIMIZED);
        }
        if (compositor_desktop.count && away == compositor_desktop.count)
        {
                for (unsigned int at = 0; at < compositor_desktop.count; at++)
                        if (compositor_desktop.rows[at] != compositor_desktop.focus)
                                compositor_reveal(compositor_desktop.rows[at]);
                if (compositor_desktop.focus >= 0 && compositor_desktop.focus < COMPOSITOR_ROWS && compositor.showing[compositor_desktop.focus])
                        compositor_reveal(compositor_desktop.focus);
                compositor_desktop.count = 0;
                return;
        }
        compositor_desktop.count = 0, compositor_desktop.focus = compositor.focus;
        void *room = compositor_desktop.rows;
        if (!(compositor_desktop.rows = mem_buf_grow(&room, &compositor_desktop.bytes, (unsigned long)compositor.stacked * sizeof(int) + sizeof(int), 0)))
                return;
        for (unsigned int at = 0; at < compositor.stacked; at++)
        {
                int row = (int)compositor.stack[at];
                if (compositor_visible(row) && !(compositor.asks[row] & WINDOW_NO_TAB) && !(compositor.state[row] & WINDOW_MINIMIZED))
                        compositor_desktop.rows[compositor_desktop.count++] = row;
        }
        for (unsigned int at = 0; at < compositor_desktop.count; at++)
                compositor_minimize_row(compositor_desktop.rows[at]);
}

static struct windows_issues compositor_notices_copy;
static unsigned int compositor_notices_seq;
static unsigned int compositor_program_crash_count;

static int compositor_ctl_ready(positive now); // below, with the volume's control socket

/*
        The notification light (feedback.c): lit while a program's notification waits on the board and the screen is off. The board's
        count is taken where the board is read; the setting is read where the light is asked for, when that changes, so a row the person
        turns off is seen at the next notification or the next time the screen goes dark.
*/
static unsigned int compositor_light_waiting; // program notifications on the board, as the board was last read
static int compositor_light_want;             // the light is asked for (a notification waits and the screen is off)
static b32 compositor_light_allow;            // the Settings row lets the light show

static b32 compositor_light_allowed(void)
{
        char word[8];

        compositor_word(SETTING_LIGHT_PATH, word, sizeof(word));
        return !string_equals((string_address)word, (string_address) "off");
}

static void compositor_light_look(void)
{
        int want = compositor_light_waiting && compositor.dark;

        if (want && !compositor_light_want)
                compositor_light_allow = compositor_light_allowed();
        compositor_light_want = want;
        feedback_light_set(want && compositor_light_allow);
}

static int compositor_notices_look(void)
{
        unsigned int seq, count = 0, worst;

        if (!compositor.table)
                return 0;
        seq = __atomic_load_n(&compositor.table->issue_seq, __ATOMIC_ACQUIRE);
        if (seq == compositor_notices_seq || (seq & 1u) || !windows_issues_read(compositor.table, &compositor_notices_copy))
                return 0;
        compositor_notices_seq = seq;
        worst = windows_issues_summary(&compositor_notices_copy, &count);
        compositor_light_waiting = 0;
        for (unsigned int i = 0; i < WINDOWS_ISSUES; i++)
                compositor_light_waiting += compositor_notices_copy.issue[i].used && compositor_notices_copy.issue[i].code == WINDOWS_ISSUE_NOTIFICATION;
        if (count > compositor_notices_seen)
        {
                positive now = clock_monotonic_nanoseconds();
                if (compositor_ctl_ready(now))
                        canvas_jingle_play(&compositor_ctl, &compositor_jingle, compositor_volume_path[3], CANVAS_JINGLE_NOTICE, CTL_NONE, (long)(now / 1000000ll), 1000);
        }
        {
                unsigned int crashes = 0;
                const char *detail = null;
                for (unsigned int i = 0; i < WINDOWS_ISSUES; i++)
                        if (compositor_notices_copy.issue[i].used && compositor_notices_copy.issue[i].code == WINDOWS_ISSUE_KERNEL_PROGRAM)
                        {
                                crashes = compositor_notices_copy.issue[i].a ? compositor_notices_copy.issue[i].a : 1;
                                detail = compositor_notices_copy.issue[i].detail;
                                break;
                        }
                // A crash is the tray's notice (the count above), never a window of its own: a game's helpers (Proton's, Wine's) crash as they
                // start, and a dialog for each took the focus from the fullscreen game and forked the loop for it.
                (void)detail;
                compositor_program_crash_count = crashes;
        }
        compositor_notices_seen = count;
        return taskbar_notices_set(count > 0, worst);
}

static void compositor_volume_show(void)
{
        int changed = taskbar_volume_set(compositor_volume.present, compositor_volume.percent, compositor_volume.muted, compositor_volume.flash_until != 0);

        changed |= taskbar_mic_set(compositor_volume.present && (compositor_volume.recording || compositor_volume.mic_flash_until), compositor_volume.mic_muted);
        if (changed)
                compositor_tabs_changed();
}

static void compositor_volume_look(positive now)
{
        struct audio_state *copy = &compositor_volume.copy;

        if (compositor_volume.flash_until && now >= compositor_volume.flash_until)
                compositor_volume.flash_until = 0;
        if (compositor_volume.mic_flash_until && now >= compositor_volume.mic_flash_until)
                compositor_volume.mic_flash_until = 0;
        if (now >= compositor_volume.hold_until)
        {
                if (!compositor_volume_map() || !audio_state_read(compositor_volume.page, copy))
                        compositor_volume.present = 0, compositor_volume.recording = 0;
                else
                {
                        unsigned long percent = ((unsigned long)copy->volume * 100 + 32768) / 65536;

                        compositor_volume.present = 1, compositor_volume.percent = percent > 100 ? 100 : (int)percent;
                        compositor_volume.muted = copy->muted != 0, compositor_volume.recording = 0, compositor_volume.mic_muted = copy->input_muted != 0;
                        for (unsigned int k = 0; k < AUDIO_STATE_RECORDS; k++)
                                compositor_volume.recording += copy->capture && copy->record[k].index != 0xffffffffu && !(copy->record[k].flags & (AUDIO_STATE_MONITOR | AUDIO_STATE_CORKED)) &&
                                                               (copy->record[k].flags & AUDIO_STATE_PLAYING);
                        if (copy->seq != compositor_volume.seen_seq)
                                compositor_volume.seen_seq = copy->seq, compositor_volume.seen_at = now;
                        if (now - compositor_volume.seen_at > COMPOSITOR_VOLUME_STALE_NS)
                                compositor_volume_unmap(), compositor_volume.seen_at = now;
                }
        }
        compositor_volume.look_at = now + (compositor_volume.present ? COMPOSITOR_VOLUME_LOOK_NS : COMPOSITOR_VOLUME_FIND_NS);
        if (compositor_volume.flash_until && compositor_volume.flash_until < compositor_volume.look_at)
                compositor_volume.look_at = compositor_volume.flash_until;
        if (compositor_volume.mic_flash_until && compositor_volume.mic_flash_until < compositor_volume.look_at)
                compositor_volume.look_at = compositor_volume.mic_flash_until;
        if (compositor_volume.present && !compositor_welcome_played && !compositor_volume.muted && compositor_volume.percent > 0 && compositor_ctl_ready(now))
        {
                compositor_welcome_played = 1;
                canvas_jingle_play(&compositor_ctl, &compositor_jingle, compositor_volume_path[3], CANVAS_JINGLE_WELCOME, CTL_NONE, (long)(now / 1000000ll), 0);
        }
        compositor_volume_show();
}

void compositor_volume_write(const char *path, const char *text)
{
        (void)file_write_atomic_at(AT_FDCWD, (string_address)path, text, string_length((string_address)text), 0644);
}

static int compositor_ctl_ready(positive now)
{
        compositor_ctl.timeout_ms = COMPOSITOR_VOLUME_WAIT_MS;
        if (compositor_ctl.open)
                return 1;
        if (now < compositor_ctl_again)
                return 0;
        if (ctl_connect(&compositor_ctl, compositor_volume_path[3]) < 0)
                return compositor_ctl_again = now + COMPOSITOR_VOLUME_AGAIN_NS, 0;
        return 1;
}

static void compositor_ctl_answered(long answer, positive now)
{
        if (answer == CTL_FAILED)
        {
                ctl_disconnect(&compositor_ctl);
                compositor_ctl_again = now + COMPOSITOR_VOLUME_AGAIN_NS;
        }
}

static void compositor_volume_tell(int volume, int mute)
{
        positive now = clock_monotonic_nanoseconds();
        const char *sink = compositor_volume.copy.name;
        long answer = 0;

        if (!compositor_volume.present || !sink[0])
                return;
        if (!compositor_ctl_ready(now))
                return;
        if (volume >= 0)
                answer = ctl_set_sink_volume(&compositor_ctl, sink, (unsigned long)volume * 65536 / 100);
        if (answer >= 0 && mute >= 0)
                answer = ctl_set_sink_mute(&compositor_ctl, sink, mute);
        compositor_ctl_answered(answer, now);
}

static void compositor_volume_step(int step, int toggle)
{
        positive now = clock_monotonic_nanoseconds();
        char text[8];
        int percent, muted;

        compositor_volume_look(now);
        if (!compositor_volume.present)
                return;
        percent = compositor_volume.percent, muted = compositor_volume.muted;
        if (toggle)
                muted = !muted;
        else
        {
                percent += step;
                percent = percent < 0 ? 0 : percent > 100 ? 100 : percent;
                muted = 0;
        }
        compositor_volume_tell(percent != compositor_volume.percent ? percent : -1, muted != compositor_volume.muted ? muted : -1);
        if (percent != compositor_volume.percent)
        {
                int at = (int)positive_into_string((string_address)text, (positive)percent);

                text[at++] = '\n', text[at] = 0;
                compositor_volume_write(compositor_volume_path[1], text);
        }
        if (muted != compositor_volume.muted)
                compositor_volume_write(compositor_volume_path[2], muted ? "on\n" : "off\n");
        if ((percent != compositor_volume.percent || muted != compositor_volume.muted) && !muted && percent > 0 && compositor_ctl_ready(now))
                canvas_jingle_play(&compositor_ctl, &compositor_jingle, compositor_volume_path[3], CANVAS_JINGLE_VOLUME, CTL_NONE, (long)(now / 1000000ll), 55);
        compositor_volume.percent = percent, compositor_volume.muted = muted;
        compositor_volume.look_at = compositor_volume.flash_until = now + COMPOSITOR_VOLUME_FLASH_NS;
        compositor_volume.hold_until = now + COMPOSITOR_VOLUME_HOLD_NS;
        compositor_volume_show();
}

static void compositor_mic_step(void)
{
        positive now = clock_monotonic_nanoseconds();
        const char *source = compositor_volume.copy.input_name;
        int muted;

        compositor_volume_look(now);
        if (!compositor_volume.present || !source[0])
                return;
        muted = !compositor_volume.mic_muted;
        if (compositor_ctl_ready(now))
                compositor_ctl_answered(ctl_set_source_mute(&compositor_ctl, source, muted), now);
        compositor_volume_write(compositor_volume_path[4], muted ? "on\n" : "off\n");
        compositor_volume.mic_muted = muted;
        compositor_volume.look_at = compositor_volume.mic_flash_until = now + COMPOSITOR_VOLUME_FLASH_NS;
        compositor_volume.hold_until = now + COMPOSITOR_VOLUME_HOLD_NS;
        compositor_volume_show();
}

static void compositor_volume_key(unsigned int code, int value)
{
        if (code == CK_KEY_MICMUTE)
        {
                if (value == 1)
                        compositor_mic_step();
        }
        else if (code == CK_KEY_MUTE)
        {
                if (value == 1)
                        compositor_volume_step(0, 1);
        }
        else
                compositor_volume_step(code == CK_KEY_VOLUME_UP ? COMPOSITOR_VOLUME_STEP : -COMPOSITOR_VOLUME_STEP, 0);
}

static void compositor_settings_open(void)
{
        int row = compositor_row_named("settings");

        if (row >= 0) { compositor_reveal(row); return; }
        compositor.settings_asked++;
        compositor_script_say("tray_double");
}

static void compositor_menu_close(void);

// The launcher asked for (its button, the logo key, a swipe; the button's square already in the table): the one kept up and put away
// (WINDOW_RESIDENT) is shown at once, and its program anchors it again to the square; with none, the rules are told and start it.
static void compositor_launcher_show(void)
{
        int kept = compositor_launcher_kept();

        compositor.launcher_asked++;
        if (compositor_mobile_home(compositor_space_current_screen()))
                return;
        if (kept >= 0)
                compositor_reveal(kept);
        else
        {
                taskbar_cell_waiting(TASKBAR_LAUNCHER, "launcher", clock_monotonic_nanoseconds());
                compositor_script_say("launcher_button");
        }
}

static void compositor_launcher_open(int x, int y)
{
        compositor_menu_close();
        compositor_scenes_close();
        compositor_popups_close(-1, -1);
        compositor_button_rect(x, y, TASKBAR_LAUNCHER);
        compositor_launcher_show();
}

static int compositor_logo_tap(unsigned char *alone, unsigned int bit, int value, int others)
{
        if (!(bit & (CK_HELD_LSUPER | CK_HELD_RSUPER)))
        {
                if (value == 1)
                        *alone = 0;
                return 0;
        }
        if (value == 1)
                *alone = !others;
        else if (value == 0 && *alone)
        {
                *alone = 0;
                return !others;
        }
        return 0;
}

static void compositor_logo_act(void)
{
        int up = compositor_launcher_row();

        if (compositor_mobile_home(compositor_space_current_screen()))
                return;
        compositor_menu_close(), compositor_popups_close(-1, -1);
        if (up >= 0) { compositor_close(up), compositor_tabs_changed(); return; }
        for (compositor.band_at = 0; compositor.table && compositor.band_at < compositor_bands(); compositor.band_at++)
        {
                struct taskbar_view view = compositor_band_view();
                int x, y, w, h;

                if (!taskbar_launcher_on() || !taskbar_slot(&view, TASKBAR_LAUNCHER, &x, &y, &w, &h) || w <= 0 || h <= 0)
                        continue;
                compositor.band_at = 0;
                compositor_launcher_open(x + w / 2, y + h / 2);
                return;
        }
        compositor.band_at = 0;
}

static unsigned int compositor_modifiers(void)
{
        unsigned int held = compositor.held[COMPOSITOR_INPUTS];

        for (unsigned int at = 0; at < compositor.input_count; at++)
                held |= compositor.held[at];
        return km_held_flags(held);
}

// Built-in tiling & multi-screen chords (Super+Arrow, Super+Shift+Left/Right).
static void compositor_tile_chord(unsigned int code)
{
        static const unsigned char next[10][4] = {
            [COMPOSITOR_FLOATING]     = {COMPOSITOR_LEFT, COMPOSITOR_RIGHT, COMPOSITOR_MAXIMIZED, COMPOSITOR_FLOATING},
            [COMPOSITOR_MAXIMIZED]    = {COMPOSITOR_LEFT, COMPOSITOR_RIGHT, COMPOSITOR_MAXIMIZED, COMPOSITOR_FLOATING},
            [COMPOSITOR_LEFT]         = {COMPOSITOR_LEFT, COMPOSITOR_FLOATING, COMPOSITOR_TOP_LEFT, COMPOSITOR_BOTTOM_LEFT},
            [COMPOSITOR_RIGHT]        = {COMPOSITOR_FLOATING, COMPOSITOR_RIGHT, COMPOSITOR_TOP_RIGHT, COMPOSITOR_BOTTOM_RIGHT},
            [COMPOSITOR_ROOM]         = {COMPOSITOR_LEFT, COMPOSITOR_RIGHT, COMPOSITOR_ROOM, COMPOSITOR_FLOATING},
            [COMPOSITOR_BOTTOM]       = {COMPOSITOR_BOTTOM_LEFT, COMPOSITOR_BOTTOM_RIGHT, COMPOSITOR_MAXIMIZED, COMPOSITOR_BOTTOM},
            [COMPOSITOR_TOP_LEFT]     = {COMPOSITOR_TOP_LEFT, COMPOSITOR_TOP_RIGHT, COMPOSITOR_MAXIMIZED, COMPOSITOR_LEFT},
            [COMPOSITOR_TOP_RIGHT]    = {COMPOSITOR_TOP_LEFT, COMPOSITOR_TOP_RIGHT, COMPOSITOR_MAXIMIZED, COMPOSITOR_RIGHT},
            [COMPOSITOR_BOTTOM_LEFT]  = {COMPOSITOR_BOTTOM_LEFT, COMPOSITOR_BOTTOM_RIGHT, COMPOSITOR_LEFT, COMPOSITOR_BOTTOM_LEFT},
            [COMPOSITOR_BOTTOM_RIGHT] = {COMPOSITOR_BOTTOM_LEFT, COMPOSITOR_BOTTOM_RIGHT, COMPOSITOR_RIGHT, COMPOSITOR_BOTTOM_RIGHT},
        };
        int row = compositor.focus;
        unsigned int dir = code == CK_KEY_LEFT ? 0 : code == CK_KEY_RIGHT ? 1 : code == CK_KEY_UP ? 2 : code == CK_KEY_DOWN ? 3 : 4;
        unsigned int cur, how;

        if (row < 0 || !compositor_visible(row) || compositor.cycle)
                return;
        cur = compositor.arranged[row];
        how = cur < sizeof(next) / sizeof(next[0]) && dir < 4 ? next[cur][dir] : cur;
        if (how != cur)
                how == COMPOSITOR_FLOATING ? compositor_float(row) : compositor_arrange(row, how);
}

static void compositor_screen_chord(unsigned int code)
{
        int row = compositor.focus, from, to = -1, right = code == CK_KEY_RIGHT, keep[4];
        long long best = -1, level = 0;
        unsigned int count, how;
        const int (*screens)[4] = compositor_screens(&count);

        if (row < 0 || !compositor_visible(row) || compositor.cycle || count < 2)
                return;
        from = compositor_screen_of(row);
        for (unsigned int at = 0; at < count; at++)
        {
                const int *s = screens[at], *f = screens[from];
                long long gap = right ? (long long)s[0] - (f[0] + f[2]) : (long long)f[0] - (s[0] + s[2]);
                long long off = compositor_abs64(((long long)s[1] * 2 + s[3]) - ((long long)f[1] * 2 + f[3]));

                if ((int)at != from && gap >= 0 && (best < 0 || gap < best || (gap == best && off < level)))
                        best = gap, level = off, to = (int)at;
        }
        if (to < 0)
                return;
        if (compositor.spaces.ready && compositor.fullscreen[row] && compositor.row_space[row])
        {
                compositor_space_move_to_screen(compositor.row_space[row], to);
                return;
        }
        how = compositor.arranged[row];
        compositor_row_saved_get(row, keep);
        compositor_screen_carry(screens[from], screens[to], &keep[0], &keep[1], keep[2], keep[3]);
        compositor_row_saved_set(row, keep);
        if (how == COMPOSITOR_FLOATING)
        {
                int rect[4] = {compositor.x[row], compositor.y[row], (int)compositor.w[row], (int)compositor.h[row]};

                compositor_screen_carry(screens[from], screens[to], &rect[0], &rect[1], rect[2], rect[3]);
                compositor_set_rect(row, COMPOSITOR_FLOATING, rect);
        }
        else
                compositor_arrange_on(row, how == COMPOSITOR_ROOM ? COMPOSITOR_MAXIMIZED : how, to);
        if (compositor.spaces.ready && !compositor_row_space_exempt(row))
        {
                struct compositor_space *act = compositor_space_find(compositor.spaces.active[to]);
                unsigned int dst_sid = act && act->kind == COMPOSITOR_SPACE_DESKTOP ? act->id : compositor_space_first_desktop(to);
                if (dst_sid)
                {
                        compositor.row_space[row] = dst_sid;
                        if (!act || act->id != dst_sid)
                                compositor_space_activate(to, dst_sid);
                        compositor_tabs_changed();
                }
        }
}

#ifdef CONFIG_MOONWATER_WAYLAND
static int compositor_wl_key(unsigned int code, int value);
static int compositor_wl_locked(void);
static void compositor_wl_counts(int dx, int dy, int udx, int udy, positive now);
static void compositor_wl_hold_keep(void);
static void compositor_wl_input(void);
static int compositor_wl_suspends(unsigned int code, int value, int super);
static int compositor_wl_key_row(void);
#else
static int compositor_wl_locked(void) { return 0; }
static int compositor_wl_key_row(void) { return -1; }
#endif

/*
        The person's Super, a fixed event of the pointer's rules (window_rules.h wr_free_event): the pointer is freed, its hold let go of at
        the turn's end (compositor_wl_hold_judge) and no client's hidden cursor shown (compositor_asked_shape); or, freed, given back. The
        pointer is drawn as it now is at once.
*/
static void compositor_pointer_super(void)
{
        wr_free_event(&compositor_pointer_free, WR_FREE_SUPER, compositor_wl_key_row());
        compositor_motion();
}

static int compositor_fullscreen_key(int super, int alone)
{
        int row = compositor.focus;

        if (row < 0 || row >= COMPOSITOR_ROWS || !compositor_visible(row) || (!super && !alone))
                return 0;
#ifdef CONFIG_MOONWATER_WAYLAND
        if (!super && wayland_row_owner(row) >= 0)
                return 0;
#endif
        return 1;
}

// Protocol-neutral input override registry (e.g. Steam/Proton overlay).
#define COMPOSITOR_INPUT_OVERRIDES_MAX 4
static struct { compositor_input_override_fn fn; void *ctx; } compositor_input_override_list[COMPOSITOR_INPUT_OVERRIDES_MAX];

static int compositor_input_override_register(compositor_input_override_fn fn, void *ctx)
{
        if (!fn || compositor_input_overrides >= COMPOSITOR_INPUT_OVERRIDES_MAX)
                return -1;
        for (unsigned int i = 0; i < compositor_input_overrides; i++)
                if (compositor_input_override_list[i].fn == fn && compositor_input_override_list[i].ctx == ctx)
                        return 0;
        compositor_input_override_list[compositor_input_overrides].fn = fn;
        compositor_input_override_list[compositor_input_overrides++].ctx = ctx;
        return 0;
}

static int compositor_input_override_run(int row, struct compositor_input_override_event *ev, int max_mode)
{
        int best = 0;

        if (!compositor_input_overrides || !compositor.table || row < 0 || row >= COMPOSITOR_ROWS)
                return 0;
        ev->row = row, ev->pid = __atomic_load_n(&compositor.table->pid[row], __ATOMIC_ACQUIRE);
        for (unsigned int i = 0; i < compositor_input_overrides; i++)
        {
                int r = compositor_input_override_list[i].fn(compositor_input_override_list[i].ctx, ev);

                if (max_mode)
                        best = r > best ? r : best;
                else if (r)
                        return 1;
        }
        return best;
}

static int compositor_input_override_query(int row)
{
        struct compositor_input_override_event ev = {.kind = COMPOSITOR_OVERRIDE_QUERY};
        return compositor_input_override_run(row, &ev, 1);
}

static int compositor_input_override_key(int row, unsigned int code, int value, unsigned int modifiers)
{
        struct compositor_input_override_event ev = {.kind = COMPOSITOR_OVERRIDE_KEY, .flags = modifiers, .a = (int)code, .b = value};
        return compositor_input_override_run(row, &ev, 0);
}

static int compositor_input_override_pointer(int row, unsigned int type, unsigned int flags, int a, int b)
{
        struct compositor_input_override_event ev = {.kind = COMPOSITOR_OVERRIDE_POINTER, .ev_type = type, .flags = flags, .a = a, .b = b};

        if (row >= 0 && row < COMPOSITOR_ROWS)
                ev.width = (int)compositor.w[row], ev.height = (int)compositor.h[row];
        return compositor_input_override_run(row, &ev, 0);
}

static int compositor_steam_passes(unsigned int code, int value, unsigned int modifiers, unsigned int chord)
{
        static unsigned char passed[32];
        unsigned char mask = (unsigned char)(1u << (code & 7)), *bit = &passed[(code >> 3) & 31];
        int pass;

        if (code >= 256)
                return 0;
        if (value != 1)
                return pass = (*bit & mask) != 0, (!value ? (void)(*bit &= (unsigned char)~mask) : (void)0), pass;
        pass = (code == CK_KEY_ESC && (modifiers & WINDOW_KEY_SUPER)) || (chord == WINDOW_KEY_ALT && code == CK_KEY_TAB) ||
               ((code == CK_KEY_LEFT || code == CK_KEY_RIGHT || code == CK_KEY_UP) &&
                ((modifiers & WINDOW_KEY_SUPER) || ((modifiers & WINDOW_KEY_CONTROL) && (modifiers & WINDOW_KEY_ALT))));
        for (unsigned int at = 0; !pass && at < compositor_keys.count; at++)
                pass = code == compositor_keys.code[at] &&
                       (modifiers & (WINDOW_KEY_SHIFT | WINDOW_KEY_CONTROL | WINDOW_KEY_ALT | WINDOW_KEY_SUPER)) == compositor_keys.modifiers[at];
        *bit = pass ? (unsigned char)(*bit | mask) : (unsigned char)(*bit & ~mask);
        return pass;
}

static int compositor_space_chord(unsigned int code, int value, unsigned int mods4)
{
        int nav = mods4 == WINDOW_KEY_SUPER || mods4 == (WINDOW_KEY_CONTROL | WINDOW_KEY_ALT) || mods4 == (WINDOW_KEY_CONTROL | WINDOW_KEY_SUPER);
        int move = mods4 == (WINDOW_KEY_CONTROL | WINDOW_KEY_ALT | WINDOW_KEY_SHIFT) ||
                   mods4 == (WINDOW_KEY_CONTROL | WINDOW_KEY_SUPER | WINDOW_KEY_SHIFT);
        int screen_move = mods4 == (WINDOW_KEY_CONTROL | WINDOW_KEY_ALT | WINDOW_KEY_SUPER);

        if (nav && code == CK_KEY_UP)
                return value == 1 ? compositor_scenes_toggle(compositor_space_current_screen()) : (void)0, 1;
        if (nav && code == CK_KEY_DOWN && compositor.scenes.open)
                return value == 1 ? compositor_scenes_close() : (void)0, 1;
        if (nav && (code == CK_KEY_LEFT || code == CK_KEY_RIGHT))
                return value == 1 ? compositor_space_step(compositor_space_current_screen(), code == CK_KEY_RIGHT ? 1 : -1) : (void)0, 1;
        if (mods4 != WINDOW_KEY_SUPER && nav && code >= 2 && code <= 10)
                return value == 1 ? compositor_space_switch_index(compositor_space_current_screen(), (int)(code - 2)) : (void)0, 1;
        if (mods4 != WINDOW_KEY_SUPER && nav && code == 49) // N: new desktop Space
                return value == 1 ? (void)compositor_space_add_id(compositor_space_current_screen(), 1) : (void)0, 1;
        if (mods4 != WINDOW_KEY_SUPER && nav && code == 17) // W: close current desktop Space
                return value == 1 ? compositor_space_remove_active(compositor_space_current_screen()) : (void)0, 1;
        if (move && (code == CK_KEY_LEFT || code == CK_KEY_RIGHT))
                return value == 1 ? compositor_space_move_row_step(compositor.focus, code == CK_KEY_RIGHT ? 1 : -1) : (void)0, 1;
        if (move && code >= 2 && code <= 10)
                return value == 1 ? compositor_space_move_row_index(compositor.focus, (int)(code - 2)) : (void)0, 1;
        if (screen_move && (code == CK_KEY_LEFT || code == CK_KEY_RIGHT))
                return value == 1 ? compositor_space_move_active_screen(compositor_space_current_screen(), code == CK_KEY_RIGHT) : (void)0, 1;
        return 0;
}

static int compositor_key_chord(unsigned int code, int value, unsigned int modifiers, unsigned int chord, unsigned int mods4)
{
        if (compositor.scenes.open && value == 1 && code == CK_KEY_ESC)
        {
                compositor_scenes_close();
                return 1;
        }
        if (compositor_scenes_key(code, value, mods4))
                return 1;
        if (compositor_wall_editing() && value == 1 && code == CK_KEY_ESC)
        {
                // The wheel's field typing gives its keys back first; Escape again shuts the editor.
                if (!compositor_wall_editor_escape())
                        compositor_wall_edit(-1, 0);
                return 1;
        }
        for (unsigned int k = 0; k < compositor_keys.count; k++)
                if (code == compositor_keys.code[k] && mods4 == compositor_keys.modifiers[k])
                {
                        if (value == 1)
                                compositor_menu_close(), compositor_popups_close(-1, -1), compositor_script_say(compositor_keys.chord[k]);
                        return 1;
                }
        if (!compositor.cycle && compositor_space_chord(code, value, mods4))
                return 1;
        if (mods4 == (WINDOW_KEY_SUPER | WINDOW_KEY_ALT) && (code == CK_KEY_LEFT || code == CK_KEY_RIGHT || code == CK_KEY_UP || code == CK_KEY_DOWN))
                return value == 1 ? compositor_tile_chord(code) : (void)0, 1;
        if (mods4 == (WINDOW_KEY_SUPER | WINDOW_KEY_SHIFT) && (code == CK_KEY_LEFT || code == CK_KEY_RIGHT))
                return value == 1 ? compositor_screen_chord(code) : (void)0, 1;
        // Super+Ctrl+O: the keyboard on the screen, asked for or put away (the chord Windows has for its own).
        if (mods4 == (WINDOW_KEY_SUPER | WINDOW_KEY_CONTROL) && code == 24)
                return value == 1 ? compositor_osk_toggle() : (void)0, 1;
        if (code == CK_KEY_F11 && !compositor.cycle && compositor_fullscreen_key(mods4 == WINDOW_KEY_SUPER, mods4 == 0))
                return value == 1 ? compositor_fullscreen_toggle(compositor.focus) : (void)0, 1;
        return ((chord & ~WINDOW_KEY_SHIFT) == (WINDOW_KEY_ALT | WINDOW_KEY_CONTROL) && code == CK_KEY_BACKSPACE) ||
               ((modifiers & WINDOW_KEY_ALT) && compositor.cycle);
}

/* the kit's globe press (ui.c, taskbar_globe_*) and the globe's drag (below): declared here for the key path, which comes first */
static void taskbar_globe_down(int x, int y, int axis_at, int away);
static int taskbar_globe_move(int x, int y, int axis_at, int scale);
static long taskbar_globe_velocity(void);
static int taskbar_globe_up(b32 cancelled);
static int taskbar_globe_held(void);
static void compositor_globe_cancel(void);
static void compositor_globe_move(void);
static void compositor_globe_release(int x, int y);
static int compositor_menu_key(unsigned int code, int value, unsigned int mods4);
// The desktop's icons (ui/icons.c): a press on the bare desktop, and a key while an icon has the keys and no window does.
static int icons_press(unsigned int code, int x, int y);
static int icons_key(unsigned int code, int value, unsigned int modifiers);
static void icons_shortcut_pick(void); // the desktop menu's Add desktop shortcut: Files' picker of what it opens
static int icons_right_press(int x, int y, int *is_drive, int *can_open);
static void icons_open_chosen(void);
static void icons_remove_chosen(void);
static void icons_eject_chosen(void);
static int icons_drag_preview_paint(int action, unsigned int items, unsigned int kind, int on_desktop, const p8 *uris, positive uri_len,
                                    unsigned int **pixels_io, unsigned long *bytes_io, unsigned long *pitch_out, int *w_out, int *h_out);

// The keys a phone's own buttons send for its navigation (linux/input-event-codes.h): Back, and Home. In mobile mode Back is
// Escape, which every window of the kit takes as back or cancel, and Home goes to the home screen (mobile.c).
#define COMPOSITOR_KEY_BACK 158u
#define COMPOSITOR_KEY_HOMEPAGE 172u

static void compositor_key(unsigned int at, unsigned int code, int value, positive reported)
{
        unsigned int bit, characters[2] = {0, 0}, flags, modifiers, chord, mods4;
        int count, target;

        if (compositor.mobile && (code == COMPOSITOR_KEY_BACK || code == COMPOSITOR_KEY_HOMEPAGE))
        {
                static b32 back_took; // the press of Back that put the keyboard away: its repeats and its release are its too
                if (code == COMPOSITOR_KEY_HOMEPAGE)
                {
                        if (value == 1)
                                compositor_mobile_home(compositor_space_current_screen());
                        return;
                }
                // Back with the keyboard on the screen up puts it away and lets its field go, as a tap off it does, and goes no further:
                // the window under it is not sent back.
                if (code == COMPOSITOR_KEY_BACK && value == 1 && compositor.osk_shown)
                        back_took = 1, compositor_osk_dismiss(-1);
                if (code == COMPOSITOR_KEY_BACK && back_took)
                {
                        back_took = value != 0;
                        return;
                }
                code = CK_KEY_ESC;
        }
        bit = km_held_bit(code);
        taskbar_moon_seen(clock_monotonic_nanoseconds());
        if (value == 1)
                compositor_keytrace_read(code, reported, clock_monotonic_nanoseconds());
        if (code == CK_KEY_ESC && value == 1 && taskbar_globe_held())
        {
                compositor_globe_cancel();
                return;
        }
        if (code == CK_KEY_ESC && value)
        {
                if (compositor.drag >= 0 || compositor.resize >= 0) { if (value == 1) { compositor_hold_cancel(); compositor_scenes_auto_close(); } return; }
                if (compositor_dnd_escape(value))
                        return;
        }
        if (compositor.assist_armed && value == 1 && !bit)
                if (compositor_assist_close(), code == CK_KEY_ESC)
                        return;
        if (bit)
                compositor.held[at] = value ? (unsigned char)(compositor.held[at] | bit) : (unsigned char)(compositor.held[at] & ~bit);
        // Super alone: the launcher, and always the pointer freed or given back (compositor_pointer_super). Read here, before the shortcuts
        // inhibitor a game holds is asked (compositor_wl_suspends), so no game swallows it.
        if (compositor_logo_tap(&compositor.logo_alone, bit, value,
                                (compositor_modifiers() & (WINDOW_KEY_SHIFT | WINDOW_KEY_CONTROL | WINDOW_KEY_ALT | WINDOW_KEY_ALTGR)) != 0))
                compositor_logo_act(), compositor_pointer_super();
        if (bit)
        {
                if (compositor.drag >= 0)
                        compositor_preview(compositor.drag);
                compositor_dnd_keys();
        }
        modifiers = compositor_modifiers();
        chord = modifiers & (WINDOW_KEY_SHIFT | WINDOW_KEY_CONTROL | WINDOW_KEY_ALT);
        mods4 = chord | (modifiers & WINDOW_KEY_SUPER);
        if (!bit && compositor_menu_key(code, (int)value, mods4))
                return;
        if (!compositor_steam_passes(code, (int)value, modifiers, chord) &&
            compositor_input_overrides && compositor_input_override_key(compositor.focus, code, (int)value, modifiers))
        {
                if ((bit & (CK_HELD_ALT | CK_HELD_ALTGR)) && !(modifiers & WINDOW_KEY_ALT) && compositor.cycle)
                        compositor_focus_commit();
                return;
        }
        if (bit & (CK_HELD_ALT | CK_HELD_ALTGR))
        {
                if (!(modifiers & WINDOW_KEY_ALT) && compositor.cycle)
                        compositor_focus_commit();
#ifdef CONFIG_MOONWATER_WAYLAND
                compositor_wl_key(code, value);
#endif
                return;
        }
#ifdef CONFIG_MOONWATER_WAYLAND
        if (!bit)
        {
                int suspended = compositor_wl_suspends(code, value, (modifiers & WINDOW_KEY_SUPER) != 0);

                if (suspended == 2)
                        return;
                if (suspended == 1 && code != CK_KEY_MUTE && code != CK_KEY_VOLUME_DOWN && code != CK_KEY_VOLUME_UP && code != CK_KEY_MICMUTE)
                        { compositor_wl_key(code, value); return; }
        }
#endif
        if (chord == WINDOW_KEY_ALT && code == CK_KEY_TAB) { if (value) compositor_focus_step(); return; }
        if (chord == WINDOW_KEY_ALT && !compositor.cycle && (code == CK_KEY_F4 || code == CK_KEY_F9))
                { if (value == 1) code == CK_KEY_F4 ? compositor_close(compositor.focus) : compositor_minimize_row(compositor.focus); return; }
        if (!(modifiers & (WINDOW_KEY_CONTROL | WINDOW_KEY_ALT | WINDOW_KEY_SUPER)) &&
            (code == CK_KEY_MUTE || code == CK_KEY_VOLUME_DOWN || code == CK_KEY_VOLUME_UP || code == CK_KEY_MICMUTE))
        {
                if (value)
                        compositor_volume_key(code, value);
                return;
        }
        if (compositor_key_chord(code, value, modifiers, chord, mods4))
                return;
#ifdef CONFIG_MOONWATER_WAYLAND
        if (compositor_wl_key(code, value))
                return;
#endif
        if ((count = compositor_keymap_event(&compositor.keymap, code, value, modifiers, characters)) < 0)
                return;
        // The wallpaper editor's colour wheel has the keys while the editor is open (wallpaper.c), not the window under its veil.
        if (compositor_wall_editor_key(code, (int)value, modifiers, characters, count))
                return;
        if (compositor.focus < 0 && icons_key(code, (int)value, modifiers))
                return;
        if (compositor.focus < 0)
                compositor_refocus();
        if (compositor.focus < 0)
                return;
        target = compositor_popup_top(compositor.focus);
        if (code < 256)
        {
                unsigned char mask = (unsigned char)(1u << (code & 7)), *down = &compositor.keys_down[code >> 3];

                if (value == 1)
                {
                        if (compositor.keys_to != target)
                                compositor_keys_release();
                        *down |= mask, compositor.keys_to = target;
                }
                else if (!(*down & mask))
                        return;
                else
                        target = compositor.keys_to, (!value ? (void)(*down &= (unsigned char)~mask) : (void)0);
        }
        flags = modifiers | (value ? WINDOW_KEY_DOWN : 0) | (value == 2 ? WINDOW_KEY_REPEAT : 0);
        for (int each = 0; each < (count ? count : 1); each++)
                compositor_post(target, WINDOW_EVENT_KEY, flags, (int)code, (int)characters[each]);
        if (value == 1)
                compositor_latency(2, reported, clock_monotonic_nanoseconds());
}

static void compositor_pointer_sync(void)
{
        struct compositor_predict *track = &compositor.predict[compositor.owner];

        if (compositor.pointer_x != compositor.shown_x || compositor.pointer_y != compositor.shown_y)
                compositor.real_x = compositor.pointer_x, compositor.real_y = compositor.pointer_y,
                compositor.accel_x = compositor.accel_y = 0, track->lead_x = track->lead_y = 0;
}

static void compositor_pointer_shown(void)
{
        struct compositor_predict *track = &compositor.predict[compositor.owner];
        unsigned int count;
        const int (*screens)[4] = compositor_screens(&count);

        compositor.pointer_x = (int)(compositor.real_x + (compositor.at_real ? 0 : compositor_predict_px(track->lead_x)));
        compositor.pointer_y = (int)(compositor.real_y + (compositor.at_real ? 0 : compositor_predict_px(track->lead_y)));
        compositor_screen_keep_point(screens, count, compositor.real_x, compositor.real_y, &compositor.pointer_x, &compositor.pointer_y);
        compositor.shown_x = compositor.pointer_x, compositor.shown_y = compositor.pointer_y;
}

static void compositor_pointer_clamp(void)
{
        unsigned int count;
        const int (*screens)[4] = compositor_screens(&count);
        int nowhere = -2147483647 - 1;

        compositor_pointer_sync();
        compositor_screen_keep_point(screens, count, compositor.absolute ? nowhere : compositor.kept_x,
                                     compositor.absolute ? nowhere : compositor.kept_y, &compositor.real_x, &compositor.real_y);
        compositor.kept_x = compositor.real_x, compositor.kept_y = compositor.real_y, compositor.absolute = 0;
        compositor_pointer_shown();
}

static int compositor_shaken(int delta, unsigned long long now) { return compositor_shake(&compositor.shake, delta, now) && !compositor.cursor.shake_off; }

static void compositor_magnify(positive now)
{
        compositor.cursor.magnify = 0, compositor.cursor.magnified = 1;
        compositor.cursor.magnified_until = now + (compositor.cursor.shake_ns ? compositor.cursor.shake_ns : COMPOSITOR_MAGNIFIED_NS);
}

static void compositor_pointer_to(int row)
{
        int x, y;

        compositor_window_point(row, compositor.pointer_x, compositor.pointer_y, &x, &y);
        compositor.told_row = compositor_post(row, WINDOW_EVENT_MOTION, 0, x, y) ? row : COMPOSITOR_NONE;
        compositor.told_x = x, compositor.told_y = y;
}

#ifdef CONFIG_MOONWATER_WAYLAND
static int compositor_picture_poll(int row);
#endif
#define CP_CLIENT_SHAPES 1

static int compositor_asked_shape(int row)
{
        // The client's cursor as the rules judged it where it is chosen (wl_ext_asked_shape, window_rules.h's WR_EV_HIDE rows): -2, none, only
        // for the window with the keys hiding its own pointer; a hide refused comes back as the arrow, drawn whoever asked for the hide.
        int asked = compositor_wl_asked_shape(row);
        unsigned int shape;

        if (asked == -2 || (asked >= 0 && CP_CLIENT_SHAPES))
                return asked;
        if (!compositor.table || row < 0 || row >= COMPOSITOR_ROWS)
                return -1;
        shape = __atomic_load_n(&compositor.table->pointer_shape[row], __ATOMIC_ACQUIRE);
        return shape < CP_SHAPES ? (int)shape : CP_ARROW;
}

static int compositor_slot_band(int x, int y, int tabs, int *slot)
{
        int found = -1, reach = tabs && compositor.touching ? COMPOSITOR_FINGER_TARGET * compositor.scale / 100 : 0;

        for (compositor.band_at = 0; compositor.table && compositor.band_at < compositor_bands() && found < 0; compositor.band_at++)
        {
                struct taskbar_view view = compositor_band_view();
                int hit = taskbar_hit_reach(&view, x, y, reach);

                if (hit == TASKBAR_LAUNCHER || (tabs && hit >= 0))
                        found = compositor.band_at, *slot = hit;
        }
        compositor.band_at = 0;
        return found;
}

const char *compositor_settings_root = "";

int compositor_row_write(const char *path, const char *word)
{
        const struct settings_row *row = setting_by_path((string_address)path);
        p8 kept[32];
        long value;
        char where[160], line[40];
        positive length;

        if (!row || !setting_parse(row, (string_address)word, kept, sizeof(kept) - 1, &value))
                return 0;
        string_copy_bounded((p8 *)where, (string_address)compositor_settings_root, sizeof(where));
        string_append_bounded((p8 *)where, (string_address)path, sizeof(where));
        string_copy_bounded((p8 *)line, kept, sizeof(line) - 1);
        length = string_length((string_address)line), line[length++] = '\n';
        return file_write_atomic_at(AT_FDCWD, (string_address)where, line, length, 0644) ? 1 : 0;
}

static unsigned char compositor_menu_down;
static int compositor_menu_inside;

static void compositor_menu_close(void)
{
        int rect[4];

        compositor_menu_down = 0;
        compositor_menu_inside = 0;
        if (!taskbar_menu_rect(rect))
                return;
        compositor_tray_menu_gone();
        compositor_moon_menu_damage(), taskbar_menu_shut();
}

static void compositor_menu_open(int x, int y)
{
        int slot = TASKBAR_HIT_NONE, band = compositor_slot_band(x, y, 1, &slot);
        struct taskbar_view view;

        compositor_menu_close();
        if (band < 0)
                return;
        compositor.band_at = band, view = compositor_band_view(), compositor_menu.band = band, compositor_menu.drawn = 0;
        if (slot == TASKBAR_LAUNCHER ? taskbar_menu_open(&view) : taskbar_tab_menu_open(&view, slot))
        {
                if (compositor.hover >= 0)
                        compositor_pointer_leave(compositor.hover), compositor.hover = COMPOSITOR_NONE;
                compositor_moon_menu_damage();
        }
        compositor.band_at = 0;
}

// The screen the desktop's menu was opened on: Change wallpaper opens the editor on its Scene.
static int compositor_desk_screen;

// A right press on the desktop (a finger's long press, a pad's second button): an icon's menu on an icon, or the desktop's menu on bare desktop.
static void compositor_desk_menu_open(int x, int y)
{
        unsigned int count;
        const int (*screens)[4] = compositor_screens(&count);
        int screen = compositor_screen_at(screens, count, x, y), is_drive = 0, can_open = 0, hit;
        struct taskbar_view view;

        compositor_menu_close();
        if (screen < 0)
                return;
        hit = icons_right_press(x, y, &is_drive, &can_open);
        compositor.band_at = screen < compositor_bands() ? screen : 0, view = compositor_band_view();
        compositor_menu.band = compositor.band_at, compositor_menu.drawn = 0, compositor_desk_screen = screen;
        if (hit ? taskbar_icon_menu_open(&view, x, y, screens[screen], compositor.touching, is_drive, can_open)
                : taskbar_desk_menu_open(&view, x, y, screens[screen], compositor.touching))
        {
                if (compositor.hover >= 0)
                        compositor_pointer_leave(compositor.hover), compositor.hover = COMPOSITOR_NONE;
                compositor_moon_menu_damage();
        }
        compositor.band_at = 0;
}

static void compositor_menu_chose(int id)
{
        if (id >= TASKBAR_MENU_TRAY_PLACE) // a tray menu's row: the tray puts its menu away itself, or opens a level in its place
                return compositor_tray_chose(id);
        compositor_menu_close();
        if (id == TASKBAR_MENU_SETTINGS)
                compositor_settings_open();
        else if (id == TASKBAR_MENU_CLOCK && compositor_row_write(SETTING_CLOCK_FORMAT_PATH, taskbar_clock_other()))
                taskbar_clock_turn(), compositor_tabs_changed();
        else if (id == TASKBAR_MENU_WALLPAPER)
                compositor_wall_edit(compositor_desk_screen, 1);
        else if (id == TASKBAR_MENU_SHORTCUT)
                icons_shortcut_pick();
        else if (id == TASKBAR_MENU_ICON_OPEN)
                icons_open_chosen();
        else if (id == TASKBAR_MENU_ICON_REMOVE)
                icons_remove_chosen();
        else if (id == TASKBAR_MENU_ICON_EJECT)
                icons_eject_chosen();
        else if (id >= TASKBAR_MENU_EXIT)
                taskbar_tab_chose(id);
}

/*
        A key while a menu of the band's or the desktop's is up is the menu's (the kit's menu keys, ui_popmenu_event): the arrows, Home,
        End and the pages move through it, Enter or Space chooses, Escape puts it away. Its release is the menu's too, so no window is
        let go of a key it never had; a key with Ctrl, Alt or the logo, and any other key, goes on as it would.
*/
static unsigned char compositor_menu_keys[32];

static int compositor_menu_key(unsigned int code, int value, unsigned int mods4)
{
        unsigned char mask = (unsigned char)(1u << (code & 7));
        int rect[4], answer;

        if (code >= 256)
                return 0;
        if (!value)
        {
                if (!(compositor_menu_keys[code >> 3] & mask))
                        return 0;
                compositor_menu_keys[code >> 3] &= (unsigned char)~mask;
                return 1;
        }
        if ((mods4 & (WINDOW_KEY_CONTROL | WINDOW_KEY_ALT | WINDOW_KEY_SUPER)) || !taskbar_menu_rect(rect) ||
            !(code == CK_KEY_ESC || code == 28 || code == 96 || code == 57 || (code >= 102 && code <= 109))) // Escape, Enter, Space; Home to Page Down
                return 0;
        compositor_menu_keys[code >> 3] |= mask;
        answer = taskbar_menu_hand(WINDOW_EVENT_KEY, WINDOW_KEY_DOWN, (int)code, 0, 0, 0);
        compositor_damage(rect[0], rect[1], rect[2], rect[3]);
        if (answer < 0)
                compositor_menu_close();
        else if (answer > 0)
                compositor_menu_chose(answer);
        return 1;
}

/* ---- the globe's drag (C8): the press is the kit's (taskbar_globe_*), the drag drives the Scenes overview's drag ---- */
#include "scenes.h" // the drag API (its own include guard; scenes.c includes it again later)

static int compositor_globe_began, compositor_globe_screen, compositor_globe_up; // the launcher row as the press found it

// The globe's axis, along the band's normal, and away: +1 where the axis grows away from the band, else -1.
static void compositor_globe_axis(int x, int y, int *axis, int *away)
{
        unsigned int pos = taskbar_position();

        *axis = pos == TASKBAR_LEFT || pos == TASKBAR_RIGHT ? x : y;
        *away = pos == TASKBAR_TOP || pos == TASKBAR_LEFT ? 1 : -1;
}

// The drag's progress, 0 at the band's edge to COMPOSITOR_SCENES_PROGRESS_ONE at the screen's middle (scenes.h).
static int compositor_globe_progress(int x, int y)
{
        int sx, sy, sw, sh, thick, edge, middle, at;
        unsigned int pos = taskbar_position();

        compositor_output_rect(compositor_globe_screen, &sx, &sy, &sw, &sh);
        thick = taskbar_thick(compositor_output_scale(compositor_globe_screen));
        if (pos == TASKBAR_LEFT || pos == TASKBAR_RIGHT)
                at = x, edge = pos == TASKBAR_LEFT ? sx + thick : sx + sw - thick, middle = sx + sw / 2;
        else
                at = y, edge = pos == TASKBAR_TOP ? sy + thick : sy + sh - thick, middle = sy + sh / 2;
        if (edge == middle)
                return 0;
        return (int)compositor_clamp64((long long)(at - edge) * COMPOSITOR_SCENES_PROGRESS_ONE / (middle - edge), 0, COMPOSITOR_SCENES_PROGRESS_ONE);
}

// The drag's velocity, px/s, positive away from the band's edge.
static int compositor_globe_velocity(int away)
{
        return (int)(taskbar_globe_velocity() * away);
}

// A report of the held globe: the press latches as a drag away from the band, which begins the overview's drag; each report moves it.
static void compositor_globe_move(void)
{
        int axis, away;

        compositor_globe_axis(compositor.pointer_x, compositor.pointer_y, &axis, &away);
        if (!taskbar_globe_move(compositor.pointer_x, compositor.pointer_y, axis, compositor.scale))
                return;
        if (!compositor_globe_began)
                compositor_globe_began = 1, compositor_scenes_drag(COMPOSITOR_SCENES_DRAG_BEGIN, compositor_globe_screen, 0, 0);
        compositor_scenes_drag(COMPOSITOR_SCENES_DRAG_MOVE, compositor_globe_screen, compositor_globe_progress(compositor.pointer_x, compositor.pointer_y),
                               compositor_globe_velocity(away));
}

// The globe's release: a drag ends the overview's drag (END decides); a tap opens the launcher, as a tap always did.
static void compositor_globe_release(int x, int y)
{
        int axis, away, ended;

        compositor_globe_axis(x, y, &axis, &away);
        if (compositor_globe_began)
                compositor_scenes_drag(COMPOSITOR_SCENES_DRAG_END, compositor_globe_screen, compositor_globe_progress(x, y), compositor_globe_velocity(away));
        ended = taskbar_globe_up(0);
        compositor_globe_began = 0;
        if (ended != 0)
                return;
        // The row is the one the press found: the press may have closed it already (a window that dismisses, pressed elsewhere).
        if (compositor_globe_up >= 0)
                compositor_close(compositor_globe_up), compositor_tabs_changed();
        else if (taskbar_launcher_on())
                compositor_launcher_open(x, y);
}

// Escape with the globe held: the press is dropped; a latched drag is ended at progress 0, which cancels the overview's drag.
static void compositor_globe_cancel(void)
{
        taskbar_down_set(0, 0);
        if (taskbar_globe_up(1) == 1 && compositor_globe_began)
                compositor_scenes_drag(COMPOSITOR_SCENES_DRAG_END, compositor_globe_screen, 0, 0);
        compositor_globe_began = 0;
}

static int compositor_band_hand(unsigned int code, int down)
{
        int x = compositor.pointer_x, y = compositor.pointer_y, rect[4];

        if (taskbar_menu_rect(rect))
        {
                int inside = x >= rect[0] && x < rect[0] + rect[2] && y >= rect[1] && y < rect[1] + rect[3];
                unsigned int bit = code - COMPOSITOR_BTN_LEFT < 8 ? 1u << (code - COMPOSITOR_BTN_LEFT) : 0u;

                if (inside || (!down && (compositor_menu_down & bit)))
                {
                        unsigned int flags = down ? WINDOW_KEY_DOWN : (!inside ? WINDOW_KEY_CANCEL : 0u);
                        int answer;

                        if (down)
                                compositor_menu_down |= (unsigned char)bit;
                        else
                                compositor_menu_down &= (unsigned char)~bit;
                        answer = taskbar_menu_hand(WINDOW_EVENT_BUTTON, flags, (int)code, 0, x, y);
                        compositor_damage(rect[0], rect[1], rect[2], rect[3]);
                        if (answer < 0)
                                compositor_menu_close();
                        else if (answer > 0)
                                compositor_menu_chose(answer);
                        return 1;
                }
                if (down)
                        return compositor_menu_close(), 1;
        }
        else
                compositor_menu_down = 0;
        if (!down && code == COMPOSITOR_BTN_LEFT && taskbar_globe_held())
                return compositor_globe_release(x, y), 1;
        return 0;
}

static void compositor_motion(void)
{
        int under, tab, rect[4], held, of, asked, dnd_shape = -1;
        unsigned int zone;
        positive now = clock_monotonic_nanoseconds();

        compositor_pointer_clamp();
        if (unlikely(compositor_access_dwells))
                compositor_access_dwell_moved();
        under = compositor_under(compositor.pointer_x, compositor.pointer_y, &tab);
        taskbar_moon_seen(now);
        compositor_peek_motion(tab, now);
        if (taskbar_globe_held())
                compositor_globe_move();
        if (taskbar_menu_rect(rect))
        {
                int inside = compositor.pointer_x >= rect[0] && compositor.pointer_x < rect[0] + rect[2] &&
                             compositor.pointer_y >= rect[1] && compositor.pointer_y < rect[1] + rect[3];
                if (inside || compositor_menu_inside || compositor_menu_down)
                        taskbar_menu_hand(WINDOW_EVENT_MOTION, 0, 0, 0, compositor.pointer_x, compositor.pointer_y),
                        compositor_damage(rect[0], rect[1], rect[2], rect[3]);
                compositor_menu_inside = inside;
        }
        else
                compositor_menu_inside = 0;
        held = compositor.resize < 0 && compositor.drag < 0 ? compositor.grab : COMPOSITOR_NONE;
        zone = compositor.resize >= 0 || compositor.drag >= 0 || under < 0 || held >= 0 ? 0
               : compositor_edge_zone(under, compositor.pointer_x, compositor.pointer_y);
        of = held >= 0 ? held : compositor.resize < 0 && compositor.drag < 0 && under >= 0 && !zone ? under : COMPOSITOR_NONE;
        asked = of >= 0 ? compositor_asked_shape(of) : -1;
        compositor.cursor.shape = compositor.resize >= 0 ? compositor_cursor_by_edges[compositor.edges[compositor.resize] & 15]
                                  : compositor.drag >= 0 ? CP_ARROW
                                  : compositor_scenes_held() ? CP_HAND
                                  : zone ? compositor_cursor_by_edges[zone & 15]
                                  : asked >= 0 ? (unsigned int)asked : CP_ARROW;
        if (compositor_dnd_active())
                compositor_dnd_motion(under), dnd_shape = compositor_dnd_shape();
        else if (compositor.chip.kind == COMPOSITOR_CHIP_DRAG)
                compositor_chip_drag(-1);
        if (dnd_shape >= 0)
                compositor.cursor.shape = (unsigned int)dnd_shape, asked = -1;
        compositor.cursor.client_hidden = asked == -2, compositor.cursor.asked_row = of, compositor.cursor.asked_seen = asked;
#ifdef CONFIG_MOONWATER_WAYLAND
        compositor_picture_poll(asked >= 0 ? of : COMPOSITOR_NONE);
#endif
        compositor_cursor_moved(now);
        if (compositor.cursor.magnify)
                compositor_magnify(now);
        compositor_lit(compositor.resize >= 0 ? compositor.resize : compositor.drag >= 0 ? compositor.drag : under,
                       compositor.resize >= 0 ? compositor.edges[compositor.resize]
                       : compositor.drag >= 0 ? COMPOSITOR_LIT_ALL
                       : compositor.touching ? 0 : zone,
                       compositor.resize >= 0 || compositor.drag >= 0);
        if (compositor.resize >= 0) { compositor_cursor_move(); compositor_resize_move(); return; }
        if (compositor.drag >= 0)
        {
                int row = compositor.drag, over_scenes;

                compositor_cursor_move();
                if (compositor.arranged[row] != COMPOSITOR_FLOATING)
                {
                        if (!ui_touch_past(compositor.press_x, compositor.press_y, compositor.pointer_x, compositor.pointer_y,
                                           ui_touch_slop(compositor_row_scale(row))) ||
                            compositor_mobile_holds(row))
                                return;
                        compositor_float_for_drag(row);
                }
                compositor.drag_moved = 1;
                compositor_damage_row(row);
                compositor_place(row, compositor.pointer_x - compositor.drag_x, compositor.pointer_y - compositor.drag_y);
                over_scenes = compositor_scenes_drag_motion(row, compositor.pointer_x, compositor.pointer_y);
                compositor_damage_row(row), compositor_preview(over_scenes ? COMPOSITOR_NONE : row);
                return;
        }
        {
                int prev_hover = compositor.hover;

                compositor_shared_hover(under), compositor.hover = under;
                if (prev_hover >= 0 && prev_hover != under && prev_hover != compositor.grab &&
                    !(compositor.touch.gesture.mode == UI_TOUCH_HELD && prev_hover == compositor.touch.hold_row))
                        compositor_pointer_leave(prev_hover);
        }
        if (compositor.grab >= 0)
                compositor_pointer_to(compositor.grab);
        else if (compositor.touch.gesture.mode == UI_TOUCH_HELD && compositor.touch.hold_row >= 0)
                compositor_pointer_to(compositor.touch.hold_row);
        else if (under >= 0)
        {
                int band_h = 36 * compositor_row_scale(under) / 100;
                int py_rel = compositor.pointer_y - compositor.y[under];
                int in_header = py_rel >= 0 && py_rel < band_h;
                int left_header = compositor.told_row == under && compositor.told_y >= 0 && compositor.told_y < band_h;

                if (!__atomic_load_n(&compositor.table->hover_off[under], __ATOMIC_ACQUIRE) || in_header || left_header)
                        compositor_pointer_to(under);
        }
        // Deliver pointer motion to the client before the synchronous DRM_MODE_CURSOR ioctl (-15 to -60 us).
        compositor_cursor_move();
        if (compositor.motion_ts && !compositor_cursor_in_scene())
                compositor_latency(0, compositor.motion_ts, now), compositor.motion_ts = 0;
}

static void compositor_shape_sync(void)
{
        int of = compositor.cursor.asked_row;

        if (of >= 0 && of < COMPOSITOR_ROWS && compositor_asked_shape(of) != compositor.cursor.asked_seen)
                compositor_motion();
#ifdef CONFIG_MOONWATER_WAYLAND
        else if (compositor_picture_poll(compositor.cursor.asked_seen >= 0 ? of : COMPOSITOR_NONE))
                compositor_cursor_move();
#endif
}

static unsigned int compositor_snap(const int *box, unsigned int *touch, int *screen)
{
        unsigned int count;
        const int (*screens)[4] = compositor_screens(&count);
        int at = compositor_screen_owner(screens, count, box[0], box[1], box[2], box[3]);

        *touch = 0, *screen = at;
        if (at < 0 || compositor_screen_cover(screens[at], box[0], box[1], box[2], box[3]) <= 0 ||
            (compositor_modifiers() & WINDOW_KEY_CONTROL))
                return COMPOSITOR_FLOATING;
        return compositor_snap_rule(box, screens[at], compositor_snap_free(screens, count, box, at), compositor.snap_held,
                                    COMPOSITOR_SNAP_EDGE * compositor_output_scale(at) / 100,
                                    COMPOSITOR_SNAP_CORNER * compositor_output_scale(at) / 100, touch);
}

static void compositor_box_of(int row, int *box)
{
        int x = compositor.owner != COMPOSITOR_PREDICT_MOUSE ? compositor.real_x : compositor.pointer_x;
        int y = compositor.owner != COMPOSITOR_PREDICT_MOUSE ? compositor.real_y : compositor.pointer_y;

        box[0] = x - compositor.drag_x, box[1] = y - compositor.drag_y;
        box[2] = (int)compositor.w[row], box[3] = (int)compositor.h[row];
}

static void compositor_preview(int row)
{
        unsigned int count, how = COMPOSITOR_FLOATING, touch = 0;
        const int (*screens)[4] = compositor_screens(&count);
        int screen = 0, rect[4] = {0, 0, 0, 0}, box[4];

        if (row >= 0 && row == compositor.drag && compositor.drag_moved)
        {
                compositor_box_of(row, box);
                how = compositor_target(row, compositor.pointer_x, compositor.pointer_y, box, &screen, &touch);
                if (how != COMPOSITOR_FLOATING)
                        compositor_screen_part(screens[screen], how, rect);
                compositor_overlays_drag(compositor.pointer_x, compositor.pointer_y);
        }
        else if (row < 0 && compositor.grid_on)
                compositor_overlays_damage(), compositor.grid_on = 0;
        if (row < 0)
                compositor.grid_since = 0;
        compositor.snap_held = touch;
        if (how == COMPOSITOR_FLOATING)
        {
                if (compositor.preview[2] > 0)
                        compositor_damage(compositor.preview[0], compositor.preview[1], compositor.preview[2], compositor.preview[3]), compositor_preview_leave();
                memory_zero(compositor.preview, sizeof(compositor.preview)), compositor.preview_row = COMPOSITOR_NONE;
                return;
        }
        if (row == compositor.preview_row && !memory_compare(rect, compositor.preview, sizeof(rect)))
                return;
        if (compositor.preview[2] > 0)
                compositor_damage(compositor.preview[0], compositor.preview[1], compositor.preview[2], compositor.preview[3]);
        compositor_preview_enter(row, rect, how);
        memory_copy(compositor.preview, rect, sizeof(rect)), compositor.preview_row = row;
        compositor_damage(rect[0], rect[1], rect[2], rect[3]);
}

static void compositor_lit(int row, unsigned int edges, unsigned int held);

static void compositor_drag_begin_from(int under, int press_x, int press_y)
{
        compositor_popups_close(under, -1);
        compositor.drag = under, compositor.drag_moved = 0;
        compositor_grab_set(COMPOSITOR_GRAB_MOVE, under, COMPOSITOR_BTN_LEFT, 0);
        compositor.drag_x = compositor.pointer_x - compositor.x[under], compositor.drag_y = compositor.pointer_y - compositor.y[under];
        compositor.press_x = press_x, compositor.press_y = press_y;
        compositor_hold_take(0, under);
        if (compositor.arranged[under] == COMPOSITOR_FLOATING)
        {
                int keep[4] = {compositor.x[under], compositor.y[under], (int)compositor.w[under], (int)compositor.h[under]};

                memory_copy(compositor.drag_keep, keep, sizeof(keep));
        }
        else
                compositor_row_saved_get(under, compositor.drag_keep);
        compositor_lit(under, COMPOSITOR_LIT_ALL, 1);
}

static void compositor_drag_start_client(int under)
{
        compositor_drag_begin_from(under, compositor.button_x, compositor.button_y);
        if (compositor.arranged[under] != COMPOSITOR_FLOATING && !compositor_mobile_holds(under) &&
            ui_touch_past(compositor.press_x, compositor.press_y, compositor.pointer_x, compositor.pointer_y, ui_touch_slop(compositor_row_scale(under))))
                compositor_float_for_drag(under), compositor.drag_moved = 1, compositor_damage_row(under), compositor_preview(under);
}

static int compositor_grab_begin_client(int row, unsigned int edges, int is_move, int cancel)
{
        if (row < 0 || row >= COMPOSITOR_ROWS)
                return 0;
        if (cancel)
                return compositor_grab_end(COMPOSITOR_GRAB_STOP, row);
        if (!compositor.showing[row] || !(compositor.button_down & 1u) || compositor.button_row[0] != row ||
            compositor.drag >= 0 || compositor.resize >= 0)
                return 0;
        if (is_move)
                return compositor_drag_start_client(row), 1;
        if (!edges)
                return 0;
        compositor_resize_begin(row, edges);
        return compositor.resize == row ? (compositor_lit(row, compositor.edges[row], 1), 1) : 0;
}

#ifdef CONFIG_MOONWATER_WAYLAND
static void compositor_drag_stop(int row) { (void)compositor_grab_end(COMPOSITOR_GRAB_STOP, row); }
#endif

static void compositor_release_as(unsigned int code, int snap, unsigned int flags)
{
        int dragged = compositor.drag, to = COMPOSITOR_NONE, resized = compositor.resize, drop_screen = 0, drop_box[4], scenes_dropped = 0;
        unsigned int index = code - COMPOSITOR_BTN_LEFT, drop_how = COMPOSITOR_FLOATING, drop_touch = 0;

        compositor_pointer_press(code, 0);
        if (code == COMPOSITOR_BTN_LEFT)
                taskbar_down_set(0, 0);
        if (resized >= 0)
        {
                if (compositor.shared_row >= 0)
                {
                        for (int r = rows_next(&compositor.shared_lo_set, 0); r >= 0; r = rows_next(&compositor.shared_lo_set, r + 1))
                                compositor.asking[r] = 0;
                        for (int r = rows_next(&compositor.shared_hi_set, 0); r >= 0; r = rows_next(&compositor.shared_hi_set, r + 1))
                                compositor.asking[r] = 0;
                }
                compositor.asking[resized] = 0;
        }
        if (dragged >= 0 && snap && compositor.drag_moved && compositor_scenes_shown())
        {
                if (compositor_scenes_point(compositor.pointer_x, compositor.pointer_y))
                {
                        compositor_set_rect(dragged, COMPOSITOR_FLOATING, compositor.drag_keep);
                        scenes_dropped = compositor_scenes_drag_drop(dragged, compositor.pointer_x, compositor.pointer_y);
                }
                compositor_scenes_auto_close();
        }
        if (dragged >= 0 && snap && compositor.drag_moved && !scenes_dropped)
                compositor_box_of(dragged, drop_box),
                drop_how = compositor_target(dragged, compositor.pointer_x, compositor.pointer_y, drop_box, &drop_screen, &drop_touch);
        compositor_grab_end(COMPOSITOR_GRAB_COMMIT, COMPOSITOR_NONE);
        if (code == COMPOSITOR_BTN_RIGHT && compositor.edge_right)
        {
                compositor.edge_right = 0;
                if (compositor.active_grab.kind == COMPOSITOR_GRAB_EDGE_CHORD)
                        compositor_grab_clear();
                compositor_lit(COMPOSITOR_NONE, 0, 0);
        }
        if (index < 8 && (compositor.button_down >> index & 1))
                to = compositor.button_row[index], compositor.button_down &= (unsigned char)~(1u << index), compositor_grab_settle();
        compositor_dnd_release(to);
        if (!compositor.button_down && to == COMPOSITOR_NONE && compositor.chip.kind == COMPOSITOR_CHIP_DRAG)
                compositor_chip_drag(-1);
        compositor_post(to, WINDOW_EVENT_BUTTON,
                        flags | (compositor_modifiers() & (WINDOW_KEY_SHIFT | WINDOW_KEY_CONTROL | WINDOW_KEY_ALT | WINDOW_KEY_SUPER)),
                        (int)code, 0);
        if (dragged >= 0 && snap && compositor.drag_moved && drop_how != COMPOSITOR_FLOATING)
        {
                compositor_arrange_on(dragged, drop_how, drop_screen);
                compositor_row_saved_set(dragged, compositor.drag_keep);
                compositor.assist_on = compositor.assist_armed = 1;
                compositor.assist_row = dragged, compositor.assist_how = (unsigned int)compositor.arranged[dragged], compositor.assist_screen = drop_screen;
                compositor_assist_refresh();
                if (!compositor.assist_count)
                        compositor_assist_close();
                compositor_overlays_damage();
        }
        if (compositor.grid_on)
                compositor_overlays_damage(), compositor.grid_on = 0;
        if (snap && (resized >= 0 || (dragged >= 0 && compositor.drag_moved)))
                compositor_remember(resized >= 0 ? resized : dragged);
        if ((resized >= 0 || dragged >= 0) && !compositor.touching && !compositor_wl_locked())
                compositor_motion();
}

static void compositor_at_hand(void (*act)(unsigned int, int), unsigned int code, int arg)
{
        int led_x, led_y;

        compositor_pointer_sync();
        if (compositor.at_real || compositor.touching || compositor.owner != COMPOSITOR_PREDICT_MOUSE)
                { act(code, arg); return; }
        led_x = compositor.pointer_x, led_y = compositor.pointer_y;
        compositor.at_real = 1, compositor_pointer_shown();
        if ((compositor.pointer_x != led_x || compositor.pointer_y != led_y) && !compositor_wl_locked())
                compositor_motion();
        act(code, arg);
        compositor.at_real = 0, compositor_pointer_shown(), compositor_cursor_move();
}

static void compositor_release_act(unsigned int code, int snap) { compositor_release_as(code, snap, 0); }
static void compositor_release(unsigned int code, int snap) { compositor_at_hand(compositor_release_act, code, snap); }

static int compositor_on_button(int row, int x, int y, int (*box)(const struct compositor_frame *, int *, int *, int *))
{
        struct compositor_frame frame;
        int bx, by, side;

        compositor_frame_of(row, &frame);
        if (compositor.touch.resumed || !box(&frame, &bx, &by, &side))
                return 0;
        return ui_reach_hit(compositor.touching, side + 2 * (COMPOSITOR_TOUCH_BUTTON_SLOP * frame.scale / 100), x, y, bx, by, side, side);
}

static int compositor_minimize_press(unsigned int code, int down)
{
        int under, tab = COMPOSITOR_NONE;

        if (!down)
        {
                if (compositor.active_grab.kind != COMPOSITOR_GRAB_MINIMIZE_BTN || !code || code != compositor.active_grab.code)
                        return 0;
                return compositor_grab_clear(), 1;
        }
        if (compositor.active_grab.kind == COMPOSITOR_GRAB_MINIMIZE_BTN)
                compositor_grab_clear();
        if (code != COMPOSITOR_BTN_LEFT || compositor_wl_held())
                return 0;
        compositor_pointer_clamp();
        under = compositor_under(compositor.pointer_x, compositor.pointer_y, &tab);
        if (under < 0 || tab >= 0 || !compositor_visible(under) ||
            !compositor_on_button(under, compositor.pointer_x, compositor.pointer_y, compositor_minimize_box))
                return 0;
        compositor_popups_close(-1, -1);
        compositor_grab_set(COMPOSITOR_GRAB_MINIMIZE_BTN, under, code, 0);
        compositor_minimize_row(under);
        return 1;
}

static void compositor_menu_roots(struct compositor_rows *roots)
{
        rows_none(roots);
        for (int row = 0; row < (int)compositor_rows_in_use; row++)
                if (compositor_popup_parent[row] >= 0 && compositor.showing[row] && !(compositor.state[row] & WINDOW_CLOSING))
                        rows_add(roots, compositor_popup_root(row));
}

static void compositor_cancel_holds(const struct compositor_rows *roots)
{
        for (unsigned int index = 0; index < 8; index++)
                if ((compositor.button_down >> index & 1) && compositor.button_row[index] >= 0 && rows_has(roots, compositor.button_row[index]))
                        compositor_release_as(COMPOSITOR_BTN_LEFT + index, 0, WINDOW_KEY_CANCEL);
        if ((compositor.drag >= 0 && rows_has(roots, compositor.drag)) || (compositor.resize >= 0 && rows_has(roots, compositor.resize)))
                compositor_release_as(COMPOSITOR_BTN_LEFT, 0, WINDOW_KEY_CANCEL);
}

static void compositor_edge_drag_start(int row)
{
        if (row < 0 || row >= COMPOSITOR_ROWS || !compositor.showing[row] || compositor.fullscreen[row])
                return;
        compositor_raise(row), compositor_focus(row);
        compositor_drag_begin_from(row, compositor.pointer_x, compositor.pointer_y);
        compositor.cursor.shape = CP_ARROW, compositor_cursor_move();
}

static void compositor_button_deliver(int row, unsigned int code, int save_left, int check_locked)
{
        // The person's press on a window: a pointer the Super freed is the window's again (window_rules.h WR_FREE_PRESS).
        wr_free_event(&compositor_pointer_free, WR_FREE_PRESS, -1);
        compositor.grab = compositor.grab >= 0 ? compositor.grab : row;
        if (!check_locked || !compositor_wl_locked())
                compositor_pointer_to(row);
        compositor_post(row, WINDOW_EVENT_BUTTON,
                        WINDOW_KEY_DOWN | (compositor_modifiers() & (WINDOW_KEY_SHIFT | WINDOW_KEY_CONTROL | WINDOW_KEY_ALT | WINDOW_KEY_SUPER)),
                        (int)code, 0);
        if (code - COMPOSITOR_BTN_LEFT < 8)
        {
                compositor.button_down |= (unsigned char)(1u << (code - COMPOSITOR_BTN_LEFT));
                compositor.button_row[code - COMPOSITOR_BTN_LEFT] = row;
                if (save_left && code == COMPOSITOR_BTN_LEFT)
                        compositor.button_x = compositor.pointer_x, compositor.button_y = compositor.pointer_y;
        }
}

static int compositor_button_band(int tab, unsigned int code, int up)
{
        int px = compositor.pointer_x, py = compositor.pointer_y;

        if (code == COMPOSITOR_BTN_LEFT && tab != -1)
                taskbar_down_set(tab, 1);

        if (tab == TASKBAR_LAUNCHER && code == COMPOSITOR_BTN_RIGHT)
                return compositor_menu_open(px, py), 1;
        if (tab == TASKBAR_LAUNCHER && code == COMPOSITOR_BTN_LEFT)
        {
                int axis, away;

                compositor_globe_screen = compositor.band_hit, compositor_globe_began = 0, compositor_globe_up = up;
                compositor_globe_axis(px, py, &axis, &away);
                taskbar_globe_down(px, py, axis, away);
                return 1;
        }
        if (tab == TASKBAR_SPACE_ADD)
        {
                if (code == COMPOSITOR_BTN_LEFT)
                        (void)compositor_space_add_id(compositor.band_hit, 1);
                return 1;
        }
        if (tab <= TASKBAR_SPACE_BASE)
        {
                int idx = TASKBAR_SPACE_BASE - tab;
                if (code == COMPOSITOR_BTN_LEFT)
                {
                        if (idx == compositor_spaces_active_index(compositor.band_hit))
                                compositor_scenes_toggle(compositor.band_hit);
                        else
                                compositor_space_switch_index(compositor.band_hit, idx);
                }
                else if (code == COMPOSITOR_BTN_MIDDLE || code == COMPOSITOR_BTN_RIGHT)
                        compositor_space_remove_index(compositor.band_hit, idx);
                return 1;
        }
        if (tab <= TASKBAR_TRAY_ITEM_BASE && tab > TASKBAR_TRAY_ITEM_BASE - TASKBAR_TRAY_ITEM_MAX)
        {
                if (code == COMPOSITOR_BTN_LEFT || code == COMPOSITOR_BTN_MIDDLE || code == COMPOSITOR_BTN_RIGHT)
                        compositor_tray_press(TASKBAR_TRAY_ITEM_BASE - tab, code == COMPOSITOR_BTN_RIGHT ? 3 : code == COMPOSITOR_BTN_MIDDLE ? 2 : 1, px, py);
                return 1;
        }
        if (tab == TASKBAR_LAUNCHER || tab == TASKBAR_MIC || tab == TASKBAR_VOLUME || tab == TASKBAR_NOTICES || tab == TASKBAR_SHARE || tab == COMPOSITOR_TRAY ||
            tab == TASKBAR_STATUS || tab == TASKBAR_CLOCK || tab == TASKBAR_OVERFLOW || tab == TASKBAR_DESKTOP)
        {
                switch (taskbar_cell_press(&compositor.cells, tab, code - COMPOSITOR_BTN_LEFT, clock_monotonic_nanoseconds(), px, py, compositor.scale))
                {
                case TASKBAR_ACT_LAUNCHER:
                        if (up >= 0)
                                compositor_close(up), compositor_tabs_changed();
                        else if (taskbar_launcher_on())
                                compositor_launcher_open(px, py);
                        break;
                case TASKBAR_ACT_VOLUME_OPEN: compositor_volume_open(px, py); break;
                case TASKBAR_ACT_VOLUME_MUTE: compositor_volume_step(0, 1); break;
                case TASKBAR_ACT_MIC_OPEN: compositor_mic_open(px, py); break;
                case TASKBAR_ACT_MIC_MUTE: compositor_mic_step(); break;
                case TASKBAR_ACT_SETTINGS: compositor_settings_open(); break;
                case TASKBAR_ACT_NOTICES_OPEN: compositor_notices_open(px, py); break;
                case TASKBAR_ACT_SHARE_OPEN: compositor_share_open(px, py); break;
                case TASKBAR_ACT_KEYBOARD: compositor_osk_toggle(); break;
                case TASKBAR_ACT_QUICK_OPEN: compositor_quick_open(px, py); break;
                case TASKBAR_ACT_CALENDAR_OPEN: compositor_calendar_open(px, py); break;
                case TASKBAR_ACT_OVERFLOW_OPEN: compositor_overflow_open(px, py); break;
                case TASKBAR_ACT_DESKTOP: compositor_desktop_show(); break;
                default: break;
                }
                return 1;
        }
        if (tab == TASKBAR_STRIP_BACK || tab == TASKBAR_STRIP_ON)
        {
                if (code == COMPOSITOR_BTN_LEFT && taskbar_strip_page(tab == TASKBAR_STRIP_ON ? 1 : -1))
                        compositor_tabs_changed();
                return 1;
        }
        if (tab < 0)
                return 0;
        if (code == COMPOSITOR_BTN_RIGHT)
                compositor_menu_open(px, py);
        else if (compositor.listed[tab] == TASKBAR_GHOST)
                { if (code == COMPOSITOR_BTN_LEFT) taskbar_pin_start(tab, clock_monotonic_nanoseconds()); }
        else if (code == COMPOSITOR_BTN_MIDDLE)
                compositor_close(compositor.listed[tab]);
        else if (code == COMPOSITOR_BTN_LEFT)
                compositor_reveal(compositor.listed[tab]);
        return 1;
}

static int compositor_button_window(int under, unsigned int code, int alt)
{
        int px = compositor.pointer_x, py = compositor.pointer_y, band, asked;
        unsigned int edges;

        if (compositor.grab >= 0 || compositor_wl_held())
                return 0;
        edges = compositor_edge_zone(under, px, py);
        if (code == COMPOSITOR_BTN_RIGHT && !alt)
        {
                compositor_raise(under), compositor_focus(under);
                if (!edges || compositor.fullscreen[under])
                        return 0;
                compositor.edge_right = (unsigned int)under + 1;
                compositor_grab_set(COMPOSITOR_GRAB_EDGE_CHORD, under, COMPOSITOR_BTN_RIGHT, edges);
                compositor.press_x = px, compositor.press_y = py;
                return compositor_lit(under, edges, 1), 1;
        }
        if (code != COMPOSITOR_BTN_LEFT && !(code == COMPOSITOR_BTN_RIGHT && alt))
                return 0;
        if (code == COMPOSITOR_BTN_LEFT && !alt && compositor.edge_right)
        {
                int row = (int)compositor.edge_right - 1;

                compositor.edge_right = 0;
                if (compositor.active_grab.kind == COMPOSITOR_GRAB_EDGE_CHORD)
                        compositor_grab_clear();
                if (row >= 0 && row < COMPOSITOR_ROWS && compositor.showing[row] && !compositor.fullscreen[row] &&
                    (compositor_edge_zone(row, px, py) ||
                     !ui_touch_past(compositor.press_x, compositor.press_y, px, py, ui_touch_slop(compositor_row_scale(row)))))
                        return compositor_edge_drag_start(row), 1;
        }
        compositor_raise(under), compositor_focus(under);
        if (compositor.touching && !alt && code == COMPOSITOR_BTN_LEFT && compositor_on_button(under, px, py, compositor_close_box))
        {
                compositor.press = COMPOSITOR_NONE, compositor.touch.closing = under;
                compositor_grab_set(COMPOSITOR_GRAB_TOUCH_CLOSE, under, COMPOSITOR_BTN_LEFT, 0);
                return ui_touch_pend(&compositor.touch.gesture, 1), 1;
        }
        if (edges && code == COMPOSITOR_BTN_LEFT)
        {
                if (!compositor_shared_begin(under, edges))
                        compositor_resize_begin(under, edges);
                return compositor_lit(under, edges, 1), 1;
        }
        if (alt && code == COMPOSITOR_BTN_RIGHT)
        {
                int cx, cy;

                if (compositor_bare())
                        return 0;
                cx = compositor.x[under] + (int)compositor.w[under] / 2, cy = compositor.y[under] + (int)compositor.h[under] / 2;

                compositor_resize_begin(under, (px < cx ? COMPOSITOR_EDGE_LEFT : COMPOSITOR_EDGE_RIGHT) |
                                                   (py < cy ? COMPOSITOR_EDGE_TOP : COMPOSITOR_EDGE_BOTTOM));
                if (compositor.resize == under)
                        compositor_lit(under, compositor.edges[under], 1);
                return 1;
        }
        // The kit's windows' band, or the bar Canvas found empty in a window that draws no frame of its own (compositor_controls_grabs).
        band = !alt && code == COMPOSITOR_BTN_LEFT && !compositor.fullscreen[under] && !compositor_bare() &&
               ((!(compositor.asks[under] & WINDOW_NO_GRAB) &&
                 px >= compositor.x[under] && px < compositor.x[under] + (int)compositor.w[under] &&
                 py >= compositor.y[under] && py < compositor.y[under] + COMPOSITOR_GRAB * compositor.scale / 100 &&
                 // the window's own controls at its top left (a tab bar's tabs): theirs, not the grab's, whatever shape it last asked
                 (unsigned int)(px - compositor.x[under]) >= (compositor.table ? __atomic_load_n(&compositor.table->grab_skip[under], __ATOMIC_ACQUIRE) : 0u)) ||
                compositor_controls_grabs(under, px, py));
        // The close button drawn over a fullscreen window closes it as the minimise beside it puts it away (compositor_minimize_press):
        // only the grab is none there.
        if ((band || (!alt && code == COMPOSITOR_BTN_LEFT && compositor.fullscreen[under])) && compositor_on_button(under, px, py, compositor_close_box))
                return compositor.press = COMPOSITOR_NONE, compositor_close(under), 1;
        asked = compositor_asked_shape(under);
        if (!alt && !(band && asked >= -1 && asked <= (int)WINDOW_POINTER_ARROW))
                return 0;
        if (ui_click_again(&compositor.press_click, clock_monotonic_nanoseconds(), px, py, compositor.scale) == 2 && under == compositor.press)
                return compositor.press = COMPOSITOR_NONE,
                       compositor_filling(under) ? compositor_float(under) : compositor_arrange(under, COMPOSITOR_MAXIMIZED), 1;
        compositor.press = under, compositor_drag_begin_from(under, px, py);
        return 1;
}

static void compositor_button(unsigned int code, int down)
{
        int under, tab, alt = (compositor_modifiers() & WINDOW_KEY_ALT) != 0, up;
        struct compositor_rows roots;

        if (!down && code == COMPOSITOR_BTN_LEFT)
                taskbar_down_set(0, 0);
        if (!down && code == COMPOSITOR_BTN_LEFT && taskbar_globe_held())
        {
                compositor_pointer_clamp();
                compositor_globe_release(compositor.pointer_x, compositor.pointer_y);
                return;
        }
        if (compositor_scenes_takes(code, down))
        {
                compositor_scenes_button(code, down);
                return;
        }
        if (compositor_wall_editor_takes(code, down))
        {
                compositor_wall_editor_button(code, down);
                return;
        }
        compositor_pointer_clamp();
        if (compositor_peek_takes(code, down))
                return;
        under = compositor_under(compositor.pointer_x, compositor.pointer_y, &tab);
        if (compositor_band_hand(code, down))
                return;
        if (!down) { compositor_release(code, 1); return; }
        if (code == COMPOSITOR_BTN_RIGHT && compositor.resize >= 0 && !alt)
                { int row = compositor.resize; compositor_hold_cancel(), compositor_edge_drag_start(row); return; }
        if (code == COMPOSITOR_BTN_RIGHT && compositor_hold_cancel())
        {
                compositor_scenes_auto_close();
                return;
        }
        if (under >= 0 && compositor_popup_parent[under] >= 0)
                { compositor_popups_close(-1, under), compositor_button_deliver(under, code, 0, 0); return; }
        compositor_menu_roots(&roots);
        if (compositor_popups_close(-1, -1)) { compositor_cancel_holds(&roots); return; }
        up = compositor_launcher_row();
        {
                int dismissed = 0;

                for (int r = 0; r < (int)compositor_rows_in_use; r++)
                        if (compositor_visible(r) && !(compositor.state[r] & WINDOW_CLOSING) &&
                            (compositor.asks[r] & WINDOW_DISMISS) &&
                            !compositor_in_row(r, compositor.pointer_x, compositor.pointer_y))
                                compositor_close(r), dismissed = 1;
                if (dismissed && tab == TASKBAR_HIT_NONE)
                        return;
        }
        if (compositor_button_band(tab, code, up))
                return;
        if (under < 0 && tab == TASKBAR_HIT_NONE && icons_press(code, compositor.pointer_x, compositor.pointer_y))
                return;
        if (under < 0 && tab == TASKBAR_HIT_NONE && code == COMPOSITOR_BTN_RIGHT)
                compositor_desk_menu_open(compositor.pointer_x, compositor.pointer_y);
        if (under < 0 || compositor_button_window(under, code, alt))
                return;
        if (compositor_in_row(under, compositor.pointer_x, compositor.pointer_y))
                compositor_button_deliver(under, code, 1, 1);
}

static void compositor_press_at(unsigned int code, int down);
static void compositor_press(unsigned int code, int down) { compositor_at_hand(compositor_press_at, code, down); }

static void compositor_press_at(unsigned int code, int down)
{
        if (down)
                compositor.logo_alone = 0;
        compositor_pointer_press(code, down);
        if (down && code == COMPOSITOR_BTN_LEFT && compositor.assist_armed)
        {
                int at = compositor_assist_at(compositor.pointer_x, compositor.pointer_y);

                if (at >= 0)
                {
                        int row = (int)compositor.assist_rows[at], screen = compositor.assist_screen;
                        unsigned int how = compositor.assist_zone[at];

                        compositor_assist_close(), compositor_arrange_on(row, how, screen);
                        return;
                }
                compositor_assist_close();
        }
        // On a phone a press anywhere off the keyboard on the screen puts it away and lets its field go (compositor_osk_dismiss), and
        // goes on as it would have.
        if (down && compositor.mobile && compositor.osk_shown)
        {
                int kb = compositor_osk_row(), tab;

                if (kb >= 0 && !compositor_in_row(kb, compositor.pointer_x, compositor.pointer_y))
                        compositor_osk_dismiss(compositor_under(compositor.pointer_x, compositor.pointer_y, &tab));
        }
        if (!compositor_minimize_press(code, down))
                compositor_button(code, down);
}

// Touchpad finger tool keys (1..5 fingers), shared by key decode and SYN_DROPPED recovery.
static const unsigned short compositor_pad_tools[5] = {
    COMPOSITOR_BTN_TOOL_FINGER, COMPOSITOR_BTN_TOOL_DOUBLETAP, COMPOSITOR_BTN_TOOL_TRIPLETAP,
    COMPOSITOR_BTN_TOOL_QUADTAP, COMPOSITOR_BTN_TOOL_QUINTTAP,
};

static int compositor_pad_tool_count(unsigned int code)
{
        for (int k = 0; k < 5; k++)
                if (compositor_pad_tools[k] == code)
                        return k + 1;
        return 0;
}

static int compositor_pad_finger_key(unsigned int code) { return code == COMPOSITOR_BTN_TOUCH || compositor_pad_tool_count(code) != 0; }

static void compositor_pad_key(struct compositor_pad *pad, unsigned int code, int value)
{
        int count = compositor_pad_tool_count(code);

        if (code == COMPOSITOR_BTN_TOUCH)
                pad->touching = value != 0;
        else if (value)
                pad->fingers = count ? count : 5;
        else if (pad->fingers == (count ? count : 5))
                pad->fingers = 0;
        pad->moving = 0, pad->left_x = pad->left_y = 0;
        if (!pad->touching || pad->fingers < 3 || pad->fingers != pad->swipe_fingers)
                pad->swipe_fingers = pad->touching ? pad->fingers : 0, pad->swipe_dx = pad->swipe_dy = pad->swipe_fired = 0;
}

static int compositor_speed(void) { return compositor.trackpad_speed < 25 || compositor.trackpad_speed > 400 ? 100 : (int)compositor.trackpad_speed; }

static inline int compositor_scale_rem_i(long long delta, long long num, long long den, int *rem)
{
        inscan_i64 r = *rem, out = inscan_scale_rem((inscan_i64)delta, (inscan_i64)num, (inscan_i64)den, &r);

        *rem = (int)r;
        return (int)out;
}

static int compositor_pad_report(struct compositor_pad *pad, int *x, int *y)
{
        long dx = (long)pad->next_x - pad->at_x, dy = (long)pad->next_y - pad->at_y;
        int kind = pad->fingers >= 3 ? 3 : pad->fingers == 2 ? 2 : 1;
        int per = kind == 2 ? COMPOSITOR_PAD_WHEEL * compositor_speed() / 100 : COMPOSITOR_PAD_COUNTS;

        *x = *y = 0, pad->at_x = pad->next_x, pad->at_y = pad->next_y;
        if (!pad->touching || !pad->fingers || !pad->moving)
                return pad->moving = pad->touching && pad->fingers, 0;
        if (kind == 3)
        {
                int thresh = 18 * (pad->per_mm_x > 0 ? pad->per_mm_x : 1);
                int thresh_y = 18 * (pad->per_mm_y > 0 ? pad->per_mm_y : 1);
                pad->swipe_dx += (int)dx, pad->swipe_dy += (int)dy;
                if (!pad->swipe_fired && compositor_abs64(pad->swipe_dx) >= thresh &&
                    compositor_abs64(pad->swipe_dx) > 2 * compositor_abs64(pad->swipe_dy))
                        return *x = pad->swipe_dx > 0 ? 1 : -1, pad->swipe_fired = 1, 3;
                if (!pad->swipe_fired && compositor_abs64(pad->swipe_dy) >= thresh_y &&
                    compositor_abs64(pad->swipe_dy) > 2 * compositor_abs64(pad->swipe_dx))
                        return *y = pad->swipe_dy > 0 ? 1 : -1, pad->swipe_fired = 1, 3;
                return 0;
        }
        *x = compositor_scale_rem_i(dx, per, pad->per_mm_x > 0 ? pad->per_mm_x : 1, &pad->left_x);
        *y = compositor_scale_rem_i(kind == 2 ? -dy : dy, per, pad->per_mm_y > 0 ? pad->per_mm_y : 1, &pad->left_y);
        return *x || *y ? kind : 0;
}

/* ---- frame-ahead prediction ---- */

static positive compositor_predict_period(void) { return compositor.period ? compositor.period : 1000000000ull / 60; }

static void compositor_predict_lead(struct compositor_predict *track)
{
        inscan_predict_lead((struct inscan_predict *)(void *)track, (inscan_u64)compositor_predict_period(), (inscan_i32)compositor.scale);
}

static void compositor_predict_sample(unsigned int cls, long long x, long long y, positive when, positive now)
{
        struct compositor_predict *track = &compositor.predict[cls];

        if (track->count && track->x[track->count - 1] == x && track->y[track->count - 1] == y)
                return;
        if (track->count == COMPOSITOR_PREDICT_HISTORY)
        {
                memory_copy(track->x, track->x + 1, sizeof(track->x[0]) * (COMPOSITOR_PREDICT_HISTORY - 1));
                memory_copy(track->y, track->y + 1, sizeof(track->y[0]) * (COMPOSITOR_PREDICT_HISTORY - 1));
                memory_copy(track->when, track->when + 1, sizeof(track->when[0]) * (COMPOSITOR_PREDICT_HISTORY - 1));
                memory_copy(track->arrived, track->arrived + 1, sizeof(track->arrived[0]) * (COMPOSITOR_PREDICT_HISTORY - 1));
                track->count--;
        }
        track->x[track->count] = x, track->y[track->count] = y, track->when[track->count] = when, track->arrived[track->count++] = now;
        track->last = now, track->lead_x = track->lead_y = 0;
        if (!compositor.predict_off[cls] && track->count >= 2)
                compositor_predict_lead(track);
}

static void compositor_predict_mouse(positive when, positive now)
{
        int changed = compositor.owner != COMPOSITOR_PREDICT_MOUSE || compositor.osk_typed != 0;
        (void)when, (void)now;
        compositor.owner = COMPOSITOR_PREDICT_MOUSE, compositor.osk_typed = 0;
        compositor_pointer_shown();
        if (changed)
                compositor_osk_sync();
}

static void compositor_predict_place(unsigned int cls, int x, int y, positive now)
{
        compositor_pointer_sync();
        compositor.owner = cls, compositor.osk_typed = 0, compositor.real_x = x, compositor.real_y = y;
        compositor_predict_sample(cls, (long long)x * COMPOSITOR_PREDICT_FX, (long long)y * COMPOSITOR_PREDICT_FX, now, now);
        compositor_pointer_shown(), compositor_osk_sync();
}

static void compositor_predict_clear(unsigned int cls)
{
        struct compositor_predict *track = &compositor.predict[cls];

        if (cls == COMPOSITOR_PREDICT_MOUSE)
                return;
        compositor_pointer_sync();
        if (!track->lead_x && !track->lead_y)
                return;
        track->lead_x = track->lead_y = 0, compositor.owner = cls;
        compositor.kept_x = compositor.real_x = (int)(track->x[track->count - 1] / COMPOSITOR_PREDICT_FX);
        compositor.kept_y = compositor.real_y = (int)(track->y[track->count - 1] / COMPOSITOR_PREDICT_FX);
        compositor_pointer_shown();
        compositor.touching = cls == COMPOSITOR_PREDICT_TOUCH, compositor.retracting = 1;
        compositor_motion();
        compositor.retracting = compositor.touching = 0;
}

static positive compositor_predict_due(void)
{
        positive period = compositor_predict_period(), due = 0;

        for (unsigned int cls = COMPOSITOR_PREDICT_TOUCH; cls < COMPOSITOR_PREDICTS; cls++)
        {
                const struct compositor_predict *track = &compositor.predict[cls];

                if ((track->lead_x || track->lead_y) && (!due || track->last + period < due))
                        due = track->last + period;
        }
        return due;
}

static void compositor_predict_expire(positive now)
{
        positive period = compositor_predict_period();

        for (unsigned int cls = COMPOSITOR_PREDICT_TOUCH; cls < COMPOSITOR_PREDICTS; cls++)
                if ((compositor.predict[cls].lead_x || compositor.predict[cls].lead_y) && now >= compositor.predict[cls].last + period)
                        compositor_predict_clear(cls);
}

static void compositor_predict_set(unsigned int cls, int on)
{
        compositor.predict_off[cls] = (unsigned char)!on;
        if (!on)
                compositor_predict_clear(cls);
}

static int compositor_report(positive now, positive stamp)
{
        int moved = 0;

        compositor_pointer_sync();
        if (compositor.tablet_have)
        {
                if (compositor.touch.gesture.mode == UI_TOUCH_NONE)
                {
                        if (compositor.tablet_have & 1)
                                compositor.real_x = compositor.tablet_x;
                        if (compositor.tablet_have & 2)
                                compositor.real_y = compositor.tablet_y;
                        compositor_predict_place(COMPOSITOR_PREDICT_PEN, compositor.real_x, compositor.real_y, now);
                        compositor.absolute = moved = 1;
                }
                compositor.tablet_have = 0;
        }
        if (compositor.raw_x || compositor.raw_y)
        {
                int dx = compositor.raw_x, dy = compositor.raw_y, gain, ax, ay;

                compositor.raw_x = compositor.raw_y = 0;
#ifdef CONFIG_MOONWATER_WAYLAND
                if (compositor_wl_locked())
                        return compositor_wl_counts(dx, dy, dx, dy, now), compositor_sling_sent++, moved;
#endif
                gain = prast_gain_wanted((int)pointer_gain(dx, dy, now > compositor.stamp ? now - compositor.stamp : 0),
                                              compositor.flat, compositor.sensitivity);
                compositor.stamp = now;
                ax = (int)pointer_scale(dx, &compositor.accel_x, (unsigned long long)(long long)gain), ay = (int)pointer_scale(dy, &compositor.accel_y, (unsigned long long)(long long)gain);
                compositor.real_x = prast_counts(compositor.real_x, ax), compositor.real_y = prast_counts(compositor.real_y, ay);
#ifdef CONFIG_MOONWATER_WAYLAND
                compositor_wl_counts(ax, ay, dx, dy, now), compositor_wl_hold_keep();
#endif
                compositor_predict_mouse(stamp, now);
                moved = 1;
        }
        if (moved)
                compositor.touch.hidden = 0, compositor_access_let_go(), compositor_access_seen(WINDOWS_MODALITY_POINTER);
        return moved;
}

static int compositor_picture_under(int x, int y)
{
        if (compositor_scenes_point(x, y) || compositor_wall_editor_point(x, y) || compositor_band_hit(x, y) != TASKBAR_HIT_NONE ||
            compositor_peek_point(x, y))
                return COMPOSITOR_NONE;
        for (unsigned int at = compositor.stacked; at--;)
                if (compositor_visible(compositor.stack[at]) && compositor_in_row(compositor.stack[at], x, y))
                        return compositor.stack[at];
        return COMPOSITOR_NONE;
}

static int compositor_wheel_stream(unsigned int at, positive now)
{
        return (int)inscan_wheel_stream((struct inscan_wheel_dev *)(void *)&compositor.devices[at],
                                        (inscan_u32 *)(void *)&compositor.stream_hist_n[at], (inscan_u64)now);
}

static int compositor_wheel_streams(unsigned int at, positive now)
{
        return (compositor.input_kinds[at] & WINDOWS_INPUT_MOUSE) ? 0 : compositor_wheel_stream(at, now);
}

static unsigned long long compositor_stream_rate(unsigned int at)
{
        return (unsigned long long)inscan_stream_rate((const inscan_u64 *)(const void *)compositor.stream_hist[at],
                                                      (inscan_u32)compositor.stream_hist_n[at]);
}

static long long compositor_stream_gain_at(unsigned int at, positive now)
{
        compositor.stream_hist[at][compositor.stream_hist_n[at]++ % COMPOSITOR_STREAM_HIST] = now;
        return (long long)inscan_stream_gain((inscan_u64)compositor_stream_rate(at));
}

static long long compositor_stream_turn(unsigned int at, long long value120, long long gain, int horizontal)
{
        return (long long)inscan_stream_turn((inscan_i64)value120, (inscan_i64)gain, (inscan_i32)compositor_speed(),
                                             (inscan_i64 *)(void *)&compositor.wheel_rest[at][horizontal ? 1 : 0]);
}

// The natural-direction flip of a mouse's or a pad's turn (the table's FLIP): the one place it is made, by the loop and by the reader.
static int compositor_wheel_turn(int v120)
{
        return compositor.table && (compositor.table->scroll_off & WINDOW_SCROLL_FLIP) ? -v120 : v120;
}

static void compositor_wheel(int v120, int horizontal, unsigned int flags)
{
        int row = compositor.grab, wx = compositor.pointer_x, wy = compositor.pointer_y, rect[4];

        flags |= compositor_modifiers() & (WINDOW_KEY_SHIFT | WINDOW_KEY_CONTROL | WINDOW_KEY_ALT);
        compositor_pointer_clamp();
        if (row < 0)
        {
                if (taskbar_menu_rect(rect) && compositor.pointer_x >= rect[0] && compositor.pointer_x < rect[0] + rect[2] &&
                    compositor.pointer_y >= rect[1] && compositor.pointer_y < rect[1] + rect[3])
                {
                        if (compositor_tray_wheel_over(TASKBAR_HIT_NONE, compositor.pointer_x, compositor.pointer_y, v120, horizontal))
                                return;
                        {
                                int turn = compositor.touching ? v120 : compositor_wheel_turn(v120);
                                int answer = taskbar_menu_hand(WINDOW_EVENT_WHEEL, flags, turn, horizontal, compositor.pointer_x, compositor.pointer_y);

                                compositor_damage(rect[0], rect[1], rect[2], rect[3]);
                                if (answer < 0)
                                        compositor_menu_close();
                        }
                        return;
                }
                int over = compositor_band_hit(compositor.pointer_x, compositor.pointer_y), turns;
                static int strip_notch, vol_notch;

                if ((over >= 0 || over == TASKBAR_STRIP_BACK || over == TASKBAR_STRIP_ON) &&
                    taskbar_strip_listed[0] + taskbar_strip_listed[1] > taskbar_strip_shown[0] + taskbar_strip_shown[1])
                {
                        if ((turns = ui_notch_take(&strip_notch, v120)) && taskbar_strip_step(-turns))
                                compositor_tabs_changed();
                        return;
                }
                if (!horizontal && taskbar_cell_of(over, TASKBAR_BUTTON_WHEEL) == TASKBAR_ACT_VOLUME_STEP)
                {
                        if ((turns = ui_notch_take(&vol_notch, v120)))
                                compositor_volume_step(COMPOSITOR_VOLUME_STEP * turns, 0);
                        return;
                }
                if (compositor_tray_wheel_over(over, compositor.pointer_x, compositor.pointer_y, v120, horizontal))
                        return;
                row = compositor.hover = compositor_picture_under(compositor.pointer_x, compositor.pointer_y);
        }
        if (row >= 0)
        {
                // The one natural-direction flip: a mouse's or a pad's turn, never a touch's (compositor.touching), so the
                // clients and the kit take the turn as the person made it.
                int turn = compositor.touching ? v120 : compositor_wheel_turn(v120);

                compositor_window_point(row, compositor.pointer_x, compositor.pointer_y, &wx, &wy);
                if (!compositor_wl_locked() && (row != compositor.told_row || wx != compositor.told_x || wy != compositor.told_y))
                        compositor_pointer_to(row);
                compositor_post(row, WINDOW_EVENT_WHEEL, flags, turn, horizontal)
                    ? compositor.table->wheel_sent++ : compositor.table->wheel_full++;
        }
        else
                compositor.table->wheel_nowhere++;
        compositor.table->wheel_row = row, compositor.table->wheel_x = wx, compositor.table->wheel_y = wy;
}

static void compositor_pad_slot(struct compositor_pad *pad, unsigned int code, int value)
{
        int slot = pad->slot;

        if (code == COMPOSITOR_ABS_MT_SLOT)
                pad->slot = (int)compositor_clamp64(value, 0, UI_TOUCH_SLOTS - 1);
        else if (code == COMPOSITOR_ABS_MT_TRACKING_ID)
                pad->mt_down[slot] = value >= 0;
        else if (code == COMPOSITOR_ABS_MT_POSITION_X)
                pad->mt_x[slot] = value;
        else if (code == COMPOSITOR_ABS_MT_POSITION_Y)
                pad->mt_y[slot] = value;
}

static int compositor_pad_span(const struct compositor_pad *pad, int a, int b)
{
        long long pmx = pad->per_mm_x > 0 ? pad->per_mm_x : 1, pmy = pad->per_mm_y > 0 ? pad->per_mm_y : 1;
        long long dx = (long long)(pad->mt_x[a] - pad->mt_x[b]) * 1000 / pmx, dy = (long long)(pad->mt_y[a] - pad->mt_y[b]) * 1000 / pmy;

        return (int)ui_touch_isqrt((unsigned long long)(dx * dx + dy * dy));
}

#define COMPOSITOR_PAD_PINCH_SLOP 4000
static void compositor_pinch(const struct ui_touch_event *e);

static void compositor_pad_pinch_emit(int kind, int scale)
{
        struct ui_touch_event e = {(enum ui_touch_kind)kind, compositor.pointer_x, compositor.pointer_y, 0, 0, scale};
        compositor_pinch(&e);
}

static int compositor_pad_pinch(struct compositor_pad *pad)
{
        int first = -1, second = -1, count = 0, span, scale;

        for (int slot = 0; slot < UI_TOUCH_SLOTS; slot++)
                if (pad->mt_down[slot])
                        count++, first < 0 ? (first = slot) : second < 0 ? (second = slot) : 0;
        if (count != pad->pinch_count)
        {
                if (pad->pinching)
                        compositor_pad_pinch_emit(UI_TOUCH_PINCH_END, pad->pinch_scale);
                pad->pinching = 0, pad->pinch_scale = UI_TOUCH_PINCH_ONE, pad->pinch_count = count;
                pad->pinch_ref = count == 2 ? compositor_pad_span(pad, first, second) : 0;
                return 0;
        }
        if (count != 2)
                return 0;
        span = compositor_pad_span(pad, first, second);
        if (!pad->pinching)
        {
                if (!ui_touch_span_past(pad->pinch_ref, span, COMPOSITOR_PAD_PINCH_SLOP))
                        return 0;
                pad->pinching = 1, pad->pinch_scale = UI_TOUCH_PINCH_ONE;
                compositor_pad_pinch_emit(UI_TOUCH_PINCH_BEGIN, UI_TOUCH_PINCH_ONE);
        }
        if ((scale = ui_touch_ratio(span, pad->pinch_ref, COMPOSITOR_PAD_PINCH_SLOP)) != pad->pinch_scale)
                pad->pinch_scale = scale, compositor_pad_pinch_emit(UI_TOUCH_PINCH_UPDATE, scale);
        return 1;
}

#define COMPOSITOR_PAD_GAIN_SLOW 40
#define COMPOSITOR_PAD_GAIN_FAST 240
#define COMPOSITOR_PAD_GAIN_TOP 614
#define COMPOSITOR_PAD_GAIN_PAUSE_NS 100000000ull

static void compositor_pad_gain(struct compositor_pad *pad, positive now, int *x, int *y)
{
        unsigned long long since = pad->gain_at, gap = now - since;
        long long ax = compositor_abs64(*x), ay = compositor_abs64(*y), turn = ax > ay ? ax : ay, speed, gain;

        pad->gain_at = now;
        if (!since || now <= since || gap > COMPOSITOR_PAD_GAIN_PAUSE_NS)
                { pad->gain_left_x = pad->gain_left_y = 0; return; }
        speed = turn * 1000000000ll / (long long)gap / COMPOSITOR_PAD_WHEEL;
        gain = speed <= COMPOSITOR_PAD_GAIN_SLOW ? 256
               : speed >= COMPOSITOR_PAD_GAIN_FAST ? COMPOSITOR_PAD_GAIN_TOP
               : 256 + (speed - COMPOSITOR_PAD_GAIN_SLOW) * (COMPOSITOR_PAD_GAIN_TOP - 256) / (COMPOSITOR_PAD_GAIN_FAST - COMPOSITOR_PAD_GAIN_SLOW);
        *x = compositor_scale_rem_i(*x, gain, 256, &pad->gain_left_x);
        *y = compositor_scale_rem_i(*y, gain, 256, &pad->gain_left_y);
}

static void compositor_pad_apply(unsigned int at, positive now)
{
        struct compositor_pad *pad = compositor_pad_of(at);
        int x, y, kind = compositor_pad_report(pad, &x, &y), pinch = compositor_pad_pinch(pad);

        if (kind == 1)
                compositor.raw_x = prast_counts(compositor.raw_x, x), compositor.raw_y = prast_counts(compositor.raw_y, y);
        else if (kind == 3 && x)
        {
                int flip = compositor.table && (compositor.table->scroll_off & WINDOW_SCROLL_FLIP) ? -1 : 1;
                compositor_space_step(compositor_space_current_screen(), x * flip);
        }
        else if (kind == 3 && y)
        {
                int flip = compositor.table && (compositor.table->scroll_off & WINDOW_SCROLL_FLIP) ? -1 : 1;
                if (y * flip < 0)
                        compositor_scenes_open(compositor_space_current_screen());
                else
                        compositor_scenes_close();
        }
        else if (kind == 2 && !pinch)
        {
                compositor.table->input_wheel_read[at]++, compositor.table->input_wheel_used[at]++, compositor.table->input_wheel_last[at] = now;
                compositor_pad_gain(pad, now, &x, &y);
                if (y)
                        compositor_wheel(y, 0, WINDOW_WHEEL_PRECISE);
                if (x)
                        compositor_wheel(x, 1, WINDOW_WHEEL_PRECISE);
                if (x || y)
                        pad->turned = 1;
        }
}

/* ---- touch marks, chips & write-only overlay scratch ---- */

static void compositor_spot_undraw(int slot)
{
        int *drawn = compositor.spot[slot].drawn;

        if (drawn[2])
                compositor_damage_over(drawn[0], drawn[1], drawn[2], drawn[2]), drawn[2] = 0;
}

static void compositor_spot_redraw(int slot)
{
        int radius = compositor_spot_radius(compositor.scale), *drawn = compositor.spot[slot].drawn;

        compositor_spot_undraw(slot);
        drawn[0] = compositor.spot[slot].x - radius, drawn[1] = compositor.spot[slot].y - radius, drawn[2] = 2 * radius;
        compositor_damage_over(drawn[0], drawn[1], drawn[2], drawn[2]);
}

static void compositor_spot_set(int slot, int x, int y)
{
        if (!compositor.spots_on || slot < 0 || slot >= UI_TOUCH_SLOTS ||
            (compositor.spot[slot].on == 1 && compositor.spot[slot].x == x && compositor.spot[slot].y == y))
                return;
        compositor.spot[slot].x = x, compositor.spot[slot].y = y, compositor.spot[slot].on = 1, compositor.spot[slot].alpha = 255;
        compositor.spots_shown |= 1u << slot, compositor.spots_fading &= ~(1u << slot);
        compositor_spot_redraw(slot);
}

static void compositor_spot_lift(int slot, positive now)
{
        if (slot < 0 || slot >= UI_TOUCH_SLOTS || compositor.spot[slot].on != 1)
                return;
        compositor.spot[slot].on = 2, compositor.spot[slot].lifted = now, compositor.spots_fading |= 1u << slot;
}

static unsigned int compositor_chip_stroke(long px, long py, long ax, long ay, long bx, long by, long radius)
{
        long dx = bx - ax, dy = by - ay, qx = px - ax, qy = py - ay;
        long long len2 = (long long)dx * dx + (long long)dy * dy, dot = (long long)qx * dx + (long long)qy * dy, d2, c;

        if (dot <= 0)
                d2 = (long long)qx * qx + (long long)qy * qy;
        else if (dot >= len2)
                d2 = (long long)(px - bx) * (px - bx) + (long long)(py - by) * (py - by);
        else
                { long long cross = (long long)qx * dy - (long long)qy * dx; d2 = cross * cross / len2; }
        c = (long long)radius + 1 - (long long)ui_touch_isqrt((unsigned long long)d2);
        return c <= 0 ? 0 : c >= 2 ? 255 : 128;
}

static void compositor_chip_stroke_into(unsigned char *layer, int w, int h, long ax, long ay, long bx, long by, long radius)
{
        long x0 = compositor_clamp64((ax < bx ? ax : bx) - radius / 2 - 2, 0, w), x1 = compositor_clamp64((ax > bx ? ax : bx) + radius / 2 + 3, 0, w);
        long y0 = compositor_clamp64((ay < by ? ay : by) - radius / 2 - 2, 0, h), y1 = compositor_clamp64((ay > by ? ay : by) + radius / 2 + 3, 0, h);

        for (long y = y0; y < y1; y++)
                for (long x = x0; x < x1; x++)
                {
                        unsigned int c = compositor_chip_stroke(2 * x + 1, 2 * y + 1, 2 * ax, 2 * ay, 2 * bx, 2 * by, radius);

                        if (c > layer[y * w + x])
                                layer[y * w + x] = (unsigned char)c;
                }
}

static void compositor_chip_segs(unsigned char *layer, int w, int h, long cx, long cy, long g, const signed char (*s)[4], int n, long r)
{
        for (int k = 0; k < n; k++)
                compositor_chip_stroke_into(layer, w, h, cx + s[k][0] * g / 2, cy + s[k][1] * g / 2, cx + s[k][2] * g / 2, cy + s[k][3] * g / 2, r);
}

static void compositor_chip_rect_strokes(unsigned char *layer, int w, int h, long x0, long y0, long x1, long y1, long r)
{
        long p[4][4] = {{x0, y0, x1, y0}, {x1, y0, x1, y1}, {x1, y1, x0, y1}, {x0, y1, x0, y0}};

        for (int k = 0; k < 4; k++)
                compositor_chip_stroke_into(layer, w, h, p[k][0], p[k][1], p[k][2], p[k][3], r);
}

static void compositor_chip_body(unsigned char *cover, int w, int h)
{
        long r = h / 2;

        for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++)
                        cover[y * w + x] = (unsigned char)(compositor_chip_stroke(2 * x + 1, 2 * y + 1, 2 * r, 2 * r, 2 * (w - r), 2 * r, 2 * r) *
                                                           COMPOSITOR_CHIP_BODY_COVER / 255);
}

static void compositor_chip_hide(void);

static int compositor_chip_prep(int w, int h, int zero_glyph)
{
        struct compositor_chip *c = &compositor.chip;

        if (w < 1 || h < 1 || w > COMPOSITOR_CHIP_W_MOST || h > COMPOSITOR_CHIP_H_MOST)
                return 0;
        if (!c->cover)
                c->cover = (unsigned char *)compositor_map_zeroed(2UL * COMPOSITOR_CHIP_W_MOST * COMPOSITOR_CHIP_H_MOST);
        if (!c->cover)
                return 0;
        compositor_chip_hide();
        compositor_chip_body(c->cover, w, h);
        if (zero_glyph)
                memory_zero(c->cover + (unsigned long)w * h, (positive)w * h);
        return 1;
}

static void compositor_chip_place(int *box)
{
        const struct compositor_chip *c = &compositor.chip;

        box[2] = c->w, box[3] = c->h;
        box[0] = c->kind == COMPOSITOR_CHIP_CONTROLS ? compositor.x[c->row] + c->rel_x : c->rel_x;
        box[1] = c->kind == COMPOSITOR_CHIP_CONTROLS ? compositor.y[c->row] + c->rel_y - c->slide : c->rel_y;
}

static void compositor_chip_redraw(void)
{
        struct compositor_chip *c = &compositor.chip;
        int box[5], changed = 0;

        compositor_chip_place(box), box[4] = (int)c->alpha;
        for (int i = 0; i < 5; i++)
                changed |= box[i] != c->drawn[i];
        if (!changed)
                return;
        if (c->drawn[2] > 0 && c->drawn[3] > 0)
                compositor_damage_over(c->drawn[0], c->drawn[1], c->drawn[2], c->drawn[3]);
        memory_copy(c->drawn, box, sizeof(c->drawn));
        if (c->drawn[2] > 0 && c->drawn[3] > 0)
                compositor_damage_over(c->drawn[0], c->drawn[1], c->drawn[2], c->drawn[3]);
}

static void compositor_chip_hide(void)
{
        struct compositor_chip *c = &compositor.chip;

        if (c->drawn[2] > 0 && c->drawn[3] > 0)
                compositor_damage_over(c->drawn[0], c->drawn[1], c->drawn[2], c->drawn[3]);
        memory_zero(c->drawn, sizeof(c->drawn)), c->kind = COMPOSITOR_CHIP_NONE, c->alpha = 0;
}

static void compositor_chip_show(int kind, int row, int cells, int rx, int ry, int w, int h, int slide, positive now, positive hold, positive fade)
{
        struct compositor_chip *c = &compositor.chip;

        c->kind = kind, c->row = row, c->cells = cells, c->rel_x = rx, c->rel_y = ry, c->w = w, c->h = h;
        c->slide = slide, c->alpha = 255, c->shown = now, c->hold = hold, c->fade = fade;
        compositor_chip_redraw();
}

static int compositor_chip_controls(int row, positive now)
{
        static const signed char s_close[2][4] = {{-2, -2, 2, 2}, {2, -2, -2, 2}}, s_min[1][4] = {{-2, 0, 2, 0}};
        int cells = row >= 0 && row < COMPOSITOR_ROWS && (compositor.asks[row] & WINDOW_NO_TAB) ? 2 : 3;
        int scale = compositor.scale, cell = UI_EDGE_CONTROL_CELL * scale / 100, w = cells * cell, h = COMPOSITOR_CHIP_HEIGHT_DP * scale / 100;
        long g = COMPOSITOR_CHIP_GLYPH_DP * scale / 100, cy = h / 2, r = 3 * scale / 200 > 2 ? 3 * scale / 200 : 2;
        unsigned char *layer;

        if (row < 0 || row >= COMPOSITOR_ROWS || !compositor_visible(row) || cell < 1 || (int)compositor.w[row] < w + 2 * cell || !compositor_chip_prep(w, h, 1))
                return 0;
        layer = compositor.chip.cover + (unsigned long)w * h;
        for (int at = 0; at < cells; at++)
        {
                long cx = (long)at * cell + cell / 2;
                int i = cells == 2 && at > 0 ? at + 1 : at;

                if (i == 0)
                        compositor_chip_segs(layer, w, h, cx, cy, g, s_close, 2, r);
                else if (i == 1)
                        compositor_chip_segs(layer, w, h, cx, cy, g, s_min, 1, r);
                else
                        compositor_chip_rect_strokes(layer, w, h, cx - g, cy - g, cx + g, cy + g, r);
        }
        compositor_chip_show(COMPOSITOR_CHIP_CONTROLS, row, cells, ((int)compositor.w[row] - w) / 2, COMPOSITOR_CHIP_TOP_DP * scale / 100,
                             w, h, compositor.table && compositor.table->motion ? 0 : h, now, COMPOSITOR_CHIP_HOLD_NS, (positive)ui_paced(COMPOSITOR_CHIP_FADE_NS));
        return 1;
}

static void compositor_chip_hint(const int *rect, int x, int y, int side, positive now)
{
        int scale = compositor.scale, vertical = side == UI_EDGE_LEFT || side == UI_EDGE_RIGHT;
        int w = (vertical ? COMPOSITOR_CHIP_HINT_H_DP : COMPOSITOR_CHIP_HINT_W_DP) * scale / 100;
        int h = (vertical ? COMPOSITOR_CHIP_HINT_W_DP : COMPOSITOR_CHIP_HINT_H_DP) * scale / 100;
        int m = COMPOSITOR_CHIP_HINT_MARGIN_DP * scale / 100, rx, ry;

        if (!compositor_chip_prep(w, h, 0))
                return;
        if (vertical)
                rx = side == UI_EDGE_LEFT ? rect[0] + m : rect[0] + rect[2] - w - m,
                ry = (int)compositor_clamp64(y - h / 2, rect[1] + m, rect[1] + rect[3] - h - m);
        else
                rx = (int)compositor_clamp64(x - w / 2, rect[0] + m, rect[0] + rect[2] - w - m),
                ry = side == UI_EDGE_BOTTOM ? rect[1] + rect[3] - h - m : rect[1] + m;
        compositor_chip_show(COMPOSITOR_CHIP_HINT, COMPOSITOR_NONE, 0, rx, ry, w, h, 0, now, COMPOSITOR_CHIP_HINT_NS, 0);
}

static void compositor_chip_drag(int action)
{
        struct compositor_chip *c = &compositor.chip;
        struct windows *table = compositor.table;
        int scale = compositor.scale, gap = COMPOSITOR_CHIP_DRAG_GAP_DP * scale / 100;
        int on_desktop = compositor_dnd.target == COMPOSITOR_DND_DESKTOP;
        unsigned int items = compositor_chip_drag_items;
        unsigned int kind = compositor_chip_drag_kind;
        unsigned int themed = table && table->themed ? ((table->theme * 16777619u) ^ (table->accent & 0xffffffu)) : 0u;
        positive uri_len = 0;
        const p8 *uris = items <= 1 ? compositor_dnd_uris(&uri_len) : null;
        unsigned int tag;

        if (action < 0)
        {
                compositor_chip_drag_items = compositor_chip_drag_kind = 0;
                if (c->kind == COMPOSITOR_CHIP_DRAG)
                        compositor_chip_hide();
                return;
        }
        tag = themed ^ ((unsigned int)scale << 20) ^ ((unsigned int)(action & 15) << 12) ^ ((unsigned int)on_desktop << 16) ^
              (kind << 8) ^ (items * 2654435761u) ^
              (uris && uri_len > 0 ? (unsigned int)memory_hash_33((address_any)uris, uri_len > 256 ? 256 : uri_len) : 0u);
        if (!tag)
                tag = 1;
        if (c->kind != COMPOSITOR_CHIP_DRAG || c->drag_tag != tag || !c->pixels)
        {
                int w = 0, h = 0;
                unsigned long pitch = 0;
                if (!icons_drag_preview_paint(action, items, kind, on_desktop, uris, uri_len,
                                              &c->pixels, &c->pixels_bytes, &pitch, &w, &h))
                        return;
                compositor_chip_hide();
                c->kind = COMPOSITOR_CHIP_DRAG, c->row = COMPOSITOR_NONE, c->cells = action, c->w = w, c->h = h;
                c->pitch = pitch, c->drag_tag = tag, c->slide = 0, c->alpha = 255;
                c->shown = clock_monotonic_nanoseconds(), c->hold = (positive)1 << 62, c->fade = 0;
        }
        c->rel_x = compositor.pointer_x + gap, c->rel_y = compositor.pointer_y + gap;
        compositor_chip_redraw();
}

static int compositor_chip_cell(int x, int y)
{
        const struct compositor_chip *c = &compositor.chip;
        int x0, y0, slop = UI_EDGE_CONTROL_SLOP * compositor.scale / 100, cell;

        if (c->kind != COMPOSITOR_CHIP_CONTROLS)
                return -1;
        x0 = compositor.x[c->row] + c->rel_x, y0 = compositor.y[c->row] + c->rel_y;
        if (x < x0 || x >= x0 + c->w || y < y0 - slop || y >= y0 + c->h + slop)
                return -1;
        cell = (x - x0) / (c->w / c->cells);
        if (cell >= c->cells)
                cell = c->cells - 1;
        return c->cells == 2 && cell > 0 ? cell + 1 : cell;
}

static int compositor_chip_on(int x, int y)
{
        int box[4];

        if (compositor.chip.kind == COMPOSITOR_CHIP_NONE)
                return 0;
        compositor_chip_place(box);
        return x >= box[0] && x < box[0] + box[2] && y >= box[1] && y < box[1] + box[3];
}

static void compositor_chip_tick(positive now)
{
        struct compositor_chip *c = &compositor.chip;
        positive elapsed, total;

        if (c->kind == COMPOSITOR_CHIP_NONE)
                return;
        if (c->kind == COMPOSITOR_CHIP_DRAG && !compositor_dnd_active())
        {
                compositor_chip_drag(-1);
                return;
        }
        elapsed = now > c->shown ? now - c->shown : 0, total = c->hold + c->fade;
        if (elapsed >= total) { compositor_chip_hide(); return; }
        c->alpha = elapsed <= c->hold ? 255 : (unsigned int)(255 * (total - elapsed) / c->fade);
        if (c->kind == COMPOSITOR_CHIP_CONTROLS)
        {
                b64 e = ui_bezier_at(&ui_ease, ui_progress((b64)elapsed, ui_paced((b64)COMPOSITOR_CHIP_SLIDE_NS)));
                c->slide = compositor.table && compositor.table->motion ? 0 : c->h - (int)(((b64)c->h * e) / UI_ONE);
        }
        compositor_chip_redraw();
}

static void compositor_chip_draw(const struct compositor_target *t)
{
        const struct compositor_chip *c = &compositor.chip;
        int box[4], layers = c->kind == COMPOSITOR_CHIP_HINT ? 1 : 2, x1, y1, x2, y2;

        if (c->kind == COMPOSITOR_CHIP_NONE || !c->alpha)
                return;
        compositor_chip_place(box);
        x1 = box[0] > t->x1 ? box[0] : t->x1, y1 = box[1] > t->y1 ? box[1] : t->y1;
        x2 = box[0] + box[2] < t->x2 ? box[0] + box[2] : t->x2, y2 = box[1] + box[3] < t->y2 ? box[1] + box[3] : t->y2;
        if (x2 <= x1 || y2 <= y1)
                return;
        compositor_reading(t);
        if (c->kind == COMPOSITOR_CHIP_DRAG && c->pixels && c->pitch)
        {
                memory_over_u32_rect(t->pixels + (unsigned long)(y1 - t->oy) * t->pitch + (unsigned long)(x1 - t->ox), t->pitch,
                                     c->pixels + (unsigned long)(y1 - box[1]) * c->pitch + (unsigned long)(x1 - box[0]), c->pitch,
                                     (positive)(x2 - x1), (positive)(y2 - y1));
                return;
        }
        for (int layer = 0; layer < layers; layer++)
                memory_mix_const_u32_rect(t->pixels + (unsigned long)(y1 - t->oy) * t->pitch + (unsigned long)(x1 - t->ox), t->pitch,
                                          c->cover + (unsigned long)layer * c->w * c->h + (unsigned long)(y1 - box[1]) * c->w + (unsigned long)(x1 - box[0]),
                                          (positive)c->w, (positive)(x2 - x1), (positive)(y2 - y1),
                                          c->kind == COMPOSITOR_CHIP_HINT || layer ? COMPOSITOR_CHIP_GLYPH : COMPOSITOR_CHIP_BODY, c->alpha);
}

static int compositor_spots_any(int fading) { return (fading ? compositor.spots_fading : compositor.spots_shown) != 0 || compositor.chip.kind != COMPOSITOR_CHIP_NONE; }

static void compositor_spots_tick(positive now)
{
        compositor_chip_tick(now);
        for (unsigned int slot = 0; slot < UI_TOUCH_SLOTS; slot++)
        {
                positive since;
                unsigned int alpha;

                if (compositor.spot[slot].on != 2)
                        continue;
                since = now > compositor.spot[slot].lifted ? now - compositor.spot[slot].lifted : 0;
                if (since >= COMPOSITOR_SPOT_FADE_NS)
                {
                        compositor_spot_undraw((int)slot);
                        compositor.spot[slot].on = 0, compositor.spot[slot].alpha = 0;
                        compositor.spots_shown &= ~(1u << slot), compositor.spots_fading &= ~(1u << slot);
                        continue;
                }
                if ((alpha = (unsigned int)((COMPOSITOR_SPOT_FADE_NS - since) * 255 / COMPOSITOR_SPOT_FADE_NS)) != compositor.spot[slot].alpha)
                        compositor.spot[slot].alpha = alpha, compositor_spot_redraw((int)slot);
        }
}

static void compositor_spots_clear(void)
{
        for (unsigned int slot = 0; slot < UI_TOUCH_SLOTS; slot++)
                compositor_spot_undraw((int)slot), compositor.spot[slot].on = 0;
        compositor.spots_shown = compositor.spots_fading = 0;
}

static void compositor_spots_ready(void)
{
        int radius = compositor_spot_radius(compositor.scale);
        compositor_corner_mask(radius), compositor_corner_mask(radius - compositor_px1(compositor.scale));
}

static void compositor_spots_marks(const struct compositor_target *t)
{
        if (!compositor.spots_shown)
                return;
        for (unsigned int slot = 0; slot < UI_TOUCH_SLOTS; slot++)
                if (compositor.spot[slot].on)
                        compositor_spot_draw(t, compositor.spot[slot].x, compositor.spot[slot].y, compositor.scale, compositor.spot[slot].alpha);
}

static void compositor_spots_draw(const struct compositor_target *t) { compositor_spots_marks(t), compositor_chip_draw(t); }

#define COMPOSITOR_OVERLAY_PIXELS ((unsigned long)COMPOSITOR_CHIP_W_MOST * COMPOSITOR_CHIP_H_MOST)
_Static_assert(COMPOSITOR_OVERLAY_PIXELS >= (unsigned long)CP_SPAN_MOST * CP_SPAN_MOST, "overlay scratch fits cursor");
_Static_assert(COMPOSITOR_OVERLAY_PIXELS >= (unsigned long)(2 * COMPOSITOR_MASK_MOST) * (2 * COMPOSITOR_MASK_MOST), "overlay scratch fits spot");
static unsigned int *compositor_overlay_scratch;

static int compositor_overlay_compose(const struct compositor_target *t, const struct compositor_frame *frames, unsigned int count,
                                      const int rect[4], void (*draw)(const struct compositor_target *))
{
        int box[4] = {rect[0], rect[1], rect[2], rect[3]}, clip[4] = {t->x1, t->y1, t->x2, t->y2};

        compositor_meet(box, clip);
        if (box[2] <= box[0] || box[3] <= box[1])
                return 1;
        if ((unsigned long)(box[2] - box[0]) * (unsigned long)(box[3] - box[1]) > COMPOSITOR_OVERLAY_PIXELS)
                return 0;
        if (!compositor_overlay_scratch)
                compositor_overlay_scratch = (unsigned int *)compositor_map_zeroed(4ul * COMPOSITOR_OVERLAY_PIXELS);
        if (!compositor_overlay_scratch)
                return 0;
        struct compositor_target square = {compositor_overlay_scratch, (unsigned long)(box[2] - box[0]), t->width, t->height,
                                           box[0], box[1], box[2], box[3], box[0], box[1], 0, 0};
        compositor_scene(&square, frames, count), draw(&square);
        compositor_blit(t, box[0], box[1], box[2] - box[0], box[3] - box[1], compositor_overlay_scratch, (unsigned long)(box[2] - box[0]));
        return 1;
}

static void compositor_spots_compose(const struct compositor_target *t, const struct compositor_frame *frames, unsigned int count)
{
        const struct compositor_chip *c = &compositor.chip;
        int radius = compositor_spot_radius(compositor.scale), box[4];

        for (unsigned int slot = 0; slot < UI_TOUCH_SLOTS; slot++)
                if (compositor.spot[slot].on)
                {
                        int sbox[4] = {compositor.spot[slot].x - radius, compositor.spot[slot].y - radius,
                                       compositor.spot[slot].x + radius, compositor.spot[slot].y + radius};
                        if (!compositor_overlay_compose(t, frames, count, sbox, compositor_spots_marks))
                                return;
                }
        if (c->kind == COMPOSITOR_CHIP_NONE || !c->alpha || (!c->cover && !c->pixels))
                return;
        compositor_chip_place(box);
        {
                int edge[4] = {box[0], box[1], box[0] + box[2], box[1] + box[3]};
                if (!compositor_overlay_compose(t, frames, count, edge, compositor_spots_draw))
                        compositor_spots_draw(t);
        }
}

static void compositor_cursor_overlay_draw(const struct compositor_target *square)
{
        if (compositor_spots_any(0))
        {
                compositor_spots_marks(square);
                if (compositor.chip.kind != COMPOSITOR_CHIP_NONE && compositor.chip.alpha && (compositor.chip.cover || compositor.chip.pixels))
                        compositor_chip_draw(square);
        }
        compositor_cursor_draw(square, compositor.cursor.x, compositor.cursor.y, &compositor.cursor.drawn_as,
                               compositor_cursor_ink(0, 0), compositor_cursor_ink(1, 0));
}

static void compositor_cursor_compose(const struct compositor_target *t, const struct compositor_frame *frames, unsigned int count)
{
        int hot_x, hot_y, span = compositor_pointer_span(&compositor.cursor.drawn_as, &hot_x, &hot_y);
        int box[4] = {compositor.cursor.x - hot_x, compositor.cursor.y - hot_y, compositor.cursor.x - hot_x + span, compositor.cursor.y - hot_y + span};

        if (compositor.cursor.drawn && !compositor_overlay_compose(t, frames, count, box, compositor_cursor_overlay_draw))
                compositor_cursor_draw(t, compositor.cursor.x, compositor.cursor.y, &compositor.cursor.drawn_as,
                                       compositor_cursor_ink(0, 0), compositor_cursor_ink(1, 0));
}

static void compositor_touch_settings_read(void)
{
        char word[16];
        long value;
        int on;

        compositor_word(SETTING_TOUCH_PATH, word, sizeof(word));
        compositor_setting_kept(SETTING_TOUCH_PATH, word, &value);
        on = value == 0;
        if (!on && compositor.spots_on)
                compositor_spots_clear();
        compositor.spots_on = on;
        compositor_setting_apply_binds(COMPOSITOR_SET_TOUCH);
}

/*
        Where a touch lands on the screens: a touch screen inside the machine is the built-in panel's, and one on an external bus (USB)
        is the primary's, which is output 0 (kms.c lays the primary first). Its places are the panel's own, however big the touch
        screen is: the range the kernel gives its axes is taken as the whole panel, from its minimum to its maximum, and an axis with no
        range (or one place only) is taken as the panel's own places, so a device that says nothing is not one place.
*/
static void compositor_touch_point(unsigned int at, int slot, int *x, int *y)
{
        const struct compositor_touch_screen *screen = &compositor.screen_touch[at];
        int sx, sy, width, height, out = 0, panel_w, panel_h, u, v, px, py, low_x, high_x, low_y, high_y;
        unsigned int degrees = 0;

        for (unsigned int k = 0; k < compositor.outputs && !screen->external; k++)
                if (compositor_builtin_panel(compositor.output[k].name)) { out = (int)k; break; }
        compositor_output_rect(out, &sx, &sy, &width, &height);
        if ((unsigned int)out < compositor.outputs)
                degrees = compositor.output[out].degrees;
        // The panel's own size and the point on it. A screen turned a quarter is laid out with its width and height swapped.
        panel_w = degrees % 180 == 90 ? height : width;
        panel_h = degrees % 180 == 90 ? width : height;
        low_x = screen->range[0], high_x = screen->range[1], low_y = screen->range[2], high_y = screen->range[3];
        if (high_x <= low_x)
                low_x = 0, high_x = panel_w - 1;
        if (high_y <= low_y)
                low_y = 0, high_y = panel_h - 1;
        u = prast_tablet(screen->x[slot], low_x, high_x, panel_w - 1);
        v = prast_tablet(screen->y[slot], low_y, high_y, panel_h - 1);
        // The same turn the picture takes (windows_rotate_at, run backwards), so the finger is on what it touches.
        px = u, py = v;
        if (degrees == 90)
                px = v, py = panel_w - 1 - u;
        else if (degrees == 180)
                px = width - 1 - u, py = height - 1 - v;
        else if (degrees == 270)
                px = width - 1 - v, py = u;
        *x = sx + px;
        *y = sy + py;
}

#ifndef COMPOSITOR_EVIOCGMTSLOTS
#define COMPOSITOR_EVIOCGMTSLOTS(bytes) (0x80000000u | (bytes) << 16 | 0x450au)
#endif

static b32 compositor_mt_slots(unsigned int at, int ids[UI_TOUCH_SLOTS], int xs[UI_TOUCH_SLOTS], int ys[UI_TOUCH_SLOTS], int *slot)
{
        struct { unsigned int code; int values[UI_TOUCH_SLOTS]; } asked;
        const unsigned int codes[3] = {COMPOSITOR_ABS_MT_TRACKING_ID, COMPOSITOR_ABS_MT_POSITION_X, COMPOSITOR_ABS_MT_POSITION_Y};
        int *into[3] = {ids, xs, ys};
        struct compositor_absinfo current = {0};

        for (int k = 0; k < UI_TOUCH_SLOTS; k++)
                ids[k] = -1;
        if (at >= COMPOSITOR_INPUTS || compositor.inputs[at] < 0)
                return false;
        for (unsigned int c = 0; c < 3; c++)
        {
                memory_zero(&asked, sizeof asked), asked.code = codes[c];
                if (system_control(compositor.inputs[at], COMPOSITOR_EVIOCGMTSLOTS((unsigned int)sizeof asked), &asked) != 0)
                {
                        for (int k = 0; k < UI_TOUCH_SLOTS; k++)
                                ids[k] = -1;
                        return false;
                }
                /*
                        The kernel writes the values of the slots it has and leaves the rest of the buffer as it was: those are
                        none (-1), not a contact at the top left.
                */
                memory_zero(&asked, sizeof asked), asked.code = codes[c];
                for (int k = 0; k < UI_TOUCH_SLOTS; k++)
                        asked.values[k] = -1;
                if (system_control(compositor.inputs[at], COMPOSITOR_EVIOCGMTSLOTS((unsigned int)sizeof asked), &asked) != 0)
                {
                        for (int k = 0; k < UI_TOUCH_SLOTS; k++)
                                ids[k] = -1;
                        return false;
                }
                for (int k = 0; k < UI_TOUCH_SLOTS; k++)
                        into[c][k] = c == 0 && asked.values[k] < 0 ? -1 : asked.values[k];
        }
        if (slot && system_control(compositor.inputs[at], COMPOSITOR_EVIOCGABS(COMPOSITOR_ABS_MT_SLOT), &current) == 0)
                *slot = current.value;
        return true;
}

/*
        One report of a touch screen (protocol B: its slots, protocol A: one contact at a time, its packets ended by MT reports). A
        contact's place is kept on its slot; a packet of protocol A is the contact at the index of the packets before it.
*/
static void compositor_touch_event(unsigned int at, const struct compositor_report_event *event)
{
        struct compositor_touch_screen *screen = &compositor.screen_touch[at];
        int slot = screen->slots ? screen->slot : 0, packet;

        if (screen->dropped)
                return;
        if (event->type == COMPOSITOR_EV_SYN && event->code == COMPOSITOR_SYN_MT_REPORT)
        {
                if (!screen->slots)
                {
                        if (screen->pending && screen->packets < UI_TOUCH_SLOTS)
                                screen->packets++;
                        screen->pending = 0, screen->reports = 1;
                }
                return;
        }
        if (event->type == COMPOSITOR_EV_ABS && event->code == COMPOSITOR_ABS_MT_SLOT)
        {
                // A slot the kernel does not announce is none: the contact events that follow it are not tracked until it names one it has.
                if (screen->slots)
                        screen->slot = event->value >= 0 && event->value < screen->slot_count ? event->value : -1;
                return;
        }
        if (slot < 0 || slot >= UI_TOUCH_SLOTS)
                return;
        packet = screen->packets < UI_TOUCH_SLOTS ? screen->packets : UI_TOUCH_SLOTS - 1;
        if (event->type == COMPOSITOR_EV_ABS && screen->slots && event->code == COMPOSITOR_ABS_MT_TRACKING_ID)
        {
                screen->id[slot] = event->value < 0 ? -1 : event->value;
                // A lifted contact's tool and size are forgotten; the next one on this slot says its own.
                if (event->value < 0)
                        screen->palm[slot] = 0, screen->major[slot] = -1;
        }
        else if (event->type == COMPOSITOR_EV_ABS && screen->slots && event->code == COMPOSITOR_ABS_MT_TOOL_TYPE)
                screen->palm[slot] = event->value == COMPOSITOR_MT_TOOL_PALM;
        else if (event->type == COMPOSITOR_EV_ABS && screen->slots && event->code == COMPOSITOR_ABS_MT_TOUCH_MAJOR)
                screen->major[slot] = event->value;
        else if (event->type == COMPOSITOR_EV_ABS && screen->slots && event->code == COMPOSITOR_ABS_MT_POSITION_X)
                screen->x[slot] = event->value;
        else if (event->type == COMPOSITOR_EV_ABS && screen->slots && event->code == COMPOSITOR_ABS_MT_POSITION_Y)
                screen->y[slot] = event->value;
        else if (event->type == COMPOSITOR_EV_ABS && !screen->slots && event->code == 0u)
                screen->x[packet] = event->value, screen->pending = 1;
        else if (event->type == COMPOSITOR_EV_ABS && !screen->slots && event->code == 1u)
                screen->y[packet] = event->value, screen->pending = 1;
        else if (event->type == COMPOSITOR_EV_KEY && event->code == COMPOSITOR_BTN_TOUCH && !screen->slots)
                screen->id[0] = event->value ? 0 : -1;
}

// Protocol A's contacts of one frame (compositor_touch_report): when the frame had MT reports, the packets it had are the contacts, the
// first on index 0 and so on, and no others; a frame with none has its one contact by BTN_TOUCH, as it always was.
static void compositor_touch_packets(struct compositor_touch_screen *screen)
{
        int count = screen->packets + screen->pending;

        if (!screen->slots && screen->reports)
                for (int slot = 0; slot < UI_TOUCH_SLOTS; slot++)
                        screen->id[slot] = slot < count ? slot : -1;
        screen->packets = screen->pending = screen->reports = 0;
}

// Whether a contact is too large to be a finger: its ABS_MT_TOUCH_MAJOR is in the upper half of the range the device gives that axis. A
// device without the axis (its range is none) says nothing of the kind, and a contact with no size yet is taken as a finger.
static int compositor_touch_large(const struct compositor_touch_screen *screen, int slot)
{
        long long low = screen->major_range[0], high = screen->major_range[1];

        return high > low && screen->major[slot] >= 0 && ((long long)screen->major[slot] - low) * 2 >= high - low;
}

static void compositor_touch_button(unsigned int code, int down)
{
        compositor.touching = 1, compositor_press(code, down), compositor.touching = 0;
}

static void compositor_touch_motion(int x, int y, positive now)
{
        compositor.touch.x = x, compositor.touch.y = y;
        compositor_predict_place(COMPOSITOR_PREDICT_TOUCH, x, y, now);
        compositor.kept_x = compositor.real_x, compositor.kept_y = compositor.real_y;
        compositor.touching = 1, compositor_motion(), compositor.touching = 0;
}

static void compositor_touch_resume(void)
{
        compositor.touch.resumed = 1, compositor_touch_button(COMPOSITOR_BTN_LEFT, 1), compositor.touch.resumed = 0;
}

static void compositor_touch_cancel(void)
{
        compositor.touching = 1, compositor_release_as(COMPOSITOR_BTN_LEFT, 0, WINDOW_KEY_CANCEL), compositor.touching = 0;
}

static void compositor_touch_right(void)
{
        compositor_touch_button(COMPOSITOR_BTN_RIGHT, 1), compositor_touch_button(COMPOSITOR_BTN_RIGHT, 0);
}

#define COMPOSITOR_PINCH_LEGACY_LOW 64
#define COMPOSITOR_PINCH_LEGACY_STEPS 16

static void compositor_pinch_legacy(int row, int scale)
{
        int steps = 0;

        while (steps++ < COMPOSITOR_PINCH_LEGACY_STEPS && (long)scale * 4 >= (long)compositor.touch.pinch_level * 5 &&
               compositor.touch.pinch_level < (1 << 20))
                compositor.touch.pinch_level = compositor.touch.pinch_level * 5 / 4, compositor_post(row, WINDOW_EVENT_WHEEL, WINDOW_KEY_CONTROL, 120, 0);
        while (steps++ < 2 * COMPOSITOR_PINCH_LEGACY_STEPS && (long)scale * 5 <= (long)compositor.touch.pinch_level * 4 &&
               compositor.touch.pinch_level > COMPOSITOR_PINCH_LEGACY_LOW)
                compositor.touch.pinch_level = compositor.touch.pinch_level * 4 / 5, compositor_post(row, WINDOW_EVENT_WHEEL, WINDOW_KEY_CONTROL, -120, 0);
}

static void compositor_pinch(const struct ui_touch_event *e)
{
        struct compositor_touch *touch = &compositor.touch;
        int row, x, y;
        unsigned int flags = e->kind == UI_TOUCH_PINCH_BEGIN ? WINDOW_PINCH_BEGIN : e->kind == UI_TOUCH_PINCH_END ? WINDOW_PINCH_END : 0;

        if (e->kind == UI_TOUCH_PINCH_BEGIN)
                touch->pinch_row = compositor_picture_under(e->x, e->y), touch->pinch_level = WINDOW_PINCH_ONE;
        row = touch->pinch_row;
        if (row >= 0 && compositor_visible(row))
        {
                compositor_window_point(row, e->x, e->y, &x, &y);
                x = (int)compositor_clamp64(x, 0, 0x7fff), y = (int)compositor_clamp64(y, 0, 0x7fff);
                compositor.touching = 1;
                if (__atomic_load_n(&compositor.table->pinch_wanted[row], __ATOMIC_ACQUIRE))
                        compositor_post(row, WINDOW_EVENT_PINCH, flags, e->scale, window_pinch_pack(x, y));
                else if (e->kind == UI_TOUCH_PINCH_UPDATE)
                        compositor_pinch_legacy(row, e->scale);
                compositor.touching = 0;
        }
        if (e->kind == UI_TOUCH_PINCH_END)
                touch->pinch_row = COMPOSITOR_NONE;
}

static void compositor_touch_grab_clear(unsigned int kind)
{
        if (compositor.active_grab.kind == kind)
                compositor_grab_clear();
}

static void compositor_touch_apply(unsigned int at, const struct ui_touch_out *out, positive now)
{
        int wheel = 0, dark = compositor.dark && compositor_mobile_handset();

        for (unsigned int index = 0; index < out->count; index++)
        {
                const struct ui_touch_event *e = &out->event[index];

                //      A phone's dark screen activates nothing: a finger that lets go is a cancel, and no press, move, hold, right click or
                //      wheel turn is made. The ends of a hold, a turn and a pinch still pass, so what they began is let go.
                if (dark)
                {
                        switch (e->kind)
                        {
                        case UI_TOUCH_RELEASE:
                                compositor.touch.closing = COMPOSITOR_NONE, compositor_touch_grab_clear(COMPOSITOR_GRAB_TOUCH_CLOSE);
                                compositor_predict_clear(COMPOSITOR_PREDICT_TOUCH), compositor_touch_cancel();
                                continue;
                        case UI_TOUCH_CANCEL: case UI_TOUCH_HOLD_END: case UI_TOUCH_TURN_END: case UI_TOUCH_PINCH_END: case UI_TOUCH_IDLE:
                                break;
                        default:
                                continue;
                        }
                }
                switch (e->kind)
                {
                case UI_TOUCH_START:
                        compositor.touch.device = (int)at;
                        compositor.touch.physical = at < COMPOSITOR_INPUTS && compositor_input_physical[at];
                        compositor.touch.hidden = 1, compositor_access_let_go(), compositor.touch.closing = compositor.touch.hold_row = COMPOSITOR_NONE;
                        compositor_access_seen(WINDOWS_MODALITY_TOUCH);
                        compositor_touch_grab_clear(COMPOSITOR_GRAB_TOUCH_CLOSE), compositor_touch_grab_clear(COMPOSITOR_GRAB_TOUCH_HOLD);
                        compositor_touch_motion(e->x, e->y, now);
                        break;
                case UI_TOUCH_MOVE: compositor_touch_motion(e->x, e->y, now); break;
                case UI_TOUCH_PRESS: compositor_touch_button(COMPOSITOR_BTN_LEFT, 1); break;
                case UI_TOUCH_RELEASE:
                        compositor.touch.closing = COMPOSITOR_NONE, compositor_touch_grab_clear(COMPOSITOR_GRAB_TOUCH_CLOSE);
                        compositor_predict_clear(COMPOSITOR_PREDICT_TOUCH), compositor_touch_button(COMPOSITOR_BTN_LEFT, 0);
                        break;
                case UI_TOUCH_CANCEL: compositor_touch_cancel(); break;
                case UI_TOUCH_CLOSE:
                        compositor_predict_clear(COMPOSITOR_PREDICT_TOUCH);
                        if (compositor.touch.closing >= 0)
                                compositor.press = COMPOSITOR_NONE, compositor_close(compositor.touch.closing);
                        compositor.touch.closing = COMPOSITOR_NONE, compositor_touch_grab_clear(COMPOSITOR_GRAB_TOUCH_CLOSE);
                        break;
                case UI_TOUCH_RESUME:
                        compositor.touch.closing = COMPOSITOR_NONE, compositor_touch_grab_clear(COMPOSITOR_GRAB_TOUCH_CLOSE);
                        compositor_touch_resume();
                        break;
                case UI_TOUCH_RIGHT: compositor_touch_right(); break;
                case UI_TOUCH_WHEEL:
                        compositor.touching = 1, wheel = 1;
                        compositor_wheel(e->v120, e->horizontal, WINDOW_WHEEL_PRECISE);
                        break;
                case UI_TOUCH_TURN_END: compositor_wheel(0, 0, WINDOW_WHEEL_PRECISE | WINDOW_WHEEL_STOP); break;
                case UI_TOUCH_HOLD:
                        {
                                int tab;

                                compositor_predict_place(COMPOSITOR_PREDICT_TOUCH, compositor.touch.x, compositor.touch.y, now);
                                compositor.touch.holding = 1, compositor_touch_cancel();
                                compositor.touch.hold_row = compositor_under(compositor.pointer_x, compositor.pointer_y, &tab);
                                if (compositor.touch.hold_row >= 0)
                                        compositor_grab_set(COMPOSITOR_GRAB_TOUCH_HOLD, compositor.touch.hold_row, COMPOSITOR_BTN_LEFT, 0);
                                compositor_touch_right(), compositor.touch.holding = 0;
                        }
                        break;
                case UI_TOUCH_HOLD_END:
                        if (compositor.touch.hold_row >= 0)
                                compositor_post(compositor.touch.hold_row, WINDOW_EVENT_BUTTON,
                                                WINDOW_KEY_TOUCH | WINDOW_KEY_CANCEL | WINDOW_KEY_HOLD, COMPOSITOR_BTN_LEFT, 0);
                        compositor.touch.hold_row = COMPOSITOR_NONE, compositor_touch_grab_clear(COMPOSITOR_GRAB_TOUCH_HOLD);
                        break;
                case UI_TOUCH_IDLE: compositor_predict_clear(COMPOSITOR_PREDICT_TOUCH); break;
                case UI_TOUCH_PINCH_BEGIN:
                case UI_TOUCH_PINCH_UPDATE:
                case UI_TOUCH_PINCH_END:
                        compositor_pinch(e);
                        break;
                }
        }
        if (wheel)
                compositor.touching = 0;
}

#ifdef CONFIG_MOONWATER_WAYLAND
static void compositor_wl_touch_report(unsigned int at, int dropped);
#endif

static int compositor_swipe_screen(int x, int y, int *rect, int *number)
{
        unsigned int count;
        const int (*screens)[4] = compositor_screens(&count);

        for (unsigned int at = 0; at < count; at++)
                if (x >= screens[at][0] && x < screens[at][0] + screens[at][2] && y >= screens[at][1] && y < screens[at][1] + screens[at][3])
                        return memory_copy(rect, screens[at], 4 * sizeof(int)), *number = (int)at, 1;
        return 0;
}

static int compositor_swipe_landing(unsigned int at, positive now, const struct ui_touch_frame *frame, int slot)
{
        struct compositor_swipe *swipe = &compositor.swipe;
        int x = frame->x[slot], y = frame->y[slot], rect[4] = {0, 0, 0, 0}, number = -1, row = COMPOSITOR_NONE, side = UI_EDGE_NONE;
        int band = UI_EDGE_BAND * compositor.scale / 100, cell = compositor_chip_cell(x, y);

        if (cell >= 0)
                side = UI_EDGE_CONTROL;
        else
        {
                int tab = TASKBAR_HIT_NONE, under, on = 0;

                if (!compositor_chip_on(x, y))
                        compositor_chip_hide();
                if (!compositor_swipe_screen(x, y, rect, &number))
                        return 0;
                side = ui_edge_band_side(x, y, rect, band);
                under = compositor_under(x, y, &tab);
                if (tab == TASKBAR_HIT_NONE && under >= 0 && y >= compositor.y[under] && y - compositor.y[under] < band)
                {
                        compositor.touching = 1;
                        if (!compositor_edge_zone(under, x, y))
                                side = UI_EDGE_TOP;
                        compositor.touching = 0;
                }
                if (side == UI_EDGE_LEFT || side == UI_EDGE_RIGHT)
                {
                        if ((side == UI_EDGE_LEFT ? compositor.side_left : compositor.side_right) == COMPOSITOR_SIDE_OFF)
                                return 0;
                }
                else if (side != UI_EDGE_TOP && side != UI_EDGE_BOTTOM)
                        return 0;
                if (compositor.drag >= 0 || compositor.resize >= 0 || tab != TASKBAR_HIT_NONE)
                        return 0;
                if (under >= 0)
                        compositor.touching = 1,
                        on = compositor_on_button(under, x, y, compositor_close_box) || compositor_on_button(under, x, y, compositor_minimize_box),
                        compositor.touching = 0;
                if (on || (side == UI_EDGE_TOP && under < 0))
                        return 0;
                row = under;
        }
        swipe->state = COMPOSITOR_SWIPE_UNDECIDED, swipe->device = (int)at, swipe->slot = slot;
        swipe->side = side, swipe->cell = cell, swipe->row = row, swipe->screen = number;
        memory_copy(swipe->rect, rect, sizeof(rect));
        swipe->x0 = x, swipe->y0 = y, swipe->deadline = now + (positive)ui_hold_ns;
        memory_copy(&swipe->landing, frame, sizeof(*frame));
        return 1;
}

static void compositor_touch_feed(unsigned int at, positive now, const struct ui_touch_frame *landing, struct ui_touch_frame *report)
{
        struct ui_touch_out out;

        ui_touch_begin(&compositor.touch.gesture, landing, &out);
        compositor_touch_apply(at, &out, now);
        report->pointer_x = compositor.pointer_x, report->pointer_y = compositor.pointer_y;
        report->busy = compositor.drag >= 0 || compositor.resize >= 0;
        ui_touch_report(&compositor.touch.gesture, report, &out);
        compositor_touch_apply(at, &out, now);
#ifdef CONFIG_MOONWATER_WAYLAND
        compositor_wl_touch_report(at, 0);
#endif
}

static void compositor_swipe_hand(unsigned int at, positive now, const struct ui_touch_frame *frame)
{
        struct ui_touch_frame report;

        compositor.swipe.state = COMPOSITOR_SWIPE_NONE;
        if (at < COMPOSITOR_INPUTS && compositor.swipe.slot >= 0 && compositor.swipe.slot < UI_TOUCH_SLOTS)
                compositor.screen_touch[at].was[compositor.swipe.slot] = -1;
        memory_copy(&report, frame, sizeof(report));
        compositor_touch_feed(at, now, &compositor.swipe.landing, &report);
        if (at < COMPOSITOR_INPUTS && compositor.swipe.slot >= 0 && compositor.swipe.slot < UI_TOUCH_SLOTS)
                compositor.screen_touch[at].was[compositor.swipe.slot] = compositor.screen_touch[at].id[compositor.swipe.slot];
}

static void compositor_swipe_act(unsigned int at, positive now, const struct ui_touch_frame *frame)
{
        struct compositor_swipe *swipe = &compositor.swipe;
        int row = swipe->row, thick = taskbar_thick(compositor.scale), span = COMPOSITOR_SWIPE_LAUNCHER_DP * compositor.scale / 100, how;

        // In mobile mode the bottom edge is the way home and between the apps, over a fullscreen app too: the finger takes the app.
        if (swipe->side == UI_EDGE_BOTTOM &&
            (how = compositor_mobile_track_begin(swipe->screen, swipe->x0, swipe->y0, frame->x[swipe->slot], frame->y[swipe->slot], now)))
        {
                swipe->armed_row = COMPOSITOR_NONE;
                swipe->state = how == 1 ? COMPOSITOR_SWIPE_TRACK : COMPOSITOR_SWIPE_SWIPED;
                return;
        }
        if (row >= 0 && compositor.fullscreen[row] && (swipe->armed_row != row || now >= swipe->armed_until))
        {
                swipe->armed_row = row, swipe->armed_until = now + COMPOSITOR_SWIPE_ARM_NS;
                compositor_chip_hint(swipe->rect, swipe->x0, swipe->y0, swipe->side, now);
                compositor_swipe_hand(at, now, frame);
                return;
        }
        swipe->armed_row = COMPOSITOR_NONE;
        if (swipe->side == UI_EDGE_TOP)
        {
                if (!compositor_chip_controls(row, now)) { compositor_swipe_hand(at, now, frame); return; }
                compositor_raise(row), compositor_focus(row);
        }
        else if (swipe->side == UI_EDGE_BOTTOM)
                compositor_table_button_set(swipe->x0 - span / 2, swipe->rect[1] + swipe->rect[3] - thick, span, thick, TASKBAR_BOTTOM, (unsigned int)swipe->screen),
                compositor_launcher_show();
        else if ((swipe->side == UI_EDGE_LEFT ? compositor.side_left : compositor.side_right) == COMPOSITOR_SIDE_WINDOWS)
                compositor_focus_step(), compositor_focus_commit();
        else
        {
                int right = swipe->side == UI_EDGE_RIGHT;
                compositor_table_button_set(right ? swipe->rect[0] + swipe->rect[2] - thick : swipe->rect[0], swipe->y0 - span / 2, thick, span,
                                            right ? TASKBAR_RIGHT : TASKBAR_LEFT, (unsigned int)swipe->screen);
                if (right)
                        compositor_script_say("volume_button");
                else
                        compositor_launcher_show();
        }
        swipe->state = COMPOSITOR_SWIPE_SWIPED;
}

static int compositor_swipe_report(unsigned int at, positive now, const struct ui_touch_frame *frame)
{
        struct compositor_swipe *swipe = &compositor.swipe;
        int other = -1, count = ui_touch_fingers(frame, -1, &other), verdict, reach;

        // Mobile mode's finger on its way up from the bottom edge, or on the switcher: followed until it lifts (mobile.c), and the
        // others with it are nobody's.
        if (swipe->state == COMPOSITOR_SWIPE_TRACK || swipe->state == COMPOSITOR_SWIPE_CARD)
        {
                int on = swipe->slot >= 0 && swipe->slot < UI_TOUCH_SLOTS && frame->id[swipe->slot] >= 0 && frame->id[swipe->slot] == swipe->landing.id[swipe->slot];
                int track = swipe->state == COMPOSITOR_SWIPE_TRACK;

                if (!on)
                {
                        swipe->state = count ? COMPOSITOR_SWIPE_SWIPED : COMPOSITOR_SWIPE_NONE;
                        track ? compositor_mobile_track_end(now, 0) : compositor_mobile_card_release(now);
                }
                else if (!(track ? compositor_mobile_track_move(frame->x[swipe->slot], frame->y[swipe->slot], now)
                                 : compositor_mobile_card_move(frame->x[swipe->slot], frame->y[swipe->slot], now)))
                        swipe->state = COMPOSITOR_SWIPE_SWIPED;
                return 1;
        }
        if (swipe->state == COMPOSITOR_SWIPE_SWIPED)
                return !count ? (void)(swipe->state = COMPOSITOR_SWIPE_NONE) : (void)0, 1;
        if (swipe->state == COMPOSITOR_SWIPE_UNDECIDED)
        {
                if (!count)
                {
                        if (swipe->side == UI_EDGE_CONTROL)
                        {
                                int cell = swipe->cell, row = compositor.chip.row;

                                swipe->state = COMPOSITOR_SWIPE_NONE, compositor_chip_hide();
                                if (row >= 0 && row < COMPOSITOR_ROWS && compositor_visible(row))
                                        cell == 0 ? compositor_close(row) : cell == 1 ? compositor_minimize_row(row)
                                        : compositor_filling(row) ? compositor_float(row) : compositor_arrange(row, COMPOSITOR_MAXIMIZED);
                        }
                        else
                                compositor_swipe_hand(at, now, frame);
                        return 1;
                }
                if (count >= 2 || frame->id[swipe->slot] < 0 || frame->id[swipe->slot] != swipe->landing.id[swipe->slot])
                        return compositor_swipe_hand(at, now, frame), 1;
                // Mobile mode's bottom edge follows the finger: it is decided at twice the slop, so the app moves with it from the start.
                reach = swipe->side == UI_EDGE_BOTTOM && compositor.mobile ? 2 * ui_touch_slop(compositor.scale) : UI_EDGE_SWIPE * compositor.scale / 100;
                verdict = ui_edge_judge(swipe->side, swipe->x0, swipe->y0, frame->x[swipe->slot], frame->y[swipe->slot],
                                        ui_touch_slop(compositor.scale), reach);
                if (verdict == UI_EDGE_UNDECIDED && now >= swipe->deadline)
                        verdict = UI_EDGE_FAILED;
                if (verdict == UI_EDGE_FAILED)
                        compositor_swipe_hand(at, now, frame);
                else if (verdict == UI_EDGE_SWIPED)
                        compositor_swipe_act(at, now, frame);
                return 1;
        }
        if (count != 1 || compositor.touch.gesture.mode != UI_TOUCH_NONE)
                return 0;
        // A finger new on the open switcher is its (a card, or the ground between them), but at the bottom edge.
        if (other >= 0 && frame->id[other] != frame->was[other] && compositor_mobile_card_press(frame->x[other], frame->y[other], now, 0))
        {
                swipe->state = COMPOSITOR_SWIPE_CARD, swipe->device = (int)at, swipe->slot = other;
                swipe->x0 = frame->x[other], swipe->y0 = frame->y[other];
                memory_copy(&swipe->landing, frame, sizeof(*frame));
                return 1;
        }
        return compositor_swipe_landing(at, now, frame, other);
}

static void compositor_touch_plain_resync(unsigned int at, struct compositor_touch_screen *screen);

static void compositor_touch_report(unsigned int at, positive now)
{
        struct compositor_touch_screen *screen = &compositor.screen_touch[at];
        struct compositor_touch *touch = &compositor.touch;
        struct ui_touch_frame frame;
        struct ui_touch_out out;
        int live[UI_TOUCH_SLOTS];

        WINDOW_TRACE("compositor report: device %b, gesture mode %b, dropped %b\n", (bipolar)at, (bipolar)touch->gesture.mode, (bipolar)screen->dropped);
        for (int slot = 0; slot < UI_TOUCH_SLOTS; slot++)
                if (screen->id[slot] >= 0)
                {
                        int x, y;
                        compositor_touch_point(at, slot, &x, &y);
                        WINDOW_TRACE("compositor finger: slot %b tracking id %b px %b,%b\n", (bipolar)slot, (bipolar)screen->id[slot], (bipolar)x, (bipolar)y);
                }
        if (screen->dropped)
        {
#ifdef CONFIG_MOONWATER_WAYLAND
                compositor_wl_touch_report(at, 1);
#endif
                screen->dropped = 0;
                screen->packets = screen->pending = screen->reports = 0;
                if (compositor.swipe.state != COMPOSITOR_SWIPE_NONE && compositor.swipe.device == (int)at)
                {
                        if (compositor.swipe.state == COMPOSITOR_SWIPE_TRACK || compositor.swipe.state == COMPOSITOR_SWIPE_CARD)
                                compositor_mobile_touch_lost(now);
                        compositor.swipe.state = COMPOSITOR_SWIPE_NONE;
                }
                for (int slot = 0; slot < UI_TOUCH_SLOTS; slot++)
                {
                        if (screen->id[slot] >= 0)
                                compositor_spot_lift(slot, now);
                        screen->id[slot] = screen->was[slot] = -1;
                }
                if (touch->gesture.mode != UI_TOUCH_NONE && touch->device == (int)at)
                        ui_touch_drop(&touch->gesture, &out), compositor_touch_apply(at, &out, now);
                if (screen->slots)
                {
                        int ids[UI_TOUCH_SLOTS], xs[UI_TOUCH_SLOTS], ys[UI_TOUCH_SLOTS];
                        if (compositor_mt_slots(at, ids, xs, ys, &screen->slot))
                                for (int slot = 0; slot < UI_TOUCH_SLOTS; slot++)
                                        screen->id[slot] = ids[slot], screen->x[slot] = xs[slot], screen->y[slot] = ys[slot];
                }
                else
                        compositor_touch_plain_resync(at, screen);
                return;
        }
        compositor_touch_packets(screen);
        /*
                The contacts this report has: the kernel's, less the ones lifted for it. A palm is no finger (a contact the kernel
                calls a palm, or one as large as a palm), and a dark phone's screen takes none: each is lifted for this report only,
                so it moves nothing and starts nothing, and a contact the kernel still holds is back at the next report it is a
                finger in. A dark phone's contact that was down lets go as a cancel (compositor_touch_apply).
        */
        for (int slot = 0; slot < UI_TOUCH_SLOTS; slot++)
                live[slot] = screen->id[slot];
        for (int slot = 0; slot < UI_TOUCH_SLOTS; slot++)
                if (screen->palm[slot] || compositor_touch_large(screen, slot) || (compositor.dark && compositor_mobile_handset()))
                        live[slot] = -1;
        if ((touch->gesture.mode != UI_TOUCH_NONE && touch->device != (int)at) ||
            (compositor.swipe.state != COMPOSITOR_SWIPE_NONE && compositor.swipe.device != (int)at))
                { memory_copy(screen->was, live, sizeof(screen->was)); return; }
        memory_zero(&frame, sizeof(frame));
        memory_copy(frame.id, live, sizeof(frame.id)), memory_copy(frame.was, screen->was, sizeof(frame.was));
        for (int slot = 0; slot < UI_TOUCH_SLOTS; slot++)
                if (live[slot] >= 0)
                        compositor_touch_point(at, slot, &frame.x[slot], &frame.y[slot]), compositor_spot_set(slot, frame.x[slot], frame.y[slot]);
                else if (screen->was[slot] >= 0)
                        compositor_spot_lift(slot, now);
        frame.scale = compositor.scale, frame.now = now, frame.pointer_x = compositor.pointer_x, frame.pointer_y = compositor.pointer_y;
        frame.busy = compositor.drag >= 0 || compositor.resize >= 0;
        if (!compositor_swipe_report(at, now, &frame))
                compositor_touch_feed(at, now, &frame, &frame);
        memory_copy(screen->was, live, sizeof(screen->was));
}

static positive compositor_touch_due(void)
{
        positive due = ui_touch_due(&compositor.touch.gesture, compositor.button_down & 1);

        if (compositor.swipe.state == COMPOSITOR_SWIPE_UNDECIDED && (!due || compositor.swipe.deadline < due))
                due = compositor.swipe.deadline;
        return due;
}

static void compositor_touch_tick(positive now)
{
        struct ui_touch_out out;
        int was;

        if (compositor.swipe.state == COMPOSITOR_SWIPE_UNDECIDED && now >= compositor.swipe.deadline)
                { compositor_swipe_hand((unsigned int)compositor.swipe.device, now, &compositor.swipe.landing); return; }
        was = compositor_post_physical;
        ui_touch_tick(&compositor.touch.gesture, now, compositor.button_down & 1, &out);
        compositor_post_physical = was || compositor.touch.physical;
        compositor_touch_apply((unsigned int)compositor.touch.device, &out, now);
        compositor_post_physical = was;
}

/* ---- SYN_DROPPED recovery, real-time reader thread, and evdev dispatch ---- */

// access.c: a controller's slot, its read, and its going
struct compositor_access_pad;
static struct compositor_access_pad *compositor_access_pad_of(unsigned int at);
static void compositor_access_take(unsigned int at, const struct compositor_input_event *raw, bipolar got);
static void compositor_access_close(unsigned int at);
static void compositor_access_aid_gone(unsigned int at);

#define COMPOSITOR_INPUT_READS 16
#define COMPOSITOR_EVIOCGKEY(bytes) (0x80000000u | (bytes) << 16 | 0x4518u)
#define COMPOSITOR_KEY_BYTES 96
static void compositor_input_read_device(unsigned int at);

static b32 compositor_input_down(const unsigned char *bits, unsigned int code)
{
        return code < COMPOSITOR_KEY_BYTES * 8 && (bits[code >> 3] >> (code & 7) & 1);
}

static void compositor_input_state(unsigned int at, unsigned char *bits)
{
        memory_zero(bits, COMPOSITOR_KEY_BYTES);
        if (at >= COMPOSITOR_INPUTS || compositor.inputs[at] < 0 || compositor.devices[at].wakeonly ||
            system_control(compositor.inputs[at], COMPOSITOR_EVIOCGKEY(COMPOSITOR_KEY_BYTES), bits) != 0)
                { memory_zero(bits, COMPOSITOR_KEY_BYTES); return; }
        if (compositor.touchpad[at] && compositor_input_down(bits, COMPOSITOR_BTN_LEFT) && compositor_pad_of(at)->clicked)
        {
                unsigned int clicked = compositor_pad_of(at)->clicked;
                bits[COMPOSITOR_BTN_LEFT >> 3] &= (unsigned char)~(1u << (COMPOSITOR_BTN_LEFT & 7));
                bits[clicked >> 3] |= (unsigned char)(1u << (clicked & 7));
        }
        if (!compositor.touchpad[at] && compositor_input_down(bits, COMPOSITOR_BTN_TOUCH))
                bits[COMPOSITOR_BTN_LEFT >> 3] |= (unsigned char)(1u << (COMPOSITOR_BTN_LEFT & 7));
}

// A protocol A screen after SYN_DROPPED: its one contact is down when BTN_TOUCH is, at the place the kernel reports for it now, and the
// frame's packets are none (compositor_touch_packets). A device that cannot be read has no contact.
static void compositor_touch_plain_resync(unsigned int at, struct compositor_touch_screen *screen)
{
        unsigned char bits[COMPOSITOR_KEY_BYTES];
        struct compositor_absinfo x = {0}, y = {0};
        int touching = 0;

        screen->packets = screen->pending = screen->reports = 0;
        if (at < COMPOSITOR_INPUTS && compositor.inputs[at] >= 0)
        {
                if (system_control(compositor.inputs[at], COMPOSITOR_EVIOCGKEY(COMPOSITOR_KEY_BYTES), bits) == 0)
                        touching = compositor_input_down(bits, COMPOSITOR_BTN_TOUCH);
                if (system_control(compositor.inputs[at], COMPOSITOR_EVIOCGABS(0), address_of x) == 0)
                        screen->x[0] = x.value;
                if (system_control(compositor.inputs[at], COMPOSITOR_EVIOCGABS(1), address_of y) == 0)
                        screen->y[0] = y.value;
        }
        screen->id[0] = touching ? 0 : -1;
}

static void compositor_input_dropped(unsigned int at, positive now)
{
        unsigned char any[COMPOSITOR_KEY_BYTES], one[COMPOSITOR_KEY_BYTES];

        memory_zero(any, sizeof any);
        for (unsigned int device = 0; device < compositor.input_count && device < COMPOSITOR_INPUTS; device++)
        {
                compositor_input_state(device, one);
                for (unsigned int k = 0; k < COMPOSITOR_KEY_BYTES; k++)
                        any[k] |= one[k];
                for (unsigned int code = 0; code < 256 && compositor.held[device]; code++)
                {
                        unsigned int bit = km_held_bit(code);
                        if (bit && (compositor.held[device] & bit) && !compositor_input_down(one, code))
                                compositor_key(device, code, 0, now);
                }
                for (unsigned int code = 0; code < 256; code++)
                        if (km_held_bit(code) && compositor_input_down(one, code))
                                compositor.held[device] |= (unsigned char)km_held_bit(code);
        }
        for (unsigned int code = 0; code < 256; code++)
                if ((compositor.keys_down[code >> 3] >> (code & 7) & 1) && !compositor_input_down(any, code))
                        compositor_key(at, code, 0, now);
        for (unsigned int index = 0; index < 8; index++)
                if ((compositor.button_down >> index & 1) && !compositor_input_down(any, COMPOSITOR_BTN_LEFT + index))
                        compositor_release(COMPOSITOR_BTN_LEFT + index, 0);
        if ((compositor.drag >= 0 || compositor.resize >= 0) && !compositor_input_down(any, COMPOSITOR_BTN_LEFT) &&
            !compositor_input_down(any, COMPOSITOR_BTN_RIGHT))
                compositor_release(COMPOSITOR_BTN_LEFT, 0);
        if (taskbar_globe_held() && !compositor_input_down(any, COMPOSITOR_BTN_LEFT))
                compositor_globe_cancel();
}

#define COMPOSITOR_READER_RING 8192
#define COMPOSITOR_READER_PRIORITY 50
#define COMPOSITOR_READER_NOTE_NS 50000000ull
#define COMPOSITOR_READER_NOTE_DELAY_NS 16000000ull
#define COMPOSITOR_READER_GONE 0xffffu
#define COMPOSITOR_READER_NOTE 0xfffeu
#define COMPOSITOR_READER_BTN_NOTE 0xfffdu
#define COMPOSITOR_READER_PAD_NOTE 0xfffcu // a stick's move on the reader's thread (access.c's lanes): seconds the pixels across, microseconds down
#define COMPOSITOR_READER_UNWATCH -1

struct compositor_reader_record
{
        struct compositor_input_event raw;
        unsigned int at, generation;
        unsigned long long read, sent;
};

static int compositor_input_take(unsigned int at, const struct compositor_input_event *raw, bipolar got, int moved);
static void compositor_input_gone(unsigned int at);
HOT static void compositor_access_reader_report(unsigned int at, unsigned int generation, const struct compositor_input_event *raw, unsigned int count); // access.c
HOT static positive compositor_access_reader_turn(const unsigned int *generations); // access.c
static void compositor_access_lane_noted(int dx, int dy); // access.c
static void compositor_access_reader_gone(unsigned int at); // access.c
static void compositor_input_end(unsigned int at, int moved);

static struct
{
        int on, knock, wake, set;
        unsigned int changes, gone_owing;
        __attribute__((aligned(64))) unsigned int knocked, dropped;
        unsigned long long handed, handed_out, direct, note_read, note_sent;
        __attribute__((aligned(64))) unsigned long long reading, reading_out, taken, noted, note_at, late, late_most, keys, note_due;
        int down[256], own[COMPOSITOR_INPUTS];
        unsigned int generation[COMPOSITOR_INPUTS], gone_owed[COMPOSITOR_INPUTS];
        unsigned int drop_owed[COMPOSITOR_INPUTS], drop_owing; // a device whose reports were lost to a full ring: its SYN_DROPPED is owed
        unsigned int shape[COMPOSITOR_INPUTS]; // the device's kind as the loop left it (compositor_shape_of), published with its generation
        struct compositor_reader_record ring[COMPOSITOR_READER_RING];
} compositor_reader = {0, -1, -1, -1};

static int compositor_reader_dup(unsigned int at)
{
        int fd = at < compositor.input_count ? compositor.inputs[at] : -1;
        return fd >= 0 ? (int)compositor_call(syscall(fcntl), (positive)fd, 1030, 0, 0, 0, 0) : -1;
}

// A device's kind as the loop has it: bit 0 a touchpad, 1 a touchscreen, 2 a device the wake only reads, 3 and 4 its hires wheels.
#define COMPOSITOR_SHAPE_PAD (1u << 5) // a pad with a left stick: the reader moves the pointer by it (access.c's lanes)
static unsigned int compositor_access_stick_of(unsigned int at); // access.c
static unsigned int compositor_shape_of(unsigned int at)
{
        return (unsigned int)compositor.touchpad[at] | (unsigned int)compositor.touchscreen[at] << 1 |
               (unsigned int)(compositor.devices[at].wakeonly != 0) << 2 | (unsigned int)(compositor.hires[at] & 3) << 3 |
               (compositor_access_stick_of(at) ? COMPOSITOR_SHAPE_PAD : 0u);
}

static void compositor_reader_changed(unsigned int at)
{
        unsigned long long one = 1;

        if (at < COMPOSITOR_INPUTS && compositor_reader.on)
        {
                int own = compositor_reader_dup(at);
                int old = __atomic_exchange_n(&compositor_reader.own[at], own >= 0 ? own + 1 : COMPOSITOR_READER_UNWATCH, __ATOMIC_ACQ_REL);
                if (old > 0)
                        system_close(old - 1);
        }
        // The kind is published before the generation and the change count say so: the reader reads the loop's flags only as this copy
        if (at < COMPOSITOR_INPUTS)
                __atomic_store_n(&compositor_reader.shape[at], compositor_shape_of(at), __ATOMIC_RELEASE),
                __atomic_add_fetch(&compositor_reader.generation[at], 1, __ATOMIC_RELEASE);
        __atomic_add_fetch(&compositor_reader.changes, 1, __ATOMIC_RELEASE);
        if (compositor_reader.on)
                system_write_once(compositor_reader.wake, &one, sizeof one);
}

static int compositor_reader_running(void) { return compositor_reader.on; }

#ifdef CONFIG_MOONWATER_WAYLAND
static int compositor_wl_direct_send(long dx, long dy, positive micro);
static int compositor_wl_direct_send_packet(long dx, long dy, unsigned int btn, int btn_val, int wheel_v120, int wheel_horiz,
                                            positive micro, unsigned long *btn_serial, int *btn_row);
static int compositor_wl_direct_clean(void);
static int compositor_wl_direct_key(unsigned int code, int pressed, unsigned long *serial, int *row, int to, positive micro);
static void compositor_wl_key_noted(unsigned int at, unsigned int code, int value, unsigned long serial, int row, positive stamp, positive read, positive sent);
static void compositor_wl_button_noted(unsigned int code, int pressed, unsigned long serial, int row);
static void compositor_wl_direct_publish(void);
#endif

static void compositor_reader_knock(void)
{
        unsigned long long one = 1;

        if (!__atomic_exchange_n(&compositor_reader.knocked, 1u, __ATOMIC_SEQ_CST))
                system_write_once(compositor_reader.knock, &one, sizeof one);
}

/*
        The reader's ring was full and a device's reports were lost: its SYN_DROPPED is written at the next record. Several devices can
        lose reports in one burst, each owed its own SYN_DROPPED, so the one written is cleared and the next owed one is marked.
*/
static void compositor_reader_drop_next(unsigned int done)
{
        if (done < COMPOSITOR_INPUTS && compositor_reader.drop_owed[done])
                compositor_reader.drop_owed[done] = 0, compositor_reader.drop_owing--;
        compositor_reader.dropped = 0;
        for (unsigned int at = 0; compositor_reader.drop_owing && at < COMPOSITOR_INPUTS; at++)
                if (compositor_reader.drop_owed[at])
                {
                        compositor_reader.dropped = at + 1;
                        break;
                }
}

static int compositor_reader_full(void)
{
        return compositor_reader.handed - __atomic_load_n(&compositor_reader.reading, __ATOMIC_ACQUIRE) +
               (compositor_reader.dropped ? 2 : 1) > COMPOSITOR_READER_RING;
}

HOT static void compositor_reader_put(unsigned int at, unsigned int generation, const struct compositor_input_event *restrict raw)
{
        unsigned long long handed = compositor_reader.handed;
        struct compositor_reader_record *record;

        if (unlikely(compositor_reader_full()))
        {
                if (raw->type == COMPOSITOR_READER_GONE && at < COMPOSITOR_INPUTS)
                        compositor_reader.gone_owing += !compositor_reader.gone_owed[at], compositor_reader.gone_owed[at] = generation + 1;
                else if (at < COMPOSITOR_INPUTS)
                        compositor_reader.drop_owing += !compositor_reader.drop_owed[at], compositor_reader.drop_owed[at] = 1,
                        compositor_reader.dropped = at + 1;
                else
                        compositor_reader.dropped = at + 1;
                return;
        }
        if (unlikely(compositor_reader.dropped))
        {
                record = &compositor_reader.ring[handed++ % COMPOSITOR_READER_RING];
                memory_zero(record, sizeof *record);
                record->raw.type = COMPOSITOR_EV_SYN, record->raw.code = COMPOSITOR_SYN_DROPPED;
                record->at = compositor_reader.dropped - 1;
                record->generation = record->at < COMPOSITOR_INPUTS ? __atomic_load_n(&compositor_reader.generation[record->at], __ATOMIC_ACQUIRE) : 0;
                compositor_reader_drop_next(record->at);
                compositor_reader.handed_out++;
        }
        record = &compositor_reader.ring[handed++ % COMPOSITOR_READER_RING];
        record->raw = *raw, record->at = at, record->generation = generation;
        record->read = raw->type == COMPOSITOR_READER_NOTE ? compositor_reader.note_read : 0;
        record->sent = raw->type == COMPOSITOR_READER_NOTE ? compositor_reader.note_sent : 0;
        compositor_reader.handed_out += (raw->type != COMPOSITOR_READER_NOTE && raw->type != COMPOSITOR_READER_BTN_NOTE &&
                                         raw->type != COMPOSITOR_READER_PAD_NOTE);
        __atomic_store_n(&compositor_reader.handed, handed, __ATOMIC_RELEASE);
}

#ifdef CONFIG_MOONWATER_WAYLAND
HOT static int compositor_reader_key(unsigned int at, unsigned int code, int value, positive micro)
{
        struct compositor_input_event note = {0, 0, COMPOSITOR_READER_NOTE, 0, 0};
        unsigned long serial = 0;
        int row = -1;

        if (code >= 256 || (!value && !compositor_reader.down[code]))
                return 0;
        if (value == 2)
                return compositor_reader.down[code] != 0;
        compositor_reader.note_read = clock_monotonic_nanoseconds();
        if (!compositor_wl_direct_key(code, value, &serial, &row, value ? -1 : compositor_reader.down[code] - 1, micro))
                return compositor_reader.down[code] = 0, 0;
        compositor_reader.note_sent = clock_monotonic_nanoseconds();
        compositor_reader.down[code] = value ? row + 1 : 0, compositor_reader.keys++;
        note.seconds = (long)serial, note.microseconds = (long)micro, note.code = (unsigned short)code, note.value = value;
        compositor_reader_put(at, (unsigned int)row, &note);
        if (value == 1 && __atomic_load_n(&compositor_keytrace.until, __ATOMIC_RELAXED))
                return compositor_reader_knock(), 1;
        if (!compositor_reader.note_due)
                compositor_reader.note_due = compositor_reader.note_sent + COMPOSITOR_READER_NOTE_DELAY_NS;
        return 1;
}

static void compositor_reader_direct_stat(positive now_us, positive micro)
{
        positive late = now_us > micro ? now_us - micro : 0;

        __atomic_add_fetch(&compositor_reader.direct, 1, __ATOMIC_RELEASE);
        if (late > compositor_reader.late_most && late < 1000000000ull)
                compositor_reader.late_most = late;
        compositor_reader.late += late >= 100;
        // Its histogram, in the table for moonwater debug (this thread alone writes it): the scalars above are said only at the exit.
        if (compositor.table && late < 1000000000ull)
        {
                compositor.table->input_late[windows_us_bucket(late)]++;
                if (late > compositor.table->input_late_most)
                        compositor.table->input_late_most = (unsigned int)late;
        }
}
#endif

#ifdef CONFIG_MOONWATER_WAYLAND
static int compositor_reader_button(unsigned int at, long dx, long dy, unsigned int code, int value, int wheel_v120, int wheel_horiz, positive micro)
{
        struct compositor_input_event note = {0, 0, COMPOSITOR_READER_BTN_NOTE, 0, 0};
        unsigned long serial = 0;
        int row = -1;

        if (!compositor_wl_direct_send_packet(dx, dy, code, value, wheel_v120, wheel_horiz, micro, &serial, &row))
                return 0;
        positive now = clock_monotonic_nanoseconds();
        if (code)
        {
                note.seconds = (long)serial, note.microseconds = (long)micro, note.code = (unsigned short)code, note.value = value;
                compositor_reader_put(at, (unsigned int)row, &note);
                if (!compositor_reader.note_due)
                        compositor_reader.note_due = now + COMPOSITOR_READER_NOTE_DELAY_NS;
        }
        compositor_reader_direct_stat(now / 1000, micro);
        return 1;
}
#endif

HOT static int compositor_reader_direct(unsigned int at, const struct compositor_input_event *raw, unsigned int count)
{
        //      A batch with a SYN_DROPPED is never noise: evdev, its buffer full, keeps only the drop and the last report, and the
        //      reports it dropped can hold a finger's or a key's release, which only the queued drop's resync gives back.
        for (unsigned int i = 0; i < count; i++)
                if (raw[i].type == COMPOSITOR_EV_SYN && raw[i].code == COMPOSITOR_SYN_DROPPED)
                        return 0;
#ifdef CONFIG_MOONWATER_WAYLAND
        struct inscan_batch b;
        unsigned int shape = __atomic_load_n(&compositor_reader.shape[at], __ATOMIC_ACQUIRE);
        unsigned int no_direct = (shape & 7u) || __atomic_load_n(&compositor.dark, __ATOMIC_RELAXED) ||
                                 __atomic_load_n(&compositor_reader.taken, __ATOMIC_ACQUIRE) != compositor_reader.handed_out ||
                                 compositor_reader.dropped;
        unsigned int flags = (shape & (INSCAN_F_HIRES_V | INSCAN_F_HIRES_H)) |
                             (compositor.table && (compositor.table->scroll_off & WINDOW_SCROLL_FLIP) ? INSCAN_F_FLIP : 0u) |
                             (no_direct ? INSCAN_F_NO_DIRECT : 0u);
        int kind = inscan_evdev_batch((const struct inscan_event *)(const void *)raw, (inscan_u32)count, (inscan_u32)flags, &b);

        if (kind == INSCAN_BATCH_NOISE)
                return 1;
        if (kind == INSCAN_BATCH_KEY)
                return !__atomic_load_n(&compositor_access_gate, __ATOMIC_RELAXED) &&
                       compositor_reader_key(at, (unsigned int)b.key, b.key_val, (positive)b.micro);
        if (kind == INSCAN_BATCH_POINTER)
                return compositor_reader_button(at, (long)b.dx, (long)b.dy, (unsigned int)b.btn, b.btn_val,
                                                b.wheel_v120, b.wheel_horiz, (positive)b.micro);
        return 0;
#else
        (void)at;
        return inscan_evdev_batch((const struct inscan_event *)(const void *)raw, (inscan_u32)count, INSCAN_F_NO_DIRECT, 0) == INSCAN_BATCH_NOISE;
#endif
}

static void compositor_reader_sync(int *watched, unsigned int *generations, unsigned int *count)
{
        unsigned int devices = __atomic_load_n(&compositor.input_count, __ATOMIC_ACQUIRE);

        for (unsigned int at = 0; at < COMPOSITOR_INPUTS && (at < devices || at < *count); at++)
        {
                int fd = __atomic_exchange_n(&compositor_reader.own[at], 0, __ATOMIC_ACQ_REL) - 1;

                if (fd == -1)
                        continue;
                if (watched[at] >= 0)
                        system_call_4(syscall(epoll_ctl), (positive)compositor_reader.set, 2, (positive)watched[at], 0), system_close(watched[at]);
                watched[at] = -1, generations[at] = __atomic_load_n(&compositor_reader.generation[at], __ATOMIC_ACQUIRE);
                if (fd >= 0)
                {
                        struct compositor_epoll_event in = {COMPOSITOR_POLLIN, at};
                        if (system_call_4(syscall(epoll_ctl), (positive)compositor_reader.set, 1, (positive)fd, (positive)&in) == 0)
                                watched[at] = fd;
                        else
                                system_close(fd);
                }
        }
        *count = devices > *count ? devices : *count;
}

static b32 compositor_reader_owed(void)
{
        for (unsigned int at = 0; compositor_reader.gone_owing && at < COMPOSITOR_INPUTS; at++)
                if (compositor_reader.gone_owed[at])
                {
                        struct compositor_input_event gone = {0, 0, COMPOSITOR_READER_GONE, 0, 0};

                        if (compositor_reader_full())
                                break;
                        compositor_reader_put(at, compositor_reader.gone_owed[at] - 1, &gone);
                        compositor_reader.gone_owed[at] = 0, compositor_reader.gone_owing--;
                        compositor_reader_knock();
                }
        return compositor_reader.gone_owing != 0;
}

// The reader's /dev/spark, the direct ring's owner, and that ring: the loop names the focused page's thread group on it
// (compositor_wl_focus_name) and reads the reports the page took (focus_seen) as input seen.
static int compositor_spark_fd = -1;
static struct spark_input_ring *compositor_spark_ring;

HOT static unsigned int compositor_reader_spark_drain(struct spark_input_ring *ring, positive *last_ns)
{
        unsigned long long tail, head;
        unsigned int count = 0, forwarded = 0;
        long async_dx = 0, async_dy = 0;

        if (!ring)
                return 0;
        tail = ring->tail, head = __atomic_load_n(&ring->head, __ATOMIC_ACQUIRE);
        if (tail != head)
        {
                positive now = clock_monotonic_nanoseconds();
                *last_ns = now;
                while (tail != head)
                {
                        const struct spark_input_slot *s = &ring->slots[tail & ring->mask];
                        int dx = s->dx, dy = s->dy;
                        unsigned short kind = s->kind, code = s->code;
                        positive micro = s->time_us;

                        __atomic_store_n(&ring->tail, ++tail, __ATOMIC_RELEASE);
                        if (kind == SPARK_INPUT_KIND_REL)
                        {
                                if (dx || dy)
                                {
#ifdef CONFIG_MOONWATER_WAYLAND
                                        if (!__atomic_load_n(&compositor.dark, __ATOMIC_RELAXED) &&
                                            __atomic_load_n(&compositor_reader.taken, __ATOMIC_ACQUIRE) == compositor_reader.handed_out &&
                                            !compositor_reader.dropped && compositor_wl_direct_send(dx, dy, micro))
                                                { compositor_reader_direct_stat(now / 1000, micro), count++; continue; }
#endif
                                        struct compositor_input_event ev = {(long)(micro / 1000000ull), (long)(micro % 1000000ull), COMPOSITOR_EV_REL, 0, 0};
                                        if (dx)
                                                ev.code = COMPOSITOR_REL_X, ev.value = dx, compositor_reader_put(COMPOSITOR_INPUTS, 0, &ev);
                                        if (dy)
                                                ev.code = COMPOSITOR_REL_Y, ev.value = dy, compositor_reader_put(COMPOSITOR_INPUTS, 0, &ev);
                                        ev.type = COMPOSITOR_EV_SYN, ev.code = 0, ev.value = 0;
                                        compositor_reader_put(COMPOSITOR_INPUTS, 0, &ev);
                                        async_dx += dx, async_dy += dy, forwarded = 1;
                                }
                        }
                        else if (kind == SPARK_INPUT_KIND_KEY)
                        {
#ifdef CONFIG_MOONWATER_WAYLAND
                                if (!__atomic_load_n(&compositor.dark, __ATOMIC_RELAXED) &&
                                    __atomic_load_n(&compositor_reader.taken, __ATOMIC_ACQUIRE) == compositor_reader.handed_out && !compositor_reader.dropped)
                                {
                                        if (code < 256 && !__atomic_load_n(&compositor_access_gate, __ATOMIC_RELAXED) &&
                                            compositor_reader_key(COMPOSITOR_INPUTS, code, dx, micro))
                                                { count++; continue; }
                                        if (code >= COMPOSITOR_BTN_LEFT && code <= COMPOSITOR_BTN_TASK &&
                                            compositor_reader_button(COMPOSITOR_INPUTS, 0, 0, code, dx, 0, 0, micro))
                                                { count++; continue; }
                                }
#endif
                                struct compositor_input_event ev = {(long)(micro / 1000000ull), (long)(micro % 1000000ull), COMPOSITOR_EV_KEY, code, dx};
                                compositor_reader_put(COMPOSITOR_INPUTS, 0, &ev);
                                ev.type = COMPOSITOR_EV_SYN, ev.code = 0, ev.value = 0;
                                compositor_reader_put(COMPOSITOR_INPUTS, 0, &ev);
                                forwarded = 1;
                        }
                        else if (kind == SPARK_INPUT_KIND_WHEEL)
                        {
                                int fine = code == COMPOSITOR_REL_WHEEL_HI || code == COMPOSITOR_REL_HWHEEL_HI;
                                int sideways = code == COMPOSITOR_REL_HWHEEL || code == COMPOSITOR_REL_HWHEEL_HI;
                                int v120 = compositor_wheel_turn(fine ? dx : dx * 120);
#ifdef CONFIG_MOONWATER_WAYLAND
                                if (v120 && !__atomic_load_n(&compositor.dark, __ATOMIC_RELAXED) &&
                                    __atomic_load_n(&compositor_reader.taken, __ATOMIC_ACQUIRE) == compositor_reader.handed_out && !compositor_reader.dropped &&
                                    compositor_reader_button(COMPOSITOR_INPUTS, 0, 0, 0, 0, v120, sideways, micro))
                                        { count++; continue; }
#endif
                                struct compositor_input_event ev = {(long)(micro / 1000000ull), (long)(micro % 1000000ull), COMPOSITOR_EV_REL, code, dx};
                                compositor_reader_put(COMPOSITOR_INPUTS, 0, &ev);
                                ev.type = COMPOSITOR_EV_SYN, ev.code = 0, ev.value = 0;
                                compositor_reader_put(COMPOSITOR_INPUTS, 0, &ev);
                                forwarded = 1;
                        }
                        count++;
                }
        }
        if (async_dx || async_dy)
                compositor_cursor_async_step(async_dx, async_dy, *last_ns);
        if (forwarded)
                compositor_reader_knock();
        return count;
}

static struct spark_input_ring *compositor_reader_spark_open(void)
{
        int fd = (int)system_open_at(AT_FDCWD, (string_address)SPARK_DEVICE, FILE_READ_WRITE | O_CLOEXEC);
        struct compositor_epoll_event ev = {COMPOSITOR_POLLIN, COMPOSITOR_INPUTS + 1};
        long mapped;

        if (fd < 0)
                return 0;
        mapped = (long)system_call_6(syscall(mmap), 0, SPARK_INPUT_PAGE_BYTES, 3, 1, (positive)fd, SPARK_INPUT_MMAP_PGOFF * SPARK_INPUT_PAGE_BYTES);
        if (!(mapped < 0 && mapped > -4096) &&
            ((struct spark_input_ring *)mapped)->magic == SPARK_INPUT_MAGIC &&
            ((struct spark_input_ring *)mapped)->version == SPARK_INPUT_VERSION &&
            ((struct spark_input_ring *)mapped)->mask == SPARK_INPUT_SLOTS - 1u &&
            system_call_4(syscall(epoll_ctl), (positive)compositor_reader.set, 1, (positive)fd, (positive)&ev) == 0)
        {
                __atomic_store_n(&((struct spark_input_ring *)mapped)->active, 1u, __ATOMIC_RELEASE);
                __atomic_store_n(&compositor_spark_ring, (struct spark_input_ring *)mapped, __ATOMIC_RELEASE);
                __atomic_store_n(&compositor_spark_fd, fd, __ATOMIC_RELEASE);
                return (struct spark_input_ring *)mapped;
        }
        if (!(mapped < 0 && mapped > -4096))
                system_call_2(syscall(munmap), (positive)mapped, SPARK_INPUT_PAGE_BYTES);
        return system_close(fd), (struct spark_input_ring *)0;
}

HOT static fn compositor_reader_run(address_any context)
{
        static int watched[COMPOSITOR_INPUTS];
        static unsigned int generations[COMPOSITOR_INPUTS];
        unsigned int count = 0, changes = ~0u;
        int priority = COMPOSITOR_READER_PRIORITY;
        struct spark_input_ring *spark_ring;
        positive spark_last = 0;

        (void)context;
        compositor_call(syscall(sched_setscheduler), 0, 1, (positive)&priority, 0, 0, 0);
        compositor_pin_input_core();
        for (unsigned int at = 0; at < COMPOSITOR_INPUTS; at++)
                watched[at] = -1;
        spark_ring = compositor_reader_spark_open();
        for (;;)
        {
                struct compositor_epoll_event ready[16];
                long got, wait[2] = {0, 0};
                positive now;
                b32 owed;

                if (spark_ring)
                {
                        if (!__atomic_load_n(&spark_ring->active, __ATOMIC_RELAXED))
                                __atomic_store_n(&spark_ring->active, 1u, __ATOMIC_RELEASE);
                        compositor_reader_spark_drain(spark_ring, &spark_last);
                }
                if (__atomic_load_n(&compositor_reader.changes, __ATOMIC_ACQUIRE) != changes)
                        changes = __atomic_load_n(&compositor_reader.changes, __ATOMIC_ACQUIRE), compositor_reader_sync(watched, generations, &count);
                now = compositor_reader.note_due ? clock_monotonic_nanoseconds() : 0, owed = compositor_reader_owed();
                if (compositor_reader.note_due && now >= compositor_reader.note_due)
                        compositor_reader.note_due = 0, compositor_reader_knock();
                if (compositor_reader.note_due)
                        wait[1] = (long)(compositor_reader.note_due - now);
                if (owed && (!compositor_reader.note_due || wait[1] > 1000000))
                        wait[1] = 1000000;
                // A stick held away from its middle owes the pointer a move each millisecond (access.c's lanes).
                {
                        positive held = compositor_access_reader_turn(generations);
                        if (held && (!(compositor_reader.note_due || owed) || (positive)wait[1] > held))
                                wait[0] = 0, wait[1] = (long)held, owed = 1;
                }
                got = (long)system_call_6(syscall(epoll_pwait2), (positive)compositor_reader.set, (positive)ready, 16,
                                          compositor_reader.note_due || owed ? (positive)wait : 0, 0, 0);
                // The ring first, before the evdev fds that woke with it: its reports are the newest input, and theirs go to the client only
                // while nothing is owed to the loop (compositor_reader_direct's gate).
                if (got > 0 && spark_ring)
                        compositor_reader_spark_drain(spark_ring, &spark_last);
                for (long k = 0; k < got; k++)
                {
                        unsigned int at = (unsigned int)ready[k].data, put = 0;
                        struct compositor_input_event raw[64];

                        if (at == COMPOSITOR_INPUTS + 1)
                                continue;
                        if (at >= COMPOSITOR_INPUTS) { unsigned long long word; system_read_once(compositor_reader.wake, &word, sizeof word); continue; }
                        for (unsigned int reads = 0; watched[at] >= 0 && reads < COMPOSITOR_INPUT_READS; reads++)
                        {
                                bipolar bytes = system_read_once(watched[at], raw, sizeof raw);
                                unsigned int records = bytes > 0 ? (unsigned int)(bytes / (bipolar)sizeof raw[0]) : 0, from = 0;
                                long async_dx = 0, async_dy = 0;
                                int is_mouse = !(__atomic_load_n(&compositor_reader.shape[at], __ATOMIC_ACQUIRE) & 7u);

                                if (bytes < 0 && bytes != -COMPOSITOR_EAGAIN && bytes != -4)
                                {
                                        struct compositor_input_event gone = {0, 0, COMPOSITOR_READER_GONE, 0, 0};
                                        compositor_access_reader_gone(at);
                                        system_call_4(syscall(epoll_ctl), (positive)compositor_reader.set, 2, (positive)watched[at], 0);
                                        system_close(watched[at]), watched[at] = -1;
                                        compositor_reader_put(at, generations[at], &gone), put++;
                                        break;
                                }
                                unsigned int pad = __atomic_load_n(&compositor_reader.shape[at], __ATOMIC_ACQUIRE) & COMPOSITOR_SHAPE_PAD;
                                for (unsigned int k2 = 0; k2 < records; k2++)
                                        if (raw[k2].type == COMPOSITOR_EV_SYN && raw[k2].code == 0)
                                        {
                                                // A pad's left stick moves the pointer here, at its report; the report goes on to the loop for the rest.
                                                if (pad)
                                                        compositor_access_reader_report(at, generations[at], raw + from, k2 + 1 - from);
                                                if (!compositor_reader_direct(at, raw + from, k2 + 1 - from))
                                                        for (unsigned int r = from; r <= k2; r++)
                                                        {
                                                                if (is_mouse && raw[r].type == COMPOSITOR_EV_REL)
                                                                        async_dx += raw[r].code == COMPOSITOR_REL_X ? raw[r].value : 0,
                                                                        async_dy += raw[r].code == COMPOSITOR_REL_Y ? raw[r].value : 0;
                                                                compositor_reader_put(at, generations[at], &raw[r]), put++;
                                                        }
                                                from = k2 + 1;
                                        }
                                if (async_dx || async_dy)
                                        compositor_cursor_async_step(async_dx, async_dy, clock_monotonic_nanoseconds());
                                for (unsigned int r = from; r < records; r++)
                                        compositor_reader_put(at, generations[at], &raw[r]), put++;
                                if (bytes < (bipolar)sizeof raw)
                                        break;
                        }
                        if (put)
                                compositor_reader.note_due = 0, compositor_reader_knock();
                }
                if (__atomic_load_n(&compositor_reader.direct, __ATOMIC_ACQUIRE) != __atomic_load_n(&compositor_reader.noted, __ATOMIC_ACQUIRE) &&
                    (now = clock_monotonic_nanoseconds()) - compositor_reader.note_at >= COMPOSITOR_READER_NOTE_NS)
                        compositor_reader.note_at = now, compositor_reader_knock();
        }
}

static int compositor_reader_start(void)
{
        struct compositor_epoll_event wake = {COMPOSITOR_POLLIN, COMPOSITOR_INPUTS};

        compositor_reader.knock = (int)compositor_call(syscall(eventfd2), 0, 0x80000 | 0x800, 0, 0, 0, 0);
        compositor_reader.wake = (int)compositor_call(syscall(eventfd2), 0, 0x80000 | 0x800, 0, 0, 0, 0);
        compositor_reader.set = (int)system_call_1(syscall(epoll_create1), 0x80000);
        if (compositor_reader.knock < 0 || compositor_reader.wake < 0 || compositor_reader.set < 0 ||
            system_call_4(syscall(epoll_ctl), (positive)compositor_reader.set, 1, (positive)compositor_reader.wake, (positive)&wake) != 0)
                goto none;
        for (unsigned int at = 0; at < COMPOSITOR_INPUTS; at++)
        {
                int own = compositor_reader_dup(at);
                compositor_reader.own[at] = own >= 0 ? own + 1 : 0;
        }
        compositor_reader.on = 1;
        if (thread_start(compositor_reader_run, null))
                return 1;
        compositor_reader.on = 0;
        for (unsigned int at = 0; at < COMPOSITOR_INPUTS; at++)
                if (compositor_reader.own[at] > 0)
                        system_close(compositor_reader.own[at] - 1), compositor_reader.own[at] = 0;
none:
        if (compositor_reader.knock >= 0) system_close(compositor_reader.knock);
        if (compositor_reader.wake >= 0) system_close(compositor_reader.wake);
        if (compositor_reader.set >= 0) system_close(compositor_reader.set);
        compositor_reader.knock = compositor_reader.wake = compositor_reader.set = -1;
        return 0;
}

static void compositor_reader_take(void)
{
        unsigned long long word, at = compositor_reader.reading, handed, direct;
        struct compositor_input_event raw[64];

        if (__atomic_load_n(&compositor_reader.knocked, __ATOMIC_RELAXED))
        {
                system_read_once(compositor_reader.knock, &word, sizeof word);
                __atomic_store_n(&compositor_reader.knocked, 0u, __ATOMIC_SEQ_CST);
        }
        handed = __atomic_load_n(&compositor_reader.handed, __ATOMIC_SEQ_CST);
        while (at < handed)
        {
                const struct compositor_reader_record *first = &compositor_reader.ring[at % COMPOSITOR_READER_RING];
                unsigned int device = first->at, generation = first->generation, count = 0;
                int moved = 0, is_spark = device == COMPOSITOR_INPUTS;

                if (first->raw.type == COMPOSITOR_READER_PAD_NOTE)
                {
                        if (device < COMPOSITOR_INPUTS && generation == __atomic_load_n(&compositor_reader.generation[device], __ATOMIC_ACQUIRE))
                                compositor_post_physical = compositor_input_physical[device], compositor_access_lane_noted((int)first->raw.seconds, (int)first->raw.microseconds),
                                compositor_post_physical = 0;
                        at++;
                        continue;
                }
#ifdef CONFIG_MOONWATER_WAYLAND
                if (first->raw.type == COMPOSITOR_READER_NOTE)
                {
                        if (first->raw.value == 1)
                                compositor_access_seen(WINDOWS_MODALITY_KEYS);
                        compositor_wl_key_noted(first->at, first->raw.code, first->raw.value, (unsigned long)first->raw.seconds, (int)first->generation,
                                                (positive)first->raw.microseconds * 1000ull, first->read, first->sent);
                        at++;
                        continue;
                }
                if (first->raw.type == COMPOSITOR_READER_BTN_NOTE)
                {
                        compositor_wl_button_noted(first->raw.code, first->raw.value, (unsigned long)first->raw.seconds, (int)first->generation);
                        at++;
                        continue;
                }
#endif
                while (at < handed && count < 64)
                {
                        const struct compositor_reader_record *record = &compositor_reader.ring[at % COMPOSITOR_READER_RING];

                        if (record->at != device || record->generation != generation ||
                            record->raw.type == COMPOSITOR_READER_NOTE || record->raw.type == COMPOSITOR_READER_BTN_NOTE ||
                            record->raw.type == COMPOSITOR_READER_PAD_NOTE)
                                break;
                        raw[count++] = record->raw, at++, compositor_reader.reading_out++;
                        if (record->raw.type == COMPOSITOR_READER_GONE)
                                break;
                }
                if (!is_spark && (device >= compositor.input_count || compositor.inputs[device] < 0 ||
                                  generation != __atomic_load_n(&compositor_reader.generation[device], __ATOMIC_ACQUIRE)))
                        continue;
                compositor_post_physical = is_spark || (device < COMPOSITOR_INPUTS && compositor_input_physical[device]);
                if (!is_spark && raw[count - 1].type == COMPOSITOR_READER_GONE)
                {
                        if (count > 1)
                                moved = compositor_input_take(device, raw, (bipolar)((count - 1) * sizeof raw[0]), 0);
                        compositor_input_gone(device);
                }
                else
                        moved = compositor_input_take(device, raw, (bipolar)(count * sizeof raw[0]), 0);
                compositor_input_end(device, moved);
                compositor_post_physical = 0;
                if (!is_spark && compositor.inputs[device] < 0)
                        compositor_input_physical[device] = 0;
        }
        __atomic_store_n(&compositor_reader.reading, at, __ATOMIC_RELEASE);
        if ((direct = __atomic_load_n(&compositor_reader.direct, __ATOMIC_ACQUIRE)) != compositor_reader.noted)
        {
                __atomic_store_n(&compositor_reader.noted, direct, __ATOMIC_RELEASE);
#ifdef CONFIG_MOONWATER_WAYLAND
                compositor_wl_input();
#endif
#ifdef MOONWATER_GPU_C
                compositor_gpu_wake();
#endif
                compositor_hold_touch(clock_monotonic_nanoseconds());
        }
}

static void compositor_reader_settle(void)
{
        if (!compositor_reader.on)
                return;
#ifdef CONFIG_MOONWATER_WAYLAND
        compositor_wl_direct_publish();
        if (!compositor_wl_direct_clean())
                return;
#endif
        __atomic_store_n(&compositor_reader.taken, compositor_reader.reading_out, __ATOMIC_RELEASE);
}

static void compositor_input_read(unsigned int at)
{
        compositor_post_physical = at < COMPOSITOR_INPUTS && compositor_input_physical[at];
        compositor_input_read_device(at);
        compositor_post_physical = 0;
        if (at < COMPOSITOR_INPUTS && compositor.inputs[at] < 0)
                compositor_input_physical[at] = 0;
}

static void compositor_input_read_device(unsigned int at)
{
        struct compositor_input_event raw[64];
        int moved = 0;

        for (unsigned int reads = 0; reads < COMPOSITOR_INPUT_READS; reads++)
        {
                bipolar got = system_read_once(compositor.inputs[at], raw, sizeof(raw));

                if (got < 0 && got != -COMPOSITOR_EAGAIN && got != -4)
                        compositor_input_gone(at);
                if (got <= 0)
                        break;
                moved = compositor_input_take(at, raw, got, moved);
                if (got < (bipolar)sizeof(raw))
                        break;
        }
        compositor_input_end(at, moved);
}

static void compositor_input_gone(unsigned int at)
{
        compositor_sling_only = 0;
        compositor_access_close(at);
        system_close(compositor.inputs[at]), compositor.inputs[at] = -1, compositor.table->input_number[at] = -1;
        if ((unsigned int)compositor.devices[at].number < COMPOSITOR_DEVICES)
                compositor.device_open[compositor.devices[at].number / 64] &= ~(1ul << (compositor.devices[at].number % 64));
        compositor.held[at] = 0;
        if (compositor.input_kinds[at] & WINDOWS_INPUT_KEYBOARD)
        {
                compositor_access_aid_gone(at);
                compositor.held[COMPOSITOR_INPUTS] = 0, compositor_keys_release();
                if (compositor.cycle)
                {
                        compositor.cycle = 0;
                        if (compositor.focus >= 0)
                                compositor_reveal(compositor.focus);
                }
        }
        if (compositor.input_kinds[at] & (WINDOWS_INPUT_MOUSE | WINDOWS_INPUT_TABLET | WINDOWS_INPUT_BUTTONS |
                                          WINDOWS_INPUT_TOUCH | WINDOWS_INPUT_FINGERS | WINDOWS_INPUT_DIRECT))
        {
                compositor.cursor.held = 0, compositor_release(COMPOSITOR_BTN_LEFT, 0);
                for (unsigned int index = 1; index < 8; index++)
                        if (compositor.button_down >> index & 1)
                                compositor_release(COMPOSITOR_BTN_LEFT + index, 0);
                compositor_scenes_let_go(COMPOSITOR_NONE);
                if (taskbar_globe_held())
                        compositor_globe_cancel();
                if (compositor.edge_right)
                        compositor.edge_right = 0, compositor_lit(COMPOSITOR_NONE, 0, 0);
                if (compositor.active_grab.kind == COMPOSITOR_GRAB_EDGE_CHORD ||
                    compositor.active_grab.kind == COMPOSITOR_GRAB_MINIMIZE_BTN)
                        compositor_grab_clear();
        }
        if (compositor.swipe.state != COMPOSITOR_SWIPE_NONE && compositor.swipe.device == (int)at)
        {
                // A finger on its way up, or on the switcher, goes back as it does when the screen drops its reports (compositor_touch_report).
                if (compositor.swipe.state == COMPOSITOR_SWIPE_TRACK || compositor.swipe.state == COMPOSITOR_SWIPE_CARD)
                        compositor_mobile_touch_lost(clock_monotonic_nanoseconds());
                compositor.swipe.state = COMPOSITOR_SWIPE_NONE;
        }
        if (compositor.touchscreen[at] && compositor.touch.gesture.mode != UI_TOUCH_NONE && compositor.touch.device == (int)at)
        {
                if (compositor.touch.gesture.mode == UI_TOUCH_HELD && compositor.touch.hold_row >= 0)
                        feedback_feel(FEEDBACK_PRESS),
                        compositor_post(compositor.touch.hold_row, WINDOW_EVENT_BUTTON,
                                        WINDOW_KEY_TOUCH | WINDOW_KEY_CANCEL | WINDOW_KEY_HOLD, COMPOSITOR_BTN_LEFT, 0);
                compositor.touch.hold_row = COMPOSITOR_NONE;
                compositor_touch_grab_clear(COMPOSITOR_GRAB_TOUCH_HOLD), compositor_touch_grab_clear(COMPOSITOR_GRAB_TOUCH_CLOSE);
                ui_touch_reset(&compositor.touch.gesture);
        }
        if (compositor.touchscreen[at])
        {
#ifdef CONFIG_MOONWATER_WAYLAND
                compositor_wl_touch_report(at, 1);
#endif
                for (int slot = 0; slot < UI_TOUCH_SLOTS; slot++)
                        compositor_spot_lift(slot, clock_monotonic_nanoseconds());
        }
        if (compositor.touchpad[at])
        {
                struct compositor_pad *pad = compositor_pad_of(at);
                if (pad && pad->pinching)
                        compositor_pad_pinch_emit(UI_TOUCH_PINCH_END, pad->pinch_scale), pad->pinching = 0, pad->pinch_count = 0;
        }
        compositor_device_reset(at), compositor_reader_changed(at);
}

static void compositor_input_wheel(unsigned int at, unsigned int code, int value, positive now)
{
        int fine = code == COMPOSITOR_REL_WHEEL_HI || code == COMPOSITOR_REL_HWHEEL_HI;
        int sideways = code == COMPOSITOR_REL_HWHEEL || code == COMPOSITOR_REL_HWHEEL_HI;
        int stream = at < COMPOSITOR_INPUTS ? compositor_wheel_streams(at, now) : 0;
        long long value120 = fine ? (long long)value : (long long)value * 120;
        unsigned int flags = stream ? (WINDOW_WHEEL_PRECISE | WINDOW_WHEEL_STREAM) : 0;

        if (at < COMPOSITOR_INPUTS)
        {
                compositor.table->input_wheel_read[at]++, compositor.table->input_wheel_last[at] = now;
                if (!fine && (compositor.hires[at] >> sideways & 1))
                        return;
                if (compositor.table)
                        window_wheel_note(compositor.table, at, now, stream);
                compositor.table->input_wheel_used[at]++;
                if (stream)
                        value120 = compositor_stream_turn(at, value120, compositor_stream_gain_at(at, now), sideways);
        }
        compositor_wheel(prast_counts(0, value120), sideways, flags);
}

static void compositor_input_pad_drop(unsigned int at)
{
        struct compositor_pad *pad = compositor_pad_of(at);
        unsigned char bits[COMPOSITOR_KEY_BYTES];
        int ids[UI_TOUCH_SLOTS];

        pad->moving = 0, pad->left_x = pad->left_y = 0;
        compositor_mt_slots(at, ids, pad->mt_x, pad->mt_y, &pad->slot);
        pad->slot = (int)compositor_clamp64(pad->slot, 0, UI_TOUCH_SLOTS - 1);
        for (int slot = 0; slot < UI_TOUCH_SLOTS; slot++)
                pad->mt_down[slot] = ids[slot] >= 0;
        compositor_input_state(at, bits);
        pad->touching = compositor_input_down(bits, COMPOSITOR_BTN_TOUCH), pad->fingers = 0;
        for (int k = 4; k >= 0; k--)
                if (compositor_input_down(bits, compositor_pad_tools[k])) { pad->fingers = k + 1; break; }
        if (pad->pinching && pad->fingers < 2)
                compositor_pad_pinch_emit(UI_TOUCH_PINCH_END, pad->pinch_scale), pad->pinching = 0, pad->pinch_count = 0;
}

// A report that lets go of a key or a finger, or closes a frame: the reports a dark phone's screen still takes.
static int compositor_report_ends(const struct compositor_report_event *event)
{
        if (event->type == COMPOSITOR_EV_KEY)
                return event->value == 0;
        if (event->type == COMPOSITOR_EV_ABS && event->code == COMPOSITOR_ABS_MT_TRACKING_ID)
                return event->value < 0;
        return event->type == COMPOSITOR_EV_SYN;
}

/*
        Of a touch screen's reports, the ones a dark phone still takes: a contact let go, a frame's end, a sync that says the reports were
        dropped, and the state the frame is built from (the kernel's slot, each contact's place and size, a protocol A place). A contact
        that begins is not taken, so nothing starts on a dark screen, while the slot and the places stay true for the next light.
*/
static int compositor_touch_dark_passes(const struct compositor_report_event *event)
{
        if (compositor_report_ends(event))
                return 1;
        if (event->type == COMPOSITOR_EV_SYN)
                return event->code == COMPOSITOR_SYN_MT_REPORT;
        return event->type == COMPOSITOR_EV_ABS && (event->code == COMPOSITOR_ABS_MT_SLOT || event->code == COMPOSITOR_ABS_MT_POSITION_X ||
                                                    event->code == COMPOSITOR_ABS_MT_POSITION_Y || event->code == COMPOSITOR_ABS_MT_TOUCH_MAJOR ||
                                                    event->code == COMPOSITOR_ABS_MT_TOOL_TYPE || event->code == 0u || event->code == 1u);
}

static int compositor_input_take(unsigned int at, const struct compositor_input_event *raw, bipolar got, int moved)
{
        struct compositor_report_event events[64];
        positive count;
        int is_spark = at >= COMPOSITOR_INPUTS;

        // A controller's events are access.c's, which wakes the card and the screen only when they do something.
        if (!is_spark && compositor_access_pad_of(at))
                return compositor_access_take(at, raw, got), moved;
#ifdef MOONWATER_GPU_C
        if (is_spark || !compositor.devices[at].wakeonly)
                compositor_gpu_wake();
#endif
        if (!is_spark && compositor.devices[at].wakeonly)
                return compositor_sling_only = 0, moved;
        count = evdev_decode((const p8 *)raw, (positive)got, (p64 *)events, 64);
        for (positive i = 0; i < count; i++)
        {
                const struct compositor_report_event *event = &events[i];
                positive now = event->stamp;
                int pad = !is_spark && compositor.touchpad[at], touch = !is_spark && compositor.touchscreen[at];

                //      A phone's dark screen takes no input that starts something: a touch, a key or a pointer does not light it (the power
                //      key is the bind engine's, which lights it by its own line). A release still goes through, so no key or finger is
                //      left down in the compositor for the next lighting.
                if (compositor.dark && compositor_mobile_handset() && !(touch ? compositor_touch_dark_passes(event) : compositor_report_ends(event)))
                        continue;
                if (compositor_mobile_handset())
                        compositor_screen.input_at = clock_monotonic_nanoseconds();
                //      A phone's screen lights only by the power key, so a release that got through does not wake it.
                if (compositor.dark && !compositor_mobile_handset() && ((event->type == 1 && event->value == 1) || event->type == 2 || event->type == 3))
                        compositor_dark_woken();
                compositor_stamp_now = now;
                if (touch || pad || !compositor_wl_locked() ||
                    !((event->type == COMPOSITOR_EV_REL && event->code < 2) || (event->type == COMPOSITOR_EV_SYN && event->code == 0) || event->type == 4u))
                        compositor_sling_only = 0;
#ifdef CONFIG_MOONWATER_WAYLAND
                if (event->type == COMPOSITOR_EV_KEY || event->type == COMPOSITOR_EV_REL || event->type == COMPOSITOR_EV_ABS)
                        compositor_wl_input();
#endif
                if (touch || pad)
                {
                        if ((event->type == COMPOSITOR_EV_KEY && event->code == COMPOSITOR_BTN_TOUCH && event->value) ||
                            (event->type == COMPOSITOR_EV_ABS && event->code == COMPOSITOR_ABS_MT_TRACKING_ID && event->value >= 0))
                                window_trace_touch();
                        WINDOW_TRACE_START();
                        WINDOW_TRACE_PART("compositor event: monotonic %p device %p ", (positive)clock_monotonic_nanoseconds(), now);
                        window_trace_word((const char address_to)compositor.devices[at].name);
                        WINDOW_TRACE_PART(" type %b code %b value %b", (bipolar)event->type, (bipolar)event->code, (bipolar)event->value);
                        WINDOW_TRACE_END();
                }
                if ((event->type == COMPOSITOR_EV_REL && event->code < 2) || event->type == COMPOSITOR_EV_ABS)
                        compositor.motion_ts = compositor.motion_ts ? compositor.motion_ts : now;
                if (touch)
                {
                        if (event->type == COMPOSITOR_EV_SYN && event->code == 0)
                                compositor_touch_report(at, now);
                        else if (event->type == COMPOSITOR_EV_SYN && event->code == COMPOSITOR_SYN_DROPPED)
                                compositor.table->input_dropped[at]++, compositor.screen_touch[at].dropped = 1;
                        else
                                compositor_touch_event(at, event);
                        continue;
                }
                switch (event->type)
                {
                case COMPOSITOR_EV_REL:
                        if (event->code == COMPOSITOR_REL_X)
                        {
                                compositor.raw_x = prast_counts(compositor.raw_x, event->value);
                                if (compositor_shaken(event->value, now))
                                        compositor.cursor.magnify = 1;
                        }
                        else if (event->code == COMPOSITOR_REL_Y)
                                compositor.raw_y = prast_counts(compositor.raw_y, event->value);
                        else if (event->code == COMPOSITOR_REL_WHEEL || event->code == COMPOSITOR_REL_HWHEEL ||
                                 event->code == COMPOSITOR_REL_WHEEL_HI || event->code == COMPOSITOR_REL_HWHEEL_HI)
                                compositor_input_wheel(at, event->code, event->value, now);
                        break;
                case COMPOSITOR_EV_SYN:
                        if (event->code == COMPOSITOR_SYN_DROPPED)
                        {
                                if (is_spark)
                                        compositor.held[COMPOSITOR_INPUTS] = 0, compositor_keys_release(), compositor_input_dropped(at, now);
                                else
                                {
                                        compositor.table->input_dropped[at]++;
                                        if (pad)
                                                compositor_input_pad_drop(at);
                                        compositor_input_dropped(at, now);
                                }
                        }
                        else if (event->code == 0)
                        {
                                if (pad)
                                        compositor_pad_apply(at, now);
                                moved |= compositor_report(now, now);
                        }
                        break;
                case COMPOSITOR_EV_ABS:
                        if (pad && event->code >= COMPOSITOR_ABS_MT_SLOT && event->code <= COMPOSITOR_ABS_MT_TRACKING_ID)
                                compositor_pad_slot(compositor_pad_of(at), event->code, event->value);
                        else if (event->code < 2 && pad)
                                *(event->code ? &compositor_pad_of(at)->next_y : &compositor_pad_of(at)->next_x) = event->value;
                        else if (event->code < 2 && !is_spark)
                        {
                                int *range = event->code ? compositor.absolute_y[at] : compositor.absolute_x[at];
                                *(event->code ? &compositor.tablet_y : &compositor.tablet_x) =
                                    prast_tablet(event->value, range[0], range[1], event->code ? compositor.height : compositor.width);
                                compositor.tablet_have |= event->code ? 2 : 1;
                        }
                        break;
                case COMPOSITOR_EV_KEY:
                        if (pad && compositor_pad_finger_key(event->code))
                        {
                                struct compositor_pad *p = compositor_pad_of(at);
                                b32 down = p->touching || p->fingers;

                                compositor_pad_key(p, event->code, event->value);
                                if (down && !p->touching && !p->fingers)
                                        (p->turned ? compositor_wheel(0, 0, WINDOW_WHEEL_PRECISE | WINDOW_WHEEL_STOP) : (void)0), p->turned = 0;
                        }
                        else if (event->code == COMPOSITOR_BTN_TOOL_PEN && !event->value && !pad)
                                compositor_predict_clear(COMPOSITOR_PREDICT_PEN);
                        else if ((event->code >= COMPOSITOR_BTN_LEFT && event->code <= COMPOSITOR_BTN_TASK) || event->code == COMPOSITOR_BTN_TOUCH)
                        {
                                unsigned int code = event->code == COMPOSITOR_BTN_TOUCH ? COMPOSITOR_BTN_LEFT : event->code;

                                if (pad && code == COMPOSITOR_BTN_LEFT)
                                {
                                        struct compositor_pad *p = compositor_pad_of(at);
                                        if (event->value)
                                                p->clicked = p->fingers >= 2 ? COMPOSITOR_BTN_RIGHT : COMPOSITOR_BTN_LEFT;
                                        code = p->clicked ? p->clicked : code;
                                }
                                if ((moved |= compositor_report(now, now)))
                                        compositor_motion(), moved = 0;
                                if (event->value)
                                        compositor_access_seen(WINDOWS_MODALITY_POINTER);
                                compositor_press(code, event->value != 0);
                        }
                        else if (event->code < 256)
                        {
                                if (event->value == 1 && (is_spark || (compositor.input_kinds[at] & WINDOWS_INPUT_KEYBOARD)))
                                        compositor.osk_typed = 1;
                                if (event->value == 1)
                                        compositor_access_seen(WINDOWS_MODALITY_KEYS);
                                if (unlikely(compositor_access_gate))
                                        compositor_access_key(at, event->code, event->value, now);
                                else
                                        compositor_key(at, event->code, event->value, now);
                        }
                        break;
                }
        }
        return moved;
}

static void compositor_input_end(unsigned int at, int moved)
{
        if (moved)
                compositor_motion();
        compositor_stamp_now = 0;
        if (at >= COMPOSITOR_INPUTS || (!compositor.devices[at].wakeonly && !compositor_access_pad_of(at)))
                compositor_hold_touch(clock_monotonic_nanoseconds());
}
