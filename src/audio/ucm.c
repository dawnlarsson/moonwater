/*
        A sound card's own routing, from the ALSA UCM files (alsa-ucm-conf, in /usr/share/alsa/ucm2), turned into the
        devices of /audio. A phone's ASoC card does not play until its DAPM routes are set (mixer switches and enums such
        as "RX_CODEC_DMA_RX_0 Audio Mixer MultiMedia1" or "SpkrLeft PA"), and the file lists them for each device: Speaker,
        Earpiece, Headphones, Mic, Headset, in a verb (HiFi or Voice Call).

        WHERE THE FILE IS

        The card's file is found as alsa-lib finds it: conf.d/<driver>/<long name>.conf, else conf.d/<driver>/<driver>.conf,
        with the driver and the long name the card says of itself (alsa.c's card info). Between the two, the long name
        with each space an underscore: that is how a phone's image carries it, since the kernel's initramfs list
        (gen_initramfs.sh, gen_init_cpio) ends a name at its first space and a file named with one never reaches the root. Its SectionUseCase entries name the
        verb files (File "/Qualcomm/sdm845/HiFi.conf", relative to the UCM root). A card with no file keeps what it had: its
        PCM devices, and the mixer as alsa.c walks it.

        WHAT IS READ

        The subset the phones' files use: Syntax 2, 3 and 4; blocks, lists and leaves, with dotted and quoted names and
        comments; Include.<id>.File, a fragment merged where the Include is (its lists appended, or put before or after an
        element with Before or After); Define, and the substitutions ${CardId}, ${CardNumber}, ${CardDriver}, ${CardName},
        ${CardLongName} and ${var:NAME}. Of a verb: its EnableSequence and DisableSequence. Of a device: its PlaybackPCM or
        CapturePCM (hw:<this card>,<n>), its mixer element, its volume control (PlaybackVolume or CaptureVolume, else the
        element's Playback or Capture Volume), its JackControl, its priority, and its own sequences. The card's
        FixedBootSequence, BootSequence and SectionDefaults run once, when the card is first routed. A sequence is cset
        "name='<control>' <value>" lines, run in order on the card's mixer.

        WHAT IS NOT READ (each one is logged once per load)

        If and Condition blocks, exec and cfg-save (alsa-lib's shell and config writes), sleep, an Include of alsa-lib's own
        files under /lib (boot commands and config saves), a cset by numid, a substitution this reader does not know, a PCM
        with no device number or of another card. A device with no PCM is not listed. A device of a later verb with the
        name of an earlier one is kept and routed with its own verb; of each name and direction only the first is listed.

        WHAT IT DOES TO THE CARD

        Only the card's mixer, through the calls alsa.c makes. A route is a verb and one output and one input: choosing a
        device runs its verb's EnableSequence if the verb is not on, then the device's EnableSequence, then sets its volume
        control to 0 dB (the top of the control where it has no scale), unless the sequence writes that control, after the
        previous device of its direction is turned off. A verb switch turns both devices and the verb off first, then puts
        back on the device of each direction that belongs to the new verb.

        A plugged jack ranks above a device with no jack (AUDIO_UCM_JACK_RANK over AUDIO_UCM_PLAY_RANK), an unplugged one
        below it. The card's control device is subscribed to value events for the jack controls, so a jack's change wakes
        the sound server, which picks the output again. A route of a card that has a UCM file is made by this reader alone:
        the sound server does not set the card's mixer for it (audio_mixer_prepare is told the card is routed).

        Nothing here runs on a PC: audio_ucm_load answers 0 unless the machine is a handset or a tablet (machine.h).

        The reader has no fixed sizes: texts, nodes, operations, devices and controls grow as the files need them, through
        audio_rows_fit. Blocks nest at most AUDIO_UCM_DEPTH deep and a dotted name has at most AUDIO_UCM_PARTS parts, which
        bound the recursion and the stack of one statement: a file that nests past either is refused, and an Include chain
        past the depth is noted and stops there.
*/
#ifndef AUDIO_UCM_INCLUDED
#define AUDIO_UCM_INCLUDED

#ifndef AUDIO_ALSA_INCLUDED
#error "ucm.c follows alsa.c, whose mixer calls and control ids it uses"
#endif

#ifndef AUDIO_UCM_ROOT
#define AUDIO_UCM_ROOT "/usr/share/alsa/ucm2"
#endif
#define AUDIO_UCM_PATH 384   // the longest path the reader builds; a longer one is refused
#define AUDIO_UCM_DEPTH 24   // how deeply blocks nest (a verb file nests four deep)
#define AUDIO_UCM_PARTS 8    // the parts of one dotted name (Include.wcde.File has three)
#define AUDIO_UCM_CHUNK 4096 // what one read of a file asks for
#define AUDIO_UCM_VALUE 64   // a control's value as a sequence writes it, NUL included
#define AUDIO_UCM_NAME 44    // a control's name, as the kernel keeps it
#define AUDIO_UCM_NUMBER 24  // the most text a number in a file is read from
#define AUDIO_UCM_PLAY_RANK 6 // a device that plays, with no jack or with something in its jack
#define AUDIO_UCM_JACK_RANK 7 // a device whose jack has something in it: a headset or a speaker put in is what was meant, so above the speaker

#define AUDIO_UCM_BLOCK 1
#define AUDIO_UCM_LIST 2
#define AUDIO_UCM_LEAF 3
#define AUDIO_UCM_ITEM 4

#define AUDIO_UCM_T_WORD 1
#define AUDIO_UCM_T_TEXT 2
#define AUDIO_UCM_T_DOT 3
#define AUDIO_UCM_T_OPEN 4
#define AUDIO_UCM_T_CLOSE 5
#define AUDIO_UCM_T_LIST_OPEN 6
#define AUDIO_UCM_T_LIST_CLOSE 7
#define AUDIO_UCM_T_END 8
#define AUDIO_UCM_T_BAD 9

static void audio_rows_fit(void **table, long *room, long want, long size);

/* ---- what is read ---- */

// A node of a file as it was written: a block (its children are its statements), a list (its children are items), a leaf
// (its value is the text after the name), or an item of a list (its key is the command and its value the argument).
struct audio_ucm_node
{
        int kind;
        long key, key_length;     // the name in the arena (-1 for an item with no command)
        long value, value_length; // a leaf's text, or an item's argument (-1 for none)
        long first, last, next;   // children and sibling, by index (-1 for none)
        long line;
};

// A run of operations: ops first .. first + count - 1.
struct audio_ucm_span
{
        long first, count;
};

// One cset: a control's name and the value to write to it (NUL-terminated copies in the arena, expanded).
struct audio_ucm_op
{
        long name, name_length, value, value_length;
};

struct audio_ucm_verb
{
        long name;
        struct audio_ucm_span enable, disable;
};

// A device of a verb: a playback device (output) or a capture device (input), by the PCM it is on.
struct audio_ucm_device
{
        long name;
        long verb;                // index into the verbs (0 is the card's first verb, its default)
        int output;               // 1 plays (PlaybackPCM), 0 records (CapturePCM)
        long pcm;                 // the card's PCM device number
        long mixer;               // PlaybackMixerElem or CaptureMixerElem, or -1
        long jack;                // JackControl's control name, or -1
        long volume, volume_index; // the control its level is set on (PlaybackVolume, CaptureVolume, or the element's volume), or -1; its index
        int volume_named;         // 1 when the file names the control (PlaybackVolume or CaptureVolume), 0 when it is the element's (its absence is no failure)
        long priority;            // the higher is preferred when the choice is otherwise even
        struct audio_ucm_span enable, disable;
};

struct audio_ucm_text
{
        long at, length;
};

struct audio_ucm_pair
{
        long name, name_length, value, value_length;
};

struct audio_ucm_note
{
        long text, file, line;    // the message (NUL-terminated, in the arena), the file's path (or -1) and its line (or 0)
};

// One card's routing. state: 0 not read yet, 1 read and usable, -1 read and not usable (no file, or nothing it could use).
struct audio_ucm
{
        int state;
        long reported;                    // notes already handed to the log
        long number;
        struct audio_ucm_text id, driver, name, longname, number_text;
        unsigned char *text;      // the arena: file texts, names and expansions, all by offset
        long text_used, text_room;
        struct audio_ucm_node *node;
        long nodes, nodes_room;
        struct audio_ucm_verb *verb;
        long verbs, verbs_room;
        struct audio_ucm_device *device;
        long devices, devices_room;
        struct audio_ucm_op *op;
        long ops, ops_room;
        struct audio_ucm_pair *define;
        long defines, defines_room;
        struct audio_ucm_note *note;
        long notes, notes_room;
        struct audio_ctl_id *ctl;         // the card's controls, listed for a route
        long ctls, ctls_room;
        struct audio_ucm_span init;       // the card's start-up sequences
        int started;
        long active_verb, active_output, active_input;
        int events_on;                    // the card's control device is open and subscribed to its value changes (its jacks)
        long events_fd;
        long failed;                      // writes of the routes that did not take, since the last route
        char failed_name[AUDIO_UCM_VALUE]; // the first control of those
};

static struct audio_ucm audio_ucm_cards[AUDIO_ALSA_CARDS];

/* ---- the arena ---- */

static void audio_ucm_room(struct audio_ucm *m, long bytes)
{
        audio_rows_fit((void **)&m->text, &m->text_room, m->text_used + bytes, 1);
}

static void ucm_add_text(struct audio_ucm *m, const char *text, long length)
{
        audio_ucm_room(m, length);
        memory_copy(m->text + m->text_used, text, (positive)length);
        m->text_used += length;
}

// Copies bytes of the arena by offset, so the copy is right when the arena has grown to take it.
static void ucm_add_arena(struct audio_ucm *m, long at, long length)
{
        audio_ucm_room(m, length);
        memory_copy(m->text + m->text_used, m->text + at, (positive)length);
        m->text_used += length;
}

static void ucm_add_byte(struct audio_ucm *m, unsigned char c)
{
        audio_ucm_room(m, 1);
        m->text[m->text_used++] = c;
}

// Ends the text begun at start with a NUL, and answers where it begins.
static long ucm_end_text(struct audio_ucm *m, long start)
{
        ucm_add_byte(m, 0);
        return start;
}

static long ucm_put_text(struct audio_ucm *m, const char *text)
{
        long start = m->text_used;

        ucm_add_text(m, text, (long)string_length((string_address)text));
        return ucm_end_text(m, start);
}

static long ucm_copy_nul(struct audio_ucm *m, long at, long length)
{
        long start = m->text_used;

        ucm_add_arena(m, at, length);
        return ucm_end_text(m, start);
}

static struct audio_ucm_text ucm_text(struct audio_ucm *m, const char *text)
{
        struct audio_ucm_text t;

        t.at = ucm_put_text(m, text);
        t.length = (long)string_length((string_address)text);
        return t;
}

// Does the arena text at the span say the word.
static int ucm_is(const struct audio_ucm *m, long at, long length, const char *word)
{
        long n = (long)string_length((string_address)word);

        return at >= 0 && length == n && memory_compare(m->text + at, word, (positive)n) == 0;
}

static int ucm_same(const struct audio_ucm *m, long a, long a_length, long b, long b_length)
{
        return a >= 0 && b >= 0 && a_length == b_length && memory_compare(m->text + a, m->text + b, (positive)a_length) == 0;
}

static int ucm_text_is(const struct audio_ucm *m, long at, const char *text)
{
        return at >= 0 && string_compare((string_address)(m->text + at), (string_address)text) == 0;
}

/* ---- the nodes ---- */

static long ucm_node(struct audio_ucm *m, int kind, long key, long key_length, long line)
{
        struct audio_ucm_node *n;

        audio_rows_fit((void **)&m->node, &m->nodes_room, m->nodes + 1, (long)sizeof(*m->node));
        n = m->node + m->nodes;
        n->kind = kind;
        n->key = key;
        n->key_length = key_length;
        n->value = -1;
        n->value_length = 0;
        n->first = n->last = n->next = -1;
        n->line = line;
        return m->nodes++;
}

static void ucm_append(struct audio_ucm *m, long parent, long child)
{
        m->node[child].next = -1;
        if (m->node[parent].last < 0)
                m->node[parent].first = child;
        else
                m->node[m->node[parent].last].next = child;
        m->node[parent].last = child;
}

// Inserts a node after anchor in a list's children (at the head when anchor is -1).
static void ucm_insert_after(struct audio_ucm *m, long list, long anchor, long item)
{
        if (anchor < 0)
        {
                m->node[item].next = m->node[list].first;
                m->node[list].first = item;
                if (m->node[list].last < 0)
                        m->node[list].last = item;
                return;
        }
        m->node[item].next = m->node[anchor].next;
        m->node[anchor].next = item;
        if (m->node[list].last == anchor)
                m->node[list].last = item;
}

// The child of a node with this name, of this kind (or any kind, when the kind is negative), or -1.
static long ucm_find(const struct audio_ucm *m, long parent, const char *word, int kind)
{
        for (long c = m->node[parent].first; c >= 0; c = m->node[c].next)
                if ((kind < 0 || m->node[c].kind == kind) && ucm_is(m, m->node[c].key, m->node[c].key_length, word))
                        return c;
        return -1;
}

// The same, with the name given as arena text.
static long ucm_find_span(const struct audio_ucm *m, long parent, long key, long key_length, int kind)
{
        for (long c = m->node[parent].first; c >= 0; c = m->node[c].next)
                if (m->node[c].kind == kind && ucm_same(m, m->node[c].key, m->node[c].key_length, key, key_length))
                        return c;
        return -1;
}

// The child of a node with this name and kind, made and appended when it is not there.
static long ucm_child_or_make(struct audio_ucm *m, long parent, long key, long key_length, int kind, long line)
{
        long c = ucm_find_span(m, parent, key, key_length, kind);

        if (c >= 0)
                return c;
        c = ucm_node(m, kind, key, key_length, line);
        ucm_append(m, parent, c);
        return c;
}

/* ---- the lexer ---- */

struct audio_ucm_lex
{
        long at, stop, line, file;
};

struct audio_ucm_token
{
        int kind;
        long at, length, line;
};

static int ucm_blank(unsigned char c)
{
        return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
}

// A bare word ends at a blank, a bracket, a dot (which joins names), a quote or a comment's #.
static int ucm_word_break(unsigned char c)
{
        return ucm_blank(c) || c == '{' || c == '}' || c == '[' || c == ']' || c == '.' || c == '"' || c == '#';
}

// The token a one-character mark is, or 0 for a character that begins a word or a text.
static int ucm_mark(unsigned char c)
{
        if (c == '.')
                return AUDIO_UCM_T_DOT;
        if (c == '{')
                return AUDIO_UCM_T_OPEN;
        if (c == '}')
                return AUDIO_UCM_T_CLOSE;
        if (c == '[')
                return AUDIO_UCM_T_LIST_OPEN;
        if (c == ']')
                return AUDIO_UCM_T_LIST_CLOSE;
        return 0;
}

// Skips the blanks and the comments (from # to the line's end) before the next token.
static void ucm_skip(const struct audio_ucm *m, struct audio_ucm_lex *lx)
{
        for (;;)
        {
                while (lx->at < lx->stop && ucm_blank(m->text[lx->at]))
                {
                        if (m->text[lx->at] == '\n')
                                lx->line++;
                        lx->at++;
                }
                if (lx->at >= lx->stop || m->text[lx->at] != '#')
                        return;
                while (lx->at < lx->stop && m->text[lx->at] != '\n')
                        lx->at++;
        }
}

// A quoted text: its span is inside the quotes. A quote that is never closed is a bad token.
static void ucm_quoted(const struct audio_ucm *m, struct audio_ucm_lex *lx, struct audio_ucm_token *t)
{
        long close = lx->at + 1;

        while (close < lx->stop && m->text[close] != '"')
                close++;
        if (close >= lx->stop)
        {
                t->kind = AUDIO_UCM_T_BAD;
                return;
        }
        t->kind = AUDIO_UCM_T_TEXT;
        t->at = lx->at + 1;
        t->length = close - lx->at - 1;
        lx->at = close + 1;
}

static void ucm_next(const struct audio_ucm *m, struct audio_ucm_lex *lx, struct audio_ucm_token *t)
{
        long start;

        ucm_skip(m, lx);
        t->line = lx->line;
        t->at = lx->at;
        t->length = 0;
        if (lx->at >= lx->stop)
        {
                t->kind = AUDIO_UCM_T_END;
                return;
        }
        if (ucm_mark(m->text[lx->at]))
        {
                t->kind = ucm_mark(m->text[lx->at]);
                lx->at++;
                return;
        }
        if (m->text[lx->at] == '"')
        {
                ucm_quoted(m, lx, t);
                return;
        }
        start = lx->at;
        while (lx->at < lx->stop && !ucm_word_break(m->text[lx->at]))
                lx->at++;
        t->kind = lx->at == start ? AUDIO_UCM_T_BAD : AUDIO_UCM_T_WORD;
        t->at = start;
        t->length = lx->at - start;
}

static void ucm_peek(const struct audio_ucm *m, const struct audio_ucm_lex *lx, struct audio_ucm_token *t)
{
        struct audio_ucm_lex copy = *lx;

        ucm_next(m, &copy, t);
}

/* ---- notes: what was not read, kept for the log ---- */

// Keeps a message: its head, the arena text at (when at is not negative, for length bytes), and its tail. file and line say where.
static void ucm_note(struct audio_ucm *m, const char *head, long at, long length, const char *tail, long file, long line)
{
        long start = m->text_used;

        ucm_add_text(m, head, (long)string_length((string_address)head));
        if (at >= 0)
                ucm_add_arena(m, at, length);
        ucm_add_text(m, tail, (long)string_length((string_address)tail));
        audio_rows_fit((void **)&m->note, &m->notes_room, m->notes + 1, (long)sizeof(*m->note));
        m->note[m->notes].text = ucm_end_text(m, start);
        m->note[m->notes].file = file;
        m->note[m->notes].line = line;
        m->notes++;
}

/* ---- the parser ---- */

static int ucm_block(struct audio_ucm *m, struct audio_ucm_lex *lx, long node, int depth);

// A list's items: a command and its argument (cset "name='X' 1"), or a bare text. Answers 0, or -1 for a syntax error.
static int ucm_list(struct audio_ucm *m, struct audio_ucm_lex *lx, long list)
{
        struct audio_ucm_token t, arg;

        for (;;)
        {
                long item;

                ucm_next(m, lx, &t);
                if (t.kind == AUDIO_UCM_T_LIST_CLOSE)
                        return 0;
                if (t.kind == AUDIO_UCM_T_TEXT)
                {
                        item = ucm_node(m, AUDIO_UCM_ITEM, -1, 0, t.line);
                        m->node[item].value = t.at;
                        m->node[item].value_length = t.length;
                }
                else if (t.kind == AUDIO_UCM_T_WORD)
                {
                        ucm_next(m, lx, &arg);
                        if (arg.kind != AUDIO_UCM_T_TEXT && arg.kind != AUDIO_UCM_T_WORD)
                                return -1;
                        item = ucm_node(m, AUDIO_UCM_ITEM, t.at, t.length, t.line);
                        m->node[item].value = arg.at;
                        m->node[item].value_length = arg.length;
                }
                else
                        return -1;
                ucm_append(m, list, item);
        }
}

// What follows a statement's name: a block, a list, or a leaf's text. Answers 0, or -1 for a syntax error.
static int ucm_value(struct audio_ucm *m, struct audio_ucm_lex *lx, long target, const struct audio_ucm_token *t, int depth)
{
        if (t->kind == AUDIO_UCM_T_OPEN)
                return depth >= AUDIO_UCM_DEPTH ? -1 : ucm_block(m, lx, target, depth + 1);
        if (t->kind == AUDIO_UCM_T_LIST_OPEN)
                return ucm_list(m, lx, target);
        if (t->kind == AUDIO_UCM_T_TEXT || t->kind == AUDIO_UCM_T_WORD)
        {
                m->node[target].value = t->at;
                m->node[target].value_length = t->length;
                return 0;
        }
        return -1;
}

// One statement: a dotted name, then its value. Each part but the last is a block; the last holds the value.
static int ucm_statement(struct audio_ucm *m, struct audio_ucm_lex *lx, long parent, int depth)
{
        struct audio_ucm_token t, part[AUDIO_UCM_PARTS];
        long count = 0, cur = parent, target;
        int kind;

        for (;;)
        {
                ucm_next(m, lx, &t);
                if ((t.kind != AUDIO_UCM_T_WORD && t.kind != AUDIO_UCM_T_TEXT) || count == AUDIO_UCM_PARTS)
                        return -1;
                part[count++] = t;
                ucm_peek(m, lx, &t);
                if (t.kind != AUDIO_UCM_T_DOT)
                        break;
                ucm_next(m, lx, &t);
        }
        for (long i = 0; i + 1 < count; i++)
                cur = ucm_child_or_make(m, cur, part[i].at, part[i].length, AUDIO_UCM_BLOCK, part[i].line);
        ucm_next(m, lx, &t);
        kind = t.kind == AUDIO_UCM_T_OPEN ? AUDIO_UCM_BLOCK : t.kind == AUDIO_UCM_T_LIST_OPEN ? AUDIO_UCM_LIST : AUDIO_UCM_LEAF;
        target = ucm_child_or_make(m, cur, part[count - 1].at, part[count - 1].length, kind, part[count - 1].line);
        return ucm_value(m, lx, target, &t, depth);
}

// Statements until the block's close, or the file's end at depth 0. Answers 0, or -1 for a syntax error.
static int ucm_block(struct audio_ucm *m, struct audio_ucm_lex *lx, long node, int depth)
{
        struct audio_ucm_token t;

        for (;;)
        {
                ucm_peek(m, lx, &t);
                if (t.kind == AUDIO_UCM_T_CLOSE)
                {
                        ucm_next(m, lx, &t);
                        return depth > 0 ? 0 : -1;
                }
                if (t.kind == AUDIO_UCM_T_END)
                        return depth == 0 ? 0 : -1;
                if (ucm_statement(m, lx, node, depth) < 0)
                        return -1;
        }
}

// Parses a file's text into a block of its own. Answers the block's node, or -1 when the file does not parse.
static long ucm_parse(struct audio_ucm *m, long at, long length, long file)
{
        struct audio_ucm_lex lx;
        long root;

        lx.at = at;
        lx.stop = at + length;
        lx.line = 1;
        lx.file = file;
        root = ucm_node(m, AUDIO_UCM_BLOCK, -1, 0, 1);
        if (ucm_block(m, &lx, root, 0) < 0)
        {
                ucm_note(m, "not read: the file does not parse, at line ", -1, 0, "", file, lx.line);
                return -1;
        }
        return root;
}

/* ---- numbers and substitutions ---- */

// A decimal number: an optional minus, then digits that make up the whole text (length bytes). 0 with its value, or -1 when the text
// is not one, or has more digits than a long holds (no number in a card's file has that many).
static int ucm_digits(const char *text, long length, long *value)
{
        long sign = 1, at = 0;
        positive used = 0, number;

        if (length > 0 && text[0] == '-')
        {
                sign = -1;
                at = 1;
        }
        if (at >= length || length - at > 18)
                return -1;
        number = string_digits_max((string_address)(text + at), (positive)(length - at), &used);
        if (used != (positive)(length - at))
                return -1;
        *value = sign * (long)number;
        return 0;
}

// The same, read from the arena text at an offset.
static int ucm_number(const struct audio_ucm *m, long at, long length, long *value)
{
        char digits[AUDIO_UCM_NUMBER];

        if (length <= 0 || length >= AUDIO_UCM_NUMBER)
                return -1;
        memory_copy(digits, m->text + at, (positive)length);
        return ucm_digits(digits, length, value);
}

// A number as decimal text, NUL-terminated, into to.
static void ucm_number_text(long value, char *to, long room)
{
        char digits[AUDIO_UCM_NUMBER];
        unsigned long v = value < 0 ? 0ul - (unsigned long)value : (unsigned long)value;
        long count = 0, at = 0;

        do
        {
                digits[count++] = (char)('0' + v % 10);
                v /= 10;
        } while (v > 0 && count < AUDIO_UCM_NUMBER);
        if (value < 0 && at < room - 1)
                to[at++] = '-';
        while (count > 0 && at < room - 1)
                to[at++] = digits[--count];
        to[at] = 0;
}

// The value of a define, by the name at (length bytes). 1 when there is one.
static int ucm_define(const struct audio_ucm *m, long at, long length, long *out, long *out_length)
{
        for (long d = 0; d < m->defines; d++)
                if (ucm_same(m, m->define[d].name, m->define[d].name_length, at, length))
                {
                        *out = m->define[d].value;
                        *out_length = m->define[d].value_length;
                        return 1;
                }
        return 0;
}

// The text a ${...} name stands for, as arena text (out, with its length). 1 for a name this reads, 0 for any other.
static int ucm_substitute(const struct audio_ucm *m, long at, long length, long *out, long *out_length)
{
        struct audio_ucm_text t;

        if (length > 4 && memory_compare(m->text + at, "var:", 4) == 0)
                return ucm_define(m, at + 4, length - 4, out, out_length);
        if (ucm_is(m, at, length, "CardId"))
                t = m->id;
        else if (ucm_is(m, at, length, "CardNumber"))
                t = m->number_text;
        else if (ucm_is(m, at, length, "CardDriver"))
                t = m->driver;
        else if (ucm_is(m, at, length, "CardName"))
                t = m->name;
        else if (ucm_is(m, at, length, "CardLongName"))
                t = m->longname;
        else
                return 0;
        *out = t.at;
        *out_length = t.length;
        return 1;
}

// The index of the } that closes a substitution, between from and end, or -1.
static long ucm_close(const struct audio_ucm *m, long from, long stop)
{
        for (long k = from; k < stop; k++)
                if (m->text[k] == '}')
                        return k;
        return -1;
}

// The text with its substitutions replaced, appended to the arena and NUL-terminated: its start, and its length in out_length.
// -1 when it holds a substitution this reader does not know (a note says which file and line).
static long ucm_expand(struct audio_ucm *m, long at, long length, long file, long line, long *out_length)
{
        long start = m->text_used;

        for (long i = 0; i < length; i++)
        {
                long close = -1, piece = 0, piece_length = 0;

                if (m->text[at + i] != '$')
                {
                        ucm_add_byte(m, m->text[at + i]);
                        continue;
                }
                if (i + 1 < length && m->text[at + i + 1] == '{')
                        close = ucm_close(m, at + i + 2, at + length);
                if (close < 0 || !ucm_substitute(m, at + i + 2, close - (at + i + 2), &piece, &piece_length))
                {
                        ucm_note(m, "not read: a substitution this reader does not know, in ", at, length, "", file, line);
                        return -1;
                }
                ucm_add_arena(m, piece, piece_length);
                i = close - at;
        }
        *out_length = m->text_used - start;
        return ucm_end_text(m, start);
}

/* ---- reading the files ---- */

// Appends a piece to a path being made. -1 when it would not fit (the path is then as it was).
static int ucm_cat(char *to, long room, const char *piece)
{
        long at = (long)string_length((string_address)to), n = (long)string_length((string_address)piece);

        if (at + n >= room)
                return -1;
        memory_copy(to + at, piece, (positive)(n + 1));
        return 0;
}

// A path of the card's file under the UCM root: conf.d/<driver>/<name><suffix>. -1 when it would not fit.
static int ucm_card_path(char *path, long room, const char *driver, const char *name, const char *suffix)
{
        path[0] = 0;
        if (ucm_cat(path, room, AUDIO_UCM_ROOT) < 0 || ucm_cat(path, room, "/conf.d/") < 0 || ucm_cat(path, room, driver) < 0)
                return -1;
        if (ucm_cat(path, room, "/") < 0 || ucm_cat(path, room, name) < 0 || ucm_cat(path, room, suffix) < 0)
                return -1;
        return 0;
}

static int ucm_has_slash(const char *text)
{
        for (; *text; text++)
                if (*text == '/')
                        return 1;
        return 0;
}

// A whole file, read into the arena: its start (-1 when it cannot be opened), and its length.
static long ucm_read(struct audio_ucm *m, const char *path, long *length)
{
        long fd = audio_sys_open(path, 0), start = m->text_used;

        if (fd < 0)
                return -1;
        for (;;)
        {
                long n;

                audio_ucm_room(m, AUDIO_UCM_CHUNK);
                n = audio_sys_read((int)fd, m->text + m->text_used, AUDIO_UCM_CHUNK);
                if (n <= 0)
                        break;
                m->text_used += n;
        }
        audio_sys_close((int)fd);
        *length = m->text_used - start;
        return start;
}

// Reads and parses a file: its root block, or -1 when it is not there or does not parse (the parse keeps its own note). A file
// that is not there is noted too, unless quiet (a card's file is looked for in two names, and either may be absent).
static long ucm_load_path(struct audio_ucm *m, const char *path, long *file, int quiet)
{
        long length = 0, at = ucm_read(m, path, &length);

        *file = ucm_put_text(m, path);
        if (at < 0)
        {
                if (!quiet)
                        ucm_note(m, "not read: the file is not there, ", *file, (long)string_length((string_address)path), "", *file, 0);
                return -1;
        }
        return ucm_parse(m, at, length, *file);
}

/* ---- merging the fragments ---- */

static void ucm_resolve(struct audio_ucm *m, long node, long file, int depth);

// The child at index of a list, or -1.
static long ucm_element(const struct audio_ucm *m, long list, long index)
{
        long c = m->node[list].first;

        for (long i = 0; c >= 0 && i < index; i++)
                c = m->node[c].next;
        return c;
}

// The child before target in a list, or -1 when target is the first.
static long ucm_before(const struct audio_ucm *m, long list, long target)
{
        long c = m->node[list].first, previous = -1;

        while (c >= 0 && c != target)
        {
                previous = c;
                c = m->node[c].next;
        }
        return previous;
}

// Moves the items of src (a list) into dst: at its end, or before or after the element at index, when there is one.
static void ucm_splice(struct audio_ucm *m, long dst, long src, long index, int after)
{
        long anchor = m->node[dst].last, item = m->node[src].first, target = index >= 0 ? ucm_element(m, dst, index) : -1;

        if (target >= 0)
                anchor = after ? target : ucm_before(m, dst, target);
        while (item >= 0)
        {
                long next = m->node[item].next;

                ucm_insert_after(m, dst, anchor, item);
                anchor = item;
                item = next;
        }
        m->node[src].first = m->node[src].last = -1;
}

// The position an Include gives a key: the index written for it in the Include's Before block (or its After block). 1 when it has one.
static int ucm_place(const struct audio_ucm *m, long include, long key, long key_length, long *index, int *after)
{
        for (int side = 0; side < 2; side++)
        {
                long block = ucm_find(m, include, side ? "After" : "Before", AUDIO_UCM_BLOCK), leaf;

                leaf = block >= 0 ? ucm_find_span(m, block, key, key_length, AUDIO_UCM_LEAF) : -1;
                if (leaf >= 0 && ucm_number(m, m->node[leaf].value, m->node[leaf].value_length, index) == 0)
                {
                        *after = side;
                        return 1;
                }
        }
        return 0;
}

// Merges a fragment's children into dst. A leaf takes the fragment's value; a block is merged into the block of its name; a list
// has its items spliced in (where the Include puts them, when it does); anything else is appended.
static void ucm_merge(struct audio_ucm *m, long dst, long src, long include, int depth)
{
        long child = m->node[src].first;

        while (child >= 0)
        {
                long next = m->node[child].next, same, index = -1;
                int after = 0, kind = m->node[child].kind;

                same = ucm_find_span(m, dst, m->node[child].key, m->node[child].key_length, kind);
                if (same < 0)
                        ucm_append(m, dst, child);
                else if (kind == AUDIO_UCM_LEAF)
                {
                        m->node[same].value = m->node[child].value;
                        m->node[same].value_length = m->node[child].value_length;
                }
                else if (kind == AUDIO_UCM_BLOCK)
                {
                        if (depth < AUDIO_UCM_DEPTH)
                                ucm_merge(m, same, child, -1, depth + 1);
                }
                else
                {
                        if (include < 0 || !ucm_place(m, include, m->node[child].key, m->node[child].key_length, &index, &after))
                                index = -1;
                        ucm_splice(m, same, child, index, after);
                }
                child = next;
        }
}

// Takes a child out of its parent's children; previous is the child before it, or -1.
static void ucm_unlink(struct audio_ucm *m, long parent, long previous, long child)
{
        if (previous < 0)
                m->node[parent].first = m->node[child].next;
        else
                m->node[previous].next = m->node[child].next;
        if (m->node[parent].last == child)
                m->node[parent].last = previous;
}

// Merges each Include.<id> block's fragment into dst: its File, expanded, read under the UCM root and resolved in turn.
static void ucm_include(struct audio_ucm *m, long dst, long block, long file, int depth)
{
        if (depth >= AUDIO_UCM_DEPTH)
        {
                ucm_note(m, "not read: an Include nested too deeply, ", -1, 0, "", file, 0);
                return;
        }
        for (long inc = m->node[block].first; inc >= 0; inc = m->node[inc].next)
        {
                long leaf = ucm_find(m, inc, "File", AUDIO_UCM_LEAF), length = 0, path_at, fragment, fragment_file = -1;
                char path[AUDIO_UCM_PATH];

                if (leaf < 0)
                {
                        ucm_note(m, "not read: an Include with no File", -1, 0, "", file, m->node[inc].line);
                        continue;
                }
                path_at = ucm_expand(m, m->node[leaf].value, m->node[leaf].value_length, file, m->node[leaf].line, &length);
                if (path_at < 0)
                        continue;
                if (length >= 4 && memory_compare(m->text + path_at, "/lib", 4) == 0)
                {
                        ucm_note(m, "not read: alsa-lib's own file (boot commands and config saves), ", path_at, length, "", file, m->node[leaf].line);
                        continue;
                }
                path[0] = 0;
                if (ucm_cat(path, sizeof(path), AUDIO_UCM_ROOT) < 0 || ucm_cat(path, sizeof(path), (const char *)(m->text + path_at)) < 0)
                {
                        ucm_note(m, "not read: a path too long, ", path_at, length, "", file, m->node[leaf].line);
                        continue;
                }
                fragment = ucm_load_path(m, path, &fragment_file, 0);
                if (fragment < 0)
                        continue;
                ucm_resolve(m, fragment, fragment_file, depth + 1);
                ucm_merge(m, dst, fragment, inc, depth);
        }
}

// Takes the Include blocks out of a node, merging each one's fragment where it stood, and resolves the blocks under the node.
static void ucm_resolve(struct audio_ucm *m, long node, long file, int depth)
{
        long child = m->node[node].first, previous = -1;

        while (child >= 0)
        {
                long next = m->node[child].next;

                if (m->node[child].kind == AUDIO_UCM_BLOCK && ucm_is(m, m->node[child].key, m->node[child].key_length, "Include"))
                {
                        ucm_include(m, node, child, file, depth);
                        ucm_unlink(m, node, previous, child);
                }
                else
                {
                        if (m->node[child].kind == AUDIO_UCM_BLOCK && depth < AUDIO_UCM_DEPTH)
                                ucm_resolve(m, child, file, depth + 1);
                        previous = child;
                }
                child = next;
        }
}

/* ---- flattening: verbs, devices and sequences ---- */

static void ucm_op_push(struct audio_ucm *m, const struct audio_ucm_op *op)
{
        audio_rows_fit((void **)&m->op, &m->ops_room, m->ops + 1, (long)sizeof(*m->op));
        m->op[m->ops++] = *op;
}

// One cset of the form name='<control>' <value> (the text expanded, length bytes at at). Anything else is noted and not run.
static void ucm_cset(struct audio_ucm *m, long at, long length, long file, long line)
{
        struct audio_ucm_op op;
        long name = at + 6, name_length = 0, value, value_length;

        if (length < 7 || memory_compare(m->text + at, "name='", 6) != 0)
        {
                ucm_note(m, "not read: a cset that is not by name, ", at, length, "", file, line);
                return;
        }
        while (name + name_length < at + length && m->text[name + name_length] != '\'')
                name_length++;
        if (name_length == 0 || name_length > AUDIO_UCM_NAME || name + name_length + 1 >= at + length || m->text[name + name_length + 1] != ' ')
        {
                ucm_note(m, "not read: a cset with no value, or a name too long, ", at, length, "", file, line);
                return;
        }
        value = name + name_length + 2;
        value_length = at + length - value;
        while (value_length > 0 && m->text[value + value_length - 1] == ' ')
                value_length--;
        if (value_length <= 0)
        {
                ucm_note(m, "not read: a cset with an empty value, ", at, length, "", file, line);
                return;
        }
        op.name = ucm_copy_nul(m, name, name_length);
        op.name_length = name_length;
        op.value = ucm_copy_nul(m, value, value_length);
        op.value_length = value_length;
        ucm_op_push(m, &op);
}

// The operations of a list (a sequence): each cset is pushed, and each other command is noted and not run. Answers the run.
static struct audio_ucm_span ucm_sequence(struct audio_ucm *m, long list, long file)
{
        struct audio_ucm_span span;

        span.first = m->ops;
        span.count = 0;
        for (long item = list >= 0 ? m->node[list].first : -1; item >= 0; item = m->node[item].next)
        {
                long expanded = 0, text, line = m->node[item].line;

                if (m->node[item].key < 0)
                {
                        ucm_note(m, "not read: a bare text in a sequence, ", m->node[item].value, m->node[item].value_length, "", file, line);
                        continue;
                }
                if (!ucm_is(m, m->node[item].key, m->node[item].key_length, "cset"))
                {
                        ucm_note(m, "not run, a command this reader does not follow: ", m->node[item].key, m->node[item].key_length, "", file, line);
                        continue;
                }
                text = ucm_expand(m, m->node[item].value, m->node[item].value_length, file, line, &expanded);
                if (text >= 0)
                        ucm_cset(m, text, expanded, file, line);
        }
        span.count = m->ops - span.first;
        return span;
}

// The PCM device number of an hw: (or plughw:) name of this card, or -1 with a note.
static long ucm_pcm(struct audio_ucm *m, long at, long length, long file, long line)
{
        long i = 0, comma, number = -1;

        if (length > 7 && memory_compare(m->text + at, "plughw:", 7) == 0)
                i = 7;
        else if (length > 3 && memory_compare(m->text + at, "hw:", 3) == 0)
                i = 3;
        else
        {
                ucm_note(m, "not read: a PCM that is not hw:, ", at, length, "", file, line);
                return -1;
        }
        comma = at + i;
        while (comma < at + length && m->text[comma] != ',')
                comma++;
        if (comma >= at + length)
        {
                ucm_note(m, "not read: a PCM with no device number, ", at, length, "", file, line);
                return -1;
        }
        if (!ucm_same(m, at + i, comma - at - i, m->id.at, m->id.length) && !ucm_same(m, at + i, comma - at - i, m->number_text.at, m->number_text.length))
        {
                ucm_note(m, "not read: a PCM of another card, ", at, length, "", file, line);
                return -1;
        }
        if (ucm_number(m, comma + 1, at + length - comma - 1, &number) < 0 || number < 0)
        {
                ucm_note(m, "not read: a PCM with no device number, ", at, length, "", file, line);
                return -1;
        }
        return number;
}

// The index of the device with this name (NUL-terminated, in the arena), or -1.
// The device's PCM: PlaybackPCM makes it an output, CapturePCM an input. 1 when it has one of this card.
static int ucm_device_pcm(struct audio_ucm *m, long value, struct audio_ucm_device *d, long file)
{
        long leaf = value >= 0 ? ucm_find(m, value, "PlaybackPCM", AUDIO_UCM_LEAF) : -1, expanded = 0, text;

        d->pcm = -1;
        d->output = leaf >= 0;
        if (leaf < 0 && value >= 0)
                leaf = ucm_find(m, value, "CapturePCM", AUDIO_UCM_LEAF);
        if (leaf < 0)
                return 0;
        text = ucm_expand(m, m->node[leaf].value, m->node[leaf].value_length, file, m->node[leaf].line, &expanded);
        if (text < 0)
                return 0;
        d->pcm = ucm_pcm(m, text, expanded, file, m->node[leaf].line);
        return d->pcm >= 0;
}

// A leaf of the device's Value, expanded to arena text (-1 when there is none, or it is refused).
static long ucm_device_text(struct audio_ucm *m, long value, const char *key, long file)
{
        long leaf = value >= 0 ? ucm_find(m, value, key, AUDIO_UCM_LEAF) : -1, length = 0;

        if (leaf < 0)
                return -1;
        return ucm_expand(m, m->node[leaf].value, m->node[leaf].value_length, file, m->node[leaf].line, &length);
}

// A number leaf of the device's Value (0 when there is none).
static long ucm_device_number(struct audio_ucm *m, long value, const char *key)
{
        long leaf = value >= 0 ? ucm_find(m, value, key, AUDIO_UCM_LEAF) : -1, number = 0;

        if (leaf >= 0)
                ucm_number(m, m->node[leaf].value, m->node[leaf].value_length, &number);
        return number;
}

// The arena text of a span, as a C string in a buffer of room bytes: -1 when it does not fit.
static int ucm_copy_span(const struct audio_ucm *m, long at, long length, char *to, long room)
{
        if (length < 0 || length >= room)
                return -1;
        memory_copy(to, m->text + at, (positive)length);
        to[length] = 0;
        return 0;
}

// A control named as a file names one: "name='<control>',index=<n>", or the bare control name (index 0). The name is copied into the arena.
static long ucm_ctl_name(struct audio_ucm *m, long at, long length, long *index)
{
        const unsigned char *s = m->text + at;
        long begin = 0, stop = length, i = 0;

        *index = 0;
        if (length >= 5 && !memory_compare(s, "name=", 5))
        {
                begin = i = 5;
                if (i < length && (s[i] == '\'' || s[i] == '"'))
                {
                        unsigned char quote = s[i];

                        begin = ++i;
                        while (i < length && s[i] != quote)
                                i++;
                        stop = i;
                }
                else
                {
                        while (i < length && s[i] != ',')
                                i++;
                        stop = i;
                }
                for (; i < length; i++)
                {
                        long skip = length - i >= 7 && !memory_compare(s + i, ",index=", 7) ? 7 : length - i >= 6 && !memory_compare(s + i, "index=", 6) ? 6 : 0;

                        if (skip)
                        {
                                long n = 0;

                                for (i += skip; i < length && s[i] >= '0' && s[i] <= '9' && n < 1000000000; i++)
                                        n = n * 10 + (s[i] - '0');
                                *index = n;
                                break;
                        }
                }
        }
        return ucm_copy_nul(m, at + begin, stop - begin);
}

// A device's control for its level: its PlaybackVolume or CaptureVolume, else the volume of its PlaybackMixerElem or CaptureMixerElem
// ("<element> Playback Volume", or "<element> Capture Volume"). The level is set on it when the device is turned on.
static void ucm_device_volume(struct audio_ucm *m, long value, struct audio_ucm_device *d, long file)
{
        long text = ucm_device_text(m, value, d->output ? "PlaybackVolume" : "CaptureVolume", file), elem;
        char name[AUDIO_UCM_VALUE];

        d->volume = -1;
        d->volume_index = 0;
        d->volume_named = 0;
        if (text >= 0)
        {
                d->volume = ucm_ctl_name(m, text, (long)string_length((string_address)(m->text + text)), &d->volume_index);
                d->volume_named = 1;
                return;
        }
        elem = ucm_device_text(m, value, d->output ? "PlaybackMixerElem" : "CaptureMixerElem", file);
        if (elem < 0 || ucm_copy_span(m, elem, (long)string_length((string_address)(m->text + elem)), name, sizeof(name)) < 0)
                return;
        if (ucm_cat(name, sizeof(name), d->output ? " Playback Volume" : " Capture Volume") < 0)
                return;
        d->volume = ucm_put_text(m, name);
}

// Whether the control is one that the device's own sequence writes: the file's writes are the route's, and the level is left to them.
static int ucm_writes(const struct audio_ucm *m, struct audio_ucm_span span, const char *name)
{
        for (long i = 0; i < span.count; i++)
        {
                const struct audio_ucm_op *op = m->op + span.first + i;

                if (op->name_length == (long)string_length((string_address)name) && !memory_compare(m->text + op->name, name, (positive)op->name_length))
                        return 1;
        }
        return 0;
}

// Whether device k is the one of its name that is listed: the first of its name and direction, by verb (the card's first verb is the
// default) and then by its place in the file. The others are routed by their own verb when they are asked for by another route.
static int ucm_listed(const struct audio_ucm *m, long k)
{
        for (long j = 0; j < m->devices; j++)
        {
                if (j == k || m->device[j].output != m->device[k].output || !ucm_same(m, m->device[j].name, (long)string_length((string_address)(m->text + m->device[j].name)), m->device[k].name, (long)string_length((string_address)(m->text + m->device[k].name))))
                        continue;
                if (m->device[j].verb < m->device[k].verb || (m->device[j].verb == m->device[k].verb && j < k))
                        return 0;
        }
        return 1;
}

// A device of a verb. A device of the same name that an earlier verb had is kept too (it is routed with its own verb), but only the
// first of a name is listed (ucm_listed). A device with no PCM of this card is noted and not listed.
static void ucm_device(struct audio_ucm *m, long node, long verb, long file)
{
        struct audio_ucm_device d;
        long value = ucm_find(m, node, "Value", AUDIO_UCM_BLOCK);

        memory_zero(&d, sizeof(d));
        d.name = ucm_copy_nul(m, m->node[node].key, m->node[node].key_length);
        d.verb = verb;
        d.mixer = d.jack = d.volume = -1;
        if (!ucm_device_pcm(m, value, &d, file))
        {
                ucm_note(m, "not listed, a device with no PCM of this card: ", m->node[node].key, m->node[node].key_length, "", file, m->node[node].line);
                return;
        }
        d.mixer = ucm_device_text(m, value, d.output ? "PlaybackMixerElem" : "CaptureMixerElem", file);
        {
                long jack = ucm_device_text(m, value, "JackControl", file), index = 0;

                if (jack >= 0)
                        d.jack = ucm_ctl_name(m, jack, (long)string_length((string_address)(m->text + jack)), &index);
        }
        ucm_device_volume(m, value, &d, file);
        d.priority = ucm_device_number(m, value, d.output ? "PlaybackPriority" : "CapturePriority");
        d.enable = ucm_sequence(m, ucm_find(m, node, "EnableSequence", AUDIO_UCM_LIST), file);
        d.disable = ucm_sequence(m, ucm_find(m, node, "DisableSequence", AUDIO_UCM_LIST), file);
        audio_rows_fit((void **)&m->device, &m->devices_room, m->devices + 1, (long)sizeof(*m->device));
        m->device[m->devices++] = d;
}

// The Define entries of a file, each value expanded, for the substitutions that come after them.
static void ucm_defines(struct audio_ucm *m, long root, long file)
{
        long block = ucm_find(m, root, "Define", AUDIO_UCM_BLOCK);

        for (long c = block >= 0 ? m->node[block].first : -1; c >= 0; c = m->node[c].next)
        {
                long length = 0, value;

                if (m->node[c].kind != AUDIO_UCM_LEAF)
                        continue;
                value = ucm_expand(m, m->node[c].value, m->node[c].value_length, file, m->node[c].line, &length);
                if (value < 0)
                        continue;
                audio_rows_fit((void **)&m->define, &m->defines_room, m->defines + 1, (long)sizeof(*m->define));
                m->define[m->defines].name = ucm_copy_nul(m, m->node[c].key, m->node[c].key_length);
                m->define[m->defines].name_length = m->node[c].key_length;
                m->define[m->defines].value = value;
                m->define[m->defines].value_length = length;
                m->defines++;
        }
}

// A verb: its sequences, pushed before its devices (which name it by its index), then each of its devices.
static void ucm_verb(struct audio_ucm *m, long root, long name, long name_length, long file)
{
        struct audio_ucm_verb v;
        long section = ucm_find(m, root, "SectionVerb", AUDIO_UCM_BLOCK), devices = ucm_find(m, root, "SectionDevice", AUDIO_UCM_BLOCK), index;

        ucm_defines(m, root, file);
        memory_zero(&v, sizeof(v));
        v.name = ucm_copy_nul(m, name, name_length);
        v.enable = ucm_sequence(m, section >= 0 ? ucm_find(m, section, "EnableSequence", AUDIO_UCM_LIST) : -1, file);
        v.disable = ucm_sequence(m, section >= 0 ? ucm_find(m, section, "DisableSequence", AUDIO_UCM_LIST) : -1, file);
        index = m->verbs;
        audio_rows_fit((void **)&m->verb, &m->verbs_room, m->verbs + 1, (long)sizeof(*m->verb));
        m->verb[m->verbs++] = v;
        for (long c = devices >= 0 ? m->node[devices].first : -1; c >= 0; c = m->node[c].next)
                if (m->node[c].kind == AUDIO_UCM_BLOCK)
                        ucm_device(m, c, index, file);
}

// One verb of the card: the file its File names, read and resolved, and flattened under the verb's name.
static void ucm_verb_file(struct audio_ucm *m, long verb, long file)
{
        long leaf = ucm_find(m, verb, "File", AUDIO_UCM_LEAF), length = 0, path_at, root, verb_file = -1;
        char path[AUDIO_UCM_PATH];

        if (leaf < 0)
        {
                ucm_note(m, "not read: a verb with no File, named ", m->node[verb].key, m->node[verb].key_length, "", file, m->node[verb].line);
                return;
        }
        path_at = ucm_expand(m, m->node[leaf].value, m->node[leaf].value_length, file, m->node[leaf].line, &length);
        if (path_at < 0)
                return;
        path[0] = 0;
        if (ucm_cat(path, sizeof(path), AUDIO_UCM_ROOT) < 0 || ucm_cat(path, sizeof(path), (const char *)(m->text + path_at)) < 0)
        {
                ucm_note(m, "not read: a path too long, ", path_at, length, "", file, m->node[leaf].line);
                return;
        }
        root = ucm_load_path(m, path, &verb_file, 0);
        if (root < 0)
                return;
        ucm_resolve(m, root, verb_file, 1);
        ucm_verb(m, root, m->node[verb].key, m->node[verb].key_length, verb_file);
}

// The card's file, resolved: its start-up sequences (run once, when the card is first routed), then each verb it names.
static void ucm_card(struct audio_ucm *m, long root, long file)
{
        long usecase = ucm_find(m, root, "SectionUseCase", AUDIO_UCM_BLOCK), start = m->ops;
        const char *starts[3] = {"FixedBootSequence", "BootSequence", "SectionDefaults"};

        ucm_defines(m, root, file);
        for (int s = 0; s < 3; s++)
                ucm_sequence(m, ucm_find(m, root, starts[s], AUDIO_UCM_LIST), file);
        m->init.first = start;
        m->init.count = m->ops - start;
        for (long c = usecase >= 0 ? m->node[usecase].first : -1; c >= 0; c = m->node[c].next)
                if (m->node[c].kind == AUDIO_UCM_BLOCK)
                        ucm_verb_file(m, c, file);
}

// Reads a card's file (a path, as ucm_card_file makes it): its Syntax, its includes, then its verbs. -1 when it is not there.
static long ucm_read_card(struct audio_ucm *m, const char *path, int quiet)
{
        long file = -1, root = ucm_load_path(m, path, &file, quiet), syntax;

        if (root < 0)
                return -1;
        syntax = ucm_find(m, root, "Syntax", AUDIO_UCM_LEAF);
        if (syntax >= 0 && !ucm_is(m, m->node[syntax].value, m->node[syntax].value_length, "2") && !ucm_is(m, m->node[syntax].value, m->node[syntax].value_length, "3") && !ucm_is(m, m->node[syntax].value, m->node[syntax].value_length, "4"))
        {
                ucm_note(m, "not read: a Syntax this reader does not follow, ", m->node[syntax].value, m->node[syntax].value_length, "", file, m->node[syntax].line);
                return 0;
        }
        ucm_resolve(m, root, file, 0);
        ucm_card(m, root, file);
        return 0;
}

// Devices by priority, the higher first. The sort is stable, so the file's order holds among equals.
static void ucm_sort(struct audio_ucm *m)
{
        for (long i = 1; i < m->devices; i++)
                for (long j = i; j > 0 && m->device[j - 1].priority < m->device[j].priority; j--)
                {
                        struct audio_ucm_device swap = m->device[j - 1];

                        m->device[j - 1] = m->device[j];
                        m->device[j] = swap;
                }
}

/* ---- the card ---- */

// The card's own names, kept in the arena for the substitutions: its id, driver, name, long name and number.
static void ucm_set_card(struct audio_ucm *m, const struct audio_card *card)
{
        char number[AUDIO_UCM_NUMBER];

        m->id = ucm_text(m, card->id);
        m->driver = ucm_text(m, card->driver);
        m->name = ucm_text(m, card->name);
        m->longname = ucm_text(m, card->longname);
        ucm_number_text(card->number, number, sizeof(number));
        m->number_text = ucm_text(m, number);
}

static void ucm_reset(struct audio_ucm *m)
{
        if (m->events_on)
                audio_sys_close((int)m->events_fd);
        m->events_on = 0;
        m->text_used = 0;
        m->nodes = m->verbs = m->devices = m->ops = m->defines = m->notes = m->ctls = m->reported = 0;
        m->init.first = m->init.count = 0;
        m->started = 0;
        m->active_verb = m->active_output = m->active_input = -1;
        m->failed = 0;
        m->failed_name[0] = 0;
}

static int ucm_same_card(const struct audio_ucm *m, const struct audio_card *card)
{
        return ucm_text_is(m, m->id.at, card->id) && ucm_text_is(m, m->driver.at, card->driver) && ucm_text_is(m, m->name.at, card->name) && ucm_text_is(m, m->longname.at, card->longname);
}

// The card's file: conf.d/<driver>/<long name>.conf, else the long name with its spaces underscores (as a phone's image
// carries it), else conf.d/<driver>/<driver>.conf. 0 when one was read, -1 when none is there.
static long ucm_card_file(struct audio_ucm *m, const struct audio_card *card)
{
        char path[AUDIO_UCM_PATH];
        char plain[sizeof(card->longname)];
        long spaces = 0;

        if (!card->driver[0] || !card->longname[0] || ucm_has_slash(card->driver) || ucm_has_slash(card->longname))
                return -1;
        if (ucm_card_path(path, sizeof(path), card->driver, card->longname, ".conf") == 0 && ucm_read_card(m, path, 1) == 0)
                return 0;
        for (unsigned long at = 0; at < sizeof(plain); at++)
        {
                plain[at] = card->longname[at] == ' ' ? '_' : card->longname[at];
                spaces += card->longname[at] == ' ';
                if (!card->longname[at])
                        break;
        }
        plain[sizeof(plain) - 1] = 0;
        if (spaces && ucm_card_path(path, sizeof(path), card->driver, plain, ".conf") == 0 && ucm_read_card(m, path, 1) == 0)
                return 0;
        if (ucm_card_path(path, sizeof(path), card->driver, card->driver, ".conf") == 0 && ucm_read_card(m, path, 1) == 0)
                return 0;
        return -1;
}

// The card's control device, subscribed to its value changes, when its routing has a device with a jack: a jack that is put in or taken
// out is then a wake of the sound server (audio_ucm_events), not a look every few seconds. Nothing is subscribed for a card with no jack.
static void ucm_events_open(struct audio_ucm *m)
{
        char path[40];
        int on = 1;
        long fd, jacks = 0;

        if (m->events_on)
                return;
        for (long k = 0; k < m->devices; k++)
                jacks += m->device[k].jack >= 0;
        if (!jacks)
                return;
        audio_alsa_path(path, m->number, 0, 0, 1);
        fd = audio_sys_open(path, AUDIO_O_RDWR | AUDIO_O_CLOEXEC | AUDIO_O_NOFOLLOW | AUDIO_O_NONBLOCK);
        if (fd < 0)
                return;
        if (audio_sys_ioctl((int)fd, AUDIO_CTL_SUBSCRIBE, &on) < 0)
        {
                audio_sys_close((int)fd);
                return;
        }
        m->events_fd = fd;
        m->events_on = 1;
}

/* ---- the gate, and the load ---- */

// The routing is used on a phone or a tablet only (canvas/machine.h: the device tree's chassis-type, the same answer the compositor's
// mobile mode has). A harness reads its files with the gate open.
#ifndef AUDIO_UCM_GATE
#define AUDIO_UCM_GATE machine_handset()
#endif

// The card's routing, read once for the card (again when another card has its number). Answers how many devices it has: 0 when
// there is no file for the card, nothing usable in it, or the machine is not a phone or a tablet, and then nothing here is used.
static long audio_ucm_load(const struct audio_card *card)
{
        struct audio_ucm *m;

        if (card->number < 0 || card->number >= AUDIO_ALSA_CARDS || !AUDIO_UCM_GATE)
                return 0;
        m = audio_ucm_cards + card->number;
        if (m->state != 0 && ucm_same_card(m, card))
                return m->state > 0 ? m->devices : 0;
        ucm_reset(m);
        ucm_set_card(m, card);
        if (ucm_card_file(m, card) < 0)
                ucm_note(m, "no UCM file for this card: its own PCM devices and mixer are used", -1, 0, "", -1, 0);
        ucm_sort(m);
        m->state = m->devices > 0 ? 1 : -1;
        if (m->state > 0)
                ucm_events_open(m);
        return m->state > 0 ? m->devices : 0;
}

/* ---- the routes: writing the card's mixer ---- */

// The card's mixer, opened, and its controls listed into the routing's table. Answers the descriptor (the caller closes it), or
// a negative errno.
static long ucm_open(struct audio_ucm *m, long card)
{
        unsigned int used = 0, count = 0;
        long fd;

        audio_rows_fit((void **)&m->ctl, &m->ctls_room, AUDIO_MIXER_MAX, (long)sizeof(*m->ctl));
        fd = audio_ctl_list(card, m->ctl, &used, &count);
        m->ctls = fd < 0 ? 0 : (long)used;
        return fd;
}

static long ucm_find_ctl(const struct audio_ucm *m, const char *name)
{
        for (long k = 0; k < m->ctls; k++)
                if (audio_mixer_text_equal(m->ctl[k].name, name))
                        return k;
        return -1;
}

// The control of a name and index (a card has several of one name, as a file's index= says), or -1.
static long ucm_find_ctl_index(const struct audio_ucm *m, const char *name, long index)
{
        for (long k = 0; k < m->ctls; k++)
                if (m->ctl[k].index == (unsigned int)index && audio_mixer_text_equal(m->ctl[k].name, name))
                        return k;
        return -1;
}

// A write that did not take: counted, and its control kept for the first one.
static int ucm_failed(struct audio_ucm *m, const char *name)
{
        if (!m->failed)
        {
                long i = 0;

                for (; name[i] && i < AUDIO_UCM_VALUE - 1; i++)
                        m->failed_name[i] = name[i];
                m->failed_name[i] = 0;
        }
        m->failed++;
        return -1;
}

// A switch as a file writes it. 0 and the value, or -1 when it is neither on nor off.
static int ucm_switch(const char *text, long *want)
{
        if (!string_compare((string_address)text, (string_address)"on") || !string_compare((string_address)text, (string_address)"1"))
        {
                *want = 1;
                return 0;
        }
        if (!string_compare((string_address)text, (string_address)"off") || !string_compare((string_address)text, (string_address)"0"))
        {
                *want = 0;
                return 0;
        }
        return -1;
}

// A level as a file writes it: a number, or a percentage of the control's range, kept inside the range. 0, or -1 when it is neither.
static int ucm_level(const char *text, const struct audio_ctl_info *info, long *want)
{
        long n = (long)string_length((string_address)text), value = 0, low = info->value.integer.min, high = info->value.integer.max;

        if (n > 1 && text[n - 1] == '%')
        {
                if (ucm_digits(text, n - 1, &value) < 0 || value > 100)
                        return -1;
                *want = low + (high - low) * value / 100;
        }
        else if (ucm_digits(text, n, &value) == 0)
                *want = value;
        else
                return -1;
        if (*want < low)
                *want = low;
        if (*want > high)
                *want = high;
        return 0;
}

// One cset: the control named is found, checked to take a write, and written. 0 when it took, -1 (counted) when it did not.
static int ucm_write_op(struct audio_ucm *m, long fd, const struct audio_ucm_op *op)
{
        char name[AUDIO_UCM_VALUE], value[AUDIO_UCM_VALUE];
        struct audio_ctl_info info;
        long k, want = 0;
        int enumerated = 0;

        if (ucm_copy_span(m, op->name, op->name_length, name, sizeof(name)) < 0 || ucm_copy_span(m, op->value, op->value_length, value, sizeof(value)) < 0)
                return ucm_failed(m, "a value too long");
        k = ucm_find_ctl(m, name);
        if (k < 0)
                return ucm_failed(m, name);
        memory_zero(&info, sizeof(info));
        info.id = m->ctl[k];
        if (audio_sys_ioctl((int)fd, AUDIO_CTL_ELEM_INFO, &info) < 0 || !(info.access & AUDIO_CTL_ACCESS_WRITE) || (info.access & AUDIO_CTL_ACCESS_INACTIVE))
                return ucm_failed(m, name);
        if (info.type == AUDIO_CTL_TYPE_BOOLEAN)
        {
                if (ucm_switch(value, &want) < 0)
                        return ucm_failed(m, name);
        }
        else if (info.type == AUDIO_CTL_TYPE_ENUMERATED)
        {
                want = audio_mixer_item((int)fd, &info, value);
                enumerated = 1;
                if (want < 0)
                        return ucm_failed(m, name);
        }
        else if (info.type == AUDIO_CTL_TYPE_INTEGER)
        {
                if (ucm_level(value, &info, &want) < 0)
                        return ucm_failed(m, name);
        }
        else
                return ucm_failed(m, name);
        return audio_mixer_set((int)fd, &info, want, enumerated) < 0 ? ucm_failed(m, name) : 0;
}

static void ucm_run(struct audio_ucm *m, long fd, struct audio_ucm_span span)
{
        for (long i = 0; i < span.count; i++)
                ucm_write_op(m, fd, m->op + span.first + i);
}

// Turns the active devices and the active verb off, before another verb is switched in.
static void ucm_leave(struct audio_ucm *m, long fd)
{
        if (m->active_output >= 0)
                ucm_run(m, fd, m->device[m->active_output].disable);
        if (m->active_input >= 0)
                ucm_run(m, fd, m->device[m->active_input].disable);
        m->active_output = m->active_input = -1;
        if (m->active_verb >= 0)
                ucm_run(m, fd, m->verb[m->active_verb].disable);
        m->active_verb = -1;
}

// A device's level, when it is turned on: its control (ucm_device_volume) is set to 0 dB (its top where the control has no scale), as
// a card's outputs are for the sound server, unless the device's own sequence writes that control. A control that is not there, or
// will not take the write, counts as a write that did not take.
static void ucm_volume(struct audio_ucm *m, long fd, long k)
{
        const struct audio_ucm_device *d = m->device + k;
        char name[AUDIO_UCM_VALUE];
        struct audio_ctl_info info;
        long c, want;

        if (d->volume < 0 || ucm_copy_span(m, d->volume, (long)string_length((string_address)(m->text + d->volume)), name, sizeof(name)) < 0 || ucm_writes(m, d->enable, name))
                return;
        c = ucm_find_ctl_index(m, name, d->volume_index);
        if (c < 0)
        {
                // An element with no volume of its own (a switch only) is no failure; a control the file names is.
                if (d->volume_named)
                        ucm_failed(m, name);
                return;
        }
        memory_zero(&info, sizeof(info));
        info.id = m->ctl[c];
        if (audio_sys_ioctl((int)fd, AUDIO_CTL_ELEM_INFO, &info) < 0 || info.type != AUDIO_CTL_TYPE_INTEGER || !(info.access & AUDIO_CTL_ACCESS_WRITE) || (info.access & AUDIO_CTL_ACCESS_INACTIVE))
        {
                ucm_failed(m, name);
                return;
        }
        want = audio_mixer_zero_db((int)fd, &info);
        if (want < 0)
                want = info.value.integer.max;
        if (audio_mixer_set((int)fd, &info, want, 0) < 0)
                ucm_failed(m, name);
}

// A device is turned on: its enable sequence, then its level.
static void ucm_device_on(struct audio_ucm *m, long fd, long k)
{
        ucm_run(m, fd, m->device[k].enable);
        ucm_volume(m, fd, k);
}

// A device that was on before its verb was switched out is put back on when the verb it is in is the one switched in.
static void ucm_restore(struct audio_ucm *m, long fd, long k, long *slot)
{
        if (k >= 0 && m->device[k].verb == m->active_verb)
        {
                ucm_device_on(m, fd, k);
                *slot = k;
        }
}

// Switches the verb: the one on goes off (with its devices), the new one comes on, and the devices that were on go back on when they
// are in it. So a route in one direction is not lost to a switch made for the other.
static void ucm_switch_verb(struct audio_ucm *m, long fd, long verb)
{
        long out = m->active_output, in = m->active_input;

        if (m->active_verb >= 0)
                ucm_leave(m, fd);
        ucm_run(m, fd, m->verb[verb].enable);
        m->active_verb = verb;
        ucm_restore(m, fd, out, &m->active_output);
        ucm_restore(m, fd, in, &m->active_input);
}

/* ---- what the sound server reads ---- */

// A card's slot, whatever its state, or 0 for a number no card has.
static struct audio_ucm *audio_ucm_slot(long card)
{
        return card < 0 || card >= AUDIO_ALSA_CARDS ? 0 : audio_ucm_cards + card;
}

// The routing of a card that is usable (read, with devices), or 0.
static struct audio_ucm *audio_ucm_of(long card)
{
        struct audio_ucm *m = audio_ucm_slot(card);

        return m && m->state == 1 ? m : 0;
}

// Whether a card's mixer is its routing's: the card has a usable routing, and then the sound server's own mixer step leaves it alone.
static int audio_card_routed(long card)
{
        return audio_ucm_of(card) != 0;
}

// The notes the card's file gave that were not handed to the log yet: how many, and the index of the first. Marks them handed over.
static long audio_ucm_new_notes(long card, long *first)
{
        struct audio_ucm *m = audio_ucm_slot(card);
        long count = m ? m->notes - m->reported : 0;

        *first = m ? m->reported : 0;
        if (m)
                m->reported = m->notes;
        return count;
}

// The message of a note (NUL-terminated, from audio_ucm_new_notes).
static const char *audio_ucm_note_text(long card, long k)
{
        struct audio_ucm *m = audio_ucm_slot(card);

        return m && k >= 0 && k < m->notes ? (const char *)(m->text + m->note[k].text) : "";
}

static const struct audio_ucm_device *audio_ucm_device_of(long card, long k)
{
        struct audio_ucm *m = audio_ucm_of(card);

        return m && k >= 0 && k < m->devices ? m->device + k : 0;
}

// The number of a card's listed devices that play (output 1) or record (output 0).
static long audio_ucm_count(long card, int output)
{
        struct audio_ucm *m = audio_ucm_of(card);
        long count = 0;

        for (long k = 0; m && k < m->devices; k++)
                if ((m->device[k].output != 0) == (output != 0) && ucm_listed(m, k))
                        count++;
        return count;
}

// Whether device k of a card is listed (ucm_listed): one entry per name and direction is what the sound server offers.
static int audio_ucm_listed(long card, long k)
{
        struct audio_ucm *m = audio_ucm_of(card);

        return m && k >= 0 && k < m->devices && ucm_listed(m, k);
}

// The arena text at an offset (a device's name, a jack's control) as C text.
static const char *audio_ucm_text(long card, long at)
{
        struct audio_ucm *m = audio_ucm_of(card);

        return m && at >= 0 ? (const char *)(m->text + at) : "";
}

static int audio_ucm_earpiece(long card, long k)
{
        struct audio_ucm *m = audio_ucm_of(card);
        const struct audio_ucm_device *d = audio_ucm_device_of(card, k);

        return m && d && ucm_text_is(m, d->name, "Earpiece");
}

// What the card says of a device's jack: 1 plugged in, 0 not, -1 when the device has no jack or the card does not say.
static long audio_ucm_plugged(long card, long k)
{
        struct audio_ucm *m = audio_ucm_of(card);
        const struct audio_ucm_device *d = audio_ucm_device_of(card, k);
        struct audio_ctl_value now;
        long fd, c, result = -1;

        if (!m || !d || d->jack < 0)
                return -1;
        fd = ucm_open(m, card);
        if (fd < 0)
                return -1;
        c = ucm_find_ctl(m, (const char *)(m->text + d->jack));
        if (c >= 0)
        {
                memory_zero(&now, sizeof(now));
                now.id = m->ctl[c];
                if (audio_sys_ioctl((int)fd, AUDIO_CTL_ELEM_READ, &now) == 0)
                        result = now.value.integer[0] != 0;
        }
        audio_sys_close((int)fd);
        return result;
}

// How a device is placed to be heard when nobody chose one, on audio_output_rank's scale: 6 a device that plays (it has no jack, or
// its jack has something in it), 3 a jack with nothing in it. 0 for an earpiece, which only a call uses, and for a device of a verb
// other than the card's first (what the card has for other uses, such as a display).
static long audio_ucm_rank(long card, long k)
{
        const struct audio_ucm_device *d = audio_ucm_device_of(card, k);
        long plugged;

        if (!d || d->verb != 0 || audio_ucm_earpiece(card, k))
                return 0;
        if (d->jack < 0)
                return AUDIO_UCM_PLAY_RANK;
        plugged = audio_ucm_plugged(card, k);
        return plugged == 0 ? 3 : plugged > 0 ? AUDIO_UCM_JACK_RANK : AUDIO_UCM_PLAY_RANK;
}

// Whether a control's name is the jack of one of the card's devices.
static int ucm_jack_named(const struct audio_ucm *m, const unsigned char *name)
{
        for (long k = 0; k < m->devices; k++)
                if (m->device[k].jack >= 0 && audio_mixer_text_equal(name, (const char *)(m->text + m->device[k].jack)))
                        return 1;
        return 0;
}

// The value events a card's control device sent since the last look: 1 when one of them is a jack of the card, else 0. Reads until the
// descriptor has none left (it does not block).
static int ucm_events_drain(struct audio_ucm *m)
{
        struct audio_ctl_event ev;
        int hit = 0;

        while (m->events_on)
        {
                long n = audio_sys_read((int)m->events_fd, &ev, sizeof(ev));

                if (n == AUDIO_EAGAIN)
                        break;
                if (n != (long)sizeof(ev))
                {
                        // The card went (or its control device failed): the descriptor is let go, and the cards are looked at again.
                        audio_sys_close((int)m->events_fd);
                        m->events_on = 0;
                        return 1;
                }
                if (ev.type == AUDIO_CTL_EVENT_ELEM && (ev.data.elem.mask & AUDIO_CTL_MASK_VALUE) && ucm_jack_named(m, ev.data.elem.id.name))
                        hit = 1;
        }
        return hit;
}

// Every card's jack events, read: 1 when a jack of a routed card changed, so the cards are looked at again.
static int audio_ucm_events(void)
{
        int hit = 0;

        for (long c = 0; c < AUDIO_ALSA_CARDS; c++)
                hit |= ucm_events_drain(audio_ucm_cards + c);
        return hit;
}

// The control descriptors of the routings' jacks, which the sound server waits on: how many, and the k-th (-1 past the last).
static long audio_ucm_watch_count(void)
{
        long count = 0;

        for (long c = 0; c < AUDIO_ALSA_CARDS; c++)
                count += audio_ucm_cards[c].events_on;
        return count;
}

static int audio_ucm_watch_fd(long k)
{
        for (long c = 0; c < AUDIO_ALSA_CARDS; c++)
                if (audio_ucm_cards[c].events_on)
                {
                        if (k == 0)
                                return (int)audio_ucm_cards[c].events_fd;
                        k--;
                }
        return -1;
}

// Makes device k the one the card plays on (an output) or records from (an input). The verb it is in is switched in when another is
// on (that one's devices and verb are turned off first), and the device the direction had is turned off before it. Answers how many
// writes did not take (the first one's control is in failed_name), or a negative errno.
static long audio_ucm_route(long card, long k)
{
        struct audio_ucm *m = audio_ucm_of(card);
        const struct audio_ucm_device *d = audio_ucm_device_of(card, k);
        long fd, *slot;

        if (!m || !d)
                return -22;
        fd = ucm_open(m, card);
        if (fd < 0)
                return fd;
        m->failed = 0;
        m->failed_name[0] = 0;
        if (!m->started)
        {
                m->started = 1;
                ucm_run(m, fd, m->init);
        }
        if (d->verb != m->active_verb)
                ucm_switch_verb(m, fd, d->verb);
        slot = d->output ? &m->active_output : &m->active_input;
        if (*slot != k)
        {
                if (*slot >= 0)
                        ucm_run(m, fd, m->device[*slot].disable);
                ucm_device_on(m, fd, k);
                *slot = k;
        }
        audio_sys_close((int)fd);
        return m->failed;
}

// The name of device k of a card's routing, as C text ("" for none).
static const char *audio_ucm_name(long card, long k)
{
        const struct audio_ucm_device *d = audio_ucm_device_of(card, k);

        return d ? audio_ucm_text(card, d->name) : "";
}

// The first control a route wrote that did not take, as C text.
static const char *audio_ucm_failed_name(long card)
{
        struct audio_ucm *m = audio_ucm_slot(card);

        return m ? m->failed_name : "";
}

#endif // AUDIO_UCM_INCLUDED
