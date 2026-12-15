/*
        Rover in the kernel: the rules placed here, run at the event.

        The module's half of src/rover. A table compiled in userspace is
        handed in through ROVER_IOCTL (op LOAD), checked whole by rover_check
        before anything reads it, and swapped in under the rules' lock; a
        refused table leaves the one before it. The kernel's state page is
        written here as the events arrive and mapped read-only by whoever
        wants to read it; the ring beside it carries every rule the kernel
        fired, and every event a runner's rule waits for, to userspace.

        Each event is heard at the earliest point the kernel offers it:

          - input, in the input core's filter (bind_filter in moonwater.c),
            which runs under the device's event lock with interrupts off,
            ahead of evdev and the console's keyboard, so before any reader.
            A rule that says take drops the event there: no reader sees it.
          - power, at the power supply notifier, as a supply says it changed.
          - USB, at the USB notifier, once a device is configured.
          - links, at the netdevice notifier, as a carrier comes and goes.
          - displays, at Canvas's DRM client hotplug.
          - sleep and wake, at the pm notifier.

        What is not heard, and why: rfkill has no in-kernel listener (its
        changes go to /dev/rfkill only; the rfkill keys and SW_RFKILL_ALL are
        heard as keys and switches), and a thermal trip reaches only netlink
        and a tracepoint the image does not build.

        The evaluator is rover.c's, built with KERNEL_MODE: bounded,
        allocation-free, no text read. A rule's kernel primitives are queued
        from the hook (irq_work, then a workqueue) and never run in it.

        The ABI half above STANDARD_MODERN_C_KERNEL is what userspace reads:
        the request, the ring's head and its records.
*/

#ifndef MOONWATER_RULES_INCLUDED
#define MOONWATER_RULES_INCLUDED

#include "../rover/rover.c"

#define ROVER_OP_LOAD 0u
#define ROVER_OP_UNLOAD 1u
#define ROVER_OP_STATUS 2u
#define ROVER_OP_DO 3u
#define ROVER_OP_COUNT 4u

#define ROVER_TEXT_ROOM 256u
#define ROVER_WHY_ROOM 96u

/*
        One request, every op. LOAD hands a table (address, length) and is
        answered with the reason and the rule when it is refused; STATUS
        answers the counts; DO asks a kernel primitive (primitive, number,
        text), as a userspace rule's kernel primitive is asked. LOAD, UNLOAD
        and DO are CAP_SYS_ADMIN's.
*/
struct rover_control
{
        p32 op;
        p32 flags; // none; nonzero is refused
        p64 address;
        p32 length;
        p32 rule; // refused: the rule it is about, or ROVER_NO_RULE
        p32 table; // the load: how many tables were loaded since boot, 0 for none live
        p32 rules;
        p32 kernel_rules;
        p16 primitive; // DO
        p16 pad;
        b64 number;     // DO
        p64 events;     // events evaluated against a table
        p64 hits;       // rules the kernel fired
        p64 taken;      // events a take dropped before any reader
        p64 floor;      // stop-key presses a take let through, inside the floor's ten seconds
        p64 queued;     // kernel primitives queued
        p64 lost;       // kernel primitives the queue had no room for
        p64 posted;     // ring records written
        p64 decide_ns;  // from the event's own time to the rule's decision, added
        p64 decide_worst;
        p64 decide_count;
        p64 hook_ns;    // from the hook's start to the decision, added
        p64 hook_worst;
        p64 hook_count;
        p64 reserved;
        char why[ROVER_WHY_ROOM];
        char text[ROVER_TEXT_ROOM]; // DO
};

_Static_assert(sizeof(struct rover_control) == 512, "rover control ABI");

// _IOWR('s', 19, struct rover_control)
#define ROVER_IOCTL 0xc2007313u

/*
        The map: /dev/spark mapped from offset 0. The first 4 KiB are the
        kernel's state page, anyone's to read; the ring's head and records
        after it are CAP_SYS_ADMIN's (a key rule's ring is a key log), as is
        any map of more than the state page.
*/
#define ROVER_MAP_STATE 0u
#define ROVER_MAP_RING 4096u
#define ROVER_MAP_RECORDS 8192u
#define ROVER_RING_SLOTS 256u
#define ROVER_RECORD_BYTES 128u
#define ROVER_MAP_BYTES (ROVER_MAP_RECORDS + ROVER_RING_SLOTS * ROVER_RECORD_BYTES)

#define ROVER_RING_MAGIC 0x474e5252u // "RRNG"

struct rover_ring
{
        p32 magic;
        p32 slots;
        p32 record;
        p32 table; // the load the newest record is of
        p64 head;  // records written since boot; slot head % slots is the next
        p64 user;  // of them, the ones a userspace owner acts on: an event for the runner, a hit with a user action
};

#define ROVER_RECORD_EVENT 1u // an event a runner's rule waits for
#define ROVER_RECORD_HIT 2u   // a rule the kernel fired
#define ROVER_RECORD_EDGE 3u  // kernel states a runner's when rule reads changed: number[0] is the reads bits

#define ROVER_RECORD_TAKEN 1u // the event was dropped before any reader
#define ROVER_RECORD_ELSE 2u  // the hit is its else actions
#define ROVER_RECORD_USER 4u  // the hit has actions that are not the kernel's
#define ROVER_RECORD_NONE 0xffu

/*
        A record. sequence is its place in the ring plus one, written last,
        so a reader that finds another number in it was overtaken. when is
        the event's own time (an input device's timestamp where its driver
        gives one), decided when the kernel had the rule's answer. numbers
        are the event's fields by place; the one word field is word.
*/
struct rover_record
{
        p64 sequence;
        p64 when;
        p64 decided;
        p32 table;
        p16 event;
        p8 kind;
        p8 flags;
        p16 rule;
        p16 action;
        p8 count;
        p8 fields;
        p8 word_field;
        p8 word_length;
        b64 number[ROVER_FIELDS];
        p8 word[56];
};

_Static_assert(sizeof(struct rover_record) == ROVER_RECORD_BYTES, "rover record ABI");
#define ROVER_RECORD_WORD_MOST 55u

#ifdef STANDARD_MODERN_C_KERNEL

IOCTL_IS(ROVER_IOCTL, IOCTL_BOTH, 19, sizeof(struct rover_control));

static DEFINE_RAW_SPINLOCK(rules_lock);

//      A table as it is live: its bytes, the view rover_check found, its run records, and which events have a
//      rule in the runner (so the ring is told) or in the kernel (so the hook looks).
struct rules_live
{
        struct rover_table view;
        struct rover_run *runs;
        p8 *bytes;
        p32 size;
        p32 table;
        p32 kernel_rules;
        p64 runner[ROVER_EVENTS / 64];
        p64 kernel[ROVER_EVENTS / 64];
        p64 runner_reads; // the states the runner's when rules read: a change of one is posted as an edge
        struct rcu_head rcu;
};

static struct rules_live __rcu *rules_now;
static DEFINE_MUTEX(rules_load_lock);
static p32 rules_loads;

static p8 *rules_map;          // ROVER_MAP_BYTES, vmalloc_user
static struct rover_ring *rules_ring;
static p8 *rules_page;

static struct {
        p64 events, hits, taken, floor, queued, lost, posted;
        p64 decide_ns, decide_worst, decide_count;
        p64 hook_ns, hook_worst, hook_count;
} rules_count;

static wait_queue_head_t rules_wait;

static inline bool rules_bit(const p64 *set, p16 event)
{
        return event < ROVER_EVENTS && (set[event >> 6] >> (event & 63)) & 1;
}

// ---- the state page ---------------------------------------------------------

/*
        The kernel's states this file writes, by its own number, each found in
        the schema by name at start: a state the schema does not have (yet)
        is written nowhere.
*/
enum {
        RS_LID, RS_SOURCE, RS_PERCENT, RS_BATTERY, RS_HEADPHONE, RS_DOCK, RS_TABLET, RS_CANVAS,
        RS_DISPLAYS, RS_EXTERNAL, RS_USB, RS_LINKS, RS_COUNT
};

static const char *const rules_state_name[RS_COUNT] = {
        "lid", "power.source", "battery.percent", "battery.state", "headphone", "dock", "tablet", "canvas",
        "display.count", "display.external", "usb.count", "net.link",
};

static p16 rules_offset[RS_COUNT];
static p16 rules_state_bit[RS_COUNT]; // the state's number in the schema: its reads bit is ROVER_READS_BIT
#define RULES_NOWHERE 0xffffu

static void rules_states_find(void)
{
        for (positive mine = 0; mine < RS_COUNT; mine++)
        {
                rules_offset[mine] = RULES_NOWHERE;
                for (positive at = 0; at < ROVER_STATES; at++)
                        if (rover_states[at].page == ROVER_PAGE_KERNEL &&
                            string_equals((string_address)rover_states[at].name, (string_address)rules_state_name[mine]))
                        {
                                rules_offset[mine] = rover_states[at].offset;
                                rules_state_bit[mine] = (p16)at;
                        }
        }
}

static inline b32 rules_state(positive which)
{
        return rules_offset[which] == RULES_NOWHERE ? 0 : READ_ONCE(*(b32 *)(rules_page + rules_offset[which]));
}

/*
        A state written, with the rules' lock held: the page's sequence odd
        while it is, so a reader that maps it sees a write whole or tries
        again. Answers the state's bit in the reads mask when it changed.
*/
static p64 rules_set_locked(positive which, b32 value)
{
        b32 *slot;
        p32 *sequence = (p32 *)(rules_page + 4);

        if (rules_offset[which] == RULES_NOWHERE)
                return 0;
        slot = (b32 *)(rules_page + rules_offset[which]);
        if (READ_ONCE(*slot) == value)
                return 0;
        WRITE_ONCE(*sequence, *sequence + 1);
        smp_wmb();
        WRITE_ONCE(*slot, value);
        smp_wmb();
        WRITE_ONCE(*sequence, *sequence + 1);
        return ROVER_READS_BIT(rules_state_bit[which]);
}

/*
        The zone's offset east of UTC, from the kernel's sys_tz (which the
        timezone setting sets), written at start and before every event's
        rules are asked, so a kernel rule over the clock has it from the first
        event and not only from the first state that changes.
*/
static void rules_zone_locked(void)
{
        b64 zone = -(b64)sys_tz.tz_minuteswest * 60;
        p32 *sequence = (p32 *)(rules_page + 4);
        b64 *slot = (b64 *)(rules_page + ROVER_PAGE_ZONE);

        if (READ_ONCE(*slot) == zone)
                return;
        WRITE_ONCE(*sequence, *sequence + 1);
        smp_wmb();
        WRITE_ONCE(*slot, zone);
        smp_wmb();
        WRITE_ONCE(*sequence, *sequence + 1);
}

/*
        The boot.NAME states: each the value of moonwater.NAME= on the kernel's
        command line, a word, written once at start; the line does not change
        after it.
*/
static void rules_boot_states(void)
{
        const char *line = saved_command_line;

        if (!line)
                return;
        for (positive at = 0; at < ROVER_STATES; at++)
        {
                const struct rover_state_row *state = rover_states + at;
                const char *name = state->name, *from;
                char key[80];
                positive length = 0;
                p8 *slot;

                if (state->page != ROVER_PAGE_KERNEL || memory_compare(name, "boot.", 5) ||
                    !rover_kind_is_word(rover_types[state->type].kind))
                        continue;
                snprintf(key, sizeof(key), "moonwater.%s=", name + 5);
                for (from = line; (from = strstr(from, key)); from++)
                        if (from == line || from[-1] == ' ')
                                break;
                if (!from)
                        continue;
                from += string_length((string_address)key);
                while (from[length] && from[length] != ' ' && length < ROVER_WORD_MOST)
                        length++;
                slot = rules_page + state->offset;
                slot[0] = (p8)length;
                memory_copy(slot + 1, from, length);
                slot[1 + length] = 0;
        }
}

// ---- the ring ----------------------------------------------------------------

static void rules_post_locked(const struct rules_live *live, const struct rover_event *event, p8 kind, p8 flags,
                              const struct rover_hit *hit, p64 decided)
{
        p64 head = rules_ring->head;
        struct rover_record *record =
                (struct rover_record *)(rules_map + ROVER_MAP_RECORDS) + (head % ROVER_RING_SLOTS);

        WRITE_ONCE(record->sequence, 0);
        smp_wmb();
        record->when = event->when;
        record->decided = decided;
        record->table = live ? live->table : 0;
        record->event = event->id;
        record->kind = kind;
        record->flags = flags;
        record->rule = hit ? hit->rule : 0xffff;
        record->action = hit ? hit->action : 0;
        record->count = hit ? hit->count : 0;
        record->fields = event->count;
        record->word_field = ROVER_RECORD_NONE;
        record->word_length = 0;
        //      The whole word, not the bytes this one covers: the slot's last record must not show through after its NUL.
        memory_zero(record->word, sizeof(record->word));
        for (positive at = 0; at < ROVER_FIELDS; at++)
        {
                record->number[at] = at < event->count && !event->field[at].text ? event->field[at].number : 0;
                if (at < event->count && event->field[at].text && record->word_field == ROVER_RECORD_NONE)
                {
                        p32 length = event->field[at].length;

                        if (length > ROVER_RECORD_WORD_MOST)
                                length = ROVER_RECORD_WORD_MOST;
                        record->word_field = (p8)at;
                        record->word_length = (p8)length;
                        memory_copy(record->word, event->field[at].text, length);
                        record->word[length] = 0;
                }
        }
        smp_wmb();
        WRITE_ONCE(record->sequence, head + 1);
        smp_wmb();
        WRITE_ONCE(rules_ring->table, record->table);
        if (kind == ROVER_RECORD_EVENT || kind == ROVER_RECORD_EDGE || (flags & ROVER_RECORD_USER))
                WRITE_ONCE(rules_ring->user, rules_ring->user + 1);
        WRITE_ONCE(rules_ring->head, head + 1);
        rules_count.posted++;
}

static p64 rules_head(void)
{
        return rules_ring ? READ_ONCE(rules_ring->head) : 0;
}

u64 moonwater_rules_pending(void)
{
        return rules_ring ? READ_ONCE(rules_ring->user) : 0;
}

// ---- kernel primitives, queued -----------------------------------------------

#define RULES_JOBS (4u * ROVER_KERNEL_ACTIONS) // four events' worth; rover_kernel_fits holds one event to sixteen

struct rules_job
{
        p16 primitive;
        p16 rule;
        b64 number;
        char name[ROVER_NAME_MOST + 1];
        char text[ROVER_TEXT_MOST + 1];
};

static struct rules_job rules_jobs[RULES_JOBS];
static p32 rules_job_head, rules_job_tail;
static struct irq_work rules_irq;
static struct work_struct rules_work;
static bool rules_started;

//      The schema's primitives by name, found at start; 0 is none.
enum {
        RP_POWEROFF, RP_REBOOT, RP_SUSPEND, RP_BACKLIGHT, RP_LATENCY, RP_UNLATENCY,
        RP_RADIO_OFF, RP_USB_LOCK, RP_LOG, RP_COUNT
};

static const char *const rules_primitive_name[RP_COUNT] = {
        "poweroff", "reboot", "suspend", "backlight", "latency", "latency off",
        "radio off", "usb lock", "log",
};

static p16 rules_prim[RP_COUNT];

static void rules_primitives_find(void)
{
        for (positive mine = 0; mine < RP_COUNT; mine++)
        {
                rules_prim[mine] = 0;
                for (positive at = 0; at < ROVER_PRIMITIVES; at++)
                        if (string_equals((string_address)rover_primitives[at].name,
                                          (string_address)rules_primitive_name[mine]))
                        {
                                rules_prim[mine] = rover_primitives[at].id;
                                break;
                        }
        }
}

static void rules_pool_copy(char *into, positive room, const struct rover_table *view, p32 at)
{
        p16 length;

        if (!room)
                return;
        memory_copy(&length, view->pool + at, 2);
        if (length >= room)
                length = (p16)(room - 1);
        memory_copy(into, view->pool + at + 2, length);
        into[length] = 0;
}

//      A kernel action of a hit, its arguments resolved now, while the event and the table are in hand.
/*
        Poweroff and reboot are never a slot of the queue: a request is one
        word (the primitive, the rule's name beside it), done by a work item
        of their own, so a job wedged in the queue's worker (a child that
        never returns) does not hold the machine's stop behind it, and a full
        queue does not lose it. The last request asked wins.
*/
static p16 rules_stop_asked;
static char rules_stop_name[ROVER_NAME_MOST + 1];
static struct work_struct rules_stop_work;
static struct delayed_work rules_stop_watchdog;

static void rules_stop_locked(p16 primitive, const char *name)
{
        WRITE_ONCE(rules_stop_asked, primitive);
        strscpy(rules_stop_name, name, sizeof(rules_stop_name));
}

static void rules_queue_locked(const struct rules_live *live, const struct rover_event *event, positive which,
                               p16 rule)
{
        const struct rover_action *action = live->view.action + which;
        struct rover_value values[ROVER_ARGUMENTS];
        const p8 *pages[ROVER_PAGES] = {rules_page, null};
        struct rules_job *job;
        positive count;

        if (action->id == rules_prim[RP_POWEROFF] || action->id == rules_prim[RP_REBOOT])
        {
                char name[ROVER_NAME_MOST + 1];

                rules_pool_copy(name, sizeof(name), &live->view, live->view.rule[rule].name);
                rules_stop_locked(action->id, name);
                rules_count.queued++;
                return;
        }
        if (rules_job_head - rules_job_tail >= RULES_JOBS)
        {
                rules_count.lost++;
                return;
        }
        job = rules_jobs + (rules_job_head % RULES_JOBS);
        memory_zero(job, sizeof(*job));
        job->primitive = action->id;
        job->rule = rule;
        rules_pool_copy(job->name, sizeof(job->name), &live->view, live->view.rule[rule].name);
        count = rover_arguments(&live->view, which, event, pages, values);
        if (count)
        {
                job->number = values[0].number;
                if (values[0].text)
                {
                        p32 length = values[0].length > ROVER_TEXT_MOST ? ROVER_TEXT_MOST : values[0].length;

                        memory_copy(job->text, values[0].text, length);
                        job->text[length] = 0;
                }
        }
        rules_job_head++;
        rules_count.queued++;
}

static int rules_spawn(const char *command, const char *rule)
{
        struct bind_spawn spawn;
        pid_t pid;
        int ret = 0, stat = 0;

        strscpy(spawn.command, command, sizeof(spawn.command));
        snprintf(spawn.event, sizeof(spawn.event), "rover %s", rule);
        kernel_sigaction(SIGCHLD, SIG_DFL);
        pid = user_mode_thread(bind_spawn_enter, &spawn, SIGCHLD);
        if (pid > 0)
        {
                ret = kernel_wait(pid, &stat);
                if (ret > 0)
                        ret = stat;
        }
        else
                ret = pid ? pid : -EAGAIN;
        kernel_sigaction(SIGCHLD, SIG_IGN);
        if (ret)
                pr_warn("[rover] %s: %s answered %d\n", rule, command, ret);
        return ret;
}

static struct pm_qos_request rules_qos;

#if IS_REACHABLE(CONFIG_BACKLIGHT_CLASS_DEVICE)
static bool rules_backlight(b64 hundredths)
{
        static const enum backlight_type kinds[] = {BACKLIGHT_FIRMWARE, BACKLIGHT_PLATFORM, BACKLIGHT_RAW};

        for (positive at = 0; at < array_count(kinds); at++)
        {
                struct backlight_device *device = backlight_device_get_by_type(kinds[at]);

                if (device && device->props.max_brightness > 0)
                {
                        //      The least is 1 percent, and a level that rounds to nothing is 1: a rule never writes the panel fully dark.
                        b64 clamped = hundredths < 100 ? 100 : hundredths > 10000 ? 10000 : hundredths;
                        p64 level = (p64)clamped * (p64)device->props.max_brightness / 10000;

                        level = level ? level : 1;
                        return !backlight_device_set_brightness(device, (unsigned long)level);
                }
        }
        return false;
}
#else
static bool rules_backlight(b64 hundredths)
{
        (void)hundredths;
        return false;
}
#endif

static void rules_do(const struct rules_job *job)
{
        static const char *const radio_commands[] = {
                "moonwater wifi off", "moonwater bluetooth off", "moonwater airplane on",
        };
        char line[64];
        p16 id = job->primitive;

        if (id == rules_prim[RP_LOG])
                pr_info("[rover] %s: %*pE\n", job->name, (int)string_length((string_address)job->text), job->text);
        else if (id == rules_prim[RP_LATENCY])
        {
                //      Clamped: a QoS request is s32 microseconds, and the loader holds a rule's to it already.
                s32 us = job->number <= 0 ? 0 : job->number >= ROVER_LATENCY_MOST ? S32_MAX : (s32)(job->number / 1000);

                if (cpu_latency_qos_request_active(&rules_qos))
                        cpu_latency_qos_update_request(&rules_qos, us);
                else
                        cpu_latency_qos_add_request(&rules_qos, us);
        }
        else if (id == rules_prim[RP_UNLATENCY])
        {
                if (cpu_latency_qos_request_active(&rules_qos))
                        cpu_latency_qos_remove_request(&rules_qos);
        }
        else if (id == rules_prim[RP_BACKLIGHT])
        {
                if (!rules_backlight(job->number))
                {
                        b64 clamped = job->number < 0 ? 0 : job->number > 10000 ? 10000 : job->number;

                        snprintf(line, sizeof(line), "moonwater brightness %lld%%", (long long)(clamped / 100));
                        rules_spawn(line, job->name);
                }
        }
        else if (id == rules_prim[RP_SUSPEND])
                rules_spawn("moonwater sleep auto", job->name);
        else if (id == rules_prim[RP_RADIO_OFF])
        {
                positive which = (p64)job->number < array_count(radio_commands) ? (positive)job->number
                                                                                : array_count(radio_commands) - 1;

                rules_spawn(radio_commands[which], job->name);
        }
        else if (id == rules_prim[RP_USB_LOCK])
                rules_spawn("moonwater device lock", job->name);
}

static void rules_work_run(struct work_struct *work)
{
        (void)work;
        for (;;)
        {
                struct rules_job job;
                unsigned long flags;

                raw_spin_lock_irqsave(&rules_lock, flags);
                if (rules_job_tail == rules_job_head)
                {
                        raw_spin_unlock_irqrestore(&rules_lock, flags);
                        return;
                }
                job = rules_jobs[rules_job_tail % RULES_JOBS];
                rules_job_tail++;
                raw_spin_unlock_irqrestore(&rules_lock, flags);
                rules_do(&job);
        }
}

/*
        The machine stopped as the bindings stop it: the line run, and the
        kernel's own stop when the line fails. A line that never returns is
        not waited for forever: the watchdog, armed before it runs, stops the
        machine RULES_STOP_GRACE after the request whatever the line is doing.
*/
#define RULES_STOP_GRACE (60 * HZ)

static p16 rules_stop_doing;

static void rules_stop_force(struct work_struct *work)
{
        p16 id = READ_ONCE(rules_stop_doing);

        (void)work;
        pr_warn("[rover] the machine's stop did not come in %u s: stopping it\n", RULES_STOP_GRACE / HZ);
        if (id == rules_prim[RP_REBOOT])
                orderly_reboot();
        else
                orderly_poweroff(true);
}

/*
        The request is taken as it is read (E-h10-3): it was left set, so every
        later kernel action raised the irq_work that queued the stop again and
        armed the watchdog again. The watchdog keeps what it stops by in
        rules_stop_doing. Each step is stamped in the kernel's log, so a stop
        that is slow says where its time went.
*/
static void rules_stop_run(struct work_struct *work)
{
        char name[ROVER_NAME_MOST + 1];
        unsigned long flags;
        p64 started = ktime_get_ns();
        int ret;
        p16 id;

        (void)work;
        raw_spin_lock_irqsave(&rules_lock, flags);
        id = rules_stop_asked;
        rules_stop_asked = 0;
        strscpy(name, rules_stop_name, sizeof(name));
        raw_spin_unlock_irqrestore(&rules_lock, flags);
        if (!id)
                return;
        WRITE_ONCE(rules_stop_doing, id);
        pr_info("[rover] %s: %s, the line starts\n", name, id == rules_prim[RP_POWEROFF] ? "poweroff" : "reboot");
        mod_delayed_work(system_highpri_wq, &rules_stop_watchdog, RULES_STOP_GRACE);
        ret = rules_spawn(id == rules_prim[RP_POWEROFF] ? "poweroff" : "reboot", name);
        pr_info("[rover] %s: the line answered %d after %llu ms\n", name, ret,
                (unsigned long long)((ktime_get_ns() - started) / 1000000));
        if (ret)
        {
                pr_warn("[rover] %s: stopping the machine anyway\n", name);
                if (id == rules_prim[RP_POWEROFF])
                        orderly_poweroff(true);
                else
                        orderly_reboot();
        }
}

static void rules_irq_run(struct irq_work *work)
{
        (void)work;
        if (READ_ONCE(rules_stop_asked))
                queue_work(system_highpri_wq, &rules_stop_work);
        queue_work(system_highpri_wq, &rules_work);
}

// ---- an event ------------------------------------------------------------------

#define RULES_HITS ROVER_KERNEL_HITS

/*
        One event against the live table, with the lock held: the kernel's
        rules fired, their kernel actions queued, their hits and the event
        (when a runner's rule waits for it) posted. Answers whether a rule
        that fired says take. started is when the hook began, for the count.
*/
static bool rules_event_locked(const struct rules_live *live, const struct rover_event *event, p64 started,
                               bool *posted, bool *queued)
{
        struct rover_hit hits[RULES_HITS];
        const p8 *pages[ROVER_PAGES] = {rules_page, null};
        positive made = 0;
        bool taken = false;
        p64 decided;

        rules_count.events++;
        if (rules_bit(live->kernel, event->id))
                made = rover_fire(&live->view, live->runs, pages, event, ROVER_KERNEL, hits, RULES_HITS);
        decided = ktime_get_ns();
        if (made)
        {
                p64 since = decided > event->when ? decided - event->when : 0;
                p64 hook = decided - started;

                rules_count.decide_ns += since;
                rules_count.decide_count++;
                if (since > rules_count.decide_worst)
                        rules_count.decide_worst = since;
                rules_count.hook_ns += hook;
                rules_count.hook_count++;
                if (hook > rules_count.hook_worst)
                        rules_count.hook_worst = hook;
        }
        for (positive at = 0; at < made; at++)
        {
                const struct rover_rule *rule = live->view.rule + hits[at].rule;
                p8 flags = hits[at].otherwise ? ROVER_RECORD_ELSE : 0;

                rules_count.hits++;
                if (rule->flags & ROVER_RULE_TAKE)
                        taken = true;
                for (positive k = 0; k < hits[at].count; k++)
                {
                        positive which = (positive)hits[at].action + k;
                        const struct rover_action *action = live->view.action + which;

                        if (action->kind == ROVER_DO && action->runs == ROVER_KERNEL)
                        {
                                rules_queue_locked(live, event, which, hits[at].rule);
                                *queued = true;
                        }
                        else
                                flags |= ROVER_RECORD_USER;
                }
                if (rule->flags & ROVER_RULE_TAKE)
                        flags |= ROVER_RECORD_TAKEN;
                rules_post_locked(live, event, ROVER_RECORD_HIT, flags, &hits[at], decided);
                *posted = true;
        }
        if (rules_bit(live->runner, event->id))
        {
                rules_post_locked(live, event, ROVER_RECORD_EVENT, 0, null, decided);
                *posted = true;
        }
        return taken;
}

//      The when rules whose states changed, with the lock held.
static void rules_edges_locked(const struct rules_live *live, p64 changed, p64 when, bool *posted, bool *queued)
{
        struct rover_hit hits[RULES_HITS];
        const p8 *pages[ROVER_PAGES] = {rules_page, null};
        struct rover_event edge;
        positive made;

        if (!changed || !live->view.index[0].count)
                return;
        memory_zero(&edge, sizeof(edge));
        edge.when = when;
        edge.realtime = ktime_get_real_seconds();
        made = rover_edges(&live->view, live->runs, pages, changed, &edge, ROVER_KERNEL, hits, RULES_HITS);
        for (positive at = 0; at < made; at++)
        {
                p8 flags = hits[at].otherwise ? ROVER_RECORD_ELSE : 0;

                rules_count.hits++;
                for (positive k = 0; k < hits[at].count; k++)
                {
                        positive which = (positive)hits[at].action + k;
                        const struct rover_action *action = live->view.action + which;

                        if (action->kind == ROVER_DO && action->runs == ROVER_KERNEL)
                        {
                                rules_queue_locked(live, &edge, which, hits[at].rule);
                                *queued = true;
                        }
                        else
                                flags |= ROVER_RECORD_USER;
                }
                rules_post_locked(live, &edge, ROVER_RECORD_HIT, flags, &hits[at], ktime_get_ns());
                *posted = true;
        }
}

//      After the lock is let go: the ring's readers woken, the queue's worker asked for.
static inline void rules_after(bool posted, bool queued)
{
        if (posted)
        {
                wake_up_interruptible_poll(&rules_wait, EPOLLIN);
                //      The machine process is the ring's consumer until the runner is (bind_machine_wait).
                if (atomic_read(&bind_machine_live) && moonwater_rules_pending() != READ_ONCE(bind_machine.ring_seen))
                        wake_up(&bind_machine.wait);
        }
        if (queued)
                irq_work_queue(&rules_irq);
}

/*
        An event that may change states: the states written first, so its own
        rules read the page as the event left it, then its rules, then the
        when rules over what changed. Any context; nothing here sleeps.
*/
#define RULES_SETS 4u

struct rules_change
{
        p8 which;
        b32 value;
};

static bool rules_fire(struct rover_event *event, const struct rules_change *sets, positive count, p64 started)
{
        struct rules_live *live;
        unsigned long flags;
        bool taken = false, posted = false, queued = false;
        p64 changed = 0;

        if (!rules_map)
                return false;
        if (!event->realtime)
                event->realtime = ktime_get_real_seconds();
        rcu_read_lock();
        raw_spin_lock_irqsave(&rules_lock, flags);
        rules_zone_locked();
        for (positive at = 0; at < count; at++)
                changed |= rules_set_locked(sets[at].which, sets[at].value);
        live = rcu_dereference(rules_now);
        if (live)
        {
                if (event->id)
                        taken = rules_event_locked(live, event, started, &posted, &queued);
                rules_edges_locked(live, changed, event->when, &posted, &queued);
                //      The runner's when rules over a kernel state: told the state changed, as an edge record, so it
                //      asks them now and not at its next turn.
                if (changed & live->runner_reads)
                {
                        struct rover_event edge;

                        memory_zero(&edge, sizeof(edge));
                        edge.when = event->when;
                        edge.count = 1;
                        edge.field[0].number = (b64)changed;
                        rules_post_locked(live, &edge, ROVER_RECORD_EDGE, 0, null, ktime_get_ns());
                        posted = true;
                }
        }
        raw_spin_unlock_irqrestore(&rules_lock, flags);
        rcu_read_unlock();
        rules_after(posted, queued);
        return taken;
}

static inline bool rules_wanted(p16 event)
{
        struct rules_live *live;
        bool wanted;

        rcu_read_lock();
        live = rcu_dereference(rules_now);
        wanted = live && (rules_bit(live->kernel, event) || rules_bit(live->runner, event));
        rcu_read_unlock();
        return wanted;
}

static void rules_event_init(struct rover_event *event, p16 id, p64 when)
{
        memory_zero(event, sizeof(*event));
        event->id = id;
        event->when = when ? when : ktime_get_ns();
}

/*
        A word field, as one length everywhere (R-table-5): the device's
        string, which may be any length, is copied into the caller's room,
        clamped to what a ring record holds and ended there, so a comparison,
        a routine that asks only the address (string_length) and the record
        all see the same at most 55 bytes. strnlen, so a long name is never
        walked past the room in the input filter.
*/
#define RULES_WORD_ROOM (ROVER_RECORD_WORD_MOST + 1)

static inline void rules_word(struct rover_event *event, positive field, const char *text, char *room)
{
        positive length = text ? strnlen(text, ROVER_RECORD_WORD_MOST) : 0;

        memory_copy(room, text ? text : "", length);
        room[length] = 0;
        event->field[field].text = (const p8 *)room;
        event->field[field].length = (p32)length;
        if (event->count <= field)
                event->count = (p8)(field + 1);
}

static inline void rules_number(struct rover_event *event, positive field, b64 number)
{
        event->field[field].number = number;
        event->field[field].text = null;
        if (event->count <= field)
                event->count = (p8)(field + 1);
}

//      A spark event that came another way than a key: canvas on and off, from Canvas.
void moonwater_rules_spark(unsigned int id)
{
        struct rover_event event;
        struct rules_change set = {RS_CANVAS, id == SPARK_BIND_CANVAS_ON};

        if (id != SPARK_BIND_CANVAS_ON && id != SPARK_BIND_CANVAS_OFF)
                return;
        rules_event_init(&event, (p16)id, 0);
        rules_fire(&event, &set, 1, event.when);
}

// ---- input ---------------------------------------------------------------------

#define RULES_KEY_DOWN 23u
#define RULES_KEY_UP 24u
#define RULES_MOUSE_DOWN 25u
#define RULES_MOUSE_UP 26u
#define RULES_PAD_DOWN 27u
#define RULES_PAD_UP 28u
#define RULES_TOUCH_DOWN 29u
#define RULES_TOUCH_UP 30u
#define RULES_SWITCH_ON 31u
#define RULES_SWITCH_OFF 32u
#define RULES_POWER_AC 33u
#define RULES_POWER_BATTERY 34u
#define RULES_BATTERY 35u
#define RULES_USB_ADDED 36u
#define RULES_USB_REMOVED 37u
#define RULES_INPUT_ADDED 38u
#define RULES_INPUT_REMOVED 39u
#define RULES_DISPLAY_CONNECTED 40u
#define RULES_DISPLAY_DISCONNECTED 41u
#define RULES_LINK_UP 42u
#define RULES_LINK_DOWN 43u
#define RULES_SLEEP 44u

//      Spark's event of each key, for the keys that are one.
static u8 rules_spark_key[KEY_CNT];

/*
        The floor (README, Safety): the power key, Reset and Ctrl-Alt-Delete
        always work. A rule may take a stop key's press only when the press
        before it was not taken inside ten seconds, so a second press goes on
        to the bindings and stops the machine as it always did. Timed on the
        kernel's own clock when the hook began, not a device's stamp (two
        devices, or a driver's stamp, may run backwards), with a signed
        difference; under the rules' lock, since two keyboards may press at
        once. This is the one floor: the bindings below the filter hear what
        it lets through, and a key down rule never takes a stop key at all.
*/
#define RULES_FLOOR_NS (10ll * 1000000000ll)
static p64 rules_floor_last[3];

static b32 rules_floor_slot(p16 spark)
{
        return spark == SPARK_BIND_POWEROFF ? 0 : spark == SPARK_BIND_RESET ? 1 : spark == SPARK_BIND_CTRL_ALT_DELETE ? 2 : -1;
}

/*
        Whether this stop key's press is the floor's: the press before it was
        taken inside ten seconds. Asked before the rules are (E-h10-4): a press
        that is the floor's is not shown to the rules at all, so the rule that
        took the first press does not queue its stop a second time beside the
        bindings' own. Counted, and the window closed, when it is.
*/
static bool rules_floor_owed(p16 spark, p64 now)
{
        b32 slot = rules_floor_slot(spark);
        unsigned long flags;
        bool owed = false;

        if (slot < 0)
                return false;
        raw_spin_lock_irqsave(&rules_lock, flags);
        if (rules_floor_last[slot] && (b64)(now - rules_floor_last[slot]) < RULES_FLOOR_NS)
        {
                rules_floor_last[slot] = 0;
                rules_count.floor++;
                owed = true;
        }
        raw_spin_unlock_irqrestore(&rules_lock, flags);
        return owed;
}

//      A stop key's press a rule took: the floor's window opens from it.
static fn rules_floor_taken(p16 spark, p64 now)
{
        b32 slot = rules_floor_slot(spark);
        unsigned long flags;

        if (slot < 0)
                return;
        raw_spin_lock_irqsave(&rules_lock, flags);
        rules_floor_last[slot] = now;
        raw_spin_unlock_irqrestore(&rules_lock, flags);
}

//      A press that is one of the stop keys: power, reset, or Delete with Ctrl and Alt held.
static bool rules_stop_press(unsigned int code, p32 mods)
{
        p16 spark = rules_spark_key[code];

        return spark == SPARK_BIND_POWEROFF || spark == SPARK_BIND_RESET ||
               (spark == SPARK_BIND_CTRL_ALT_DELETE &&
                (mods & (ROVER_CHORD_CTRL | ROVER_CHORD_ALT)) == (ROVER_CHORD_CTRL | ROVER_CHORD_ALT));
}


//      The chord modifiers held, over every keyboard: a count for each, and each handle's own bits.
static atomic_t rules_held[4];
static const u8 rules_mod_bit[KEY_CNT] = {
        [KEY_LEFTSHIFT] = 1, [KEY_RIGHTSHIFT] = 2, [KEY_LEFTCTRL] = 4, [KEY_RIGHTCTRL] = 8,
        [KEY_LEFTALT] = 16, [KEY_RIGHTALT] = 32, [KEY_LEFTMETA] = 64, [KEY_RIGHTMETA] = 128,
};

static p32 rules_chord_mods(void)
{
        return (atomic_read(&rules_held[0]) > 0 ? ROVER_CHORD_SHIFT : 0) |
               (atomic_read(&rules_held[1]) > 0 ? ROVER_CHORD_CTRL : 0) |
               (atomic_read(&rules_held[2]) > 0 ? ROVER_CHORD_ALT : 0) |
               (atomic_read(&rules_held[3]) > 0 ? ROVER_CHORD_SUPER : 0);
}

static void rules_mods(struct bind_handle *bind, unsigned int code, int value)
{
        u8 bit = code < KEY_CNT ? rules_mod_bit[code] : 0;
        positive which;

        if (!bit)
                return;
        which = bit & 3 ? 0 : bit & 12 ? 1 : bit & 48 ? 2 : 3;
        if (value == 1 && !(bind->rover_mods & bit))
        {
                bind->rover_mods |= bit;
                atomic_fetch_add(1, &rules_held[which]);
        }
        else if (value == 0 && (bind->rover_mods & bit))
        {
                bind->rover_mods &= ~bit;
                atomic_fetch_sub(1, &rules_held[which]);
        }
}

static const struct {
        u16 code;
        u8 event[2]; // spark's for 0 and 1
        u8 state;
} rules_switch[] = {
        {SW_LID, {SPARK_BIND_LID_OPEN, SPARK_BIND_LID_CLOSE}, RS_LID},
        {SW_TABLET_MODE, {SPARK_BIND_TABLET_OFF, SPARK_BIND_TABLET_ON}, RS_TABLET},
        {SW_HEADPHONE_INSERT, {SPARK_BIND_HEADPHONE_OFF, SPARK_BIND_HEADPHONE_ON}, RS_HEADPHONE},
        {SW_DOCK, {SPARK_BIND_DOCK_OFF, SPARK_BIND_DOCK_ON}, RS_DOCK},
};

//      A switch's spark event and state; the generic switch on or off is posted besides.
static void rules_switched(unsigned int code, int value, p64 when, p64 started)
{
        struct rover_event event;
        struct rules_change set;

        if (code > SW_MAX || (unsigned int)value > 1)
                return;
        for (positive at = 0; at < array_count(rules_switch); at++)
                if (rules_switch[at].code == code)
                {
                        set.which = rules_switch[at].state;
                        set.value = value;
                        rules_event_init(&event, rules_switch[at].event[value], when);
                        rules_fire(&event, &set, 1, started);
                }
        if (!rules_wanted(value ? RULES_SWITCH_ON : RULES_SWITCH_OFF))
                return;
        rules_event_init(&event, value ? RULES_SWITCH_ON : RULES_SWITCH_OFF, when);
        rules_number(&event, 0, code);
        rules_fire(&event, null, 0, started);
}

static bool rules_button(unsigned int code, int value, p64 when, p64 started)
{
        struct rover_event event;
        p16 id;
        b64 which;

        if (code >= BTN_MOUSE && code <= BTN_TASK)
                id = value ? RULES_MOUSE_DOWN : RULES_MOUSE_UP, which = code - BTN_MOUSE;
        else if (code >= BTN_SOUTH && code <= BTN_THUMBR)
                id = value ? RULES_PAD_DOWN : RULES_PAD_UP, which = code - BTN_SOUTH;
        else if (code >= BTN_DPAD_UP && code <= BTN_DPAD_RIGHT)
                id = value ? RULES_PAD_DOWN : RULES_PAD_UP, which = 15 + code - BTN_DPAD_UP;
        else if (code == BTN_TOUCH)
                id = value ? RULES_TOUCH_DOWN : RULES_TOUCH_UP, which = -1;
        else
                return false;
        if (!rules_wanted(id))
                return false;
        rules_event_init(&event, id, when);
        if (which >= 0)
                rules_number(&event, 0, which);
        return rules_fire(&event, null, 0, started);
}

/*
        Where an input device comes from. One is the machine's own when the
        device the kernel hangs it under is a real bus's: its chain of
        parents ends at a device of no class (a platform, ACPI's, a PCI root),
        where a program's device (uinput's input device has no parent at all;
        uhid's hangs under the uhid misc device, a class device) ends at one
        of a class, which sysfs puts under devices/virtual. The compositor's
        rule (session.c, WINDOW_EVENT_VIRTUAL), asked of the kernel's own
        devices rather than of a sysfs link. A program writes a uinput or
        uhid device's bus, vendor, name and phys, so none of those is asked.
*/
static bool rules_device_physical(struct input_dev *dev)
{
        struct device *at = &dev->dev;

        while (at->parent)
                at = at->parent;
        return at != &dev->dev && !at->class;
}

/*
        One input event, from bind_filter, in the input core, under the
        device's event lock with interrupts off. Answers whether a rule took
        it, so no reader ever sees it; a key taken on its way down is taken on
        its repeats and its way up as well. A device that is not the
        machine's own is heard by no rule: its keys fire none, its switches
        write no state, and nothing of it is taken (the origin model; a rule
        cannot tell a program's power key from the person's, so a program's
        is never one).
*/
static bool rules_input(struct bind_handle *bind, unsigned int type, unsigned int code, int value)
{
        p64 started, when;
        struct rover_event event;
        bool taken = false;
        p16 spark;

        if (likely(type != EV_KEY && type != EV_SW) || !rules_map || bind->rover_virtual)
                return false;
        started = ktime_get_ns();
        when = ktime_to_ns(input_get_timestamp(bind->handle.dev)[INPUT_CLK_MONO]);
        if (!when || when > started)
                when = started;
        if (type == EV_SW)
        {
                rules_switched(code, value, when, started);
                return false;
        }
        if (code >= KEY_CNT)
                return false;
        if (value == 2)
                return test_bit(code, bind->rover_taken);
        if (code >= BTN_MISC && code < KEY_OK)
                taken = rules_button(code, value, when, started);
        else
        {
                p32 mods = rules_chord_mods();

                rules_mods(bind, code, value);
                spark = value == 1 ? rules_spark_key[code] : 0;
                if (spark == SPARK_BIND_CTRL_ALT_DELETE &&
                    (mods & (ROVER_CHORD_CTRL | ROVER_CHORD_ALT)) != (ROVER_CHORD_CTRL | ROVER_CHORD_ALT))
                        spark = 0;
                //      A row with a hold (a phone's or tablet's power key) decides its own press: a tap is its line, the
                //      screen out or lit, and a hold its hold event, the power window. The rules never hear that press as a
                //      stop key, so key power's poweroff is never a phone's tap on its key to light a dark screen.
                if (spark && READ_ONCE(bind_table[spark - 1].hold_event))
                        spark = 0;
                if (spark && rules_wanted(spark) && !rules_floor_owed(spark, started))
                {
                        rules_event_init(&event, spark, when);
                        if (rules_fire(&event, null, 0, started))
                        {
                                rules_floor_taken(spark, started);
                                taken = true;
                        }
                }
                if (rules_wanted(value ? RULES_KEY_DOWN : RULES_KEY_UP))
                {
                        rules_event_init(&event, value ? RULES_KEY_DOWN : RULES_KEY_UP, when);
                        rules_number(&event, 0, (b64)(value ? mods : rules_chord_mods()) << 16 | code);
                        //      The stop keys keep their floor: key down power cannot take what key power may not.
                        if (rules_fire(&event, null, 0, started) && !rules_stop_press(code, mods))
                                taken = true;
                }
        }
        //      A press and its release are taken together: a release is taken when its press was, and only then,
        //      whatever a rule on the release said, so no reader is ever left holding a key, a button or a finger.
        if (value == 1)
                __assign_bit(code, bind->rover_taken, taken);
        else if (value == 0)
        {
                taken = test_bit(code, bind->rover_taken);
                if (taken)
                        __clear_bit(code, bind->rover_taken);
        }
        if (taken)
        {
                unsigned long flags;

                raw_spin_lock_irqsave(&rules_lock, flags);
                rules_count.taken++;
                raw_spin_unlock_irqrestore(&rules_lock, flags);
        }
        return taken;
}

//      A device's kind, as input added says it: what its bits make it.
static p8 rules_input_kind(struct input_dev *dev)
{
        if (test_bit(EV_ABS, dev->evbit) && test_bit(BTN_TOUCH, dev->keybit) && test_bit(INPUT_PROP_DIRECT, dev->propbit))
                return 3; // touchscreen
        if (test_bit(BTN_TOOL_PEN, dev->keybit))
                return 5; // tablet
        if (test_bit(BTN_TOOL_FINGER, dev->keybit) && test_bit(INPUT_PROP_POINTER, dev->propbit))
                return 2; // touchpad
        if (test_bit(BTN_SOUTH, dev->keybit) || test_bit(BTN_JOYSTICK, dev->keybit))
                return 4; // pad
        if (test_bit(EV_REL, dev->evbit) && test_bit(BTN_LEFT, dev->keybit))
                return 1; // mouse
        if (test_bit(KEY_A, dev->keybit) || test_bit(KEY_ENTER, dev->keybit))
                return 0; // keyboard
        if (test_bit(EV_SW, dev->evbit))
                return 6; // switch
        return 7;
}

/*
        A device the input core connected or let go, from bind_connect and
        bind_disconnect. A new device's switches are read into the page, so
        a lid closed at boot reads closed before it ever moves.
*/
static void rules_device(struct bind_handle *bind, bool added)
{
        struct input_dev *dev = bind->handle.dev;
        char word[RULES_WORD_ROOM];
        struct rover_event event;
        struct rules_change sets[RULES_SETS];
        positive count = 0;

        //      A program's device is no rule's: not even its coming and going, whose name it chose.
        if (!rules_map || bind->rover_virtual)
                return;
        if (!added)
        {
                for (positive at = 0; at < KEY_CNT; at++)
                        if (rules_mod_bit[at])
                                rules_mods(bind, (unsigned int)at, 0);
        }
        else if (test_bit(EV_SW, dev->evbit))
                for (positive at = 0; at < array_count(rules_switch) && count < RULES_SETS; at++)
                        if (test_bit(rules_switch[at].code, dev->swbit))
                        {
                                sets[count].which = rules_switch[at].state;
                                sets[count].value = !!test_bit(rules_switch[at].code, dev->sw);
                                count++;
                        }
        rules_event_init(&event, added ? RULES_INPUT_ADDED : RULES_INPUT_REMOVED, 0);
        rules_number(&event, 0, rules_input_kind(dev));
        rules_word(&event, 1, dev->name, word);
        rules_fire(&event, sets, count, event.when);
}

// ---- the start: why the machine was switched on -----------------------------------

/*
        Why the machine started, as its power hardware latched it. A Qualcomm
        PMIC's power-on block (qcom,pm8916-pon, pm8941-pon and pm8998-pon, the
        PON of the phones from the msm8916 to the sm8250) keeps the reason for
        the last power-on in PON_REASON1, its base + 0x08, and a warm reset's in
        WARM_RESET_REASON1, base + 0x0a, until the next: the power key (KPDPWR,
        bit 7), a charger (CBLPWR bit 6, USB_CHG bit 4, DC_CHG bit 3), the
        RTC's alarm (bit 2), the return of a lost supply (SMPL, bit 1) or a
        reset (PS_HOLD's hard reset, bit 0, which a reboot is). A reset wins,
        then the key, then the alarm, so a start is a charger's only when a
        charger alone made it.

        A machine a charger started only charges: with a cable in, the PMIC
        switches a phone that was powered off on again, so one that came up in
        full there never stayed off. It brings up only what charging and its
        screen need (the runner holds the rest back, machine.h's
        machine_charging_only), it is powered off when the charger is taken
        away (rules_charge_watch), and a hold of its power key starts it again
        in full (rules_charge_hold): a reboot, whose start is a reset's.

        moonwater.start=key|charger|reset|alarm|other on the kernel's command
        line says it in place of the hardware. /sys/module/moonwater/parameters/start
        answers it: unknown while the PMIC has not come up, other on a machine
        with no such block, where nothing here changes anything.
*/
enum { RULES_START_UNKNOWN, RULES_START_KEY, RULES_START_CHARGER, RULES_START_RESET, RULES_START_ALARM, RULES_START_OTHER };

static const char *const rules_start_names[] = {"unknown", "key", "charger", "reset", "alarm", "other"};

#define RULES_PON_REASON 0x08u // PON_REASON1, from the block's base
#define RULES_PON_WARM 0x0au   // WARM_RESET_REASON1
#define RULES_PON_RESET 0x01u
#define RULES_PON_ALARM 0x04u
#define RULES_PON_CHARGER 0x58u // DC_CHG, USB_CHG and CBLPWR
#define RULES_PON_KEY 0x80u

static int rules_start_why; // RULES_START_*: unknown until the PMIC answers once, or the command line said
static DEFINE_MUTEX(rules_start_lock);
#if IS_REACHABLE(CONFIG_POWER_SUPPLY)
static struct work_struct rules_charge_look; // the supplies read again once a charger's start is known (rules_charge_watch)
#endif

static int rules_start_pmic(void)
{
#if IS_ENABLED(CONFIG_OF) && IS_ENABLED(CONFIG_REGMAP)
        static const char *const blocks[] = {"qcom,pm8998-pon", "qcom,pm8941-pon", "qcom,pm8916-pon"};
        struct device_node *node = null;
        struct platform_device *device;
        struct regmap *map;
        unsigned int reason = 0, warm = 0;
        u32 base = 0;
        int named;

        for (positive at = 0; at < array_count(blocks) && !node; at++)
                node = of_find_compatible_node(null, null, blocks[at]);
        if (!node)
                return RULES_START_OTHER;
        if (!of_device_is_available(node))
        {
                of_node_put(node);
                return RULES_START_OTHER;
        }
        named = of_property_read_u32(node, "reg", &base);
        device = of_find_device_by_node(node);
        of_node_put(node);
        if (named)
        {
                if (device)
                        put_device(&device->dev);
                return RULES_START_OTHER;
        }
        //      The block's registers are its PMIC's, the regmap of the device it hangs from; neither is there before they probe.
        if (!device)
                return RULES_START_UNKNOWN;
        map = device->dev.parent ? dev_get_regmap(device->dev.parent, null) : null;
        put_device(&device->dev);
        if (!map || regmap_read(map, base + RULES_PON_REASON, &reason) || regmap_read(map, base + RULES_PON_WARM, &warm))
                return RULES_START_UNKNOWN;
        pr_info("[moonwater] power-on reason 0x%02x, warm reset reason 0x%02x\n", reason & 0xff, warm & 0xff);
        return warm || (reason & RULES_PON_RESET) ? RULES_START_RESET
               : reason & RULES_PON_KEY           ? RULES_START_KEY
               : reason & RULES_PON_ALARM         ? RULES_START_ALARM
               : reason & RULES_PON_CHARGER       ? RULES_START_CHARGER
                                                  : RULES_START_OTHER;
#else
        return RULES_START_OTHER;
#endif
}

//      Why the machine started, read from the PMIC until it answers once. Process context: the PMIC's bus sleeps.
static int rules_started_by(void)
{
        int why;

        mutex_lock(&rules_start_lock);
        if (!rules_start_why)
        {
                rules_start_why = rules_start_pmic();
                if (rules_start_why == RULES_START_CHARGER)
                {
                        pr_info("[moonwater] started by a charger: the machine only charges until the power key is held\n");
#if IS_REACHABLE(CONFIG_POWER_SUPPLY)
                        //      The supplies read before this was known did not count the charger as seen: read again.
                        if (rules_started)
                                schedule_work(&rules_charge_look);
#endif
                }
                else if (rules_start_why)
                        pr_info("[moonwater] started by: %s\n", rules_start_names[rules_start_why]);
        }
        why = rules_start_why;
        mutex_unlock(&rules_start_lock);
        return why;
}

/*
        The power key held on a machine that only charges: it starts again in
        full, by the orderly reboot a rule's reboot takes. True when it was
        that, and the hold's own line is not run.
*/
static bool rules_charge_hold(void)
{
        unsigned long flags;

        if (!rules_started || rules_started_by() != RULES_START_CHARGER)
                return false;
        pr_info("[moonwater] the power key held on a machine that only charges: it starts again in full\n");
        raw_spin_lock_irqsave(&rules_lock, flags);
        rules_stop_locked(rules_prim[RP_REBOOT], "power hold");
        raw_spin_unlock_irqrestore(&rules_lock, flags);
        irq_work_queue(&rules_irq);
        return true;
}

static int rules_start_param_set(const char *value, const struct kernel_param *kp)
{
        (void)kp;
        for (positive at = RULES_START_KEY; at < array_count(rules_start_names); at++)
                if (sysfs_streq(value, rules_start_names[at]))
                {
                        WRITE_ONCE(rules_start_why, (int)at);
                        return 0;
                }
        return -EINVAL;
}

static int rules_start_param_get(char *buffer, const struct kernel_param *kp)
{
        (void)kp;
        return sysfs_emit(buffer, "%s\n", rules_start_names[rules_started_by()]);
}

static const struct kernel_param_ops rules_start_ops = {
        .set = rules_start_param_set, .get = rules_start_param_get,
};

#undef MODULE_PARAM_PREFIX
#define MODULE_PARAM_PREFIX "moonwater."
module_param_cb(start, &rules_start_ops, null, 0444);

// ---- power ----------------------------------------------------------------------

#if IS_REACHABLE(CONFIG_POWER_SUPPLY)
struct rules_power_seen
{
        bool mains, battery;
        b32 percent, status;
        b32 known, level; // the capacity was read; the capacity level is Critical
        b32 credible;     // the voltage is in the lowest share of the design window: a capacity the cell's voltage backs
};

#define RULES_POWER_CHARGING 1 // seen.status of a battery that is charging (the order rules_power_each maps)
#define RULES_POWER_FLOOR_SHARE 8 // the share of its design window, from the minimum voltage up, that a critical reading may sit in

/*
        A critical power-off needs a gauge behind the capacity. A driver with no real gauge (a charger alone, a capacity that is
        stuck at 0, a capacity with no voltage) says nothing the voltage backs, and the voltage of a cell that really is at 3 percent
        sits at the bottom of its design window. So the voltage must be readable and at or under the floor: the minimum design
        voltage, with the lowest share of the window above it. Without a design minimum no reading is credible. Nor is one under
        the minimum by more than the whole window (an eighth of the minimum with no maximum): no cell runs a machine there, and a
        gauge whose converter has stopped, or never started, reads near zero.
*/
static b32 rules_power_credible(struct power_supply *psy)
{
        union power_supply_propval now, least, most;
        int span = 0;

        if (power_supply_get_property(psy, POWER_SUPPLY_PROP_VOLTAGE_NOW, &now) || now.intval <= 0)
                return false;
        if (power_supply_get_property(psy, POWER_SUPPLY_PROP_VOLTAGE_MIN_DESIGN, &least) || least.intval <= 0)
                return false;
        if (!power_supply_get_property(psy, POWER_SUPPLY_PROP_VOLTAGE_MAX_DESIGN, &most) && most.intval > least.intval)
                span = most.intval - least.intval;
        if (now.intval < least.intval - (span && span < least.intval ? span : least.intval / RULES_POWER_FLOOR_SHARE))
                return false;
        return now.intval <= least.intval + span / RULES_POWER_FLOOR_SHARE;
}

/*
        A bay with no battery in it reports present 0, and its capacity is no
        reading: it must never arm the power-off. A supply that cannot say is
        taken as present.
*/
static b32 rules_power_present(struct power_supply *psy)
{
        union power_supply_propval value;

        return power_supply_get_property(psy, POWER_SUPPLY_PROP_PRESENT, &value) || value.intval;
}

static int rules_power_each(struct power_supply *psy, void *data)
{
        struct rules_power_seen *seen = data;
        union power_supply_propval value;

        if (psy->desc->type == POWER_SUPPLY_TYPE_BATTERY)
        {
                if (!power_supply_get_property(psy, POWER_SUPPLY_PROP_SCOPE, &value) &&
                    value.intval == POWER_SUPPLY_SCOPE_DEVICE)
                        return 0;
                if (!seen->battery)
                {
                        seen->battery = true;
                        //      A capacity of -1 is no reading: it is not known, where 0 is a battery that reads empty.
                        if (!power_supply_get_property(psy, POWER_SUPPLY_PROP_CAPACITY, &value) && value.intval >= 0)
                                seen->percent = value.intval > 100 ? 10000 : value.intval * 100, seen->known = rules_power_present(psy);
                        if (!power_supply_get_property(psy, POWER_SUPPLY_PROP_CAPACITY_LEVEL, &value))
                                seen->level = value.intval == POWER_SUPPLY_CAPACITY_LEVEL_CRITICAL;
                        seen->credible = rules_power_credible(psy);
                        if (!power_supply_get_property(psy, POWER_SUPPLY_PROP_STATUS, &value))
                        {
                                //      The kernel's order is unknown, charging, discharging, not charging, full.
                                static const b32 ours[] = {0, 1, 2, 4, 3};

                                seen->status = (unsigned int)value.intval < array_count(ours) ? ours[value.intval] : 0;
                        }
                }
                return 0;
        }
        if (!power_supply_get_property(psy, POWER_SUPPLY_PROP_ONLINE, &value) && value.intval)
                seen->mains = true;
        return 0;
}

//      Every supply read again at the notifier, which a supply's change work calls: no polling.
/*
        Two supplies' change works can run at once on the system workqueue, and
        each reads every supply and compares with the page: one at a time, so
        a change is said once and its event is not lost between them. A
        sleeping lock: the power supply notifier is a blocking chain, called
        from the supply's work with no lock of its held (and the start's read
        is process context too).
*/
static DEFINE_MUTEX(rules_power_lock);

/*
        A battery that is discharging and critical (3 percent, or the kernel's
        capacity level Critical, whichever comes first) and whose voltage backs
        it (rules_power_credible) is powered off after RULES_BATTERY_GRACE, by
        the same orderly stop a key's poweroff takes.
        The read that sees it arms the timer; the read that sees a charger, or
        a level that is no longer critical, cancels it. When the timer fires it
        stops the machine only if it is still armed, under the same lock, so a
        charger that came back in time is never powered off on.
*/
#define RULES_BATTERY_GRACE (30 * HZ)
#define RULES_BATTERY_LOOKS 6      // the grace's reads of the supplies, evenly apart: every one must be critical
#define RULES_BATTERY_CRITICAL 300 // hundredths of a percent: 3 percent
static struct delayed_work rules_battery_work;
static b32 rules_battery_armed;    // guarded by rules_power_lock
static b32 rules_battery_looked;   // the grace's reads so far that were critical, guarded by rules_power_lock

/* The critical test over one read of the supplies: a battery, its capacity read and backed by its voltage, not charging, and no mains. */
static b32 rules_battery_critical(const struct rules_power_seen *seen)
{
        return seen->battery && seen->known && seen->credible && !seen->mains && seen->status != RULES_POWER_CHARGING &&
               (seen->percent <= RULES_BATTERY_CRITICAL || seen->level);
}

/*
        The grace reads the supplies again RULES_BATTERY_LOOKS times, evenly
        apart, and the power-off is taken only when every read was critical:
        one read that is not (a charger, a voltage that came back up, a gauge
        that read nothing) ends it. A charger with no driver raises no change
        to watch, so the read the timer was armed by is not enough; a cell
        that started to charge has a voltage the test refuses, and a gauge
        that reads garbage now and then never reads it the whole grace.
*/
static void rules_battery_expire(struct work_struct *work)
{
        struct rules_power_seen seen = {0};
        unsigned long flags;
        b32 critical;

        (void)work;
        mutex_lock(&rules_power_lock);
        if (rules_battery_armed)
        {
                power_supply_for_each_psy(&seen, rules_power_each);
                critical = rules_battery_critical(&seen);
                if (critical && ++rules_battery_looked < RULES_BATTERY_LOOKS)
                        schedule_delayed_work(&rules_battery_work, RULES_BATTERY_GRACE / RULES_BATTERY_LOOKS);
                else if (critical)
                {
                        rules_battery_armed = false;
                        raw_spin_lock_irqsave(&rules_lock, flags);
                        rules_stop_locked(rules_prim[RP_POWEROFF], "battery");
                        raw_spin_unlock_irqrestore(&rules_lock, flags);
                        irq_work_queue(&rules_irq);
                }
                else
                {
                        rules_battery_armed = false;
                        pr_info("[rover] battery no longer critical within the grace: the power-off is cancelled\n");
                }
        }
        mutex_unlock(&rules_power_lock);
}

static void rules_battery_watch(const struct rules_power_seen *seen)
{
        b32 critical = rules_battery_critical(seen);

        if (critical && !rules_battery_armed)
        {
                rules_battery_armed = true;
                rules_battery_looked = 0;
                pr_warn("[rover] battery critical: powering off in %u s unless it is charged\n", RULES_BATTERY_GRACE / HZ);
                schedule_delayed_work(&rules_battery_work, RULES_BATTERY_GRACE / RULES_BATTERY_LOOKS);
        }
        else if (!critical && rules_battery_armed)
        {
                rules_battery_armed = false;
                cancel_delayed_work(&rules_battery_work);
                pr_info("[rover] battery no longer critical: the power-off is cancelled\n");
        }
}

/*
        A machine that only charges (a charger started it) is powered off when
        its charger is taken away: when no supply is online any more after one
        was, read again RULES_CHARGE_GONE later, so a cable that bounces, or a
        port that changes its role, keeps it. Before a supply has been seen
        online none is waited for: a charger's driver that probes after the
        battery's is no charger taken away.
*/
#define RULES_CHARGE_GONE (3 * HZ)
static struct delayed_work rules_charge_work;
static b32 rules_charge_seen; // a supply was online since the start, guarded by rules_power_lock

static void rules_charge_expire(struct work_struct *work)
{
        struct rules_power_seen seen = {0};
        unsigned long flags;

        (void)work;
        mutex_lock(&rules_power_lock);
        power_supply_for_each_psy(&seen, rules_power_each);
        if (rules_charge_seen && !seen.mains)
        {
                pr_info("[moonwater] the charger was taken from a machine that only charges: it powers off\n");
                raw_spin_lock_irqsave(&rules_lock, flags);
                rules_stop_locked(rules_prim[RP_POWEROFF], "charger");
                raw_spin_unlock_irqrestore(&rules_lock, flags);
                irq_work_queue(&rules_irq);
        }
        mutex_unlock(&rules_power_lock);
}

static void rules_power_read(void);

static void rules_charge_look_run(struct work_struct *work)
{
        (void)work;
        rules_power_read();
}

static void rules_charge_watch(const struct rules_power_seen *seen)
{
        if (rules_started_by() != RULES_START_CHARGER)
                return;
        if (seen->mains)
        {
                rules_charge_seen = true;
                cancel_delayed_work(&rules_charge_work);
        }
        else if (rules_charge_seen)
                schedule_delayed_work(&rules_charge_work, RULES_CHARGE_GONE);
}

static void rules_power_read_locked(void);

static void rules_power_read(void)
{
        mutex_lock(&rules_power_lock);
        rules_power_read_locked();
        mutex_unlock(&rules_power_lock);
}

static void rules_power_read_locked(void)
{
        struct rules_power_seen seen = {0};
        struct rules_change sets[3];
        struct rover_event event;
        b32 source, before_source = rules_state(RS_SOURCE), before_percent = rules_state(RS_PERCENT),
                    before_status = rules_state(RS_BATTERY);

        power_supply_for_each_psy(&seen, rules_power_each);
        rules_battery_watch(&seen);
        rules_charge_watch(&seen);
        source = seen.battery && !seen.mains ? 1 : 0;
        sets[0] = (struct rules_change){RS_SOURCE, source};
        sets[1] = (struct rules_change){RS_PERCENT, seen.percent};
        sets[2] = (struct rules_change){RS_BATTERY, seen.status};
        if (source != before_source)
        {
                rules_event_init(&event, source ? RULES_POWER_BATTERY : RULES_POWER_AC, 0);
                rules_fire(&event, sets, 3, event.when);
        }
        if (seen.battery && (seen.percent != before_percent || seen.status != before_status))
        {
                rules_event_init(&event, RULES_BATTERY, 0);
                rules_number(&event, 0, seen.percent);
                rules_number(&event, 1, seen.status);
                rules_fire(&event, sets, 3, event.when);
        }
        else if (source == before_source)
        {
                rules_event_init(&event, 0, 0);
                rules_fire(&event, sets, 3, event.when);
        }
}

static int rules_power_notify(struct notifier_block *nb, unsigned long what, void *data)
{
        (void)nb;
        (void)data;
        if (what == PSY_EVENT_PROP_CHANGED)
                rules_power_read();
        return NOTIFY_OK;
}

static struct notifier_block rules_power_nb = {.notifier_call = rules_power_notify};
#endif

// ---- USB --------------------------------------------------------------------------

#if IS_REACHABLE(CONFIG_USB)
//      USB's notifier is a blocking chain, which two hubs can be in at once: the count is atomic.
static atomic_t rules_usb_devices;

//      The class: the device's, or its first interface's when the device leaves it to them.
static b64 rules_usb_class(struct usb_device *udev)
{
        static const struct { u8 code, id; } usb_classes[] = {
                {USB_CLASS_AUDIO, 1}, {USB_CLASS_COMM, 2}, {USB_CLASS_HID, 3},
                {USB_CLASS_STILL_IMAGE, 4}, {USB_CLASS_PRINTER, 5}, {USB_CLASS_MASS_STORAGE, 6},
                {USB_CLASS_HUB, 7}, {USB_CLASS_CDC_DATA, 8}, {USB_CLASS_CSCID, 9},
                {USB_CLASS_VIDEO, 10}, {USB_CLASS_WIRELESS_CONTROLLER, 11}, {USB_CLASS_VENDOR_SPEC, 12},
        };
        u8 code = udev->descriptor.bDeviceClass;

        if (!code && udev->actconfig && udev->actconfig->desc.bNumInterfaces && udev->actconfig->interface[0] &&
            udev->actconfig->interface[0]->cur_altsetting)
                code = udev->actconfig->interface[0]->cur_altsetting->desc.bInterfaceClass;
        for (positive at = 0; at < array_count(usb_classes); at++)
                if (usb_classes[at].code == code)
                        return usb_classes[at].id;
        return 0;
}

static int rules_usb_notify(struct notifier_block *nb, unsigned long what, void *data)
{
        struct usb_device *udev = data;
        char word[RULES_WORD_ROOM];
        struct rover_event event;
        struct rules_change set;
        bool added = what == USB_DEVICE_ADD;

        (void)nb;
        if ((what != USB_DEVICE_ADD && what != USB_DEVICE_REMOVE) || !udev || !udev->parent)
                return NOTIFY_OK;
        {
                b32 now = added ? atomic_fetch_add(1, &rules_usb_devices) + 1
                                : atomic_fetch_add_unless(&rules_usb_devices, -1, 0) - 1;

                set = (struct rules_change){RS_USB, now < 0 ? 0 : now > 255 ? 255 : now};
        }
        rules_event_init(&event, added ? RULES_USB_ADDED : RULES_USB_REMOVED, 0);
        rules_number(&event, 0, rules_usb_class(udev));
        rules_number(&event, 1, le16_to_cpu(udev->descriptor.idVendor));
        rules_number(&event, 2, le16_to_cpu(udev->descriptor.idProduct));
        rules_word(&event, 3, dev_name(&udev->dev), word);
        rules_fire(&event, &set, 1, event.when);
        return NOTIFY_OK;
}

static struct notifier_block rules_usb_nb = {.notifier_call = rules_usb_notify};
#endif

// ---- links ---------------------------------------------------------------------------

//      Which links had a carrier, by ifindex, the first 256 of them; the notifier is called under RTNL, which
//      serialises every change of these two.
static DECLARE_BITMAP(rules_link_up, 256);
static p32 rules_links;

static int rules_link_notify(struct notifier_block *nb, unsigned long what, void *data)
{
        struct net_device *dev = netdev_notifier_info_to_dev(data);
        char word[RULES_WORD_ROOM];
        struct rover_event event;
        struct rules_change set;
        bool up, was;

        (void)nb;
        if (what != NETDEV_CHANGE && what != NETDEV_UP && what != NETDEV_DOWN && what != NETDEV_UNREGISTER)
                return NOTIFY_DONE;
        if (!net_eq(dev_net(dev), &init_net) || (dev->flags & IFF_LOOPBACK) || dev->ifindex <= 0 ||
            dev->ifindex >= 256)
                return NOTIFY_DONE;
        up = what != NETDEV_UNREGISTER && what != NETDEV_DOWN && netif_running(dev) && netif_carrier_ok(dev);
        was = test_bit(dev->ifindex, rules_link_up);
        if (up == was)
                return NOTIFY_DONE;
        if (up)
        {
                __set_bit(dev->ifindex, rules_link_up);
                rules_links++;
        }
        else
        {
                __clear_bit(dev->ifindex, rules_link_up);
                rules_links--;
        }
        set = (struct rules_change){RS_LINKS, (b32)rules_links};
        rules_event_init(&event, up ? RULES_LINK_UP : RULES_LINK_DOWN, 0);
        rules_word(&event, 0, dev->name, word);
        rules_fire(&event, &set, 1, event.when);
        return NOTIFY_DONE;
}

static struct notifier_block rules_link_nb = {.notifier_call = rules_link_notify};

// ---- displays ------------------------------------------------------------------------

//      From Canvas's DRM client hotplug: the counts after it, and one connector that came or went.
void moonwater_rules_display(unsigned int count, unsigned int external, const char *connector, _Bool connected)
{
        char word[RULES_WORD_ROOM];
        struct rover_event event;
        struct rules_change sets[2] = {{RS_DISPLAYS, (b32)(count > 16 ? 16 : count)},
                                       {RS_EXTERNAL, (b32)(external > 16 ? 16 : external)}};

        rules_event_init(&event, connector ? (connected ? RULES_DISPLAY_CONNECTED : RULES_DISPLAY_DISCONNECTED) : 0, 0);
        if (connector)
                rules_word(&event, 0, connector, word);
        rules_fire(&event, sets, 2, event.when);
}

// ---- sleep and wake ---------------------------------------------------------------------

#ifdef CONFIG_PM
static int rules_pm_notify(struct notifier_block *nb, unsigned long what, void *data)
{
        struct rover_event event;

        (void)nb;
        (void)data;
        if (what != PM_SUSPEND_PREPARE && what != PM_POST_SUSPEND)
                return NOTIFY_DONE;
        rules_event_init(&event, what == PM_SUSPEND_PREPARE ? RULES_SLEEP : SPARK_BIND_RESUME, 0);
        rules_fire(&event, null, 0, event.when);
        return NOTIFY_OK;
}

static struct notifier_block rules_pm_nb = {.notifier_call = rules_pm_notify};
#endif

// ---- the load ------------------------------------------------------------------------------

static void rules_free(struct rules_live *live)
{
        if (!live)
                return;
        kvfree(live->runs);
        kvfree(live->bytes);
        kfree(live);
}

static void rules_free_rcu(struct rcu_head *head)
{
        rules_free(container_of(head, struct rules_live, rcu));
}

/*
        A table in: copied, checked whole, its runs made, and swapped in
        under the lock. A refused table is answered with the reason and the
        rule, and the one before it stays. Loading is every state changing
        at once, so the when rules that already hold fire now.
*/
static long rules_load(struct file *file, struct rover_control *request)
{
        struct rules_live *live, *before;
        struct rover_refusal why;
        unsigned long flags;
        bool posted = false, queued = false;
        p32 table_id, rule_count, kernel_rules;

        if (!request->length || request->length > ROVER_TABLE_MOST)
                return -EINVAL;
        live = kzalloc(sizeof(*live), GFP_KERNEL);
        if (!live)
                return -ENOMEM;
        live->bytes = kvmalloc(request->length, GFP_KERNEL);
        if (!live->bytes)
        {
                rules_free(live);
                return -ENOMEM;
        }
        if (copy_from_user(live->bytes, u64_to_user_ptr(request->address), request->length))
        {
                rules_free(live);
                return -EFAULT;
        }
        live->size = request->length;
        if (!rover_check(live->bytes, live->size, &live->view, &why))
        {
                strscpy(request->why, why.why, sizeof(request->why));
                request->rule = why.rule;
                rules_free(live);
                return -EINVAL;
        }
        for (positive at = 0; at < live->view.head->actions; at++)
        {
                const struct rover_action *action = live->view.action + at;

                if (action->kind == ROVER_DO && action->runs == ROVER_KERNEL &&
                    (action->id == rules_prim[RP_POWEROFF] ||
                     action->id == rules_prim[RP_REBOOT] ||
                     action->id == rules_prim[RP_SUSPEND]) &&
                    !spark_file_capable(file, CAP_SYS_BOOT))
                {
                        rules_free(live);
                        return -EPERM;
                }
        }
        //      Never a table partly inert: whatever can fire on one event fits what one event is answered.
        {
                p32 event = 0;
                const char *unfit = rover_kernel_fits(&live->view, &event);

                if (unfit)
                {
                        snprintf(request->why, sizeof(request->why), "%s (event %u)", unfit, event);
                        rules_free(live);
                        return -EINVAL;
                }
        }
        live->runs = kvcalloc(live->view.head->rules ? live->view.head->rules : 1, sizeof(struct rover_run),
                              GFP_KERNEL);
        if (!live->runs)
        {
                rules_free(live);
                return -ENOMEM;
        }
        for (positive at = 0; at < live->view.head->rules; at++)
        {
                const struct rover_rule *rule = live->view.rule + at;
                p64 *set = rule->place == ROVER_KERNEL ? live->kernel : rule->place == ROVER_RUNNER ? live->runner : null;

                if (rule->place == ROVER_KERNEL)
                        live->kernel_rules++;
                if (rule->place == ROVER_RUNNER && (rule->flags & ROVER_RULE_WHEN))
                        live->runner_reads |= rule->reads;
                if (set && rule->event)
                {
                        const struct rover_event_row *ev = rover_event_find(rule->event);

                        if (ev && ev->source == ROVER_KERNEL)
                                set[rule->event >> 6] |= 1ull << (rule->event & 63);
                }
        }

        mutex_lock(&rules_load_lock);
        live->table = ++rules_loads;
        table_id = live->table;
        rule_count = live->view.head->rules;
        kernel_rules = live->kernel_rules;
        raw_spin_lock_irqsave(&rules_lock, flags);
        before = rcu_dereference_protected(rules_now, lockdep_is_held(&rules_load_lock));
        rcu_assign_pointer(rules_now, live);
        rules_edges_locked(live, ~0ull, ktime_get_ns(), &posted, &queued);
        raw_spin_unlock_irqrestore(&rules_lock, flags);
        mutex_unlock(&rules_load_lock);
        rules_after(posted, queued);
        if (before)
                call_rcu(&before->rcu, rules_free_rcu);
        request->table = table_id;
        request->rules = rule_count;
        request->kernel_rules = kernel_rules;
        pr_info("[rover] table %u loaded: %u rules, %u of them the kernel's\n", table_id, rule_count,
                kernel_rules);
        return 0;
}

static long rules_unload(void)
{
        struct rules_live *before;
        unsigned long flags;

        mutex_lock(&rules_load_lock);
        raw_spin_lock_irqsave(&rules_lock, flags);
        before = rcu_dereference_protected(rules_now, lockdep_is_held(&rules_load_lock));
        RCU_INIT_POINTER(rules_now, null);
        raw_spin_unlock_irqrestore(&rules_lock, flags);
        mutex_unlock(&rules_load_lock);
        if (before)
                call_rcu(&before->rcu, rules_free_rcu);
        return 0;
}

static void rules_status(struct rover_control *request)
{
        struct rules_live *live;
        unsigned long flags;

        raw_spin_lock_irqsave(&rules_lock, flags);
        live = rcu_dereference_check(rules_now, lockdep_is_held(&rules_lock));
        request->table = live ? live->table : 0;
        request->rules = live ? live->view.head->rules : 0;
        request->kernel_rules = live ? live->kernel_rules : 0;
        request->events = rules_count.events;
        request->hits = rules_count.hits;
        request->taken = rules_count.taken;
        request->floor = rules_count.floor;
        request->queued = rules_count.queued;
        request->lost = rules_count.lost;
        request->posted = rules_count.posted;
        request->decide_ns = rules_count.decide_ns;
        request->decide_worst = rules_count.decide_worst;
        request->decide_count = rules_count.decide_count;
        request->hook_ns = rules_count.hook_ns;
        request->hook_worst = rules_count.hook_worst;
        request->hook_count = rules_count.hook_count;
        raw_spin_unlock_irqrestore(&rules_lock, flags);
}

//      DO: a userspace rule's kernel primitive, through the same queue a kernel rule's goes through.
static long rules_do_asked(struct file *file, struct rover_control *request)
{
        const struct rover_primitive_row *primitive = rover_primitive_find(request->primitive);
        struct rules_job *job;
        unsigned long flags;

        if (!primitive || primitive->runs != ROVER_KERNEL)
                return -EINVAL;
        if (primitive->klass == ROVER_DELIBERATE)
                return -EPERM;
        if ((request->primitive == rules_prim[RP_POWEROFF] ||
             request->primitive == rules_prim[RP_REBOOT] ||
             request->primitive == rules_prim[RP_SUSPEND]) &&
            !spark_file_capable(file, CAP_SYS_BOOT))
                return -EPERM;
        //      Held to the schema's range as a table's constant is by the loader: latency at most a day, a backlight
        //      0 to 100%, an enum one of its words.
        if (primitive->count && !rover_kind_is_word(rover_types[primitive->type[0]].kind) &&
            !rover_number_ok(primitive->type[0], request->number))
                return -ERANGE;
        raw_spin_lock_irqsave(&rules_lock, flags);
        if (request->primitive == rules_prim[RP_POWEROFF] || request->primitive == rules_prim[RP_REBOOT])
        {
                rules_stop_locked(request->primitive, "asked");
                rules_count.queued++;
                raw_spin_unlock_irqrestore(&rules_lock, flags);
                irq_work_queue(&rules_irq);
                return 0;
        }
        if (rules_job_head - rules_job_tail >= RULES_JOBS)
        {
                rules_count.lost++;
                raw_spin_unlock_irqrestore(&rules_lock, flags);
                return -EBUSY;
        }
        job = rules_jobs + (rules_job_head % RULES_JOBS);
        memory_zero(job, sizeof(*job));
        job->primitive = request->primitive;
        job->number = request->number;
        strscpy(job->name, "asked", sizeof(job->name));
        request->text[sizeof(request->text) - 1] = 0;
        strscpy(job->text, request->text, sizeof(job->text));
        rules_job_head++;
        rules_count.queued++;
        raw_spin_unlock_irqrestore(&rules_lock, flags);
        irq_work_queue(&rules_irq);
        return 0;
}

static long report_rover(struct file *file, struct rover_control __user *out)
{
        struct rover_control request;
        bool admin;
        long ret = 0;

        if (copy_from_user(&request, out, sizeof(request)))
                return -EFAULT;
        if (request.flags || request.op >= ROVER_OP_COUNT)
                return -EINVAL;
        admin = spark_file_capable(file, CAP_SYS_ADMIN);
        if (request.op != ROVER_OP_STATUS && !admin)
                return -EPERM;
        if (!rules_map)
                return -ENODEV;
        request.rule = ROVER_NO_RULE;
        request.why[0] = 0;
        switch (request.op)
        {
        case ROVER_OP_LOAD:
                ret = rules_load(file, &request);
                break;
        case ROVER_OP_UNLOAD:
                ret = rules_unload();
                break;
        case ROVER_OP_DO:
                ret = rules_do_asked(file, &request);
                break;
        }
        if (ret && ret != -EINVAL)
                return ret;
        rules_status(&request);
        //      The counts are root's: with a key rule loaded, events and hits are keystrokes counted, and the
        //      timings when they came. Anyone may ask which table is live and how many rules it has.
        if (!admin)
        {
                request.events = request.hits = request.taken = request.floor = request.queued = request.lost = 0;
                request.posted = request.decide_ns = request.decide_worst = request.decide_count = 0;
                request.hook_ns = request.hook_worst = request.hook_count = 0;
        }
        if (copy_to_user(out, &request, sizeof(request)))
                return -EFAULT;
        return ret;
}

// ---- the map, the poll and the read --------------------------------------------------------

/*
        /dev/spark mapped: the state page to anyone, read only; the ring to
        CAP_SYS_ADMIN. A map can never be made writable (VM_MAYWRITE is taken
        off), so userspace cannot write a state or a record.
*/
static int rules_mmap(struct file *file, struct vm_area_struct *vma)
{
        positive length = vma->vm_end - vma->vm_start;

        if (!rules_map)
                return -ENODEV;
        if (vma->vm_pgoff || length > PAGE_ALIGN(ROVER_MAP_BYTES))
                return -EINVAL;
        if (vma->vm_flags & (VM_WRITE | VM_EXEC))
                return -EPERM;
        if ((length > ROVER_MAP_RING || PAGE_SIZE > ROVER_MAP_RING) &&
            (!file_ns_capable(file, &init_user_ns, CAP_SYS_ADMIN) || !capable(CAP_SYS_ADMIN)))
                return -EPERM;
        vm_flags_clear(vma, VM_MAYWRITE | VM_MAYEXEC);
        return remap_vmalloc_range(vma, rules_map, 0);
}

//      Readable when the ring has a record past what this descriptor read last: the read answers the head.
static __poll_t rules_poll(struct file *file, p64 *seen, poll_table *wait)
{
        //      The ring's movement is root's as its records are (a key rule's ring moves at each key): a poll by
        //      anyone else never says readable, and its read is refused.
        poll_wait(file, &rules_wait, wait);
        if (!file_ns_capable(file, &init_user_ns, CAP_SYS_ADMIN) || !capable(CAP_SYS_ADMIN))
                return 0;
        return rules_head() != READ_ONCE(*seen) ? EPOLLIN | EPOLLRDNORM : 0;
}

static ssize_t rules_read(struct file *file, p64 *seen, char __user *into, size_t room)
{
        p64 head;

        if (room < sizeof(head))
                return -EINVAL;
        if (!file_ns_capable(file, &init_user_ns, CAP_SYS_ADMIN) || !capable(CAP_SYS_ADMIN))
                return -EPERM;
        if (!rules_map)
                return -ENODEV;
        for (;;)
        {
                head = rules_head();
                if (head != READ_ONCE(*seen))
                        break;
                if (file->f_flags & O_NONBLOCK)
                        return -EAGAIN;
                if (wait_event_interruptible(rules_wait, rules_head() != READ_ONCE(*seen)))
                        return -ERESTARTSYS;
        }
        WRITE_ONCE(*seen, head);
        if (copy_to_user(into, &head, sizeof(head)))
                return -EFAULT;
        return sizeof(head);
}

// ---- start and stop ---------------------------------------------------------------------------

static void rules_start(void)
{
        init_waitqueue_head(&rules_wait);
        init_irq_work(&rules_irq, rules_irq_run);
        INIT_WORK(&rules_work, rules_work_run);
        INIT_WORK(&rules_stop_work, rules_stop_run);
        INIT_DELAYED_WORK(&rules_stop_watchdog, rules_stop_force);
        INIT_DELAYED_WORK(&rules_battery_work, rules_battery_expire);
#if IS_REACHABLE(CONFIG_POWER_SUPPLY)
        INIT_DELAYED_WORK(&rules_charge_work, rules_charge_expire);
        INIT_WORK(&rules_charge_look, rules_charge_look_run);
#endif
        rules_states_find();
        rules_primitives_find();
        for (positive event = 1; event <= SPARK_BIND_EVENTS; event++)
                for (positive at = 0; at < BIND_CODES_PER; at++)
                        if (bind_spec[event - 1].code[at] && bind_spec[event - 1].code[at] < KEY_CNT)
                                rules_spark_key[bind_spec[event - 1].code[at]] = (u8)event;

        rules_map = vmalloc_user(ROVER_MAP_BYTES);
        if (!rules_map)
        {
                pr_alert("[rover] no memory for the state page and the ring; the kernel's rules are off\n");
                return;
        }
        rules_page = rules_map + ROVER_MAP_STATE;
        rules_ring = (struct rover_ring *)(rules_map + ROVER_MAP_RING);
        *(p32 *)rules_page = 1;
        rules_zone_locked();
        rules_boot_states();
        rules_ring->magic = ROVER_RING_MAGIC;
        rules_ring->slots = ROVER_RING_SLOTS;
        rules_ring->record = ROVER_RECORD_BYTES;
        rules_started = true;
        (void)rules_started_by(); // said in the log now when the PMIC is up already, else at the first read that finds it

#if IS_REACHABLE(CONFIG_POWER_SUPPLY)
        power_supply_reg_notifier(&rules_power_nb);
        rules_power_read();
#endif
#if IS_REACHABLE(CONFIG_USB)
        usb_register_notify(&rules_usb_nb);
#endif
        register_netdevice_notifier(&rules_link_nb);
#ifdef CONFIG_PM
        register_pm_notifier(&rules_pm_nb);
#endif
}

static void rules_stop(void)
{
        if (!rules_started)
                return;
#ifdef CONFIG_PM
        unregister_pm_notifier(&rules_pm_nb);
#endif
        unregister_netdevice_notifier(&rules_link_nb);
#if IS_REACHABLE(CONFIG_USB)
        usb_unregister_notify(&rules_usb_nb);
#endif
#if IS_REACHABLE(CONFIG_POWER_SUPPLY)
        power_supply_unreg_notifier(&rules_power_nb);
#endif
        rules_unload();
        irq_work_sync(&rules_irq);
        cancel_work_sync(&rules_work);
        cancel_work_sync(&rules_stop_work);
        cancel_delayed_work_sync(&rules_stop_watchdog);
        cancel_delayed_work_sync(&rules_battery_work);
#if IS_REACHABLE(CONFIG_POWER_SUPPLY)
        cancel_work_sync(&rules_charge_look);
        cancel_delayed_work_sync(&rules_charge_work);
#endif
        if (cpu_latency_qos_request_active(&rules_qos))
                cpu_latency_qos_remove_request(&rules_qos);
        rcu_barrier();
        vfree(rules_map);
        rules_map = null;
        rules_started = false;
}

#endif /* STANDARD_MODERN_C_KERNEL */

#endif /* MOONWATER_RULES_INCLUDED */
