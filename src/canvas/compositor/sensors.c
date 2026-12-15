/*
        What the sensors do to the built-in screen (iio.c reads them). Auto-rotation: in mobile mode the screen turns with the device, to
        the way up its accelerometer gives, one of four. A turn is taken only once the new way up has held for COMPOSITOR_SENSE_SETTLE_NS,
        only from a way up past the line (compositor_turn_classify's hysteresis, so an angle near the line does not flicker), and never
        while a finger is down. The Rotation lock keeps the way up the screen has.

        Automatic brightness, on in mobile mode (or by its setting): the ambient light, smoothed, sets the backlight along a curve, and
        the curve moves by an offset. A move of the backlight by a person (the quick panel's slider, the Settings row, moonwater
        brightness) is read back as that offset, so the next reading keeps the screen where the person put it, and the offset is kept in
        /root/brightness.offset across starts.

        Nothing is read while the screen is off (compositor.dark). The flag /run/moonwater/rotation-auto is up while the compositor turns
        the screen; quick settings shows its lock tile by it.
*/

#define COMPOSITOR_SENSE_ROTATE_FLAG "/run/moonwater/rotation-auto"
#define COMPOSITOR_SENSE_OFFSET "/root/brightness.offset" // the curve's offset in points, written here when a person moves the backlight
#define COMPOSITOR_SENSE_POLL_NS 150000000ull            // the accelerometer read this often while the screen turns with the device
#define COMPOSITOR_SENSE_SETTLE_NS 450000000ull          // a new way up held this long before the screen turns to it
#define COMPOSITOR_SENSE_LIGHT_NS 1000000000ull          // the ambient light read this often
#define COMPOSITOR_SENSE_GRAVITY 9806650000ll            // 1 g in nano m/s^2
#define COMPOSITOR_SENSE_STEP 2                          // the backlight is set when its percent would move this many points

// The ambient light in lux and the backlight percent it asks for: a line between each pair of points, the first a floor for a dark room.
static const int compositor_light_curve[][2] = {{0, 4}, {10, 12}, {50, 25}, {200, 45}, {800, 70}, {3000, 90}, {10000, 100}};

static struct compositor_sense
{
        int locked;          // the Rotation lock: the screen keeps the way up it has
        int bright;          // automatic brightness is on: wanted, with a light sensor and a backlight
        int said;            // the accelerometer has given a way up, and turn is the way the screen is turned to
        unsigned int turn;   // degrees, 0 to 270: the way up the device gives, for the built-in screen
        unsigned int want;   // a way up not taken yet, held since want_at (0 for none)
        b64 want_at;
        b64 next_read, light_next;
        long long lux;       // the ambient light, smoothed, in nano lux
        int lit;             // lux holds a reading
        int offset;          // the curve's offset, in points
        int offset_read;     // the offset file has been read (once, at the first settings read)
        int target;          // the percent the backlight was last set to, or was found at (-1 for none)
        long long wrote;     // the raw value the compositor last wrote to the backlight (-1 for none)
        char folder[COMPOSITOR_IIO_PATH]; // the backlight's folder, with its slash ("" when there is none; looked for again while empty)
        long long maximum;   // the backlight's maximum raw value
} compositor_sense = {.target = -1, .wrote = -1};

static int compositor_backlight_rank;

static int compositor_sense_turns(void) { return compositor.mobile && compositor_iio[COMPOSITOR_IIO_ACCEL].folder[0]; }

/*
        The way up the device's reading gives, 0, 90, 180 or 270 degrees (the turn the picture takes, clockwise). The device's y axis runs
        up its screen and x across it, and a reading counts the force up, so y positive is upright and x positive is the right edge up
        (a turn of 90). Flat, or moving too much to tell (no axis past half of 1 g, or more of the reading on z than on the screen's
        plane), the way up stands: -1 is returned, so the caller takes no turn. Leaving upright for a side wants the axis past the other
        by a third (4 to 3), and coming back wants the same margin the other way, so an angle at the line does not flicker.
*/
static int compositor_turn_classify(const long long axes[3], unsigned int current)
{
        long long ax = axes[0] < 0 ? -axes[0] : axes[0], ay = axes[1] < 0 ? -axes[1] : axes[1];
        long long az = axes[2] < 0 ? -axes[2] : axes[2], plane = ax > ay ? ax : ay;
        int side = current % 180 == 90;
        int onto_side;

        if (plane < COMPOSITOR_SENSE_GRAVITY / 2 || az > plane)
                return -1;
        onto_side = side ? ay * 3 <= ax * 4 : ax * 3 > ay * 4;
        if (onto_side)
                return axes[0] >= 0 ? 90 : 270;
        return axes[1] >= 0 ? 0 : 180;
}

// A flag file the desktop's programs read: made while on, removed while not.
static void compositor_sense_flag(const char *path, int on)
{
        if (on)
        {
                long handle = (long)system_open_at_mode(AT_FDCWD, (string_address)path, FILE_READ_WRITE | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0644);

                if (handle >= 0)
                        system_close((positive)handle);
        }
        else
                (void)compositor_call(syscall(unlinkat), (positive)AT_FDCWD, (positive)path, 0, 0, 0, 0);
}

// The way up of the built-in screen: the device's while mobile mode turns it with the device, else the setting's (degrees).
static unsigned int compositor_sense_turn_of(const char *name, unsigned int degrees)
{
        if (!compositor_sense_turns() || !compositor_sense.said || !compositor_builtin_panel(name))
                return degrees;
        return compositor_sense.turn;
}

// One turn of the reading. The first way up the device gives is taken at once; after that a different way up must hold for the settle,
// and is not taken while a finger is down (the screen is taken again, next pass, once the finger is up).
static void compositor_sense_turn_tick(b64 now)
{
        long long axes[3];
        int cand;

        if (!compositor_iio_accel(axes))
                return;
        cand = compositor_turn_classify(axes, compositor_sense.said ? compositor_sense.turn : 0);
        if (cand < 0)
                compositor_sense.want_at = 0;
        else if (!compositor_sense.said)
                compositor_sense.said = 1, compositor_sense.turn = (unsigned int)cand, compositor.space_wanted = 1;
        else if ((unsigned int)cand == compositor_sense.turn)
                compositor_sense.want_at = 0;
        else if (!compositor_sense.want_at || compositor_sense.want != (unsigned int)cand)
                compositor_sense.want = (unsigned int)cand, compositor_sense.want_at = now;
        else if (now - compositor_sense.want_at >= COMPOSITOR_SENSE_SETTLE_NS && !(compositor.button_down & 1u))
                compositor_sense.turn = (unsigned int)cand, compositor_sense.want_at = 0, compositor.space_wanted = 1;
}

// The backlight folder that moonwater brightness sets: the firmware's before the platform's before a raw one (quick.c and tune.c).
static int compositor_backlight_visit(const char *name)
{
        char folder[COMPOSITOR_IIO_PATH], type[32];
        int rank;

        if (!string_join((p8 *)folder, sizeof(folder), (string_address)COMPOSITOR_BACKLIGHT_DIR "/", (string_address)name, (string_address)"/"))
                return 1;
        compositor_iio_word(folder, "type", type, sizeof(type));
        rank = string_equals((string_address)type, (string_address)"firmware") ? 3
               : string_equals((string_address)type, (string_address)"platform") ? 2 : 1;
        if (rank > compositor_backlight_rank)
                compositor_backlight_rank = rank, string_join((p8 *)compositor_sense.folder, sizeof(compositor_sense.folder), (string_address)folder);
        return 1;
}

// The backlight, looked for while there is none: a panel's driver can probe after the compositor started, so each look walks the class again.
static void compositor_sense_backlight_find(void)
{
        char word[32];

        if (compositor_sense.folder[0])
                return;
        compositor_backlight_rank = 0;
        compositor_entries(COMPOSITOR_BACKLIGHT_DIR, compositor_backlight_visit);
        if (compositor_sense.folder[0] && compositor_iio_word(compositor_sense.folder, "max_brightness", word, sizeof(word)) &&
            compositor_iio_integer(word, &compositor_sense.maximum) && compositor_sense.maximum > 0)
                return;
        compositor_sense.folder[0] = 0;
}

// The backlight's raw value as it stands: false when it cannot be read.
static int compositor_sense_bright_raw(long long *raw)
{
        char word[32];

        return compositor_iio_word(compositor_sense.folder, "brightness", word, sizeof(word)) && compositor_iio_integer(word, raw);
}

// The backlight set to a percent of its maximum. A percent above nought is never a dark screen; the raw value written is kept, to tell a
// person's move from the compositor's own.
static void compositor_sense_bright_set(int percent)
{
        char path[COMPOSITOR_IIO_PATH + 16], digits[24];
        long long value = (compositor_sense.maximum * percent + 99) / 100;
        positive length;

        if (percent > 0 && !value)
                value = 1;
        if (!string_join((p8 *)path, sizeof(path), (string_address)compositor_sense.folder, (string_address)"brightness"))
                return;
        length = positive_into_string((p8 *)digits, (positive)value);
        if (compositor_write_sysfs(path, digits, length))
                compositor_sense.wrote = value, compositor_sense.target = percent;
}

// The offset file: read once, and the offset kept to a range a curve can move by (a point at most a hundred either way).
static void compositor_sense_offset_read(void)
{
        char word[32];
        long long value = 0;

        compositor_sense.offset_read = 1;
        word[0] = 0;
        compositor_word(COMPOSITOR_SENSE_OFFSET, word, sizeof(word));
        if (compositor_iio_integer(word, &value))
                compositor_sense.offset = value > 100 ? 100 : value < -100 ? -100 : (int)value;
}

static void compositor_sense_offset_write(void)
{
        char text[24];
        unsigned int at = 0;
        long handle;
        positive length;

        if (compositor_sense.offset < 0)
                text[at++] = '-';
        length = positive_into_string((p8 *)(text + at), (positive)(compositor_sense.offset < 0 ? -compositor_sense.offset : compositor_sense.offset));
        at += (unsigned int)length;
        text[at++] = '\n';
        handle = (long)system_open_at_mode(AT_FDCWD, (string_address)COMPOSITOR_SENSE_OFFSET, FILE_READ_WRITE | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0644);
        if (handle >= 0)
                system_write_once((int)handle, text, at), system_close((positive)handle);
}

// A person's move of the backlight: its percent becomes the offset, measured from the curve's percent for the light, so the next reading
// keeps the screen where it was put.
static void compositor_sense_bright_adopt(void)
{
        long long raw, percent;
        int moved;

        if (compositor_sense.wrote < 0 || !compositor_sense_bright_raw(&raw) || raw == compositor_sense.wrote)
                return;
        percent = (raw * 100 + compositor_sense.maximum / 2) / compositor_sense.maximum;
        moved = compositor_sense.offset + (int)percent - compositor_sense.target;
        compositor_sense.offset = moved > 100 ? 100 : moved < -100 ? -100 : moved;
        compositor_sense.target = (int)percent;
        compositor_sense.wrote = raw;
        compositor_sense_offset_write();
}

// The curve's percent for a light in lux, a line between the points of compositor_light_curve.
static int compositor_light_percent(long long lux)
{
        const unsigned int points = sizeof(compositor_light_curve) / sizeof(compositor_light_curve[0]);

        for (unsigned int at = 1; at < points; at++)
                if (lux <= compositor_light_curve[at][0])
                {
                        long long x0 = compositor_light_curve[at - 1][0], x1 = compositor_light_curve[at][0];
                        long long y0 = compositor_light_curve[at - 1][1], y1 = compositor_light_curve[at][1];

                        return (int)(y0 + (y1 - y0) * (lux - x0) / (x1 - x0));
                }
        return compositor_light_curve[points - 1][1];
}

// One reading of the ambient light: smoothed (a quarter of the way to each reading), then the backlight set along the curve plus the offset.
static void compositor_sense_light_tick(void)
{
        long long lux;
        int percent;

        if (!compositor_iio_light(&lux))
                return;
        if (!compositor_sense.lit)
                compositor_sense.lux = lux, compositor_sense.lit = 1;
        else
                compositor_sense.lux += (lux - compositor_sense.lux) / 4;
        compositor_sense_bright_adopt();
        percent = compositor_light_percent(compositor_sense.lux / COMPOSITOR_NANO) + compositor_sense.offset;
        percent = percent < 1 ? 1 : percent > 100 ? 100 : percent;
        if (compositor_sense.target < 0 || percent - compositor_sense.target >= COMPOSITOR_SENSE_STEP ||
            compositor_sense.target - percent >= COMPOSITOR_SENSE_STEP)
                compositor_sense_bright_set(percent);
}

// When the loop is owed the next sensor read: the accelerometer while the device turns the screen, the light while the backlight follows
// it. Nothing while the screen is off.
static positive compositor_sense_due(positive now)
{
        positive due = 0;

        if (compositor.dark)
                return 0;
        if (compositor_sense_turns() && !compositor_sense.locked)
                due = compositor_sense.next_read ? compositor_sense.next_read : now;
        if (compositor_sense.bright)
        {
                positive at = compositor_sense.light_next ? compositor_sense.light_next : now;

                if (!due || at < due)
                        due = at;
        }
        return due;
}

static void compositor_sense_tick(positive now)
{
        if (compositor.dark)
                return;
        if (compositor_sense_turns() && !compositor_sense.locked && now >= compositor_sense.next_read)
                compositor_sense.next_read = now + COMPOSITOR_SENSE_POLL_NS, compositor_sense_turn_tick(now);
        if (compositor_sense.bright && now >= compositor_sense.light_next)
                compositor_sense.light_next = now + COMPOSITOR_SENSE_LIGHT_NS, compositor_sense_light_tick();
}

// The settings the sensors take: the Rotation lock, and automatic brightness (auto is on in mobile mode). The devices are looked for at each
// read, and again when a kernel event names one (compositor_sense_scan). When mobile mode turns the device's turn on or off, the screen is
// taken again so it turns or goes back.
static void compositor_sense_settings(void)
{
        char word[16];
        int turned = compositor_sense_turns();

        compositor_iio_find();
        compositor_sense_backlight_find();
        if (!compositor_sense.offset_read)
                compositor_sense_offset_read();
        word[0] = 0;
        compositor_word(SETTING_ROTATE_LOCK_PATH, word, sizeof(word));
        compositor_sense.locked = string_equals((string_address)word, (string_address)"on");
        word[0] = 0;
        compositor_word(SETTING_BRIGHTNESS_AUTO_PATH, word, sizeof(word));
        compositor_sense.bright = (string_equals((string_address)word, (string_address)"on") ||
                                   (!string_equals((string_address)word, (string_address)"off") && compositor.mobile)) &&
                                  compositor_iio[COMPOSITOR_IIO_LIGHT].folder[0] && compositor_sense.folder[0];
        compositor_sense_flag(COMPOSITOR_SENSE_ROTATE_FLAG, compositor_sense_turns());
        if (turned != compositor_sense_turns())
                compositor.space_wanted = 1;
}

// Whether a kernel event names an IIO device or a backlight, the classes the sensors are found in. The message's lines are NUL-separated,
// as compositor_uevent_drm reads them.
static int compositor_sense_uevent(const char *message, long length)
{
        static const char iio[] = "SUBSYSTEM=iio", backlight[] = "SUBSYSTEM=backlight";

        for (long at = 0, line; at < length; at++)
        {
                line = at;
                while (at < length && message[at])
                        at++;
                if ((at - line == (long)sizeof(iio) - 1 && !memory_compare(message + line, iio, sizeof(iio) - 1)) ||
                    (at - line == (long)sizeof(backlight) - 1 && !memory_compare(message + line, backlight, sizeof(backlight) - 1)))
                        return 1;
        }
        return 0;
}

// The devices the sensors take, as bits: 1 the accelerometer, 2 the light sensor, 4 the backlight.
static unsigned int compositor_sense_found(void)
{
        return (compositor_iio[COMPOSITOR_IIO_ACCEL].folder[0] ? 1u : 0u) | (compositor_iio[COMPOSITOR_IIO_LIGHT].folder[0] ? 2u : 0u) |
               (compositor_sense.folder[0] ? 4u : 0u);
}

// A look for devices that came since the last one, made when the kernel reports an IIO device or a backlight. A device that turns up
// takes the settings again, as a settings change would take them.
static void compositor_sense_scan(void)
{
        unsigned int before = compositor_sense_found();

        compositor_iio_find();
        compositor_sense_backlight_find();
        if (before != compositor_sense_found())
                compositor_sense_settings();
}
