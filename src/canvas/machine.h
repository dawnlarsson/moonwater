/*
        Whether the machine is a phone or a tablet, for the programs that act differently on one: the compositor's mobile mode
        (src/canvas/compositor/mobile.c) and the sound server's routing of a phone's card (src/audio/ucm.c). The answer is the
        device tree's chassis-type, which the tree of every phone and tablet the arm.mobile kernel boots names (mobile/devices),
        and which a PC has none of: its firmware has no device tree, so it is never one and keeps every line it had. It is read
        once; a machine does not become another.

        A static inline, so a program that asks nothing of it carries no copy. Included after lib.util.c (file_slurp_once_at and
        memory_compare), by every program that asks.

        Dawn Larsson - Apache-2.0 license
        github.com/dawnlarsson/moonwater
*/
#ifndef MOONWATER_CANVAS_MACHINE_INCLUDED
#define MOONWATER_CANVAS_MACHINE_INCLUDED

#define MACHINE_CHASSIS_PATH "/sys/firmware/devicetree/base/chassis-type"

// The word is the whole of what was read, up to its NUL or a line end (the file's last byte is taken as the end too).
static inline int machine_chassis_is(const char *kind, bipolar got, const char *word, long length)
{
        return got >= length && !memory_compare(kind, word, (positive)length) && (got == length || kind[length] == 0 || kind[length] == '\n');
}

static inline int machine_handset(void)
{
        static int known = -1;
        char kind[16];
        bipolar got;

        if (known < 0)
        {
                known = 0;
                got = file_slurp_once_at(AT_FDCWD, (string_address)MACHINE_CHASSIS_PATH, (p8 address_to)kind, sizeof(kind));
                known = machine_chassis_is(kind, got, "handset", 7) || machine_chassis_is(kind, got, "tablet", 6);
        }
        return known;
}

#endif // MOONWATER_CANVAS_MACHINE_INCLUDED
