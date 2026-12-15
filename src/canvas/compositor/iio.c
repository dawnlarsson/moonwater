/*
        The IIO sensors (the kernel's industrial I/O class, /sys/bus/iio/devices/iio:deviceN): the accelerometer the built-in screen turns
        by, the ambient light sensor the backlight follows, and the proximity sensor a call takes the screen off by. A device is found by
        the files it has, not its name: an accelerometer has in_accel_x_raw, a light sensor in_illuminance_input or in_illuminance_raw (or
        the indexed in_illuminance0_*), a proximity sensor in_proximity_raw (or in_proximity0_raw). A channel's value is (raw + offset) *
        scale, each of the offset and the scale read from the axis's own file where the driver has one and from the channel's where not, so
        a driver that puts the scale per axis reads the same as one that gives it once. Each value is read when it is asked for, as sysfs
        gives it. The buffered read through a trigger is not used, so a reading is one sysfs read per file.

        Accelerations are kept in nano m/s^2 and light in nano lux, so no float is needed to scale a raw count.
*/

#define COMPOSITOR_IIO_DIR "/sys/bus/iio/devices"
#define COMPOSITOR_BACKLIGHT_DIR "/sys/class/backlight"
#define COMPOSITOR_IIO_PATH 320      // a folder's path, with a file's name after it
#define COMPOSITOR_IIO_NAME 40       // a channel's name (in_illuminance0, say), or a file's name in its folder
#define COMPOSITOR_NANO 1000000000ll // a unit in nano units: the sensors' values are kept so

enum compositor_iio_kind
{
        COMPOSITOR_IIO_ACCEL,
        COMPOSITOR_IIO_LIGHT,
        COMPOSITOR_IIO_PROXIMITY,
        COMPOSITOR_IIO_KINDS
};

struct compositor_iio_device
{
        char folder[COMPOSITOR_IIO_PATH]; // the device's folder with its slash at the end; "" when no device of the kind was found
        char channel[COMPOSITOR_IIO_NAME]; // the channel's name in the folder: in_accel, in_illuminance0, in_proximity
        signed char mount[9];             // the mounting matrix, row by row: the device's axes as the board mounts them
};

static struct compositor_iio_device compositor_iio[COMPOSITOR_IIO_KINDS];

// A folder's file: its first word (compositor_word), or with whole the first line (a mounting matrix, which has blanks in it). False when
// the file is not there or is empty.
static int compositor_iio_file(const char *folder, const char *leaf, char *text, unsigned int room, int whole)
{
        char path[COMPOSITOR_IIO_PATH + 64];

        if (!string_join((p8 *)path, sizeof(path), (string_address)folder, (string_address)leaf))
                return 0;
        if (whole)
                compositor_text(path, text, room);
        else
                compositor_word(path, text, room);
        return text[0] != 0;
}

static int compositor_iio_word(const char *folder, const char *leaf, char *word, unsigned int room)
{
        return compositor_iio_file(folder, leaf, word, room, 0);
}

// The file of a channel in a folder: channel_leaf, or channel_axis_leaf for one axis of it. False when the file is not there or is empty.
static int compositor_iio_leaf(const char *folder, const char *channel, const char *axis, const char *leaf, char *word, unsigned int room)
{
        char name[COMPOSITOR_IIO_NAME + 24];
        int named;

        if (axis[0])
                named = string_join((p8 *)name, sizeof(name), (string_address)channel, (string_address)"_", (string_address)axis,
                                    (string_address)"_", (string_address)leaf);
        else
                named = string_join((p8 *)name, sizeof(name), (string_address)channel, (string_address)"_", (string_address)leaf);
        return named && compositor_iio_word(folder, name, word, room);
}

// A whole signed decimal, and nothing after it: false when the word is not one (at most 18 digits, so it fits).
static int compositor_iio_integer(const char *word, long long *value)
{
        const char *p = word;
        int negative = *p == '-', digits = 0;
        long long whole = 0;

        p += negative;
        for (; *p >= '0' && *p <= '9'; p++, digits++)
        {
                if (digits == 18)
                        return 0;
                whole = whole * 10 + (*p - '0');
        }
        if (!digits || *p)
                return 0;
        *value = negative ? -whole : whole;
        return 1;
}

// A decimal such as "0.009576806", "-12.5" or "3", in nano units with nine places after the point: false when the word is not one.
static int compositor_iio_nano(const char *word, long long *nano)
{
        const char *p = word;
        int negative = *p == '-', any = 0;
        long long whole = 0, part = 0, place = COMPOSITOR_NANO / 10;

        p += negative;
        for (int digits = 0; *p >= '0' && *p <= '9'; p++, digits++)
        {
                if (digits == 9)
                        return 0;
                whole = whole * 10 + (*p - '0'), any = 1;
        }
        if (*p == '.')
                for (p++; *p >= '0' && *p <= '9'; p++, any = 1)
                        part += (*p - '0') * place, place /= 10;
        if (!any || *p)
                return 0;
        *nano = (negative ? -1 : 1) * (whole * COMPOSITOR_NANO + part);
        return 1;
}

// A channel's scale or offset in nano units, from the axis's own file when there is one and the channel's when not: 1 when read, 0 when
// neither file is there (the caller's default stands), -1 when a file is there and is not a decimal.
static int compositor_iio_nanos(const char *folder, const char *channel, const char *axis, const char *leaf, long long *nano)
{
        char word[32];

        if (axis[0] && compositor_iio_leaf(folder, channel, axis, leaf, word, sizeof(word)))
                return compositor_iio_nano(word, nano) ? 1 : -1;
        if (compositor_iio_leaf(folder, channel, "", leaf, word, sizeof(word)))
                return compositor_iio_nano(word, nano) ? 1 : -1;
        return 0;
}

static void compositor_iio_identity(signed char *mount)
{
        for (unsigned int at = 0; at < 9; at++)
                mount[at] = at % 4 == 0;
}

// The nine entries of a mounting matrix ("0, -1, 0; 1, 0, 0; 0, 0, 1", or with decimals such as "1.000000"), row by row: false unless nine
// numbers are there. An entry is 1, -1 or 0; a number with any digit past the point or the units that is not nought counts as its sign.
static int compositor_iio_matrix(const char *text, signed char *mount)
{
        int count = 0;

        for (const char *p = text; *p && count < 9;)
        {
                int negative = *p == '-', nonzero = 0;
                const char *q = p + negative;

                if (*q < '0' || *q > '9')
                {
                        p++;
                        continue;
                }
                for (; *q >= '0' && *q <= '9'; q++)
                        nonzero |= *q != '0';
                if (*q == '.')
                        for (q++; *q >= '0' && *q <= '9'; q++)
                                nonzero |= *q != '0';
                mount[count++] = (signed char)(!nonzero ? 0 : negative ? -1 : 1);
                p = q;
        }
        return count == 9;
}

// Keeps a device of a kind: its folder and its channel's name, and for an accelerometer the mounting matrix it names (the identity when
// it names none).
static void compositor_iio_keep(enum compositor_iio_kind kind, const char *folder, const char *channel)
{
        struct compositor_iio_device *device = &compositor_iio[kind];
        char text[128];

        string_join((p8 *)device->folder, sizeof(device->folder), (string_address)folder);
        string_join((p8 *)device->channel, sizeof(device->channel), (string_address)channel);
        compositor_iio_identity(device->mount);
        if (kind == COMPOSITOR_IIO_ACCEL && compositor_iio_file(folder, "in_accel_mount_matrix", text, sizeof(text), 1) &&
            !compositor_iio_matrix(text, device->mount))
                compositor_iio_identity(device->mount);
}

// Whether a channel of a folder has a file of the leaf (its value or its raw count).
static int compositor_iio_channel_has(const char *folder, const char *channel, const char *leaf)
{
        char word[32];

        return compositor_iio_leaf(folder, channel, "", leaf, word, sizeof(word));
}

// One entry of the IIO class: a device whose files say what it senses is kept for its kind, the first of each kind found. A channel is
// named with its index where the driver names one (in_illuminance0, in_proximity0) and without where it does not.
static int compositor_iio_visit(const char *name)
{
        static const char *const light[] = {"in_illuminance", "in_illuminance0"}, *const proximity[] = {"in_proximity", "in_proximity0"};
        char folder[COMPOSITOR_IIO_PATH], word[32];

        if (!string_join((p8 *)folder, sizeof(folder), (string_address)COMPOSITOR_IIO_DIR "/", (string_address)name, (string_address)"/"))
                return 1;
        if (!compositor_iio[COMPOSITOR_IIO_ACCEL].folder[0] && compositor_iio_word(folder, "in_accel_x_raw", word, sizeof(word)))
                compositor_iio_keep(COMPOSITOR_IIO_ACCEL, folder, "in_accel");
        for (unsigned int at = 0; !compositor_iio[COMPOSITOR_IIO_LIGHT].folder[0] && at < sizeof(light) / sizeof(light[0]); at++)
                if (compositor_iio_channel_has(folder, light[at], "input") || compositor_iio_channel_has(folder, light[at], "raw"))
                        compositor_iio_keep(COMPOSITOR_IIO_LIGHT, folder, light[at]);
        for (unsigned int at = 0; !compositor_iio[COMPOSITOR_IIO_PROXIMITY].folder[0] && at < sizeof(proximity) / sizeof(proximity[0]); at++)
                if (compositor_iio_channel_has(folder, proximity[at], "raw"))
                        compositor_iio_keep(COMPOSITOR_IIO_PROXIMITY, folder, proximity[at]);
        return 1;
}

// Each entry of a folder (a dot-name is none), given to visit by name; the walk goes on while visit says so.
static void compositor_entries(const char *folder, int (*visit)(const char *name))
{
        p64 block[256];
        bipolar handle = system_open_at(AT_FDCWD, (string_address)folder, FILE_READ | O_DIRECTORY | O_CLOEXEC);
        int going = 1;

        if (handle < 0)
                return;
        for (bipolar got; going && (got = system_read_directory(handle, block, sizeof(block))) > 0;)
                for (bipolar at = 0; going && at < got;)
                {
                        const struct linux_dirent64 *entry = (const struct linux_dirent64 *)((const p8 *)block + at);

                        at += entry->d_reclen > 0 ? entry->d_reclen : got;
                        if (entry->d_name[0] != '.')
                                going = visit((const char *)entry->d_name);
                }
        system_close((positive)handle);
}

// Looks for the devices the screen takes from (the accelerometer, the light sensor and the proximity sensor, in one walk of the class). A
// device found is kept; the walk is made again while one of the three is still missing, so a device that probes after the compositor
// started is found by the next look (sensors.c asks for one at each settings read and each kernel event about an IIO device or a backlight).
static void compositor_iio_find(void)
{
        if (compositor_iio[COMPOSITOR_IIO_ACCEL].folder[0] && compositor_iio[COMPOSITOR_IIO_LIGHT].folder[0] &&
            compositor_iio[COMPOSITOR_IIO_PROXIMITY].folder[0])
                return;
        compositor_entries(COMPOSITOR_IIO_DIR, compositor_iio_visit);
}

// A channel's value in nano units: (raw + offset) * scale. False with no reading.
static int compositor_iio_channel(const char *folder, const char *channel, const char *axis, long long *nano)
{
        char word[32];
        long long raw, scale = COMPOSITOR_NANO, offset = 0;

        if (!compositor_iio_leaf(folder, channel, axis, "raw", word, sizeof(word)) || !compositor_iio_integer(word, &raw))
                return 0;
        if (compositor_iio_nanos(folder, channel, axis, "scale", &scale) < 0 || compositor_iio_nanos(folder, channel, axis, "offset", &offset) < 0)
                return 0;
        *nano = raw * scale + offset * scale / COMPOSITOR_NANO;
        return 1;
}

// The accelerometer's three axes in nano m/s^2, in the device's frame (x across the screen, y up it, z out of it, a reading of
// the force up), each axis taken through the mounting matrix: false with no reading.
static int compositor_iio_accel(long long axes[3])
{
        const struct compositor_iio_device *device = &compositor_iio[COMPOSITOR_IIO_ACCEL];
        static const char *const names[3] = {"x", "y", "z"};
        long long value[3];

        if (!device->folder[0])
                return 0;
        for (int k = 0; k < 3; k++)
                if (!compositor_iio_channel(device->folder, device->channel, names[k], &value[k]))
                        return 0;
        for (int i = 0; i < 3; i++)
        {
                long long sum = 0;

                for (int j = 0; j < 3; j++)
                        sum += device->mount[i * 3 + j] * value[j];
                axes[i] = sum;
        }
        return 1;
}

// The ambient light in nano lux: the driver's lux where it gives some (the channel's input), else the raw count through its offset and
// scale (one count to one lux when the file names no scale). False with no reading.
static int compositor_iio_light(long long *lux)
{
        const struct compositor_iio_device *device = &compositor_iio[COMPOSITOR_IIO_LIGHT];
        char word[32];

        if (!device->folder[0])
                return 0;
        if (compositor_iio_leaf(device->folder, device->channel, "", "input", word, sizeof(word)) && compositor_iio_nano(word, lux))
                return 1;
        return compositor_iio_channel(device->folder, device->channel, "", lux);
}

/*
        The API a call screen takes the display off near the face by: the proximity sensor's raw reading, as the driver gives it. What a
        count means (a near flag, or a distance that falls as the face comes close) is the sensor's, so the caller sets its own limit.
        Returns 1 with a reading, 0 when the machine has no proximity sensor or the reading could not be had.
*/
int compositor_iio_proximity(long long *raw)
{
        const struct compositor_iio_device *device = &compositor_iio[COMPOSITOR_IIO_PROXIMITY];
        char word[32];

        return device->folder[0] && compositor_iio_leaf(device->folder, device->channel, "", "raw", word, sizeof(word)) &&
               compositor_iio_integer(word, raw);
}
