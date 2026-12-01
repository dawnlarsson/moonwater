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
        What a press of a switch that is down sends: on (true) or off. The row shows off and its word is on, and the machine starts what
        the word starts whenever it can (the SSH server is tried again at every backoff, the listener at every start). A switch turns
        from what it shows, so a press there sent on again, and the row had no way to take the word back: the person saw off, pressed,
        saw off, and the server came up by itself once what stopped it was gone. So a press of a row that is down is the person's off:
        the word is taken back, and what stood in the banner goes with it; the press after that is on, and the verb tries again. Only a
        press that says on by itself (way above 1, as settings_next reads it) asks again at once.
*/
static inline int settings_state_down_press_on(int way) { return way > 1; }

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

/*
        The banner: what the command line says is wrong, said at the top of the page as long as it stands, and on the row it concerns.
        Each is a line of the verb's own (or the switch's not running above), kept with the row it concerns, the reading that said it
        (its owner: a row's reading, a verb the window ran, the compositor's issue board) and how bad it is:

          a warning    a line of waterlink's with its tag (NET-SUBNET: ..., GROUP-KEY: ...) or a status's refusal (binaries refused: ...)
          an error     the line of a verb the window ran that failed
          blocking     something the person turned on that does not run (the switch's down, a radio blocked though it is switched on)

        A reading says again what still stands and the rest clears (settings_alarms_begin, _put, _end); one the person dismissed stays
        dismissed while it stands, and the next refresh of the page (a change, or the page opened) shows it again if it still does.
*/
#define SETTINGS_ALARM_TEXT 240
enum { SETTINGS_ALARM_WARNING = 0, SETTINGS_ALARM_ERROR = 1, SETTINGS_ALARM_BLOCKING = 2 };
enum { SETTINGS_FROM_READING = 0, SETTINGS_FROM_VERB = 1, SETTINGS_FROM_BOARD = 2 };

struct settings_alarm
{
        int row, owner;                      // the row it concerns, and the one whose reading said it
        unsigned char from, kind, dismissed, seen;
        unsigned long long since;            // when it began to stand
        char text[SETTINGS_ALARM_TEXT];
};

/*
        Whether two lines say the same thing: the same words, a count as any count (has not answered in 12 seconds is in 13 a reading
        later), so a line that counts stands as one, and its dismissal and its start with it. A count is a number apart from the words
        round it; the numbers of an address (10.0.0.5:4433) are its words, so two places are two lines. Up to the room a line is kept in.
*/
static inline unsigned long settings_state_count(const char *text, unsigned long at)
{
        unsigned long stop = at;

        if (text[at] < '0' || text[at] > '9' || (at && (text[at - 1] == '.' || text[at - 1] == ':' || (text[at - 1] >= '0' && text[at - 1] <= '9'))))
                return 0;
        while (stop + 1 < SETTINGS_ALARM_TEXT && text[stop] >= '0' && text[stop] <= '9')
                stop++;
        return text[stop] == '.' || text[stop] == ':' ? 0 : stop - at;
}

static inline int settings_state_same(const char *a, const char *b)
{
        unsigned long i = 0, j = 0;

        while (i + 1 < SETTINGS_ALARM_TEXT && j + 1 < SETTINGS_ALARM_TEXT && a[i] && b[j])
        {
                unsigned long ca = settings_state_count(a, i), cb = settings_state_count(b, j);

                if (ca && cb)
                {
                        i += ca, j += cb;
                        continue;
                }
                if (a[i] != b[j])
                        return 0;
                i++, j++;
        }
        return (!a[i] || i + 1 >= SETTINGS_ALARM_TEXT) && (!b[j] || j + 1 >= SETTINGS_ALARM_TEXT);
}

// A reading of owner from one source begins: what it said before is unseen until it says it again.
static inline void settings_alarms_begin(struct settings_alarm *list, unsigned long count, int owner, unsigned int from)
{
        for (unsigned long at = 0; at < count; at++)
                if (list[at].owner == owner && list[at].from == from)
                        list[at].seen = 0;
}

/*
        One thing the reading says: kept as it stood (its dismissal and its start, the worse of the two kinds) when it stood already,
        else a new one at now. The list has room for one more; the count it has now, *changed set when one came.
*/
static inline unsigned long settings_alarms_put(struct settings_alarm *list, unsigned long count, int row, int owner, unsigned int from,
                                                unsigned int kind, const char *text, unsigned long long now, int *changed)
{
        struct settings_alarm *a;
        unsigned long made = 0;

        if (!text || !text[0])
                return count;
        for (unsigned long at = 0; at < count; at++)
                if (list[at].owner == owner && list[at].from == from && list[at].row == row && settings_state_same(list[at].text, text))
                {
                        // Its numbers as they are now; the line is laid again with the next change (no change is made of a count).
                        while (text[made] && made + 1 < SETTINGS_ALARM_TEXT)
                                list[at].text[made] = text[made], made++;
                        list[at].text[made] = 0, list[at].seen = 1;
                        if (kind > list[at].kind)
                                list[at].kind = (unsigned char)kind, *changed = 1;
                        return count;
                }
        a = &list[count];
        a->row = row, a->owner = owner, a->from = (unsigned char)from, a->kind = (unsigned char)kind, a->dismissed = 0, a->seen = 1, a->since = now;
        while (text[made] && made + 1 < SETTINGS_ALARM_TEXT)
                a->text[made] = text[made], made++;
        a->text[made] = 0;
        *changed = 1;
        return count + 1;
}

// The reading ends: what it did not say again has cleared. The count it has now, *changed set when one went.
static inline unsigned long settings_alarms_end(struct settings_alarm *list, unsigned long count, int owner, unsigned int from, int *changed)
{
        unsigned long kept = 0;

        for (unsigned long at = 0; at < count; at++)
                if (list[at].owner != owner || list[at].from != from || list[at].seen)
                {
                        if (kept != at)
                                list[kept] = list[at];
                        kept++;
                }
        if (kept != count)
                *changed = 1;
        return kept;
}

// The page refreshed: what the person dismissed and still stands is shown again.
static inline int settings_alarms_refresh(struct settings_alarm *list, unsigned long count)
{
        int shown = 0;

        for (unsigned long at = 0; at < count; at++)
                shown |= list[at].dismissed, list[at].dismissed = 0;
        return shown;
}

// The worst of what stands for a row, the person's dismissals aside: its kind and one, or 0 for none.
static inline unsigned int settings_alarms_worst(const struct settings_alarm *list, unsigned long count, int row)
{
        unsigned int worst = 0;

        for (unsigned long at = 0; at < count; at++)
                if (list[at].row == row && list[at].kind + 1u > worst)
                        worst = list[at].kind + 1u;
        return worst;
}

/*
        Whether a line is a warning the command line marks: a tag of capitals joined by hyphens with a colon after it (waterlink's
        LINK_TAG: NET-SUBNET:, GROUP-KEY:), where it starts the line or follows a blank or a bracket, or a word of capitals with a colon
        that starts it (EXPIRED:); never the person's own end of a wait (CANCELLED, STOPPED). Or a status's refusal: a word, then
        refused and a colon (binaries refused: ...). A name a verb prints is letters, digits and hyphens, so none is a tag.
*/
static inline int settings_state_warns(const char *line, unsigned long length)
{
        unsigned long at, stop, word = 0;

        for (at = 0; at < length; at = stop + 1)
        {
                int hyphens = 0, capitals = 0;

                if (at && line[at - 1] != ' ' && line[at - 1] != '(')
                {
                        stop = at;
                        continue;
                }
                for (stop = at; stop < length && ((line[stop] >= 'A' && line[stop] <= 'Z') || (line[stop] == '-' && stop > at)); stop++)
                        hyphens += line[stop] == '-', capitals += line[stop] != '-';
                if (stop < length && line[stop] == ':' && stop > at && line[stop - 1] != '-' &&
                    ((hyphens && capitals >= 4) || (!at && capitals >= 4)))
                {
                        static const char *const own[] = {"CANCELLED", "STOPPED"};
                        int mine = 0;

                        for (unsigned int k = 0; k < sizeof(own) / sizeof(own[0]); k++)
                        {
                                unsigned long n = 0;

                                while (own[k][n] && at + n < stop && line[at + n] == own[k][n])
                                        n++;
                                mine |= !own[k][n] && at + n == stop;
                        }
                        return !mine;
                }
        }
        // A word, then "refused:".
        while (word < length && line[word] != ' ')
                word++;
        return word && word + 9 <= length && line[word] == ' ' && line[word + 1] == 'r' && line[word + 2] == 'e' && line[word + 3] == 'f' &&
               line[word + 4] == 'u' && line[word + 5] == 's' && line[word + 6] == 'e' && line[word + 7] == 'd' && line[word + 8] == ':';
}

/*
        The Security group's Keys table, as moonwater keys says it (src/waterlink/command.c, THE KEYS, and src/sh/host/keys.c): an area's
        line, its word and a colon (waterlink: 3 keys), then a line a key, two blanks and six words a blank or more apart: its id (hexadecimal
        digits), its kind, its name, its state, its fingerprint (- for none) and what may be done with it, the words a comma apart (- for
        none), remove with a ! after it where it is asked at a terminal. The command says what each key takes, so the window offers what the
        line says and keeps no rules of its own; a remove asked at a terminal it does not offer, having none to ask at.
*/
enum { SETTINGS_KEYS_WATERLINK = 0, SETTINGS_KEYS_SSH = 1, SETTINGS_KEYS_TRUST = 2, SETTINGS_KEYS_OTHER = 3, SETTINGS_KEYS_AREAS = 4 };
// The actions, a bit each in this order (the command's keys_action_words).
enum { SETTINGS_KEY_ENABLE = 0, SETTINGS_KEY_DISABLE = 1, SETTINGS_KEY_BLOCK = 2, SETTINGS_KEY_UNBLOCK = 3, SETTINGS_KEY_REMOVE = 4,
       SETTINGS_KEY_EXPORT = 5, SETTINGS_KEY_ACTIONS = 6 };
static const char *const settings_keys_areas[SETTINGS_KEYS_AREAS] = {"waterlink", "ssh", "trust", "other"};
static const char *const settings_keys_actions[SETTINGS_KEY_ACTIONS] = {"enable", "disable", "block", "unblock", "remove", "export"};

struct settings_key_line
{
        char id[16], kind[16], name[64], state[16], fingerprint[72];
        unsigned int actions; // a bit for each action the line says (1 << SETTINGS_KEY_*)
        unsigned int gated;   // and of them, the ones asked at a terminal
};

// Whether a word of a line (length bytes at text) is the word given, whole.
static inline int settings_keys_is(const char *text, unsigned long length, const char *word)
{
        unsigned long at = 0;

        while (at < length && word[at] && text[at] == word[at])
                at++;
        return at == length && !word[at];
}

// The area a line starts, by its word and a colon at its start: its SETTINGS_KEYS_*, or -1 for a line that starts none.
static inline int settings_keys_area(const char *line, unsigned long length)
{
        unsigned long word = 0;

        while (word < length && line[word] != ':' && line[word] != ' ')
                word++;
        if (word == length || line[word] != ':')
                return -1;
        for (int area = 0; area < SETTINGS_KEYS_AREAS; area++)
                if (settings_keys_is(line, word, settings_keys_areas[area]))
                        return area;
        return -1;
}

/*
        A key's line taken apart: true, and its words in out (each cut to its room), for a line of two blanks and six words whose first is
        four to fifteen hexadecimal digits; false for any other line (an area's, the columns' names, a note). An action word the window does
        not know is passed over.
*/
static inline int settings_keys_line(const char *line, unsigned long length, struct settings_key_line *out)
{
        const char *word[6];
        unsigned long size[6], at = 2, count = 0;

        if (length < 3 || line[0] != ' ' || line[1] != ' ' || line[2] == ' ')
                return 0;
        while (at < length && count < 6)
        {
                word[count] = line + at;
                while (at < length && line[at] != ' ')
                        at++;
                size[count] = (unsigned long)(line + at - word[count]);
                count++;
                while (at < length && line[at] == ' ')
                        at++;
        }
        if (count != 6 || at != length || size[0] < 4 || size[0] >= sizeof(out->id))
                return 0;
        for (unsigned long k = 0; k < size[0]; k++)
                if (!((word[0][k] >= '0' && word[0][k] <= '9') || (word[0][k] >= 'a' && word[0][k] <= 'f')))
                        return 0;
        {
                char *const into[5] = {out->id, out->kind, out->name, out->state, out->fingerprint};
                const unsigned long room[5] = {sizeof(out->id), sizeof(out->kind), sizeof(out->name), sizeof(out->state), sizeof(out->fingerprint)};

                for (int w = 0; w < 5; w++)
                {
                        unsigned long kept = size[w] < room[w] ? size[w] : room[w] - 1;

                        for (unsigned long k = 0; k < kept; k++)
                                into[w][k] = word[w][k];
                        into[w][kept] = 0;
                }
        }
        out->actions = out->gated = 0;
        for (unsigned long from = 0; from < size[5];)
        {
                unsigned long stop = from, last;
                int bang;

                while (stop < size[5] && word[5][stop] != ',')
                        stop++;
                last = stop;
                bang = last > from && word[5][last - 1] == '!';
                last -= (unsigned long)bang;
                for (int a = 0; a < SETTINGS_KEY_ACTIONS; a++)
                        if (settings_keys_is(word[5] + from, last - from, settings_keys_actions[a]))
                                out->actions |= 1u << a, out->gated |= bang ? 1u << a : 0u;
                from = stop + 1;
        }
        return 1;
}

// What the window offers for a key: what its line says, less what is asked at a terminal, which the window has none of.
static inline unsigned int settings_keys_offered(const struct settings_key_line *key)
{
        return key->actions & ~key->gated;
}

/*
        A graph's camera (the kit's ui_graph: where the person panned it and how far they zoomed) is the person's once it is set. The mix
        router lists its nodes again at each new page of the sound server's (twice a second when all is quiet, sixty times while anything
        plays), and the camera frames the nodes again only for a node new to the graph: one the list before did not have, which the person
        has put nowhere, so the app sets it in a column of its own where the camera may not show it. A node the list before had keeps the
        camera where it is, put somewhere or not; so does a node gone, and the same nodes in another order. was: the ids of the list before,
        count of them; id: a node of the list now; placed: the person put it somewhere (where it was let go is kept by its id).
*/
static inline int settings_graph_fresh(const unsigned long *was, long count, unsigned long id, int placed)
{
        if (placed)
                return 0;
        for (long at = 0; at < count; at++)
                if (was[at] == id)
                        return 0;
        return 1;
}

#endif
