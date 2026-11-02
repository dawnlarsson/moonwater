/*
        Moonwater Canvas, the Wayland shim.

        This file is Canvas's whole Wayland surface: the wire format a client
        speaks, the objects it creates on it, and the functions the rest of
        Canvas calls to start and stop Wayland clients, to hear about them,
        and to hand them what they may do to a window. It is the only code
        that reads a byte a client sent. It is built only with
        CONFIG_MOONWATER_WAYLAND (Kconfig, off by default). With the switch off
        the Makefile does not build this file at all, and the declarations in
        wayland.h become inline functions that do nothing and compile to
        nothing. Nothing about an X client is in here: that is x11.c.

        DESIGN

            client bytes -> wayland_feed (wire, objects, requests)
                         -> shell hooks (engine in shell.h)
                         -> sink (Canvas's own functions, handed in at start)

            Canvas -> client: Canvas calls wayland_take_output to fetch the
            events queued for a client, and sends them with their file
            descriptors. Canvas's input reaches a client through the focus and
            input hooks, which queue events the same way.

        THE WIRE

        A message is an 8-byte header and a body. The header is the object id,
        then a word with the size in its top sixteen bits and the opcode in its
        low sixteen. The body is the arguments in the order the interface
        names them: a 32-bit word, a string (a length that counts its NUL, the
        bytes, padded to four), an array (a length, the bytes, padded), or an
        object or new id, which is a 32-bit word. A file descriptor is not in
        the bytes: it arrives beside them and the argument that uses it takes
        the next one in order. Words are little-endian, the byte order of every
        architecture Moonwater builds for.

        THREAT MODEL

        Every byte and every number that comes from a Wayland client is hostile.
        Each message is checked before anything it asks for is done: its size
        against WAYLAND_MSG_MAX, its object against the client's table, its
        opcode against the interface, each argument against its type and the
        caps in shell.h. A refused message changes nothing it would have
        changed: no object, pool, buffer, window or serial, and the sink is
        not called. A refusal queues one wl_display.error event, and the
        client is then to be disconnected, as a protocol error always is.

        A client may be any program the user runs, including one in a bowl.
        This file does not tell them apart and does not try: it grants a client
        nothing that the sink would refuse. Policy about which client may do
        what is Canvas's, behind the sink.

        RULES FOR WHAT THIS FILE MAY TOUCH

        1. No DRM and no device. No ioctl, no open, no mmap, no socket. The
           socket is the caller's: it reads the bytes and the descriptors and
           hands them to wayland_feed, and it writes what wayland_take_output
           returns. A buffer's pixels are copied by the sink, not here.
        2. No global state outside the one static struct wayland_state. A
           second static variable in this file is a review failure.
        3. Bounded buffers only. Every table is a fixed array sized by a cap.
           A client's count, size or length is compared with a cap and is
           never the size of an allocation. This file calls no allocator and
           no libc function.
        4. A file descriptor is recorded and passed on, never closed or read
           here. The caller owns it and closes it when the client is gone.
        5. Strings a client gives are checked for length, for the NUL that ends
           them and for control bytes before they are copied into a fixed
           array. They are never trusted as NUL-terminated and never printed.
        6. A hook that is not running (start has not succeeded, or stop has
           run) answers SHELL_EINVAL without touching anything.

        WHAT EACH PROTOCOL'S REQUESTS CALL

        The shell engine's hook names are the meanings a request has. The
        Wayland requests are routed to them as follows, and each request names
        the engine hook it calls in the handler that does it.

          wl_display.sync, get_registry        answered here, no window
          wl_registry.bind                     creates the object for a global
          xdg_surface.get_toplevel             wayland_role (TOPLEVEL), sink open
          xdg_toplevel.set_title, set_app_id   wayland_window_title, app_id
          xdg_toplevel.destroy, close          wayland_window_close

        Not built yet, and listed in the report: the buffer import beyond the
        shared-memory pool, popups, subsurfaces, drag and drop, clipboard,
        cursor shapes and pointer constraints.
*/
#ifndef CONFIG_MOONWATER_WAYLAND
#error "wayland.c is built only with CONFIG_MOONWATER_WAYLAND; with the switch off the Makefile does not build it"
#endif

#include "wayland.h"

/*
        The wire's caps. A message is at most WAYLAND_MSG_MAX bytes, header
        included; a client may hold WAYLAND_OBJECTS objects (the display is
        one of them) and WAYLAND_FDS descriptors it has sent and not yet used.
        WAYLAND_EVENT_MAX is the most one event can take, and WAYLAND_REPLY is
        the room a request reserves in the output queue before it changes
        anything, so a request that answers cannot be half done.
*/
#define WAYLAND_HEADER 8L
#define WAYLAND_MSG_MAX 4096L
#define WAYLAND_IN_MAX WAYLAND_MSG_MAX
#define WAYLAND_EVENT_MAX 512L
#define WAYLAND_REPLY 2048L
#define WAYLAND_OUT_MAX 8192L
#define WAYLAND_OBJECTS 64
#define WAYLAND_FDS 8
#define WAYLAND_ARGS 6
#define WAYLAND_ID_MAX 0xfeffffffUL
#define WAYLAND_DISPLAY 1UL
#define WAYLAND_POOLS 8
#define WAYLAND_KEYMAP_MAX (1L << 20)

/*
        The wl_shm formats a client names by number (ARGB8888 is 0, XRGB8888 is
        1), the seat capabilities, and the keyboard keymap format.
*/
#define WAYLAND_SHM_ARGB 0UL
#define WAYLAND_SHM_XRGB 1UL
#define WAYLAND_SEAT_POINTER 1UL
#define WAYLAND_SEAT_KEYBOARD 2UL
#define WAYLAND_KEYBOARD_XKB_V1 1UL

/*
        wl_display.error codes: the object does not exist, the request does
        not exist or its arguments do not match, the server is out of room,
        and the implementation refuses for its own reason.
*/
#define WAYLAND_ERR_OBJECT 0L
#define WAYLAND_ERR_METHOD 1L
#define WAYLAND_ERR_NOMEM 2L
#define WAYLAND_ERR_IMPLEMENTATION 3L

/*
        What an object is. A client's object id names a record of one of these
        types; a request on an id whose type has no such request is refused.
*/
enum wayland_type
{
        W_NONE,
        W_DISPLAY,
        W_REGISTRY,
        W_CALLBACK,
        W_COMPOSITOR,
        W_SURFACE,
        W_SHM,
        W_SHM_POOL,
        W_BUFFER,
        W_XDG_WM_BASE,
        W_XDG_SURFACE,
        W_XDG_TOPLEVEL,
        W_OUTPUT,
        W_SEAT,
        W_POINTER,
        W_KEYBOARD,
        W_REGION
};

/*
        The globals the registry advertises, in name order: name n is element
        n - 1. Each is one interface at its highest version. A bind must name
        the interface exactly and a version from one to the highest.
*/
struct wayland_global
{
        const char *interface;
        long version;
        long type;
};

static const struct wayland_global wayland_globals[] = {
        {"wl_compositor", 4, W_COMPOSITOR},
        {"wl_shm", 1, W_SHM},
        {"wl_output", 3, W_OUTPUT},
        {"wl_seat", 5, W_SEAT},
        {"xdg_wm_base", 1, W_XDG_WM_BASE},
};
#define WAYLAND_GLOBALS ((long)(sizeof wayland_globals / sizeof wayland_globals[0]))

struct wayland_object
{
        unsigned long id;
        long type;
        long slot;
        long pool;
        long offset;
        long width, height, stride, format;
        unsigned long attached;
        unsigned long surface;
        unsigned long configure;
        long role;
        long entered;
        long state;
        long focus;
};

/*
        A pool is a descriptor and the size the client gave it. It lives while
        its object does, or while a buffer made from it still does.
*/
struct wayland_pool
{
        long live;
        long fd;
        long size;
        long refs;
        long gone;
};

struct wayland_client
{
        unsigned char in[WAYLAND_IN_MAX];
        long in_length;
        unsigned char out[WAYLAND_OUT_MAX];
        long out_length;
        long out_keymap;
        long fds[WAYLAND_FDS];
        long fd_count;
        unsigned long serial;
        struct wayland_object objects[WAYLAND_OBJECTS];
        struct wayland_pool pools[WAYLAND_POOLS];
};

/*
        The one state this file has: the shell engine's side, one record per
        client, and what Canvas said about the one screen and the keymap. Every
        hook below is a call into shell.h's engine with the side, so the
        engine's rules hold for this struct and no other.
*/
struct wayland_state
{
        struct shell_side side;
        struct wayland_client clients[SHELL_CLIENTS];
        long screen_width;
        long screen_height;
        long keymap_size;
        long focused;
        long focus_row;
        long focus_client;
        long focus_slot;
};

static struct wayland_state wayland;

/*
        Words. A word is four little-endian bytes; a reader and a writer are
        the two ends of one message being built or taken apart.
*/
static unsigned long wire_get(const unsigned char *at)
{
        return (unsigned long)at[0] | (unsigned long)at[1] << 8 | (unsigned long)at[2] << 16 |
               (unsigned long)at[3] << 24;
}

static void wire_put(unsigned char *at, unsigned long value)
{
        at[0] = (unsigned char)value;
        at[1] = (unsigned char)(value >> 8);
        at[2] = (unsigned char)(value >> 16);
        at[3] = (unsigned char)(value >> 24);
}

struct wire_reader
{
        const unsigned char *at;
        long left;
};

static int wire_read_word(struct wire_reader *r, unsigned long *value)
{
        if (r->left < 4)
                return 0;
        *value = wire_get(r->at);
        r->at += 4;
        r->left -= 4;
        return 1;
}

/*
        A string: a length that counts its NUL, the bytes and the NUL, padded
        to four. The length must be at least one, the NUL must be the last
        byte, and the padding must be inside the message.
*/
static int wire_read_text(struct wire_reader *r, const unsigned char **text, long *length)
{
        unsigned long count, padded;

        if (!wire_read_word(r, &count))
                return 0;
        if (count == 0 || count > (unsigned long)r->left)
                return 0;
        padded = (count + 3) & ~3UL;
        if (padded > (unsigned long)r->left || r->at[count - 1] != 0)
                return 0;
        *text = r->at;
        *length = (long)count - 1;
        r->at += padded;
        r->left -= (long)padded;
        return 1;
}

/*
        An array: a length in bytes, the bytes, padded to four. Zero is an
        empty array and is allowed.
*/
static int wire_read_array(struct wire_reader *r, const unsigned char **bytes, long *length)
{
        unsigned long count, padded;

        if (!wire_read_word(r, &count))
                return 0;
        if (count > (unsigned long)r->left)
                return 0;
        padded = (count + 3) & ~3UL;
        if (padded > (unsigned long)r->left)
                return 0;
        *bytes = r->at;
        *length = (long)count;
        r->at += padded;
        r->left -= (long)padded;
        return 1;
}

/*
        One argument of a request, read by its signature letter: u an unsigned
        word, i a signed word (f is a fixed-point word, read as its integer
        part by the handlers that take one), o an object id, n a new id, s a
        string, a an array, and h a descriptor, which is the next one the
        client sent and is taken only when the request succeeds.
*/
struct wire_arg
{
        unsigned long id;
        long number;
        const unsigned char *text;
        long length;
        long fd;
};

static int wire_args(struct wayland_client *c, const char *signature, struct wire_reader *r,
                     struct wire_arg *args, long *count, long *needed)
{
        long n = 0;
        long taken = 0;

        for (const char *s = signature; *s; s++)
        {
                struct wire_arg *arg;
                unsigned long word;

                if (n >= WAYLAND_ARGS)
                        return 0;
                arg = &args[n];
                arg->id = 0;
                arg->number = 0;
                arg->text = 0;
                arg->length = 0;
                arg->fd = -1;
                switch (*s)
                {
                case 'u':
                case 'o':
                case 'n':
                        if (!wire_read_word(r, &word))
                                return 0;
                        arg->id = word;
                        arg->number = (long)word;
                        break;
                case 'i':
                case 'f':
                        if (!wire_read_word(r, &word))
                                return 0;
                        arg->number = (long)(int)word;
                        arg->id = word;
                        break;
                case 's':
                        if (!wire_read_text(r, &arg->text, &arg->length))
                                return 0;
                        break;
                case 'a':
                        if (!wire_read_array(r, &arg->text, &arg->length))
                                return 0;
                        break;
                case 'h':
                        if (taken >= c->fd_count)
                                return 0;
                        arg->fd = c->fds[taken];
                        taken++;
                        break;
                default:
                        return 0;
                }
                n++;
        }
        if (r->left != 0)
                return 0;
        *count = n;
        *needed = taken;
        return 1;
}

/*
        Events. An event is written into a local buffer and copied to the
        client's output queue only when it is whole, so a failed write never
        leaves half an event behind.
*/
struct wire_out
{
        unsigned char b[WAYLAND_EVENT_MAX];
        unsigned long object;
        long opcode;
        long n;
        int ok;
};

static void event_begin(struct wire_out *w, unsigned long object, long opcode)
{
        w->object = object;
        w->opcode = opcode;
        w->n = WAYLAND_HEADER;
        w->ok = 1;
}

static void event_word(struct wire_out *w, unsigned long value)
{
        if (w->n + 4 > WAYLAND_EVENT_MAX)
        {
                w->ok = 0;
                return;
        }
        wire_put(w->b + w->n, value);
        w->n += 4;
}

static void event_text(struct wire_out *w, const char *text)
{
        unsigned long count = 1;
        long padded;

        while (text[count - 1])
                count++;
        padded = (long)((count + 3) & ~3UL);
        if (w->n + 4 + padded > WAYLAND_EVENT_MAX)
        {
                w->ok = 0;
                return;
        }
        event_word(w, count);
        for (long i = 0; i < padded; i++)
                w->b[w->n + i] = (unsigned long)i < count ? (unsigned char)text[i] : 0;
        w->n += padded;
}

static int event_send(struct wayland_client *c, struct wire_out *w)
{
        if (!w->ok || c->out_length + w->n > WAYLAND_OUT_MAX)
                return SHELL_ENOSPC;
        wire_put(w->b, w->object);
        wire_put(w->b + 4, ((unsigned long)w->n << 16) | (unsigned long)w->opcode);
        for (long i = 0; i < w->n; i++)
                c->out[c->out_length + i] = w->b[i];
        c->out_length += w->n;
        return SHELL_OK;
}

/*
        A protocol error: wl_display.error on the display, naming the object
        the client got wrong. The request is refused with EINVAL and nothing
        else changes; the error is the only thing the client is sent.
*/
static int wire_fail(struct wayland_client *c, unsigned long object, unsigned long code, const char *text)
{
        struct wire_out w;

        event_begin(&w, WAYLAND_DISPLAY, 0);
        event_word(&w, object);
        event_word(&w, code);
        event_text(&w, text);
        event_send(c, &w);
        return SHELL_EINVAL;
}

/*
        The object table. An id is a client's number: it is from one to
        WAYLAND_ID_MAX and not already in use. A table with no free record is
        out of room, which is a refusal, not a crash.
*/
static long wire_object_index(const struct wayland_client *c, unsigned long id)
{
        for (long i = 0; i < WAYLAND_OBJECTS; i++)
                if (c->objects[i].type != W_NONE && c->objects[i].id == id)
                        return i;
        return -1;
}

static int wire_id_free(const struct wayland_client *c, unsigned long id)
{
        return id >= 1 && id <= WAYLAND_ID_MAX && wire_object_index(c, id) < 0;
}

static long wire_object_new(struct wayland_client *c, unsigned long id, long type)
{
        for (long i = 0; i < WAYLAND_OBJECTS; i++)
                if (c->objects[i].type == W_NONE)
                {
                        struct wayland_object *o = &c->objects[i];

                        o->id = id;
                        o->type = type;
                        o->slot = -1;
                        o->pool = -1;
                        o->offset = 0;
                        o->width = 0;
                        o->height = 0;
                        o->stride = 0;
                        o->format = 0;
                        o->attached = 0;
                        o->surface = 0;
                        o->configure = 0;
                        o->role = 0;
                        o->entered = 0;
                        o->state = 0;
                        o->focus = 0;
                        return i;
                }
        return -1;
}

static void wire_object_remove(struct wayland_client *c, long index)
{
        c->objects[index].type = W_NONE;
        c->objects[index].id = 0;
}

static void wire_reset(struct wayland_client *c)
{
        c->in_length = 0;
        c->out_length = 0;
        c->out_keymap = 0;
        c->fd_count = 0;
        c->serial = 0;
        for (long i = 0; i < WAYLAND_OBJECTS; i++)
                wire_object_remove(c, i);
        for (long i = 0; i < WAYLAND_POOLS; i++)
                c->pools[i].live = 0;
}

static void wire_drop_fds(struct wayland_client *c, long count)
{
        for (long i = 0; i + count < c->fd_count; i++)
                c->fds[i] = c->fds[i + count];
        c->fd_count -= count;
}

static int wire_name_is(const unsigned char *text, long length, const char *name)
{
        long i = 0;

        for (; i < length; i++)
                if (!name[i] || text[i] != (unsigned char)name[i])
                        return 0;
        return name[i] == 0;
}

/*
        The signature of each request, by the type of its object and its
        opcode, in the letters wire_args reads (u, i, o, n, s, a, h). A request
        with no entry is refused. An object with no requests (a callback) has
        none here, so a request on one is refused.
*/
static const char *wire_signature(long type, long opcode)
{
        switch (type)
        {
        case W_DISPLAY:
                return opcode == 0 || opcode == 1 ? "n" : 0;
        case W_REGISTRY:
                return opcode == 0 ? "usun" : 0;
        case W_COMPOSITOR:
                return opcode == 0 || opcode == 1 ? "n" : 0;
        case W_SURFACE:
                switch (opcode)
                {
                case 0:
                case 6:
                        return "";
                case 1:
                        return "oii";
                case 2:
                case 9:
                        return "iiii";
                case 3:
                        return "n";
                case 4:
                case 5:
                        return "o";
                case 7:
                case 8:
                        return "i";
                case 10:
                        return "ii";
                default:
                        return 0;
                }
        case W_REGION:
                if (opcode == 0)
                        return "";
                return opcode == 1 || opcode == 2 ? "iiii" : 0;
        case W_SHM:
                return opcode == 0 ? "nhi" : 0;
        case W_SHM_POOL:
                switch (opcode)
                {
                case 0:
                        return "niiiiu";
                case 1:
                        return "";
                case 2:
                        return "i";
                default:
                        return 0;
                }
        case W_BUFFER:
                return opcode == 0 ? "" : 0;
        case W_XDG_WM_BASE:
                switch (opcode)
                {
                case 0:
                        return "";
                case 1:
                        return "n";
                case 2:
                        return "no";
                case 3:
                        return "u";
                default:
                        return 0;
                }
        case W_XDG_SURFACE:
                switch (opcode)
                {
                case 0:
                        return "";
                case 1:
                        return "n";
                case 2:
                        return "noo";
                case 3:
                        return "iiii";
                case 4:
                        return "u";
                default:
                        return 0;
                }
        case W_XDG_TOPLEVEL:
                switch (opcode)
                {
                case 0:
                case 9:
                case 10:
                case 12:
                case 13:
                        return "";
                case 1:
                case 11:
                        return "o";
                case 2:
                case 3:
                        return "s";
                case 4:
                        return "ouii";
                case 5:
                        return "ou";
                case 6:
                        return "ouu";
                case 7:
                case 8:
                        return "ii";
                default:
                        return 0;
                }
        case W_OUTPUT:
                return opcode == 0 ? "" : 0;
        case W_SEAT:
                switch (opcode)
                {
                case 0:
                case 1:
                case 2:
                        return "n";
                case 3:
                        return "";
                default:
                        return 0;
                }
        case W_POINTER:
                switch (opcode)
                {
                case 0:
                        return "uoii";
                case 1:
                        return "";
                default:
                        return 0;
                }
        case W_KEYBOARD:
                return opcode == 0 ? "" : 0;
        default:
                return 0;
        }
}

/*
        wl_registry.global, one per advertised global, sent when the client
        asks for the registry.
*/
static void registry_global(struct wayland_client *c, unsigned long registry, long name)
{
        struct wire_out w;
        const struct wayland_global *global = &wayland_globals[name];

        event_begin(&w, registry, 0);
        event_word(&w, (unsigned long)name + 1);
        event_text(&w, global->interface);
        event_word(&w, (unsigned long)global->version);
        event_send(c, &w);
}

/*
        Helpers the handlers share. An object is found by its id and its type.
        A record is free when its type is none. A refusal queues one
        wl_display.error naming the object and returns the status given: the
        protocol's error when the client asked for something wrong, the
        shell's or the sink's status when they refused.
*/
static int wire_fail_with(struct wayland_client *c, unsigned long object, unsigned long code, const char *text, int status)
{
        struct wire_out w;

        event_begin(&w, WAYLAND_DISPLAY, 0);
        event_word(&w, object);
        event_word(&w, code);
        event_text(&w, text);
        event_send(c, &w);
        return status;
}

static long wire_of_type(const struct wayland_client *c, unsigned long id, long type)
{
        long index = wire_object_index(c, id);

        return index >= 0 && c->objects[index].type == type ? index : -1;
}

static long wire_first_of(const struct wayland_client *c, long type)
{
        for (long i = 0; i < WAYLAND_OBJECTS; i++)
                if (c->objects[i].type == type)
                        return i;
        return -1;
}

static long wire_free_record(const struct wayland_client *c)
{
        for (long i = 0; i < WAYLAND_OBJECTS; i++)
                if (c->objects[i].type == W_NONE)
                        return i;
        return -1;
}

static long wire_free_pool(const struct wayland_client *c)
{
        for (long i = 0; i < WAYLAND_POOLS; i++)
                if (!c->pools[i].live)
                        return i;
        return -1;
}

static long wire_free_surface(void)
{
        for (long i = 0; i < SHELL_SURFACES; i++)
                if (!wayland.side.surfaces[i].live)
                        return i;
        return -1;
}

/*
        Whether an object of a type exists, and, for a child, whether it names
        the surface given (zero names any surface).
*/
static int wire_has_child(const struct wayland_client *c, long type, unsigned long surface)
{
        for (long i = 0; i < WAYLAND_OBJECTS; i++)
                if (c->objects[i].type == type && (surface == 0 || c->objects[i].surface == surface))
                        return 1;
        return 0;
}

/*
        The display's requests. sync answers at once with the callback's done
        event and a delete_id for it, so the callback never becomes an object.
        get_registry makes the registry and advertises every global.
*/
static int display_request(struct wayland_client *c, long opcode, struct wire_arg *args)
{
        struct wire_out w;

        if (!wire_id_free(c, args[0].id))
                return wire_fail(c, args[0].id, WAYLAND_ERR_OBJECT, "id in use or out of range");
        if (opcode == 0)
        {
                unsigned long serial = ++c->serial;

                event_begin(&w, args[0].id, 0);
                event_word(&w, serial);
                event_send(c, &w);
                event_begin(&w, WAYLAND_DISPLAY, 1);
                event_word(&w, args[0].id);
                event_send(c, &w);
                return SHELL_OK;
        }
        if (wire_object_new(c, args[0].id, W_REGISTRY) < 0)
                return SHELL_ENOSPC;
        for (long name = 0; name < WAYLAND_GLOBALS; name++)
                registry_global(c, args[0].id, name);
        return SHELL_OK;
}

/*
        The events a global sends when it is bound: the two shared-memory
        formats; the one screen's geometry and mode, then scale and done from
        version two; the seat's capabilities, and its name from version two.
*/
static void shm_formats(struct wayland_client *c, unsigned long id)
{
        struct wire_out w;

        event_begin(&w, id, 0);
        event_word(&w, WAYLAND_SHM_ARGB);
        event_send(c, &w);
        event_begin(&w, id, 0);
        event_word(&w, WAYLAND_SHM_XRGB);
        event_send(c, &w);
}

static void output_events(struct wayland_client *c, unsigned long id, long version)
{
        struct wire_out w;

        event_begin(&w, id, 0);
        event_word(&w, 0);
        event_word(&w, 0);
        event_word(&w, 0);
        event_word(&w, 0);
        event_word(&w, 0);
        event_text(&w, "Moonwater");
        event_text(&w, "Canvas");
        event_word(&w, 0);
        event_send(c, &w);
        event_begin(&w, id, 1);
        event_word(&w, 3);
        event_word(&w, (unsigned long)wayland.screen_width);
        event_word(&w, (unsigned long)wayland.screen_height);
        event_word(&w, 60000);
        event_send(c, &w);
        if (version >= 2)
        {
                event_begin(&w, id, 3);
                event_word(&w, 1);
                event_send(c, &w);
                event_begin(&w, id, 2);
                event_send(c, &w);
        }
}

static void seat_events(struct wayland_client *c, unsigned long id, long version)
{
        struct wire_out w;

        event_begin(&w, id, 0);
        event_word(&w, WAYLAND_SEAT_POINTER | WAYLAND_SEAT_KEYBOARD);
        event_send(c, &w);
        if (version >= 2)
        {
                event_begin(&w, id, 1);
                event_text(&w, "seat0");
                event_send(c, &w);
        }
}

/*
        wl_registry.bind: a global named by its number, the interface named
        exactly, a version from one to the highest, and a new id. The output
        is bound only once Canvas has said what screen it is. Everything is
        checked before the object is made, and the events follow it.
*/
static int registry_request(struct wayland_client *c, long opcode, struct wire_arg *args)
{
        const struct wayland_global *global;
        long name, index;

        if (opcode != 0)
                return wire_fail(c, WAYLAND_DISPLAY, WAYLAND_ERR_METHOD, "no such request");
        name = args[0].number;
        if (name < 1 || name > WAYLAND_GLOBALS)
                return wire_fail(c, WAYLAND_DISPLAY, WAYLAND_ERR_IMPLEMENTATION, "no such global");
        global = &wayland_globals[name - 1];
        if (!wire_name_is(args[1].text, args[1].length, global->interface))
                return wire_fail(c, WAYLAND_DISPLAY, WAYLAND_ERR_IMPLEMENTATION, "global is another interface");
        if (args[2].number < 1 || args[2].number > global->version)
                return wire_fail(c, WAYLAND_DISPLAY, WAYLAND_ERR_IMPLEMENTATION, "no such version");
        if (!wire_id_free(c, args[3].id))
                return wire_fail(c, args[3].id, WAYLAND_ERR_OBJECT, "id in use or out of range");
        if (global->type == W_OUTPUT && !wayland.screen_width)
                return wire_fail(c, WAYLAND_DISPLAY, WAYLAND_ERR_IMPLEMENTATION, "no output yet");
        index = wire_object_new(c, args[3].id, global->type);
        if (index < 0)
                return SHELL_ENOSPC;
        switch (global->type)
        {
        case W_SHM:
                shm_formats(c, args[3].id);
                break;
        case W_OUTPUT:
                output_events(c, args[3].id, args[2].number);
                break;
        case W_SEAT:
                seat_events(c, args[3].id, args[2].number);
                break;
        default:
                break;
        }
        return SHELL_OK;
}

/*
        wl_compositor: create_surface makes a surface with no role yet, and
        create_region makes a region, which the surface's input and opaque
        requests may name and which otherwise has no effect here.
*/
static int compositor_request(struct wayland_client *c, long opcode, struct wire_arg *args)
{
        if (!wire_id_free(c, args[0].id))
                return wire_fail(c, args[0].id, WAYLAND_ERR_OBJECT, "id in use or out of range");
        if (wire_object_new(c, args[0].id, opcode == 0 ? W_SURFACE : W_REGION) < 0)
                return SHELL_ENOSPC;
        return SHELL_OK;
}

static int region_request(struct wayland_client *c, long index, long opcode, struct wire_arg *args)
{
        if (opcode == 0)
        {
                wire_object_remove(c, index);
                return SHELL_OK;
        }
        if (args[2].number < 0 || args[3].number < 0)
                return wire_fail(c, c->objects[index].id, WAYLAND_ERR_METHOD, "negative region size");
        return SHELL_OK;
}

/*
        A commit shows the attached buffer: the shell gets its rectangle as a
        damage, and only then is anything done for the client. The buffer is
        released at once, since the picture is no longer read from it; the
        frame callbacks the surface holds are answered after that.
*/
static int surface_commit(long client, struct wayland_client *c, long index)
{
        struct wayland_object *surface = &c->objects[index];
        struct wire_out w;
        long buffer = -1;
        long output, i;
        int status;

        if (surface->attached)
        {
                buffer = wire_of_type(c, surface->attached, W_BUFFER);
                if (buffer < 0)
                        return wire_fail(c, surface->id, WAYLAND_ERR_IMPLEMENTATION, "attached buffer is gone");
        }
        if (buffer >= 0 && surface->slot >= 0)
        {
                struct shell_rect rect;

                status = shell_picture(&wayland.side, client, surface->slot, c->objects[buffer].slot,
                                       c->objects[buffer].offset);
                if (status < 0)
                        return wire_fail_with(c, surface->id, WAYLAND_ERR_IMPLEMENTATION, "window refused the picture", status);
                rect.x = 0;
                rect.y = 0;
                rect.width = c->objects[buffer].width;
                rect.height = c->objects[buffer].height;
                status = wayland_damage(client, surface->slot, c->objects[buffer].slot, &rect);
                if (status < 0)
                        return wire_fail_with(c, surface->id, WAYLAND_ERR_IMPLEMENTATION, "window refused the picture", status);
        }
        if (buffer >= 0)
        {
                event_begin(&w, c->objects[buffer].id, 0);
                event_send(c, &w);
        }
        output = wire_first_of(c, W_OUTPUT);
        if (!surface->entered && output >= 0)
        {
                event_begin(&w, surface->id, 0);
                event_word(&w, c->objects[output].id);
                event_send(c, &w);
                surface->entered = 1;
        }
        for (i = 0; i < WAYLAND_OBJECTS; i++)
                if (c->objects[i].type == W_CALLBACK && c->objects[i].surface == surface->id)
                {
                        unsigned long serial = ++c->serial;

                        event_begin(&w, c->objects[i].id, 0);
                        event_word(&w, serial);
                        event_send(c, &w);
                        event_begin(&w, WAYLAND_DISPLAY, 1);
                        event_word(&w, c->objects[i].id);
                        event_send(c, &w);
                        wire_object_remove(c, i);
                }
        return SHELL_OK;
}

static int surface_request(long client, struct wayland_client *c, long index, long opcode, struct wire_arg *args)
{
        struct wayland_object *surface = &c->objects[index];
        long i;

        switch (opcode)
        {
        case 0:
                if (surface->role)
                        return wire_fail(c, surface->id, WAYLAND_ERR_METHOD, "role object still attached");
                for (i = 0; i < WAYLAND_OBJECTS; i++)
                        if (c->objects[i].type == W_CALLBACK && c->objects[i].surface == surface->id)
                                wire_object_remove(c, i);
                wire_object_remove(c, index);
                return SHELL_OK;
        case 1:
                if (args[0].id && wire_of_type(c, args[0].id, W_BUFFER) < 0)
                        return wire_fail(c, args[0].id, WAYLAND_ERR_OBJECT, "not a buffer");
                surface->attached = args[0].id;
                return SHELL_OK;
        case 2:
        case 9:
                if (args[2].number < 0 || args[3].number < 0)
                        return wire_fail(c, surface->id, WAYLAND_ERR_METHOD, "negative damage");
                return SHELL_OK;
        case 3:
                if (!wire_id_free(c, args[0].id))
                        return wire_fail(c, args[0].id, WAYLAND_ERR_OBJECT, "id in use or out of range");
                i = wire_object_new(c, args[0].id, W_CALLBACK);
                if (i < 0)
                        return SHELL_ENOSPC;
                c->objects[i].surface = surface->id;
                return SHELL_OK;
        case 4:
        case 5:
                if (args[0].id && wire_of_type(c, args[0].id, W_REGION) < 0)
                        return wire_fail(c, args[0].id, WAYLAND_ERR_OBJECT, "not a region");
                return SHELL_OK;
        case 6:
                return surface_commit(client, c, index);
        case 7:
                if (args[0].number < 0 || args[0].number > 7)
                        return wire_fail(c, surface->id, WAYLAND_ERR_METHOD, "no such transform");
                return SHELL_OK;
        case 8:
                if (args[0].number != 1)
                        return wire_fail(c, surface->id, WAYLAND_ERR_IMPLEMENTATION, "buffer scale other than one is not built");
                return SHELL_OK;
        case 10:
                return SHELL_OK;
        default:
                return wire_fail(c, surface->id, WAYLAND_ERR_METHOD, "no such request");
        }
}

/*
        wl_shm and its pools. A pool holds the bytes of a descriptor the client
        sent; a buffer is a rectangle of those bytes, and it is offered to the
        shell with the pool's descriptor. A pool outlives its object while a
        buffer made from it still lives.
*/
static int shm_request(long client, struct wayland_client *c, struct wire_arg *args)
{
        long pool, index;

        (void)client;
        if (args[2].number < 1 || args[2].number > SHELL_BUFFER_BYTES_MAX)
                return wire_fail(c, WAYLAND_DISPLAY, WAYLAND_ERR_METHOD, "pool size out of range");
        if (!wire_id_free(c, args[0].id))
                return wire_fail(c, args[0].id, WAYLAND_ERR_OBJECT, "id in use or out of range");
        if (wire_free_record(c) < 0)
                return SHELL_ENOSPC;
        pool = wire_free_pool(c);
        if (pool < 0)
                return SHELL_ENOSPC;
        c->pools[pool].live = 1;
        c->pools[pool].fd = args[1].fd;
        c->pools[pool].size = args[2].number;
        c->pools[pool].refs = 0;
        c->pools[pool].gone = 0;
        index = wire_object_new(c, args[0].id, W_SHM_POOL);
        c->objects[index].slot = pool;
        return SHELL_OK;
}

static int pool_request(long client, struct wayland_client *c, long index, long opcode, struct wire_arg *args)
{
        struct wayland_object *object = &c->objects[index];
        struct wayland_pool *pool = &c->pools[object->slot];
        struct shell_buffer buffer;
        long bytes, format, made, made_index;

        switch (opcode)
        {
        case 0:
                if (args[5].number == 0)
                        format = SHELL_FORMAT_ARGB8888;
                else if (args[5].number == 1)
                        format = SHELL_FORMAT_XRGB8888;
                else
                        return wire_fail(c, object->id, WAYLAND_ERR_IMPLEMENTATION, "format not offered");
                buffer.kind = SHELL_BUFFER_SHM;
                buffer.format = format;
                buffer.fd = pool->fd;
                buffer.width = args[2].number;
                buffer.height = args[3].number;
                buffer.stride = args[4].number;
                if (!shell_buffer_ok(&buffer))
                        return wire_fail(c, object->id, WAYLAND_ERR_IMPLEMENTATION, "buffer geometry");
                if (args[1].number < 0 || args[1].number > pool->size)
                        return wire_fail(c, object->id, WAYLAND_ERR_IMPLEMENTATION, "buffer past the pool");
                bytes = buffer.stride * buffer.height;
                if (bytes > pool->size - args[1].number)
                        return wire_fail(c, object->id, WAYLAND_ERR_IMPLEMENTATION, "buffer past the pool");
                if (!wire_id_free(c, args[0].id))
                        return wire_fail(c, args[0].id, WAYLAND_ERR_OBJECT, "id in use or out of range");
                if (wire_free_record(c) < 0)
                        return SHELL_ENOSPC;
                made = wayland_buffer_offer(client, &buffer);
                if (made < 0)
                        return wire_fail_with(c, object->id, WAYLAND_ERR_NOMEM, "no buffer left", (int)made);
                made_index = wire_object_new(c, args[0].id, W_BUFFER);
                c->objects[made_index].slot = made;
                c->objects[made_index].pool = object->slot;
                c->objects[made_index].offset = args[1].number;
                c->objects[made_index].width = buffer.width;
                c->objects[made_index].height = buffer.height;
                c->objects[made_index].stride = buffer.stride;
                c->objects[made_index].format = format;
                pool->refs++;
                return SHELL_OK;
        case 1:
                pool->gone = 1;
                if (pool->refs == 0)
                        pool->live = 0;
                wire_object_remove(c, index);
                return SHELL_OK;
        case 2:
                if (args[0].number < pool->size || args[0].number > SHELL_BUFFER_BYTES_MAX)
                        return wire_fail(c, object->id, WAYLAND_ERR_METHOD, "pool resize out of range");
                pool->size = args[0].number;
                return SHELL_OK;
        default:
                return wire_fail(c, object->id, WAYLAND_ERR_METHOD, "no such request");
        }
}

/*
        wl_buffer.destroy. The shell's record of the buffer is dropped, every
        surface that shows it stops showing it, and the pool's count of live
        buffers falls.
*/
static int buffer_request(long client, struct wayland_client *c, long index)
{
        struct wayland_object *object = &c->objects[index];
        struct wayland_pool *pool = &c->pools[object->pool];
        long i;

        if (object->slot >= 0)
                shell_buffer_drop(&wayland.side, client, object->slot);
        pool->refs--;
        if (pool->refs == 0 && pool->gone)
                pool->live = 0;
        for (i = 0; i < WAYLAND_OBJECTS; i++)
                if (c->objects[i].type == W_SURFACE && c->objects[i].attached == object->id)
                        c->objects[i].attached = 0;
        wire_object_remove(c, index);
        return SHELL_OK;
}

/*
        xdg_wm_base and xdg_surface. A surface takes a role once: an xdg
        surface marks it, and a toplevel claims a shell slot for it through
        the role hook, which asks the sink for a window row. The configure a
        new toplevel gets carries the screen's size, and the client's ack must
        name the serial that was sent.
*/
static int xdg_wm_base_request(struct wayland_client *c, long index, long opcode, struct wire_arg *args)
{
        long surface, made;

        switch (opcode)
        {
        case 0:
                if (wire_has_child(c, W_XDG_SURFACE, 0))
                        return wire_fail(c, c->objects[index].id, WAYLAND_ERR_METHOD, "surfaces still exist");
                wire_object_remove(c, index);
                return SHELL_OK;
        case 1:
                return wire_fail(c, c->objects[index].id, WAYLAND_ERR_IMPLEMENTATION, "positioners are not built");
        case 2:
                surface = wire_of_type(c, args[1].id, W_SURFACE);
                if (surface < 0)
                        return wire_fail(c, args[1].id, WAYLAND_ERR_OBJECT, "not a surface");
                if (c->objects[surface].role)
                        return wire_fail(c, args[1].id, WAYLAND_ERR_METHOD, "surface has a role");
                if (!wire_id_free(c, args[0].id))
                        return wire_fail(c, args[0].id, WAYLAND_ERR_OBJECT, "id in use or out of range");
                if (wire_free_record(c) < 0)
                        return SHELL_ENOSPC;
                made = wire_object_new(c, args[0].id, W_XDG_SURFACE);
                c->objects[made].surface = args[1].id;
                c->objects[surface].role = 1;
                return SHELL_OK;
        case 3:
                return SHELL_OK;
        default:
                return wire_fail(c, c->objects[index].id, WAYLAND_ERR_METHOD, "no such request");
        }
}

static int xdg_surface_request(long client, struct wayland_client *c, long index, long opcode, struct wire_arg *args)
{
        struct wayland_object *xdg = &c->objects[index];
        long surface = wire_of_type(c, xdg->surface, W_SURFACE);
        long slot, made;
        unsigned long serial;
        struct wire_out w;
        int status;

        switch (opcode)
        {
        case 0:
                if (wire_has_child(c, W_XDG_TOPLEVEL, xdg->surface))
                        return wire_fail(c, xdg->id, WAYLAND_ERR_METHOD, "toplevel still attached");
                if (surface >= 0)
                        c->objects[surface].role = 0;
                wire_object_remove(c, index);
                return SHELL_OK;
        case 1:
                if (surface < 0 || c->objects[surface].slot >= 0)
                        return wire_fail(c, xdg->id, WAYLAND_ERR_METHOD, "surface already has a toplevel");
                if (!wire_id_free(c, args[0].id))
                        return wire_fail(c, args[0].id, WAYLAND_ERR_OBJECT, "id in use or out of range");
                if (wire_free_record(c) < 0)
                        return SHELL_ENOSPC;
                slot = wire_free_surface();
                if (slot < 0)
                        return wire_fail_with(c, xdg->id, WAYLAND_ERR_NOMEM, "no window left", SHELL_ENOSPC);
                status = wayland_role(client, slot, SHELL_ROLE_TOPLEVEL);
                if (status < 0)
                        return wire_fail_with(c, xdg->id, WAYLAND_ERR_IMPLEMENTATION, "window refused", status);
                c->objects[surface].slot = slot;
                made = wire_object_new(c, args[0].id, W_XDG_TOPLEVEL);
                c->objects[made].surface = xdg->surface;
                serial = ++c->serial;
                c->objects[index].configure = serial;
                event_begin(&w, args[0].id, 0);
                event_word(&w, (unsigned long)wayland.screen_width);
                event_word(&w, (unsigned long)wayland.screen_height);
                event_word(&w, 0);
                event_send(c, &w);
                event_begin(&w, xdg->id, 0);
                event_word(&w, serial);
                event_send(c, &w);
                return SHELL_OK;
        case 2:
                return wire_fail(c, xdg->id, WAYLAND_ERR_IMPLEMENTATION, "popups are not built");
        case 3:
                return SHELL_OK;
        case 4:
                if (xdg->configure == 0 || args[0].id != xdg->configure)
                        return wire_fail(c, xdg->id, WAYLAND_ERR_METHOD, "serial is not the last configure");
                return SHELL_OK;
        default:
                return wire_fail(c, xdg->id, WAYLAND_ERR_METHOD, "no such request");
        }
}

static int wire_unfocus(void);

/*
        xdg_toplevel. Its requests reach the shell's window hooks through the
        shell slot its surface holds. A request the window does not act on
        (its size limits, its parent, an interactive move or resize, the
        window menu) is accepted and does nothing, which is what a window
        with no such controls does.
*/
static int toplevel_request(long client, struct wayland_client *c, long index, long opcode, struct wire_arg *args)
{
        struct wayland_object *toplevel = &c->objects[index];
        long surface = wire_of_type(c, toplevel->surface, W_SURFACE);
        long slot;
        int status = SHELL_OK;

        if (surface < 0 || c->objects[surface].slot < 0)
                return wire_fail(c, toplevel->id, WAYLAND_ERR_IMPLEMENTATION, "toplevel has no window");
        slot = c->objects[surface].slot;
        switch (opcode)
        {
        case 0:
                status = wayland_window_close(client, slot);
                if (status < 0)
                        return wire_fail_with(c, toplevel->id, WAYLAND_ERR_IMPLEMENTATION, "window refused close", status);
                if (wayland.focused && wayland.focus_client == client && wayland.focus_slot == slot)
                        wire_unfocus();
                c->objects[surface].slot = -1;
                c->objects[surface].role = 0;
                wire_object_remove(c, index);
                return SHELL_OK;
        case 1:
                if (args[0].id && wire_of_type(c, args[0].id, W_XDG_TOPLEVEL) < 0)
                        return wire_fail(c, args[0].id, WAYLAND_ERR_OBJECT, "not a toplevel");
                return SHELL_OK;
        case 2:
                status = wayland_window_title(client, slot, (const char *)args[0].text, args[0].length);
                break;
        case 3:
                status = wayland_window_app_id(client, slot, (const char *)args[0].text, args[0].length);
                break;
        case 4:
        case 5:
        case 6:
                return SHELL_OK;
        case 7:
        case 8:
                if (args[0].number < 0 || args[1].number < 0)
                        return wire_fail(c, toplevel->id, WAYLAND_ERR_METHOD, "negative size");
                return SHELL_OK;
        case 9:
                status = wayland_window_maximize(client, slot, 1);
                break;
        case 10:
                status = wayland_window_maximize(client, slot, 0);
                break;
        case 11:
                status = wayland_window_fullscreen(client, slot, 1);
                break;
        case 12:
                status = wayland_window_fullscreen(client, slot, 0);
                break;
        case 13:
                status = wayland_window_minimize(client, slot, 1);
                break;
        default:
                return wire_fail(c, toplevel->id, WAYLAND_ERR_METHOD, "no such request");
        }
        if (status < 0)
                return wire_fail_with(c, toplevel->id, WAYLAND_ERR_IMPLEMENTATION, "window refused", status);
        return SHELL_OK;
}

/*
        wl_seat: get_pointer and get_keyboard make the objects, and the
        keyboard is sent the keymap Canvas gave with wayland_keymap, as an
        event whose descriptor travels beside the bytes; the take counts them
        so the caller sends the descriptor each time. Touch is not built.
*/
static int seat_request(struct wayland_client *c, long index, long opcode, struct wire_arg *args)
{
        struct wire_out w;

        switch (opcode)
        {
        case 0:
        case 1:
                if (opcode == 1 && wayland.keymap_size == 0)
                        return wire_fail(c, c->objects[index].id, WAYLAND_ERR_IMPLEMENTATION, "no keymap yet");
                if (!wire_id_free(c, args[0].id))
                        return wire_fail(c, args[0].id, WAYLAND_ERR_OBJECT, "id in use or out of range");
                if (wire_free_record(c) < 0)
                        return SHELL_ENOSPC;
                wire_object_new(c, args[0].id, opcode == 0 ? W_POINTER : W_KEYBOARD);
                if (opcode == 1)
                {
                        event_begin(&w, args[0].id, 0);
                        event_word(&w, WAYLAND_KEYBOARD_XKB_V1);
                        event_word(&w, (unsigned long)wayland.keymap_size);
                        if (event_send(c, &w) == SHELL_OK)
                                c->out_keymap++;
                }
                return SHELL_OK;
        case 2:
                return wire_fail(c, c->objects[index].id, WAYLAND_ERR_IMPLEMENTATION, "touch is not built");
        case 3:
                wire_object_remove(c, index);
                return SHELL_OK;
        default:
                return wire_fail(c, c->objects[index].id, WAYLAND_ERR_METHOD, "no such request");
        }
}

/*
        One request, from the object it names to the handler. The size and the
        object were checked by the caller; this reads the arguments, checks
        them against the signature and runs the handler. The output queue is
        checked first, so a request that answers always has room to. The
        descriptors a successful request used are taken off the queue only
        then.
*/
static int wire_request(long client, struct wayland_client *c, long index, long opcode, struct wire_reader *r)
{
        long type = c->objects[index].type;
        unsigned long id = c->objects[index].id;
        const char *signature = wire_signature(type, opcode);
        struct wire_arg args[WAYLAND_ARGS];
        long count = 0;
        long needed = 0;
        int status;

        if (!signature)
                return wire_fail(c, id, WAYLAND_ERR_METHOD, "no such request");
        if (c->out_length + WAYLAND_REPLY > WAYLAND_OUT_MAX)
                return SHELL_ENOSPC;
        if (!wire_args(c, signature, r, args, &count, &needed))
                return wire_fail(c, id, WAYLAND_ERR_METHOD, "arguments do not match");
        switch (type)
        {
        case W_DISPLAY:
                status = display_request(c, opcode, args);
                break;
        case W_REGISTRY:
                status = registry_request(c, opcode, args);
                break;
        case W_COMPOSITOR:
                status = compositor_request(c, opcode, args);
                break;
        case W_SURFACE:
                status = surface_request(client, c, index, opcode, args);
                break;
        case W_REGION:
                status = region_request(c, index, opcode, args);
                break;
        case W_SHM:
                status = shm_request(client, c, args);
                break;
        case W_SHM_POOL:
                status = pool_request(client, c, index, opcode, args);
                break;
        case W_BUFFER:
                status = buffer_request(client, c, index);
                break;
        case W_XDG_WM_BASE:
                status = xdg_wm_base_request(c, index, opcode, args);
                break;
        case W_XDG_SURFACE:
                status = xdg_surface_request(client, c, index, opcode, args);
                break;
        case W_XDG_TOPLEVEL:
                status = toplevel_request(client, c, index, opcode, args);
                break;
        case W_OUTPUT:
                wire_object_remove(c, index);
                status = SHELL_OK;
                break;
        case W_SEAT:
                status = seat_request(c, index, opcode, args);
                break;
        case W_POINTER:
                if (opcode == 0 && args[1].id && wire_of_type(c, args[1].id, W_SURFACE) < 0)
                        status = wire_fail(c, id, WAYLAND_ERR_OBJECT, "not a surface");
                else
                {
                        if (opcode == 1)
                                wire_object_remove(c, index);
                        status = SHELL_OK;
                }
                break;
        case W_KEYBOARD:
                wire_object_remove(c, index);
                status = SHELL_OK;
                break;
        default:
                status = wire_fail(c, id, WAYLAND_ERR_METHOD, "no such request");
                break;
        }
        if (status >= 0 && needed)
                wire_drop_fds(c, needed);
        return status;
}

/*
        One whole message: its object, its opcode and its size were checked
        when its header was read. An object that is not in the table is a
        protocol error.
*/
static int wire_dispatch(long client, struct wayland_client *c, const unsigned char *message, long size)
{
        unsigned long object = wire_get(message);
        long opcode = (long)(wire_get(message + 4) & 0xffffUL);
        struct wire_reader reader;
        long index = wire_object_index(c, object);

        if (index < 0)
                return wire_fail(c, object, WAYLAND_ERR_OBJECT, "no such object");
        reader.at = message + WAYLAND_HEADER;
        reader.left = size - WAYLAND_HEADER;
        return wire_request(client, c, index, opcode, &reader);
}

/*
        Bytes from a client. A call may hold any part of a message: the bytes
        of an unfinished one are kept until the rest arrives. A header whose
        size is below eight, above WAYLAND_MSG_MAX, or not a multiple of four
        is refused, and so is a message that fails in its dispatch. The
        descriptors are queued first, so a message that needs one finds it.
        Messages that completed earlier in the same call are not undone by a
        later refusal: the caller disconnects the client, which is what a
        refusal means.
*/
int wayland_feed(long client, const unsigned char *bytes, long length, const long *fds, long count)
{
        struct wayland_client *c;
        long taken = 0;

        if (!wayland.side.running || !shell_client_live(&wayland.side, client))
                return SHELL_EINVAL;
        if (length < 0 || count < 0 || (length && !bytes) || (count && !fds))
                return SHELL_EINVAL;
        for (long i = 0; i < count; i++)
                if (fds[i] < 0 || fds[i] >= SHELL_FD_MAX)
                        return SHELL_EINVAL;
        c = &wayland.clients[client];
        if (c->fd_count + count > WAYLAND_FDS)
                return SHELL_ENOSPC;
        for (long i = 0; i < count; i++)
                c->fds[c->fd_count++] = fds[i];
        while (taken < length)
        {
                long want = WAYLAND_HEADER;
                long step;
                long size;

                if (c->in_length >= WAYLAND_HEADER)
                        want = (long)(wire_get(c->in + 4) >> 16);
                step = want - c->in_length < length - taken ? want - c->in_length : length - taken;
                for (long i = 0; i < step; i++)
                        c->in[c->in_length + i] = bytes[taken + i];
                c->in_length += step;
                taken += step;
                if (c->in_length == WAYLAND_HEADER)
                {
                        size = (long)(wire_get(c->in + 4) >> 16);
                        if (size < WAYLAND_HEADER || size > WAYLAND_MSG_MAX || (size & 3))
                                return wire_fail(c, wire_get(c->in), WAYLAND_ERR_METHOD, "message size");
                }
                if (c->in_length >= WAYLAND_HEADER && c->in_length == (long)(wire_get(c->in + 4) >> 16))
                {
                        int status = wire_dispatch(client, c, c->in, c->in_length);

                        c->in_length = 0;
                        if (status < 0)
                                return status;
                }
        }
        return SHELL_OK;
}

/*
        The bytes queued for a client, copied out whole into the caller's
        buffer, with the keymap flag that says the descriptor for the keymap
        goes with them. The room must hold everything queued; the caller
        passes WAYLAND_OUT_MAX.
*/
int wayland_take_output(long client, unsigned char *into, long room, long *keymap)
{
        struct wayland_client *c;

        if (!wayland.side.running || !shell_client_live(&wayland.side, client))
                return SHELL_EINVAL;
        if (!into || !keymap || room < 0)
                return SHELL_EINVAL;
        c = &wayland.clients[client];
        if (room < c->out_length)
                return SHELL_ENOSPC;
        for (long i = 0; i < c->out_length; i++)
                into[i] = c->out[i];
        *keymap = c->out_keymap;
        c->out_keymap = 0;
        room = c->out_length;
        c->out_length = 0;
        return (int)room;
}

/*
        What Canvas tells the shim about the one screen and the keymap. The
        screen is advertised to a client as its one mode; until Canvas says
        what it is, the output is not bound. The keymap is the size of the
        keymap text Canvas holds; its descriptor is the caller's, and the take
        says how many keymap events need one.
*/
int wayland_output(long width, long height)
{
        if (!shell_size_ok(width) || !shell_size_ok(height))
                return SHELL_EINVAL;
        wayland.screen_width = width;
        wayland.screen_height = height;
        return SHELL_OK;
}

int wayland_keymap(long size)
{
        if (size < 1 || size > WAYLAND_KEYMAP_MAX)
                return SHELL_EINVAL;
        wayland.keymap_size = size;
        return SHELL_OK;
}

/*
        Input from Canvas. Canvas decides which window has the focus; the shim
        sends that window's client the enter and the leave, and the pointer and
        keyboard events, to every pointer and keyboard the client holds. A
        window without the focus gets nothing, and a delivery to any row but
        the focused one is refused. The coordinates are the window's own, in
        pixels; the times are milliseconds from Canvas's clock.
*/
static long wire_row_slot(long row, long *client)
{
        for (long i = 0; i < SHELL_SURFACES; i++)
        {
                struct shell_surface *record = &wayland.side.surfaces[i];

                if (record->live && record->role == SHELL_ROLE_TOPLEVEL && record->row == row)
                {
                        *client = record->client;
                        return i;
                }
        }
        return -1;
}

static long wire_surface_of_slot(const struct wayland_client *c, long slot)
{
        for (long i = 0; i < WAYLAND_OBJECTS; i++)
                if (c->objects[i].type == W_SURFACE && c->objects[i].slot == slot)
                        return i;
        return -1;
}

/*
        Enter or leave for a surface, to each pointer and keyboard of the
        client. An enter names the pointer's place as zero, which the motion
        that follows corrects; a keyboard enter names no keys held.
*/
static void wire_focus_send(struct wayland_client *c, long slot, int enter)
{
        long surface = wire_surface_of_slot(c, slot);
        struct wire_out w;

        if (surface < 0)
                return;
        for (long i = 0; i < WAYLAND_OBJECTS; i++)
        {
                struct wayland_object *o = &c->objects[i];
                unsigned long serial;

                if (o->type != W_POINTER && o->type != W_KEYBOARD)
                        continue;
                serial = ++c->serial;
                event_begin(&w, o->id, o->type == W_POINTER ? (enter ? 0 : 1) : (enter ? 1 : 2));
                event_word(&w, serial);
                event_word(&w, c->objects[surface].id);
                if (enter && o->type == W_POINTER)
                {
                        event_word(&w, 0);
                        event_word(&w, 0);
                }
                if (enter && o->type == W_KEYBOARD)
                        event_word(&w, 0);
                event_send(c, &w);
                o->focus = enter;
                o->state = 0;
        }
}

static int wire_unfocus(void)
{
        struct wayland_client *c = &wayland.clients[wayland.focus_client];

        wire_focus_send(c, wayland.focus_slot, 0);
        wayland.focused = 0;
        return SHELL_OK;
}

/*
        Canvas gives a window the focus, or takes it away. A new focus leaves
        the old window's client first; both clients need room, which is checked
        before anything changes.
*/
int wayland_focus(long row, long on)
{
        long client = -1;
        long slot;

        if (!wayland.side.running || !shell_on_ok(on))
                return SHELL_EINVAL;
        if (!on)
        {
                if (!wayland.focused || wayland.focus_row != row)
                        return SHELL_OK;
                if (wayland.clients[wayland.focus_client].out_length + WAYLAND_REPLY > WAYLAND_OUT_MAX)
                        return SHELL_ENOSPC;
                return wire_unfocus();
        }
        slot = wire_row_slot(row, &client);
        if (slot < 0)
                return SHELL_ENOENT;
        if (wayland.focused && wayland.focus_row == row)
                return SHELL_OK;
        if (wayland.clients[client].out_length + WAYLAND_REPLY > WAYLAND_OUT_MAX)
                return SHELL_ENOSPC;
        if (wayland.focused && wayland.clients[wayland.focus_client].out_length + WAYLAND_REPLY > WAYLAND_OUT_MAX)
                return SHELL_ENOSPC;
        if (wayland.focused)
                wire_unfocus();
        wire_focus_send(&wayland.clients[client], slot, 1);
        wayland.focused = 1;
        wayland.focus_row = row;
        wayland.focus_client = client;
        wayland.focus_slot = slot;
        return SHELL_OK;
}

/*
        The button bits of a pointer, in the order the evdev codes of the
        buttons run: left, right, middle, side and extra.
*/
#define WAYLAND_BTN_LEFT 0x110UL

int wayland_deliver_pointer(long row, long x, long y, long buttons, long time)
{
        struct wayland_client *c;

        if (!wayland.side.running || !wayland.focused || wayland.focus_row != row)
                return SHELL_EINVAL;
        if (x < -SHELL_DIMENSION_MAX || x > SHELL_DIMENSION_MAX || y < -SHELL_DIMENSION_MAX || y > SHELL_DIMENSION_MAX)
                return SHELL_EINVAL;
        if (buttons < 0 || (buttons & ~SHELL_BUTTONS_MASK) || time < 0)
                return SHELL_EINVAL;
        c = &wayland.clients[wayland.focus_client];
        if (c->out_length + WAYLAND_REPLY > WAYLAND_OUT_MAX)
                return SHELL_ENOSPC;
        for (long i = 0; i < WAYLAND_OBJECTS; i++)
        {
                struct wayland_object *o = &c->objects[i];
                struct wire_out w;

                if (o->type != W_POINTER || !o->focus)
                        continue;
                event_begin(&w, o->id, 2);
                event_word(&w, (unsigned long)time);
                event_word(&w, (unsigned long)(x * 256));
                event_word(&w, (unsigned long)(y * 256));
                event_send(c, &w);
                for (long bit = 0; bit < 5; bit++)
                {
                        long was = (o->state >> bit) & 1;
                        long now = (buttons >> bit) & 1;

                        if (was == now)
                                continue;
                        event_begin(&w, o->id, 3);
                        event_word(&w, ++c->serial);
                        event_word(&w, (unsigned long)time);
                        event_word(&w, WAYLAND_BTN_LEFT + (unsigned long)bit);
                        event_word(&w, (unsigned long)now);
                        event_send(c, &w);
                }
                o->state = buttons;
                event_begin(&w, o->id, 5);
                event_send(c, &w);
        }
        return SHELL_OK;
}

int wayland_deliver_key(long row, long code, long pressed, long mods, long time)
{
        struct wayland_client *c;

        if (!wayland.side.running || !wayland.focused || wayland.focus_row != row)
                return SHELL_EINVAL;
        if (code < 1 || code > SHELL_KEY_MAX || !shell_on_ok(pressed))
                return SHELL_EINVAL;
        if (mods < 0 || mods > 0xffffL || time < 0)
                return SHELL_EINVAL;
        c = &wayland.clients[wayland.focus_client];
        if (c->out_length + WAYLAND_REPLY > WAYLAND_OUT_MAX)
                return SHELL_ENOSPC;
        for (long i = 0; i < WAYLAND_OBJECTS; i++)
        {
                struct wayland_object *o = &c->objects[i];
                struct wire_out w;

                if (o->type != W_KEYBOARD || !o->focus)
                        continue;
                event_begin(&w, o->id, 3);
                event_word(&w, ++c->serial);
                event_word(&w, (unsigned long)time);
                event_word(&w, (unsigned long)code);
                event_word(&w, (unsigned long)pressed);
                event_send(c, &w);
                if (o->state != mods)
                {
                        event_begin(&w, o->id, 4);
                        event_word(&w, ++c->serial);
                        event_word(&w, (unsigned long)mods);
                        event_word(&w, 0);
                        event_word(&w, 0);
                        event_word(&w, 0);
                        event_send(c, &w);
                        o->state = mods;
                }
        }
        return SHELL_OK;
}

/*
        Lifecycle. start takes a complete sink and resets the tables; stop
        closes every window the clients still have, through the sink, and then
        clears everything. Neither can run twice in a row.
*/
int wayland_start(const struct shell_sink *sink)
{
        int status = shell_start(&wayland.side, sink);

        if (status < 0)
                return status;
        wayland.focused = 0;
        for (long i = 0; i < SHELL_CLIENTS; i++)
                wire_reset(&wayland.clients[i]);
        return status;
}

int wayland_stop(void)
{
        int status = shell_stop(&wayland.side);

        if (status < 0)
                return status;
        wayland.focused = 0;
        for (long i = 0; i < SHELL_CLIENTS; i++)
                wire_reset(&wayland.clients[i]);
        return status;
}

/*
        A client connects: the engine gives it a number, and its object table
        starts with the display, object one, which is the only object a client
        has before it asks for anything.
*/
int wayland_client_connect(void)
{
        int client = shell_client_connect(&wayland.side);
        struct wayland_client *c;

        if (client < 0)
                return client;
        c = &wayland.clients[client];
        wire_reset(c);
        wire_object_new(c, WAYLAND_DISPLAY, W_DISPLAY);
        return client;
}

int wayland_client_disconnect(long client)
{
        int status = shell_client_disconnect(&wayland.side, client);

        if (status < 0)
                return status;
        if (wayland.focused && wayland.focus_client == client)
                wayland.focused = 0;
        wire_reset(&wayland.clients[client]);
        return status;
}

int wayland_role(long client, long surface, long role)
{
        return shell_role(&wayland.side, client, surface, role);
}

int wayland_buffer_offer(long client, const struct shell_buffer *buffer)
{
        return shell_buffer_offer(&wayland.side, client, buffer);
}

int wayland_damage(long client, long surface, long buffer, const struct shell_rect *rect)
{
        return shell_damage(&wayland.side, client, surface, buffer, rect);
}

int wayland_input_key(long client, long code, long pressed)
{
        return shell_input_key(&wayland.side, client, code, pressed);
}

int wayland_input_pointer(long client, long x, long y, long buttons)
{
        return shell_input_pointer(&wayland.side, client, x, y, buttons);
}

int wayland_window_place(long client, long surface, long x, long y, long screen)
{
        return shell_window_place(&wayland.side, client, surface, x, y, screen);
}

int wayland_window_size(long client, long surface, long width, long height)
{
        return shell_window_size(&wayland.side, client, surface, width, height);
}

int wayland_window_minimize(long client, long surface, long on)
{
        return shell_window_minimize(&wayland.side, client, surface, on);
}

int wayland_window_maximize(long client, long surface, long on)
{
        return shell_window_maximize(&wayland.side, client, surface, on);
}

int wayland_window_fullscreen(long client, long surface, long on)
{
        return shell_window_fullscreen(&wayland.side, client, surface, on);
}

int wayland_window_stack(long client, long surface, long layer)
{
        return shell_window_stack(&wayland.side, client, surface, layer);
}

int wayland_window_activate(long client, long surface)
{
        return shell_window_activate(&wayland.side, client, surface);
}

int wayland_window_close(long client, long surface)
{
        return shell_window_close(&wayland.side, client, surface);
}

int wayland_window_title(long client, long surface, const char *text, long length)
{
        return shell_window_title(&wayland.side, client, surface, text, length);
}

int wayland_window_app_id(long client, long surface, const char *text, long length)
{
        return shell_window_app_id(&wayland.side, client, surface, text, length);
}

int wayland_window_query(long client, long surface, struct shell_facts *facts)
{
        return shell_window_query(&wayland.side, client, surface, facts);
}

int wayland_layer_surface(long client, long surface, const struct shell_layer *layer)
{
        return shell_layer_surface(&wayland.side, client, surface, layer);
}
