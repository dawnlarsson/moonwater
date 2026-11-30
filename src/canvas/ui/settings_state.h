#ifndef MOONWATER_CANVAS_UI_SETTINGS_STATE_H
#define MOONWATER_CANVAS_UI_SETTINGS_STATE_H

/*
        What a Settings switch that starts something shows (registry.c's down): a server, a listener or a sharing that its verb turns
        on, and whose verb then says whether it runs. The switch's word is what is kept; whether what it starts runs is the machine's,
        and the row shows that, never the word the person pressed. Nothing here reads a file, the kit or the window, so settings.c and
        test/settings_state.c (any C compiler, on any machine) run the same reducer.

        A turn the person asked for and not read back yet is where it goes, at work (the kit's working switch): starting, or stopping.
        A reading is the verb's own: on and running is on, off is off, and on with the row's down words on the switch's line (ssh on,
        not running: WHY) is off, with the verb's why. Off so, the row says so once, as it turns off: did not start, for the person's
        turn to on, unless that turn's own verb failed, whose line (it says why) stands in the status; is not running, for a row whose
        reading before was not down (it stopped by itself, or it is first read so). A reading that says neither word is the verb's to
        show as it is.
*/

// The person's turn: none, or where it goes.
enum { SETTINGS_ASKED_NONE = 0, SETTINGS_ASKED_ON = 1, SETTINGS_ASKED_OFF = 2 };
// What the verb said at a reading: nothing yet since the turn, nothing a switch says (a verb that failed, a row not here, another
// word), off, on and running, on and not running.
enum { SETTINGS_RAN_UNREAD = 0, SETTINGS_RAN_UNKNOWN = 1, SETTINGS_RAN_OFF = 2, SETTINGS_RAN_ON = 3, SETTINGS_RAN_DOWN = 4 };
// What the row shows: the verb's word as it is, off, on, and the two at work.
enum { SETTINGS_SHOWN_WORD = 0, SETTINGS_SHOWN_OFF = 1, SETTINGS_SHOWN_ON = 2, SETTINGS_SHOWN_STARTING = 3, SETTINGS_SHOWN_STOPPING = 4 };
// What is said of it as it turns so: nothing, did not start (the person's turn), is not running (by itself).
enum { SETTINGS_SAY_NOTHING = 0, SETTINGS_SAY_DID_NOT_START = 1, SETTINGS_SAY_NOT_RUNNING = 2 };

struct settings_ran
{
        unsigned char shown, say;
        int down; // shown off though its word is on: what it starts does not run
};

/*
        asked: the person's turn that this reading is the read back of, or that waits for one (ran UNREAD); ran: what the reading said;
        was_down: the reading before was down; refused: the turn's own verb failed (its line stands in the status).
*/
static inline struct settings_ran settings_state_reduce(unsigned int asked, unsigned int ran, int was_down, int refused)
{
        struct settings_ran out = {SETTINGS_SHOWN_WORD, SETTINGS_SAY_NOTHING, 0};

        if (ran == SETTINGS_RAN_UNREAD)
                out.shown = asked == SETTINGS_ASKED_ON    ? SETTINGS_SHOWN_STARTING
                            : asked == SETTINGS_ASKED_OFF ? SETTINGS_SHOWN_STOPPING
                                                          : SETTINGS_SHOWN_WORD;
        else if (ran == SETTINGS_RAN_ON)
                out.shown = SETTINGS_SHOWN_ON;
        else if (ran == SETTINGS_RAN_OFF)
                out.shown = SETTINGS_SHOWN_OFF;
        else if (ran == SETTINGS_RAN_DOWN)
        {
                out.shown = SETTINGS_SHOWN_OFF, out.down = 1;
                if (asked == SETTINGS_ASKED_ON)
                        out.say = refused ? SETTINGS_SAY_NOTHING : SETTINGS_SAY_DID_NOT_START;
                else if (asked == SETTINGS_ASKED_NONE && !was_down)
                        out.say = SETTINGS_SAY_NOT_RUNNING;
        }
        return out;
}

// Whether the word a switch shows is on: on, and its turn on at work.
static inline int settings_state_on(unsigned int shown) { return shown == SETTINGS_SHOWN_ON || shown == SETTINGS_SHOWN_STARTING; }

/*
        Whether a line (the one the switch's word is on, its label taken off) says down, and why: what follows the words, past the blanks
        and the stops between (, ; :), into why, cut to room. The words are found where they start the line or follow a blank, a comma or
        a semicolon, as a row's key is.
*/
static inline int settings_state_down(const char *line, unsigned long length, const char *down, char *why, unsigned long room)
{
        unsigned long size = 0, at, made = 0;

        if (room)
                why[0] = 0;
        if (!down || !down[0])
                return 0;
        while (down[size])
                size++;
        for (at = 0; at + size <= length; at++)
        {
                unsigned long k = 0;

                if (at && line[at - 1] != ' ' && line[at - 1] != ',' && line[at - 1] != ';')
                        continue;
                while (k < size && line[at + k] == down[k])
                        k++;
                if (k < size)
                        continue;
                for (at += size; at < length && (line[at] == ' ' || line[at] == ',' || line[at] == ';' || line[at] == ':'); at++)
                        ;
                while (at < length && line[at] && made + 1 < room)
                        why[made++] = line[at++];
                while (made && why[made - 1] == ' ')
                        made--;
                if (room)
                        why[made] = 0;
                return 1;
        }
        return 0;
}

#endif
