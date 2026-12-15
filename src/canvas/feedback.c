/*
        The feedback a phone or a laptop gives a hand, each looked for where the kernel names it and absent where it is not, so a PC
        has nothing here to show or to drive:

        - Touch vibration: the vibration motor, an input node whose only kinds are force feedback (no key, no pointer, no axis, so a
          game pad with rumble is not it) and that takes a rumble or a periodic effect. Two effects are uploaded once per process,
          a short tick and a longer press, and each play is one write of an EV_FF event naming the effect.
        - The notification light: the LEDs named for a status or a notification (red:status, :notification) and the multicolor
          indicators (a multi_index file). Lit while the compositor says a notification waits and the screen is off.
        - The torch: the LED named for the torch or the flash (led:torch_0, :flash), which the quick settings switch on and off.

        The setting rows are SETTING_VIBRATE_PATH and SETTING_LIGHT_PATH (registry.c), so registry.c comes first in a translation unit.
        Included by the kit (ui.c) and the compositor (compositor.c); the syscalls are the ones those files already use.

        Dawn Larsson - Apache-2.0 license
        github.com/dawnlarsson/moonwater
*/
#ifndef MOONWATER_CANVAS_FEEDBACK
#define MOONWATER_CANVAS_FEEDBACK

#define FEEDBACK_INPUTS "/sys/class/input"
#define FEEDBACK_DEVICES "/dev/input/"
#define FEEDBACK_LEDS "/sys/class/leds"
#define FEEDBACK_NAME 64        // a device or LED directory name, NUL included
#define FEEDBACK_PATH 256       // a path under those folders, NUL included
#define FEEDBACK_WORD 32        // a sysfs word, NUL included

#define FEEDBACK_EV_KEY 0x01
#define FEEDBACK_EV_REL 0x02
#define FEEDBACK_EV_ABS 0x03
#define FEEDBACK_EV_FF 0x15
#define FEEDBACK_FF_RUMBLE 0x50
#define FEEDBACK_FF_PERIODIC 0x51
#define FEEDBACK_FF_SINE 0x5a      // the periodic waveform a motor takes when it has no rumble
#define FEEDBACK_EVIOCSFF 0x40304580u

// The setting the buzz reads is registry.c's row. The kit does not include the registry, so the same path is named here when the
// translation unit has none; the two strings must stay equal.
#ifndef SETTING_VIBRATE_PATH
#define SETTING_VIBRATE_PATH "/root/canvas.vibrate"
#endif

// struct ff_effect and struct input_event as the kernel has them on the 64-bit machines Canvas runs on.
typedef struct { p16 type; b16 id; p16 direction, trigger[2], replay[2], hole; p64 u[4]; } feedback_effect;
typedef struct { b64 seconds, microseconds; p16 type, code; b32 value; } feedback_event;

// The effects the motor's kind of rumble takes: a tick is a short buzz, a press a longer one.
#define FEEDBACK_TICK_MS 12
#define FEEDBACK_PRESS_MS 40
#define FEEDBACK_TICK_LEVEL 0x5000
#define FEEDBACK_PRESS_LEVEL 0x8000

enum feedback_feel
{
        FEEDBACK_TICK,
        FEEDBACK_PRESS
};

// The motor once found: fd is -1 while no motor is open, else the open node. Nothing is remembered about a search that found none,
// since a motor's driver can probe after the first look and the next feel looks again. The effects are the ids the kernel gave on
// upload, -1 for none; an effect the kernel refused is uploaded again on the next feel.
static struct feedback_motor
{
        bipolar fd;
        int tick, press;
        char node[FEEDBACK_NAME];
} feedback_motor = {-1, -1, -1, {0}};

static int feedback_light_lit = -1; // what the notification LEDs were last set to: -1 before any set

/* ---- what the kernel says ---- */

// A sysfs word of a file, its trailing blanks cut: its length, or -1 when the file is not there.
static bipolar feedback_text(const char address_to path, char address_to into, positive room)
{
        bipolar got = file_slurp_once_at(AT_FDCWD, (string_address)path, (p8 address_to)into, room);

        if (got < 0)
                return -1;
        while (got && (into[got - 1] == '\n' || into[got - 1] == ' ' || into[got - 1] == '\t'))
                into[--got] = 0;
        return got;
}

// The value of one hex digit, or -1 when it is not one.
static int feedback_hex(char digit)
{
        if (digit >= '0' && digit <= '9')
                return digit - '0';
        if (digit >= 'a' && digit <= 'f')
                return digit - 'a' + 10;
        if (digit >= 'A' && digit <= 'F')
                return digit - 'A' + 10;
        return -1;
}

/*
        Bit n of a capability bitmap as the kernel prints it: 64-bit words in hex, the highest word first, blanks between them. The
        words are read from the end, where the lowest bits are, so the bitmap can be as long as the kernel makes it.
*/
static b32 feedback_blank(char c)
{
        return c == ' ' || c == '\t' || c == '\n';
}

static b32 feedback_bit(const char address_to text, unsigned int bit)
{
        unsigned int want = bit / 64, word = 0;
        positive at = 0;

        while (text[at])
                at++;
        while (at > 0)
        {
                unsigned long value = 0, scale = 1;
                int digit;

                while (at > 0 && feedback_blank(text[at - 1]))
                        at--;
                while (at > 0 && (digit = feedback_hex(text[at - 1])) >= 0)
                        value += (unsigned long)digit * scale, scale <<= 4, at--;
                if (word == want)
                        return (value >> (bit % 64)) & 1ul;
                word++;
                if (at > 0 && !feedback_blank(text[at - 1]))
                        break;
        }
        return false;
}

// The directory entries of folder, each given to visit until it says stop. A name that starts with a dot is not given.
static void feedback_each(const char address_to folder, b32 (*visit)(const char address_to name, address_any with), address_any with)
{
        p64 block[256];
        p8 address_to bytes = (p8 address_to)block;
        bipolar handle = system_open_at(AT_FDCWD, (string_address)folder, FILE_READ | O_DIRECTORY | O_CLOEXEC);

        if (handle < 0)
                return;
        for (b32 going = true; going;)
        {
                bipolar got = system_read_directory(handle, block, sizeof(block));

                if (got <= 0)
                        break;
                for (bipolar at = 0; at < got && going;)
                {
                        struct linux_dirent64 address_to entry = (struct linux_dirent64 address_to)(bytes + at);

                        at += entry->d_reclen > 0 ? entry->d_reclen : got;
                        if (entry->d_name[0] != '.')
                                going = visit((const char address_to)entry->d_name, with);
                }
        }
        system_close((positive)handle);
}

// A name of the form eventN: an input node the event interface reads.
static b32 feedback_event_name(const char address_to name)
{
        positive at = 5;

        if (memory_compare(name, "event", 5) != 0 || !name[5])
                return false;
        while (name[at])
        {
                if (name[at] < '0' || name[at] > '9')
                        return false;
                at++;
        }
        return true;
}

/* ---- touch vibration ---- */

struct feedback_find
{
        char node[FEEDBACK_NAME];
        b32 found;
};

// The node a capability file of it reads: the input's ev and ff bitmaps, and whether it is a motor and nothing else.
static b32 feedback_motor_visit(const char address_to name, address_any with)
{
        struct feedback_find address_to find = with;
        char path[FEEDBACK_PATH], bits[FEEDBACK_WORD * 4];
        bipolar got;

        if (!feedback_event_name(name))
                return true;
        if (!string_join((p8 address_to)path, sizeof(path), FEEDBACK_INPUTS "/", (string_address)name, "/device/capabilities/ev"))
                return true;
        got = feedback_text(path, bits, sizeof(bits));
        if (got <= 0 || !feedback_bit(bits, FEEDBACK_EV_FF) || feedback_bit(bits, FEEDBACK_EV_KEY) ||
            feedback_bit(bits, FEEDBACK_EV_REL) || feedback_bit(bits, FEEDBACK_EV_ABS))
                return true;
        if (!string_join((p8 address_to)path, sizeof(path), FEEDBACK_INPUTS "/", (string_address)name, "/device/capabilities/ff"))
                return true;
        got = feedback_text(path, bits, sizeof(bits));
        if (got <= 0 || (!feedback_bit(bits, FEEDBACK_FF_RUMBLE) && !feedback_bit(bits, FEEDBACK_FF_PERIODIC)))
                return true;
        string_copy_bounded((string_address)find->node, (string_address)name, sizeof(find->node));
        find->found = true;
        return false;
}

// The effect for a kind of feel: a rumble where the motor has one, else a sine the periodic kind takes.
static b32 feedback_upload(bipolar fd, int ms, unsigned int level, int *id)
{
        feedback_effect effect;

        memory_zero(&effect, sizeof(effect));
        effect.type = FEEDBACK_FF_RUMBLE;
        effect.id = -1;
        effect.replay[0] = (p16)ms;
        effect.u[0] = (p64)level | (p64)level << 16;
        if (system_control(fd, FEEDBACK_EVIOCSFF, address_of effect) < 0)
        {
                memory_zero(&effect, sizeof(effect));
                effect.type = FEEDBACK_FF_PERIODIC;
                effect.id = -1;
                effect.replay[0] = (p16)ms;
                effect.u[0] = FEEDBACK_FF_SINE | (p64)(ms < 20 ? 40 : 60) << 16 | (p64)(level >> 2) << 32;
                if (system_control(fd, FEEDBACK_EVIOCSFF, address_of effect) < 0)
                        return false;
        }
        *id = (int)effect.id;
        return true;
}

// The motor's two effects, each uploaded where it is not yet: a kernel that refused one is asked again on the next feel, and an
// effect it took is kept. True when both are there.
static b32 feedback_motor_effects(void)
{
        if (feedback_motor.tick < 0 && !feedback_upload(feedback_motor.fd, FEEDBACK_TICK_MS, FEEDBACK_TICK_LEVEL, &feedback_motor.tick))
                feedback_motor.tick = -1;
        if (feedback_motor.press < 0 && !feedback_upload(feedback_motor.fd, FEEDBACK_PRESS_MS, FEEDBACK_PRESS_LEVEL, &feedback_motor.press))
                feedback_motor.press = -1;
        return feedback_motor.tick >= 0 && feedback_motor.press >= 0;
}

// The motor's node opened, and its effects there: false when there is no motor now or the kernel has not taken the effects yet. A
// motor is looked for on every call until one is found, since its driver can probe after the first look.
static b32 feedback_motor_open(void)
{
        struct feedback_find find = {{0}, false};
        char path[FEEDBACK_PATH];
        bipolar fd;

        if (feedback_motor.fd >= 0)
                return feedback_motor_effects();
        feedback_each(FEEDBACK_INPUTS, feedback_motor_visit, &find);
        if (!find.found || !string_join((p8 address_to)path, sizeof(path), FEEDBACK_DEVICES, (string_address)find.node))
                return false;
        fd = system_open_at(AT_FDCWD, (string_address)path, FILE_READ_WRITE | O_CLOEXEC);
        if (fd < 0)
                return false;
        feedback_motor.fd = fd;
        string_copy_bounded((string_address)feedback_motor.node, (string_address)find.node, sizeof(feedback_motor.node));
        return feedback_motor_effects();
}

// The setting a person has: off is off; on, auto and no file are on (where there is a motor, which is where a row is shown).
static b32 feedback_vibrate_wanted(void)
{
        char word[FEEDBACK_WORD];
        bipolar got = feedback_text(SETTING_VIBRATE_PATH, word, sizeof(word));

        return !(got == 3 && string_equals((string_address)word, (string_address) "off"));
}

// One buzz for a feel, if a motor is there and the setting allows it. Nothing waits: a write of the play event is the whole of it.
static b32 feedback_feel(int kind)
{
        feedback_event event;
        int id;

        if (!feedback_vibrate_wanted() || !feedback_motor_open())
                return false;
        id = kind == FEEDBACK_PRESS ? feedback_motor.press : feedback_motor.tick;
        memory_zero(&event, sizeof(event));
        event.type = FEEDBACK_EV_FF;
        event.code = (p16)id;
        event.value = 1;
        system_write_once((positive)feedback_motor.fd, &event, sizeof(event));
        return true;
}

// Whether a motor is there at all, for a row that is shown only where one is.
static b32 feedback_vibrate_present(void)
{
        return feedback_motor_open();
}

/* ---- LEDs: the notification light and the torch ---- */

enum feedback_led
{
        FEEDBACK_LED_NONE,
        FEEDBACK_LED_NOTIFY,
        FEEDBACK_LED_TORCH
};

// What an LED is by its name, or by a multicolor indicator's file.
static unsigned int feedback_led_kind(const char address_to name)
{
        char path[FEEDBACK_PATH], word[FEEDBACK_WORD];

        if (string_find((string_address)name, (string_address) ":torch") || string_find((string_address)name, (string_address) ":flash"))
                return FEEDBACK_LED_TORCH;
        if (string_find((string_address)name, (string_address) ":notification") || string_find((string_address)name, (string_address) ":status"))
                return FEEDBACK_LED_NOTIFY;
        if (string_join((p8 address_to)path, sizeof(path), FEEDBACK_LEDS "/", (string_address)name, "/multi_index") &&
            feedback_text(path, word, sizeof(word)) >= 0)
                return FEEDBACK_LED_NOTIFY;
        return FEEDBACK_LED_NONE;
}

// The brightness an LED takes when lit: its max_brightness, or 1 where it has none.
static unsigned int feedback_led_max(const char address_to name)
{
        char path[FEEDBACK_PATH], word[FEEDBACK_WORD];
        unsigned int value = 0, at = 0;

        if (!string_join((p8 address_to)path, sizeof(path), FEEDBACK_LEDS "/", (string_address)name, "/max_brightness") ||
            feedback_text(path, word, sizeof(word)) <= 0)
                return 1;
        while (word[at] >= '0' && word[at] <= '9' && at < sizeof(word) - 1)
                value = value * 10 + (unsigned int)(word[at++] - '0');
        return value ? value : 1;
}

// Writes an LED's brightness: its max when lit, 0 when not.
static void feedback_led_write(const char address_to name, int lit)
{
        char path[FEEDBACK_PATH], digits[16];
        unsigned int value = lit ? feedback_led_max(name) : 0;
        positive at = sizeof(digits) - 1;
        bipolar file;

        digits[at] = 0;
        do
                digits[--at] = (char)('0' + value % 10), value /= 10;
        while (value && at);
        if (!string_join((p8 address_to)path, sizeof(path), FEEDBACK_LEDS "/", (string_address)name, "/brightness"))
                return;
        file = system_open_at(AT_FDCWD, (string_address)path, O_WRONLY | O_CLOEXEC | O_NOFOLLOW);
        if (file >= 0)
                system_write_once((positive)file, digits + at, sizeof(digits) - 1 - at), system_close((positive)file);
}

static b32 feedback_light_visit(const char address_to name, address_any with)
{
        int lit = *(int address_to)with;

        if (feedback_led_kind(name) == FEEDBACK_LED_NOTIFY)
                feedback_led_write(name, lit);
        return true;
}

// The notification light lit or put out: every notification LED, where the state changes only (so a set that repeats is free).
static void feedback_light_set(int lit)
{
        lit = lit ? 1 : 0;
        if (lit == feedback_light_lit)
                return;
        feedback_light_lit = lit;
        feedback_each(FEEDBACK_LEDS, feedback_light_visit, &lit);
}

// Whether the machine has a notification LED at all, for a row that is shown only where one is.
static b32 feedback_light_visit_any(const char address_to name, address_any with)
{
        if (feedback_led_kind(name) != FEEDBACK_LED_NOTIFY)
                return true;
        *(b32 address_to)with = true;
        return false;
}

static b32 feedback_light_present(void)
{
        b32 found = false;

        feedback_each(FEEDBACK_LEDS, feedback_light_visit_any, &found);
        return found;
}

// The torch LEDs: every LED named for the torch or the flash, since a phone with two heads lights both. With want set to 0 or 1 each
// is written to it; with want at -1 each is read, and lit says one has a brightness above nought.
struct feedback_torch
{
        int want;
        int lit;
        b32 found;
};

static b32 feedback_torch_visit(const char address_to name, address_any with)
{
        struct feedback_torch address_to torch = with;
        char path[FEEDBACK_PATH], word[FEEDBACK_WORD];

        if (feedback_led_kind(name) != FEEDBACK_LED_TORCH)
                return true;
        torch->found = true;
        if (torch->want >= 0)
                feedback_led_write(name, torch->want);
        else if (string_join((p8 address_to)path, sizeof(path), FEEDBACK_LEDS "/", (string_address)name, "/brightness") &&
                 feedback_text(path, word, sizeof(word)) > 0 && !string_equals((string_address)word, (string_address) "0"))
                torch->lit = 1;
        return true;
}

// Whether the machine has a torch LED at all: the torch tile is shown only where it does.
static b32 feedback_torch_find(struct feedback_find address_to torch)
{
        struct feedback_torch any = {-1, 0, false};

        feedback_each(FEEDBACK_LEDS, feedback_torch_visit, &any);
        torch->found = any.found;
        return any.found;
}

// Whether a torch is lit: any torch LED's brightness above nought. False when there is no torch.
static b32 feedback_torch_lit(void)
{
        struct feedback_torch torch = {-1, 0, false};

        feedback_each(FEEDBACK_LEDS, feedback_torch_visit, &torch);
        return torch.lit;
}

// Every torch LED lit or put out.
static void feedback_torch_set(int lit)
{
        struct feedback_torch torch = {lit ? 1 : 0, 0, false};

        feedback_each(FEEDBACK_LEDS, feedback_torch_visit, &torch);
}

#endif
