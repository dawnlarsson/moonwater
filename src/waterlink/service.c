/*
        Waterlink as a program: the listener, the sessions, and the far end of
        `moonwater link shell` and `moonwater link run`.

        One process, one UDP socket, one poll. The core (link.c), the seal
        (seal.c) and the handshake (handshake.c) are transforms; this is the
        part that owns a socket, a clock, the keys and the children, and it is
        kept to that. Userspace on purpose -- the datagram path is where the
        kernel would be faster, and it is also where a mistake costs the
        machine, so it waits until the protocol has been used.

        WHAT A SESSION CARRIES

        A client opens a session per command, asks for one thing on it (a
        terminal or a command), and the session ends when that thing does.
        The streams are link keys, and each key has one job:

                request   client to machine, durable: what is wanted
                answer    machine to client, durable: yes, or why not
                input     client to machine, durable: keystrokes (urgent,
                          so each leaves alone at once) or standard input
                size      client to machine, replaceable: the window's size,
                          so a drag of the corner sends the last size only
                signal    client to machine, durable: a signal for the
                          command, when there is no terminal to type ^C at
                output    machine to client, durable: the terminal's bytes,
                          or standard output, ending in the exit status
                error     machine to client, durable: standard error
                name      either end to the other, durable: what the sender
                          is called, when the session comes up and again when
                          that changes, so a machine that was renamed is the
                          same record under its new name (LINK_KEY_NAME)

        Every payload starts with one byte naming what it is -- data, end,
        exit -- so a stream ends in order with what it carried.

        Both ends are the same machine: a session has descriptors read into
        frames on a key and keys whose frames are written to descriptors,
        and one loop moves them. A command that reads slowly slows the sender
        by not taking what arrives: the link holds it, and the sender's
        window on that key stops (waterlink.c, the acknowledgement is the
        credit).

        Dawn Larsson - Apache-2.0 license
        github.com/dawnlarsson/moonwater
*/

#ifndef WATERLINK_SERVICE_INCLUDED
#define WATERLINK_SERVICE_INCLUDED

#if defined(MACOS)
/*      Darwin's own names for what the signal and child paths wait on:
        kqueue for a child's exit, a handler and a pipe for the signals, and
        the socket options and multicast membership of discovery. The wait
        itself is lib.util.c's system_poll_wait, which is poll there. These
        are libc calls, made by name, because the system call table has no
        Darwin answer for ppoll, signalfd, pidfd or waitid.
        <unistd.h> is not included: it declares syscall(), which lib.c has as
        a macro, and <time.h> is not included either, since lib.c defines its
        own struct timespec. */
#include <errno.h>
#include <net/if.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/event.h>
#include <sys/fcntl.h>
#include <sys/socket.h>
#include <sys/wait.h>
extern int fcntl(int descriptor, int command, ...);
extern int pipe(int descriptors[2]);
extern long write(int descriptor, const void *data, unsigned long length);
extern void _exit(int status) __attribute__((noreturn));
extern int _NSGetExecutablePath(char *buffer, unsigned int *size);
#ifndef IPV6_V6ONLY
#define IPV6_V6ONLY 27
#endif
/*      Darwin's struct statfs as getfsstat fills it, in the 64 bit inode
        layout (arm64 has no other): the mounts a Mac tells a peer's Files of
        (link_fs_mounts). <sys/mount.h> is not included: it brings Darwin's
        struct timespec, which lib.c has its own of. */
struct link_darwin_mount {
        p32 bsize;
        b32 iosize;
        p64 blocks, bfree, bavail, files, ffree;
        b32 fsid[2];
        p32 owner, type, flags, fssubtype;
        char fstypename[16];
        char mntonname[1024];
        char mntfromname[1024];
        p32 flags_ext;
        p32 reserved[7];
};
_Static_assert(sizeof(struct link_darwin_mount) == 2168,
               "Darwin's struct statfs is 2168 bytes");
#define LINK_DARWIN_NOWAIT 2               // MNT_NOWAIT
#define LINK_DARWIN_DONT_BROWSE 0x00100000 // MNT_DONTBROWSE: a mount Finder does not show
#if defined(ARM64)
extern int link_darwin_mounts(struct link_darwin_mount *into, int bytes, int mode) __asm__("_getfsstat");
#else
extern int link_darwin_mounts(struct link_darwin_mount *into, int bytes, int mode) __asm__("_getfsstat$INODE64");
#endif
#endif

/*      On Darwin the host layer's names come first: the paths below are made
        from them (link_state_path), and host_darwin.c is the only place the
        Mac's directory is chosen. Linux has host.c, which the shell includes. */
#if defined(MACOS)
#include "host_darwin.c"
#endif

#include "link.c"
#include "seal.c"
#include "handshake.c"

/*      `link push` packs a file with zstd's core (the in-memory encoder and
        decoder and the dictionary loader; its command line is not compiled
        here), with the dictionary both ends hold. */
#ifndef ZSTD_CORE_ONLY
#define ZSTD_CORE_ONLY
#endif
#include "../sh/zstd.c"
#include "push_dictionary.h"

/*      "WL", two letters as sixteen bits: 0x574c. Unassigned, above the
        registered ranges people firewall by habit, and easy to remember from
        the name. */
#define LINK_PORT 22348

/*      Every path the link keeps. Linux names them in /root and /run/moonwater;
        Darwin makes each from link_state_path (host_darwin.c), in the user's
        Application Support directory. The home directory a command starts in
        is LINK_HOME_DIR, and the listener's own binary is LINK_EXECUTABLE. */
#if defined(MACOS)
#define LINK_SWITCH_PATH link_state_path(LINK_LEAF_SWITCH)
#define LINK_KEY_PATH link_state_path(LINK_LEAF_KEY)
#define LINK_PEERS_PATH link_state_path(LINK_LEAF_PEERS)
#define LINK_PLACES_PATH link_state_path(LINK_LEAF_PLACES)
#define LINK_HWIDS_PATH link_state_path(LINK_LEAF_HWIDS)
#define LINK_POLICY_PATH link_state_path(LINK_LEAF_POLICY)
#define LINK_GROUPS_PATH link_state_path(LINK_LEAF_GROUPS)
#define LINK_PORT_PATH link_state_path(LINK_LEAF_PORT)
#define LINK_TRANSPORT_PATH link_state_path(LINK_LEAF_TRANSPORT)
#define LINK_MODEM_PATH link_state_path(LINK_LEAF_MODEM)
#define LINK_MODEM_SEQ_PATH link_state_path(LINK_LEAF_MODEM_SEQ)
#define LINK_MODEM_RX_PATH link_state_path(LINK_LEAF_MODEM_RX)
#define LINK_MODEM_ZIP_PATH link_state_path(LINK_LEAF_MODEM_ZIP)
#define LINK_MODEM_STREAMS_PATH link_state_path(LINK_LEAF_MODEM_STREAMS)
#define LINK_LOCK_PATH link_state_path(LINK_LEAF_LOCK)
#define LINK_PEERS_LOCK link_state_path(LINK_LEAF_PEERS_LOCK)
#define LINK_STATE_PATH link_state_path(LINK_LEAF_STATE)
#define LINK_STAMPS_PATH link_state_path(LINK_LEAF_STAMPS)
#define LINK_PUBLIC_PATH link_state_path(LINK_LEAF_PUBLIC)
#define LINK_HOME_DIR link_run_home()
#define LINK_EXECUTABLE link_executable()
//      Whose the private files must be: the user's, who runs the link here.
extern unsigned int geteuid(void);
#define LINK_STATE_OWNER ((p32)geteuid())
#else
#define LINK_SWITCH_PATH "/root/link"
#define LINK_KEY_PATH "/root/link.key"
#define LINK_PEERS_PATH "/root/link.peers"
#define LINK_PLACES_PATH "/root/link.places"
#define LINK_HWIDS_PATH "/root/link.hwids"
#define LINK_POLICY_PATH "/root/link.policy"
#define LINK_GROUPS_PATH "/root/link.groups"
#define LINK_PORT_PATH "/root/link.port"
#define LINK_TRANSPORT_PATH "/root/link.transport"
#define LINK_MODEM_PATH "/root/link.modem"
#define LINK_MODEM_SEQ_PATH "/root/link.modem.seq"
#define LINK_MODEM_RX_PATH "/root/link.modem.rx"
#define LINK_MODEM_ZIP_PATH "/root/link.modem.gz"
#define LINK_MODEM_STREAMS_PATH HOST_STATE "/link.modem.streams"
#define LINK_LOCK_PATH HOST_STATE "/link.lock"
#define LINK_PEERS_LOCK HOST_STATE "/link.peers.lock"
#define LINK_STATE_PATH HOST_STATE "/link.state"
#define LINK_STAMPS_PATH "/root/link.stamps"
#define LINK_PUBLIC_PATH "/root/link.public"
#define LINK_HOME_DIR "/root"
#define LINK_EXECUTABLE "/proc/self/exe"
//      Whose the private files must be: root's, who runs the link.
#define LINK_STATE_OWNER 0
#endif

#define LINK_PEERS_MAX 64
/*      The session table a client and the checks have; the listener's is
        a reservation sized from its descriptors (link_sessions_reserve), of
        which one peer may hold half, so no one machine fills it. */
#define LINK_SESSIONS 16
#define LINK_REQUEST_MAX 1024 // a request in one frame, and a sync's command in its commit (sync.c)
//      A request in several frames (link_request_frame): a command is one argument to sh -c, and the kernel takes no argument
//      past MAX_ARG_STRLEN, 32 pages (128 KiB with 4 KiB pages, the least any kernel has). A path is PATH_MAX.
#define LINK_REQUEST_MOST 131072u
#define LINK_PATH_MOST 4096u

/*      A push's request before its path: the ask, the file's mode, the format
        the file is sent in and, for the dictionary format, the dictionary's
        id, big endian. A raw file is sent as it is; a dictionary file is
        packed by push_pack (below), in blocks of PUSH_BLOCK bytes, each one
        zstd frame of at most PUSH_FRAME_MAX bytes behind its length. */
#define LINK_PUSH_HEAD 10
#define PUSH_FORMAT_RAW 0
#define PUSH_FORMAT_DICTIONARY 1
#define PUSH_BLOCK 131072u
#define PUSH_FRAME_MAX (PUSH_BLOCK + PUSH_BLOCK / 64 + 4096)

//      Microseconds of silence, then a datagram: the network's keepalive
//      (`moonwater network keepalive`, ten seconds unless the person set
//      another), read as the listener or a client starts.
static p64 link_keepalive = 10000000ull;
#define LINK_DEAD 45000000ull        // of hearing nothing, then the session is gone
#define LINK_GRACE 20000000ull       // old receive keys after a rekey
#define LINK_ATTEMPT 1000000ull      // between initiations
#define LINK_ATTEMPTS 6
#define LINK_QUIET 20000000ull       // of hearing nothing from an up link, its client starts trying again
#define LINK_RETRIES 5               // such tries, backed off, before LINK_DEAD takes the link

/*      The kernel's numbers for the socket options and control messages the
        listener and the greeting ask for, by the names the uapi headers give
        them; wire_constants holds each to the headers. The IPv4 ones the
        local network's socket asks for are beside it (src/net/discovery.c). */
#define SOL_IPV6 41
#define SOL_UDP 17
#if defined(MACOS)
//      Darwin's number (netinet6/in6.h). UDP_SEGMENT and UDP_GRO are Linux's
//      alone and stay as they were.
#define IPV6_V6ONLY 27
#else
#define IPV6_V6ONLY 26
#endif
#define UDP_SEGMENT 103
#define UDP_GRO 104
#if defined(MACOS)
//      UDP_SEGMENT and UDP_GRO are Linux's, and so is the sendmsg that carries
//      the first: a Darwin datagram goes out one to a call.
#define LINK_GSO false
#else
#define LINK_GSO true
#endif

#define LINK_KEY_REQUEST 1
#define LINK_KEY_ANSWER 2
#define LINK_KEY_INPUT 3
#define LINK_KEY_SIZE 4
#define LINK_KEY_SIGNAL 5
#define LINK_KEY_OUTPUT 7
#define LINK_KEY_ERROR 8

/*      A name, on a key of its own: each end says what it is called when a
        session comes up and again when that changes, 'M' and the name, so the
        machine at the other end keeps its record of this one under it
        (link_name_heard). Durable, as the request is. A machine from before
        there was one takes the frame as every key it does not know and does
        nothing with it, and says nothing, so the two stay as they were. */
#define LINK_KEY_NAME 6
#define LINK_KEY_HWID 9
//      The cast engine's channels in a session two listeners keep (cast.c); the pad's are 10 to 12 (pad.c).
#define LINK_KEY_CAST_CONTROL 13
#define LINK_KEY_CAST_SOUND 14
#define LINK_KEY_CAST_MIC 15
#define LINK_KEY_CAST_SPEAKERS 16
//      Either end to the other, durable: 'P', the sender's public address (16
//      bytes) and its link port, big endian, said only with link public on.
#define LINK_KEY_PUBLIC 17
#define LINK_HWID_BYTES 16
#define LINK_NAME_SAY 'M'
#define LINK_NAMES_MOST 8 // names one session may change its record by: a peer can rename itself, and a file is written for each

#define LINK_DATA 'D'
#define LINK_END 'E'
#define LINK_EXIT 'X'

#define LINK_ASK_SHELL 'S'
#define LINK_ASK_RUN 'R'
#define LINK_ASK_PUSH 'P'
#define LINK_ASK_PULL 'G'
#define LINK_ASK_LOG 'L'
#define LINK_ASK_FS 'F'
#define LINK_ASK_PAD 'J'
#define LINK_ASK_BENCH 'B' // bytes each way and what the link did with them (sync.c)
#define LINK_ASK_SYNC 'Y'  // a folder made the same there (sync.c)
#define LINK_ASK_LONG 'M'  // a request longer than a frame, in several (link_request_frame)

#define LINK_KIND_NONE 0
#define LINK_KIND_SHELL 1
#define LINK_KIND_RUN 2
#define LINK_KIND_PUSH 3
#define LINK_KIND_PULL 4
#define LINK_KIND_LOG 5
#define LINK_KIND_FS 6
#define LINK_KIND_PAD 7
#define LINK_KIND_BENCH 8
#define LINK_KIND_SYNC 9

#define FS_OP_INFO 1
#define FS_OP_LIST 2
#define FS_OP_STAT 3
#define FS_OP_READ 4

#define LINK_FS_HEAD 9
#define LINK_FS_MSG_MAX (4u << 20)
#define LINK_FS_READ_MAX (256u << 10)

enum {
        LINK_FS_IDLE = 0,
        LINK_FS_CONNECTING = 1,
        LINK_FS_READY = 2,
        LINK_FS_FAILED = 3,
};

#define LINK_EXIT_BUSY 3
#define LINK_FAILED 255

/*
        Why a link did not come up, the same numbers for the CLI and the UI.
        They are stable: a script may match the words, and a new reason takes
        a new number at the end. A machine that does not know this key, or is
        off, is silence on the wire, so it is NO_REPLY and not a key error.
*/
#define LINK_REASON_LINKED 0
#define LINK_REASON_NO_ROUTE 1
#define LINK_REASON_NO_REPLY 2
#define LINK_REASON_BAD_KEY 3
#define LINK_REASON_CODE_REFUSED 4

/*      The most full datagrams one segment send carries. The run goes to the
        kernel as one UDP datagram before it is cut, and that datagram's
        length has sixteen bits: 65535 less an IPv6 header and a UDP header,
        over 1200, is fifty four, and IPv4's bound gives the same. A run of
        sixty four was refused as too long, and the refusal turned segments
        off for the life of the process, so every transfer sent one datagram
        a call once its window passed fifty four. */
#define LINK_SEGMENTS ((65535 - 40 - 8) / WATERLINK_DATAGRAM)

/*      A grant by name, and what a request needs of one: ask is the
        request byte that needs this grant. */
typedef struct
{
        string_address name;
        p32 bit;
        p8 ask;
        p8 ask_too;
        p8 ask_three;
        p8 ask_four;
} link_grant;

/*      A bench writes and reads nothing but the link, as a command that
        prints can: it is run's. A sync writes files where push would, and
        is files'. */
static const link_grant link_grants[] = {
    {"shell", WATERLINK_MAY_SHELL, LINK_ASK_SHELL, 0, 0},
    {"run", WATERLINK_MAY_RUN, LINK_ASK_RUN, LINK_ASK_BENCH, 0},
    {"files", WATERLINK_MAY_FILES, LINK_ASK_PUSH, LINK_ASK_PULL, LINK_ASK_FS, LINK_ASK_SYNC},
    {"log", WATERLINK_MAY_LOG, LINK_ASK_LOG, 0, 0},
    {"input", WATERLINK_MAY_PAD, LINK_ASK_PAD, 0, 0},
    {"screen", WATERLINK_MAY_SCREEN, 0, 0, 0},
    {"mic", WATERLINK_MAY_MIC, 0, 0, 0},
    {"speakers", WATERLINK_MAY_SPEAKERS, 0, 0, 0},
    {"ai", WATERLINK_MAY_AI, 0, 0, 0},
};

// The grant a word names, or 0. pad is input's old word, still taken.
static p32 link_grant_bit(string_address word)
{
        positive at = string_table_find(word, link_grants, sizeof link_grants[0],
                                        array_count(link_grants));

        if (at == array_count(link_grants) && string_equals(word, "pad"))
                return WATERLINK_MAY_PAD;
        return at < array_count(link_grants) ? link_grants[at].bit : 0;
}

// The grant a request byte needs, as an index of link_grants; past it, none.
static positive link_grant_asked(p8 ask)
{
        positive at = 0;

        while (at < array_count(link_grants) &&
               (!ask || (link_grants[at].ask != ask &&
                         link_grants[at].ask_too != ask &&
                         link_grants[at].ask_three != ask &&
                         link_grants[at].ask_four != ask)))
                at++;
        return at;
}

static p64 link_now(void)
{
#if defined(MACOS)
        //      Darwin's CLOCK_MONOTONIC is 6; the 1 below is Linux's.
        return system_clock_ns(CLOCK_MONOTONIC) / 1000;
#else
        return system_clock_ns(1) / 1000;
#endif
}

// All digits and nothing else, below a million; -1 otherwise.
static bipolar link_decimal(string_address text)
{
        positive value;

        return string_digits_checked_exact(text, 10, address_of value) &&
                               value < 1000000
                       ? (bipolar)value
                       : -1;
}

// Store --------------------------------------------------------------

/*
        A key as WireGuard writes one: 44 characters of base64, ten whole
        groups and a last one of two bytes, padded.
*/
static fn link_key_text(p8 address_to key, p8 address_to text)
{
        memory_into_base64(text, key, 32);
}

//      The last character carries two bits the key does not use; a text with
//      them set is some other text.
static p8 link_key_parse(string_address text, p8 address_to key)
{
        p8 loose;

        return memory_from_base64(key, text, string_length(text), 32,
                                  address_of loose) &&
               !loose;
}

/*
        A peer's name is typed by the person pairing it and printed back in
        every status, so it is held to letters, digits, dot, dash and
        underscore, starting with a letter or digit: nothing a terminal would
        act on, nothing a shell word would split.
*/
/*      The words `moonwater link` itself takes in the place of a machine's
        name, which no machine or group may be called: link NAME is a
        terminal on the one, and link log is not. */
static const string_address link_words[] = {
    "on",   "off",   "key",   "serve", "port", "pair", "add",  "remove",
    "purge", "allow", "deny",  "group", "leave", "push", "pull", "log",  "shell",
    "run",  "help",  "transport", "modem", "cancel", "doctor", "paths", "pad", "allow-all", "deny-all",
    "bluetooth", "public", "bench", "sync",
    //  The network's, which were the link's once: `link discovery` is
    //  `network discovery` now, and neither word is a machine's to take.
    "discovery", "network",
};

#define LINK_NAME_CHARACTERS                                                  \
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-_"

static p8 link_name_good(string_address name)
{
        positive length = string_length(name);

        if (!length || length >= WATERLINK_NAME_MAX ||
            !byte_is_alnum((p8)name[0]) ||
            string_span_of_set(name, LINK_NAME_CHARACTERS) != length)
                return false;
        return string_table_find(name, link_words, sizeof link_words[0],
                                 array_count(link_words)) ==
               array_count(link_words);
}

/*      Records read from a file keep only the names that could have been
        paired: the name is cut at its room, and a record whose name
        link_name_good refuses is replaced by the last one, so the order is
        not kept. The peers and the groups both read their files through
        this. */
static fn link_records_named(p8 address_to records, positive address_to count,
                             positive size, positive name_at, positive room)
{
        for (positive at = 0; at < address_to count; at++)
        {
                p8 address_to record = records + at * size;

                record[name_at + room - 1] = 0;
                if (link_name_good((string_address)(record + name_at)))
                        continue;
                (address_to count)--;
                if (at != address_to count)
                        memory_copy(record, records + address_to count * size,
                                    size);
                at--;
        }
}

/*      Why the last read of a private records file was refused, for the line
        that says so (link_unread_why): what link_read_private_records
        answered, and for a file it refused for what it is, what it found. */
#define LINK_UNREAD_LOOK 1   // its facts could not be read
#define LINK_UNREAD_FORMAT 2 // not a plain file
#define LINK_UNREAD_OWNER 3  // another user's
#define LINK_UNREAD_MODE 4   // others may read or write it
#define LINK_UNREAD_LARGE 5  // more than it may hold
#define LINK_UNREAD_PART 6   // no whole number of records
#define LINK_UNREAD_SHORT 7  // a read gave less than its size

static struct
{
        bipolar error;
        p8 why;
        p32 owner;
        p32 mode;
        p64 size;
        positive room;
        positive record;
} link_unread;

/* Everything waterlink keeps is records only root may read: the key, the
   peers, the groups and the listener's state. Refuse a partial, oversized,
   linked, non-root-owned or publicly accessible file rather than
   interpreting the valid-looking prefix of a replaced one, and open it
   nonblocking so a FIFO there is refused rather than waited on. What was
   wrong with a refused one is kept in link_unread. */
static bipolar link_read_private_records(string_address path,
                                         p8 address_to into, positive room,
                                         positive record,
                                         positive address_to got)
{
        file_facts facts;
        bipolar handle = system_open_at(AT_FDCWD, path,
                                        FILE_READ | O_NONBLOCK | O_NOFOLLOW |
                                            O_CLOEXEC);
        bipolar read;
        p8 looked;

        address_to got = 0;
        memory_zero(address_of link_unread, sizeof link_unread);
        link_unread.error = handle < 0 ? handle : 0;
        if (handle < 0)
                return handle;
        looked = file_look(handle, (string_address)"", AT_EMPTY_PATH,
                           address_of facts);
        link_unread.why = !looked ? LINK_UNREAD_LOOK
                          : (facts.mode & MODE_FORMAT) != MODE_FILE ? LINK_UNREAD_FORMAT
                          : facts.owner != LINK_STATE_OWNER         ? LINK_UNREAD_OWNER
                          : (facts.mode & 077)                      ? LINK_UNREAD_MODE
                          : facts.size > room                       ? LINK_UNREAD_LARGE
                          : facts.size % record                     ? LINK_UNREAD_PART
                                                                    : 0;
        if (link_unread.why)
        {
                link_unread.error = -EPERM;
                if (looked)
                {
                        link_unread.owner = facts.owner;
                        link_unread.mode = facts.mode;
                        link_unread.size = facts.size;
                }
                link_unread.room = room;
                link_unread.record = record;
                system_close(handle);
                return -EPERM;
        }

        //      A private file of a few kilobytes arrives in one read, or is
        //      refused: a short one is not half a record.
        read = system_read_retry((positive)handle, into, (positive)facts.size);
        system_close(handle);
        if (read != (bipolar)facts.size)
        {
                link_unread.error = read < 0 ? read : -EIO;
                link_unread.why = read < 0 ? 0 : LINK_UNREAD_SHORT;
                link_unread.size = facts.size;
                return -EIO;
        }
        address_to got = (positive)read;
        return 0;
}

//      A number at the end of a line being made.
static fn link_unread_number(p8 address_to line, positive room, p64 value,
                             p8 octal)
{
        p8 digits[24];
        positive used = 0;

        if (octal)
        {
                for (positive shift = 9; shift; shift -= 3)
                        digits[used++] = (p8)('0' + ((value >> (shift - 3)) & 7));
        }
        else
                used = positive_into(digits, (positive)value);
        digits[used] = 0;
        string_append_bounded((string_address)line, (string_address)digits, room);
}

/*      What was wrong with the last records file that could not be read, in
        words for the line that refuses: a refusal that only said a file
        could not be read left the person to find which of a dozen things it
        was. The file is never named twice: the caller says which it was. */
static string_address link_unread_why(void)
{
        static p8 line[128];
        positive room = sizeof line;

        line[0] = 0;
        switch (link_unread.why)
        {
        case LINK_UNREAD_LOOK:
                string_copy_bounded((string_address)line, "what it is could not be looked at",
                                    room);
                break;
        case LINK_UNREAD_FORMAT:
                string_copy_bounded((string_address)line,
                                    "it is not a plain file (a directory, a FIFO or a "
                                    "device)",
                                    room);
                break;
        case LINK_UNREAD_OWNER:
                string_copy_bounded((string_address)line, "it belongs to user ", room);
                link_unread_number(line, room, link_unread.owner, false);
                string_append_bounded((string_address)line, ", where it must be user ",
                                      room);
                link_unread_number(line, room, LINK_STATE_OWNER, false);
                string_append_bounded((string_address)line, "'s", room);
                break;
        case LINK_UNREAD_MODE:
                string_copy_bounded((string_address)line, "its mode is ", room);
                link_unread_number(line, room, link_unread.mode & 0777, true);
                string_append_bounded((string_address)line,
                                      ", and nobody but its owner may have it (600)",
                                      room);
                break;
        case LINK_UNREAD_LARGE:
                string_copy_bounded((string_address)line, "it is ", room);
                link_unread_number(line, room, link_unread.size, false);
                string_append_bounded((string_address)line, " bytes, more than the ",
                                      room);
                link_unread_number(line, room, link_unread.room, false);
                string_append_bounded((string_address)line, " it may hold", room);
                break;
        case LINK_UNREAD_PART:
                string_copy_bounded((string_address)line, "it is ", room);
                link_unread_number(line, room, link_unread.size, false);
                string_append_bounded((string_address)line,
                                      " bytes, which is no whole number of its ", room);
                link_unread_number(line, room, link_unread.record, false);
                string_append_bounded((string_address)line, "-byte records", room);
                break;
        case LINK_UNREAD_SHORT:
                string_copy_bounded((string_address)line, "a read of its ", room);
                link_unread_number(line, room, link_unread.size, false);
                string_append_bounded((string_address)line, " bytes came back short",
                                      room);
                break;
        default:
                //      What the open or the read said: a link is refused by
                //      O_NOFOLLOW, which says only that there are too many.
                if (link_unread.error == -ELOOP)
                        string_copy_bounded((string_address)line,
                                            "it is a symbolic link", room);
                else if (link_unread.error < 0)
                        string_copy_bounded((string_address)line,
                                            file_reason(link_unread.error), room);
                else
                        string_copy_bounded((string_address)line, "no reason was given",
                                            room);
        }
        return (string_address)line;
}

/* Written beside its name and renamed over it: whole or not at all. Synced,
   the bytes are on disk before the name shows them and /root is synced after
   the rename, so a power cut cannot bring back the peers or the groups from
   before a forget, a pair or a leave; the state and the stamps, which only
   say what this session is doing, are not. */
static bipolar link_file_replace(string_address path, address_any bytes,
                                 positive length, p8 sync)
{
        return file_publish_bytes(path, bytes, length, 0600, sync);
}

/*
        The machine's own key, made on first use.

        Published under a name nobody else could have made and never over
        one: two first uses at once cannot leave half a key, whoever got
        there first wins and both read what won, and a name planted at
        /root/link.key -- a link to somewhere, or a file somebody could read
        -- is refused rather than written through or trusted.
*/
static bipolar link_secret_at(string_address path, p8 address_to secret, p8 make)
{
        positive got = 0;
        bipolar read = link_read_private_records(path, secret, 32, 32,
                                                 address_of got);

        if (read == -ENOENT && make)
        {
                p8 fresh[32];
                bipolar made;

                scope_exit(crypto_forget(fresh, sizeof fresh));
                if (system_random_fill(fresh, 32, 0) < 0)
                        return -EIO;
                //      A name that is there already is a first use that got
                //      here first, and is read.
                made = file_publish_with(path, fresh, 32, 0600, true,
                                          FILE_STAGED_NO_REPLACE);
                if (made < 0 && made != -ERROR_EXISTS)
                        return made;

                read = link_read_private_records(path, secret, 32, 32,
                                                 address_of got);
        }

        if (read < 0)
                return read;
        //      An empty file is no key: a key is exactly 32 bytes.
        return got == 32 ? 0 : -EPERM;
}

/*
        The machine's own key, at LINK_KEY_PATH: see link_secret_at.
*/
static bipolar link_secret(p8 address_to secret, p8 make)
{
        return link_secret_at(LINK_KEY_PATH, secret, make);
}

static bipolar link_identity(struct waterlink_identity address_to me, p8 make)
{
        p8 secret[32];

        scope_exit(crypto_forget(secret, sizeof secret));
        bipolar got = link_secret(secret, make);

        if (got < 0)
                return got;
        waterlink_identity_from(me, secret);
        return 0;
}

typedef struct
{
        struct waterlink_peer peer[LINK_PEERS_MAX];
        positive count;
} link_peers;

static bipolar link_peers_read(link_peers address_to peers)
{
        positive got = 0;
        bipolar read;

        memory_zero(peers, sizeof(address_to peers));
        read = link_read_private_records(LINK_PEERS_PATH,
                                         (p8 address_to)peers->peer,
                                         sizeof(peers->peer),
                                         sizeof(struct waterlink_peer),
                                         address_of got);
        if (read < 0)
                return read;

        peers->count = got / sizeof(struct waterlink_peer);

        //      A record with a name that could not have been paired is dropped
        //      rather than printed.
        link_records_named((p8 address_to)peers->peer, address_of peers->count,
                           sizeof(struct waterlink_peer),
                           offset_of(struct waterlink_peer, name),
                           WATERLINK_NAME_MAX);
        //      Upgrade legacy default-all peers so input and AI are default on when not explicitly set.
        for (positive at = 0; at < peers->count; at++)
        {
                if (!(peers->peer[at].flags & WATERLINK_PEER_INPUT_SET) &&
                    (peers->peer[at].may & (WATERLINK_MAY_LEGACY_ALL | WATERLINK_MAY_PAD)) == WATERLINK_MAY_LEGACY_ALL)
                        peers->peer[at].may |= WATERLINK_MAY_PAD;
                if (!(peers->peer[at].flags & WATERLINK_PEER_AI_SET))
                        peers->peer[at].may |= WATERLINK_MAY_AI;
        }
        return 0;
}

static fn link_peers_load(link_peers address_to peers)
{
        (void)link_peers_read(peers);
}

/* Whether a change to a records file may go on from a read of it: the file
   was read, or was never written and is empty. One that is there and cannot
   be read -- refused for what it is, cut short, a failed read -- is not an
   empty list, and saving over it would forget every record in it. The peers
   and the groups both change their files by this. */
static p8 link_peers_for_change(link_peers address_to peers)
{
        bipolar read = link_peers_read(peers);

        return read >= 0 || read == -ENOENT;
}

static bipolar link_peers_save(link_peers address_to peers)
{
        return link_file_replace(LINK_PEERS_PATH, peers->peer,
                                 peers->count * sizeof(struct waterlink_peer),
                                 true);
}

/*      The machine's own switch of each grant (a grant a peer has does
        nothing while it is off here). The cast grants are on in it from the
        start, as every grant was: a policy written before they were (no V3)
        has them on, since nobody turned them off; each peer's are still off. */
#define LINK_POLICY_ALL (WATERLINK_MAY_ALL | WATERLINK_MAY_CAST)
#define LINK_POLICY_V2  0x40000000u
#define LINK_POLICY_V3  0x20000000u
#define LINK_POLICY_V4  0x10000000u

static p32 link_policy_load(void)
{
        p32 mask = 0;
        positive got = 0;
        bipolar read = link_read_private_records(LINK_POLICY_PATH,
                                                 (p8 address_to)address_of mask,
                                                 sizeof mask, sizeof mask,
                                                 address_of got);

        if (read == -ENOENT)
                return LINK_POLICY_ALL;
        if (read == 0 && got == sizeof mask)
        {
                if (!(mask & LINK_POLICY_V2) && (mask & (WATERLINK_MAY_LEGACY_ALL | WATERLINK_MAY_PAD)) == WATERLINK_MAY_LEGACY_ALL)
                        mask |= WATERLINK_MAY_PAD;
                if (!(mask & LINK_POLICY_V3))
                        mask |= WATERLINK_MAY_CAST;
                if (!(mask & LINK_POLICY_V4))
                        mask |= WATERLINK_MAY_AI;
                return mask & LINK_POLICY_ALL;
        }
        // Fail closed if the policy file exists but is unreadable, tampered, or malformed.
        return 0;
}

static p8 link_policy_save(p32 mask)
{
        p32 clean = (mask & LINK_POLICY_ALL) | LINK_POLICY_V2 | LINK_POLICY_V3 | LINK_POLICY_V4;

        return link_file_replace(LINK_POLICY_PATH, address_of clean, sizeof clean, true) >= 0;
}

static struct waterlink_peer address_to link_peer_named(link_peers address_to peers,
                                                         string_address name)
{
        for (positive at = 0; at < peers->count; at++)
                if (string_equals(peers->peer[at].name, name))
                        return peers->peer + at;
        return null;
}

static struct waterlink_peer address_to link_peer_keyed(link_peers address_to peers,
                                                         p8 address_to key)
{
        for (positive at = 0; at < peers->count; at++)
                if (crypto_same(peers->peer[at].key, key, 32))
                        return peers->peer + at;
        return null;
}

/*
        The places a peer was heard at, besides the one its record names. A
        record names the last place the listener heard it from; a machine that
        moved, or whose lease changed, is found at another, and the one before
        is worth a try when the named place does not answer. A place is the
        address and port a packet that opened from the peer came from, after
        its tag was checked, so nothing a stranger sends writes one. Kept in
        /root/link.places, root's alone, and written only when a peer shows a
        place it had not been seen at, so the file changes when a machine
        moves and not with every datagram. An address is a cache here too:
        a place that does not answer is passed over, never believed.
*/
#define LINK_PLACES_MAX 128
#define LINK_PLACES_KEPT 8    // places the file keeps of one peer
#define LINK_PLACES_PER_PEER (LINK_PLACES_KEPT + 2) // to try: the record's, at the link port too, and every one kept
#define LINK_PLACE_ATTEMPTS 3 // a second and later place, in initiations

struct link_place {
        p8 key[32];
        p8 address[16];
        p16 port;
        p16 reserved; // zero, so the record is whole words; LINK_PLACE_ROUTE in a route record
        p32 seen;     // seconds of this machine's clock, when it was heard
};

/*      The file holds each machine's route record beside its places (Routes,
        below): the same size, with this where a place has zero, and its
        address in 0100::/64, the discard prefix (RFC 6666), so a reader from
        before routes that took one for a place sends to nowhere. Every
        reader of places passes them over. */
#define LINK_PLACE_ROUTE 0x5254

/*      A machine's public address, as it said it (link public, below), is kept
        the same way: beside its places, marked where a place has zero, and no
        place itself: it is the public route's alone. */
#define LINK_PLACE_PUBLIC 0x5055

static p8 link_place_is_route(const struct link_place address_to place)
{
        return place->reserved == LINK_PLACE_ROUTE;
}

//      A record of the file's that is no place: a route record or a public one.
static p8 link_place_apart(const struct link_place address_to place)
{
        return place->reserved != 0;
}

_Static_assert(sizeof(struct link_place) == 56,
               "a link place record is 56 bytes");

typedef struct
{
        struct link_place place[LINK_PLACES_MAX];
        positive count;
} link_places;

static p16 link_port(void);

/*      Whether a port is one a listener is on: this machine's link port, the
        link's own, or one below 32768. The ports a system hands a program
        that sends without binding are 32768 and up (Linux's 32768 to 60999,
        Darwin's 49152 to 65535), and a command's datagrams come from one: a
        place learned at one was where a command ran from, never where the
        machine listens, and it is not a place to dial. */
static p8 link_port_listens(p16 port)
{
        return port && (port < 32768 || port == LINK_PORT || port == link_port());
}

/*      The places as the file has them, without the ones at a port no
        listener is on (link_port_listens), which listeners before this kept
        from a command's datagrams: they are gone from the file at its next
        write, which starts from this. Route records are kept as they are. */
static fn link_places_load(link_places address_to places)
{
        positive got = 0;
        positive kept = 0;

        memory_zero(places, sizeof(address_to places));
        if (link_read_private_records(LINK_PLACES_PATH,
                                      (p8 address_to)places->place,
                                      sizeof(places->place),
                                      sizeof(struct link_place),
                                      address_of got) < 0)
                return;
        places->count = got / sizeof(struct link_place);
        for (positive at = 0; at < places->count; at++)
                if (places->place[at].reserved || link_port_listens(places->place[at].port))
                        places->place[kept++] = places->place[at];
        memory_zero(places->place + kept, (places->count - kept) * sizeof(struct link_place));
        places->count = kept;
}

static bipolar link_places_save(link_places address_to places)
{
        return link_file_replace(LINK_PLACES_PATH, places->place,
                                 places->count * sizeof(struct link_place),
                                 true);
}

/* Removes the record at at: the last record takes its place, so the order is
   not kept. Returns the count left. */
static positive link_places_drop(link_places address_to places, positive at)
{
        places->count--;
        if (at != places->count)
                memory_copy(places->place + at, places->place + places->count,
                            sizeof(struct link_place));
        return places->count;
}

/*      The place to drop when the file is full: the oldest place, and a route
        record only when there is no place left to drop. */
static positive link_places_oldest(link_places address_to places)
{
        positive oldest = places->count;

        for (positive look = 0; look < places->count; look++)
                if (oldest == places->count ||
                    link_place_apart(places->place + oldest) > link_place_apart(places->place + look) ||
                    (link_place_apart(places->place + oldest) == link_place_apart(places->place + look) &&
                     places->place[look].seen < places->place[oldest].seen))
                        oldest = look;
        return oldest;
}

//      Bluetooth's places (bluetooth.c): a machine's are kept in link.bluetooth by its key, and never here or in its record.
static p8 link_bluetooth_place(p8 address_to address);
static fn link_bluetooth_place_text(p8 address_to address, p16 port, p8 address_to text);

static p8 link_place_same(const p8 address_to a, p16 a_port,
                          const p8 address_to b, p16 b_port)
{
        return a_port == b_port && !memory_compare((p8 address_to)a, (p8 address_to)b, 16);
}

static p8 link_address_unicast(p8 address_to address);
static p8 link_address_relayed(const p8 address_to address);

/* Keeps a place its peer was heard at: the newest of the peer's, and the
   oldest of the file's dropped to make room. A place is never kept twice. */
static fn link_place_learn(p8 address_to key, p8 address_to address, p16 port)
{
        link_places places;
        positive at;
        positive oldest;
        positive mine = 0;
        p32 now = (p32)(system_clock_ns(0) / 1000000000ull);

        //      A relay's stand-in address (Relay, below) is no place, nor is one of
        //      Bluetooth's (bluetooth.c).
        if (!link_address_unicast(address) || link_address_relayed(address) ||
            link_bluetooth_place(address))
                return;
        link_places_load(address_of places);
        for (at = 0; at < places.count; at++)
                if (!link_place_apart(places.place + at) &&
                    crypto_same(places.place[at].key, key, 32) &&
                    link_place_same(places.place[at].address, places.place[at].port,
                                    address, port))
                        break;
        if (at < places.count)
        {
                places.place[at].seen = now;
        }
        else
        {
                for (positive look = 0; look < places.count; look++)
                        if (!link_place_apart(places.place + look) &&
                            crypto_same(places.place[look].key, key, 32))
                                mine++;
                if (mine >= LINK_PLACES_KEPT)
                {
                        oldest = places.count;
                        for (positive look = 0; look < places.count; look++)
                                if (!link_place_apart(places.place + look) &&
                                    crypto_same(places.place[look].key, key, 32) &&
                                    (oldest == places.count ||
                                     places.place[look].seen < places.place[oldest].seen))
                                        oldest = look;
                        (void)link_places_drop(address_of places, oldest);
                }
                if (places.count == LINK_PLACES_MAX)
                        link_places_drop(address_of places, link_places_oldest(address_of places));
                at = places.count++;
                memory_copy(places.place[at].key, key, 32);
                memory_copy(places.place[at].address, address, 16);
                places.place[at].port = port;
                places.place[at].reserved = 0;
                places.place[at].seen = now;
        }
        (void)link_places_save(address_of places);
        crypto_forget(address_of places, sizeof places);
}

static p8 link_place_known(struct link_place address_to tried, positive count,
                           struct link_place address_to place)
{
        for (positive at = 0; at < count; at++)
                if (link_place_same(tried[at].address, tried[at].port,
                                    place->address, place->port))
                        return true;
        return false;
}

/*
        The places to try for a peer, in order: the one its record names
        first (and at the link port, when the record has another), then every
        one it was heard at, newest first, each at most once: up to
        LINK_PLACES_PER_PEER, which is all the file keeps of one peer. Returns
        how many were put in into.
*/
static p16 link_port(void);

static positive link_places_for(p8 address_to key, p8 address_to first,
                                p16 first_port, struct link_place address_to into)
{
        link_places places;
        positive count = 1;
        p16 def_port = link_port();

        //      A record that kept a command's port, as listeners before this
        //      wrote one, is dialled at the link port.
        if (!link_port_listens(first_port))
                first_port = def_port;
        memory_zero(into, sizeof(struct link_place) * LINK_PLACES_PER_PEER);
        memory_copy(into[0].key, key, 32);
        memory_copy(into[0].address, first, 16);
        into[0].port = first_port;
        // If peer->port was ever poisoned with an ephemeral client source port, always try the default listener port too.
        if (first_port != def_port && def_port && count < LINK_PLACES_PER_PEER)
        {
                memory_copy(into[count].key, key, 32);
                memory_copy(into[count].address, first, 16);
                into[count].port = def_port;
                count++;
        }
        link_places_load(address_of places);
        while (count < LINK_PLACES_PER_PEER)
        {
                positive best = places.count;

                for (positive at = 0; at < places.count; at++)
                {
                        struct link_place address_to kept = places.place + at;

                        if (link_place_apart(kept) ||
                            !crypto_same(kept->key, key, 32) ||
                            link_place_known(into, count, kept))
                                continue;
                        if (best == places.count ||
                            kept->seen > places.place[best].seen)
                                best = at;
                }
                if (best == places.count)
                        break;
                into[count++] = places.place[best];
        }
        crypto_forget(address_of places, sizeof places);
        return count;
}

static p16 link_port(void)
{
        p8 word[16];
        bipolar port;

        host_read_word(LINK_PORT_PATH, word, sizeof word);
        port = link_decimal((string_address)word);
        return port > 0 && port < 65536 ? (p16)port : LINK_PORT;
}

// Addresses ------------------------------------------------------------

/*
        Every address is held as IPv6, IPv4 mapped when it is IPv4, which is
        what a dual-stack socket reports and what a peer record keeps.
*/
static fn link_address_v4(p8 address_to into, p32 host)
{
        memory_zero(into, 10);
        into[10] = 0xff;
        into[11] = 0xff;
        network_store_32(into + 12, host);
}

static p8 link_address_mapped(p8 address_to address)
{
        static const p8 prefix[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff};

        return !memory_compare(address, prefix, 12);
}

/*
        An address one machine can be at: not 0.0.0.0 or ::, not a multicast
        group (224/4, ff00::/8) and not the reserved block that holds the
        limited broadcast (240/4). A peer recorded at one of them is a
        datagram to nobody, or to everybody, for as long as the record lives.
*/
static p8 link_address_unicast(p8 address_to address)
{
        if (link_address_mapped(address))
        {
                p32 host = network_load_32(address + 12);

                return host >> 24 && host < 0xe0000000u;
        }
        //      0100::/64 is the discard prefix: a relay's stand-in (Relay) and
        //      a route record are there, and neither is a machine's.
        if (address[0] == 0x01 && memory_span_byte(address + 1, 0, 7) == 7)
                return false;
        return address[0] != 0xff && memory_span_byte(address, 0, 16) != 16;
}

/*
        HOST, HOST:PORT, [V6] or [V6]:PORT. A name is looked up once, now, over
        IPv4: an address is a cache of where a key last was, and the next
        datagram from the peer corrects it. What it comes to is one machine's
        address, and not the address of none or of many. A host with no port
        is on the one `moonwater link port` kept, the default where none is.
*/
static p8 link_parse_place(string_address text, p8 address_to address,
                             p16 address_to port)
{
        p8 host[256];
        positive length = string_length(text);
        string_address colon = null;

        address_to port = link_port();

        if (text[0] == '[')
        {
                string_address close = string_first_of(text, ']');

                if (!close)
                        return false;
                if (close[1] == ':')
                        colon = close + 1;
                else if (close[1])
                        return false;
                length = (positive)(close - text - 1);
                //      One pair of brackets, which is the literal's own to
                //      take off where there is no port.
                if (length >= sizeof host || text[1] == '[')
                        return false;
                memory_copy(host, text + 1, length);
                host[length] = 0;
                if (!net_ipv6_literal(host, length, address))
                        return false;
        }
        else
        {
                string_address first = string_first_of(text, ':');
                p8 bare = first && string_first_of(first + 1, ':');

                //      A name or an IPv4 address and a port, or an IPv6
                //      address and none.
                colon = bare ? null : first;
                length = colon ? (positive)(colon - text) : length;
                if (!length || length >= sizeof host)
                        return false;
                memory_copy(host, text, length);
                host[length] = 0;

                if (bare)
                {
                        if (!net_ipv6_literal(host, length, address))
                                return false;
                }
                else
                {
                        p32 found = 0;

                        if (net_resolve_v4_apart((string_address)host,
                                                 address_of found, 3) != DNS_OK)
                                return false;
                        link_address_v4(address, found);
                }
        }

        if (colon)
        {
                bipolar value = link_decimal(colon + 1);

                if (value <= 0 || value > 65535)
                        return false;
                address_to port = (p16)value;
        }
        return link_address_unicast(address);
}

// Digits and colons only: what this writes can be printed to a terminal.
static fn link_place_text(p8 address_to address, p16 port, p8 address_to text)
{
        positive used = 0;

        if (link_bluetooth_place(address))
        {
                link_bluetooth_place_text(address, port, text);
                return;
        }
        if (link_address_mapped(address))
                used = host_into(text, network_load_32(address + 12));
        else
        {
                text[used++] = '[';
                for (positive at = 0; at < 16; at += 2)
                {
                        used += positive_into_base(text + used,
                                                   network_load_16(address + at),
                                                   16, false);
                        text[used++] = at < 14 ? ':' : ']';
                }
        }
        text[used++] = ':';
        used += positive_into(text + used, port);
        text[used] = 0;
}

static fn link_socket_address(socket_address_internet6 address_to into,
                              p8 address_to address, p16 port)
{
        *into = (socket_address_internet6){
            .family = AF_INET6, .port = network_order_16(port)};
#if defined(MACOS)
        into->length = sizeof *into;
#endif
        memory_copy(into->host, address, 16);
}

static p8 link_address_from_sockaddr(const socket_address_internet6 address_to from,
                                     p8 address_to address, p16 address_to port)
{
        if (from->family == AF_INET6)
        {
                memory_copy(address, (p8 address_to)from->host, 16);
                address_to port = network_order_16(from->port);
                return true;
        }
        if (from->family == AF_INET)
        {
                const socket_address_internet address_to v4 =
                        (const socket_address_internet address_to)from;

                link_address_v4(address, network_order_32(v4->host));
                address_to port = network_order_16(v4->port);
                return true;
        }
        return false;
}

// Routes ------------------------------------------------------------------

/*
        The ways to a linked machine, tried in this order when it does not
        answer where it was last heard:

                direct    the address its record names, at its port and at
                          the link port (link_places_for's first one or two)
                address   every other address it was heard at, each place
                          link.places keeps of it, all of them at once
                sweep     the hosts of its last subnet and of this machine's
                relay     a machine linked to both, which forwards the sealed
                          datagrams and reads none of them
                public    its public address, and only with link public on

        A route after direct is tried only once direct has been silent for its
        whole budget, so a link that answers where it was is never slowed by
        the others. Per machine the table keeps the route that last worked and
        when, and for each route the last attempt's outcome as the stable tag
        a status and a refusal both say (NO-ANSWER, NO-ROUTE, LISTENER-OFF,
        NET-SUBNET, GROUP-KEY, ...) and how many times in a row it failed: a
        route other than direct that failed is not tried again before
        LINK_ROUTE_WAIT_FIRST seconds, doubling to LINK_ROUTE_WAIT_LAST, and a
        route that works starts its count again. The table lives in memory and
        in link.places, one record a machine beside its places, so it is never
        a file of its own to go stale.
*/
#define LINK_ROUTE_NONE 0
#define LINK_ROUTE_DIRECT 1
#define LINK_ROUTE_ADDRESS 2
#define LINK_ROUTE_SWEEP 3
#define LINK_ROUTE_RELAY 4
#define LINK_ROUTE_PUBLIC 5
#define LINK_ROUTES 6 // the routes, and none before them

static const string_address link_route_names[LINK_ROUTES] = {
    "none", "direct", "address", "sweep", "relay", "public"};

#define LINK_WHY_NONE 0
#define LINK_WHY_NO_ANSWER 1    // sent, and nothing came back
#define LINK_WHY_NO_ROUTE 2     // this machine has no way there
#define LINK_WHY_LISTENER_OFF 3 // the place says nothing listens on the port
#define LINK_WHY_NET_SUBNET 4   // nothing came back, and the place is on no subnet here
#define LINK_WHY_GROUP_KEY 5    // it answers a group under another key
#define LINK_WHY_BAD_KEY 6      // a machine answered with another key
#define LINK_WHY_NONE_KNOWN 7   // not tried: nothing to try it at
#define LINK_WHY_BACKOFF 8      // not tried: it failed lately, and its wait is not over
#define LINK_WHY_OFF 9          // not tried: switched off
#define LINK_WHY_REFUSED 10     // a relay said no
#define LINK_WHY_WORKED 11      // the route that worked
#define LINK_WHYS 12

static const string_address link_why_tags[LINK_WHYS] = {
    "", "NO-ANSWER", "NO-ROUTE", "LISTENER-OFF", "NET-SUBNET", "GROUP-KEY",
    "BAD-KEY", "NONE-KNOWN", "BACKOFF", "OFF", "RELAY-REFUSED", "WORKED"};

#define LINK_ROUTE_WAIT_FIRST 10 // seconds after a route first failed
#define LINK_ROUTE_WAIT_LAST 300 // the longest wait
#define LINK_ROUTE_FAILS_MOST 15

struct link_route {
        p8 key[32];
        p8 used;
        p8 via;                    // the route that last worked, 0 for none
        p8 tried;                  // the routes the last attempt tried, a bit each
        p8 why[LINK_ROUTES];       // each one's outcome in the last attempt
        p8 fails[LINK_ROUTES];     // its failures in a row
        p32 failed[LINK_ROUTES];   // seconds, when it last failed
        p32 worked;                // seconds, when via last worked
        p8 via_name[WATERLINK_NAME_MAX]; // the relay's name, for a relay
};

/*      A route record, in link.places beside the places and the same size:

                address[0..7]   0100::/64's first half, the discard prefix
                address[8]      the route that last worked
                address[9]      the routes the last attempt tried, a bit each
                address[10..12] each route's outcome, a nibble each from direct
                address[13..15] each route's failures in a row, a nibble each
                port            the low sixteen bits of when a route after
                                direct last failed, in seconds: its wait is
                                five minutes at the most, so a failure is
                                found again from the clock within eighteen
                                hours, and one older than that waits no more
                reserved        LINK_PLACE_ROUTE
                seen            when the route last worked */
#define LINK_ROUTE_RECORD_AT 8

static struct link_route link_routes[LINK_PEERS_MAX];
static p8 link_routes_known; // the table has been read from the file

static p32 link_route_clock(void)
{
        return (p32)(system_clock_ns(0) / 1000000000ull);
}

static p8 link_nibble(const p8 address_to bytes, positive at)
{
        return (p8)((bytes[at / 2] >> ((at & 1) * 4)) & 15);
}

static fn link_nibble_put(p8 address_to bytes, positive at, p8 value)
{
        positive shift = (at & 1) * 4;

        bytes[at / 2] = (p8)((bytes[at / 2] & ~(15u << shift)) | ((value & 15u) << shift));
}

static fn link_route_to_record(const struct link_route address_to route,
                               struct link_place address_to record)
{
        p8 address_to data = record->address + LINK_ROUTE_RECORD_AT;
        p32 failed = 0;

        memory_zero(record, sizeof(address_to record));
        memory_copy(record->key, route->key, 32);
        record->address[0] = 0x01;
        data[0] = route->via;
        data[1] = route->tried;
        for (positive kind = 1; kind < LINK_ROUTES; kind++)
        {
                link_nibble_put(data + 2, kind - 1, route->why[kind]);
                link_nibble_put(data + 5, kind - 1, route->fails[kind]);
                if (kind != LINK_ROUTE_DIRECT && route->failed[kind] > failed)
                        failed = route->failed[kind];
        }
        record->port = (p16)failed;
        record->reserved = LINK_PLACE_ROUTE;
        record->seen = route->worked;
}

static fn link_route_from_record(const struct link_place address_to record,
                                 struct link_route address_to route, p32 now)
{
        const p8 address_to data = record->address + LINK_ROUTE_RECORD_AT;
        //      The latest second before now whose low sixteen bits are the
        //      record's.
        p32 failed = now - (p32)((p16)(now - record->port));

        memory_zero(route, sizeof(address_to route));
        memory_copy(route->key, record->key, 32);
        route->used = true;
        route->via = data[0] < LINK_ROUTES ? data[0] : 0;
        route->tried = data[1];
        route->worked = record->seen;
        for (positive kind = 1; kind < LINK_ROUTES; kind++)
        {
                p8 why = link_nibble(data + 2, kind - 1);

                route->why[kind] = why < LINK_WHYS ? why : 0;
                route->fails[kind] = link_nibble(data + 5, kind - 1);
                if (route->fails[kind] && kind != LINK_ROUTE_DIRECT)
                        route->failed[kind] = failed;
        }
}

//      The routes as the file has them, into the table: once in a process.
static fn link_routes_load(void)
{
        link_places places;
        positive used = 0;
        p32 now = link_route_clock();

        memory_zero(link_routes, sizeof link_routes);
        link_places_load(address_of places);
        for (positive at = 0; at < places.count && used < LINK_PEERS_MAX; at++)
                if (link_place_is_route(places.place + at))
                        link_route_from_record(places.place + at, link_routes + used++, now);
        crypto_forget(address_of places, sizeof places);
        link_routes_known = true;
}

static struct link_route address_to link_route_for(const p8 address_to key, p8 create)
{
        struct link_route address_to free_slot = null;

        if (!link_routes_known)
                link_routes_load();
        for (positive at = 0; at < LINK_PEERS_MAX; at++)
        {
                struct link_route address_to route = link_routes + at;

                if (route->used && crypto_same(route->key, (p8 address_to)key, 32))
                        return route;
                if (!route->used && !free_slot)
                        free_slot = route;
        }
        if (!create || !free_slot)
                return null;
        memory_zero(free_slot, sizeof(address_to free_slot));
        memory_copy(free_slot->key, key, 32);
        free_slot->used = true;
        return free_slot;
}

//      The route's record into link.places, in the place of the one it had.
static bipolar link_route_save(const struct link_route address_to route)
{
        link_places places;
        positive at;
        bipolar saved;

        link_places_load(address_of places);
        for (at = 0; at < places.count; at++)
                if (link_place_is_route(places.place + at) &&
                    crypto_same(places.place[at].key, (p8 address_to)route->key, 32))
                        break;
        if (at == places.count)
        {
                if (places.count == LINK_PLACES_MAX)
                        (void)link_places_drop(address_of places, link_places_oldest(address_of places));
                at = places.count++;
        }
        link_route_to_record(route, places.place + at);
        saved = link_places_save(address_of places);
        crypto_forget(address_of places, sizeof places);
        return saved;
}

//      The wait after a route's fails-th failure in a row, in seconds.
static p32 link_route_wait(p8 fails)
{
        p32 wait = LINK_ROUTE_WAIT_FIRST;

        for (p8 at = 1; at < fails && wait < LINK_ROUTE_WAIT_LAST; at++)
                wait *= 2;
        return wait < LINK_ROUTE_WAIT_LAST ? wait : LINK_ROUTE_WAIT_LAST;
}

//      Seconds until a route may be tried again, 0 when it may be now. Direct
//      always may: it is where the machine was, and nothing is slower than
//      not asking there.
static p32 link_route_left(const struct link_route address_to route, p8 kind, p32 now)
{
        p32 until;

        if (kind == LINK_ROUTE_DIRECT || !route->fails[kind] || now < route->failed[kind])
                return 0;
        until = route->failed[kind] + link_route_wait(route->fails[kind]);
        return now < until ? until - now : 0;
}

//      An attempt begins: what the last one said of each route is cleared,
//      and the counts and waits stay.
static fn link_route_begin(struct link_route address_to route)
{
        route->tried = 0;
        memory_zero(route->why, sizeof route->why);
}

static fn link_route_failed(struct link_route address_to route, p8 kind, p8 why, p32 now)
{
        route->tried |= (p8)(1u << kind);
        route->why[kind] = why ? why : LINK_WHY_NO_ANSWER;
        if (route->fails[kind] < LINK_ROUTE_FAILS_MOST)
                route->fails[kind]++;
        route->failed[kind] = now;
}

static fn link_route_worked(struct link_route address_to route, p8 kind,
                            const p8 address_to via_name, p32 now)
{
        route->tried |= (p8)(1u << kind);
        route->via = kind;
        route->worked = now;
        route->why[kind] = LINK_WHY_WORKED;
        route->fails[kind] = 0;
        route->failed[kind] = 0;
        memory_zero(route->via_name, sizeof route->via_name);
        if (via_name)
                string_copy_bounded((string_address)route->via_name, (string_address)via_name,
                                    sizeof route->via_name);
}

/*      The route a dial takes after the one it is on: the first after it
        that has something to try (have, a bit a route) and is due. A route
        passed over says why: OFF for one switched off (off), NONE-KNOWN for
        one with nothing to try (empty), BACKOFF for one whose wait is not
        over. A route in none of the three is not one this dial has, and says
        nothing. LINK_ROUTES when there is none left. */
static p8 link_route_next(struct link_route address_to route, p8 after, p8 have,
                          p8 empty, p8 off, p32 now)
{
        for (p8 kind = after + 1; kind < LINK_ROUTES; kind++)
        {
                p8 bit = (p8)(1u << kind);

                if (off & bit)
                        route->why[kind] = LINK_WHY_OFF;
                else if (!(have & bit))
                {
                        if (empty & bit)
                                route->why[kind] = LINK_WHY_NONE_KNOWN;
                }
                else if (link_route_left(route, kind, now))
                        route->why[kind] = LINK_WHY_BACKOFF;
                else
                        return kind;
        }
        return LINK_ROUTES;
}

/*      How many of a peer's places (link_places_for's) are its direct route:
        the record's, and the record's at the link port when that is the
        next. */
static positive link_places_direct(const struct link_place address_to places, positive count)
{
        return count > 1 && !memory_compare((p8 address_to)places[0].address,
                                            (p8 address_to)places[1].address, 16)
                   ? 2
                   : count ? 1 : 0;
}

//      Which route a place that answered is: direct when it is one of the
//      direct places, and address otherwise.
static p8 link_address_relayed(const p8 address_to address);

static p8 link_places_route(const struct link_place address_to places, positive direct,
                            const p8 address_to address, p16 port)
{
        if (link_address_relayed(address))
                return LINK_ROUTE_RELAY;
        for (positive at = 0; at < direct; at++)
                if (link_place_same(places[at].address, places[at].port, address, port))
                        return LINK_ROUTE_DIRECT;
        return LINK_ROUTE_ADDRESS;
}

/*
        The public route: a machine's public address, the last way tried. OFF
        unless moonwater link public on (LINK_PUBLIC_PATH holds "on"; no file
        is off), because it is two things at once: this machine tells each
        machine it links with its own public address (what discovery found,
        src/net/discovery.c), which only helps when its link port is open to
        the internet there (a port forward, or a NAT that keeps the port), and
        it dials the public address a machine told it when nothing nearer
        answered. Nothing here opens a port: the switch says the person has.
        What a machine told is kept in link.places, one public record a
        machine (LINK_PLACE_PUBLIC), whatever this machine's switch says, and
        dialled only while it is on.
*/
static p8 link_public_on(void)
{
        p8 word[8];

        host_read_word(LINK_PUBLIC_PATH, word, sizeof word);
        return string_equals((string_address)word, "on");
}

//      The public places a machine told this one: into, how many.
static positive link_public_places(const p8 address_to key, struct link_place address_to into, positive room)
{
        link_places places;
        positive count = 0;

        link_places_load(address_of places);
        for (positive at = 0; at < places.count && count < room; at++)
                if (places.place[at].reserved == LINK_PLACE_PUBLIC &&
                    crypto_same(places.place[at].key, (p8 address_to)key, 32))
                {
                        into[count] = places.place[at];
                        into[count++].reserved = 0;
                }
        crypto_forget(address_of places, sizeof places);
        return count;
}

//      A machine's public address as it said it, in the place of the one it said before.
//      True when the file was written for it: false for the one it has already.
static p8 link_public_keep(const p8 address_to key, const p8 address_to address, p16 port)
{
        link_places places;
        positive at;

        link_places_load(address_of places);
        for (at = 0; at < places.count; at++)
                if (places.place[at].reserved == LINK_PLACE_PUBLIC &&
                    crypto_same(places.place[at].key, (p8 address_to)key, 32))
                        break;
        if (at < places.count && link_place_same(places.place[at].address, places.place[at].port,
                                                 address, port))
        {
                crypto_forget(address_of places, sizeof places);
                return false;
        }
        if (at == places.count)
        {
                if (places.count == LINK_PLACES_MAX)
                        (void)link_places_drop(address_of places, link_places_oldest(address_of places));
                at = places.count++;
        }
        memory_zero(places.place + at, sizeof(struct link_place));
        memory_copy(places.place[at].key, key, 32);
        memory_copy(places.place[at].address, address, 16);
        places.place[at].port = port;
        places.place[at].reserved = LINK_PLACE_PUBLIC;
        places.place[at].seen = (p32)(system_clock_ns(0) / 1000000000ull);
        (void)link_places_save(address_of places);
        crypto_forget(address_of places, sizeof places);
        return true;
}

/*      A relay's stand-in for the place of a machine reached through it
        (Relay, below): in 0100::/64, the discard prefix, so it is sent
        nowhere by anything that does not know it, and never kept as a
        place. */
static const p8 link_relay_prefix[12] = {0x01, 0, 0, 0, 0, 0, 0, 0, 'W', 'L', 'R', 'Y'};

static p8 link_address_relayed(const p8 address_to address)
{
        return !memory_compare((p8 address_to)address, (p8 address_to)link_relay_prefix,
                               sizeof link_relay_prefix);
}

// The lock --------------------------------------------------------------

/*
        The listener holds a write lock on /run/moonwater/link.lock for as long
        as it runs. A record lock and not flock, because the kernel will say
        who holds a record lock: `link off` asks, opens the holder as a pidfd,
        asks again, and only then signals -- so a pid that ended and was reused
        between the two is never the one signalled (host_lock_signal).
*/

// Sessions ---------------------------------------------------------------

struct link_keys {
        crypto_aesgcm_key send;
        crypto_aesgcm_key receive;
        struct waterlink_replay replay;
        p64 counter;
        p64 made;
        p32 ours;
        p32 theirs;
        p8 live;
};

struct link_stream {
        bipolar fd;
        positive skip; // bytes of the frame in hand already written
        p8 key;
        p8 flags;
        p8 done;
        p8 quiet;  // it said "not now", and no wait has heard it since
        p8 socket; // asked with MSG_DONTWAIT, since it is not opened again
        bipolar error; // why a read or write failed, as a negative number; 0 while it did not
        p64 written;   // bytes of a transfer's file written
        p64 started;   // and how many of them the disk was asked to begin on
};

struct link_fs_buf {
        p8 address_to data;
        positive pos, len, cap;
};

struct link_fs_state {
        struct link_fs_buf in;
        struct link_fs_buf out;
};

struct link_fs_reply {
        p32 req_id;
        p8 op;
        p32 length;
        p8 address_to data;
};

struct link_fs_client;

struct link_session {
        p8 used;
        p8 finished;
        p8 dialed; // this machine dialled it: the keeper dials it again when it drops
        p8 kind;
        p8 name[WATERLINK_NAME_MAX];
        p32 named; // the generation of this machine's name this session last said (link_nearby.name_gen)
        p8 names;  // the names the far end said that changed the record, which a session has only so many of
        p8 peer[32];
        p64 conversation;
        p8 address[16];
        p16 port;
        p8 moved; // the address changed under a datagram that passed: the peers file is told at the turn's end
        p8 route; // how it was reached (LINK_ROUTE_*): direct for one the far end opened
        p8 via[WATERLINK_NAME_MAX]; // the relay's name, when route is relay
        struct link_keys now;
        struct link_keys next;   // made by a rekey, waiting to be confirmed
        struct link_keys before; // what the last rekey replaced
        p64 opened;
        p64 keyings; // how many handshakes this session has made
        p64 heard;
        p64 spoke;
        p64 noted; // the second the state file last had it seen
        p64 tx_packets;
        p64 rx_packets;
        p64 tx_bytes;
        p64 rx_bytes;
        p8 hwid_sent;
        p8 hwid_heard;
        p8 public_said; // this machine's public address was told on it, or there was none to tell
        p8 publics;     // the public addresses the far end said that changed the places file, which a session has only so many of
        struct waterlink_link address_to link;

        //      The streams, and the command behind them at the machine.
        struct link_stream reads[2];  // a descriptor read into a key
        struct link_stream writes[2]; // a key written to a descriptor
        bipolar pid;
        bipolar pidfd;
        p8 pid_quiet; // still running when last asked
        bipolar terminal; // a shell's, both a read and a write
        p8 exited;
        b32 status;
        p64 exited_at;
        p8 exit_sent;
        p8 failed;
        p8 answered;
        p8 refused;
        p8 refusal[128];
        p32 mode; // what a pulled file is made with: the far file's, when it said
        p8 packed; // a pushed file's staging file holds dictionary frames, to unpack at the end
        p8 part[LINK_PATH_MOST + 32]; // a transfer's staging file
        p8 whole[LINK_PATH_MOST + 1]; // and the name it becomes
        p8 address_to asking; // a request in several frames, as they come: a mapping of asking_room bytes, asking_length of them come
        positive asking_room, asking_length;
        struct link_fs_state address_to fs;
        struct link_fs_client address_to fs_client;
        struct link_pad address_to pad; // a pad session's, at either end (pad.c)
        struct link_cast address_to cast; // a session two listeners keep: the cast engine's channels (cast.c)
        struct link_app address_to app; // a bench's or a sync's, at either end (sync.c)
};

/*
        What the listener knows that the files do not: which peers it has
        heard, from where and when, and what is open. It lives in the
        listener as this record and is written as it is, so `moonwater link`
        reads the same bytes back rather than parsing text.
*/
typedef struct
{
        p8 key[32];
        p8 address[16];
        p16 port;
        p64 seen;    // seconds, this machine's clock
        p64 changed; // seconds: when the address last changed, 0 for never
        p8 was[16];  // the address it changed from
        p16 was_port;
} link_seen_entry;

//      The newest initiation stamp taken from a key: older ones are replays.
typedef struct
{
        p8 key[32];
        p8 stamp[WATERLINK_STAMP_BYTES];
} link_stamp_entry;

typedef struct
{
        p8 key[32];
        p8 name[WATERLINK_NAME_MAX];
        p8 kind;
        p8 address[16];
        p16 port;
        p64 seconds; // open for
        p64 rtt;     // microseconds, smoothed
        p64 tx_packets;
        p64 rx_packets;
        p64 tx_bytes;
        p64 rx_bytes;
        p8 carrier[24]; // udp, tcp, tcp through the proxy, or modem (link_tcp_carrier_word)
        p8 route;       // how it was reached (LINK_ROUTE_*)
        p8 via[WATERLINK_NAME_MAX]; // the relay's name, for a relay
} link_open_entry;

/*
        What the listener did with each initiation and greeting that came to
        it since it started, for `moonwater link doctor`: how many it took,
        and how many it dropped for each reason, with where and when the last
        of each came from and whether over TCP. A pairing or a link that
        fails at the other end leaves nothing to see there but this, so every
        drop is counted, never only logged. The reasons are stable words.
*/
#define LINK_DROP_NOT_LINK 0    // no datagram of the link's: another program's, or mangled
#define LINK_DROP_GATE 1        // to no key held here: another machine's, or a group or code not held
#define LINK_DROP_PROOF 2       // passed the gate and its handshake did not open: a wrong code or group secret
#define LINK_DROP_UNKNOWN_KEY 3 // from a key no machine linked here has
#define LINK_DROP_SHUT 4        // from a machine switched off or blocked here
#define LINK_DROP_REPLAY 5      // older than one taken from the same key
#define LINK_DROP_CLOCK 6       // a greeting whose clock is more than an hour from this one's
#define LINK_DROP_REFUSED 7     // a greeting the code or group would not keep (a name it does not wait for, taken)
#define LINK_DROP_LOAD 8        // answered with a cookie, under load
#define LINK_DROP_FULL 9        // no session free for it
#define LINK_DROPS 10

static const string_address link_drop_tags[LINK_DROPS] = {
    "NOT-LINK", "GATE", "PROOF", "UNKNOWN-KEY", "SHUT", "REPLAY", "CLOCK", "REFUSED", "LOAD", "FULL"};

typedef struct
{
        p8 address[16];
        p16 port;
        p8 tcp;
        p8 reserved;
        p32 at; // seconds, this machine's clock
} link_drop_last;

typedef struct
{
        p32 count[LINK_DROPS];
        p32 greeted; // greetings of a group or code taken
        p32 opened;  // initiations that made or rekeyed a session
        p32 since;   // seconds: when the listener started
        link_drop_last last[LINK_DROPS];
} link_drops;

typedef struct
{
        link_seen_entry seen[LINK_PEERS_MAX];
        p32 seen_count;
        p32 open_count;
        link_drops drops;
        //      Not in the file: the file is the head above, then open_count
        //      records, which are here (link_state_load, link_state_write).
        link_open_entry address_to open;
} link_state;

#define LINK_STATE_HEAD offset_of(link_state, open)

static const string_address link_kind_names[] = {"open", "shell", "run",
                                                  "push", "pull", "log", "fs",
                                                  "pad", "bench", "sync"};
static const p8 link_kind_asks[] = {0, LINK_ASK_SHELL, LINK_ASK_RUN,
                                    LINK_ASK_PUSH, LINK_ASK_PULL, LINK_ASK_LOG,
                                    LINK_ASK_FS, LINK_ASK_PAD, LINK_ASK_BENCH,
                                    LINK_ASK_SYNC};

typedef struct
{
        bipolar socket;
        p8 socket_quiet; // read to its end, and no wait has heard it since
        positive socket_room; // the buffers asked of the socket, each way
        p64 now;           // the turn's clock, which a frame posted in it carries
        p64 wall;          // this machine's clock in seconds, read at
        p64 wall_read;     // this turn's clock
        p64 granted;       // when the sessions were last held to the peers
        p8 server;
        p8 gso;
        p8 heard_modem; // the datagram being taken came off the modem: it has no place
        p8 heard_tcp;   // the datagram being taken came on a TCP connection
        p8 v4; // no IPv6 here: the socket is AF_INET
        struct waterlink_identity me;
        struct waterlink_admission admission;
        struct link_session address_to session; // the table: link_session_first, or the listener's (link_sessions_reserve)
        positive sessions;      // [0, sessions) is every slot used since the table was made: what a walk of it covers
        positive sessions_most; // the slots the table has
        link_stamp_entry stamp[LINK_PEERS_MAX];
        positive stamps;
        p8 stamps_dirty; // changed since /root/link.stamps was written
        link_state state;
        p64 state_written;
        p8 state_dirty;
        //      A run of full datagrams for one place, sent as segments.
        p8 batch[LINK_SEGMENTS * WATERLINK_DATAGRAM];
        positive batched;
        p8 batch_address[16];
        p16 batch_port;
        p64 put_at; // the time of the flush sending now: what a datagram put in the modem's queue is stamped with
} link_service;

static struct link_session link_session_first[LINK_SESSIONS];
static link_open_entry link_open_first[LINK_SESSIONS];
static link_service link_self = {.session = link_session_first, .sessions = LINK_SESSIONS, .sessions_most = LINK_SESSIONS,
                                 .state = {.open = link_open_first}};

//      A mapping of n bytes, zeroed, or null.
static address_any link_map(positive n)
{
        bipolar mapped = system_call_6(syscall(mmap), 0, n, FILE_PROTECT_READ | FILE_PROTECT_WRITE,
                                       FILE_MAP_PRIVATE | FILE_MAP_ANONYMOUS, (positive)(bipolar)-1, 0);

        return mapped < 0 && mapped > -4096 ? null : (address_any)mapped;
}

/*
        The listener's state file read whole: its head into state, and
        state->open pointed at its records, in a block kept for the next read
        and grown to the file. False, and state zeroed with no records, when
        the file is not there or not whole.
*/
static p8 link_state_load(link_state address_to state)
{
        static p8 address_to whole;
        static positive whole_room;
        positive length = 0;

        memory_zero(state, sizeof(address_to state));
        for (positive tries = 0; tries < 2; tries++)
        {
                if (whole && link_read_private_records(LINK_STATE_PATH, whole, whole_room, 1,
                                                       address_of length) >= 0)
                        break;
                if (whole && link_unread.why != LINK_UNREAD_LARGE)
                        return false;
                if (whole)
                        system_call_2(syscall(munmap), (positive)whole, whole_room);
                whole_room = whole ? (positive)link_unread.size : LINK_STATE_HEAD + LINK_SESSIONS * sizeof(link_open_entry);
                whole = (p8 address_to)link_map(whole_room);
                if (!whole)
                        return whole_room = 0, false;
                length = 0;
        }
        if (length < LINK_STATE_HEAD)
                return false;
        memory_copy(state, whole, LINK_STATE_HEAD);
        if (length != LINK_STATE_HEAD + state->open_count * sizeof(link_open_entry))
        {
                memory_zero(state, sizeof(address_to state));
                return false;
        }
        state->open = (link_open_entry address_to)(whole + LINK_STATE_HEAD);
        return true;
}

/*      A slot of the table nobody holds, the table's next one when every one
        used is held; null when the table is full. */
static struct link_session address_to link_session_free(void)
{
        for (positive at = 0; at < link_self.sessions; at++)
                if (!link_self.session[at].used)
                        return link_self.session + at;
        if (link_self.sessions < link_self.sessions_most)
                return link_self.session + link_self.sessions++;
        return null;
}

//      One initiation or greeting dropped, counted with where it came from.
static fn link_drop(positive why, const p8 address_to address, p16 port)
{
        link_drops address_to drops = address_of link_self.state.drops;

        if (!link_self.server || why >= LINK_DROPS)
                return;
        if (drops->count[why] < 0xffffffffu)
                drops->count[why]++;
        memory_copy(drops->last[why].address, address, 16);
        drops->last[why].port = port;
        drops->last[why].tcp = link_self.heard_tcp;
        drops->last[why].at = (p32)(system_clock_ns(0) / 1000000000ull);
        link_self.state_dirty = true;
}

static p32 link_index_new(void)
{
        for (positive attempt = 0; attempt < 128; attempt++)
        {
                p32 index = 0;
                p8 taken = false;

                if (system_random_fill(address_of index, sizeof index, 0) < 0)
                        return 0;
                if (!index)
                        continue;
                for (positive at = 0; at < link_self.sessions; at++)
                {
                        struct link_session address_to s = link_self.session + at;

                        if (s->used && (s->now.ours == index ||
                                        s->next.ours == index ||
                                        s->before.ours == index))
                                taken = true;
                }
                if (!taken)
                        return index;
        }
        return 0;
}

/*
        A link starts with the arrays inside it and asks for bigger ones as
        its path's window grows (link.c): each is a mapping of its own, given
        here, and the one it replaces is unmapped. A link may take up to a
        256th of the machine's memory this way, which on a 16 GB machine is
        64 MB: slots for a window of 30 MB, a second of a gigabit path at a
        quarter of a second's round trip.
*/
#if defined(MACOS)
extern int sysctlbyname(const char *name, void *value, unsigned long *length, void *new_value, unsigned long new_length);
#endif

static positive link_memory_most(void)
{
        static positive most;

        if (!most)
        {
                positive total = 0;
#if defined(MACOS)
                unsigned long length = sizeof total;

                if (sysctlbyname("hw.memsize", &total, &length, null, 0) != 0)
                        total = 0;
#else
                positive information[14];

                if (system_call_1(syscall(sysinfo), (positive)information) >= 0)
                        total = information[4] * ((p32)information[13] ? (p32)information[13] : 1);
#endif
                most = total / 256 > sizeof(struct waterlink_link) ? total / 256
                                                                    : sizeof(struct waterlink_link);
        }
        return most;
}

//      What a link has mapped besides itself, given back.
static fn link_gather_settle(struct link_session address_to s);

static fn link_unmap_grown(struct waterlink_link address_to link)
{
        if (link->slot != link->slot_seed)
                system_call_2(syscall(munmap), (positive)link->slot,
                              (positive)link->slots * sizeof(struct waterlink_slot));
        if (link->held != link->held_seed)
                system_call_2(syscall(munmap), (positive)link->held,
                              waterlink_held_room(link->held_count));
}

/*
        The socket's buffers, each way: twice the most a link may have in
        flight, so a turn the loop spends elsewhere (a disk write, a burst of
        other sessions) is held by the kernel and not dropped at the door.
        Linux clamps SO_RCVBUF to net.core.rmem_max, 208 KiB on a stock
        kernel, which is 177 datagrams: less than one round trip at 13 ms and
        50 MB/s. The FORCE options pass that limit for a service with
        CAP_NET_ADMIN; without it the plain ask gets what the limit allows.
        Darwin has no FORCE and caps at kern.ipc.maxsockbuf. Asked again only
        to grow, never past the link's share of memory.
*/
#ifndef SO_SNDBUFFORCE
#define SO_SNDBUFFORCE 32
#define SO_RCVBUFFORCE 33
#endif

static fn link_socket_room(bipolar handle, positive want)
{
        positive most = link_memory_most();

        if (want > most)
                want = most;
        if (want > 1u << 30)
                want = 1u << 30;
        if (handle < 0 || want <= link_self.socket_room)
                return;
        link_self.socket_room = want;
        b32 room = (b32)want;
#ifndef MACOS
        if (socket_option_set((b32)handle, SOL_SOCKET, SO_RCVBUFFORCE,
                              address_of room, sizeof room) < 0)
#endif
                (void)socket_option_set((b32)handle, SOL_SOCKET, SO_RCVBUF,
                                        address_of room, sizeof room);
#ifndef MACOS
        if (socket_option_set((b32)handle, SOL_SOCKET, SO_SNDBUFFORCE,
                              address_of room, sizeof room) < 0)
#endif
                (void)socket_option_set((b32)handle, SOL_SOCKET, SO_SNDBUF,
                                        address_of room, sizeof room);
}

static fn link_grow(struct waterlink_link address_to link)
{
        p32 slots = waterlink_slots_wanted(link);
        p32 held = waterlink_held_wanted(link);
        positive grown = (slots ? slots : link->slots) * sizeof(struct waterlink_slot) +
                         waterlink_held_room(held ? held : link->held_count);

        if ((!slots && !held) || grown > link_memory_most())
                return;
        if (slots)
        {
                struct waterlink_slot address_to old = link->slot;
                positive count = link->slots;
                address_any room = link_map((positive)slots * sizeof(struct waterlink_slot));

                waterlink_slots_give(link, room, slots);
                if (room && old != link->slot_seed)
                        system_call_2(syscall(munmap), (positive)old, count * sizeof(struct waterlink_slot));
                link_socket_room(link_self.socket, 2 * waterlink_window_most(link));
        }
        if (held)
        {
                struct waterlink_held address_to old = link->held;
                positive count = link->held_count;
                address_any room = link_map(waterlink_held_room(held));

                waterlink_held_give(link, room, held);
                if (room && old != link->held_seed)
                        system_call_2(syscall(munmap), (positive)old, waterlink_held_room((p32)count));
        }
}

static p8 link_session_open(struct link_session address_to s)
{
        bipolar mapped = system_call_6(syscall(mmap), 0,
                                       sizeof(struct waterlink_link),
                                       FILE_PROTECT_READ | FILE_PROTECT_WRITE,
                                       FILE_MAP_PRIVATE | FILE_MAP_ANONYMOUS,
                                       (positive)(bipolar)-1, 0);

        if (mapped < 0 && mapped > -4096)
                return false;

        memory_zero(s, sizeof(address_to s));
        s->link = (struct waterlink_link address_to)mapped;
        waterlink_link_reset(s->link);
        s->used = true;
        s->pid = 0;
        s->pidfd = s->terminal = -1;
        for (positive at = 0; at < 2; at++)
        {
                s->reads[at].fd = s->writes[at].fd = -1;
                s->reads[at].done = s->writes[at].done = true;
        }
        s->opened = s->heard = s->spoke = link_now();
        return true;
}

static p8 link_part_owned(bipolar handle, p8 address_to path)
{
        file_facts opened;
        file_facts named;

        return handle >= 0 &&
               file_look(handle, (string_address)"", AT_EMPTY_PATH,
                         address_of opened) &&
               file_look(AT_FDCWD, (string_address)path,
                         AT_SYMLINK_NOFOLLOW, address_of named) &&
               file_same_identity(address_of opened, address_of named);
}

/*
        Whether a path is one of the files the link is made of: its key, the
        machines and groups it knows and the places it heard them at, the
        stamps it keeps, what the listener says of itself and the lock it
        holds, whether it is on, its port and its transport, and the script
        the machine runs at boot. (The places, the switch, the port and the
        transport were not among them: a peer with files alone pulled the
        keys and addresses of every other machine from the places, and could
        write where this machine dials them, or switch its link off.) `files` is every file root has, bar these: the key is this
        machine to every machine that knows it, the machines and groups say
        who else may be anything here, which no peer is to be handed by a
        grant for files, and what the listener writes is its own to write,
        or `moonwater link` would say what the listener did not. Looked at by inode, so a link, a second name or a
        path spelled round one is the same file. Reserved names remain
        protected before their files exist, by the parent directory's inode.
*/
/*
        Whether a path is in one of the trees root runs or decides by, or is
        the tree: /root/rules (the rules rover's runner loads, the scripts
        their run actions start), /lib/moonwater (the image's rules and
        scripts) and /run/moonwater (the machine's state as it runs: the kept
        settings, whose exit list runs as root at the stop, the verdict, the
        pins and the desktop's lines), left out of the files grant as a guard
        against a push that lands there by accident. It is no wall: files is
        root (command.c), and a peer with it can write whatever else root
        runs. The
        path's parent is opened as the kernel resolves it, then walked up by
        .. to the top, and any step that is a tree protects it: a link to the
        directory, a second name, or a path spelled round one is the same
        directory. A tree not there yet is protected by its name in its
        parent, so a push cannot make it. A parent that cannot be opened
        protects.
*/
static const struct
{
        const char address_to tree, address_to parent, address_to leaf;
} link_root_trees[] = {
    {"/root/rules", "/root", "rules"},
    {"/lib/moonwater", "/lib", "moonwater"},
    {"/run/moonwater", "/run", "moonwater"},
};

#if !defined(MACOS)
static p8 link_dir_in_tree(bipolar at, const p8 address_to leaf, positive which,
                           p8 close_first)
{
        file_facts tree, above, step, up;
        p8 has_tree = file_look(AT_FDCWD, (string_address)link_root_trees[which].tree, 0, address_of tree);
        p8 has_above = file_look(AT_FDCWD, (string_address)link_root_trees[which].parent, 0, address_of above);
        bipolar cur = at;

        for (positive depth = 0; depth < 4096; depth++)
        {
                bipolar parent;

                if (!file_look(cur, (string_address) "", AT_EMPTY_PATH, address_of step))
                        break;
                // The directory itself named, or the name it would take in its parent.
                if (depth == 0 && leaf && has_above &&
                    file_same_identity(address_of step, address_of above) &&
                    !string_compare((string_address)leaf, (string_address)link_root_trees[which].leaf))
                        break;
                if (has_tree && file_same_identity(address_of step, address_of tree))
                        break;
                parent = system_open_at(cur, "..", O_PATH | O_DIRECTORY | O_CLOEXEC);
                if (parent < 0 || !file_look(parent, (string_address) "", AT_EMPTY_PATH, address_of up))
                {
                        if (parent >= 0)
                                system_close(parent);
                        break;
                }
                if (cur != at || close_first)
                        system_close(cur);
                cur = parent;
                if (file_same_identity(address_of step, address_of up))
                {
                        if (cur != at || close_first)
                                system_close(cur);
                        return false; // the top, and the tree was nowhere above
                }
        }
        if (cur != at || close_first)
                system_close(cur);
        return true;
}

static p8 link_dir_in_rules(bipolar dir_fd)
{
        for (positive which = 0; which < array_count(link_root_trees); which++)
                if (link_dir_in_tree(dir_fd, null, which, false))
                        return true;
        return false;
}

static p8 link_path_in_tree(string_address path, positive which)
{
        p8 leaf[256];
        bipolar at;

        //      The top has no parent to open, and is in no tree: it is walked
        //      from itself, so that a peer with files may list / (Files' System
        //      row of a linked machine), which was refused as a parent unopened.
        if (path[0] == '/' && !path[string_span_of_set(path, "/")])
        {
                at = system_open_at(AT_FDCWD, "/", O_PATH | O_DIRECTORY | O_CLOEXEC);
                return at < 0 || link_dir_in_tree(at, null, which, true);
        }
        at = system_open_parent_pinned(AT_FDCWD, path, leaf, sizeof leaf);
        if (at < 0)
                return at != -2; // no parent at all is nothing to write into
        return link_dir_in_tree(at, leaf, which, true);
}

static p8 link_fd_in_rules(bipolar fd, p8 fail_closed)
{
        p8 proc[32];
        p8 resolved[4096];
        positive used = 14;
        bipolar got;

        memory_copy(proc, "/proc/self/fd/", 14);
        used += positive_into(proc + used, (positive)fd);
        proc[used] = 0;
        got = system_read_link_at(AT_FDCWD, (string_address)proc,
                                  (string_address)resolved, sizeof resolved - 1);
        if (got <= 0 || resolved[0] != '/')
                return fail_closed;
        resolved[got] = 0;
        for (positive which = 0; which < array_count(link_root_trees); which++)
                if (link_path_in_tree((string_address)resolved, which))
                        return true;
        return false;
}
#else
static p8 link_dir_in_rules(bipolar dir_fd)
{
        (void)dir_fd;
        return false;
}

static p8 link_fd_in_rules(bipolar fd, p8 fail_closed)
{
        (void)fd;
        (void)fail_closed;
        return false;
}
#endif

static p8 link_path_in_rules(string_address path)
{
#if defined(MACOS)
        (void)path; // a Mac runs no rules
        return false;
#else
        file_facts lf;

        for (positive which = 0; which < array_count(link_root_trees); which++)
                if (link_path_in_tree(path, which))
                        return true;
        //      A symlink outside the protected trees may point into one:
        //      resolve its target and check the directory or resolved path.
        if (file_look(AT_FDCWD, path, AT_SYMLINK_NOFOLLOW, address_of lf) &&
            (lf.mode & MODE_FORMAT) == MODE_LINK)
        {
                bipolar target = system_open_at(AT_FDCWD, path, O_PATH | O_CLOEXEC);

                if (target >= 0)
                {
                        file_facts tf;
                        p8 hit = file_look(target, (string_address) "", AT_EMPTY_PATH,
                                           address_of tf) &&
                                         (tf.mode & MODE_FORMAT) == MODE_DIRECTORY
                                     ? link_dir_in_rules(target)
                                     : link_fd_in_rules(target, true);

                        system_close(target);
                        if (hit)
                                return true;
                }
        }
        return false;
#endif
}

//      Not static: on Darwin each path is made at the call (link_state_path),
//      so the table cannot be a constant. One list for both checks.
#define LINK_OWN_PATHS                                                        \
        LINK_KEY_PATH, LINK_PEERS_PATH, LINK_HWIDS_PATH, LINK_POLICY_PATH,    \
        LINK_GROUPS_PATH, LINK_STAMPS_PATH, LINK_STATE_PATH, LINK_LOCK_PATH,  \
        LINK_PEERS_LOCK, HOST_MACHINE_SCRIPT, LINK_MODEM_PATH,                \
        LINK_MODEM_SEQ_PATH, LINK_MODEM_RX_PATH, LINK_MODEM_ZIP_PATH,         \
        LINK_MODEM_STREAMS_PATH, LINK_PLACES_PATH, LINK_SWITCH_PATH,          \
        LINK_PORT_PATH, LINK_TRANSPORT_PATH, LINK_PUBLIC_PATH

static p8 link_facts_is_own(const file_facts address_to target)
{
        string_address own[] = {LINK_OWN_PATHS};

        for (positive at = 0; at < array_count(own); at++)
        {
                file_facts named;

                if (file_look_at(own[at], address_of named) &&
                    file_same_identity(target, address_of named))
                        return true;
        }
        return false;
}

static p8 link_path_is_own(string_address path)
{
        string_address own[] = {LINK_OWN_PATHS};
        p8 clean[4096];
        positive len = string_length(path);
        file_facts target;
        p8 exists;
        positive leaf_at;

        if (!len || len >= sizeof clean)
                return true;
        while (len > 1 && path[len - 1] == '/')
                len--;
        memory_copy(clean, path, len);
        clean[len] = 0;
        path = (string_address)clean;

        exists = file_look_at(path, address_of target);
        if (exists && link_facts_is_own(address_of target))
                return true;
        leaf_at = memory_after_last(path, '/', len);

        for (positive at = 0; at < array_count(own); at++)
        {
                positive own_len = string_length(own[at]);
                positive own_leaf = memory_after_last(own[at], '/', own_len);
                positive leaf_len = len - leaf_at;
                if (leaf_len == own_len - own_leaf &&
                    !memory_compare_ascii_case((address_any)(path + leaf_at),
                                               (address_any)(own[at] + own_leaf),
                                               leaf_len))
                {
                        p8 leaf[256];
                        bipolar parent = system_open_parent_pinned(
                            AT_FDCWD, path, leaf, sizeof leaf);
                        bipolar reserved = system_open_parent_pinned(
                            AT_FDCWD, own[at], leaf, sizeof leaf);
                        file_facts here, there;
                        p8 protected = parent < 0 || reserved < 0 ||
                            !file_look(parent, "", AT_EMPTY_PATH, address_of here) ||
                            !file_look(reserved, "", AT_EMPTY_PATH, address_of there) ||
                            file_same_identity(address_of here, address_of there);

                        if (parent >= 0)
                                system_close(parent);
                        if (reserved >= 0)
                                system_close(reserved);
                        if (protected)
                                return true;
                }
        }
        return link_path_in_rules(path);
}

/*
        A staging file is removed, or renamed over its name, only while the
        name is still the inode the transfer holds open. A name replaced
        underneath it belongs to somebody else.
*/
static fn link_part_discard(bipolar handle, p8 address_to part)
{
        if (link_part_owned(handle, part))
                system_remove_at(AT_FDCWD, part, 0);
}

static p8 link_part_publish(bipolar handle, p8 address_to part,
                              p8 address_to whole)
{
        if (!link_part_owned(handle, part))
                return false;
        if (system_rename_at(AT_FDCWD, part, AT_FDCWD, whole, 0) >= 0)
                return true;
        link_part_discard(handle, part);
        return false;
}

#if !defined(MACOS)
#define LINK_P_PIDFD 3
//      siginfo: code at 8, the pid at 16 (zero while it runs, under
//      WNOHANG), the status at 24.
#define LINK_SI_PID 4
#define LINK_SI_STATUS 6
#endif

/*
        A handle that becomes readable when a process ends: a pidfd on Linux,
        and on Darwin a kqueue that watches the pid for NOTE_EXIT. A process
        that has ended already cannot be watched, so its kqueue is made
        readable at once instead, and it is waited for as it would be. -1 is
        the same as a pidfd that could not be opened: nothing is watched.
*/
static bipolar link_child_watch(positive pid)
{
#if defined(MACOS)
        struct kevent change;
        bipolar queue = kqueue();

        if (queue < 0)
                return -1;
        (void)fcntl(queue, F_SETFD, FD_CLOEXEC);
        EV_SET(address_of change, (uintptr_t)pid, EVFILT_PROC,
               EV_ADD | EV_ONESHOT, NOTE_EXIT, 0, null);
        if (kevent(queue, address_of change, 1, null, 0, null) < 0)
        {
                //      Only a pid that is gone (ESRCH) is made ready. Any other
                //      refusal leaves nothing watched, as a failed pidfd does:
                //      a live child that reads ready would spin the wait.
                if (errno != ESRCH)
                {
                        system_close(queue);
                        return -1;
                }
                EV_SET(address_of change, 0, EVFILT_USER, EV_ADD | EV_ONESHOT,
                       NOTE_TRIGGER, 0, null);
                if (kevent(queue, address_of change, 1, null, 0, null) < 0)
                {
                        system_close(queue);
                        return -1;
                }
        }
        return queue;
#else
        return system_call_2(syscall(pidfd_open), (positive)pid, 0);
#endif
}

/*
        Whether the command behind a pidfd has ended, and taken off the
        kernel's table when it has, with the status a shell would give it. A
        command that cannot be waited for is as ended as it will be known.
*/
static p8 link_command_ended(bipolar pidfd, bipolar pid, b32 address_to status)
{
#if defined(MACOS)
        //      Darwin's handle is a kqueue, and the child is waited for by its
        //      pid. waitid reaps it, as the pidfd form does.
        siginfo_t information;
        int waited;

        (void)pidfd;
        memory_zero(address_of information, sizeof information);
        waited = waitid(P_PID, (id_t)pid, address_of information, WEXITED | WNOHANG);
        if (waited < 0)
        {
                if (errno != ECHILD)
                        return false;
                address_to status = LINK_FAILED;
                return true;
        }
        if (!information.si_pid)
                return false;
        address_to status = information.si_code == CLD_EXITED
                                    ? information.si_status
                                    : 128 + information.si_status;
        return true;
#else
        p8 information[128];
        bipolar waited;

        (void)pid;
        memory_zero(information, sizeof information);
        waited = system_call_5(syscall(waitid), LINK_P_PIDFD, (positive)pidfd,
                               (positive)information, 4 | 1, 0);
        if (waited == -ECHILD)
        {
                address_to status = LINK_FAILED;
                return true;
        }
        if (waited < 0 || !((b32 address_to)information)[LINK_SI_PID])
                return false;
        {
                b32 address_to siginfo = (b32 address_to)information;

                address_to status = siginfo[2] == 1 ? siginfo[LINK_SI_STATUS]
                                                    : 128 + siginfo[LINK_SI_STATUS];
        }
        return true;
#endif
}

/*
        A session that ends hangs up on its command, which is not yet gone
        when it does, and a child nobody waits for stays a zombie until the
        listener ends: a `run` peer could fill the machine's table of
        processes with them. So the pidfd of a command that is still there
        waits here, and every turn asks after each. A command that ignores
        the hangup is waited for when it does end, and past the last place
        the oldest is let go, as every one was before. There are as many
        places as the session table has slots (a pidfd each, an eighth of
        the descriptors), grown as they fill.
*/
struct link_reaping_entry
{
        bipolar handle; // the pidfd; on Darwin, the kqueue that watches the pid
        bipolar pid;
};
static struct link_reaping_entry address_to link_reaping;
static positive link_reaping_count, link_reaping_room;

static fn link_reap_keep(bipolar pidfd, bipolar pid)
{
        b32 status;

        if (link_command_ended(pidfd, pid, address_of status))
        {
                system_close(pidfd);
                return;
        }
        if (link_reaping_count == link_reaping_room && link_reaping_room < link_self.sessions_most)
        {
                positive room = link_reaping_room ? 2 * link_reaping_room : LINK_SESSIONS;
                struct link_reaping_entry address_to grown;

                if (room > link_self.sessions_most)
                        room = link_self.sessions_most;
                grown = (struct link_reaping_entry address_to)link_map(room * sizeof grown[0]);
                if (grown)
                {
                        if (link_reaping)
                        {
                                memory_copy(grown, link_reaping, link_reaping_count * sizeof grown[0]);
                                system_call_2(syscall(munmap), (positive)link_reaping,
                                              link_reaping_room * sizeof grown[0]);
                        }
                        link_reaping = grown;
                        link_reaping_room = room;
                }
        }
        if (!link_reaping_room)
        {
                system_close(pidfd);
                return;
        }
        if (link_reaping_count == link_reaping_room)
        {
                system_close(link_reaping[0].handle);
                memory_copy(link_reaping, link_reaping + 1,
                            (link_reaping_room - 1) * sizeof link_reaping[0]);
                link_reaping_count--;
        }
        link_reaping[link_reaping_count].handle = pidfd;
        link_reaping[link_reaping_count].pid = pid;
        link_reaping_count++;
}

static fn link_reap(void)
{
        for (positive at = 0; at < link_reaping_count;)
        {
                b32 status;

                if (!link_command_ended(link_reaping[at].handle,
                                        link_reaping[at].pid, address_of status))
                {
                        at++;
                        continue;
                }
                system_close(link_reaping[at].handle);
                link_reaping[at] = link_reaping[--link_reaping_count];
        }
}

static fn link_fs_buf_free(struct link_fs_buf address_to b)
{
        if (b->data && b->cap)
                system_call_2(syscall(munmap), (positive)b->data, b->cap);
        b->data = null;
        b->pos = b->len = b->cap = 0;
}

static p8 link_fs_buf_reserve(struct link_fs_buf address_to b, positive need)
{
        positive cap;
        bipolar mapped;

        if (need > LINK_FS_MSG_MAX + 65536u)
                return false;
        if (b->cap >= need)
                return true;
        cap = b->cap ? b->cap : 16384u;
        while (cap < need)
                cap <<= 1;
        mapped = system_call_6(syscall(mmap), 0, cap,
                               FILE_PROTECT_READ | FILE_PROTECT_WRITE,
                               FILE_MAP_PRIVATE | FILE_MAP_ANONYMOUS,
                               (positive)(bipolar)-1, 0);
        if (mapped < 0 && mapped > -4096)
                return false;
        if (b->data)
        {
                if (b->len > b->pos)
                        memory_copy((p8 address_to)mapped, b->data + b->pos,
                                    b->len - b->pos);
                b->len -= b->pos;
                b->pos = 0;
                system_call_2(syscall(munmap), (positive)b->data, b->cap);
        }
        b->data = (p8 address_to)mapped;
        b->cap = cap;
        return true;
}

static fn link_fs_buf_compact(struct link_fs_buf address_to b, positive n)
{
        if (b->pos && b->pos == b->len)
                b->pos = b->len = 0;
        else if (b->pos &&
                 (b->len > LINK_FS_MSG_MAX + 65536u - n || b->len + n > b->cap))
        {
                positive rem = b->len - b->pos;

                if (rem)
                        memory_copy(b->data, b->data + b->pos, rem);
                b->pos = 0;
                b->len = rem;
        }
}

static p8 link_fs_buf_append(struct link_fs_buf address_to b,
                             const p8 address_to src, positive n)
{
        if (n > LINK_FS_MSG_MAX + 65536u)
                return false;
        link_fs_buf_compact(b, n);
        if (b->len > LINK_FS_MSG_MAX + 65536u - n)
                return false;
        if (!link_fs_buf_reserve(b, b->len + n))
                return false;
        if (n)
                memory_copy(b->data + b->len, src, n);
        b->len += n;
        return true;
}

static fn link_fs_state_free(struct link_session address_to s)
{
        if (!s->fs)
                return;
        link_fs_buf_free(address_of s->fs->in);
        link_fs_buf_free(address_of s->fs->out);
        system_call_2(syscall(munmap), (positive)s->fs,
                      sizeof(struct link_fs_state));
        s->fs = null;
}

static fn link_pad_close(struct link_session address_to s);
static fn link_cast_close(struct link_session address_to s);
static fn link_cast_hear(struct link_session address_to s, p8 key, p8 address_to payload, positive length);
static fn link_cast_session_turn(struct link_session address_to s, p64 now);
static fn link_cast_session_watch(struct link_session address_to s, system_poll_descriptor address_to watch,
                                  p8 address_to address_to quiet, positive address_to count);
static fn link_cast_watch(system_poll_descriptor address_to watch, p8 address_to address_to quiet, positive address_to count);
static fn link_cast_turn(p64 now);
static p64 link_cast_due(struct link_session address_to s, p64 due);

static fn link_relays_release(struct link_session address_to s);
static fn link_app_close(struct link_session address_to s);

//      A request in several frames let go, what came of it forgotten.
static fn link_asking_free(struct link_session address_to s)
{
        if (!s->asking)
                return;
        crypto_forget(s->asking, s->asking_length);
        system_call_2(syscall(munmap), (positive)s->asking, s->asking_room);
        s->asking = null;
        s->asking_room = s->asking_length = 0;
}

static fn link_session_close(struct link_session address_to s)
{
        link_relays_release(s);
        link_fs_state_free(s);
        link_app_close(s);
        link_pad_close(s);
        link_cast_close(s);
        if (s->part[0])
                link_part_discard(s->writes[0].fd, s->part);
        //      Signalled before it is waited for, as the group is: once the
        //      command is reaped its number may be another's. On Darwin there
        //      is no pidfd to signal, so the pid itself is, while it is unreaped.
#if defined(MACOS)
        if (s->pid > 0 && !s->exited)
                (void)kill((pid_t)s->pid, SIGHUP);
#else
        if (s->pidfd >= 0)
                (void)system_call_4(syscall(pidfd_send_signal),
                                    (positive)s->pidfd, 1, 0, 0);
#endif
        //      The group too, while the command is not yet waited for: once
        //      it is, its number may be some other process's.
        if (s->pid > 0 && !s->exited)
        {
#if defined(MACOS)
                (void)kill((pid_t)-s->pid, SIGHUP);
#else
                (void)system_call_2(syscall(kill), (positive)-s->pid, 1);
#endif
        }
        if (s->pidfd >= 0)
        {
                if (s->exited)
                        system_close(s->pidfd);
                else
                        link_reap_keep(s->pidfd, s->pid);
        }
        link_gather_settle(s);
        for (positive at = 0; at < 2; at++)
        {
                if (s->reads[at].fd > 2 && s->reads[at].fd != s->terminal)
                        system_close(s->reads[at].fd);
                if (s->writes[at].fd > 2 && s->writes[at].fd != s->terminal)
                        system_close(s->writes[at].fd);
        }
        if (s->terminal >= 0)
                system_close(s->terminal);
        if (s->link)
        {
                link_unmap_grown(s->link);
                system_call_2(syscall(munmap), (positive)s->link,
                              sizeof(struct waterlink_link));
        }
        link_asking_free(s);
        crypto_forget(s, sizeof(address_to s));
        link_self.state_dirty = true;
}

static fn link_keys_install(struct link_keys address_to keys,
                            p8 address_to send, p8 address_to receive,
                            p32 ours, p32 theirs)
{
        struct link_session address_to owner = null;

        for (positive at = 0; at < link_self.sessions; at++)
                if ((p8 address_to)keys >= (p8 address_to)(link_self.session + at) &&
                    (p8 address_to)keys < (p8 address_to)(link_self.session + at + 1))
                        owner = link_self.session + at;
        if (owner)
                owner->keyings++;
        crypto_forget(keys, sizeof(address_to keys));
        crypto_aesgcm_prepare(address_of keys->send, send);
        crypto_aesgcm_prepare(address_of keys->receive, receive);
        keys->ours = ours;
        keys->theirs = theirs;
        keys->made = link_now();
        keys->live = true;
}

// Sending ------------------------------------------------------------------

/*
        Where a datagram goes, or where the socket binds, in the socket's own
        family: an IPv4 address is mapped on a dual-stack socket and plain on
        an IPv4 one.
*/
/*
        The modem carries the link's datagrams while the transport is the modem: these are its parts this file calls before they
        are made. They are in the send section of modem.c, after the sound server's client.
*/
static p8 link_modem_carrying(void);
static p8 link_modem_put(p8 address_to bytes, positive length, p64 when);
static p64 link_modem_turn(p64 now);
static void link_modem_stop(void);
static p64 link_modem_floor(void);
static p64 link_modem_ceiling(void);
static p64 link_modem_queued_from(void);
static positive link_modem_free(void);

static positive link_destination(socket_address_internet6 address_to into,
                                 p8 address_to address, p16 port)
{
        if (link_self.v4)
        {
                *(socket_address_internet address_to)into =
                        (socket_address_internet){
                            .family = AF_INET, .port = network_order_16(port),
                            .host = network_order_32(network_load_32(address + 12))};
#if defined(MACOS)
                ((socket_address_internet address_to)into)->length =
                        sizeof(socket_address_internet);
#endif
                return sizeof(socket_address_internet);
        }
        link_socket_address(into, address, port);
        return sizeof(address_to into);
}

static bipolar link_udp_send_to(p8 address_to bytes, positive length,
                                p8 address_to address, p16 port)
{
        socket_address_internet6 to;
        positive size = link_destination(address_of to, address, port);
        bipolar sent;

        if (link_self.v4 && !link_address_mapped(address))
#if defined(MACOS)
                return -EAFNOSUPPORT; // no IPv6 here
#else
                return -97; // EAFNOSUPPORT: no IPv6 here
#endif
        sent = socket_send((b32)link_self.socket, bytes, length, MSG_NOSIGNAL,
                           address_of to, size);
        return sent;
}

#include "stream.c"
#include "bluetooth.c" // RFCOMM, the last carrier: its connections are stream.c's

/*
        A datagram of the link's, to one place: onto the socket, or, while the transport is the modem, into the modem's queue
        (modem.c), which plays it at the modem's rate. The place means nothing over the modem. A place with a TCP connection
        open to it is that connection (stream.c), and a client run whose carrier is TCP dials a place it has none to. Answers the
        length sent, or a negative error; a full queue loses the datagram, as a full socket does, and the link sends it again.
*/
static bipolar link_relay_send(const p8 address_to bytes, positive length, const p8 address_to address);

static bipolar link_send_to(p8 address_to bytes, positive length,
                            p8 address_to address, p16 port)
{
        struct link_tcp address_to stream;

        //      A session through a relay is at the relay's stand-in (Relay).
        if (link_address_relayed(address))
                return link_relay_send(bytes, length, address);

        if (link_modem_carrying())
                return link_modem_put(bytes, length, link_self.put_at)
                               ? (bipolar)length
                               : -EAGAIN;
        if (link_bluetooth_place(address))
                return link_bluetooth_send(bytes, length, address, port);
        //      A place is dialled here only while the carrier is TCP alone.
        //      Under auto the handshake dials the place it falls back on
        //      (link_client_initiate), and a session that came up over TCP has
        //      its stream; one up over UDP stays there, whatever another
        //      session's place did (Files holds a session to each machine).
        stream = link_tcp_carrying(address, port);
        if (!stream && link_tcp_self.client && link_carrier(link_self.now) == LINK_CARRIER_TCP)
                stream = link_tcp_dial(address, port, link_self.now);
        if (stream)
                return link_tcp_send(stream, bytes, length, link_self.now) ? (bipolar)length
                                                                          : -EAGAIN;
        return link_udp_send_to(bytes, length, address, port);
}

/*
        The link's view of the transport, told before it fills anything: over the modem its timer is floored at the queue's
        worth of air, its window is no bigger than the queue, and it knows when the oldest datagram the modem holds was sent.
        Over a TCP connection nothing sent on it is lost or sent again, and the window is the most (stream.c). Over UDP the
        link keeps what it always had.
*/
static fn link_transport_tell(struct link_session address_to s)
{
        struct link_tcp address_to stream;

        link_grow(s->link);
        if (link_modem_carrying())
                waterlink_transport(s->link, link_modem_floor(), link_modem_ceiling(), link_modem_queued_from());
        else if ((stream = link_tcp_carrying(s->address, s->port)))
                waterlink_transport_stream(s->link, stream->opened);
        else
                waterlink_transport(s->link, 0, waterlink_window_most(s->link), ~0ull);
}

/*      What `link bench` reads of the seal, the open and the send (sync.c):
        the time each took, in nanoseconds, and how many, counted only while
        a bench session is open, so nothing else pays for the clock. */
static positive link_bench_timing;
static p64 link_bench_seal_ns, link_bench_sealed, link_bench_open_ns, link_bench_opened;
static p64 link_bench_send_ns, link_bench_sends;

static p64 link_clock_ns(void);

/*
        A run of full datagrams to one place in one call, cut by the kernel:
        UDP_SEGMENT, which is what the fixed size is for (waterlink.c). A
        kernel or a device that refuses it once is not asked again.
*/
static fn link_batch_send(positive count);

static fn link_batch_flush(void)
{
        positive count = link_self.batched;
        p64 began;

        link_self.batched = 0;
        if (!count)
                return;
        if (!link_bench_timing)
        {
                link_batch_send(count);
                return;
        }
        began = link_clock_ns();
        link_batch_send(count);
        link_bench_send_ns += link_clock_ns() - began;
        link_bench_sends++;
}

static fn link_batch_send(positive count)
{

        if (count > 1 && link_self.gso && !link_modem_carrying() &&
            !link_address_relayed(link_self.batch_address) &&
            !link_tcp_carrying(link_self.batch_address, link_self.batch_port))
        {
                socket_address_internet6 to;
                socket_iovec part = {link_self.batch, count * WATERLINK_DATAGRAM};
                p64 control[3];
                socket_message message;
                bipolar sent;

                positive size = link_destination(address_of to,
                                                 link_self.batch_address,
                                                 link_self.batch_port);
                memory_zero(control, sizeof control);
                control[0] = 18;                        // cmsg_len
                ((b32 address_to)control)[2] = SOL_UDP;
                ((b32 address_to)control)[3] = UDP_SEGMENT;
                ((p16 address_to)control)[8] = WATERLINK_DATAGRAM;

                memory_zero(address_of message, sizeof message);
                message.name = address_of to;
                message.name_length = (b32)size;
                message.parts = address_of part;
                message.part_count = 1;
                message.control = control;
                message.control_length = 24;

                sent = system_call_3(syscall(sendmsg), (positive)link_self.socket,
                                     (positive)address_of message,
                                     MSG_NOSIGNAL);
                if (sent >= 0)
                        return;
                //      A full socket takes what has room for it, a datagram at
                //      a time, where the run it could not take whole was lost
                //      to the link whole; anything else turns segments off.
                if (sent != -EAGAIN)
                        link_self.gso = false;
        }

        for (positive at = 0; at < count; at++)
                (void)link_send_to(link_self.batch + at * WATERLINK_DATAGRAM,
                                   WATERLINK_DATAGRAM, link_self.batch_address,
                                   link_self.batch_port);
}

/*      What `link bench` reads of the seal and the open (sync.c): the time
        each took, in nanoseconds, and how many, counted only while a bench
        session is open, so nothing else pays for the clock. */

static p64 link_clock_ns(void)
{
#if defined(MACOS)
        return system_clock_ns(CLOCK_MONOTONIC);
#else
        return system_clock_ns(1);
#endif
}

/*
        Everything a session's link will send now: each datagram numbered,
        sealed and sent, the full ones that need not go alone into a run and
        the rest by themselves at their own length.
*/
static fn link_session_flush(struct link_session address_to s, p64 now)
{
        //      Every datagram this flush puts in the modem's queue is stamped
        //      with the time its frames are sent: the same as the frames.
        link_self.put_at = now;
        /* Filling frames cannot move the session. Check a pending batch's
           destination once, and copy this one's only when a new batch starts. */
        if (link_self.batched &&
            (memory_compare(link_self.batch_address, s->address, 16) ||
             link_self.batch_port != s->port))
                link_batch_flush();

        for (positive guard = 0; guard < 256; guard++)
        {
                p8 address_to datagram;
                struct waterlink_datagram head;
                p8 alone = false;
                positive used;
                positive length;

                if (link_self.batched == LINK_SEGMENTS)
                        link_batch_flush();

                link_transport_tell(s);
                //      Over the modem, a datagram is filled only when the queue
                //      has room for it behind those batched: what the window
                //      allows is not a count of datagrams, and a frame sent
                //      into a full queue would be lost there. The rest waits.
                if (link_modem_carrying() && link_modem_free() <= link_self.batched)
                        break;
                //      Over TCP, the same of the connection's room: a datagram
                //      filled is one it takes whole, so none is lost there.
                if (link_tcp_room(s->address, s->port) <= link_self.batched)
                        break;

                datagram = link_self.batch + link_self.batched *
                                                     WATERLINK_DATAGRAM;
                used = waterlink_fill(s->link, datagram + 16, now,
                                      address_of alone);
                if (!used)
                        break;
                if (waterlink_session_spent(difference_or_zero(now, s->now.made),
                                            s->now.counter))
                {
                        s->finished = true;
                        break;
                }

                head.kind = WATERLINK_KIND_CARRY;
                head.receiver = s->now.theirs;
                head.counter = s->now.counter++;
                memory_copy(datagram, address_of head, 16);
                s->spoke = now;

                if (link_bench_timing)
                {
                        p64 began = link_clock_ns();

                        length = waterlink_seal(address_of s->now.send, datagram, used);
                        link_bench_seal_ns += link_clock_ns() - began;
                        link_bench_sealed++;
                }
                else
                        length = waterlink_seal(address_of s->now.send, datagram, used);
                s->tx_packets++;
                s->tx_bytes += length;
                if (link_self.server)
                        link_self.state_dirty = true;
                if (alone || length < WATERLINK_DATAGRAM)
                {
                        //      What was filled before it leaves before it: a
                        //      datagram sent past the run still in the batch
                        //      reached the far side first, and its
                        //      acknowledgement made the run's frames look
                        //      three transmissions late, lost.
                        link_batch_flush();
                        if (link_bench_timing)
                        {
                                p64 began = link_clock_ns();

                                (void)link_send_to(datagram, length, s->address, s->port);
                                link_bench_send_ns += link_clock_ns() - began;
                                link_bench_sends++;
                        }
                        else
                                (void)link_send_to(datagram, length, s->address,
                                                   s->port);
                        continue;
                }

                if (!link_self.batched)
                {
                        memory_copy(link_self.batch_address, s->address, 16);
                        link_self.batch_port = s->port;
                }
                link_self.batched++;
        }
        link_batch_flush();
}

// A sealed datagram of nothing: a keepalive, or the end.
static fn link_session_say(struct link_session address_to s, p32 kind)
{
        p64 now = link_now();
        p8 datagram[64];
        struct waterlink_datagram head;
        positive length;

        if (!s->now.live ||
            waterlink_session_spent(difference_or_zero(now, s->now.made), s->now.counter))
        {
                s->finished = true;
                return;
        }
        head = (struct waterlink_datagram){kind, s->now.theirs,
                                           s->now.counter++};
        memory_copy(datagram, address_of head, 16);
        length = waterlink_seal(address_of s->now.send, datagram, 0);
        s->tx_packets++;
        s->tx_bytes += length;
        (void)link_send_to(datagram, length, s->address, s->port);
        s->spoke = now;
}

/*      A frame whose payload is made already, its type byte first: the link
        copies it into its slot, and that is the only copy a read's bytes
        make. */

static p8 link_post(struct link_session address_to s, p8 key, p8 flags,
                      p8 type, p8 address_to data, positive length)
{
        p8 payload[WATERLINK_FRAME_MAX];

        if (length > WATERLINK_FRAME_MAX - 1)
                return false;
        payload[0] = type;
        if (length)
                memory_copy(payload + 1, data, length);
        return waterlink_post(((struct link_session *)(s))->link, key, flags, (p8 *)(payload), (p16)((positive)(length + 1)), link_self.now);
}

/*
        How much may be read now: a read is sized to the slots free, keeping
        one back so an ending always has somewhere to go, so a busy stream
        costs one system call for a run of frames and not one a frame.
*/
#define LINK_READ_FRAMES 48
#define LINK_CHUNK (WATERLINK_FRAME_MAX - 1)

/*      One byte more than the frames hold, in front: a chunk of a read is
        posted from the byte before it, which is the type of its frame, and
        that byte is the end of the chunk before it, posted already. */
static p8 link_read_buffer[1 + LINK_READ_FRAMES * LINK_CHUNK];

static positive link_room(struct link_session address_to s)
{
        p32 room = waterlink_room(s->link);

        return room > 1 ? (room - 1 < LINK_READ_FRAMES ? room - 1
                                                       : LINK_READ_FRAMES)
                        : 0;
}

#include "pad.c"

/*
        A terminal's size on the wire: rows then columns, each little endian.
        Packing answers whether the size is known; 24 by 80 when it is not.
*/
static p8 link_size_pack(p8 address_to packed)
{
        winsize size = {24, 80, 0, 0};
        p8 known = system_control(0, TIOCGWINSZ, address_of size) >= 0;

        memory_store_unaligned(p16, packed, size.rows);
        memory_store_unaligned(p16, packed + 2, size.columns);
        return known;
}

static winsize link_size_unpack(p8 address_to packed)
{
        return (winsize){memory_load_unaligned(p16, packed),
                         memory_load_unaligned(p16, packed + 2), 0, 0};
}

// The streams --------------------------------------------------------------

static fn link_stream_set(struct link_stream address_to stream, bipolar fd,
                          p8 key, p8 flags)
{
        stream->fd = fd;
        stream->key = key;
        stream->flags = flags;
        stream->done = fd < 0;
        stream->quiet = false;
        stream->socket = false;
        stream->skip = 0;
        stream->error = 0;
        stream->written = stream->started = 0;
}

/*
        One of the client's standard descriptors, as a stream no read or
        write ever waits on: a write that waited on a full pipe or a paused
        terminal stopped the whole loop with it -- keepalives, acknowledgements
        and the rekey -- until the far side gave the link up. A pipe or a
        terminal is opened again through /proc, a description of this
        process's own that can be nonblocking without changing it for whoever
        shares it. A socket cannot be opened again and is asked with
        MSG_DONTWAIT on each call instead. A file never waits, and is kept as
        it is: opened again it would lose its offset and O_APPEND.

        Darwin has no /proc. Its /dev/fd/N is no new description either: an
        open there is a dup of the descriptor, the same open file, and the
        open flags (O_NONBLOCK among them) are not applied to it. So on Darwin
        the descriptor is passed as it is and made nonblocking itself, which
        is the description the shell that started the client shares; the
        flags it had are kept, and link_stdio_restore puts them back when the
        client ends, so the terminal is not left nonblocking for that shell.
*/
#if defined(MACOS)
static b32 link_stdio_flags[3] = {-1, -1, -1};

static fn link_stdio_restore(void)
{
        for (b32 at = 0; at < 3; at++)
                if (link_stdio_flags[at] >= 0)
                {
                        (void)fcntl((int)at, F_SETFL, (int)link_stdio_flags[at]);
                        link_stdio_flags[at] = -1;
                }
}
#endif

static fn link_stream_own(struct link_stream address_to stream, bipolar fd,
                          p8 key, p8 flags, positive access)
{
#if !defined(MACOS)
        p8 path[] = "/proc/self/fd/0";
#endif
        file_facts facts;
        p32 format;

        link_stream_set(stream, fd, key, flags);
        if (fd < 0 || fd > 2)
                return;
        if (!file_look(fd, (string_address)"", AT_EMPTY_PATH, address_of facts))
        {
                stream->error = -EIO;
                stream->fd = -1;
                stream->done = true;
                return;
        }
        format = facts.mode & MODE_FORMAT;
#if !defined(MACOS)
        path[14] = (p8)('0' + fd);
#endif
        if (format == MODE_SOCKET)
                stream->socket = true;
#if defined(MACOS)
        else if (format == MODE_PIPE || format == MODE_CHARACTER)
        {
                int had = fcntl((int)fd, F_GETFL);

                (void)access;
                if (had >= 0 && (had & O_NONBLOCK))
                        return;
                if (had >= 0 && fcntl((int)fd, F_SETFL, had | O_NONBLOCK) == 0)
                        link_stdio_flags[fd] = (b32)had;
                else
                {
                        /* A blocking fallback would freeze the whole link
                           on empty input or a full output pipe. */
                        stream->error = -(bipolar)errno;
                        stream->fd = -1;
                        stream->done = true;
                }
        }
#else
        else if (format == MODE_PIPE || format == MODE_CHARACTER)
        {
                bipolar own = system_open_at(AT_FDCWD, path,
                                             access | O_NONBLOCK | O_NOCTTY |
                                                     O_CLOEXEC);

                if (own >= 0)
                        stream->fd = own;
                else
                {
                        /* A blocking fallback would freeze the whole link
                           on empty input or a full output pipe. */
                        stream->error = own;
                        stream->fd = -1;
                        stream->done = true;
                }
        }
#endif
}

static fn link_stream_close(struct link_session address_to s,
                            struct link_stream address_to stream)
{
        link_gather_settle(s);
        //      A terminal is both ends of one descriptor, and standard
        //      output and error belong to whoever started the client.
        if (stream->fd > 2 && stream->fd != s->terminal)
                system_close(stream->fd);
        stream->fd = -1;
        stream->done = true;
}

// The session's command has ended, with this status.
static fn link_exited(struct link_session address_to s, b32 status, p64 now)
{
        s->exited = true;
        s->exited_at = now;
        s->status = status;
        //      What was said of the output before the end says nothing of
        //      what the command left in the pipe: it is asked again.
        s->reads[0].quiet = s->reads[1].quiet = false;
}

static p8 link_push_unpack(struct link_session address_to s);

static fn link_push_done(struct link_session address_to s, p64 now)
{
        //      The part file becomes the name only whole, and is removed when
        //      it cannot, here and not at the close: the descriptor that says
        //      it is still this session's is closed by then, with the end of
        //      the stream, and a part file nobody could prove was theirs was
        //      left beside the target by every push that failed.
        link_gather_settle(s);
        if (!s->failed)
                s->failed = system_call_1(syscall(fsync),
                                          (positive)s->writes[0].fd) < 0;
        //      A dictionary file is unpacked into a part file of its own
        //      first, which then is the one published.
        if (!s->failed && s->packed)
                s->failed = !link_push_unpack(s);
        if (!s->failed)
                s->failed = !link_part_publish(s->writes[0].fd, s->part,
                                               s->whole);
        if (s->failed)
                link_part_discard(s->writes[0].fd, s->part);
        s->part[0] = 0;
        link_exited(s, s->failed ? 1 : 0, now);
}


// The machine's end ---------------------------------------------------------

static fn link_state_write(p64 now);

/*
        TERM as the client sent it, if it is a plain name; a terminal type
        is a file name to curses, so anything else becomes xterm.
*/
static fn link_term_word(p8 address_to from, positive length,
                         p8 address_to into)
{
        p8 good = length && length < 32;

        //      The bytes are a frame's, with no end of their own: copied
        //      first, and an end inside them ends the span short.
        if (good)
        {
                memory_copy(into, from, length);
                into[length] = 0;
                good = string_span_of_set((string_address)into,
                                          LINK_NAME_CHARACTERS "+") == length;
        }
        if (!good)
                string_copy_bounded((string_address)into, "xterm", 32);
}

static DEAD_END fn link_child_exec(string_address address_to words,
                                    positive count, p8 address_to term)
{
        p8 term_line[48] = "TERM=";
        p8 path_line[512] = "PATH=/bin:/sbin:/usr/bin:/usr/sbin";
        string_address path = file_environment((string_address) "PATH");
        string_address environment[8];
        positive at = 0;
#if defined(MACOS)
        p8 home_line[1040] = "HOME=";
        p8 user_line[200] = "USER=";
        p8 logname_line[208] = "LOGNAME=";
        string_address user = file_environment((string_address) "USER");

        //      On a Mac the command is the user's own, in the user's home: not root's.
        string_copy_bounded((string_address)home_line + 5, link_run_home(), sizeof(home_line) - 5);
        string_copy_bounded((string_address)user_line + 5, user ? user : (string_address) "", sizeof(user_line) - 5);
        string_copy_bounded((string_address)logname_line + 8, user ? user : (string_address) "", sizeof(logname_line) - 8);
#endif

        //      Only the three descriptors the caller installed cross into
        //      the command: not the service's sockets and state files, nor
        //      whatever a hand-started `link serve` inherited.
        (void)descriptors_close_except(3, descriptors_none, descriptors_none);
#if !defined(MACOS)
        positive blocked = 0;

        (void)system_signal_mask(2, address_of blocked, null, 8);
        for (b32 signal = 1; signal < 32; signal++)
        {
                p64 action[4] = {0, 0, 0, 0};

                (void)system_call_4(syscall(rt_sigaction), (positive)signal,
                                    (positive)action, 0, 8);
        }
#else
        //      Darwin's handlers are not blocked, and a handler is reset by
        //      the exec itself: the command starts with the defaults.
#endif

        if (path && string_length(path) < sizeof path_line - 6)
                string_copy_bounded((string_address)path_line + 5, path, sizeof path_line - 5);
        string_copy_bounded((string_address)term_line + 5, (string_address)term,
                            sizeof term_line - 5);

        environment[at++] = (string_address)path_line;
        environment[at++] = (string_address)term_line;
#if defined(MACOS)
        environment[at++] = (string_address)home_line;
        environment[at++] = (string_address)user_line;
        environment[at++] = (string_address)logname_line;
#else
        environment[at++] = (string_address) "HOME=/root";
        environment[at++] = (string_address) "USER=root";
        environment[at++] = (string_address) "LOGNAME=root";
#endif
        environment[at++] = (string_address) "SHELL=/bin/sh";
        environment[at] = null;

        (void)system_call_1(syscall(chdir), (positive)(string_address)LINK_HOME_DIR);

        //      The machine's own binary, as whichever utility words[0] names. A
        //      Mac's is the link alone, which is no shell: its shell is /bin/sh.
#if defined(MACOS)
        if (string_equals(words[0], "sh"))
                (void)shell_exec_file((string_address) "/bin/sh", words, count, environment);
#endif
        (void)shell_exec_file((string_address)LINK_EXECUTABLE, words, count,
                              environment);
        system_call_1(syscall(exit), 127);
        unreachable_here();
}

static p8 link_nonblocking(bipolar handle)
{
        return system_call_3(syscall(fcntl), (positive)handle, 4,
                             O_NONBLOCK | FILE_READ_WRITE) >= 0;
}

static p8 link_start_shell(struct link_session address_to s,
                             p8 address_to request, positive length)
{
        b32 master = -1;
        b32 slave = -1;
        winsize size = {24, 80, 0, 0};
        p8 term[32];
        bipolar child;

        if (length >= 4)
                size = link_size_unpack(request);
        link_term_word(request + 4, length > 4 ? length - 4 : 0, term);

        if (process_pty_open(address_of master, address_of slave, true) < 0)
                return false;
        system_control(slave, TIOCSWINSZ, address_of size);

        child = system_fork();
        if (child < 0)
        {
                system_close(master);
                system_close(slave);
                return false;
        }
        if (!child)
        {
                string_address words[] = {"sh", "-i", null};

                if (process_pty_child_setup(master, slave, -1, -1) < 0)
                        system_call_1(syscall(exit), 126);
                link_child_exec(words, 2, term);
        }

        system_close(slave);
        s->pid = child;
        s->pidfd = link_child_watch((positive)child);
        s->terminal = master;
        link_stream_set(s->reads, master, LINK_KEY_OUTPUT,
                        WATERLINK_FRAME_DURABLE);
        link_stream_set(s->writes, master, LINK_KEY_INPUT, 0);
        return true;
}

static p8 link_start_command(struct link_session address_to s,
                               string_address address_to words, positive count)
{
        b32 in[2], out[2], err[2];
        bipolar child;

        if (system_pipe(in, O_CLOEXEC) < 0)
                return false;
        if (system_pipe(out, O_CLOEXEC) < 0)
        {
                system_close(in[0]);
                system_close(in[1]);
                return false;
        }
        if (system_pipe(err, O_CLOEXEC) < 0)
        {
                system_close(in[0]);
                system_close(in[1]);
                system_close(out[0]);
                system_close(out[1]);
                return false;
        }

        child = system_fork();
        if (!child)
        {
                (void)system_call(syscall(setsid));
#if defined(MACOS)
                //      Darwin has no dup3 (lib.c's table names it nosys): dup2,
                //      which leaves the new number open across the exec.
                if (system_call_2(syscall(dup2), (positive)in[0], 0) < 0 ||
                    system_call_2(syscall(dup2), (positive)out[1], 1) < 0 ||
                    system_call_2(syscall(dup2), (positive)err[1], 2) < 0)
                        system_call_1(syscall(exit), 126);
#else
                if (system_descriptor_install(in[0], 0) < 0 ||
                    system_descriptor_install(out[1], 1) < 0 ||
                    system_descriptor_install(err[1], 2) < 0)
                        system_call_1(syscall(exit), 126);
#endif
                link_child_exec(words, count, (p8 address_to) "dumb");
        }

        system_close(in[0]);
        system_close(out[1]);
        system_close(err[1]);
        if (child < 0)
        {
                system_close(in[1]);
                system_close(out[0]);
                system_close(err[0]);
                return false;
        }

        link_nonblocking(in[1]);
        link_nonblocking(out[0]);
        link_nonblocking(err[0]);
        s->pid = child;
        s->pidfd = link_child_watch((positive)child);
        link_stream_set(s->reads, out[0], LINK_KEY_OUTPUT,
                        WATERLINK_FRAME_DURABLE);
        link_stream_set(s->reads + 1, err[0], LINK_KEY_ERROR,
                        WATERLINK_FRAME_DURABLE);
        link_stream_set(s->writes, in[1], LINK_KEY_INPUT, 0);
        return true;
}

/*
        push, pull and log: the same streams as run, with a file or the
        kernel log where the command's pipes were and no process behind them.
        A pushed file is written where it is named but never through a link
        standing at that name, and is only there under its name once it is
        whole; a pulled file is read as it is.
*/
static bipolar link_part_open(string_address target, positive length,
                              p8 address_to part, positive room, p32 mode)
{
        /* Check by subtraction: `length` is normally a bounded request or
           argv string, but this helper must not turn a wrapped length into a
           gigantic copy if either boundary ever changes. */
        if (room < 28 || length > room - 28)
                return -ERROR_NAME_TOO_LONG;

        memory_copy(part, target, length);
        memory_copy(part + length, ".link-part.", 11);
        for (positive attempt = 0; attempt < 8; attempt++)
        {
                p8 random[8];
                bipolar handle;

                if (system_random_fill(random, sizeof random, 0) < 0)
                        return -EIO;
                memory_into_hex(part + length + 11, random, 8);
                part[length + 27] = 0;
                //      To read as well as to write: a packed push is read
                //      back from the stage it was packed into, which a
                //      descriptor opened to write alone refuses (EBADF),
                //      and that failed every push that packed.
                handle = system_open_at_mode(
                        AT_FDCWD, part,
                        FILE_READ_WRITE | FILE_CREATE | FILE_EXCLUSIVE |
                                O_NOFOLLOW | O_CLOEXEC,
                        mode);
                if (handle >= 0 || handle != -ERROR_EXISTS)
                        return handle;
        }
        return -ERROR_EXISTS;
}

/*
        The dictionary format of a pushed file. The sender packs the file
        block by block, each block one zstd frame made with the dictionary
        both ends hold, and each frame behind its length in four big-endian
        bytes. The receiver writes the packed bytes as they come, as a raw
        file is written, and unpacks them when the file has ended; the
        sealed Waterlink datagrams carry the packed bytes like any others,
        and nothing below the file is compressed. A frame is never longer
        than PUSH_FRAME_MAX and decodes to at most PUSH_BLOCK bytes, so what
        is written is bounded, and a frame that does not decode with this
        dictionary is a failed push, never a misread one.
*/
static p8 push_block[PUSH_BLOCK];
static p8 push_frame[PUSH_FRAME_MAX];


#include "io.h"

static p8 push_put(bipolar handle, p8 address_to from, positive n)
{
        return (bipolar)system_write_all((positive)handle, from, n) ==
               (bipolar)n;
}

/* Packs input into output from its present offset to its end. False when a read, the encoder or a write fails, and when
   the file's first block does not pack: a file that is packed or random already goes as it is (push_pack_stage sends
   the source), where it was packed block by block into frames no smaller, read back and unpacked at the far end --
   200 MB of it crossed at 135 MB/s where a pull of the same bytes crossed at 320. */
static p8 push_pack(bipolar input, bipolar output)
{
        p8 first = true;

        if (!(p8)(zstd_dictionary_load(push_dictionary, PUSH_DICTIONARY_SIZE)))
                return false;
        for (;;)
        {
                bipolar took = link_read_all(input, push_block, PUSH_BLOCK);
                bipolar frame;
                p8 head[4];

                if (took < 0)
                        return false;
                if (took == 0)
                        return true;
                frame = zstd_deflate_mem(push_block, (positive)took, push_frame,
                                         PUSH_FRAME_MAX);
                if (frame <= 0 || (positive)frame > PUSH_FRAME_MAX ||
                    (first && frame + 4 >= took))
                        return false;
                first = false;
                network_store_32(head, (p32)frame);
                if (!push_put(output, head, 4) ||
                    !push_put(output, push_frame, (positive)frame))
                        return false;
                if ((positive)took < PUSH_BLOCK)
                        return true;
        }
}

/* Unpacks input into output from its present offset to its end. False when the input ends inside a frame, a frame does not
   decode with this dictionary, or a write fails (the disk is full). What is written is bounded by the packed file: each frame,
   behind its 4 bytes of length, gives at most PUSH_BLOCK, so 128 KiB of zeros in about 20 bytes is the most any peer's
   bytes become, and a raw push of the same file fills the disk as well. (Before, the bound was 32 times the packed
   size, at least 64 MiB: a 1 GiB file of zeros, packed to about 200 KB, failed at the far end after crossing.) */
static p8 push_unpack(bipolar input, bipolar output)
{
        if (!(p8)(zstd_dictionary_load(push_dictionary, PUSH_DICTIONARY_SIZE)))
                return false;
        for (;;)
        {
                p8 head[4];
                bipolar took = link_read_all(input, head, 4);
                positive frame;
                bipolar plain;

                if (took < 0)
                        return false;
                if (took == 0)
                        return true;
                if (took != 4)
                        return false;
                frame = network_load_32(head);
                if (!frame || frame > PUSH_FRAME_MAX)
                        return false;
                if (link_read_all(input, push_frame, frame) != (bipolar)frame)
                        return false;
                plain = zstd_inflate(push_frame, frame, push_block, PUSH_BLOCK);
                if (plain <= 0 || !push_put(output, push_block, (positive)plain))
                        return false;
        }
}

/*
        The file a push sends, packed into a file that is unlinked as soon as
        it exists, so only this process holds it. It is staged beside the
        source, as a push is staged beside its target, and rewound to its
        start. Answers the descriptor, or -1 when the file cannot be packed,
        which sends the source as it is; the source is rewound either way.
*/
static bipolar push_pack_stage(string_address path, bipolar input)
{
        p8 part[LINK_PATH_MOST + 32];
        bipolar output = link_part_open(path, string_length(path), part,
                                        sizeof part, 0600);
        p8 packed = false;

        if (output >= 0)
        {
                system_remove_at(AT_FDCWD, part, 0);
                packed = push_pack(input, output) &&
                         (bipolar)system_seek(output, 0, 0) >= 0;
                if (!packed)
                {
                        system_close(output);
                        output = -1;
                }
        }
        (void)system_seek(input, 0, 0);
        return packed ? output : -1;
}

/*
        A dictionary file's staging file is unpacked into a part file of its
        own, beside the name and with the file's mode, which then is the staging
        file the publish takes; the packed one is removed. On failure the packed
        file is still the staging file, and the caller removes it as it does any
        failed push.
*/
static p8 link_push_unpack(struct link_session address_to s)
{
        p8 part[LINK_PATH_MOST + 32];
        bipolar packed, plain;
        p8 ok;

        if (!link_part_owned(s->writes[0].fd, s->part))
                return false;
        packed = system_open_at(AT_FDCWD, s->part,
                                FILE_READ | O_NOFOLLOW | O_CLOEXEC);
        if (packed < 0)
                return false;
        plain = link_part_open((string_address)s->whole,
                               string_length(s->whole), part, sizeof part, 0600);
        if (plain < 0)
        {
                system_close(packed);
                return false;
        }
        (void)system_call_2(syscall(fchmod), (positive)plain, s->mode);
        ok = push_unpack(packed, plain) &&
             system_call_1(syscall(fsync), (positive)plain) >= 0;
        system_close(packed);
        if (!ok)
        {
                link_part_discard(plain, part);
                system_close(plain);
                return false;
        }
        link_part_discard(s->writes[0].fd, s->part);
        system_close(s->writes[0].fd);
        s->writes[0].fd = plain;
        string_copy_bounded((string_address)s->part, (string_address)part, sizeof s->part);
        return true;
}

static p8 link_start_push(struct link_session address_to s, p8 address_to path,
                            positive length, p32 mode)
{
        p8 part[LINK_PATH_MOST + 32];
        bipolar handle;

        /* A fresh exclusive name prevents both collisions between concurrent
           transfers and a planted predictable name from denying every push.
           It remains beside the target so the final rename is atomic. */
        handle = link_part_open((string_address)path, length, part,
                                sizeof part, mode);
        if (handle < 0)
                return false;
        (void)system_call_2(syscall(fchmod), (positive)handle, mode);
        string_copy_bounded((string_address)s->whole, (string_address)path, sizeof s->whole);
        string_copy_bounded((string_address)s->part, (string_address)part, sizeof s->part);
        link_stream_set(s->writes, handle, LINK_KEY_INPUT, 0);
        return true;
}

/* Open a pulled file directly and validate the opened descriptor (regular file,
   not an own state file, not inside protected trees) to avoid TOCTOU symlink
   swaps and FIFO/device-file hangs. */
static p8 link_start_pull(struct link_session address_to s,
                          string_address path, p32 address_to mode,
                          positive address_to carried)
{
        file_facts far;
        bipolar fd;

        if (!path[0])
                return false;
        fd = system_open_at(AT_FDCWD, path,
                            FILE_READ | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
                return false;
        if (!file_look(fd, (string_address)"", AT_EMPTY_PATH,
                       address_of far) ||
            (far.mode & MODE_FORMAT) != MODE_FILE ||
            link_facts_is_own(address_of far) ||
            link_fd_in_rules(fd, true))
        {
                system_close(fd);
                return false;
        }
        address_to mode = far.mode & 0777;
        address_to carried = sizeof(p32);
        link_stream_set(s->reads, fd, LINK_KEY_OUTPUT,
                        WATERLINK_FRAME_DURABLE);
        s->reads[1].key = LINK_KEY_ERROR;
        return true;
}

static inline fn link_fs_put16(p8 address_to p, p16 v)
{
        memory_store_unaligned(p16, p, v);
}

static inline fn link_fs_put32(p8 address_to p, p32 v)
{
        memory_store_unaligned(p32, p, v);
}

static inline fn link_fs_put64(p8 address_to p, p64 v)
{
        memory_store_unaligned(p64, p, v);
}

static inline p16 link_fs_get16(const p8 address_to p)
{
        return memory_load_unaligned(p16, p);
}

static inline p32 link_fs_get32(const p8 address_to p)
{
        return memory_load_unaligned(p32, p);
}

static inline p64 link_fs_get64(const p8 address_to p)
{
        return memory_load_unaligned(p64, p);
}

static inline p8 link_fs_kind_of(p32 mode)
{
        p32 f = mode & MODE_FORMAT;
        return f == MODE_DIRECTORY ? 0 : f == MODE_FILE ? 1 : f == MODE_LINK ? 2 : 3;
}

static p8 link_fs_put_frame(struct link_fs_buf address_to out, p32 req_id,
                            p8 op, const p8 address_to body, positive body_len)
{
        p8 head[LINK_FS_HEAD];

        if (body_len > LINK_FS_MSG_MAX)
                return false;
        link_fs_buf_compact(out, LINK_FS_HEAD + body_len);
        link_fs_put32(head, req_id);
        head[4] = op;
        link_fs_put32(head + 5, (p32)body_len);
        if (!link_fs_buf_reserve(out, out->len + LINK_FS_HEAD + body_len))
                return false;
        if (!link_fs_buf_append(out, head, LINK_FS_HEAD))
                return false;
        if (body_len && !link_fs_buf_append(out, body, body_len))
                return false;
        return true;
}

static b32 link_fs_extract_path(const p8 address_to payload, positive plen,
                                positive len_at, p8 address_to path,
                                positive room)
{
        p16 path_len;
        positive start = len_at + 2;

        if (plen < start)
                return -22;
        path_len = link_fs_get16(payload + len_at);
        if (!path_len || (positive)path_len > plen - start ||
            path_len >= room ||
            memory_first_of((p8 address_to)payload + start, 0, path_len) ||
            payload[start] != '/')
                return -22;
        memory_copy(path, payload + start, path_len);
        path[path_len] = 0;
        if (link_path_is_own((string_address)path))
                return -13;
        return 0;
}

static fn link_fs_reply_err(struct link_fs_buf address_to out, p32 req_id,
                            p8 op, b32 status)
{
        p8 body[4];
        link_fs_put32(body, (p32)status);
        (void)link_fs_put_frame(out, req_id, op, body, 4);
}

#if !defined(MACOS)
/*      Whether the files grant opens where a line of mountinfo is mounted.
        The fifth field is the mount point, a space, tab, newline or backslash
        in it a backslash and three octal digits. One in a tree the grant
        leaves out (link_path_is_own) is no drive of this machine to a peer:
        Files would show it, and no LIST of it is answered. The data partition
        is one, at /run/moonwater/data; what it holds is /root, /home and
        /bowls, each a mount of its own. */
static p8 link_fs_mount_served(const p8 address_to line, positive length)
{
        p8 point[4096];
        positive at = 0, used = 0;

        for (positive field = 0; field < 4; field++)
        {
                while (at < length && line[at] != ' ')
                        at++;
                while (at < length && line[at] == ' ')
                        at++;
        }
        while (at < length && line[at] != ' ' && line[at] != '\n')
        {
                p8 c = line[at++];

                if (c == '\\' && at + 3 <= length &&
                    line[at] >= '0' && line[at] <= '3' &&
                    line[at + 1] >= '0' && line[at + 1] <= '7' &&
                    line[at + 2] >= '0' && line[at + 2] <= '7')
                        c = (p8)(((line[at] - '0') << 6) | ((line[at + 1] - '0') << 3) | (line[at + 2] - '0')), at += 3;
                if (!c || used + 1 >= sizeof point)
                        return false;
                point[used++] = c;
        }
        point[used] = 0;
        return used && point[0] == '/' && !link_path_is_own((string_address)point);
}
#endif

#if defined(MACOS)
/*      A word of a mountinfo line on the end of body, as the kernel writes
        one: a space, tab, newline or backslash in it a backslash and three
        octal digits. */
static p8 link_fs_mount_word(struct link_fs_buf address_to body, const char address_to word)
{
        for (positive at = 0; word[at]; at++)
        {
                p8 c = (p8)word[at];
                p8 code[4] = {'\\', (p8)('0' + (c >> 6)), (p8)('0' + ((c >> 3) & 7)), (p8)('0' + (c & 7))};
                p8 plain = c != ' ' && c != '\t' && c != '\n' && c != '\\';

                if (!link_fs_buf_append(body, plain ? address_of c : code, plain ? 1 : 4))
                        return false;
        }
        return true;
}
#endif

/*      The drives a peer's Files shows of this machine, in mountinfo's lines,
        put on the end of body: false only when body could not take them. A
        machine whose mounts cannot be read has none. */
static p8 link_fs_mounts(struct link_fs_buf address_to body)
{
#if !defined(MACOS)
        struct link_fs_buf all = {0};
        bipolar fd = system_open_at(AT_FDCWD, "/proc/self/mountinfo",
                                    FILE_READ | O_CLOEXEC);
        p8 good = true;

        //      Read whole, as large as it is: a file of /proc says no size.
        while (fd >= 0)
        {
                bipolar got;

                if (all.cap - all.len < 4096 &&
                    !link_fs_buf_reserve(address_of all, all.len + 4096))
                        break;
                got = system_read_retry((positive)fd, all.data + all.len,
                                        all.cap - all.len);
                if (got <= 0)
                        break;
                all.len += (positive)got;
        }
        if (fd >= 0)
                system_close(fd);
        for (positive at = 0; good && at < all.len;)
        {
                const p8 address_to nl = memory_first_of(all.data + at, '\n',
                                                         all.len - at);
                positive after = nl ? (positive)(nl - all.data) + 1 : all.len;

                if (link_fs_mount_served(all.data + at, after - at))
                        good = link_fs_buf_append(body, all.data + at, after - at);
                at = after;
        }
        link_fs_buf_free(address_of all);
        return good;
#else
        /*      A Mac has no mountinfo: what stands in for it is the volumes
                in /Volumes that Finder shows (a stick, a disk, an image), as
                mountinfo's lines, so Files reads them as a Linux machine's.
                The table is as long as getfsstat says it is. */
        int count = link_darwin_mounts(null, 0, LINK_DARWIN_NOWAIT);
        struct link_fs_buf table = {0};
        p8 good = true;

        if (count > 0 &&
            link_fs_buf_reserve(address_of table, (positive)count * sizeof(struct link_darwin_mount)))
        {
                count = link_darwin_mounts((struct link_darwin_mount address_to)table.data,
                                           (int)table.cap, LINK_DARWIN_NOWAIT);
                for (int at = 0; good && at < count; at++)
                {
                        struct link_darwin_mount address_to m =
                                (struct link_darwin_mount address_to)table.data + at;
                        p8 head[64];
                        positive used;

                        if (m->flags & LINK_DARWIN_DONT_BROWSE ||
                            memory_compare(m->mntonname, "/Volumes/", 9) ||
                            !memory_first_of(m->mntonname, 0, sizeof m->mntonname) ||
                            !memory_first_of(m->mntfromname, 0, sizeof m->mntfromname) ||
                            !memory_first_of(m->fstypename, 0, sizeof m->fstypename))
                                continue;
                        //      ID PARENT MAJOR:MINOR ROOT POINT OPTIONS - TYPE SOURCE OPTIONS
                        used = positive_into(head, (positive)at + 2);
                        memory_copy(head + used, " 1 0:", 5), used += 5;
                        used += positive_into(head + used, (positive)at + 2);
                        memory_copy(head + used, " / ", 3), used += 3;
                        good = link_fs_buf_append(body, head, used) &&
                               link_fs_mount_word(body, m->mntonname) &&
                               link_fs_buf_append(body, (const p8 address_to) " rw - ", 6) &&
                               link_fs_mount_word(body, m->fstypename) &&
                               link_fs_buf_append(body, (const p8 address_to) " ", 1) &&
                               link_fs_mount_word(body, m->mntfromname) &&
                               link_fs_buf_append(body, (const p8 address_to) " rw\n", 4);
                }
        }
        link_fs_buf_free(address_of table);
        return good;
#endif
}

static fn link_fs_handle_info(struct link_fs_buf address_to out, p32 req_id)
{
        string_address home = (string_address)LINK_HOME_DIR;
        positive hlen = home ? string_length(home) : 0;
        if (hlen > 65535)
                hlen = 0;
        p8 flags = 0;
        p8 sub[4096];
        file_facts facts;
        struct link_fs_buf body = {0};
        p8 hdr[11];
        positive mounts_at = 0;

        if (hlen > 0 && hlen + 16 < sizeof sub)
        {
                memory_copy(sub, home, hlen);
                memory_copy(sub + hlen, "/Downloads", 11);
                if (file_look_at((string_address)sub, address_of facts) &&
                    (facts.mode & MODE_FORMAT) == MODE_DIRECTORY)
                        flags |= 1;
                memory_copy(sub + hlen, "/Pictures", 10);
                if (file_look_at((string_address)sub, address_of facts) &&
                    (facts.mode & MODE_FORMAT) == MODE_DIRECTORY)
                        flags |= 2;
        }
        link_fs_put32(hdr, 0);
        hdr[4] = flags;
        link_fs_put16(hdr + 5, (p16)hlen);
        link_fs_put32(hdr + 7, 0); // the mounts' length, once they are in
        if (link_fs_buf_append(address_of body, hdr, 7) &&
            (!hlen || link_fs_buf_append(address_of body, (const p8 address_to)home, hlen)) &&
            link_fs_buf_append(address_of body, hdr + 7, 4) &&
            (mounts_at = body.len, link_fs_mounts(address_of body)))
        {
                link_fs_put32(body.data + mounts_at - 4, (p32)(body.len - mounts_at));
                (void)link_fs_put_frame(out, req_id, FS_OP_INFO, body.data, body.len);
        }
        else
                link_fs_reply_err(out, req_id, FS_OP_INFO, -12);
        link_fs_buf_free(address_of body);
}

//      A name's facts in folder, or the negative error: file.c's look on
//      Linux, the Darwin host layer's on a Mac.
static bipolar link_fs_look(bipolar folder, string_address name, positive flags,
                            file_facts address_to facts)
{
#if defined(MACOS)
        return file_look(folder, name, flags, facts) ? 0 : -(bipolar)*__error();
#else
        return file_look_code(folder, name, flags, facts);
#endif
}

/*      One entry of a listing on the end of body: its kind (0 a folder, 1 a
        file, 2 a link, 3 anything else), the mode (a link's target's), size,
        times and inode, and its name. type is the directory record's, for a
        name that cannot be looked at. 1 put, 0 passed over (., .., a hidden
        name not asked for, a file when folders alone are, a name gone), and
        -1 when the listing is as long as a message is or body is full. */
static b32 link_fs_list_put(struct link_fs_buf address_to body, p8 flags,
                            bipolar folder, string_address name, p8 type,
                            p64 inode)
{
        positive nlen = string_length(name);
        file_facts facts, target;
        bipolar looked;
        p8 kind, ent[37];
        p16 mode = 0;
        p64 size = 0;
        b64 modified = 0, born = 0;

        if (!nlen || nlen >= 256 ||
            (name[0] == '.' && (nlen == 1 || (nlen == 2 && name[1] == '.'))))
                return 0;
        if (name[0] == '.' && !(flags & 1))
                return 0;
        looked = link_fs_look(folder, name, AT_SYMLINK_NOFOLLOW, address_of facts);
        if (looked == -2) // ENOENT: gone since the directory was read
                return 0;
        if (looked == 0)
        {
                kind = link_fs_kind_of(facts.mode);
                mode = (p16)facts.mode;
                size = facts.size;
                modified = facts.modified.seconds;
#if !defined(MACOS)
                born = facts.created.seconds;
#endif
                inode = facts.inode;
                if (kind == 2)
                        mode = link_fs_look(folder, name, 0, address_of target) == 0
                                   ? (p16)target.mode
                                   : 0;
        }
        else
                kind = type == DT_DIR   ? 0
                       : type == DT_REG ? 1
                       : type == DT_LNK ? 2
                                        : 3;
        if ((flags & 2) && kind != 0)
                return 0;
        if (body->len + 37 + nlen > LINK_FS_MSG_MAX ||
            !link_fs_buf_reserve(body, body->len + 37 + nlen))
                return -1;
        ent[0] = kind;
        link_fs_put16(ent + 1, mode);
        link_fs_put64(ent + 3, size);
        link_fs_put64(ent + 11, (p64)modified);
        link_fs_put64(ent + 19, (p64)born);
        link_fs_put64(ent + 27, inode);
        link_fs_put16(ent + 35, (p16)nlen);
        return link_fs_buf_append(body, ent, 37) &&
                       link_fs_buf_append(body, (const p8 address_to)name, nlen)
                   ? 1
                   : -1;
}

#if defined(MACOS)
/*      A record of Darwin's getdirentries64, struct direntry: the name after
        the type, ended by a NUL, and the next record reclen bytes on. */
struct link_darwin_entry {
        p64 ino;
        p64 seekoff;
        p16 reclen;
        p16 namlen;
        p8 type;
        char name[];
};
#endif

static fn link_fs_handle_list(struct link_fs_buf address_to out, p32 req_id,
                              const p8 address_to payload, positive plen)
{
        p8 flags;
        p8 path[4096];
        struct link_fs_buf body = {0};
        p8 hdr[8];
        p32 count = 0;
        b32 err;

        err = link_fs_extract_path(payload, plen, 1, path, sizeof path);
        if (err < 0)
        {
                link_fs_reply_err(out, req_id, FS_OP_LIST, err);
                return;
        }
        flags = payload[0];
        memory_zero(hdr, sizeof hdr);
#if !defined(MACOS)
        {
                file_walk walk;
                struct linux_dirent64 address_to rec;

                if (!file_walk_open(address_of walk, AT_FDCWD,
                                    (string_address)path))
                {
                        link_fs_reply_err(out, req_id, FS_OP_LIST,
                                          (b32)(walk.error < 0 ? walk.error : -13));
                        return;
                }
                if (link_dir_in_rules(walk.handle))
                {
                        file_walk_close(address_of walk);
                        link_fs_reply_err(out, req_id, FS_OP_LIST, -13);
                        return;
                }
                if (!link_fs_buf_append(address_of body, hdr, 8))
                {
                        file_walk_close(address_of walk);
                        link_fs_reply_err(out, req_id, FS_OP_LIST, -12);
                        return;
                }
                for (b32 put = 0; put >= 0 && (rec = file_walk_next(address_of walk));)
                        if ((put = link_fs_list_put(address_of body, flags, walk.handle,
                                                    (string_address)rec->d_name,
                                                    rec->d_type, rec->d_ino)) > 0)
                                count++;
                file_walk_close(address_of walk);
        }
#else
        {
                /*      The folder's records read a block at a time, as Darwin's
                        readdir reads them (getdirentries64, the block a chunk
                        of the listing and not a bound on it). */
                struct link_fs_buf block = {0};
                bipolar folder = system_open_at(AT_FDCWD, (string_address)path,
                                                FILE_READ | O_DIRECTORY | O_CLOEXEC);
                b64 position = 0;
                b32 put = 0;

                if (folder < 0)
                {
                        link_fs_reply_err(out, req_id, FS_OP_LIST, (b32)folder);
                        return;
                }
                if (!link_fs_buf_append(address_of body, hdr, 8) ||
                    !link_fs_buf_reserve(address_of block, 65536))
                {
                        system_close(folder);
                        link_fs_buf_free(address_of body);
                        link_fs_reply_err(out, req_id, FS_OP_LIST, -12);
                        return;
                }
                while (put >= 0)
                {
                        bipolar got = system_call_4(syscall(getdirentries64),
                                                    (positive)folder,
                                                    (positive)block.data,
                                                    block.cap,
                                                    (positive)address_of position);

                        if (got <= 0)
                                break;
                        for (positive at = 0; put >= 0 && at + sizeof(struct link_darwin_entry) <= (positive)got;)
                        {
                                struct link_darwin_entry address_to e =
                                        (struct link_darwin_entry address_to)(block.data + at);

                                if (e->reclen < sizeof(struct link_darwin_entry) + 1 ||
                                    at + e->reclen > (positive)got ||
                                    sizeof(struct link_darwin_entry) + e->namlen >= e->reclen ||
                                    e->name[e->namlen])
                                        break;
                                if ((put = link_fs_list_put(address_of body, flags, folder,
                                                            (string_address)e->name,
                                                            e->type, e->ino)) > 0)
                                        count++;
                                at += e->reclen;
                        }
                }
                system_close(folder);
                link_fs_buf_free(address_of block);
        }
#endif
        if (body.len >= 8)
                link_fs_put32(body.data + 4, count);
        (void)link_fs_put_frame(out, req_id, FS_OP_LIST, body.data, body.len);
        link_fs_buf_free(address_of body);
}

static fn link_fs_handle_stat(struct link_fs_buf address_to out, p32 req_id,
                              const p8 address_to payload, positive plen)
{
        p8 follow;
        p8 path[4096];
        file_facts facts;
        p8 body[57];
        b32 err;

        err = link_fs_extract_path(payload, plen, 1, path, sizeof path);
        if (err < 0)
        {
                link_fs_reply_err(out, req_id, FS_OP_STAT, err);
                return;
        }
        follow = payload[0];
        if (!file_look(AT_FDCWD, (string_address)path,
                       follow ? 0 : AT_SYMLINK_NOFOLLOW, address_of facts))
        {
                link_fs_reply_err(out, req_id, FS_OP_STAT, -2);
                return;
        }
        if (link_facts_is_own(address_of facts))
        {
                link_fs_reply_err(out, req_id, FS_OP_STAT, -13);
                return;
        }
        link_fs_put32(body, 0);
        body[4] = link_fs_kind_of(facts.mode);
        link_fs_put32(body + 5, facts.mode);
        link_fs_put64(body + 9, facts.size);
        link_fs_put64(body + 17, (p64)facts.modified.seconds);
#if defined(MACOS)
        link_fs_put64(body + 25, 0);
        link_fs_put64(body + 33, facts.inode);
        link_fs_put32(body + 41, (p32)(facts.device >> 24));
        link_fs_put32(body + 45, (p32)(facts.device & 0xffffffu));
#else
        link_fs_put64(body + 25, (p64)facts.created.seconds);
        link_fs_put64(body + 33, facts.inode);
        link_fs_put32(body + 41, facts.device_major);
        link_fs_put32(body + 45, facts.device_minor);
#endif
        link_fs_put32(body + 49, facts.owner);
        link_fs_put32(body + 53, facts.group);
        (void)link_fs_put_frame(out, req_id, FS_OP_STAT, body, sizeof body);
}

static fn link_fs_handle_read(struct link_fs_buf address_to out, p32 req_id,
                              const p8 address_to payload, positive plen)
{
        p64 offset;
        p32 max_len;
        p8 path[4096];
        bipolar fd;
        file_facts facts;
        struct link_fs_buf body = {0};
        p8 hdr[17];
        positive want, got = 0;
        p8 eof = 0;
        b32 err;

        err = link_fs_extract_path(payload, plen, 12, path, sizeof path);
        if (err < 0)
        {
                link_fs_reply_err(out, req_id, FS_OP_READ, err);
                return;
        }
        offset = link_fs_get64(payload);
        max_len = link_fs_get32(payload + 8);
        if (offset > 0x7fffffffffffffffULL)
        {
                link_fs_reply_err(out, req_id, FS_OP_READ, -22);
                return;
        }
        fd = system_open_at(AT_FDCWD, (string_address)path,
                            FILE_READ | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
        {
                link_fs_reply_err(out, req_id, FS_OP_READ, (b32)fd);
                return;
        }
        if (!file_look(fd, (string_address) "", AT_EMPTY_PATH,
                       address_of facts) ||
            (facts.mode & MODE_FORMAT) != MODE_FILE)
        {
                system_close(fd);
                link_fs_reply_err(out, req_id, FS_OP_READ, -21);
                return;
        }
        if (link_facts_is_own(address_of facts) || link_fd_in_rules(fd, true))
        {
                system_close(fd);
                link_fs_reply_err(out, req_id, FS_OP_READ, -13);
                return;
        }
        want = max_len > LINK_FS_READ_MAX ? LINK_FS_READ_MAX : max_len;
        if (offset > 0 && (bipolar)system_seek(fd, (bipolar)offset, 0) < 0)
        {
                system_close(fd);
                link_fs_reply_err(out, req_id, FS_OP_READ, -5);
                return;
        }
        if (!link_fs_buf_reserve(address_of body, 17 + want))
        {
                system_close(fd);
                link_fs_reply_err(out, req_id, FS_OP_READ, -12);
                return;
        }
        memory_zero(hdr, sizeof hdr);
        if (!link_fs_buf_append(address_of body, hdr, 17))
        {
                system_close(fd);
                link_fs_buf_free(address_of body);
                link_fs_reply_err(out, req_id, FS_OP_READ, -12);
                return;
        }
        while (got < want)
        {
                bipolar n = system_read_retry((positive)fd,
                                              body.data + 17 + got, want - got);
                if (n < 0)
                {
                        system_close(fd);
                        link_fs_buf_free(address_of body);
                        link_fs_reply_err(out, req_id, FS_OP_READ, (b32)n);
                        return;
                }
                if (n == 0)
                {
                        eof = 1;
                        break;
                }
                got += (positive)n;
        }
        system_close(fd);
        if (offset >= facts.size || got >= facts.size - offset)
                eof = 1;
        body.len = 17 + got;
        link_fs_put32(body.data, 0);
        link_fs_put64(body.data + 4, facts.size);
        body.data[12] = eof;
        link_fs_put32(body.data + 13, (p32)got);
        (void)link_fs_put_frame(out, req_id, FS_OP_READ, body.data, body.len);
        link_fs_buf_free(address_of body);
}

static fn link_fs_flush_buf(struct link_session address_to s, p8 key,
                            struct link_fs_buf address_to out)
{
        while (out->pos < out->len)
        {
                positive avail = out->len - out->pos;
                positive chunk = avail > WATERLINK_FRAME_MAX ? WATERLINK_FRAME_MAX : avail;

                if (!waterlink_post(s->link, key, WATERLINK_FRAME_DURABLE,
                                    out->data + out->pos, (p16)chunk,
                                    link_self.now))
                        break;
                out->pos += chunk;
        }
        if (out->pos == out->len)
                out->pos = out->len = 0;
}

static p8 link_fs_server_take(struct link_session address_to s,
                              p8 address_to payload, positive length)
{
        struct link_fs_state address_to fs = s->fs;

        if (!fs)
                return true;
        if (fs->out.len - fs->out.pos > (2u << 20))
                return false;
        if (!link_fs_buf_append(address_of fs->in, payload, length))
                return false;
        while (fs->in.len - fs->in.pos >= LINK_FS_HEAD)
        {
                const p8 address_to h = fs->in.data + fs->in.pos;
                p32 req_id = link_fs_get32(h);
                p8 op = h[4];
                p32 plen = link_fs_get32(h + 5);

                if (plen > LINK_FS_MSG_MAX)
                {
                        s->finished = true;
                        return true;
                }
                if (fs->in.len - fs->in.pos < LINK_FS_HEAD + (positive)plen)
                        break;
                {
                        const p8 address_to body = h + LINK_FS_HEAD;

                        switch (op)
                        {
                        case FS_OP_INFO:
                                link_fs_handle_info(address_of fs->out, req_id);
                                break;
                        case FS_OP_LIST:
                                link_fs_handle_list(address_of fs->out, req_id,
                                                    body, plen);
                                break;
                        case FS_OP_STAT:
                                link_fs_handle_stat(address_of fs->out, req_id,
                                                    body, plen);
                                break;
                        case FS_OP_READ:
                                link_fs_handle_read(address_of fs->out, req_id,
                                                    body, plen);
                                break;
                        default:
                                link_fs_reply_err(address_of fs->out, req_id,
                                                  op, -38);
                                break;
                        }
                }
                fs->in.pos += LINK_FS_HEAD + (positive)plen;
                link_fs_flush_buf(s, LINK_KEY_OUTPUT, address_of fs->out);
                if (fs->out.len - fs->out.pos > (2u << 20))
                        break;
        }
        if (fs->in.pos == fs->in.len)
                fs->in.pos = fs->in.len = 0;
        link_fs_flush_buf(s, LINK_KEY_OUTPUT, address_of fs->out);
        return true;
}

static p8 link_start_fs(struct link_session address_to s)
{
        bipolar mapped = system_call_6(syscall(mmap), 0,
                                       sizeof(struct link_fs_state),
                                       FILE_PROTECT_READ | FILE_PROTECT_WRITE,
                                       FILE_MAP_PRIVATE | FILE_MAP_ANONYMOUS,
                                       (positive)(bipolar)-1, 0);

        if (mapped < 0 && mapped > -4096)
                return false;
        s->fs = (struct link_fs_state address_to)mapped;
        memory_zero(s->fs, sizeof(struct link_fs_state));
        return true;
}

static fn link_refuse(struct link_session address_to s, string_address why)
{
        (void)link_post(s, LINK_KEY_ANSWER,
                        WATERLINK_FRAME_DURABLE | WATERLINK_FRAME_LAST, 'N',
                        (p8 address_to)why, string_length(why));
        //      Ends once the far side has the answer, and asks for nothing
        //      more in the meantime: link_request takes no request of a
        //      session that has said it is over.
        s->exit_sent = true;
        s->kind = LINK_KIND_NONE;
}

#include "sync.c"

/* Validate the shape before any request-specific field is read. A shell
   request always carries its four-byte window size; in particular, do not
   let a short authenticated request make link_start_shell or the mode reader
   look beyond the frame payload. */
static p8 link_request_well_formed(p8 kind, p8 address_to payload,
                                     positive length)
{
        positive skip = kind == LINK_KIND_PUSH ? LINK_PUSH_HEAD : 1;

        if (kind == LINK_KIND_SHELL)
                return length >= 5 && length <= 5 + 31;
        return length >= skip && length - skip <= LINK_REQUEST_MOST &&
               !memory_first_of(payload + skip, 0, length - skip);
}

static fn link_request(struct link_session address_to s, p8 address_to payload,
                       positive length)
{
        link_peers peers;
        struct waterlink_peer address_to peer;
        p32 may = 0;
        p8 started;
        p8 why[96];
        static p8 text[LINK_REQUEST_MOST + 1];
        p32 mode = 0;
        positive carried = 0;
        positive skip;
        positive grant;
        string_address run[] = {"sh", "-c", (string_address)text, null};
        string_address log[] = {"dmesg", "--follow", null};

        //      One request to a session: a second one, after an answer of
        //      either kind, is nothing.
        if (s->kind != LINK_KIND_NONE || s->exit_sent || length < 1)
                return;

        //      Grants as they are now, not as they were at the handshake.
        link_peers_load(address_of peers);
        peer = link_peer_keyed(address_of peers, s->peer);
        if (peer && !(peer->flags & WATERLINK_PEER_SHUT))
                may = peer->may;

        grant = link_grant_asked(payload[0]);
        if (grant < array_count(link_grants) && !(link_policy_load() & link_grants[grant].bit))
        {
                string_copy_bounded((string_address)why,
                                    link_grants[grant].name, sizeof why);
                string_append_bounded((string_address)why,
                                      " is disabled on this machine", sizeof why);
                link_refuse(s, (string_address)why);
                return;
        }
        if (grant < array_count(link_grants) && !(may & link_grants[grant].bit))
        {
                string_copy_bounded((string_address)why,
                                    link_grants[grant].name, sizeof why);
                string_append_bounded((string_address)why,
                                      " is not granted to ", sizeof why);
                //      Named as the file has it now: the session's own copy is
                //      from when it opened, and a rename since is the file's.
                string_append_bounded((string_address)why,
                                      peer ? (string_address)peer->name
                                           : (string_address)s->name,
                                      sizeof why);
                link_refuse(s, (string_address)why);
                return;
        }

        for (positive kind = 1; kind < array_count(link_kind_asks); kind++)
                if (link_kind_asks[kind] == payload[0])
                        s->kind = (p8)kind;

        //      A pad's request is its description, judged by pad.c; the yes
        //      says the event node it was made as.
        if (s->kind == LINK_KIND_PAD)
        {
                string_address refused = link_pad_take(s, payload, length,
                                                       peer ? (string_address)peer->name
                                                            : (string_address)s->name);

                if (refused)
                {
                        link_pad_close(s);
                        link_refuse(s, refused);
                        return;
                }
                (void)link_post(s, LINK_KEY_ANSWER,
                                WATERLINK_FRAME_DURABLE | WATERLINK_FRAME_LAST, 'O',
                                s->pad->note.node,
                                string_length((string_address)s->pad->note.node));
                link_self.state_dirty = true;
                return;
        }

        //      A command or a path is one string with no NUL in it, behind a
        //      push's mode; a terminal's request is its size and TERM.
        skip = s->kind == LINK_KIND_PUSH ? LINK_PUSH_HEAD : 1;
        if (!link_request_well_formed(s->kind, payload, length))
        {
                link_refuse(s, "that request is malformed");
                return;
        }
        s->packed = false;
        if (s->kind == LINK_KIND_PUSH)
        {
                p32 dictionary = network_load_32(payload + 6);

                //      The format and the dictionary are the far side's word,
                //      checked before anything is staged: a file packed another
                //      way, or with a dictionary this machine does not hold, is
                //      refused, not decoded wrongly.
                if (payload[5] == PUSH_FORMAT_DICTIONARY)
                {
                        if (dictionary != PUSH_DICTIONARY_ID)
                        {
                                link_refuse(s, "the far side packs with another dictionary: both ends must run the same moonwater");
                                return;
                        }
                        s->packed = true;
                }
                else if (payload[5] != PUSH_FORMAT_RAW)
                {
                        link_refuse(s, "that file is packed in a format this machine does not know");
                        return;
                }
        }
        if (s->kind != LINK_KIND_SHELL)
        {
                memory_copy(text, payload + skip, length - skip);
                text[length - skip] = 0;
        }
        if (s->kind == LINK_KIND_PUSH)
        {
                //      The bits a file's own owner sets, and no more: a pushed
                //      file made here with the set-id bits is one that runs as
                //      its owner, root when a root receives it. The far file's
                //      mode in a pull's answer is masked the same way.
                memory_copy(address_of mode, payload + 1, 4);
                s->mode = mode & 0777;
        }
        if ((s->kind == LINK_KIND_PUSH || s->kind == LINK_KIND_PULL ||
             s->kind == LINK_KIND_SYNC) &&
            link_path_is_own((string_address)text))
        {
                link_refuse(s, "that file is part of the link itself");
                return;
        }

        //      Pull and log are commands the machine already has, named here
        //      and never parsed by a shell.
        switch (s->kind)
        {
        case LINK_KIND_SHELL:
                started = link_start_shell(s, payload + 1, length - 1);
                break;
        case LINK_KIND_RUN:
                started = text[0] && link_start_command(s, run, 3);
                break;
        case LINK_KIND_PULL:
                started = link_start_pull(s, (string_address)text,
                                          address_of mode, address_of carried);
                break;
        case LINK_KIND_LOG:
                started = link_start_command(s, log, 2);
                break;
        case LINK_KIND_PUSH:
                started = text[0] && link_start_push(s, text, length - skip,
                                                     mode & 0777);
                break;
        case LINK_KIND_FS:
                started = link_start_fs(s);
                break;
        case LINK_KIND_BENCH:
                started = !text[0] && link_app_start_bench(s);
                break;
        case LINK_KIND_SYNC:
                started = text[0] && link_app_start_sync(s, text, length - skip, may);
                break;
        default:
                link_refuse(s, "that is not something this machine offers");
                return;
        }

        if (!started)
        {
                link_refuse(s, s->kind == LINK_KIND_PUSH
                                       ? "that file cannot be written there"
                                       : "that could not be started");
                return;
        }

        (void)link_post(s, LINK_KEY_ANSWER,
                        WATERLINK_FRAME_DURABLE | WATERLINK_FRAME_LAST, 'O',
                        (p8 address_to)address_of mode, carried);
        link_self.state_dirty = true;
}

/*
        A request longer than a frame comes in several on LINK_KEY_REQUEST, a stream: the first is LINK_ASK_LONG, the request's
        length in four bytes big endian and its first bytes, the rest its bytes in order. Whole, it is taken as a request in one
        frame is. A machine from before reads LINK_ASK_LONG as nothing it offers and refuses it, the frames after as a second
        request, which is nothing: a long command is refused there, never cut and run.
*/
static fn link_request_frame(struct link_session address_to s, p8 address_to payload,
                             positive length)
{
        if (s->asking)
        {
                if (length > s->asking_room - s->asking_length)
                {
                        link_asking_free(s);
                        link_refuse(s, "that request is malformed");
                        return;
                }
                memory_copy(s->asking + s->asking_length, payload, length);
                s->asking_length += length;
        }
        else if (length >= 5 && payload[0] == LINK_ASK_LONG && s->kind == LINK_KIND_NONE &&
                 !s->exit_sent)
        {
                positive total = network_load_32(payload + 1);
                bipolar mapped;

                if (total <= WATERLINK_FRAME_MAX || total > LINK_REQUEST_MOST + LINK_PUSH_HEAD ||
                    total < length - 5)
                {
                        link_refuse(s, "that request is malformed");
                        return;
                }
                mapped = system_call_6(syscall(mmap), 0, total,
                                       FILE_PROTECT_READ | FILE_PROTECT_WRITE,
                                       FILE_MAP_PRIVATE | FILE_MAP_ANONYMOUS,
                                       (positive)(bipolar)-1, 0);
                if (mapped < 0 && mapped > -4096)
                {
                        link_refuse(s, "this machine has no memory for that request");
                        return;
                }
                s->asking = (p8 address_to)mapped;
                s->asking_room = total;
                memory_copy(s->asking, payload + 5, length - 5);
                s->asking_length = length - 5;
        }
        else
        {
                link_request(s, payload, length);
                return;
        }
        if (s->asking_length == s->asking_room)
        {
                link_request(s, s->asking, s->asking_length);
                link_asking_free(s);
        }
}

/*
        The client's request posted on LINK_KEY_REQUEST: in one frame when it fits, else in several (link_request_frame).
        False when the link would not queue them all.
*/
static p8 link_request_post(struct waterlink_link address_to link, p8 address_to request,
                            positive length, p64 now)
{
        p8 head[WATERLINK_FRAME_MAX];
        positive at, first;

        if (length <= WATERLINK_FRAME_MAX)
                return waterlink_post(link, LINK_KEY_REQUEST,
                                      WATERLINK_FRAME_DURABLE | WATERLINK_FRAME_URGENT |
                                              WATERLINK_FRAME_LAST,
                                      request, (p16)length, now);
        head[0] = LINK_ASK_LONG;
        network_store_32(head + 1, (p32)length);
        first = WATERLINK_FRAME_MAX - 5;
        memory_copy(head + 5, request, first);
        if (!waterlink_post(link, LINK_KEY_REQUEST, WATERLINK_FRAME_DURABLE, head,
                            WATERLINK_FRAME_MAX, now))
                return false;
        for (at = first; at < length; at += WATERLINK_FRAME_MAX)
        {
                positive n = length - at < WATERLINK_FRAME_MAX ? length - at : WATERLINK_FRAME_MAX;

                if (!waterlink_post(link, LINK_KEY_REQUEST,
                                    WATERLINK_FRAME_DURABLE |
                                            (at + n == length ? WATERLINK_FRAME_LAST : 0),
                                    request + at, (p16)n, now))
                        return false;
        }
        return true;
}

/*
        One descriptor to wait on, when it is open and wants something, and
        the flag that says it is quiet: the wait clears it when the
        descriptor answers, and a turn asks only what is not quiet, so a
        wake costs the calls for what woke it and not one for everything.
*/
static fn link_watch(system_poll_descriptor address_to watch,
                     p8 address_to address_to quiet, positive address_to count,
                     bipolar handle, p16 events, p8 address_to flag)
{
        if (handle < 0 || !events)
                return;
        watch[address_to count].descriptor = (b32)handle;
        watch[address_to count].events = events;
        quiet[address_to count] = flag;
        (address_to count)++;
}

/*
        The descriptor wait the listener and the client make: system_poll_wait
        (lib.util.c), which is ppoll on Linux and poll on Darwin, with the same
        pollfd layout and events (POLLIN, POLLOUT, POLLERR, POLLHUP, POLLNVAL,
        as the SYSTEM_POLL names spell them). On Darwin a timeout is rounded up
        to the millisecond, so a timer never fires before its time, and a limit
        longer than poll takes (about 24 days) is clamped to that: the caller
        wakes and waits again.
*/

/*      One descriptor's readiness, for the paths that wait on a single one (a
        pipe's first byte, a child's end, a signal): the answer
        descriptor_wait_readable gives, a count, or -9 for a descriptor that
        is not open, which a readiness probe must not take for readable. */
static bipolar link_wait_readable(bipolar handle, timespec address_to limit)
{
        return descriptor_wait_readable(handle, limit, null);
}

/*
        Until something is ready or wake comes, whichever is first. Account
        for the work since the turn began before sleeping: a busy turn must
        not add its processing time to an already absolute timer.
*/
static fn link_wait(system_poll_descriptor address_to watch,
                    p8 address_to address_to quiet, positive count, p64 wake,
                    p64 now)
{
        timespec limit;

        if (wake > now)
                now = link_now();
        if (wake < now)
                wake = now;
        limit.tv_sec = (wake - now) / 1000000;
        limit.tv_nsec = (wake - now) % 1000000 * 1000;
        if (system_poll_wait(watch, count, address_of limit, null) <= 0 || !quiet)
                return;
        for (positive at = 0; at < count; at++)
                if (watch[at].returned && quiet[at])
                        address_to quiet[at] = false;
}

/*
        A descriptor read into frames on its key while the link has room.
        Its end is the stream's end: the client says so on input, and the
        machine waits for the command.
*/
static fn link_stream_read(struct link_session address_to s,
                           struct link_stream address_to stream)
{
        while (!stream->done && !stream->quiet)
        {
                positive room = link_room(s);

                if (!room)
                        return;
                positive want = room * LINK_CHUNK;
                bipolar got = stream->socket
                                      ? socket_receive((b32)stream->fd,
                                                       link_read_buffer + 1,
                                                       want, MSG_DONTWAIT, 0, 0)
                                      : system_read_once(stream->fd,
                                                         link_read_buffer + 1,
                                                         want);

                if (got == -EAGAIN || got == -4)
                {
                        stream->quiet = got == -EAGAIN;
                        return;
                }
                if (got <= 0)
                {
                        //      A terminal whose last holder closed it reads
                        //      as EIO: that is its end at the machine. The
                        //      client's standard input that cannot be read
                        //      is not at its end, and is not said to be: a
                        //      directory, a file that refuses, a pipe that
                        //      broke would otherwise be an empty input that
                        //      ended well.
                        stream->done = true;
                        if (got < 0 && stream->key == LINK_KEY_INPUT)
                        {
                                stream->error = got;
                                return;
                        }
                        if (stream->key == LINK_KEY_INPUT)
                                (void)link_post(s, LINK_KEY_INPUT,
                                                WATERLINK_FRAME_DURABLE |
                                                        WATERLINK_FRAME_LAST,
                                                LINK_END, null, 0);
                        else if (link_self.server && s->kind == LINK_KIND_PULL &&
                                 stream == s->reads)
                        {
                                link_stream_close(s, stream);
                                link_exited(s, got < 0 ? 1 : 0, link_self.now);
                        }
                        return;
                }
                //      A read of more than a frame is a paste or a file and not
                //      a key: its frames go in their turn, not each alone and
                //      at once.
                for (positive at = 0; at < (positive)got; at += LINK_CHUNK)
                {
                        positive length = (positive)got - at < LINK_CHUNK
                                                  ? (positive)got - at
                                                  : LINK_CHUNK;

                        link_read_buffer[at] = LINK_DATA;
                        (void)waterlink_post(((struct link_session *)(s))->link, stream->key, (positive)got > LINK_CHUNK ? (p8)(stream->flags & ~WATERLINK_FRAME_URGENT) : stream->flags, (p8 *)(link_read_buffer + at), (p16)((positive)(length + 1)), link_self.now);
                }
                //      Less than was asked for is all there was: another
                //      read now would only say "not now".
                stream->quiet = (positive)got < want;
        }
}

/*
        The loop is one thread, and the fsync that makes a pushed file whole
        has to write all the file the disk was not yet asked to: a gigabyte
        was a second in which no datagram was answered. So the disk is asked
        to begin on what has been written every so many bytes of a transfer's
        file, and what is left to wait for at the end is the last of them.
*/
#define LINK_FLUSH_EVERY (8ull << 20)
#define SYNC_FILE_RANGE_WRITE 2

static fn link_stream_flush(struct link_session address_to s,
                            struct link_stream address_to stream, positive added)
{
#ifdef MACOS
        /*      Darwin has no sync_file_range, and its fsync waits for the
                whole file to reach the drive: every 8 MB of a pull at 50
                MB/s, six times a second, the loop stood still for the disk
                with no acknowledgement going out. So the file is left to the
                one fsync at its end, which makes it whole before it gets
                its name. */
        (void)s;
        (void)stream;
        (void)added;
#else
        if (!s->part[0] || stream != s->writes || stream->socket)
                return;
        stream->written += added;
        if (stream->written - stream->started < LINK_FLUSH_EVERY)
                return;
        (void)system_call_4(syscall(sync_file_range), (positive)stream->fd,
                            stream->started, stream->written - stream->started,
                            SYNC_FILE_RANGE_WRITE);
        stream->started = stream->written;
#endif
}

/*
        A part file's frames, gathered and written together: a frame is 1148
        bytes, and a write each was a system call for every datagram a pull
        brought. What the run of datagrams a receive brought carries goes in
        one write at its end (link_gather_flush), or sooner when the batch is
        full, and always before the descriptor is synced, closed or named.
        Taken is still taken: a disk that refuses fails the transfer as a
        write in its turn did. One batch, for one descriptor at a time.
*/
#define LINK_GATHER (256u << 10)

static struct
{
        struct link_session address_to session;
        struct link_stream address_to stream;
        bipolar fd;
        positive used;
        p8 bytes[LINK_GATHER];
} link_gather;

static fn link_gather_flush(void)
{
        positive at = 0;

        while (at < link_gather.used)
        {
                bipolar wrote = system_write_once(link_gather.fd, link_gather.bytes + at,
                                                  link_gather.used - at);

                if (wrote == -4)
                        continue;
                if (wrote <= 0)
                {
                        link_gather.session->failed = true;
                        link_gather.stream->error = wrote < 0 ? wrote : -EIO;
                        break;
                }
                at += (positive)wrote;
        }
        link_gather.used = 0;
}

//      Whatever of this session's the batch holds, written now.
static fn link_gather_settle(struct link_session address_to s)
{
        if (link_gather.used && link_gather.session == s)
                link_gather_flush();
}

/*
        One frame of a key that is written to a descriptor. Data goes as far
        as the descriptor takes it; a descriptor that is full says "not now",
        and the link holds the frame, tells the sender, and hands the frame
        over again at waterlink_resume -- which is all the flow control there
        is. The end of the stream is the end of what it feeds.
*/
static p8 link_stream_take(struct link_session address_to s,
                             struct link_stream address_to stream,
                             p8 address_to payload, positive length)
{
        /*      Stream control words are directional and canonical.  In
                particular, an input stream must not accept the output-only
                exit record and let a peer impersonate the local waitid result. */
        if (!length ||
            (payload[0] == LINK_DATA ? false
             : payload[0] == LINK_END ? length != 1
             : payload[0] == LINK_EXIT ? length != 5 ||
                                                stream->key != LINK_KEY_OUTPUT
                                       : true))
                return true;

        if (payload[0] == LINK_DATA && stream->fd >= 0 && s->part[0] &&
            stream == s->writes && !stream->socket && !stream->skip)
        {
                if (link_gather.used &&
                    (link_gather.fd != stream->fd || link_gather.used + length - 1 > LINK_GATHER))
                        link_gather_flush();
                link_gather.session = s;
                link_gather.stream = stream;
                link_gather.fd = stream->fd;
                memory_copy(link_gather.bytes + link_gather.used, payload + 1, length - 1);
                link_gather.used += length - 1;
                link_stream_flush(s, stream, length - 1);
        }
        else if (payload[0] == LINK_DATA)
        {
                while (stream->fd >= 0 && stream->skip < length - 1)
                {
                        p8 address_to from = payload + 1 + stream->skip;
                        positive left = length - 1 - stream->skip;
                        bipolar wrote =
                                stream->socket
                                        ? socket_send((b32)stream->fd, from,
                                                      left,
                                                      MSG_DONTWAIT |
                                                              MSG_NOSIGNAL,
                                                      0, 0)
                                        : system_write_once(stream->fd, from,
                                                            left);

                        if (wrote == -EAGAIN || wrote == -4)
                        {
                                stream->quiet = wrote == -EAGAIN;
                                return false;
                        }
                        if (wrote <= 0)
                        {
                                //      A disk that refuses: the rest is
                                //      dropped and the push fails, rather
                                //      than reading forever. At the client
                                //      the loop says why and stops, which is
                                //      how a reader that has gone away stops
                                //      the command that fills it.
                                s->failed = true;
                                stream->error = wrote < 0 ? wrote : -EIO;
                                break;
                        }
                        stream->skip += (positive)wrote;
                }
                link_stream_flush(s, stream, length - 1);
                stream->skip = 0;
        }
        else if (payload[0] == LINK_EXIT)
        {
                memory_copy(address_of s->status, payload + 1, 4);
                s->exited = true;
                stream->done = true;
        }
        else if (payload[0] == LINK_END)
        {
                link_gather_settle(s);
                stream->done = true;
                if (s->kind == LINK_KIND_PUSH && stream->key == LINK_KEY_INPUT)
                        link_push_done(s, link_now());
                if (stream->fd != s->terminal)
                        link_stream_close(s, stream);
        }
        return true;
}

typedef struct
{
        p8 key[32];
        p8 hwid[LINK_HWID_BYTES];
        p32 flags;
} link_hwid_entry;

#define LINK_HWIDS_MAX 128

static p8 link_hwid_cached[LINK_HWID_BYTES];
static p8 link_hwid_ready;
static p8 link_hwid_valid;

static p8 link_hwid_placeholder(const p8 address_to s, positive n)
{
        static const string_address bad[] = {
            "none", "default string", "to be filled by o.e.m.",
            "not specified", "not available", "unknown", "system serial number",
            "00000000-0000-0000-0000-000000000000",
            "ffffffff-ffff-ffff-ffff-ffffffffffff",
        };
        if (!n)
                return true;
        for (positive i = 0; i < array_count(bad); i++)
        {
                positive bl = string_length(bad[i]);
                if (n == bl && !memory_compare_ascii_case((address_any)s, (address_any)bad[i], bl))
                        return true;
        }
        return false;
}

static p8 link_hardware_id(p8 out[LINK_HWID_BYTES])
{
        if (link_hwid_ready)
        {
                if (link_hwid_valid)
                        memory_copy(out, link_hwid_cached, LINK_HWID_BYTES);
                return link_hwid_valid;
        }
        link_hwid_ready = true;
        crypto_sha256 hash;
        p8 full[32];
        positive added = 0;

        crypto_sha256_open(address_of hash);
        digest_write(address_of hash, (p8 address_to) "moonwater-hwid-v1", 18);
#if defined(MACOS)
        {
                extern int gethostuuid(unsigned char *, const void *);
                p8 uuid[16];
                struct { long sec, nsec; } ts = {5, 0};

                if (gethostuuid(uuid, address_of ts) == 0)
                        digest_write(address_of hash, uuid, sizeof uuid), added++;
        }
#else
        {
                static const string_address paths[] = {
                    "/sys/class/dmi/id/product_uuid",
                    "/sys/class/dmi/id/board_serial",
                    "/sys/class/dmi/id/product_serial",
                    "/sys/class/dmi/id/chassis_serial",
                    "/proc/device-tree/serial-number",
                    "/sys/firmware/devicetree/base/serial-number",
                };
                p8 buf[128];

                for (positive i = 0; i < array_count(paths); i++)
                {
                        bipolar fd = system_open_at(AT_FDCWD, paths[i], FILE_READ | O_CLOEXEC);
                        if (fd < 0)
                                continue;
                        bipolar got = system_read_once(fd, buf, sizeof buf - 1);
                        system_close(fd);
                        if (got <= 0)
                                continue;
                        positive start = 0, len = (positive)got;
                        while (len > 0 && (buf[len - 1] <= ' ' || buf[len - 1] == 0))
                                len--;
                        while (start < len && buf[start] <= ' ')
                                start++;
                        len -= start;
                        if (len > 0 && !link_hwid_placeholder(buf + start, len))
                        {
                                p8 tag = (p8)i;
                                digest_write(address_of hash, address_of tag, 1);
                                digest_write(address_of hash, buf + start, len);
                                added++;
                        }
                }
        }
#endif
        if (!added)
                return false;
        digest_close(address_of hash, full);
        memory_copy(link_hwid_cached, full, LINK_HWID_BYTES);
        memory_copy(out, full, LINK_HWID_BYTES);
        link_hwid_valid = true;
        return true;
}

static fn link_hwid_text(const p8 hwid[LINK_HWID_BYTES], p8 out[33])
{
        memory_into_hex(out, (p8 address_to)hwid, LINK_HWID_BYTES);
        out[32] = 0;
}

static positive link_hwids_load(link_hwid_entry entries[LINK_HWIDS_MAX])
{
        positive length = 0;
        if (link_read_private_records(LINK_HWIDS_PATH, (p8 address_to)entries,
                                      LINK_HWIDS_MAX * sizeof(link_hwid_entry),
                                      sizeof(link_hwid_entry), address_of length) < 0)
                return 0;
        return length / sizeof(link_hwid_entry);
}

static fn link_hwids_save(link_hwid_entry entries[LINK_HWIDS_MAX], positive count)
{
        (void)link_file_replace(LINK_HWIDS_PATH, entries,
                                count * sizeof(link_hwid_entry), true);
}

static fn link_hwid_set_block(const p8 key[32], p8 blocked)
{
        link_hwid_entry entries[LINK_HWIDS_MAX];
        positive count = link_hwids_load(entries);
        p8 changed = false;

        for (positive i = 0; i < count; i++)
                if (crypto_same(entries[i].key, (p8 address_to)key, 32))
                {
                        p32 next = blocked ? (entries[i].flags | WATERLINK_PEER_BLOCKED)
                                           : (entries[i].flags & ~WATERLINK_PEER_BLOCKED);
                        if (next != entries[i].flags)
                                entries[i].flags = next, changed = true;
                }
        if (changed)
                link_hwids_save(entries, count);
}

/*      This machine's public address to the machine at the other end, once a
        session, with link public on: what discovery last found (the STUN
        mapping, or the HTTPS trace), at the link port. Test only:
        WATERLINK_PUBLIC_ADDRESS (HOST:PORT) stands for what discovery found,
        so a test on loopback has one; nothing on a machine sets it. */
static fn link_public_post(struct link_session address_to s)
{
        p8 said[16 + 2];
        p8 address[16];
        p16 port = link_port();
        string_address stand_in = file_environment((string_address) "WATERLINK_PUBLIC_ADDRESS");
        p8 known = false;

        s->public_said = true;
        if (!link_public_on())
                return;
        if (stand_in && stand_in[0])
                known = link_parse_place(stand_in, address, address_of port);
        else
        {
                discovery_found found;

                discovery_found_read(address_of found);
                if (found.answered & 1)
                {
                        memory_copy(address, found.mapped[0], 16);
                        known = true;
                }
                else if (found.https == DISCOVERY_HTTPS_ANSWERED)
                {
                        memory_copy(address, found.trace, 16);
                        known = true;
                }
        }
        if (!known || !link_address_unicast(address))
                return;
        memory_copy(said, address, 16);
        network_store_16(said + 16, port);
        (void)link_post(s, LINK_KEY_PUBLIC, WATERLINK_FRAME_DURABLE, 'P', said, sizeof said);
}

/*      A machine's public address, as it told it on its session: kept. A
        session changes the file only so many times (LINK_PUBLICS_MOST), as it
        changes its record's name only so many (LINK_NAMES_MOST): each is the
        places file read, written whole and synced, a machine says its address
        once a session, and one that said another with every frame had the
        listener writing the disk for as long as it cared to. */
#define LINK_PUBLICS_MOST 4

static fn link_public_heard(struct link_session address_to s, p8 address_to payload, positive length)
{
        p16 port;

        if (length != 19 || payload[0] != 'P' || s->publics >= LINK_PUBLICS_MOST)
                return;
        port = network_load_16(payload + 17);
        if (!port || !link_address_unicast(payload + 1) || link_address_relayed(payload + 1))
                return;
        s->publics += link_public_keep(s->peer, payload + 1, port);
}

static fn link_hwid_post(struct link_session address_to s)
{
        p8 hwid[LINK_HWID_BYTES];

        s->hwid_sent = true;
        if (!link_hardware_id(hwid))
                return;
        (void)link_post(s, LINK_KEY_HWID, WATERLINK_FRAME_DURABLE, 'H', hwid, LINK_HWID_BYTES);
}

static bipolar link_peers_lock(void);
static fn link_peers_unlock(bipolar handle);
static p8 link_keep_has(p8 address_to key);

static fn link_hwid_heard(struct link_session address_to s,
                          p8 address_to payload, positive length)
{
        if (s->hwid_heard || length != 1 + LINK_HWID_BYTES || payload[0] != 'H')
                return;
        s->hwid_heard = true;
        p8 address_to hwid = payload + 1;
        bipolar lock = link_peers_lock();
        if (lock < 0)
                return;
        link_hwid_entry entries[LINK_HWIDS_MAX];
        positive count = link_hwids_load(entries);
        link_peers peers;
        p8 peers_ok = link_peers_for_change(address_of peers);
        p8 blocked = false, hwid_changed = false, peers_changed = false;
        p8 owned_by_other = false;
        p32 prev_may = ~(p32)0;
        struct waterlink_peer address_to cur = peers_ok ? link_peer_keyed(address_of peers, s->peer) : null;

        // Check if this hardware ID was previously seen under another key or blocked.
        // Never delete another peer's record based on a self-asserted HWID, and do not
        // bind an HWID already owned by a different key (prevents peer eviction and
        // cross-peer block poisoning).
        for (positive i = 0; i < count; i++)
        {
                if (!crypto_same(entries[i].hwid, hwid, LINK_HWID_BYTES))
                        continue;
                if (entries[i].flags & WATERLINK_PEER_BLOCKED)
                        blocked = true;
                if (!crypto_same(entries[i].key, s->peer, 32))
                {
                        owned_by_other = true;
                        if (peers_ok)
                        {
                                struct waterlink_peer address_to old = link_peer_keyed(address_of peers, entries[i].key);
                                if (old)
                                {
                                        if ((old->flags & WATERLINK_PEER_BLOCKED) || !old->may)
                                                blocked = true;
                                        prev_may &= old->may;
                                }
                        }
                }
        }
        if (cur)
        {
                if (blocked)
                {
                        if (cur->may || !(cur->flags & WATERLINK_PEER_BLOCKED))
                                cur->may = 0, cur->flags |= WATERLINK_PEER_BLOCKED, peers_changed = true;
                        s->finished = true;
                }
                else if (prev_may != ~(p32)0 && (cur->may & prev_may) != cur->may)
                        cur->may &= prev_may, peers_changed = true;
        }
        // Upsert (s->peer, hwid) entry in link.hwids only if not already claimed by another peer.
        if (!owned_by_other)
        {
                positive found = count;
                for (positive i = 0; i < count; i++)
                        if (crypto_same(entries[i].key, s->peer, 32))
                        {
                                found = i;
                                break;
                        }
                if (found < count)
                {
                        if (!crypto_same(entries[found].hwid, hwid, LINK_HWID_BYTES))
                                memory_copy(entries[found].hwid, hwid, LINK_HWID_BYTES), hwid_changed = true;
                        if (blocked && !(entries[found].flags & WATERLINK_PEER_BLOCKED))
                                entries[found].flags |= WATERLINK_PEER_BLOCKED, hwid_changed = true;
                }
                else if (count < LINK_HWIDS_MAX)
                {
                        memory_copy(entries[count].key, s->peer, 32);
                        memory_copy(entries[count].hwid, hwid, LINK_HWID_BYTES);
                        entries[count].flags = blocked ? WATERLINK_PEER_BLOCKED : 0;
                        count++, hwid_changed = true;
                }
        }
        if (hwid_changed)
                link_hwids_save(entries, count);
        if (peers_changed && peers_ok)
                (void)link_peers_save(address_of peers);
        link_peers_unlock(lock);
}

static fn link_name_heard(struct link_session address_to s,
                         p8 address_to payload, positive length);

/*
        A frame arrives, at either end. The key says which stream or which
        question; the payload's first byte says what it is.
*/
static p8 link_fs_client_take(struct link_session address_to s,
                              p8 address_to payload, positive length);

static p8 link_hear(address_any context, struct waterlink_frame address_to head,
                      p8 address_to payload)
{
        struct link_session address_to s = (struct link_session address_to)context;
        positive length = head->length;

        if (!length)
                return true;
        if (s->app && head->key >= LINK_KEY_APP_UP && head->key <= LINK_KEY_APP_LAST)
                return link_app_hear(s, head->key, payload, length);
        if (s->kind == LINK_KIND_FS)
        {
                if (link_self.server && head->key == LINK_KEY_INPUT)
                        return link_fs_server_take(s, payload, length);
                if (!link_self.server && head->key == LINK_KEY_OUTPUT)
                        return link_fs_client_take(s, payload, length);
        }
        if (s->pad && head->key >= LINK_KEY_PAD && head->key <= LINK_KEY_PAD_CLOCK)
        {
                link_pad_hear(s, head->key, payload, length);
                return true;
        }
        if (link_self.server && head->key >= LINK_KEY_CAST_CONTROL && head->key <= LINK_KEY_CAST_SPEAKERS)
        {
                link_cast_hear(s, head->key, payload, length);
                return true;
        }
        for (positive at = 0; at < 2; at++)
                if (s->writes[at].key == head->key)
                        return link_stream_take(s, s->writes + at, payload,
                                                length);

        switch (head->key)
        {
        case LINK_KEY_REQUEST:
                if (link_self.server)
                        link_request_frame(s, payload, length);
                break;
        case LINK_KEY_ANSWER:
                if (link_self.server)
                        break;
                //      A pad's yes says the node the far side made it as.
                if ((payload[0] == 'O' && length != 1 &&
                     !(length == 5 && s->kind == LINK_KIND_PULL) &&
                     !(s->kind == LINK_KIND_PAD && length <= 16)) ||
                    (payload[0] != 'O' && payload[0] != 'N'))
                        break;
                if (payload[0] == 'O' && s->kind == LINK_KIND_PAD && s->pad)
                        link_pad_answered(s->pad, payload + 1, length - 1);
                s->answered = true;
                //      The far file's mode, to the bits a file's own owner
                //      sets: nothing a far machine says makes a file here
                //      one that runs as somebody.
                if (payload[0] == 'O' && length == 5)
                {
                        memory_copy(address_of s->mode, payload + 1, 4);
                        s->mode &= 0777;
                }
                if (payload[0] == 'N')
                {
                        positive keep = length - 1 < sizeof s->refusal - 1
                                                ? length - 1
                                                : sizeof s->refusal - 1;

                        //      Printed to a terminal: printable bytes only.
                        for (positive at = 0; at < keep; at++)
                                s->refusal[at] = byte_is_printable(payload[1 + at])
                                                         ? payload[1 + at]
                                                         : '?';
                        s->refusal[keep] = 0;
                        s->refused = true;
                }
                break;
        case LINK_KEY_SIZE:
                if (length == 5 && payload[0] == 'W' && s->terminal >= 0)
                {
                        winsize size = link_size_unpack(payload + 1);

                        system_control(s->terminal, TIOCSWINSZ,
                                       address_of size);
                }
                break;
        case LINK_KEY_NAME:
                link_name_heard(s, payload, length);
                break;
        case LINK_KEY_HWID:
                link_hwid_heard(s, payload, length);
                break;
        case LINK_KEY_PUBLIC:
                link_public_heard(s, payload, length);
                break;
        case LINK_KEY_SIGNAL:
                if (length == 2 && payload[0] == 'K' && s->pid > 0 &&
                    !s->exited &&
                    (payload[1] == 1 || payload[1] == 2 || payload[1] == 3 ||
                     payload[1] == 9 || payload[1] == 15))
#if defined(MACOS)
                        (void)kill((pid_t)-s->pid, (int)payload[1]);
#else
                        (void)system_call_2(syscall(kill), (positive)-s->pid,
                                            payload[1]);
#endif
                break;
        default:
                break;
        }
        return true;
}

/*
        The session's streams, moved: what may be read is read and posted,
        what the far side sent and a descriptor would not take is offered
        again, and at the machine's end the command's end is noticed and
        said, after everything it wrote.
*/
static fn link_session_streams(struct link_session address_to s, p64 now)
{
        for (positive at = 0; at < 2; at++)
                if (s->writes[at].fd >= 0 && !s->writes[at].quiet &&
                    waterlink_paused(s->link, s->writes[at].key))
                        waterlink_resume(s->link, s->writes[at].key, link_hear,
                                         s);

        for (positive at = 0; at < 2; at++)
                link_stream_read(s, s->reads + at);

        if (s->pad)
                link_pad_turn(s, now);
        link_cast_session_turn(s, now);
        if (s->app)
                link_app_turn(s, now);

        if (link_self.server && s->kind == LINK_KIND_FS && s->fs)
        {
                link_fs_flush_buf(s, LINK_KEY_OUTPUT, address_of s->fs->out);
                if (s->fs->out.len - s->fs->out.pos <= (2u << 20) &&
                    waterlink_paused(s->link, LINK_KEY_INPUT))
                        waterlink_resume(s->link, LINK_KEY_INPUT, link_hear, s);
        }

        if (!link_self.server || s->kind == LINK_KIND_NONE)
                return;

        //      The command's end, once: its status, after everything it said,
        //      asked when the pidfd says it is there.
        if (s->pidfd >= 0 && !s->exited && !s->pid_quiet)
        {
                b32 status;

                if (link_command_ended(s->pidfd, s->pid, address_of status))
                        link_exited(s, status, now);
                else
                        s->pid_quiet = true;
        }

        //      A terminal can stay open behind a command that left something
        //      running in the background; a moment after the command ends, the
        //      session ends with it, as ssh's does. Only a stream that has
        //      said "not now" since the end is let go: what the link has not
        //      yet taken from a pipe is the command's output still, however
        //      long a slow path or a stopped reader keeps it waiting.
        if (s->exited && difference_or_zero(now, s->exited_at) > 300000)
                for (positive at = 0; at < 2; at++)
                        s->reads[at].done |= s->reads[at].quiet;

        if (s->exited && s->reads[0].done && s->reads[1].done && !s->exit_sent &&
            waterlink_room(s->link) >= 2)
        {
                if (s->reads[1].key)
                        (void)link_post(s, LINK_KEY_ERROR,
                                        WATERLINK_FRAME_DURABLE |
                                                WATERLINK_FRAME_LAST,
                                        LINK_END, null, 0);
                s->exit_sent = link_post(s, LINK_KEY_OUTPUT,
                                         WATERLINK_FRAME_DURABLE |
                                                 WATERLINK_FRAME_LAST,
                                         LINK_EXIT,
                                         (p8 address_to)address_of s->status,
                                         4);
        }
}

// What a session waits on: descriptors with something to read or room to take.
static fn link_session_watch(struct link_session address_to s,
                             system_poll_descriptor address_to watch,
                             p8 address_to address_to quiet,
                             positive address_to count)
{
        p8 room = link_room(s) != 0;

        for (positive at = 0; at < 2; at++)
        {
                link_watch(watch, quiet, count, s->reads[at].fd,
                           room && !s->reads[at].done ? SYSTEM_POLL_READ : 0,
                           address_of s->reads[at].quiet);
                link_watch(watch, quiet, count, s->writes[at].fd,
                           waterlink_paused(s->link, s->writes[at].key)
                                   ? SYSTEM_POLL_WRITE
                                   : 0,
                           address_of s->writes[at].quiet);
        }
        link_watch(watch, quiet, count, s->pidfd,
                   s->exited ? 0 : SYSTEM_POLL_READ, address_of s->pid_quiet);
        //      A pad session's pad, as it is read: the sender's while it is
        //      sent, the machine's while it has force feedback to hear.
        if (s->pad && s->pad->begun && (s->pad->sender ? !s->pad->gone : s->pad->forces))
                link_watch(watch, quiet, count, s->pad->fd, SYSTEM_POLL_READ,
                           address_of s->pad->quiet);
        //      A sync's watch of DIR (sync.c).
        if (s->app && s->app->sync)
                link_app_watch(s, watch, quiet, count);
}

/*
        The keeper's table (see link_keep_turn, which dials): the peers it
        keeps, paired by a code or linked while this listener ran, with the
        wait after a dial that failed. It lives in the listener and nowhere
        else, so a restart forgets what it linked and only a code or a session
        makes a peer kept again.
*/
#define LINK_KEEP_TRIES 4
#define LINK_KEEP_FIRST 2000000ull   // the first wait after a dial that failed
#define LINK_KEEP_LAST 300000000ull  // the longest one
#define LINK_KEEP_LOOK 2000000ull    // how often the peers are read

struct link_keep_entry
{
        p8 key[32];
        p8 used;
        p8 linked; // a session came up with it while this listener ran
        p64 next;  // when a dial is next due, in microseconds; 0 for now
        p64 wait;  // the wait after the last dial that failed; 0 for none
};

static struct link_keep_entry link_keep[LINK_PEERS_MAX];
static struct link_session address_to link_keep_dial; // the dial in progress
static p8 link_keep_rekey;                             // ... and it is a rekey
//      The dial's places (link_places_for), how many of them are its direct
//      route, and the route it is on.
static struct link_place link_keep_places[LINK_PLACES_PER_PEER];
#define LINK_KEEP_RELAYS 4
static struct link_place link_keep_relays[LINK_KEEP_RELAYS];
static struct link_place link_keep_public[2];
static positive link_keep_public_count;
static positive link_keep_place_count;
static positive link_keep_direct;
static p8 link_keep_route;
static p64 link_keep_looked;

static struct link_keep_entry address_to link_keep_for(p8 address_to key,
                                                       p8 create)
{
        struct link_keep_entry address_to free_slot = null;

        for (positive at = 0; at < LINK_PEERS_MAX; at++)
        {
                struct link_keep_entry address_to entry = link_keep + at;

                if (entry->used && crypto_same(entry->key, key, 32))
                        return entry;
                if (!entry->used && !free_slot)
                        free_slot = entry;
        }
        if (!create || !free_slot)
                return null;
        memory_zero(free_slot, sizeof(address_to free_slot));
        memory_copy(free_slot->key, key, 32);
        free_slot->used = true;
        return free_slot;
}

/* A session with this peer came up: the peer is linked, and kept. */
static fn link_keep_linked(p8 address_to key)
{
        struct link_keep_entry address_to entry = link_keep_for(key, true);

        if (entry)
                entry->linked = true;
}

/* A greeting from a kept peer: it is dialled now, not when its wait ends. */
static fn link_keep_heard(p8 address_to key)
{
        struct link_keep_entry address_to entry = link_keep_for(key, false);

        if (entry)
                entry->next = 0;
}

/*      What a process made of the listener to read strangers' bytes drops
        before it reads one (discovery_mdns_child): the reader is apart because
        the listener keeps the link's key, and a fork is a copy of the
        listener, the key included. Defined at the end of this file, where
        everything it wipes has been declared. */
static fn link_secrets_forget(void);

#include "nearby.c"
#include "cast.c"

// The handshake, at the machine's end -----------------------------------------

static positive link_stamp_at(p8 address_to key)
{
        positive at;

        for (at = 0; at < link_self.stamps; at++)
                if (crypto_same(link_self.stamp[at].key, key, 32))
                        break;

        return at;
}

/* Peer removal must eventually release its replay slot. The listener may
   outlive `link remove`, so compact stale markers when capacity matters
   rather than letting forgotten peers permanently deny a new identity. */
static fn link_stamps_prune(void)
{
        link_peers peers;
        positive at = 0;

        //      A file that cannot be read is not an empty list: every
        //      marker stays.
        if (link_peers_read(address_of peers) < 0)
                return;
        while (at < link_self.stamps)
        {
                if (link_peer_keyed(address_of peers, link_self.stamp[at].key))
                {
                        at++;
                        continue;
                }
                link_self.stamp[at] = link_self.stamp[--link_self.stamps];
                crypto_forget(link_self.stamp + link_self.stamps,
                              sizeof(link_stamp_entry));
                link_self.stamps_dirty = true;
        }
}

static p8 link_stamp_new(p8 address_to key, p8 address_to stamp)
{
        positive at = link_stamp_at(key);

        if (at < link_self.stamps)
                return waterlink_stamp_newer(stamp, link_self.stamp[at].stamp);
        if (link_self.stamps == LINK_PEERS_MAX)
                link_stamps_prune();
        /* Every paired peer fits in this table. Once it is full, refusing an
           unknown identity preserves every resident peer's replay marker;
           replacing slot zero would let a group member rotate invented
           static keys until an old initiation from that peer became new. */
        return link_self.stamps < LINK_PEERS_MAX;
}

static fn link_stamp_keep(p8 address_to key, p8 address_to stamp)
{
        positive at = link_stamp_at(key);

        if (at == link_self.stamps)
        {
                if (link_self.stamps == LINK_PEERS_MAX)
                        return;
                link_self.stamps++;
        }
        memory_copy(link_self.stamp[at].key, key, 32);
        memory_copy(link_self.stamp[at].stamp, stamp, WATERLINK_STAMP_BYTES);
        link_self.stamps_dirty = true;
}

static fn link_sessions_granted(p64 now);

static p8 link_server_initiation(p8 address_to datagram, positive length,
                                 p8 address_to address, p16 port, p64 now)
{
        struct waterlink_noise noise;
        struct waterlink_identity address_to me = address_of link_self.me;
        p8 address_to psk = null;
        positive group = 0;
        p8 who[32];
        p8 hello[WATERLINK_HELLO_BYTES];
        p8 ephemeral[32];
        p8 answer[WATERLINK_DATAGRAM];
        p8 send[16], receive[16];
        link_peers peers;
        struct waterlink_peer address_to peer;
        struct link_session address_to s = null;
        positive of_peer = 0;
        p64 conversation;
        p32 theirs;
        p32 ours;
        bipolar admitted;
        p8 ok = false;

        //      To this machine's key, or a member's greeting to a group's.
        if (!waterlink_gate_passes(me, datagram, length))
        {
                while (group < link_nearby.groups.count &&
                       !waterlink_gate_passes(
                               address_of link_nearby.keys[group].identity,
                               datagram, length))
                        group++;
                if (group == link_nearby.groups.count)
                {
                        link_drop(LINK_DROP_GATE, address, port);
                        return false;
                }
                me = address_of link_nearby.keys[group].identity;
                psk = link_nearby.keys[group].psk;
        }
        /*      The cookies' secret, made again once it is two minutes old;
                under load an initiation without a good mac2 for where it
                came from is answered with its cookie and goes no further. A
                group's greeter asks nothing again, so under load greetings
                wait for the load to pass. */
        if (!waterlink_cookie_fresh(address_of link_self.admission, now) &&
            system_random_fill(link_self.admission.secret, 32, 0) >= 0)
                link_self.admission.secret_made = now ? now : 1;
        admitted = waterlink_admit(address_of link_self.admission, datagram,
                                   address, port, now);
        if (admitted < 0 && system_random_fill(ephemeral, 24, 0) >= 0)
        {
                waterlink_cookie_reply(me, address_of link_self.admission,
                                       datagram, address, port, ephemeral,
                                       answer);
                (void)link_send_to(answer, WATERLINK_COOKIE_DATAGRAM, address,
                                   port);
                //      Kept, and nothing proved: a stream it came on is a
                //      stranger's still (link_tcp_heard).
                link_tcp_self.cookied = true;
                ok = true;
        }
        if (admitted <= 0)
        {
                link_drop(LINK_DROP_LOAD, address, port);
                goto forget;
        }
        if (!waterlink_accept(address_of noise, me, psk, datagram, who, hello))
        {
                link_drop(LINK_DROP_PROOF, address, port);
                goto forget;
        }
        /*      A greeting proves its sender holds the group's secret and
                nothing about the static key it names: every member holds the
                group's own static secret, so the ss it carries is any
                member's to make for any key. So the key is a claim, and a
                claim never writes the replay marker of the machine it names
                -- dated 2100 under a code, which no clock holds to, it would
                refuse every initiation that machine makes until the listener
                starts again. A greeting played back is the record's seen
                (link_pair_keep); the marker is the sessions'. */
        if (psk)
        {
                if (!link_stamp_new(who, hello))
                        link_drop(LINK_DROP_REPLAY, address, port);
                else if (link_pair_greeted(group, who, hello, address, port, now))
                {
                        link_self.state.drops.greeted++;
                        link_self.state_dirty = true;
                        ok = true;
                }
                //      link_pair_greeted counted why it did not keep it.
                goto forget;
        }

        link_peers_load(address_of peers);
        peer = link_peer_keyed(address_of peers, who);
        memory_copy(address_of conversation, hello + WATERLINK_STAMP_BYTES, 8);
        memory_copy(address_of theirs, hello + WATERLINK_STAMP_BYTES + 8, 4);
        /*      Proof of a key no longer paired or blocked: what it has open
                ends now, before a datagram queued behind this one can use its
                keys. */
        if (!peer || (peer->flags & WATERLINK_PEER_SHUT))
        {
                link_drop(peer ? LINK_DROP_SHUT : LINK_DROP_UNKNOWN_KEY, address, port);
                link_self.granted = 0;
                link_sessions_granted(now);
                goto forget;
        }
        /* Zero is not a session index: link_index_new deliberately never
           issues it, and no carried reply can find it. Refuse it before it
           can reserve a session or consume the peer's replay stamp. */
        if (!link_stamp_new(who, hello) || !theirs)
        {
                link_drop(LINK_DROP_REPLAY, address, port);
                goto forget;
        }

        for (positive at = 0; at < link_self.sessions; at++)
        {
                struct link_session address_to look = link_self.session + at;

                if (!look->used || !crypto_same(look->peer, who, 32))
                        continue;
                of_peer++;
                if (look->conversation == conversation)
                        s = look;
        }

        /* Make the whole answer before reserving a session: an entropy
           outage or a refused DH must not leave initiations holding slots
           of the session table that are never keyed. */
        ours = link_index_new();
        if (!ours || system_random_fill(ephemeral, 32, 0) < 0 ||
            !waterlink_respond(address_of noise, ephemeral, theirs, ours,
                               answer))
                goto forget;

        if (!s)
        {
                if (of_peer < link_self.sessions_most / 2)
                        s = link_session_free();
                if (!s || !link_session_open(s))
                {
                        link_drop(LINK_DROP_FULL, address, port);
                        goto forget;
                }
                memory_copy(s->peer, who, 32);
                memory_copy(s->name, peer->name, WATERLINK_NAME_MAX);
                s->conversation = conversation;
                s->route = LINK_ROUTE_DIRECT;
        }

        /* Only a handshake that can actually become a session spends its
           replay stamp. An entropy outage or a full session table must not
           turn a client's retransmission into a replay and strand it until
           it creates a new initiation. */
        link_stamp_keep(who, hello);

        waterlink_split(address_of noise, false, send, receive);

        //      A session keyed again sends under the old keys until the
        //      initiator has shown it holds the new ones.
        if (s->now.live)
                link_keys_install(address_of s->next, send, receive, ours,
                                  theirs);
        else
                link_keys_install(address_of s->now, send, receive, ours,
                                  theirs);
        crypto_forget(send, sizeof send);
        crypto_forget(receive, sizeof receive);

        //      A place not heard from before is kept for the peer's fallbacks;
        //      a rekey from the place it is at is not. Never learn an ephemeral
        //      client source port as a peer's listening port (would evict 22348).
        if (memory_compare(s->address, address, 16) || s->port != port)
        {
                p16 learn_port = port == link_port() ? port : (link_port_listens(peer->port) ? peer->port : link_port());

                s->moved = true;
                link_place_learn(who, address, learn_port);
        }
        memory_copy(s->address, address, 16);
        s->port = port;
        s->heard = now;
        link_keep_linked(who);
        (void)link_send_to(answer, WATERLINK_DATAGRAM, address, port);
        link_self.state.drops.opened++;
        link_self.state_dirty = true;
        ok = true;
forget:
        crypto_forget(address_of noise, sizeof noise);
        crypto_forget(ephemeral, sizeof ephemeral);
        return ok;
}

// Receiving, at either end ----------------------------------------------------

static struct link_keys address_to link_keys_for(p32 index,
                                                 struct link_session address_to address_to found)
{
        for (positive at = 0; at < link_self.sessions; at++)
        {
                struct link_session address_to s = link_self.session + at;

                if (!s->used || s->finished)
                        continue;
                address_to found = s;
                if (s->now.live && s->now.ours == index)
                        return address_of s->now;
                if (s->next.live && s->next.ours == index)
                        return address_of s->next;
                if (s->before.live && s->before.ours == index)
                        return address_of s->before;
        }
        return null;
}

static fn link_session_end(struct link_session address_to s, p8 tell)
{
        if (tell && s->now.live)
        {
                link_session_say(s, WATERLINK_KIND_CLOSE);
                link_session_say(s, WATERLINK_KIND_CLOSE);
        }
        s->finished = true;
}

/*
        One sealed datagram at either end: the index finds the session and the
        keys, the tag and the replay window decide whether it counts, and only
        then does it move the session -- to the address it came from, which is
        all roaming is, and to the keys it proved, which is how a rekey is
        confirmed.
*/
static fn link_note_seen(struct link_session address_to s, p64 wall);

/*      This machine's clock in seconds, for when a peer was last seen: read
        again once the link's own clock has moved a second, and not for every
        datagram, which it was, a system call each. */
static p64 link_wall(p64 now)
{
        if (!link_self.wall_read || difference_or_zero(now, link_self.wall_read) >= 1000000)
        {
                link_self.wall = system_clock_ns(0) / 1000000000ull;
                link_self.wall_read = now;
        }
        return link_self.wall;
}

static p8 link_carried(p8 address_to datagram, positive length,
                         p8 address_to address, p16 port, p64 now,
                         waterlink_sink sink)
{
        struct waterlink_datagram head;
        struct link_session address_to s = null;
        struct link_keys address_to keys;
        struct waterlink_part parts[WATERLINK_PARTS];
        bipolar count = 0;
        p8 moved;

        //      The header is read before the tag is, so a datagram too short
        //      to be one is refused before that read, whoever calls.
        if (length < 48 || length > WATERLINK_DATAGRAM || length % 16)
                return false;
        memory_copy(address_of head, datagram, 16);
        keys = link_keys_for(head.receiver, address_of s);
        if (!keys)
                return false;
        if (link_bench_timing)
        {
                p64 began = link_clock_ns();
                p8 opened = waterlink_open(address_of keys->receive, datagram, length);

                link_bench_open_ns += link_clock_ns() - began;
                link_bench_opened++;
                if (!opened)
                        return false;
        }
        else if (!waterlink_open(address_of keys->receive, datagram, length))
                return false;
        //      The body is plaintext from here, and it is forgotten however this
        //      datagram ends. link_inbound is the receive buffer the next datagram
        //      overwrites, and it is wiped only at teardown, so a refused or a
        //      heard datagram would otherwise keep its frames there until then.
        scope_exit(crypto_forget(datagram + 16, length - 32));

        //      A tag says who sent a datagram, not that it is one: its kind
        //      and its whole body are judged before its counter is spent or
        //      its source believed. A close carries nothing.
        if (head.kind == WATERLINK_KIND_CARRY)
                count = waterlink_judge(datagram + 16, length - 32, parts);
        else if (head.kind != WATERLINK_KIND_CLOSE ||
                 memory_span_byte(datagram + 16, 0, length - 32) != length - 32)
                return false;
        if (count < 0)
                return false;

        /*      The received counter is the peer's use of this receiving key.
                Our sending counter can remain small while a one-way peer
                exhausts the AEAD message limit, so it cannot enforce the
                receiving half's nonce budget. */
        if (waterlink_session_spent(difference_or_zero(now, keys->made), head.counter) ||
            (keys == address_of s->before &&
             difference_or_zero(now, s->now.made) > LINK_GRACE) ||
            !waterlink_replay_new(address_of keys->replay, head.counter))
                return false;

        if (keys == address_of s->next)
        {
                s->before = s->now;
                s->now = s->next;
                crypto_forget(address_of s->next, sizeof s->next);
        }

        moved = !link_self.heard_modem &&
                (memory_compare(s->address, address, 16) || s->port != port);
        link_self.state_dirty |= moved;
        if (!link_self.heard_modem)
        {
                //      A session the far end opened is heard from whatever
                //      port it sends from, a command's own for a command:
                //      the place is kept at the link port, not at that.
                if (moved)
                        link_place_learn(s->peer, address,
                                         link_self.server && !s->dialed && !link_port_listens(port)
                                                 ? link_port()
                                                 : port);
                memory_copy(s->address, address, 16);
                s->port = port;
        }
        //      A roam: the peer answers from somewhere new, and its record
        //      is told where, so the next attempt starts there.
        s->moved |= moved;
        s->heard = now;
        s->rx_packets++;
        s->rx_bytes += length;
        //      Seen, to the second and from where: once a second a session,
        //      or when it moves, and not every datagram -- a walk of every
        //      peer seen, 180 ticks a datagram with 64 of them.
        if (link_self.server && (s->noted != link_wall(now) || moved))
        {
                s->noted = link_self.wall;
                link_note_seen(s, s->noted);
                link_self.state_dirty = true;
        }

        if (head.kind == WATERLINK_KIND_CLOSE)
        {
                s->finished = true;
                return true;
        }

        waterlink_apply(s->link, datagram + 16, parts, (positive)count, now,
                        sink, s);
        //      A hold-back half taken is doubled before the next datagram
        //      of the run can find it full.
        if (waterlink_held_wanted(s->link))
                link_grow(s->link);
        return true;
}

/*
        What came, a run at a time, into link_inbound. The socket coalesces
        (UDP_GRO) datagrams from one sender that are all one size but the
        last -- what the far side sent as segments -- and says that size, so
        a run of fifty four is one read where it was fifty four. Two runs are
        asked for in one call (recvmmsg), and a call that brings back one has
        found the socket empty: a keystroke's datagram is one call, not a
        second to hear "not now". Answers how many runs, or the error.
*/
typedef struct
{
        socket_message message;
        b32 length;
        b32 padding;
} link_received;

typedef struct
{
        p8 address[16];
        p16 port;
        positive length; // the run's bytes
        positive size;   // each datagram's, the last perhaps shorter
} link_run;

static p8 link_inbound[2][65536];

static bipolar link_receive(link_run address_to run)
{
        socket_address_internet6 from[2];
        socket_iovec part[2];
        p64 control[2][4];
        link_received got[2];
        bipolar count;

        memory_zero(got, sizeof got);
        for (positive at = 0; at < 2; at++)
        {
                part[at] = (socket_iovec){link_inbound[at], sizeof link_inbound[at]};
                got[at].message.name = from + at;
                got[at].message.name_length = sizeof from[at];
                got[at].message.parts = part + at;
                got[at].message.part_count = 1;
                got[at].message.control = control[at];
                got[at].message.control_length = sizeof control[at];
        }
#ifdef MACOS
        //      Darwin has no recvmmsg, so the two runs are two recvfroms, and
        //      the second is asked for only when the first came. UDP_GRO is
        //      Linux's, so a Darwin run is always one datagram.
        count = 0;
        for (positive at = 0; at < 2; at++)
        {
                b32 fromlen = sizeof from[at];
                bipolar bytes = socket_receive((b32)link_self.socket, link_inbound[at],
                                               sizeof link_inbound[at], MSG_DONTWAIT,
                                               address_of from[at], address_of fromlen);

                if (bytes < 0)
                {
                        if (!at)
                                count = bytes;
                        break;
                }
                got[at].length = (b32)bytes;
                got[at].message.control_length = 0;
                count = (bipolar)(at + 1);
        }
#else
        count = system_call_5(syscall(recvmmsg), (positive)link_self.socket,
                              (positive)got, 2, MSG_DONTWAIT, 0);
#endif

        for (bipolar at = 0; at < count; at++)
        {
                b32 segment = socket_control_int((p8 address_to)control[at],
                                               got[at].message.control_length,
                                               sizeof control[at], SOL_UDP,
                                               UDP_GRO);

                run[at].length = got[at].length;
                run[at].size = segment > 0 && (positive)segment < run[at].length
                                       ? (positive)segment
                                       : run[at].length;

                //      A source that is no address is not a place to answer or
                //      to count against: the run is dropped, and nothing of
                //      the run's stack is read as one.
                if (!link_address_from_sockaddr(from + at, run[at].address,
                                                address_of run[at].port))
                        run[at].length = 0;
        }
        return count;
}

// The state file, for `moonwater link` -----------------------------------------

static fn link_note_seen(struct link_session address_to s, p64 wall)
{
        link_state address_to state = address_of link_self.state;
        positive at;

        for (at = 0; at < state->seen_count; at++)
                if (crypto_same(state->seen[at].key, s->peer, 32))
                        break;
        if (at == state->seen_count)
        {
                if (state->seen_count == LINK_PEERS_MAX)
                        return;
                state->seen_count++;
                state->seen[at].changed = 0;
                memory_zero(state->seen[at].was, sizeof state->seen[at].was);
                state->seen[at].was_port = 0;
        }
        else if (!link_place_same(state->seen[at].address, state->seen[at].port,
                                  s->address, s->port))
        {
                //      Heard from elsewhere than last noted: the address
                //      changed at this second, and the old one is kept.
                memory_copy(state->seen[at].was, state->seen[at].address, 16);
                state->seen[at].was_port = state->seen[at].port;
                state->seen[at].changed = wall;
        }
        memory_copy(state->seen[at].key, s->peer, 32);
        memory_copy(state->seen[at].address, s->address, 16);
        state->seen[at].port = s->port;
        state->seen[at].seen = wall;
}

//      Never more than once a fifth of a second, and only when it changed.
static p8 link_relay_where(const p8 address_to stand_in, p8 address_to address, p16 address_to port);

static fn link_state_write(p64 now)
{
        link_state address_to state = address_of link_self.state;
        link_peers peers;

        if (!link_self.state_dirty ||
            difference_or_zero(now, link_self.state_written) < 200000)
                return;
        link_self.state_dirty = false;
        link_self.state_written = now;

        //      A session is shown under the name the file has for its key now:
        //      a machine renamed since the session opened -- by this listener,
        //      or by a command that talked to it -- is not shown under the name
        //      it had, which `moonwater link` would not find a record for.
        link_peers_load(address_of peers);
        memory_zero(state->open, link_self.sessions * sizeof state->open[0]);
        state->open_count = 0;
        for (positive at = 0; at < link_self.sessions; at++)
        {
                struct link_session address_to s = link_self.session + at;
                link_open_entry address_to open = state->open + state->open_count;
                struct waterlink_peer address_to peer;

                if (!s->used || !s->now.live)
                        continue;
                peer = link_peer_keyed(address_of peers, s->peer);
                memory_copy(open->key, s->peer, 32);
                memory_copy(open->name,
                            peer ? (address_any)peer->name : (address_any)s->name,
                            WATERLINK_NAME_MAX);
                open->kind = s->kind;
                memory_copy(open->address, s->address, 16);
                open->port = s->port;
                open->seconds = difference_or_zero(now, s->opened) / 1000000;
                open->rtt = s->link->smoothed;
                open->tx_packets = s->tx_packets;
                open->rx_packets = s->rx_packets;
                open->tx_bytes = s->tx_bytes;
                open->rx_bytes = s->rx_bytes;
                string_copy_bounded((string_address)open->carrier,
                                    link_tcp_carrier_word(s->address, s->port),
                                    sizeof open->carrier);
                open->route = s->route ? s->route : LINK_ROUTE_DIRECT;
                memory_copy(open->via, s->via, WATERLINK_NAME_MAX);
                //      Through a relay, the place is the relay's.
                if (link_address_relayed(s->address))
                {
                        open->route = LINK_ROUTE_RELAY;
                        (void)link_relay_where(s->address, open->address, address_of open->port);
                }
                state->open_count++;
        }
        //      The head and the records, in one file written whole.
        {
                positive bytes = LINK_STATE_HEAD + state->open_count * sizeof state->open[0];
                p8 address_to whole = (p8 address_to)link_map(bytes);

                if (whole)
                {
                        memory_copy(whole, state, LINK_STATE_HEAD);
                        memory_copy(whole + LINK_STATE_HEAD, state->open, bytes - LINK_STATE_HEAD);
                        (void)link_file_replace(LINK_STATE_PATH, whole, bytes, false);
                        system_call_2(syscall(munmap), (positive)whole, bytes);
                }
        }
        link_pads_write();
}

/*
        The replay markers outlive the listener. In memory only, a restart
        forgot every peer's newest stamp, and an initiation recorded off the
        wire before it was new again: it held a session slot for LINK_DEAD
        and drew an answer. So the table is kept in /root/link.stamps and
        read back when the listener starts, written once a turn in which a
        stamp moved -- after the turn's answers went, so an initiation's
        answer does not wait on it. Without fsync: about ten microseconds a
        write on the NVMe ext4 this was measured on, where rewriting the
        peers file with its fsync, the other place a marker could live, took
        600 to 720 and stalled every session with it; a stamp lost to a
        power cut is the restart case again, for that one peer.
*/
static fn link_stamps_save(void)
{
        if (!link_self.stamps_dirty)
                return;
        //      Clean only once written: a write that failed is made again the next turn, not when a stamp next moves.
        if (link_file_replace(LINK_STAMPS_PATH, link_self.stamp,
                              link_self.stamps * sizeof(link_stamp_entry),
                              false) >= 0)
                link_self.stamps_dirty = false;
}

/*      A stamp is the peer's own clock. One dated past a day ahead of this
        machine's -- a peer that booted with its clock in 2099, before NTP
        -- would lock it out for good once its clock was put right, where a
        restart used to forget it; so such a marker is not read back. A
        replay was recorded in the past and is still refused; a machine
        whose own clock is behind at start forgets markers, as before. */
#define LINK_STAMP_AHEAD 86400

static fn link_stamps_load(void)
{
        positive got = 0;
        p64 wall = system_clock_ns(0) / 1000000000ull + (1ull << 62) +
                   LINK_STAMP_AHEAD;

        (void)link_read_private_records(LINK_STAMPS_PATH,
                                        (p8 address_to)link_self.stamp,
                                        sizeof link_self.stamp,
                                        sizeof(link_stamp_entry),
                                        address_of got);
        link_self.stamps = 0;
        for (positive at = 0; at < got / sizeof(link_stamp_entry); at++)
        {
                p8 address_to stamp = link_self.stamp[at].stamp;
                p64 seconds = network_load_64(stamp);

                if (seconds <= wall)
                        link_self.stamp[link_self.stamps++] =
                                link_self.stamp[at];
        }
        link_self.stamps_dirty = link_self.stamps != got / sizeof(link_stamp_entry);
}


// The listener ------------------------------------------------------------------

/*      A datagram socket that does not wait and is not inherited across an
        exec. Linux says both in the type it asks for. Darwin's socket() takes
        no flags (it has no SOCK_NONBLOCK or SOCK_CLOEXEC), so there it is a
        plain socket and two fcntl calls, and a socket they fail on is closed
        and its error returned, not used blocking. */
static bipolar link_datagram_socket(b32 family)
{
#if defined(MACOS)
        bipolar handle = socket_new(family, SOCK_DGRAM, 0);

        if (handle >= 0 && (fcntl((int)handle, F_SETFD, FD_CLOEXEC) < 0 ||
                            fcntl((int)handle, F_SETFL, O_NONBLOCK) < 0))
        {
                bipolar error = -(bipolar)errno;

                socket_close((b32)handle);
                return error;
        }
        return handle;
#else
        return socket_new(family, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
#endif
}

static bipolar link_socket_open(p16 port, p8 any)
{
        p8 anywhere[16] = {0};
        b32 zero = 0;
        b32 one = 1;
        socket_address_internet6 self;
        bipolar handle = link_datagram_socket(AF_INET6);

        link_self.v4 = handle < 0;
        if (link_self.v4)
                handle = link_datagram_socket(AF_INET);
        if (handle < 0)
                return handle;
        if (!link_self.v4)
                (void)socket_option_set((b32)handle, SOL_IPV6, IPV6_V6ONLY,
                                        address_of zero, sizeof zero);
        link_self.socket_room = 0;
        link_socket_room(handle, 4u << 20); // a fresh socket starts at 4 MiB
        (void)socket_option_set((b32)handle, SOL_UDP, UDP_GRO, address_of one,
                                sizeof one); // link_receive reads what it makes
        if (any && socket_bind((b32)handle, address_of self,
                               link_destination(address_of self, anywhere,
                                                port)) < 0)
        {
                socket_close((b32)handle);
                return -EADDRINUSE;
        }
        return handle;
}

/*      Only a client's window size is a signal it reads (28, SIGWINCH). Anywhere
        else a resize is no reason to stop: a terminal's `link serve` or
        `link pair` was ended by it, and SIGWINCH's own default is to be
        ignored, which is what it is left to be. */
#if defined(MACOS)
/*      Darwin has no signalfd, so the signals are caught instead: a handler
        writes the number of the signal into a pipe, and the pipe's read end is
        what the wait watches, as the signalfd was. Each is a handler, not a
        blocked signal, so that a command which execs has the defaults back.
        Both ends are nonblocking: a read finds nothing, and a handler never
        waits on a full pipe. The pipe lasts until link_signals_close. */
static int link_signal_pipe_read = -1;
static volatile int link_signal_pipe_write = -1;

static void link_signal_note(int number)
{
        unsigned char byte = (unsigned char)number;

        if (link_signal_pipe_write >= 0)
                (void)write(link_signal_pipe_write, address_of byte, 1);
}

static fn link_signal_catch(int number)
{
        struct sigaction action;

        memory_zero(address_of action, sizeof action);
        action.sa_handler = link_signal_note;
        sigemptyset(address_of action.sa_mask);
        action.sa_flags = SA_RESTART;
        (void)sigaction(number, address_of action, null);
}

//      The signals the pipe catches, and the dispositions the process had for
//      them before the first pair caught them: the close puts each back, as it
//      was, so a command run in-process leaves the host's own handlers.
static const int link_signal_set[6] = {SIGHUP, SIGINT, SIGTERM, SIGCHLD, SIGPIPE, SIGWINCH};
static struct sigaction link_signal_before[6];
static int link_signal_saved;

static bipolar link_signals_open(p8 resize)
{
        int ends[2];

        if (!link_signal_saved)
        {
                for (int at = 0; at < 6; at++)
                        (void)sigaction(link_signal_set[at], null, address_of link_signal_before[at]);
                link_signal_saved = 1;
        }
        if (link_signal_pipe_read < 0)
        {
                if (pipe(ends) < 0)
                        return -1;
                (void)fcntl(ends[0], F_SETFL, O_NONBLOCK);
                (void)fcntl(ends[1], F_SETFL, O_NONBLOCK);
                (void)fcntl(ends[0], F_SETFD, FD_CLOEXEC);
                (void)fcntl(ends[1], F_SETFD, FD_CLOEXEC);
                link_signal_pipe_read = ends[0];
                link_signal_pipe_write = ends[1];
        }
        //      The same set the signalfd took on Linux: the hangup, the
        //      interrupt and the terminate, the child's end (read and dropped),
        //      and a broken pipe, which is a write that failed, not a death.
        link_signal_catch(SIGHUP);
        link_signal_catch(SIGINT);
        link_signal_catch(SIGTERM);
        link_signal_catch(SIGCHLD);
        link_signal_catch(SIGPIPE);
        if (resize)
                link_signal_catch(SIGWINCH);
        return link_signal_pipe_read;
}

static fn link_signals_close(bipolar handle)
{
        int reader = link_signal_pipe_read;
        int writer = link_signal_pipe_write;

        if (handle < 0 || reader < 0 || handle != reader)
                return;
        //      The writer goes first, so a handler that runs now writes nothing;
        //      then the dispositions the process had go back, and the pipe.
        link_signal_pipe_write = -1;
        link_signal_pipe_read = -1;
        for (int at = 0; at < 6 && link_signal_saved; at++)
                (void)sigaction(link_signal_set[at], address_of link_signal_before[at], null);
        link_signal_saved = 0;
        system_close(reader);
        if (writer >= 0)
                system_close(writer);
}

static fn link_signals_take(bipolar handle, b32 address_to last)
{
        p8 information[128];
        bipolar got;

        //      One byte a signal, so a read of 128 is 128 of them, and it is
        //      read again while it is full.
        do
        {
                got = system_read_once(handle, information, sizeof information);
                for (positive at = 0; got > 0 && at < (positive)got; at++)
                        if (information[at] != SIGCHLD && information[at] != SIGPIPE)
                                address_to last = (b32)information[at];
        } while (got == (bipolar)sizeof information);
}
#else
//      The mask the process had before the first pair blocked its signals, and
//      how many pairs are open: the last close puts that mask back, so a
//      pair that ends (a command run in-process) leaves nothing blocked and a
//      SIGINT after it is delivered, not queued.
static positive link_signals_mask_before;
static positive link_signals_open_count;

static bipolar link_signals_open(p8 resize)
{
        positive blocked = 1ul << (1 - 1) | 1ul << (2 - 1) | 1ul << (15 - 1) |
                           1ul << (17 - 1) | 1ul << (13 - 1) |
                           (resize ? 1ul << (28 - 1) : 0);
        bipolar handle;

        if (link_signals_open_count)
                (void)system_signal_mask(0, address_of blocked, null, 8);
        else
                (void)system_signal_mask(0, address_of blocked,
                                         address_of link_signals_mask_before, 8);
        handle = system_call_4(syscall(signalfd4), (positive)(bipolar)-1,
                               (positive)address_of blocked, 8,
                               O_CLOEXEC | O_NONBLOCK);
        if (handle >= 0)
                link_signals_open_count++;
        else if (!link_signals_open_count)
                (void)system_signal_mask(2, address_of link_signals_mask_before,
                                         null, 8);
        return handle;
}

static fn link_signals_close(bipolar handle)
{
        if (handle < 0)
                return;
        system_close(handle);
        if (link_signals_open_count && --link_signals_open_count == 0)
                (void)system_signal_mask(2, address_of link_signals_mask_before,
                                         null, 8);
}

static fn link_signals_take(bipolar handle, b32 address_to last)
{
        p8 information[128];

        while (system_read_once(handle, information, sizeof information) ==
               sizeof information)
        {
                p32 signal;

                memory_copy(address_of signal, information, 4);
                if (signal != 17 && signal != 13)
                        address_to last = (b32)signal;
        }
}
#endif

/*
        The loop both ends run, in three parts: a turn of every session --
        its streams, its sends, its timers, and at the machine the end of
        the ones that are over -- then a wait on everything any of them
        waits on, then every datagram that came.
*/
/*      Grants as they are now for what is open, too: once a second a session
        whose peer was forgotten, or whose command's grant was taken back, is
        ended, where it went on across every rekey. */
static fn link_sessions_granted(p64 now)
{
        link_peers peers;
        positive first = 0;
        p32 policy;

        if (difference_or_zero(now, link_self.granted) < 1000000)
                return;
        /* An idle listener has no grants to revoke. Keep the old refresh
           time so its first active session need not wait for an idle tick. */
        while (first < link_self.sessions &&
               (!link_self.session[first].used ||
                link_self.session[first].finished))
                first++;
        if (first == link_self.sessions)
                return;
        link_self.granted = now;
        link_peers_load(address_of peers);
        policy = link_policy_load(); // once a look, as the peers file is: it was read again for every session
        for (positive at = first; at < link_self.sessions; at++)
        {
                struct link_session address_to s = link_self.session + at;
                if (!s->used || s->finished)
                        continue;
                struct waterlink_peer address_to peer =
                        link_peer_keyed(address_of peers, s->peer);
                positive need = link_grant_asked(link_kind_asks[s->kind]);

                if (!peer || (peer->flags & WATERLINK_PEER_SHUT) ||
                    (need < array_count(link_grants) &&
                     !((peer->may & policy) & link_grants[need].bit)))
                        link_session_end(s, true);
        }
}

#define LINK_MODEM_WAIT 20000 /* the wait while the modem's queue is full: the modem turn plays it at this pace */

/*
        A roam is written to the peers file, where the peer's address is kept,
        so the next attempt -- a new `moonwater link`, or the listener after a
        restart -- starts where the peer was last heard. The mark is set only
        by a datagram that passed its tag, its counter and its replay window,
        or by an initiation that was answered; the write is made here, at the
        turn's end under the peers lock, not in the receive path. A write that
        fails keeps every mark for the next turn.
*/
static fn link_peers_moved(void)
{
        link_peers peers;
        bipolar lock;
        p8 changed = false;
        p8 pending = false;

        for (positive at = 0; at < link_self.sessions; at++)
                pending |= link_self.session[at].used && link_self.session[at].moved;
        if (!pending)
                return;
        lock = link_peers_lock();
        if (lock < 0)
                return;
        if (!link_peers_for_change(address_of peers))
        {
                link_peers_unlock(lock);
                return;
        }
        for (positive at = 0; at < link_self.sessions; at++)
        {
                struct link_session address_to s = link_self.session + at;
                struct waterlink_peer address_to peer;

                if (!s->used || !s->moved)
                        continue;
                peer = link_peer_keyed(address_of peers, s->peer);
                //      A session the far end opened came from whatever port
                //      it sent from, a command's own for a command: the
                //      record keeps its port, the one the machine listens
                //      on, as link_peer_moved keeps it, unless that is the
                //      link port or there was none. A place a dial reached
                //      is the place.
                if (peer && !link_address_relayed(s->address))
                {
                        p16 port = s->dialed || s->port == link_port()  ? s->port
                                   : link_port_listens(peer->port) ? peer->port
                                                                   : link_port();

                        if (memory_compare(peer->address, s->address, 16) || peer->port != port)
                        {
                                memory_copy(peer->address, s->address, 16);
                                peer->port = port;
                                changed = true;
                        }
                }
        }
        if (changed && link_peers_save(address_of peers) < 0)
        {
                link_peers_unlock(lock);
                return;
        }
        for (positive at = 0; at < link_self.sessions; at++)
                link_self.session[at].moved = false;
        link_peers_unlock(lock);
}

static p64 link_sessions_turn(p64 now)
{
        p64 wake = now + 1000000;

        //      The name this machine has now, and what a greeting has told of a
        //      machine that has another.
        link_name_look(now);
        link_names_said();
        link_peers_moved();
        if (link_self.server)
                link_sessions_granted(now);

        for (positive at = 0; at < link_self.sessions; at++)
        {
                struct link_session address_to s = link_self.session + at;
                p64 due;

                if (!s->used)
                        continue;

                /* Revoked, closed or expired sessions have no remaining
                   authority over their descriptors. In particular, a held
                   upload end must not publish its file after revocation. */
                if (s->now.live &&
                    waterlink_session_spent(difference_or_zero(now, s->now.made),
                                            s->now.counter))
                        s->finished = true;
                if (link_self.server)
                {
                        if (s->exit_sent && waterlink_idle(s->link))
                                s->finished = true;
                        if (difference_or_zero(now, s->heard) > LINK_DEAD)
                                s->finished = true;
                        if (s->finished)
                        {
                                if (s->now.live && s->exit_sent)
                                        link_session_end(s, true);
                                link_session_close(s);
                                continue;
                        }
                }

                if (s->now.live)
                        link_session_streams(s, now);
                if (s->now.live && s->named != link_nearby.name_gen)
                        link_name_post(s);
                if (s->now.live && !s->hwid_sent)
                        link_hwid_post(s);
                if (s->now.live && !s->public_said)
                        link_public_post(s);
                if (s->now.live)
                {
                        link_session_flush(s, now);
                        if (difference_or_zero(now, s->spoke) > link_keepalive)
                                link_session_say(s, WATERLINK_KIND_CARRY);
                        if (s->app)
                                link_app_flushed(s, now);
                }

                due = link_app_due(s, link_cast_due(s, link_pad_due(s, waterlink_wake(s->link, now))), now);
                //      With the modem's queue full, nothing this session sends
                //      can go until the queue plays: wait for it, do not spin.
                if (((link_modem_carrying() && !link_modem_free()) ||
                     !link_tcp_room(s->address, s->port)) &&
                    due < now + LINK_MODEM_WAIT)
                        due = now + LINK_MODEM_WAIT;
                if (link_self.server && s->exited && !s->exit_sent &&
                    s->exited_at + 300000 >= now &&
                    s->exited_at + 300000 < due)
                        due = s->exited_at + 300000;
                if (due < wake)
                        wake = due;
        }
        return wake;
}

static fn link_relays_watch(system_poll_descriptor address_to watch, p8 address_to address_to quiet,
                            positive address_to count);

static positive link_sessions_watch(system_poll_descriptor address_to watch,
                                    p8 address_to address_to quiet,
                                    bipolar signals, p8 address_to signalled)
{
        positive count = 0;

        link_watch(watch, quiet, address_of count, link_self.socket,
                   SYSTEM_POLL_READ, address_of link_self.socket_quiet);
        link_watch(watch, quiet, address_of count, signals, SYSTEM_POLL_READ,
                   signalled);
        link_watch(watch, quiet, address_of count, link_nearby.lan.socket,
                   SYSTEM_POLL_READ, null);
        link_tcp_watch(watch, quiet, address_of count);
        link_bluetooth_watch(watch, quiet, address_of count);
        if (link_self.server)
        {
                link_cast_watch(watch, quiet, address_of count);
                link_relays_watch(watch, quiet, address_of count);
        }
        for (positive at = 0; at < link_self.sessions; at++)
                if (link_self.session[at].used)
                {
                        link_session_watch(link_self.session + at, watch, quiet,
                                           address_of count);
                        link_cast_session_watch(link_self.session + at, watch, quiet,
                                                address_of count);
                }
        return count;
}

static p8 link_client_answered(p8 address_to datagram, positive length);
static p8 link_client_cookie(p8 address_to datagram, positive length, p64 now);

typedef struct
{
        struct waterlink_noise noise;
        p32 ours;      // an initiation waiting for its answer, or 0
        p64 initiated; // when it went
        positive attempts;
        p8 mac1[16];   // its mac1, which a cookie reply to it is sealed to
        p8 cookied;  // it carried a cookie
        p8 cookie[16]; // what the machine last handed out, under load
        p64 cookie_at; // when; 0 for never
        positive tries;   // initiations sent: they alternate between the known addresses
        positive retries; // tries made while the up link was quiet
        p64 gap;          // the wait before the next of those, doubled each time
        positive sent;      // initiations that left, for the reason a link fails
        bipolar send_error; // the last send's error, or 0
        p8 unverified;      // an answer to our initiation that did not verify
        struct link_session address_to session; // the session its keys are for
        p64 unanswered_since; // the first initiation since the last answer, 0 for none
        //      The other places each initiation goes to as well, the answer
        //      coming from whichever the machine is at: the route's places.
        struct link_place address_to fan;
        positive fan_count;
} link_client_state;

static link_client_state link_client;

static p8 link_datagram(p8 address_to datagram, positive length,
                        p8 address_to address, p16 port, p64 now);

// Relay ---------------------------------------------------------------------

/*
        A machine linked to both ends forwards the sealed datagrams of a
        session between them that cannot reach each other: the relay route.

        The asker (A) has a session with the relay (R), and R knows the
        target (B): a live session with it, or its record's place. A wraps
        each datagram of its session with B, the handshake's first message
        included, in a RELAY datagram sealed under the A-R session's keys,
        with the target named by its key; R opens it, and only R's own peer
        session proves who asked, so only a machine linked to R can ask.
        R sends the inner datagram, as it came, to B's place from a socket
        of its own for that pair, and whatever B sends back to that socket
        from that place goes to A the same way, sealed under R's half of the
        A-R session. B's session with A roams to R's socket as it would to
        any new address, and A's to a stand-in address for the relay
        (link_relay_prefix, then the slot), which link_send_to turns back
        into a RELAY datagram.

        What R holds is what the inner datagrams show on the wire: their
        kind, the session index they are for, their counter and length, and
        when they pass. Their bodies are sealed under the A-B session's keys,
        which only A and B derived (the handshake is Noise_IK between their
        static keys, and the initiator's key travels encrypted to B's), so R
        reads no frame, cannot make one B takes, and a replay is B's window's
        to drop. B sees R's address as where A's datagrams come from, and the
        handshake's own proof of A's key; nothing in the inner datagrams
        says that a relay asked or which.

        R forwards only inner datagrams of the link's kinds, at most its
        uplink's share a second through one pair (link_relay_rate: each way
        together, a burst of a fiftieth of a second of it; what is over is
        dropped, and the link sends it again), for at most link_relays_most
        pairs at once and
        half of them for one asker, and lets a pair go when the asker's
        session ends or nothing has passed for LINK_RELAY_IDLE. A target it
        has no record of, one switched off, or the asker itself, is refused
        (an 'N' back, so A tries the next relay at once); so is a pair past
        the caps.

        The envelope's box: the op ('F' A to R, 'B' R to A, 'N' a refusal),
        A's slot, the inner datagram's length, a refusal's reason, the
        target's key, and the inner datagram from LINK_RELAY_HEAD.
*/
#define LINK_KIND_RELAY 6u
#define LINK_RELAY_HEAD 64
#define LINK_RELAY_DATAGRAM (16 + LINK_RELAY_HEAD + WATERLINK_DATAGRAM + 16)
#define LINK_RELAY_FORWARD 'F'
#define LINK_RELAY_BACK 'B'
#define LINK_RELAY_REFUSE 'N'
#define LINK_RELAY_NOT_LINKED 1 // the relay has no record of the target, or it is off
#define LINK_RELAY_FULL 2       // the relay serves as many pairs as it will
#define LINK_RELAY_SLOTS 8      // relays one machine asks through at once
#define LINK_RELAYS_MOST 4      // pairs a client's table and the checks' has; the listener's has a slot a session (link_sessions_reserve)
#define LINK_RELAY_UPLINK_EVERY 10000000ull // how often the interfaces' speeds are read again
#define LINK_RELAY_IDLE 60000000ull

//      The asker's side: a relay it asks through, for one target.
struct link_relay_slot {
        p8 used;
        p8 refused; // the relay's reason, when it said no
        p8 via[32];
        p8 target[32];
};

//      The relay's side: one pair it forwards for.
struct link_relay_served {
        p8 used;
        p8 quiet;
        p8 slot; // the asker's
        bipolar socket;
        struct link_session address_to asker;
        p8 asker_key[32];
        p8 target[32];
        p8 address[16]; // where the target is sent to, and heard from
        p16 port;
        p64 tokens; // in millionths of a datagram
        p64 refilled;
        p64 used_at;
        p64 forwarded;
        p64 returned;
        p64 dropped;
};

static struct link_relay_slot link_relay_slots[LINK_RELAY_SLOTS];
static struct link_relay_served link_relays_first[LINK_RELAYS_MOST];
static struct link_relay_served address_to link_relays = link_relays_first;
static positive link_relays_most = LINK_RELAYS_MOST; // pairs at once, each a socket of its own; one asker holds half
static p8 link_relay_buffer[LINK_RELAY_DATAGRAM];

/*      Test only: WATERLINK_RELAY_TAP names a file that each box a relay
        opens, and each datagram it forwards back, is appended to -- every
        byte the relay holds of what passes -- so a test can show that the
        plaintext of a relayed session is not among them. Nothing on a
        machine sets it. */
static bipolar link_relay_tap_handle = -2;

static fn link_relay_tap(const p8 address_to bytes, positive length)
{
        if (link_relay_tap_handle == -2)
        {
                string_address path = file_environment((string_address) "WATERLINK_RELAY_TAP");

                link_relay_tap_handle = path && path[0]
                                                ? system_open_at_mode(AT_FDCWD, path,
                                                                      O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600)
                                                : -1;
        }
        if (link_relay_tap_handle >= 0)
                (void)system_write_all((positive)link_relay_tap_handle, (p8 address_to)bytes, length);
}

static fn link_relay_place(positive slot, p8 address_to address, p16 address_to port)
{
        memory_zero(address, 16);
        memory_copy(address, link_relay_prefix, sizeof link_relay_prefix);
        address[15] = (p8)slot;
        address_to port = 1;
}

static bipolar link_relay_slot_of(const p8 address_to address)
{
        if (!link_address_relayed(address) || address[15] >= LINK_RELAY_SLOTS ||
            !link_relay_slots[address[15]].used)
                return -1;
        return address[15];
}

//      Whether a session is at the slot's stand-in now.
static p8 link_relay_slot_busy(positive slot)
{
        for (positive at = 0; at < link_self.sessions; at++)
                if (link_self.session[at].used && link_relay_slot_of(link_self.session[at].address) == (bipolar)slot)
                        return true;
        return false;
}

/*      The slot for asking via about target: the one it has, or a new one,
        a free slot or one no session is at; -1 when none is left. A new
        slot forgets the refusal of the one it replaced. */
static bipolar link_relay_slot_for(const p8 address_to via, const p8 address_to target)
{
        bipolar free_slot = -1;

        for (positive at = 0; at < LINK_RELAY_SLOTS; at++)
        {
                struct link_relay_slot address_to slot = link_relay_slots + at;

                if (slot->used && crypto_same(slot->via, (p8 address_to)via, 32) &&
                    crypto_same(slot->target, (p8 address_to)target, 32))
                        return (bipolar)at;
                if (free_slot < 0 && (!slot->used || !link_relay_slot_busy(at)))
                        free_slot = (bipolar)at;
        }
        if (free_slot < 0)
                return -1;
        memory_zero(link_relay_slots + free_slot, sizeof link_relay_slots[0]);
        link_relay_slots[free_slot].used = true;
        memory_copy(link_relay_slots[free_slot].via, via, 32);
        memory_copy(link_relay_slots[free_slot].target, target, 32);
        return free_slot;
}

//      A session that is up with the machine of this key, and not itself
//      through a relay.
static struct link_session address_to link_relay_session_with(const p8 address_to key)
{
        for (positive at = 0; at < link_self.sessions; at++)
        {
                struct link_session address_to s = link_self.session + at;

                if (s->used && !s->finished && s->now.live && !link_address_relayed(s->address) &&
                    crypto_same(s->peer, (p8 address_to)key, 32))
                        return s;
        }
        return null;
}

/*      A RELAY datagram on the session s into out: the op, the slot, the
        reason of a refusal, the key (the target's, or none), and the inner
        datagram. Its length, or 0 when the session cannot send. */
static positive link_relay_seal(struct link_session address_to s, p8 op, p8 slot, p8 reason,
                                const p8 address_to key, const p8 address_to inner,
                                positive inner_length, p8 address_to out)
{
        struct waterlink_datagram head;
        p8 address_to box = out + 16;
        positive used = LINK_RELAY_HEAD + inner_length;
        positive boxed = (used + 15) & ~(positive)15;

        if (inner_length > WATERLINK_DATAGRAM || !s->now.live ||
            waterlink_session_spent(difference_or_zero(link_now(), s->now.made), s->now.counter))
                return 0;
        head = (struct waterlink_datagram){LINK_KIND_RELAY, s->now.theirs, s->now.counter++};
        memory_copy(out, address_of head, 16);
        memory_zero(box, LINK_RELAY_HEAD);
        box[0] = op;
        box[1] = slot;
        network_store_16(box + 2, (p16)inner_length);
        box[4] = reason;
        if (key)
                memory_copy(box + 16, key, 32);
        if (inner_length && inner != box + LINK_RELAY_HEAD)
                memory_copy(box + LINK_RELAY_HEAD, inner, inner_length);
        waterlink_seal_box(address_of s->now.send, out, used, boxed);
        s->tx_packets++;
        s->tx_bytes += 16 + boxed + 16;
        s->spoke = link_self.now;
        return 16 + boxed + 16;
}

/*      The asker's send to a stand-in address: the datagram in a RELAY to
        the slot's relay, for its target. Answers as link_udp_send_to does. */
static bipolar link_relay_send(const p8 address_to bytes, positive length, const p8 address_to address)
{
        bipolar slot = link_relay_slot_of(address);
        struct link_session address_to via;
        p8 out[LINK_RELAY_DATAGRAM];
        positive sealed;

        if (slot < 0)
                return -EHOSTUNREACH;
        via = link_relay_session_with(link_relay_slots[slot].via);
        if (!via)
                return -EHOSTUNREACH;
        sealed = link_relay_seal(via, LINK_RELAY_FORWARD, (p8)slot, 0, link_relay_slots[slot].target,
                                 bytes, length, out);
        if (!sealed)
                return -EHOSTUNREACH;
        return link_udp_send_to(out, sealed, via->address, via->port) >= 0 ? (bipolar)length : -EAGAIN;
}

//      The place of the relay a stand-in is for: its session's.
static p8 link_relay_where(const p8 address_to stand_in, p8 address_to address, p16 address_to port)
{
        bipolar slot = link_relay_slot_of(stand_in);
        struct link_session address_to via = slot >= 0 ? link_relay_session_with(link_relay_slots[slot].via) : null;

        if (!via)
                return false;
        memory_copy(address, via->address, 16);
        address_to port = via->port;
        return true;
}

/*      The relays the listener asks through for target: each machine with a
        session up here besides the target, a slot each, their stand-ins into
        into. How many. */
static positive link_relay_fan_fill(const p8 address_to target, struct link_place address_to into, positive room)
{
        positive count = 0;

        for (positive at = 0; at < link_self.sessions && count < room; at++)
        {
                struct link_session address_to s = link_self.session + at;
                p8 again = false;
                bipolar slot;

                if (!s->used || s->finished || !s->now.live || link_address_relayed(s->address) ||
                    crypto_same(s->peer, (p8 address_to)target, 32))
                        continue;
                for (positive look = 0; look < at; look++)
                        again |= link_self.session[look].used &&
                                 crypto_same(link_self.session[look].peer, s->peer, 32);
                slot = again ? -1 : link_relay_slot_for(s->peer, target);
                if (slot < 0)
                        continue;
                link_relay_slots[slot].refused = 0;
                memory_zero(into + count, sizeof(struct link_place));
                memory_copy(into[count].key, target, 32);
                link_relay_place((positive)slot, into[count].address, address_of into[count].port);
                count++;
        }
        return count;
}

//      Whether every relay of a fan said no.
static p8 link_relay_fan_refused(const struct link_place address_to fan, positive count)
{
        for (positive at = 0; at < count; at++)
        {
                bipolar slot = link_relay_slot_of(fan[at].address);

                if (slot < 0 || !link_relay_slots[slot].refused)
                        return false;
        }
        return count != 0;
}

//      The name of the relay a stand-in is for, as this machine's record has it.
static fn link_relay_name(const p8 address_to stand_in, p8 address_to name)
{
        bipolar slot = link_relay_slot_of(stand_in);
        link_peers peers;
        struct waterlink_peer address_to peer;

        memory_zero(name, WATERLINK_NAME_MAX);
        if (slot < 0)
                return;
        link_peers_load(address_of peers);
        peer = link_peer_keyed(address_of peers, link_relay_slots[slot].via);
        if (peer)
                memory_copy(name, peer->name, WATERLINK_NAME_MAX);
}

/*      What a client run's relay route did, relay by relay, for the line
        that says why it failed (link_routes_failed_say). */
static p8 link_relay_said[256];

static fn link_relay_say(const p8 address_to name, string_address what)
{
        if (link_relay_said[0])
                string_append_bounded((string_address)link_relay_said, "; ", sizeof link_relay_said);
        string_append_bounded((string_address)link_relay_said, (string_address)name, sizeof link_relay_said);
        string_append_bounded((string_address)link_relay_said, " ", sizeof link_relay_said);
        string_append_bounded((string_address)link_relay_said, what, sizeof link_relay_said);
}

//      An inner datagram of a kind the link sends, of a length it can be.
static p8 link_relay_inner_good(const p8 address_to inner, positive length)
{
        p32 kind;

        if (length < 16 || length > WATERLINK_DATAGRAM)
                return false;
        memory_copy(address_of kind, inner, 4);
        return kind >= WATERLINK_KIND_INITIATE && kind <= WATERLINK_KIND_COOKIE;
}

/*
        The datagrams a second the relay's fastest interface carries, each way together: its speed as the kernel tells it
        (/sys/class/net/NAME/speed, Mbit/s) in WATERLINK_DATAGRAM bytes. 0 where none tells one: wifi, Darwin, most virtual
        interfaces.
*/
static p64 link_relay_uplink_speed(void)
{
#if defined(MACOS)
        return 0;
#else
        file_walk walk;
        struct linux_dirent64 address_to entry;
        p64 best = 0;

        if (!file_walk_open(address_of walk, AT_FDCWD, "/sys/class/net"))
                return 0;
        while ((entry = file_walk_next(address_of walk)))
        {
                p8 path[128];
                p8 text[32];
                bipolar got;
                p64 mbit = 0;

                if (entry->d_name[0] == '.')
                        continue;
                string_copy_bounded((string_address)path, "/sys/class/net/", sizeof path);
                string_append_bounded((string_address)path, entry->d_name, sizeof path);
                string_append_bounded((string_address)path, "/speed", sizeof path);
                got = file_slurp_once_at(AT_FDCWD, (string_address)path, text, sizeof text);
                // a link that is down says -1, which reads as no speed
                for (bipolar k = 0; k < got && text[k] >= '0' && text[k] <= '9' && mbit < 100000000ull; k++)
                        mbit = mbit * 10 + (p64)(text[k] - '0');
                if (mbit > best)
                        best = mbit;
        }
        file_walk_close(address_of walk);
        return best * 1000000ull / 8 / WATERLINK_DATAGRAM * 2;
#endif
}

static p64 link_relay_speed, link_relay_speed_read;     // link_relay_uplink_speed, and when it was read
static p64 link_relay_second, link_relay_this_second;   // the second being counted, and the datagrams passed in it
static p64 link_relay_peak;                             // the most passed in one second, every pair together

/*
        The datagrams a second one pair may pass, each way together: the relay's uplink shared by the pairs it serves. The
        uplink is its fastest interface's speed, or where no speed is told twice the most it has passed in a second (so a
        pair alone can always grow past what was measured); 0, no bound, until either is known.
*/
static p64 link_relay_rate(p64 now)
{
        positive pairs = 0;
        p64 uplink;

        if (!link_relay_speed_read || difference_or_zero(now, link_relay_speed_read) >= LINK_RELAY_UPLINK_EVERY)
        {
                link_relay_speed = link_relay_uplink_speed();
                link_relay_speed_read = now | 1;
        }
        for (positive at = 0; at < link_relays_most; at++)
                pairs += link_relays[at].used;
        uplink = link_relay_speed ? link_relay_speed : 2 * link_relay_peak;
        if (!uplink)
                return 0;
        return uplink / (pairs ? pairs : 1) ? uplink / (pairs ? pairs : 1) : 1;
}

//      Whether a pair may pass one more datagram now (a token bucket at the pair's share of the uplink).
static p8 link_relay_take(struct link_relay_served address_to relay, p64 now)
{
        p64 rate = link_relay_rate(now);
        p64 most = (rate / 50 > LINK_SEGMENTS ? rate / 50 : LINK_SEGMENTS) * 1000000ull;

        if (difference_or_zero(now, link_relay_second) >= 1000000ull)
        {
                if (link_relay_this_second > link_relay_peak)
                        link_relay_peak = link_relay_this_second;
                link_relay_second = now;
                link_relay_this_second = 0;
        }
        if (!rate)
        {
                relay->refilled = now;
                relay->tokens = most;
                link_relay_this_second++;
                return true;
        }
        if (relay->refilled && now > relay->refilled)
        {
                p64 earned = (now - relay->refilled) * rate;

                relay->tokens = most - relay->tokens < earned ? most : relay->tokens + earned;
        }
        else if (!relay->refilled)
                relay->tokens = most;
        relay->refilled = now;
        if (relay->tokens < 1000000ull)
        {
                relay->dropped++;
                return false;
        }
        relay->tokens -= 1000000ull;
        link_relay_this_second++;
        return true;
}

static fn link_relay_let_go(struct link_relay_served address_to relay)
{
        if (relay->socket >= 0)
                socket_close((b32)relay->socket);
        memory_zero(relay, sizeof(address_to relay));
        relay->socket = -1;
}

//      Every pair the asker's session had, let go with it.
static fn link_relays_release(struct link_session address_to s)
{
        for (positive at = 0; at < link_relays_most; at++)
                if (link_relays[at].used && link_relays[at].asker == s)
                        link_relay_let_go(link_relays + at);
}

/*      Where this machine sends a target's datagrams: its session's place
        while one is up, else its record's, for a machine linked here and not
        switched off. */
static p8 link_relay_target_place(const p8 address_to key, p8 address_to address, p16 address_to port)
{
        struct link_session address_to s = link_relay_session_with(key);
        link_peers peers;
        struct waterlink_peer address_to peer;

        link_peers_load(address_of peers);
        peer = link_peer_keyed(address_of peers, (p8 address_to)key);
        if (!peer || (peer->flags & WATERLINK_PEER_SHUT))
                return false;
        if (s)
        {
                memory_copy(address, s->address, 16);
                address_to port = s->port;
                return true;
        }
        if (!peer->port || !link_address_unicast(peer->address))
                return false;
        memory_copy(address, peer->address, 16);
        address_to port = peer->port;
        return true;
}

/*      The pair for an asker's slot and target: the one it has, with the
        target's place brought up to date, or a new one with a socket of its
        own. Null with the reason when it is refused. */
static struct link_relay_served address_to link_relay_pair(struct link_session address_to s, p8 slot,
                                                          const p8 address_to target, p8 address_to why,
                                                          p64 now)
{
        struct link_relay_served address_to free_pair = null;
        positive mine = 0;
        p8 address[16];
        p16 port;

        address_to why = LINK_RELAY_NOT_LINKED;
        if (crypto_same((p8 address_to)target, s->peer, 32) ||
            crypto_same((p8 address_to)target, link_self.me.public, 32) ||
            !link_relay_target_place(target, address, address_of port))
                return null;
        for (positive at = 0; at < link_relays_most; at++)
        {
                struct link_relay_served address_to relay = link_relays + at;

                if (!relay->used)
                {
                        if (!free_pair)
                                free_pair = relay;
                        continue;
                }
                if (relay->asker == s && relay->slot == slot &&
                    crypto_same(relay->target, (p8 address_to)target, 32))
                {
                        memory_copy(relay->address, address, 16);
                        relay->port = port;
                        return relay;
                }
                mine += relay->asker == s;
        }
        address_to why = LINK_RELAY_FULL;
        if (!free_pair || mine >= link_relays_most / 2)
                return null;
        memory_zero(free_pair, sizeof(address_to free_pair));
        free_pair->socket = link_datagram_socket(link_self.v4 ? AF_INET : AF_INET6);
        if (free_pair->socket < 0)
        {
                free_pair->socket = -1;
                return null;
        }
        if (!link_self.v4)
        {
                b32 zero = 0;

                (void)socket_option_set((b32)free_pair->socket, SOL_IPV6, IPV6_V6ONLY,
                                        address_of zero, sizeof zero);
        }
        free_pair->used = true;
        free_pair->asker = s;
        memory_copy(free_pair->asker_key, s->peer, 32);
        free_pair->slot = slot;
        memory_copy(free_pair->target, target, 32);
        memory_copy(free_pair->address, address, 16);
        free_pair->port = port;
        free_pair->used_at = now;
        return free_pair;
}

//      The relay's half: an asker's datagram to its target, from the pair's own socket.
static fn link_relay_serve(struct link_session address_to s, p8 address_to box, positive inner_length, p64 now)
{
        p8 why = 0;
        struct link_relay_served address_to relay;
        socket_address_internet6 to;
        positive size;

        link_relay_tap(box, LINK_RELAY_HEAD + inner_length);
        relay = link_relay_pair(s, box[1], box + 16, address_of why, now);
        if (!relay)
        {
                p8 out[16 + LINK_RELAY_HEAD + 16];
                positive sealed = link_relay_seal(s, LINK_RELAY_REFUSE, box[1], why, box + 16, null, 0, out);

                if (sealed)
                        (void)link_udp_send_to(out, sealed, s->address, s->port);
                return;
        }
        if (!link_relay_inner_good(box + LINK_RELAY_HEAD, inner_length) || !link_relay_take(relay, now))
                return;
        relay->used_at = now;
        relay->quiet = false;
        size = link_destination(address_of to, relay->address, relay->port);
        if (socket_send((b32)relay->socket, box + LINK_RELAY_HEAD, inner_length, MSG_NOSIGNAL,
                        address_of to, size) >= 0)
                relay->forwarded++;
}

//      The pairs' sockets, for the listener's wait.
static fn link_relays_watch(system_poll_descriptor address_to watch, p8 address_to address_to quiet,
                            positive address_to count)
{
        for (positive at = 0; at < link_relays_most; at++)
                if (link_relays[at].used)
                        link_watch(watch, quiet, count, link_relays[at].socket, SYSTEM_POLL_READ,
                                   address_of link_relays[at].quiet);
}

/*      What the targets sent back, each to its asker in a RELAY on the
        asker's session; and the pairs nothing has used for LINK_RELAY_IDLE,
        or whose asker's session is gone, let go. */
static fn link_relays_turn(p64 now)
{
        for (positive at = 0; at < link_relays_most; at++)
        {
                struct link_relay_served address_to relay = link_relays + at;

                if (!relay->used)
                        continue;
                if (!relay->asker->used || relay->asker->finished || !relay->asker->now.live ||
                    !crypto_same(relay->asker->peer, relay->asker_key, 32) ||
                    difference_or_zero(now, relay->used_at) > LINK_RELAY_IDLE)
                {
                        link_relay_let_go(relay);
                        continue;
                }
                for (positive turn = 0; turn < 64 && !relay->quiet; turn++)
                {
                        p8 address_to inner = link_relay_buffer + 16 + LINK_RELAY_HEAD;
                        socket_address_internet6 from;
                        b32 from_length = sizeof from;
                        p8 address[16];
                        p16 port;
                        bipolar got = socket_receive((b32)relay->socket, inner, WATERLINK_DATAGRAM + 1,
                                                     MSG_DONTWAIT, address_of from, address_of from_length);
                        positive sealed;

                        if (got < 0)
                        {
                                relay->quiet = true;
                                break;
                        }
                        //      Only from the target's place, and only what the
                        //      link sends: anything else is nobody's to pass on.
                        if (!link_address_from_sockaddr(address_of from, address, address_of port) ||
                            !link_place_same(address, port, relay->address, relay->port) ||
                            !link_relay_inner_good(inner, (positive)got) || !link_relay_take(relay, now))
                                continue;
                        link_relay_tap(inner, (positive)got);
                        relay->used_at = now;
                        sealed = link_relay_seal(relay->asker, LINK_RELAY_BACK, relay->slot, 0, null, inner,
                                                 (positive)got, link_relay_buffer);
                        if (sealed && link_udp_send_to(link_relay_buffer, sealed, relay->asker->address,
                                                       relay->asker->port) >= 0)
                                relay->returned++;
                }
        }
}

/*      A RELAY datagram, at either end: opened under the session its index
        names, as a carried one is, then forwarded (at the relay), or taken
        as the inner datagram from the slot's stand-in (at the asker). */
static p8 link_relay_heard(p8 address_to datagram, positive length, p8 address_to address, p16 port,
                           p64 now)
{
        struct waterlink_datagram head;
        struct link_session address_to s = null;
        struct link_keys address_to keys;
        p8 address_to box = datagram + 16;
        positive inner_length;

        if (length < 16 + LINK_RELAY_HEAD + 16 || length > LINK_RELAY_DATAGRAM || length % 16)
                return false;
        memory_copy(address_of head, datagram, 16);
        keys = link_keys_for(head.receiver, address_of s);
        if (!keys || !waterlink_open_box(address_of keys->receive, datagram, length - 32))
                return false;
        //      The box is plaintext from here, and it is forgotten however this
        //      datagram ends: a refusal below leaves it in link_inbound as much as a
        //      heard one does.
        scope_exit(crypto_forget(box, length - 32));
        if (waterlink_session_spent(difference_or_zero(now, keys->made), head.counter) ||
            !waterlink_replay_new(address_of keys->replay, head.counter))
                return false;
        inner_length = network_load_16(box + 2);
        if (LINK_RELAY_HEAD + inner_length > length - 32)
                return false;
        //      The relay's session is heard as any is; it does not move for
        //      what it carries.
        s->heard = now;
        s->rx_packets++;
        s->rx_bytes += length;
        (void)address;
        (void)port;
        if (box[0] == LINK_RELAY_FORWARD && link_self.server)
                link_relay_serve(s, box, inner_length, now);
        else if ((box[0] == LINK_RELAY_BACK || box[0] == LINK_RELAY_REFUSE) && box[1] < LINK_RELAY_SLOTS &&
                 link_relay_slots[box[1]].used && crypto_same(link_relay_slots[box[1]].via, s->peer, 32))
        {
                p8 stand_in[16];
                p16 stand_in_port;

                if (box[0] == LINK_RELAY_REFUSE)
                        link_relay_slots[box[1]].refused = box[4] ? box[4] : LINK_RELAY_NOT_LINKED;
                else if (link_relay_inner_good(box + LINK_RELAY_HEAD, inner_length))
                {
                        link_relay_place(box[1], stand_in, address_of stand_in_port);
                        (void)link_datagram(box + LINK_RELAY_HEAD, inner_length, stand_in, stand_in_port, now);
                }
        }
        return true;
}

static p8 link_datagram(p8 address_to datagram, positive length,
                        p8 address_to address, p16 port, p64 now)
{
        struct waterlink_datagram head;

        if (length < 16)
        {
                link_drop(LINK_DROP_NOT_LINK, address, port);
                return false;
        }
        memory_copy(address_of head, datagram, 16);
        if (head.kind == WATERLINK_KIND_CARRY || head.kind == WATERLINK_KIND_CLOSE)
                return link_carried(datagram, length, address, port, now,
                                    link_hear);
        if (head.kind == LINK_KIND_RELAY)
                return link_relay_heard(datagram, length, address, port, now);
        /* An answer or a cookie is for the initiation this machine has out,
           if it has one: a client run's, or the listener's keeper's. With none
           out they are ignored, as they were. */
        if (head.kind == WATERLINK_KIND_RESPOND)
        {
                p8 pending = link_client.ours != 0;
                struct link_session address_to s = link_client.session;

                if (link_client_answered(datagram, length))
                {
                        //      The answer proved the keys and says where the
                        //      peer is now: the session is heard and moved there.
                        if (pending && !link_client.ours)
                        {
                                s->moved |= memory_compare(s->address, address, 16) ||
                                            s->port != port;
                                memory_copy(s->address, address, 16);
                                s->port = port;
                                s->heard = now;
                        }
                        return true;
                }
                return false;
        }
        if (head.kind == WATERLINK_KIND_COOKIE)
                return link_client_cookie(datagram, length, now);
        if (link_self.server && head.kind == WATERLINK_KIND_INITIATE)
                return link_server_initiation(datagram, length, address, port, now);
        //      No kind of the link's: something else sent to its port.
        if (head.kind > WATERLINK_KIND_COOKIE)
                link_drop(LINK_DROP_NOT_LINK, address, port);
        return false;
}

static fn link_receive_all(p64 now)
{
        scope_exit(link_gather_flush());
        for (positive turn = 0; turn < 256 && !link_self.socket_quiet;)
        {
                link_run run[2];
                bipolar count = link_receive(run);

                if (count < 2)
                        link_self.socket_quiet = true;
                for (bipolar at = 0; at < count; at++)
                {
                        p8 address_to bytes = link_inbound[at];
                        positive length = run[at].length;
                        positive size = run[at].size;

                        turn++;
                        for (positive from = 0; from < length;
                             from += size, turn++)
                                link_datagram(bytes + from,
                                              length - from < size
                                                      ? length - from
                                                      : size,
                                              run[at].address, run[at].port,
                                              now);
                }
        }
}

/*
        A datagram the modem's receiver completed (modem.c): it enters the link as one from nowhere in particular, so the session
        keeps the place it had, and the answers go out over the modem as well.
*/
static fn link_modem_heard(p8 address_to datagram, positive length, p64 now)
{
        p8 nowhere[16];

        memory_zero(nowhere, sizeof nowhere);
        link_self.heard_modem = true;
        link_datagram(datagram, length, nowhere, 0, now);
        link_self.heard_modem = false;
}

/*
        `moonwater link serve`: the listener in the foreground. `link on` and
        the machine process start exactly this, detached.
*/
static p64 link_keep_turn(p64 now);

/*
        The listener's session table: a slot for each eight of its descriptors
        (a session holds a command's three pipes and its pidfd, a file, a
        terminal, its cast's wakes), mapped and not touched until a slot is
        used, with the state file's records to match. Made before any session
        is, so nothing points into the first table; kept as it is when the
        limit gives no more or a mapping fails.
*/
static fn link_sessions_reserve(void)
{
        positive most;
        struct link_session address_to table;
        link_open_entry address_to open;

#if defined(MACOS)
        struct rlimit limit;

        if (getrlimit(RLIMIT_NOFILE, &limit) < 0)
                return;
        most = (positive)limit.rlim_cur / 8;
#else
        positive limit[2] = {0, 0};

        if (system_call_4(syscall(prlimit64), 0, 7, 0, (positive)limit) < 0) // RLIMIT_NOFILE
                return;
        most = limit[0] / 8;
#endif
        if (most <= link_self.sessions_most)
                return;
        table = (struct link_session address_to)link_map(most * sizeof(struct link_session));
        open = (link_open_entry address_to)link_map(most * sizeof(link_open_entry));
        if (!table || !open)
        {
                if (table)
                        system_call_2(syscall(munmap), (positive)table, most * sizeof(struct link_session));
                if (open)
                        system_call_2(syscall(munmap), (positive)open, most * sizeof(link_open_entry));
                return;
        }
        link_self.session = table;
        link_self.state.open = open;
        link_self.sessions = 0;
        link_self.sessions_most = most;
        //      The pairs it relays for: a slot a session, each a socket.
        {
                struct link_relay_served address_to relays =
                        (struct link_relay_served address_to)link_map(most * sizeof(struct link_relay_served));

                if (relays)
                        link_relays = relays, link_relays_most = most;
        }
}

static b32 link_serve(string_address ready_text)
{
        //      A session's five, and its cast streams' wakes (cast.c: three
        //      kinds, each way); the listener's own, and the sound server's.
        //      And the two listeners beside UDP: TCP's and Bluetooth's.
        //      Mapped for the table link_sessions_reserve made.
        system_poll_descriptor address_to watch;
        p8 address_to address_to quiet;
        positive watching;
        p8 signals_quiet = false;
        bipolar lock;
        bipolar signals;
        b32 stop = 0;
        p16 port = link_port();
        bipolar ready = -1;

        if (link_identity(address_of link_self.me, true) < 0)
                return host_refuse("%s cannot be read or made\n", LINK_KEY_PATH);

        //      A relative path in a push is where a command's is, in /root
        //      (the user's home on a Mac), and not wherever whoever started
        //      the listener was.
        (void)system_call_1(syscall(chdir), (positive)(string_address)LINK_HOME_DIR);
        lock = host_lock_file(LINK_LOCK_PATH, HOST_FILE_SETLK, null);
        if (lock < 0)
        {
                string_format(log_error, host_label "the link is already on\n");
                log_flush();
                return LINK_EXIT_BUSY;
        }

        link_self.socket = link_socket_open(port, true);
        return_if(link_self.socket < 0, host_fail("the link's port", link_self.socket));
        //      `link on` waits for this byte, or for the pipe to end, which is
        //      what a listener that could not start does. Written once, then closed.
        if (ready_text && byte_is_digit(ready_text[0]))
        {
                p8 over = false;
                string_address at = ready_text;
                p8 mark = '1';

                ready = (bipolar)string_decimal_saturated(address_of at, 1 << 20,
                                                          address_of over);
                (void)system_write_all((positive)ready, address_of mark, 1);
                system_close(ready);
        }
        link_nearby.lan.socket = -1;
        link_keepalive = (p64)discovery_keepalive_seconds() * 1000000ull;
        link_sessions_reserve();
        watching = 3 + link_self.sessions_most * (5 + 6) + 2 + LINK_TCP_MOST + 2 + link_relays_most;
        watch = (system_poll_descriptor address_to)link_map(watching * sizeof watch[0]);
        quiet = (p8 address_to address_to)link_map(watching * sizeof quiet[0]);
        return_if(!watch || !quiet, host_fail("memory", -ENOMEM));
        link_self.server = true;
        link_self.gso = LINK_GSO;
        link_self.state_dirty = true;
        link_self.state.drops.since = (p32)(system_clock_ns(0) / 1000000000ull);
        link_stamps_load();

        signals = link_signals_open(false);

        for (;;)
        {
                p64 now = link_self.now = link_now();
                p64 wake;
                p64 due;
                p64 modem_due;

                if (signals >= 0 && !signals_quiet)
                {
                        link_signals_take(signals, address_of stop);
                        signals_quiet = true;
                }
                if (stop)
                        break;

                link_tcp_listen(port, now);
                link_cast_turn(now);
                wake = link_sessions_turn(now);
                {
                        p64 keep = link_keep_turn(now);

                        if (keep < wake)
                                wake = keep;
                }
                link_reap();
                link_state_write(now);
                due = link_nearby_tick(now);
                modem_due = link_modem_turn(now);
                if (modem_due < due)
                        due = modem_due;
                link_wait(watch, quiet,
                          link_sessions_watch(watch, quiet, signals,
                                              address_of signals_quiet),
                          due < wake ? due : wake, now);
                link_tcp_turn(link_self.now = link_now());
                link_bluetooth_turn(link_self.now);
                link_relays_turn(link_self.now);
                if (link_self.socket_quiet && link_nearby.lan.socket < 0)
                        continue;
                now = link_self.now = link_now();
                link_receive_all(now);
                link_nearby_receive(now);
                link_stamps_save();
        }

        link_modem_stop();
        link_nearby_stop();
        //      Off: every session is told, and every command hung up on.
        for (positive at = 0; at < link_self.sessions; at++)
                if (link_self.session[at].used)
                {
                        link_session_end(link_self.session + at, true);
                        link_session_close(link_self.session + at);
                }
        link_tcp_close_all();
        link_bluetooth_close();
        link_signals_close(signals);
        socket_close((b32)link_self.socket);
        link_self.socket = -1;
        system_remove_at(AT_FDCWD, LINK_STATE_PATH, 0);
        system_close(lock);
        link_secrets_forget();
        return 0;
}

// The client ----------------------------------------------------------------------

/*
        The client is the same loop with one session, which it keys itself:
        an initiation a second until one is answered, and again before the
        keys run out, under the same conversation so the streams go on as
        they were.
*/

/* Why the client's link failed, as the words the CLI and the UI print. The
   order is the order of the reason codes. */
static string_address link_reason_text(positive reason)
{
        static const string_address texts[] = {
            "linked",
            "no route to the address",
            "no reply on the link port (it is off, unreachable, or does not know this machine's key)",
            "reply but bad key: the machine there is not the one paired",
            "code refused: it was used already, or by another machine",
        };

        return reason < array_count(texts) ? (string_address)texts[reason] : (string_address)"unknown reason";
}

/* The reason a client's failure is, from what it heard: an answer that did
   not verify is a key; nothing sent with a route error is no route; anything
   else is silence. */
static positive link_client_reason(void)
{
        if (link_client.unverified)
                return LINK_REASON_BAD_KEY;
        if (!link_client.sent && link_client.send_error &&
            link_client.send_error != -EAGAIN)
                return LINK_REASON_NO_ROUTE;
        return LINK_REASON_NO_REPLY;
}

/*
        The next place to try: its address and port, and a fresh start there,
        an initiation at once. A cookie is the place's own, and is not sent
        to another, so it is forgotten with the place it came from.
*/
/*      Under auto a place is asked over UDP first and over TCP once it has
        gone a second unanswered, each place for itself: a place that did not
        answer is no word on the next, which may be a listener on UDP alone (a
        Mac's). When the second was counted from the first place tried and the
        fall to TCP was kept, every place after the first was asked over TCP
        only, and a machine whose first place was stale was never reached. */
static fn link_client_fresh_place(void)
{
        link_client.unanswered_since = 0;
        link_tcp_self.fell_back = false;
}

static fn link_client_place(struct link_session address_to s,
                            struct link_place address_to place)
{
        memory_copy(s->address, place->address, 16);
        s->port = place->port;
        link_client.attempts = 0;
        link_client.ours = 0;
        link_client.cookie_at = 0;
        link_client.cookied = false;
        link_client.fan_count = 0;
        link_client_fresh_place();
}

/*      The client's terminal goes raw as the line editor's does, and back:
        edit.c's pair, which the shell includes after this. */
static p8 edit_terminal_raw();
static fn edit_terminal_restore();

/*
        The peer's other known address: the one its record has, when that is
        not where the session is. A roam or a discovery writes the record, so
        it is read again rather than kept.
*/
static p8 link_client_other(struct link_session address_to s, p8 address_to into,
                            p16 address_to port)
{
        link_peers peers;
        struct waterlink_peer address_to peer;

        p16 record_port;

        //      A dial on Bluetooth's places is on them alone: the record's is the network's (bluetooth.c).
        if (link_bluetooth_place(s->address))
                return false;
        link_peers_load(address_of peers);
        peer = link_peer_keyed(address_of peers, s->peer);
        if (!peer || !peer->port)
                return false;
        //      A record that kept a command's port is at the link port.
        record_port = link_port_listens(peer->port) ? peer->port : link_port();
        if (!memory_compare(peer->address, s->address, 16) && record_port == s->port)
                return false;
        memory_copy(into, peer->address, 16);
        address_to port = record_port;
        return true;
}

/* The tag of the route a dial was on when it gave up, from what it heard:
   link_client_reason's, in a route's words. */
static p8 link_client_why(void)
{
        positive reason = link_client_reason();

        return reason == LINK_REASON_BAD_KEY    ? LINK_WHY_BAD_KEY
               : reason == LINK_REASON_NO_ROUTE ? LINK_WHY_NO_ROUTE
                                                : LINK_WHY_NO_ANSWER;
}

// The initiator's half of the handshake, for a new session or a rekey.
static p8 link_client_initiate(struct link_session address_to s, p64 now)
{
        p8 datagram[WATERLINK_DATAGRAM];
        p8 hello[WATERLINK_HELLO_BYTES];
        p8 ephemeral[32];
        p64 wall = system_clock_ns(0);
        p8 target[16];
        p16 port = s->port;
        p8 sent;
        //      Unanswered so far: the place is greeted under this machine's
        //      groups as well (link_dial_greet), after the initiation two tries
        //      and before it the next two (the tries alternate places, so each
        //      place has both). Over a stream a stranger's first frame that the
        //      far side cannot read ends the connection with what follows it,
        //      and whether that is the greeting (a peer in no group of this
        //      machine's) or the initiation (a member that does not know this
        //      machine yet) is not known here. After it first: a peer that knows
        //      this machine is linked on the try it always was.
        p8 greet = !link_client.ours ? 0 : ((link_client.tries >> 1) & 1) ? 2 : 1;

        //      Every other try goes to the record's address, when it has one
        //      that is not the session's: the last address heard and the one
        //      the peer was paired at, in turn.
        memory_copy(target, s->address, 16);
        if (link_client.tries++ & 1)
                (void)link_client_other(s, target, address_of port);
        //      UDP first under auto: once it has gone a second unanswered, the
        //      place is dialled over TCP, and this initiation goes there.
        if (!link_client.unanswered_since)
                link_client.unanswered_since = now ? now : 1;
        if (link_tcp_wanted(difference_or_zero(now, link_client.unanswered_since), now))
        {
                (void)link_tcp_dial(target, port, now);
                //      Every place of the route over TCP as well, each at its
                //      port: the initiation below goes on each connection.
                for (positive at = 0; at < link_client.fan_count; at++)
                        (void)link_tcp_dial(link_client.fan[at].address, link_client.fan[at].port, now);
        }

        /* A failed index or entropy draw leaves no initiation.  Do not retain
           an earlier MAC, and do not read the still-uninitialized datagram in
           the failure path. */
        memory_zero(link_client.mac1, sizeof link_client.mac1);
        //      An initiation out is this session's, said where it is made: an
        //      answer or a cookie finds the session by it, and no caller can
        //      leave one out with no session behind it.
        link_client.session = s;
        link_client.ours = link_index_new();
        link_client.initiated = now;
        memory_zero(hello, sizeof hello);
        waterlink_stamp(hello, wall / 1000000000ull,
                        (p32)(wall % 1000000000ull));
        memory_copy(hello + WATERLINK_STAMP_BYTES, address_of s->conversation, 8);
        memory_copy(hello + WATERLINK_STAMP_BYTES + 8, address_of link_client.ours,
                    4);
        sent = link_client.ours &&
               system_random_fill(ephemeral, 32, 0) >= 0 &&
               waterlink_initiate(address_of link_client.noise,
                                  address_of link_self.me, s->peer, null,
                                  ephemeral, hello, datagram);
        //      Under a cookie the machine handed out, while it is good.
        link_client.cookied =
                link_client.cookie_at &&
                difference_or_zero(now, link_client.cookie_at) <
                        (p64)(WATERLINK_COOKIE_SECONDS - 5) * 1000000;
        if (sent)
        {
                if (link_client.cookied)
                        waterlink_mac2(link_client.cookie, datagram);
                memory_copy(link_client.mac1,
                            datagram + 16 + WATERLINK_INITIATE_BYTES - 16, 16);
                {
                        bipolar wrote;

                        if (greet == 2)
                                link_dial_greet(target, port);
                        wrote = link_send_to(datagram, WATERLINK_DATAGRAM, target, port);
                        if (greet == 1)
                                link_dial_greet(target, port);
                        sent = wrote >= 0;
                        if (sent)
                                link_client.sent++;
                        else
                                link_client.send_error = wrote;
                        //      The same initiation to each of the route's
                        //      other places: one machine holds the key, and
                        //      it answers from wherever it is.
                        for (positive at = 0; at < link_client.fan_count; at++)
                        {
                                struct link_place address_to other = link_client.fan + at;

                                if (link_place_same(other->address, other->port, target, port))
                                        continue;
                                wrote = link_send_to(datagram, WATERLINK_DATAGRAM,
                                                     other->address, other->port);
                                if (wrote >= 0)
                                {
                                        link_client.sent++;
                                        sent = true;
                                }
                                else
                                        link_client.send_error = wrote;
                        }
                }
        }
        crypto_forget(ephemeral, sizeof ephemeral);
        if (!sent)
        {
                crypto_forget(address_of link_client.noise,
                              sizeof link_client.noise);
                link_client.ours = 0;
        }
        return sent;
}

static p8 link_client_answer(struct link_session address_to s,
                               struct waterlink_noise address_to noise,
                               p32 ours, p8 address_to datagram,
                               positive length)
{
        struct waterlink_datagram head;
        struct waterlink_noise candidate;
        p8 send[16], receive[16];
        p32 theirs = 0;

        if (length != WATERLINK_DATAGRAM)
                return false;
        memory_copy(address_of head, datagram, 16);
        if (head.kind != WATERLINK_KIND_RESPOND || head.receiver != ours ||
            !waterlink_gate_passes(address_of link_self.me, datagram, length))
                return false;

        /* A forged answer must not advance the live transcript and spoil the
           real answer which follows it. Commit the candidate only after every
           DH and tag has verified. */
        candidate = *noise;
        if (!waterlink_answered(address_of candidate, address_of link_self.me,
                                datagram, address_of theirs) || !theirs)
        {
                //      Addressed to this key and answering this initiation,
                //      yet not made by the key the peer record names.
                link_client.unverified = true;
                crypto_forget(address_of candidate, sizeof candidate);
                return false;
        }

        waterlink_split(address_of candidate, true, send, receive);
        crypto_forget(noise, sizeof(address_to noise));
        if (s->now.live)
                s->before = s->now;
        link_keys_install(address_of s->now, send, receive, ours, theirs);
        link_keep_linked(s->peer);
        crypto_forget(send, sizeof send);
        crypto_forget(receive, sizeof receive);
        return true;
}

static p8 link_client_answered(p8 address_to datagram, positive length)
{
        //      Only for a session still open: one closed since its initiation
        //      left (a close from the far side, then its answer) has no keys
        //      to take, and its record is wiped.
        if (link_client.ours && link_client.session->used &&
            link_client_answer(link_client.session, address_of link_client.noise,
                               link_client.ours, datagram, length))
        {
                link_client.ours = 0;
                link_client.unanswered_since = 0;
                return true;
        }
        return false;
}

/*      A cookie reply to the initiation out: kept, and asked again under it
        at once if that initiation carried none -- only then, so a forged
        reply cannot keep the client initiating; otherwise the next attempt
        carries it. Either way it is an attempt. */
static p8 link_client_cookie(p8 address_to datagram, positive length, p64 now)
{
        if (!link_client.ours || !link_client.session->used ||
            !waterlink_cookie_take(link_client.session->peer, link_client.mac1,
                                   datagram, length, link_client.cookie))
                return false;
        link_client.cookie_at = now ? now : 1;
        if (!link_client.cookied)
                link_client.initiated = now > LINK_ATTEMPT ? now - LINK_ATTEMPT - 1
                                                           : 0;
        return true;
}

static p64 link_rekey_after(void)
{
        string_address text = file_environment(
            (string_address) "WATERLINK_REKEY_SECONDS");
        bipolar seconds = link_decimal(text);

        //      Sooner is always safe, and is how a test sees a rekey.
        //      WATERLINK_REKEY_SECONDS is test-only: the link lane of
        //      test/differential.py sets it, and nothing on a machine does.
        if (seconds > 0 && seconds < WATERLINK_REKEY_SECONDS)
                return (p64)seconds * 1000000;
        return (p64)WATERLINK_REKEY_SECONDS * 1000000;
}

//      The transport's two halves, made in command.c: whether /root/link.transport says modem and the modem is ready, and the
//      modem's send of a file (modem.c).
static p8 link_modem_in_use(void);
static b32 modem_send_file(string_address path);

/*
        The keeper, in the listener: a link that drops is dialled again on
        its own, with no new code. It keeps the peers paired by a code and
        the peers a session came up with while this listener ran (link_keep).
        A dial is a session under a conversation of its own, with the client
        run's initiation, once a second and LINK_KEEP_TRIES at most; one not
        answered is closed, and the next dial waits, doubling from two seconds
        to five minutes. A greeting from a kept peer makes it due at once. A
        session that is up is dialled again before its keys run out, as a
        client run dials. One dial is in progress at a time, and no peer is
        dialled while a session with it is up or being made, either way; two
        machines that dial at once keep two sessions, which is harmless.
*/

/* Whether a session with this peer is up, or being made, in either direction. */
static p8 link_keep_has(p8 address_to key)
{
        for (positive at = 0; at < link_self.sessions; at++)
        {
                struct link_session address_to s = link_self.session + at;

                if (s->used && crypto_same(s->peer, key, 32))
                        return true;
        }
        return false;
}

/*
        A peer's record names the place that answered, when it is not the one
        it names: the record's place goes to the peer's places, and the one
        that worked is the record's, so the next connect tries it first.
*/
static fn link_peer_moved(p8 address_to key, p8 address_to address, p16 port)
{
        link_peers peers;
        struct waterlink_peer address_to peer;
        //      A place of Bluetooth's is kept in link.bluetooth, never in the record (bluetooth.c).
        bipolar lock = link_bluetooth_place(address) ? -1 : link_peers_lock();

        //      Only under the lock every writer of the file takes: read and
        //      written without it, this put back a grant a link deny took
        //      away between the two.
        if (lock < 0)
                return;
        link_peers_load(address_of peers);
        peer = link_peer_keyed(address_of peers, key);
        if (peer && (peer->port != port ||
                     memory_compare(peer->address, address, 16)))
        {
                // On the server, never overwrite a peer's listening port with an ephemeral client source port.
                p16 next_port = (!link_self.server || !peer->port || port == link_port()) ? port : peer->port;

                if (peer->port && (!link_self.server || peer->port == link_port()))
                        link_place_learn(peer->key, peer->address, peer->port);
                memory_copy(peer->address, address, 16);
                peer->port = next_port;
                (void)link_peers_save(address_of peers);
        }
        link_peers_unlock(lock);
}

/* The peers the keeper keeps, as the file has them now. */
static fn link_keep_look(void)
{
        link_peers peers;

        link_peers_load(address_of peers);
        for (positive at = 0; at < LINK_PEERS_MAX; at++)
        {
                struct link_keep_entry address_to entry = link_keep + at;

                if (entry->used && !link_peer_keyed(address_of peers, entry->key))
                        entry->used = false;
        }
        for (positive at = 0; at < peers.count; at++)
                if (peers.peer[at].group &&
                    !(peers.peer[at].flags & WATERLINK_PEER_SHUT))
                        (void)link_keep_for(peers.peer[at].key, true);
}

/* The dial in progress has its answer: a dial that was not a rekey makes its
   peer one that is up, and the peer is dialled again when it drops -- not
   sooner than LINK_KEEP_FIRST after this, so a peer that drops at once is not
   dialled in a loop. */
static fn link_keep_made(p64 now)
{
        if (!link_keep_rekey)
        {
                struct link_keep_entry address_to entry =
                        link_keep_for(link_keep_dial->peer, false);
                struct link_route address_to route = link_route_for(link_keep_dial->peer, true);
                p8 kind = link_places_route(link_keep_places, link_keep_direct,
                                            link_keep_dial->address, link_keep_dial->port);

                if (link_keep_route == LINK_ROUTE_PUBLIC && kind == LINK_ROUTE_ADDRESS)
                        kind = LINK_ROUTE_PUBLIC;

                //      Whichever place answered is the record's from now on;
                //      a relay's stand-in is no place.
                if (kind == LINK_ROUTE_ADDRESS)
                        link_peer_moved(link_keep_dial->peer, link_keep_dial->address,
                                        link_keep_dial->port);
                link_keep_dial->route = kind;
                link_relay_name(link_keep_dial->address, link_keep_dial->via);
                if (route)
                {
                        link_route_worked(route, kind, link_keep_dial->via, link_route_clock());
                        (void)link_route_save(route);
                }
                if (entry)
                {
                        entry->wait = 0;
                        entry->next = now + LINK_KEEP_FIRST;
                }
        }
        link_keep_dial = null;
        link_keep_rekey = false;
        link_client.fan_count = 0;
}

/* The dial in progress has failed: its session is closed and the peer waits
   longer, unless it was a rekey, which ends and leaves its session as it is
   until its keys run out. */
static fn link_keep_fail(p64 now)
{
        struct link_session address_to s = link_keep_dial;
        struct link_keep_entry address_to entry;

        link_keep_dial = null;
        link_client.ours = 0;
        crypto_forget(address_of link_client.noise, sizeof link_client.noise);
        if (link_keep_rekey)
        {
                link_keep_rekey = false;
                return;
        }
        link_client.fan_count = 0;
        entry = link_keep_for(s->peer, false);
        {
                struct link_route address_to route = link_route_for(s->peer, true);

                if (route)
                        (void)link_route_save(route);
        }
        link_session_close(s);
        if (!entry)
                return;
        entry->wait = entry->wait
                              ? (entry->wait * 2 < LINK_KEEP_LAST ? entry->wait * 2
                                                                  : LINK_KEEP_LAST)
                              : LINK_KEEP_FIRST;
        entry->next = now + entry->wait;
}

/* Why the keeper's route failed: the client's reason, or RELAY-REFUSED when
   every relay it asked said no. */
static p8 link_keep_why(void)
{
        if (link_keep_route == LINK_ROUTE_RELAY && link_relay_fan_refused(link_client.fan, link_client.fan_count))
                return LINK_WHY_REFUSED;
        return link_client_why();
}

/* The dial's route was silent for its budget: it is said to have failed,
   and the dial goes on to the next route that has places and is due, its
   first initiation at once. False when no route is left. */
static p8 link_keep_next_route(struct link_session address_to s, p64 now)
{
        struct link_route address_to route = link_route_for(s->peer, true);
        p32 wall = link_route_clock();
        p8 have = 0;
        p8 empty = (p8)(1u << LINK_ROUTE_ADDRESS);

        if (!route)
                return false;
        link_route_failed(route, link_keep_route, link_keep_why(), wall);
        if (link_keep_place_count > link_keep_direct)
                have |= (p8)(1u << LINK_ROUTE_ADDRESS);
        if (link_relay_fan_fill(s->peer, link_keep_relays, LINK_KEEP_RELAYS))
                have |= (p8)(1u << LINK_ROUTE_RELAY);
        empty |= (p8)(1u << LINK_ROUTE_RELAY);
        link_keep_public_count = link_public_places(s->peer, link_keep_public, array_count(link_keep_public));
        if (link_keep_public_count && link_public_on())
                have |= (p8)(1u << LINK_ROUTE_PUBLIC);
        empty |= (p8)(1u << LINK_ROUTE_PUBLIC);
        for (;;)
        {
                link_keep_route = link_route_next(route, link_keep_route, have, empty,
                                                  link_public_on() ? 0 : (p8)(1u << LINK_ROUTE_PUBLIC), wall);
                if (link_keep_route == LINK_ROUTE_ADDRESS)
                {
                        link_client_place(s, link_keep_places + link_keep_direct);
                        link_client.fan = link_keep_places + link_keep_direct;
                        link_client.fan_count = link_keep_place_count - link_keep_direct;
                }
                else if (link_keep_route == LINK_ROUTE_RELAY)
                {
                        //      Through every machine up here at once: the
                        //      first that reaches it is the route.
                        positive count = link_relay_fan_fill(s->peer, link_keep_relays, LINK_KEEP_RELAYS);

                        if (!count)
                                return false;
                        link_client_place(s, link_keep_relays);
                        link_client.fan = link_keep_relays;
                        link_client.fan_count = count;
                }
                else if (link_keep_route == LINK_ROUTE_PUBLIC)
                {
                        link_client_place(s, link_keep_public);
                        link_client.fan = link_keep_public;
                        link_client.fan_count = link_keep_public_count;
                }
                else
                        return false;
                link_client.attempts = 1;
                link_client.unverified = false;
                link_client.sent = 0;
                link_client.send_error = 0;
                if (link_client_initiate(s, now))
                        return true;
                link_route_failed(route, link_keep_route, link_keep_why(), wall);
        }
}

/* Starts a dial on the session s, a new one or a rekey, with its first
   initiation. False when that could not be sent. */
static p8 link_keep_begin(struct link_session address_to s, p64 now, p8 rekey)
{
        link_keep_dial = s;
        link_keep_rekey = rekey;
        link_client.attempts = 1;
        link_client.ours = 0;
        link_client_fresh_place();
        if (rekey)
                link_client.fan_count = 0;
        else
                link_client.cookie_at = 0;
        return link_client_initiate(s, now);
}

/* A dial to the first kept peer that is due and has no session: the session
   is taken, the peer's own address and name are put in it, and the first
   initiation goes at once. */
static fn link_keep_dial_new(p64 now)
{
        link_peers peers;

        for (positive at = 0; at < LINK_PEERS_MAX && !link_keep_dial; at++)
        {
                struct link_keep_entry address_to entry = link_keep + at;
                struct waterlink_peer address_to peer;
                struct link_session address_to s = null;

                if (!entry->used || entry->next > now || link_keep_has(entry->key))
                        continue;
                link_peers_load(address_of peers);
                peer = link_peer_keyed(address_of peers, entry->key);
                if (!peer || (peer->flags & WATERLINK_PEER_SHUT))
                {
                        entry->used = false;
                        continue;
                }
                if (!peer->port || !(peer->group || entry->linked))
                {
                        entry->next = now + LINK_KEEP_LOOK;
                        continue;
                }
                s = link_session_free();
                if (!s || !link_session_open(s))
                {
                        entry->next = now + LINK_KEEP_LOOK;
                        continue;
                }
                //      Direct first: the record's place, and the record's
                //      address at the link port too.
                link_keep_place_count = link_places_for(peer->key, peer->address,
                                                        peer->port, link_keep_places);
                link_keep_direct = link_places_direct(link_keep_places, link_keep_place_count);
                link_keep_route = LINK_ROUTE_DIRECT;
                {
                        struct link_route address_to route = link_route_for(peer->key, true);

                        if (route)
                                link_route_begin(route);
                }
                memory_copy(s->address, link_keep_places[0].address, 16);
                s->port = link_keep_places[0].port;
                link_client.fan = link_keep_places + 1;
                link_client.fan_count = link_keep_direct - 1;
                memory_copy(s->peer, peer->key, 32);
                memory_copy(s->name, peer->name, WATERLINK_NAME_MAX);
                s->dialed = true;
                if (system_random_fill(address_of s->conversation, 8, 0) < 0)
                {
                        link_session_close(s);
                        entry->next = now + LINK_KEEP_LOOK;
                        continue;
                }
                if (!link_keep_begin(s, now, false) && !link_keep_next_route(s, now))
                        link_keep_fail(now);
        }
}

/*
        The keeper's turn: the dial in progress, a rekey when a session that
        was dialled is due for one, or a new dial when a kept peer is due.
        Returns when it next wants a turn.
*/
static p64 link_keep_turn(p64 now)
{
        if (!link_keep_looked || difference_or_zero(now, link_keep_looked) >= LINK_KEEP_LOOK)
        {
                link_keep_looked = now ? now : 1;
                link_keep_look();
        }

        if (link_keep_dial)
        {
                struct link_session address_to s = link_keep_dial;

                if (!s->used)
                {
                        link_keep_dial = null;
                        link_keep_rekey = false;
                        link_client.ours = 0;
                }
                else if (!link_client.ours)
                        link_keep_made(now);
                else if (difference_or_zero(now, link_client.initiated) < LINK_ATTEMPT)
                        return link_client.initiated + LINK_ATTEMPT;
                else
                {
                        if (link_client.attempts < LINK_KEEP_TRIES)
                        {
                                link_client.attempts++;
                                if (link_client_initiate(s, now))
                                        return link_client.initiated + LINK_ATTEMPT;
                        }
                        //      The route was silent for its budget: the next
                        //      one, while there is one.
                        if (!link_keep_rekey && link_keep_next_route(s, now))
                                return link_client.initiated + LINK_ATTEMPT;
                        link_keep_fail(now);
                }
        }

        for (positive at = 0; at < link_self.sessions && !link_keep_dial; at++)
        {
                struct link_session address_to s = link_self.session + at;

                if (s->used && s->dialed && s->now.live &&
                    difference_or_zero(now, s->now.made) >= link_rekey_after())
                {
                        if (!link_keep_begin(s, now, true))
                                link_keep_fail(now);
                }
        }
        if (!link_keep_dial)
                link_keep_dial_new(now);
        if (link_keep_dial)
                return link_client.initiated + LINK_ATTEMPT;
        return now + LINK_KEEP_LOOK;
}

/*
        A client run's relay route, a step at a time. Each machine linked
        here besides the one dialled, with a place, is asked in turn, at most
        LINK_RELAYS_ASKED of them: a session with it is made on the client's
        second session at its record's place (phase 1), and once that is up
        the dial goes on through it (phase 2). A relay that does not answer,
        says no, or does not get through for LINK_PLACE_ATTEMPTS is let go
        and the next is asked. True while the route is still trying.
*/
#define LINK_RELAYS_ASKED 4

typedef struct
{
        positive next;   // the next of the peers to ask
        positive asked;  // relays asked
        positive refused;
        p8 phase;        // 0 none, 1 dialling the relay, 2 dialling through it
} link_client_relaying;

static fn link_client_relay_drop(struct link_session address_to relay)
{
        if (!relay->used)
                return;
        link_session_end(relay, true);
        link_session_close(relay);
}

static p8 link_client_relay_turn(struct link_session address_to s, struct link_session address_to relay,
                                 link_peers address_to peers, link_client_relaying address_to state, p64 now)
{
        for (;;)
        {
                if (!state->phase)
                {
                        struct waterlink_peer address_to candidate = null;
                        struct link_place place;

                        link_client_relay_drop(relay);
                        while (state->next < peers->count && !candidate)
                        {
                                struct waterlink_peer address_to look = peers->peer + state->next++;

                                if (!crypto_same(look->key, s->peer, 32) && look->port &&
                                    !(look->flags & WATERLINK_PEER_SHUT) && link_address_unicast(look->address))
                                        candidate = look;
                        }
                        if (!candidate || state->asked >= LINK_RELAYS_ASKED || !link_session_open(relay))
                                return false;
                        state->asked++;
                        memory_copy(relay->peer, candidate->key, 32);
                        memory_copy(relay->name, candidate->name, WATERLINK_NAME_MAX);
                        relay->route = LINK_ROUTE_DIRECT;
                        if (system_random_fill(address_of relay->conversation, 8, 0) < 0)
                                return false;
                        memory_zero(address_of place, sizeof place);
                        memory_copy(place.address, candidate->address, 16);
                        place.port = candidate->port;
                        link_client_place(relay, address_of place);
                        link_client.attempts = 1;
                        link_client.unverified = false;
                        state->phase = 1;
                        if (link_client_initiate(relay, now))
                                return true;
                        link_relay_say(relay->name, "(could not be asked)");
                        state->phase = 0;
                        continue;
                }
                if (state->phase == 1)
                {
                        if (relay->now.live && !link_client.ours)
                        {
                                bipolar slot = link_relay_slot_for(relay->peer, s->peer);
                                struct link_place place;

                                if (slot < 0)
                                        return false;
                                link_relay_slots[slot].refused = 0;
                                memory_zero(address_of place, sizeof place);
                                link_relay_place((positive)slot, place.address, address_of place.port);
                                link_client_place(s, address_of place);
                                link_client.attempts = 1;
                                link_client.unverified = false;
                                state->phase = 2;
                                if (link_client_initiate(s, now))
                                        return true;
                                link_relay_say(relay->name, "(nothing could be sent through it)");
                                state->phase = 0;
                                continue;
                        }
                        if (link_client.ours && difference_or_zero(now, link_client.initiated) < LINK_ATTEMPT)
                                return true;
                        if (link_client.attempts < LINK_PLACE_ATTEMPTS)
                        {
                                link_client.attempts++;
                                if (link_client_initiate(relay, now))
                                        return true;
                        }
                        link_relay_say(relay->name, "(did not answer here)");
                        state->phase = 0;
                        continue;
                }
                {
                        bipolar slot = link_relay_slot_of(s->address);

                        if (slot >= 0 && link_relay_slots[slot].refused)
                        {
                                state->refused++;
                                link_relay_say(relay->name, link_relay_slots[slot].refused == LINK_RELAY_FULL
                                                                    ? "(refused: it relays as many as it will)"
                                                                    : "(refused: it has no link to it)");
                                state->phase = 0;
                                continue;
                        }
                        if (link_client.ours && difference_or_zero(now, link_client.initiated) < LINK_ATTEMPT)
                                return true;
                        if (link_client.attempts < LINK_PLACE_ATTEMPTS)
                        {
                                link_client.attempts++;
                                if (link_client_initiate(s, now))
                                        return true;
                        }
                        link_relay_say(relay->name, "(asked, and nothing answered through it)");
                        state->phase = 0;
                }
        }
}

/*      The routes a dial tried and why each failed, a line each (command.c,
        which has the probes that tell LISTENER-OFF and NO-ROUTE from silence,
        and the subnets that tell NET-SUBNET). */
static fn link_routes_failed_say(string_address name, struct link_route address_to route,
                                 const struct link_place address_to places, positive count,
                                 positive direct);

static b32 link_client_run(string_address name, p8 kind,
                           string_address address_to words, positive count)
{
        system_poll_descriptor watch[3 + 5 + 1 + 1 + LINK_TCP_MOST];
        p8 address_to quiet[3 + 5 + 1 + 1 + LINK_TCP_MOST];
        p8 signals_quiet = false;
        link_peers peers;
        struct waterlink_peer address_to peer;
        struct link_session address_to s = link_self.session;
        struct link_place places[LINK_PLACES_PER_PEER];
        positive place_count;
        positive direct = 0;
        p8 route_on = LINK_ROUTE_DIRECT; // the route the dial is on
        struct link_route address_to route = null;
        struct link_place bluetooth[LINK_BLUETOOTH_PLACES]; // the last carrier's places, after every route
        positive bluetooth_count = 0;
        p8 bluetooth_on = false; // the dial is on Bluetooth's places
        //      The public route's: where the machine said it is on the internet.
        struct link_place public_places[2];
        positive public_count = 0;
        //      The relay route's: the client's second session is a relay's.
        struct link_session address_to relay = link_self.session + 1;
        link_client_relaying relaying = {0};
        //      A pad's request is its description, which is a frame.
        static p8 request[LINK_REQUEST_MOST + 64];
        positive request_length = 0;
        bipolar input = kind == LINK_KIND_PULL || kind == LINK_KIND_LOG ||
                                        kind == LINK_KIND_PAD || kind == LINK_KIND_BENCH ||
                                        kind == LINK_KIND_SYNC
                                ? -1
                                : 0;
        p64 rekey_after = link_rekey_after();
        p8 asked = false;
        p8 input_waiting = true;
        bipolar signals;
        b32 stopped = 0;
        b32 answer = LINK_FAILED;

        link_client.sent = 0;
        link_client.send_error = 0;
        link_client.unverified = false;

        //      Every send reads the transport once, here. The audio modem takes a push, a file over the sound card to the
        //      receiver, which writes it where it chooses, so the machine and the path are not used; it sends nothing back, so
        //      the other kinds, which wait for an answer, are refused while it is the transport.
        if (link_modem_in_use())
        {
                if (kind != LINK_KIND_PUSH)
                        return host_refuse("the transport is the audio modem, "
                                           "which only carries a push: moonwater "
                                           "link transport network makes the "
                                           "network the transport\n");
                host_say(log, host_label "the transport is the audio modem: %s "
                                          "goes over the sound card, not to %s, "
                                          "and %s is not used\n",
                         words[0], name, words[1]);
                return modem_send_file(words[0]);
        }

        if (link_identity(address_of link_self.me, false) < 0)
                return host_refuse("this machine has no link key; "
                                   "moonwater link on makes one\n");
        scope_exit({
                crypto_forget(address_of link_self.me, sizeof link_self.me);
                crypto_forget(address_of link_client, sizeof link_client);
                crypto_forget(link_inbound, sizeof link_inbound);
                crypto_forget(address_of link_nearby, sizeof link_nearby);
        });
        //      The groups an unanswered initiation greets under (link_dial_greet).
        link_dial_groups();

        link_peers_load(address_of peers);
        peer = link_peer_named(address_of peers, name);
        if (!peer)
                return host_refuse("no peer is called %s\n", name);
        if (peer->flags & WATERLINK_PEER_OFF)
                return host_refuse("%s is switched off: moonwater link on %s\n", name, name);
        if (!peer->port)
                return host_refuse("%s has no address: moonwater link add "
                                   "it again with one\n",
                                   name);
        place_count = link_places_for(peer->key, peer->address, peer->port,
                                      places);
        //      Bluetooth's places alone, or kept for after every route, as the
        //      transport says (bluetooth.c): none of the routes, so none is counted.
        place_count = link_bluetooth_places(peer->key, places, place_count, bluetooth,
                                            address_of bluetooth_count);
        if (!place_count)
                return host_refuse("%s has no Bluetooth address, and the transport is bluetooth: "
                                   "moonwater link bluetooth %s AA:BB:CC:DD:EE:FF\n", name, name);
        bluetooth_on = link_bluetooth_place(places[0].address);
        direct = link_places_direct(places, place_count);
        route = bluetooth_on ? null : link_route_for(peer->key, true);
        if (route)
                link_route_begin(route);

        //      The request, before anything is sent: a command that cannot be
        //      asked for is refused here.
        request[request_length++] = link_kind_asks[kind];
#if !defined(MACOS)
        if (kind == LINK_KIND_PAD)
        {
                memory_copy(request, link_pad_out.description, link_pad_out.described);
                request_length = link_pad_out.described;
        }
#endif
        if (kind == LINK_KIND_PUSH || kind == LINK_KIND_PULL)
        {
                //      words: the source, then where it goes.
                string_address far = kind == LINK_KIND_PUSH ? words[1] : words[0];
                positive length = string_length(far);

                if (!length || length >= LINK_PATH_MOST)
                        return host_refuse("%s is not a path the far side "
                                           "can take\n",
                                           far);
                if (kind == LINK_KIND_PUSH)
                {
                        file_facts facts;
                        p32 mode;
                        bipolar packed;

                        input = system_open_at(AT_FDCWD, words[0],
                                               FILE_READ | O_CLOEXEC);
                        return_if(input < 0, host_fail(words[0], input));
                        mode = file_look(input, (string_address) "",
                                         AT_EMPTY_PATH, address_of facts)
                                       ? facts.mode & 0777
                                       : 0644;
                        memory_copy(request + request_length, address_of mode, 4);
                        request_length += 4;
                        //      The file goes packed with the dictionary when it can be packed, and
                        //      raw when it cannot: the request says which, and the id of the
                        //      dictionary it was packed with, which the far side checks.
                        packed = push_pack_stage(words[0], input);
                        if (packed >= 0)
                        {
                                system_close(input);
                                input = packed;
                        }
                        request[request_length++] = packed >= 0 ? PUSH_FORMAT_DICTIONARY
                                                                : PUSH_FORMAT_RAW;
                        network_store_32(request + request_length, PUSH_DICTIONARY_ID);
                        request_length += 4;
                }
                else if (string_length(words[1]) >= sizeof s->whole ||
                         string_length(words[1]) + 28 > sizeof s->part)
                        return host_refuse("%s is too long a name\n", words[1]);
                memory_copy(request + request_length, far, length);
                request_length += length;
        }
        else if (kind == LINK_KIND_SHELL)
        {
                string_address term = file_environment((string_address) "TERM");

                (void)link_size_pack(request + request_length);
                request_length += 4;
                if (term && string_length(term) < 32)
                {
                        memory_copy(request + request_length, term,
                                    string_length(term));
                        request_length += string_length(term);
                }
        }
        else if (kind == LINK_KIND_RUN)
                for (positive at = 0; at < count; at++)
                {
                        positive length = string_length(words[at]);

                        if (request_length + length + 1 > LINK_REQUEST_MOST)
                                return host_refuse("the command is longer than "
                                                   "%u bytes, the most one "
                                                   "argument to sh -c may be\n",
                                                   LINK_REQUEST_MOST);
                        if (at)
                                request[request_length++] = ' ';
                        memory_copy(request + request_length, words[at],
                                    length);
                        request_length += length;
                }

        link_self.socket = link_socket_open(0, false);
        if (link_self.socket < 0)
        {
                if (input > 2)
                        system_close(input);
                return host_fail("a socket", link_self.socket);
        }
        scope_exit({
                socket_close((b32)link_self.socket);
                link_self.socket = -1;
        });
        link_self.gso = LINK_GSO;
        link_tcp_self.client = true;
        //      The client greets nothing on the local link (only the place it
        //      dials, link_dial_greet). Left at zero, the wait watched
        //      descriptor 0, standard input, as the greeting socket, and an
        //      input at its end or on a file woke it at once, every turn.
        link_nearby.lan.socket = -1;
        link_keepalive = (p64)discovery_keepalive_seconds() * 1000000ull;
        if (!link_session_open(s))
        {
                if (input > 2)
                        system_close(input);
                return host_fail("memory", -ENOMEM);
        }
        scope_exit(link_session_close(s));
        scope_exit(link_client_relay_drop(relay));
        link_relay_said[0] = 0;
        memory_copy(s->peer, peer->key, 32);
        memory_copy(s->name, peer->name, WATERLINK_NAME_MAX);
        //      A bench's or a sync's own state, and the words it takes (sync.c).
        if (kind == LINK_KIND_BENCH && !link_app_client_bench(s, words, count))
                return 2;
        if (kind == LINK_KIND_SYNC &&
            !link_app_client_sync(s, words, count, request, address_of request_length))
                return 2;
        //      Its first place, which is the record's at a port a listener is on.
        memory_copy(s->address, places[0].address, 16);
        s->port = places[0].port;
        s->kind = kind;
        s->mode = 0644;
        //      Direct: the record's place, and its address at the link port
        //      with each initiation.
        link_client.fan = places + 1;
        link_client.fan_count = direct - 1;
        if (system_random_fill(address_of s->conversation, 8, 0) < 0)
        {
                if (input > 2)
                        system_close(input);
                return host_fail("randomness", -EIO);
        }

        //      Input is read once the machine has said yes to the request.
        //      Neither it nor what comes back is ever waited on.
        link_stream_own(s->reads, input, LINK_KEY_INPUT,
                        WATERLINK_FRAME_DURABLE |
                                (kind == LINK_KIND_SHELL ? WATERLINK_FRAME_URGENT
                                                         : 0),
                        FILE_READ);
        s->reads[0].done = true;
        //      A pad has no output: what comes back is its force feedback.
#if !defined(MACOS)
        if (kind == LINK_KIND_PAD)
                s->pad = address_of link_pad_out;
        else
#endif
        {
                link_stream_own(s->writes, 1, LINK_KEY_OUTPUT, 0, O_WRONLY);
                link_stream_own(s->writes + 1, 2, LINK_KEY_ERROR, 0, O_WRONLY);
        }
#if defined(MACOS)
        scope_exit(link_stdio_restore());
#endif
        signals = link_signals_open(true);
        scope_exit(link_signals_close(signals));

        for (;;)
        {
                p64 now = link_self.now = link_now();
                p64 wake;

                if (signals >= 0 && !signals_quiet)
                {
                        link_signals_take(signals, address_of stopped);
                        signals_quiet = true;
                }

                if (!s->now.live)
                {
                        if (route_on == LINK_ROUTE_RELAY || !link_client.ours ||
                            difference_or_zero(now, link_client.initiated) >= LINK_ATTEMPT)
                        {
                                p8 place[64];
                                positive budget = route_on == LINK_ROUTE_DIRECT
                                                          ? LINK_ATTEMPTS
                                                          : LINK_PLACE_ATTEMPTS;
                                p8 spent = link_client.attempts >= budget;

                                //      An initiation that could not be sent
                                //      spends its route at once: no route is
                                //      not a datagram lost. The relay route
                                //      keeps its own count, relay by relay.
                                if (route_on == LINK_ROUTE_RELAY)
                                        spent = !link_client_relay_turn(s, relay, address_of peers,
                                                                         address_of relaying, now);
                                else if (!spent)
                                {
                                        link_client.attempts++;
                                        spent = !link_client_initiate(s, now);
                                }
                                //      The route was silent for its whole
                                //      budget: the next that has places and
                                //      is due, each initiation to all of them.
                                while (spent && route && route_on < LINK_ROUTES)
                                {
                                        p8 have = place_count > direct ? (p8)(1u << LINK_ROUTE_ADDRESS) : 0;
                                        p32 wall = link_route_clock();

                                        //      Another machine linked here is a relay to ask.
                                        for (positive at = 0; at < peers.count; at++)
                                                if (!crypto_same(peers.peer[at].key, s->peer, 32) && peers.peer[at].port &&
                                                    !(peers.peer[at].flags & WATERLINK_PEER_SHUT))
                                                        have |= (p8)(1u << LINK_ROUTE_RELAY);
                                        //      Its public address, while link public is on.
                                        public_count = link_public_places(s->peer, public_places,
                                                                          array_count(public_places));
                                        if (public_count && link_public_on())
                                                have |= (p8)(1u << LINK_ROUTE_PUBLIC);
                                        link_route_failed(route, route_on,
                                                          route_on == LINK_ROUTE_RELAY && relaying.refused &&
                                                                          relaying.refused == relaying.asked
                                                                  ? LINK_WHY_REFUSED
                                                                  : link_client_why(),
                                                          wall);
                                        route_on = link_route_next(route, route_on, have,
                                                                   (p8)((1u << LINK_ROUTE_ADDRESS) | (1u << LINK_ROUTE_RELAY) |
                                                                        (1u << LINK_ROUTE_PUBLIC)),
                                                                   link_public_on() ? 0 : (p8)(1u << LINK_ROUTE_PUBLIC), wall);
                                        link_client.unverified = false;
                                        link_client.sent = 0;
                                        link_client.send_error = 0;
                                        link_client.attempts = 1;
                                        if (route_on == LINK_ROUTE_ADDRESS)
                                        {
                                                link_client_place(s, places + direct);
                                                link_client.fan = places + direct;
                                                link_client.fan_count = place_count - direct;
                                                spent = !link_client_initiate(s, now);
                                        }
                                        else if (route_on == LINK_ROUTE_RELAY)
                                        {
                                                link_client.fan_count = 0;
                                                link_client.ours = 0;
                                                spent = !link_client_relay_turn(s, relay, address_of peers,
                                                                                 address_of relaying, now);
                                        }
                                        else if (route_on == LINK_ROUTE_PUBLIC)
                                        {
                                                link_client_relay_drop(relay);
                                                link_client_place(s, public_places);
                                                link_client.fan = public_places;
                                                link_client.fan_count = public_count;
                                                spent = !link_client_initiate(s, now);
                                        }
                                        else
                                                break;
                                }
                                //      After every route, the machine's Bluetooth places, the
                                //      last carrier (bluetooth.c): none of the routes, so none
                                //      is counted or kept for it.
                                if (spent && link_bluetooth_last(bluetooth, bluetooth_count, address_of bluetooth_on))
                                {
                                        route_on = LINK_ROUTES;
                                        link_client_place(s, bluetooth);
                                        link_client.fan = bluetooth + 1;
                                        link_client.fan_count = bluetooth_count - 1;
                                        link_client.unverified = false;
                                        link_client.sent = 0;
                                        link_client.send_error = 0;
                                        link_client.attempts = 1;
                                        spent = !link_client_initiate(s, now);
                                }
                                if (spent)
                                {
                                        link_place_text(places[0].address, places[0].port,
                                                        place);
                                        string_format(log_error,
                                                      host_label "%s did not "
                                                                 "answer at %s: "
                                                                 "%s\n",
                                                      name,
                                                      (string_address)place,
                                                      link_reason_text(
                                                              link_client_reason()));
                                        if (route)
                                        {
                                                link_routes_failed_say(name, route, places,
                                                                       place_count, direct);
                                                (void)link_route_save(route);
                                        }
                                        log_flush();
                                        break;
                                }
                        }
                }
                else if (!asked)
                {
                        p8 reached = bluetooth_on ? LINK_ROUTE_NONE
                                               : link_places_route(places, direct, s->address, s->port);

                        //      Off every place it was heard at, on the public route: its public address.
                        if (route_on == LINK_ROUTE_PUBLIC && reached == LINK_ROUTE_ADDRESS)
                                reached = LINK_ROUTE_PUBLIC;

                        link_client.fan_count = 0;
                        s->route = reached;
                        if (route && reached)
                        {
                                link_route_worked(route, reached, null, link_route_clock());
                                (void)link_route_save(route);
                        }
                        if (bluetooth_on)
                                link_bluetooth_answered(name, s->address, s->port);
                        else if (reached == LINK_ROUTE_RELAY)
                        {
                                memory_copy(s->via, relay->name, WATERLINK_NAME_MAX);
                                if (route)
                                {
                                        link_route_worked(route, reached, s->via, link_route_clock());
                                        (void)link_route_save(route);
                                }
                                host_say(log, host_label "%s answered through %s: linked via relay %s\n",
                                         name, (string_address)relay->name, (string_address)relay->name);
                        }
                        else if (reached != LINK_ROUTE_DIRECT)
                        {
                                p8 answered_at[64];

                                //      Not the place the record names: the
                                //      place that answered is kept first.
                                link_place_text(s->address, s->port, answered_at);
                                host_say(log, host_label "%s answered at %s, "
                                                         "not at the place "
                                                         "its record names: "
                                                         "linked via %s%s\n",
                                         name, (string_address)answered_at,
                                         link_route_names[reached],
                                         link_tcp_for(s->address, s->port) ? " over tcp" : "");
                                link_peer_moved(s->peer, s->address, s->port);
                        }
                        else if (link_tcp_for(s->address, s->port))
                        {
                                p8 answered_at[64];

                                //      UDP was not answered and TCP was: said,
                                //      since it is the carrier from now on.
                                link_place_text(s->address, s->port, answered_at);
                                host_say(log, host_label "%s answered at %s over tcp: linked via direct\n",
                                         name, (string_address)answered_at);
                        }
                        if (kind == LINK_KIND_PULL)
                        {
                                //      Private until it is whole and its
                                //      mode is the far file's.
                                bipolar part = link_part_open(
                                        words[1], string_length(words[1]),
                                        s->part, sizeof s->part, 0600);

                                if (part < 0)
                                {
                                        answer = host_fail((string_address)s->part,
                                                           part);
                                        s->part[0] = 0;
                                        break;
                                }
                                string_copy_bounded((string_address)s->whole, words[1],
                                                    sizeof s->whole);
                                link_stream_close(s, s->writes);
                                link_stream_set(s->writes, part,
                                                LINK_KEY_OUTPUT, 0);
                        }
                        if (!link_request_post(s->link, request, request_length, now))
                        {
                                answer = host_refuse("the request could not be queued\n");
                                break;
                        }
                        if (kind == LINK_KIND_SHELL)
                                link_terminal_raw = edit_terminal_raw();
                        asked = true;
                }
                else if (difference_or_zero(now, s->now.made) >= rekey_after &&
                         (!link_client.ours ||
                          difference_or_zero(now, link_client.initiated) > LINK_ATTEMPT) &&
                         !link_client_initiate(s, now))
                        break;

                //      An up link that has heard nothing for LINK_QUIET is tried
                //      again, from both known addresses, a wait longer each
                //      time, until LINK_RETRIES or LINK_DEAD ends it. A heard
                //      datagram starts the count again.
                if (s->now.live && asked && difference_or_zero(now, s->heard) <= LINK_QUIET)
                        link_client.retries = 0;
                else if (s->now.live && asked && link_client.retries < LINK_RETRIES &&
                         difference_or_zero(now, s->heard) > LINK_QUIET &&
                         (!link_client.ours ||
                          difference_or_zero(now, link_client.initiated) >= link_client.gap))
                {
                        link_client.gap = LINK_ATTEMPT << link_client.retries;
                        link_client.retries++;
                        (void)link_client_initiate(s, now);
                }

                if (input_waiting && s->answered && !s->refused)
                {
                        s->reads[0].done = s->reads[0].fd < 0;
                        input_waiting = false;
                }

                //      A window's new size replaces the one not yet sent; ^C
                //      with no terminal goes to the command.
                if (stopped == 28)
                {
                        p8 packed[4];

                        stopped = 0;
                        if (link_size_pack(packed))
                                (void)link_post(s, LINK_KEY_SIZE,
                                                WATERLINK_FRAME_REPLACEABLE |
                                                        WATERLINK_FRAME_URGENT,
                                                'W', packed, 4);
                }
                else if (stopped == 2 && kind == LINK_KIND_RUN)
                {
                        p8 signal = 2;

                        stopped = 0;
                        (void)link_post(s, LINK_KEY_SIGNAL,
                                        WATERLINK_FRAME_DURABLE |
                                                WATERLINK_FRAME_URGENT,
                                        'K', address_of signal, 1);
                }
                else if (stopped)
                {
                        link_session_end(s, true);
                        answer = 128 + stopped;
                        break;
                }

                if (s->refused)
                {
                        link_session_end(s, true);
#if !defined(MACOS)
                        if (s->pad)
                        {
                                string_copy_bounded((string_address)s->pad->note.why,
                                                    (string_address)s->refusal,
                                                    sizeof s->pad->note.why);
                                s->pad->note.state = LINK_PAD_REFUSED;
                        }
#endif
                        edit_terminal_restore();
                        link_terminal_raw = false;
                        string_format(log_error, host_label "%s: %s\n", name,
                                      (string_address)s->refusal);
                        log_flush();
                        break;
                }
                //      A stream that failed ends the session, and the command
                //      behind it with the hangup: a reader that went away
                //      (`link run b yes | head -c 10`) stops what fills it
                //      as it would a command run here, and an input that
                //      cannot be read is not an input that ended.
                {
                        struct link_stream address_to broken =
                                s->reads[0].error < 0    ? s->reads
                                : s->writes[0].error < 0 ? s->writes
                                : s->writes[1].error < 0 ? s->writes + 1
                                                         : null;

                        if (broken)
                        {
                                string_address what = (string_address) "standard error";

                                if (broken == s->reads)
                                        what = kind == LINK_KIND_PUSH
                                                       ? words[0]
                                                       : (string_address) "standard input";
                                else if (broken == s->writes)
                                        what = kind == LINK_KIND_PULL
                                                       ? words[1]
                                                       : (string_address) "standard output";
                                link_session_end(s, true);
                                edit_terminal_restore();
                                link_terminal_raw = false;
                                if (broken->error != -EPIPE)
                                        (void)host_fail(what, broken->error);
                                answer = broken == s->reads        ? LINK_FAILED
                                         : broken->error == -EPIPE ? 128 + 13
                                                                   : 1;
                                break;
                        }
                }
                //      A pad's session ends when the pad goes, or the far side
                //      stops asking for its clock (it has no pad of it: a
                //      listener that started again); the sender tries again.
                if (s->pad && (s->pad->gone || s->pad->deaf))
                {
                        link_session_end(s, true);
                        break;
                }
                //      A bench or a sync whose work is over, with its status.
                if (s->app && s->app->done)
                {
                        link_session_flush(s, now);
                        link_session_end(s, true);
                        answer = s->app->status;
                        break;
                }
                if (!s->pad && s->writes[0].done &&
                    (kind == LINK_KIND_SHELL || kind == LINK_KIND_PUSH ||
                     s->writes[1].done))
                {
                        //      Acknowledge what ended it, then say goodbye.
                        link_session_flush(s, now);
                        link_session_end(s, true);
                        answer = s->status;
                        break;
                }
                if (s->now.live &&
                    (difference_or_zero(now, s->heard) > LINK_DEAD || s->finished))
                {
                        edit_terminal_restore();
                        link_terminal_raw = false;
                        string_format(log_error,
                                      s->finished
                                              ? host_label "%s closed the link\n"
                                              : host_label "the link to %s was "
                                                           "lost\n",
                                      name);
                        log_flush();
                        break;
                }

                wake = link_sessions_turn(now);
                if (link_client.ours &&
                    link_client.initiated + LINK_ATTEMPT < wake)
                        wake = link_client.initiated + LINK_ATTEMPT;
                link_wait(watch, quiet,
                          link_sessions_watch(watch, quiet, signals,
                                              address_of signals_quiet),
                          wake, now);
                link_tcp_turn(link_self.now = link_now());
                if (!link_self.socket_quiet)
                        link_receive_all(link_self.now = link_now());
        }

        //      The goodbye said, on whichever carrier it went.
        for (positive at = 0; at < LINK_TCP_MOST; at++)
                link_tcp_write(link_tcp_self.conn + at, link_now());
        link_tcp_close_all();
        edit_terminal_restore();
        link_terminal_raw = false;
        crypto_forget(address_of link_client.noise, sizeof link_client.noise);

        //      A pulled file is only there under its name once it is whole.
        link_gather_settle(s);
        if (kind == LINK_KIND_PULL && s->part[0])
        {
                if (!answer && !s->failed &&
                    system_call_2(syscall(fchmod), (positive)s->writes[0].fd,
                                  s->mode & ~file_umask()) >= 0 &&
                    system_call_1(syscall(fsync), (positive)s->writes[0].fd) >= 0 &&
                    link_part_publish(s->writes[0].fd, s->part, s->whole))
                        s->part[0] = 0;
                else if (!answer)
                        answer = 1;
        }
        if (rekey_after < (p64)WATERLINK_REKEY_SECONDS * 1000000)
        {
                string_format(log_error, host_label "keyed %p times\n",
                              (positive)s->keyings);
                log_flush();
        }
        return answer;
}

/*      Everything of the link a copy of the listener holds, gone: each
        session's frames unmapped, then the key, the cookies' secret, the
        sessions with their keys, the groups with theirs, the initiation out
        and the datagrams last opened where they lay. Nothing here closes a
        descriptor: the caller keeps the ones it needs and closes the rest. */
static fn link_secrets_forget(void)
{
        for (positive at = 0; at < link_self.sessions; at++)
                if (link_self.session[at].used && link_self.session[at].link)
                {
                        link_unmap_grown(link_self.session[at].link);
                        system_call_2(syscall(munmap),
                                      (positive)link_self.session[at].link,
                                      sizeof(struct waterlink_link));
                }
        crypto_forget(link_self.session, link_self.sessions * sizeof(struct link_session));
        crypto_forget(link_self.state.open, link_self.sessions_most * sizeof(link_open_entry));
        crypto_forget(address_of link_self, sizeof link_self);
        crypto_forget(address_of link_nearby, sizeof link_nearby);
        crypto_forget(address_of link_client, sizeof link_client);
        crypto_forget(link_inbound, sizeof link_inbound);
}

/*
        Non-blocking client API for LINK_KIND_FS sessions, driven from a UI
        event loop (files_tick) without blocking. Multiple sessions may be open
        concurrently against different peers using link_self.session[].
*/
struct link_fs_client {
        p8 used;
        p8 state; // LINK_FS_*
        p8 asked;
        p8 peer_name[WATERLINK_NAME_MAX];
        p8 peer_key[32];
        struct link_session address_to session;
        struct link_place places[LINK_PLACES_PER_PEER];
        positive place_count, tried;
        p32 next_req_id;
        struct link_fs_buf out;
        struct link_fs_buf in;
        positive reply_consume;
        p8 refusal[128];
};

static p8 link_fs_client_take(struct link_session address_to s,
                              p8 address_to payload, positive length)
{
        struct link_fs_client address_to c = s->fs_client;

        if (!c || !c->used)
                return true;
        return link_fs_buf_append(address_of c->in, payload, length);
}

static p8 link_fs_ensure_socket(void)
{
        if (link_self.socket > 0)
                return true;
        if (link_identity(address_of link_self.me, false) < 0)
                return false;
        link_self.socket = link_socket_open(0, false);
        if (link_self.socket < 0)
                return false;
        link_self.gso = LINK_GSO;
        link_self.server = false;
        link_tcp_self.client = true;
        link_dial_groups();
        link_nearby.lan.socket = -1;
        link_keepalive = (p64)discovery_keepalive_seconds() * 1000000ull;
        return true;
}

static fn link_fs_add_place(struct link_fs_client address_to c,
                            const p8 address_to key,
                            const p8 address_to address, p16 port)
{
        struct link_place cand;

        if (!port || c->place_count >= LINK_PLACES_PER_PEER)
                return;
        memory_zero(address_of cand, sizeof cand);
        memory_copy(cand.key, key, 32);
        memory_copy(cand.address, address, 16);
        cand.port = port;
        if (!link_place_known(c->places, c->place_count, address_of cand))
                c->places[c->place_count++] = cand;
}

static b32 link_fs_open(struct link_fs_client address_to c,
                        string_address peer_name)
{
        link_peers peers;
        link_state st;
        struct waterlink_peer address_to peer;
        struct link_session address_to s = null;

        memory_zero(c, sizeof *c);
        if (!peer_name || !peer_name[0] || !link_fs_ensure_socket())
                return false;
        link_peers_load(address_of peers);
        peer = link_peer_named(address_of peers, peer_name);
        if (!peer || (peer->flags & WATERLINK_PEER_SHUT))
                return false;
        /*      The places, the likeliest first: where the machine is heard
                now (its sessions open here, its greetings), at the port its
                listener takes; then the record's place, the record's address
                at that port, and the places it was heard at before, newest
                first (link_places_for). The record's port is where the
                machine last spoke from, a client's port when it last dialled
                here (a Mac's moonwater link): nothing listens there, and a
                Mac tried there first was never reached. */
        {
                p16 listen_port = link_port();
                struct link_place known[LINK_PLACES_PER_PEER];
                positive count;

                if (link_state_load(address_of st))
                {
                        for (p32 j = 0; j < st.open_count; j++)
                                if (crypto_same(st.open[j].key, peer->key, 32) && st.open[j].port)
                                        link_fs_add_place(c, peer->key, st.open[j].address, listen_port);
                        for (p32 j = 0; j < st.seen_count && j < LINK_PEERS_MAX; j++)
                                if (crypto_same(st.seen[j].key, peer->key, 32) && st.seen[j].port)
                                        link_fs_add_place(c, peer->key, st.seen[j].address, listen_port);
                }
                count = peer->port ? link_places_for(peer->key, peer->address, peer->port, known) : 0;
                for (positive at = 0; at < count; at++)
                        link_fs_add_place(c, peer->key, known[at].address, known[at].port);
        }
        if (!c->place_count)
                return false;
        for (positive at = 0; at < link_self.sessions; at++)
                if (!link_self.session[at].used)
                {
                        s = link_self.session + at;
                        break;
                }
        if (!s || !link_session_open(s))
                return false;
        memory_copy(s->peer, peer->key, 32);
        memory_copy(s->name, peer->name, WATERLINK_NAME_MAX);
        memory_copy(s->address, c->places[0].address, 16);
        s->port = c->places[0].port;
        s->kind = LINK_KIND_FS;
        s->fs_client = c;
        if (system_random_fill(address_of s->conversation, 8, 0) < 0)
        {
                link_session_close(s);
                return false;
        }
        c->used = true;
        c->state = LINK_FS_CONNECTING;
        c->session = s;
        c->next_req_id = 1;
        memory_copy(c->peer_name, peer->name, WATERLINK_NAME_MAX);
        memory_copy(c->peer_key, peer->key, 32);
        c->tried = 0;
        return true;
}

static fn link_fs_close(struct link_fs_client address_to c)
{
        p8 any = false;

        if (c->session)
        {
                if (link_client.session == c->session)
                {
                        link_client.ours = 0;
                        link_client.session = null;
                        link_client.attempts = 0;
                        crypto_forget(address_of link_client.noise,
                                      sizeof link_client.noise);
                }
                if (c->session->now.live)
                        link_session_end(c->session, true);
                c->session->fs_client = null;
                link_session_close(c->session);
                c->session = null;
        }
        link_fs_buf_free(address_of c->out);
        link_fs_buf_free(address_of c->in);
        memory_zero(c, sizeof *c);
        for (positive at = 0; at < link_self.sessions; at++)
                if (link_self.session[at].used)
                        any = true;
        if (!any && link_self.socket > 0)
        {
                link_tcp_close_all();
                system_close(link_self.socket);
                link_self.socket = -1;
                crypto_forget(address_of link_self.me, sizeof link_self.me);
                crypto_forget(address_of link_inbound, sizeof link_inbound);
        }
}

static p32 link_fs_request(struct link_fs_client address_to c, p8 op,
                           const p8 address_to payload, p32 payload_len)
{
        p32 id;

        if (!c->used || c->state == LINK_FS_FAILED || c->state == LINK_FS_IDLE)
                return 0;
        id = c->next_req_id++;
        if (!c->next_req_id)
                c->next_req_id = 1;
        if (!link_fs_put_frame(address_of c->out, id, op, payload, payload_len))
                return 0;
        if (c->state == LINK_FS_READY && c->session)
        {
                link_self.now = link_now();
                link_fs_flush_buf(c->session, LINK_KEY_INPUT, address_of c->out);
                link_session_flush(c->session, link_self.now);
        }
        return id;
}

static bipolar link_fs_poll_fd(const struct link_fs_client address_to c)
{
        if (!c || !c->used || !c->session)
                return -1;
        return link_self.socket > 0 ? link_self.socket : -1;
}

static int link_fs_step(struct link_fs_client address_to c,
                        struct link_fs_reply address_to reply)
{
        struct link_session address_to s = c ? c->session : null;
        p64 now;

        if (!c || !c->used)
                return -1;
        if (c->reply_consume)
        {
                c->in.pos += c->reply_consume;
                c->reply_consume = 0;
                if (c->in.pos == c->in.len)
                        c->in.pos = c->in.len = 0;
        }
        if (c->state == LINK_FS_FAILED || !s || !s->used)
                return -1;

        now = link_self.now = link_now();
        link_self.socket_quiet = false;
        link_tcp_turn(now);
        link_receive_all(now);

        if (!s->now.live)
        {
                if (!link_client.ours || link_client.session == s)
                {
                        if (!link_client.ours && link_client.session != s)
                        {
                                link_client.attempts = 0;
                                link_client_fresh_place();
                        }
                        if (!link_client.ours ||
                            difference_or_zero(now, link_client.initiated) >= LINK_ATTEMPT)
                        {
                                positive budget = c->tried ? LINK_PLACE_ATTEMPTS
                                                           : LINK_ATTEMPTS;
                                p8 spent = link_client.attempts >= budget;

                                if (!spent)
                                {
                                        link_client.attempts++;
                                        spent = !link_client_initiate(s, now);
                                }
                                if (spent && c->tried + 1 < c->place_count)
                                        link_client_place(s, c->places + ++c->tried);
                                else if (spent)
                                {
                                        link_client.ours = 0;
                                        link_client.session = null;
                                        link_client.attempts = 0;
                                        c->state = LINK_FS_FAILED;
                                        return -1;
                                }
                        }
                }
        }
        else if (!c->asked)
        {
                p8 req = LINK_ASK_FS;

                (void)waterlink_post(s->link, LINK_KEY_REQUEST,
                                     WATERLINK_FRAME_DURABLE |
                                         WATERLINK_FRAME_URGENT |
                                         WATERLINK_FRAME_LAST,
                                     address_of req, 1, now);
                c->asked = true;
        }
        else if (s->refused)
        {
                memory_copy(c->refusal, s->refusal, sizeof c->refusal);
                c->state = LINK_FS_FAILED;
                return -1;
        }
        else if (s->answered && c->state == LINK_FS_CONNECTING)
                c->state = LINK_FS_READY;
        else if (c->state == LINK_FS_READY &&
                 difference_or_zero(now, s->now.made) >= link_rekey_after() &&
                 (!link_client.ours ||
                  (link_client.session == s &&
                   difference_or_zero(now, link_client.initiated) > LINK_ATTEMPT)))
                (void)link_client_initiate(s, now);

        if (s->now.live && (difference_or_zero(now, s->heard) > LINK_DEAD || s->finished))
        {
                c->state = LINK_FS_FAILED;
                return -1;
        }

        if (c->state == LINK_FS_READY && c->out.pos < c->out.len)
                link_fs_flush_buf(s, LINK_KEY_INPUT, address_of c->out);

        (void)link_sessions_turn(now);

        if (reply && c->in.len - c->in.pos >= LINK_FS_HEAD)
        {
                p8 address_to h = c->in.data + c->in.pos;
                p32 req_id = link_fs_get32(h);
                p8 op = h[4];
                p32 plen = link_fs_get32(h + 5);

                if (plen > LINK_FS_MSG_MAX)
                {
                        c->state = LINK_FS_FAILED;
                        return -1;
                }
                if (c->in.len - c->in.pos >= LINK_FS_HEAD + (positive)plen)
                {
                        reply->req_id = req_id;
                        reply->op = op;
                        reply->length = plen;
                        reply->data = h + LINK_FS_HEAD;
                        c->reply_consume = LINK_FS_HEAD + (positive)plen;
                        return 1;
                }
        }
        return 0;
}

#endif // WATERLINK_SERVICE_INCLUDED
