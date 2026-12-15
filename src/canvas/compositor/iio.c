/*
        The IIO sensors (the kernel's industrial I/O class, /sys/bus/iio/devices/iio:deviceN): the accelerometer the built-in screen turns
        by, the ambient light sensor the backlight follows, and the proximity sensor a call takes the screen off by. A device is found by
        the files it has, not its name: an accelerometer has in_accel_x_raw, a light sensor in_illuminance_input or in_illuminance_raw,
        a proximity sensor in_proximity_raw. Each value is read when it is asked for, as sysfs gives it. The buffered read through a
        trigger is not used, so a reading is one sysfs read per file.

        Accelerations are kept in nano m/s^2 and light in nano lux, so no float is needed to scale a raw count.
*/

#define COMPOSITOR_IIO_DIR "/sys/bus/iio/devices"
#define COMPOSITOR_BACKLIGHT_DIR "/sys/class/backlight"
#define COMPOSITOR_IIO_PATH 320      // a folder's path, with a file's name after it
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
        signed char mount[9];             // the mounting matrix, row by row: the device's axes as the board mounts them
};

static struct compositor_iio_device compositor_iio[COMPOSITOR_IIO_KINDS];
static int compositor_iio_looked;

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

static void compositor_iio_identity(signed char *mount)
{
        for (unsigned int at = 0; at < 9; at++)
                mount[at] = at % 4 == 0;
}

// The nine entries of a mounting matrix ("0, -1, 0; 1, 0, 0; 0, 0, 1"), row by row: false unless nine whole numbers are there.
static int compositor_iio_matrix(const char *text, signed char *mount)
{
        int count = 0;

        for (const char *p = text; *p && count < 9;)
        {
                int negative = *p == '-';
                const char *q = p + negative;

                if (*q < '0' || *q > '9')
                {
                        p++;
                        continue;
                }
                // An entry is a unit or nothing: a board's matrix is made of 0, 1 and -1.
                mount[count++] = (signed char)(*q == '0' ? 0 : negative ? -1 : 1);
                for (; *q >= '0' && *q <= '9'; q++)
                        ;
                p = q;
        }
        return count == 9;
}

// Keeps a device of a kind: its folder, and for an accelerometer the mounting matrix it names (the identity when it names none).
static void compositor_iio_keep(enum compositor_iio_kind kind, const char *folder)
{
        struct compositor_iio_device *device = &compositor_iio[kind];
        char text[128];

        string_join((p8 *)device->folder, sizeof(device->folder), (string_address)folder);
        compositor_iio_identity(device->mount);
        if (kind == COMPOSITOR_IIO_ACCEL && compositor_iio_file(folder, "in_accel_mount_matrix", text, sizeof(text), 1) &&
            !compositor_iio_matrix(text, device->mount))
                compositor_iio_identity(device->mount);
}

// One entry of the IIO class: a device whose files say what it senses is kept for its kind, the first of each kind found.
static int compositor_iio_visit(const char *name)
{
        char folder[COMPOSITOR_IIO_PATH], word[32];

        if (!string_join((p8 *)folder, sizeof(folder), (string_address)COMPOSITOR_IIO_DIR "/", (string_address)name, (string_address)"/"))
                return 1;
        if (!compositor_iio[COMPOSITOR_IIO_ACCEL].folder[0] && compositor_iio_word(folder, "in_accel_x_raw", word, sizeof(word)))
                compositor_iio_keep(COMPOSITOR_IIO_ACCEL, folder);
        if (!compositor_iio[COMPOSITOR_IIO_LIGHT].folder[0] &&
            (compositor_iio_word(folder, "in_illuminance_input", word, sizeof(word)) || compositor_iio_word(folder, "in_illuminance_raw", word, sizeof(word))))
                compositor_iio_keep(COMPOSITOR_IIO_LIGHT, folder);
        if (!compositor_iio[COMPOSITOR_IIO_PROXIMITY].folder[0] && compositor_iio_word(folder, "in_proximity_raw", word, sizeof(word)))
                compositor_iio_keep(COMPOSITOR_IIO_PROXIMITY, folder);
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

// Looks for the devices once: the IIO class is read at the compositor's start, and a device that comes later is not looked for.
static void compositor_iio_find(void)
{
        if (compositor_iio_looked)
                return;
        compositor_iio_looked = 1;
        compositor_entries(COMPOSITOR_IIO_DIR, compositor_iio_visit);
}

// The accelerometer's three axes in nano m/s^2, in the device's frame (x across the screen, y up it, z out of it, a reading of
// the force up): false with no reading.
static int compositor_iio_accel(long long axes[3])
{
        const struct compositor_iio_device *device = &compositor_iio[COMPOSITOR_IIO_ACCEL];
        static const char *const leaves[3] = {"in_accel_x_raw", "in_accel_y_raw", "in_accel_z_raw"};
        char word[32];
        long long raw[3], scale;

        if (!device->folder[0] || !compositor_iio_word(device->folder, "in_accel_scale", word, sizeof(word)) ||
            !compositor_iio_nano(word, &scale))
                return 0;
        for (int k = 0; k < 3; k++)
                if (!compositor_iio_word(device->folder, leaves[k], word, sizeof(word)) || !compositor_iio_integer(word, &raw[k]))
                        return 0;
        for (int i = 0; i < 3; i++)
        {
                long long sum = 0;

                for (int j = 0; j < 3; j++)
                        sum += device->mount[i * 3 + j] * raw[j];
                axes[i] = sum * scale;
        }
        return 1;
}

// The ambient light in nano lux: the driver's lux where it gives some (in_illuminance_input), else the raw count times its scale
// (one count to one lux when the file names no scale). False with no reading.
static int compositor_iio_light(long long *lux)
{
        const struct compositor_iio_device *device = &compositor_iio[COMPOSITOR_IIO_LIGHT];
        char word[32];
        long long raw, scale = COMPOSITOR_NANO;

        if (!device->folder[0])
                return 0;
        if (compositor_iio_word(device->folder, "in_illuminance_input", word, sizeof(word)) && compositor_iio_nano(word, lux))
                return 1;
        if (!compositor_iio_word(device->folder, "in_illuminance_raw", word, sizeof(word)) || !compositor_iio_integer(word, &raw))
                return 0;
        if (compositor_iio_word(device->folder, "in_illuminance_scale", word, sizeof(word)) && !compositor_iio_nano(word, &scale))
                return 0;
        *lux = raw * scale;
        return 1;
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

        return device->folder[0] && compositor_iio_word(device->folder, "in_proximity_raw", word, sizeof(word)) &&
               compositor_iio_integer(word, raw);
}
