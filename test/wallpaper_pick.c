/*
        A wallpaper's picture as the command takes it (src/sh/host/wallpaper_pick.h, setting.c's locale_wallpaper_take and
        locale_wallpaper_picked), on its own with any C compiler on a POSIX machine: no lib.c, no box.

        The judge of a file, on real files made in a scratch folder: a regular file is read and its bytes decoded; a folder is refused, and
        a device, a pipe or a socket is never opened (a pipe would wait for a writer); a link is followed as the open follows it; a file that
        cannot be read, or is not there, is refused. Its bytes are a picture when they decode: on a machine that is the kit's decoder (ui.c's
        ui_image_decode_at, the box's check row in test/checks/machine.c); here a stand-in walks a PNG's chunks with their CRCs and a JPEG's
        markers, which tells a picture from a file that only begins as one. And the picker's answer: the first path Files wrote, absolute
        and ended by its NUL, is the only path the wallpaper is set from; a path given to the verb is Files' title and nothing more; and a
        file the answer names that is refused sets nothing, and Files is asked again in its folder.

        Build & run, from the repository's root (after: exit 0 when every row holds; before, -DWALLPAPER_PICK_BEFORE: the judge as it was
        before wallpaper_pick.h, any name opened as it is and read, its bytes alone judged, against the same rows: exit 1 on the rows it
        fails):
          cc -std=c11 -O2 -Wall -Wextra -Werror test/wallpaper_pick.c -o /tmp/wallpaper_pick && /tmp/wallpaper_pick
          cc -std=c11 -O2 -Wall -Wextra -Werror -DWALLPAPER_PICK_BEFORE test/wallpaper_pick.c -o /tmp/wallpaper_pick_before && /tmp/wallpaper_pick_before
          cc -std=c11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror test/wallpaper_pick.c -o /tmp/wallpaper_pick_san && /tmp/wallpaper_pick_san
        The scratch folder is made in $TMPDIR (else /tmp) and taken away at the end.
*/
#define _POSIX_C_SOURCE 200809L
#if defined(__APPLE__)
#define _DARWIN_C_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include "../src/sh/host/wallpaper_pick.h"

#define MOST (64ul << 20) // setting.c's LOCALE_WALLPAPER_MOST

static int failed, passed;

static void check(const char *what, int ok)
{
        if (ok)
                passed++;
        else
                failed++, printf("FAIL: %s\n", what);
}

// 2 by 2, RGBA; 8 by 8, baseline (as test/checks/machine.c has them).
static const unsigned char png[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02,
    0x08, 0x06, 0x00, 0x00, 0x00, 0x72, 0xb6, 0x0d, 0x24, 0x00, 0x00, 0x00, 0x14, 0x49, 0x44, 0x41, 0x54, 0x78, 0xda, 0x63, 0x38, 0x61, 0xa3, 0xf1,
    0x5f, 0xe3, 0x84, 0xcd, 0x7f, 0x06, 0x18, 0x03, 0x00, 0x4b, 0x94, 0x08, 0xad, 0x98, 0x2d, 0x6f, 0xab, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e,
    0x44, 0xae, 0x42, 0x60, 0x82,
};
static const unsigned char jpg[] = {
    0xff, 0xd8, 0xff, 0xe0, 0x00, 0x10, 0x4a, 0x46, 0x49, 0x46, 0x00, 0x01, 0x01, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00, 0xff, 0xdb, 0x00, 0x43,
    0x00, 0x08, 0x06, 0x06, 0x07, 0x06, 0x05, 0x08, 0x07, 0x07, 0x07, 0x09, 0x09, 0x08, 0x0a, 0x0c, 0x14, 0x0d, 0x0c, 0x0b, 0x0b, 0x0c, 0x19, 0x12,
    0x13, 0x0f, 0x14, 0x1d, 0x1a, 0x1f, 0x1e, 0x1d, 0x1a, 0x1c, 0x1c, 0x20, 0x24, 0x2e, 0x27, 0x20, 0x22, 0x2c, 0x23, 0x1c, 0x1c, 0x28, 0x37, 0x29,
    0x2c, 0x30, 0x31, 0x34, 0x34, 0x34, 0x1f, 0x27, 0x39, 0x3d, 0x38, 0x32, 0x3c, 0x2e, 0x33, 0x34, 0x32, 0xff, 0xdb, 0x00, 0x43, 0x01, 0x09, 0x09,
    0x09, 0x0c, 0x0b, 0x0c, 0x18, 0x0d, 0x0d, 0x18, 0x32, 0x21, 0x1c, 0x21, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32,
    0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32,
    0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0xff, 0xc0, 0x00, 0x11, 0x08, 0x00, 0x08, 0x00, 0x08, 0x03,
    0x01, 0x22, 0x00, 0x02, 0x11, 0x01, 0x03, 0x11, 0x01, 0xff, 0xc4, 0x00, 0x15, 0x00, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x06, 0xff, 0xc4, 0x00, 0x14, 0x10, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xff, 0xc4, 0x00, 0x15, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x05, 0x06, 0xff, 0xc4, 0x00, 0x14, 0x11, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0xff, 0xda, 0x00, 0x0c, 0x03, 0x01, 0x00, 0x02, 0x11, 0x03, 0x11, 0x00, 0x3f, 0x00, 0x92, 0x01, 0x4c, 0x0d, 0xff, 0xd9,
};
// The first bytes of a PNG (its signature and IHDR as ui_image_kind reads them), and then words: it only begins as a picture.
static const unsigned char fake[] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10, 0, 0, 0, 13, 'I', 'H', 'D', 'R', 0, 0, 0, 2, 0, 0, 0, 2, 8, 6, 0, 0, 0,
                                     0,    0,   0,   0,   'n', 'o', 't', ' ', 'a', ' ', 'p', 'i', 'c', 't', 'u', 'r', 'e'};

/* ---- the stand-in for the kit's decoder ---- */

static unsigned long crc32_of(const unsigned char *bytes, size_t length)
{
        unsigned long crc = 0xffffffffu;

        for (size_t at = 0; at < length; at++)
        {
                crc ^= bytes[at];
                for (int bit = 0; bit < 8; bit++)
                        crc = crc & 1 ? (crc >> 1) ^ 0xedb88320u : crc >> 1;
        }
        return crc ^ 0xffffffffu;
}

static unsigned long be32(const unsigned char *p) { return (unsigned long)p[0] << 24 | (unsigned long)p[1] << 16 | (unsigned long)p[2] << 8 | p[3]; }

// A PNG whose every chunk is whole and of its CRC, IHDR first with a size, an IDAT, and IEND last.
static int png_decodes(const unsigned char *bytes, size_t size)
{
        size_t at = 8;
        int idat = 0;

        if (size < 8 + 25 || memcmp(bytes, png, 8))
                return 0;
        while (at + 12 <= size)
        {
                unsigned long length = be32(bytes + at);
                const unsigned char *type = bytes + at + 4;

                if (length > size - at - 12 || crc32_of(type, 4 + length) != be32(type + 4 + length))
                        return 0;
                if (at == 8 && (memcmp(type, "IHDR", 4) || length != 13 || !be32(type + 4) || !be32(type + 8)))
                        return 0;
                idat |= !memcmp(type, "IDAT", 4);
                if (!memcmp(type, "IEND", 4))
                        return idat && at + 12 == size;
                at += 12 + length;
        }
        return 0;
}

// A JPEG of SOI, segments whole, a frame of a size, a scan and its data, and EOI.
static int jpg_decodes(const unsigned char *bytes, size_t size)
{
        size_t at = 2;
        int frame = 0, scan = 0;

        if (size < 4 || bytes[0] != 0xff || bytes[1] != 0xd8)
                return 0;
        while (at + 2 <= size)
        {
                unsigned int marker;
                size_t length;

                if (bytes[at] != 0xff)
                        return 0;
                while (at < size && bytes[at] == 0xff)
                        at++;
                if (at >= size)
                        return 0;
                marker = bytes[at++];
                if (marker == 0xd9)
                        return frame && scan && at == size;
                if (marker == 0x01 || (marker >= 0xd0 && marker <= 0xd7))
                        continue;
                if (at + 2 > size || (length = (size_t)bytes[at] << 8 | bytes[at + 1]) < 2 || length > size - at)
                        return 0;
                if (marker == 0xc0 || marker == 0xc1 || marker == 0xc2)
                        frame |= length >= 8 && (bytes[at + 3] | bytes[at + 4]) && (bytes[at + 5] | bytes[at + 6]);
                at += length;
                if (marker == 0xda)
                {
                        scan = 1;
                        // The entropy-coded data, to the next marker that is not a stuffed byte or a restart.
                        while (at + 1 < size && !(bytes[at] == 0xff && bytes[at + 1] && (bytes[at + 1] < 0xd0 || bytes[at + 1] > 0xd7)))
                                at++;
                }
        }
        return 0;
}

static int decodes(const unsigned char *bytes, size_t size) { return png_decodes(bytes, size) || jpg_decodes(bytes, size); }

/* ---- the judge: setting.c's locale_wallpaper_take (after), or what it was (before) ---- */

enum { TAKEN, MISSING, UNREADABLE, FOLDER, DEVICE, SPECIAL, NOT_PICTURE };
static const char *const verdict_name[] = {"taken", "missing", "unreadable", "a folder", "a device", "a pipe or a socket", "not a picture"};
static int opened; // whether the judge opened what it was given

#ifndef WALLPAPER_PICK_BEFORE
static int refused_kind(unsigned int mode)
{
        unsigned int kind = wallpaper_pick_kind(mode);

        return kind == WALLPAPER_PICK_FOLDER ? FOLDER : kind == WALLPAPER_PICK_DEVICE ? DEVICE : SPECIAL;
}
#else
static void rang(int signal) { (void)signal; }
#endif

static int judge(const char *path)
{
        unsigned char *bytes;
        size_t got = 0;
        int handle, verdict;
        struct stat facts;

        opened = 0;
#ifndef WALLPAPER_PICK_BEFORE
        // Its kind by its name, a link followed: nothing is opened that is not a file.
        if (stat(path, &facts) != 0)
                return errno == EACCES ? UNREADABLE : MISSING;
        if (wallpaper_pick_kind((unsigned int)facts.st_mode) != WALLPAPER_PICK_FILE)
                return refused_kind((unsigned int)facts.st_mode);
        handle = open(path, O_RDONLY | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
        if (handle < 0)
                return errno == ENOENT ? MISSING : UNREADABLE;
        opened = 1;
        // And of what opened.
        if (fstat(handle, &facts) != 0 || wallpaper_pick_kind((unsigned int)facts.st_mode) != WALLPAPER_PICK_FILE)
        {
                close(handle);
                return refused_kind((unsigned int)facts.st_mode);
        }
        if ((unsigned long long)facts.st_size > MOST)
        {
                close(handle);
                return NOT_PICTURE;
        }
#else
        // The name opened as it is, waiting as an open waits (two seconds here, then given up), and its bytes alone judged.
        struct sigaction ring;

        (void)facts;
        memset(&ring, 0, sizeof ring);
        ring.sa_handler = rang;
        sigaction(SIGALRM, &ring, 0);
        alarm(2);
        handle = open(path, O_RDONLY | O_CLOEXEC);
        alarm(0);
        if (handle < 0)
                return errno == ENOENT ? MISSING : UNREADABLE;
        opened = 1;
#endif
        if (!(bytes = malloc(MOST + 1)))
        {
                close(handle);
                return NOT_PICTURE;
        }
        while (got < MOST + 1)
        {
                ssize_t read_now = read(handle, bytes + got, MOST + 1 - got);

                if (read_now < 0 && errno == EINTR)
                        continue;
                if (read_now <= 0)
                        break;
                got += (size_t)read_now;
        }
        close(handle);
        verdict = got <= MOST && decodes(bytes, got) ? TAKEN : NOT_PICTURE;
        free(bytes);
        return verdict;
}

/* ---- the scratch folder ---- */

static void put(const char *name, const unsigned char *bytes, size_t length, mode_t mode)
{
        int handle = open(name, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);

        if (handle < 0 || (length && write(handle, bytes, length) != (ssize_t)length))
                perror(name), exit(2);
        close(handle);
        chmod(name, mode);
}

// name made the absolute path of a file of the scratch folder (free it).
static char *absolute(const char *folder, const char *name)
{
        size_t room = strlen(folder) + 1 + strlen(name) + 1;
        char *path = malloc(room);

        if (!path)
                exit(2);
        snprintf(path, room, "%s/%s", folder, name);
        return path;
}

// What Files answers at an ask, in turn; and an ask: the words Files was started with, and the folder it was opened in (free it).
struct answer
{
        const char *said;
        size_t used;
};
struct ask
{
        const char *words[7];
        char *folder;
};

/*
        The command's flow (setting.c's locale_wallpaper_choose): Files asked with title; what it answers judged; a file refused asked
        again in its folder, until a picture is taken or nothing is picked (or, here, the answers run out). The file set, or null for
        nothing set; *asked how many times Files was asked, asks[k] the k-th. Only an answer reaches the judge.
*/
static const char *flow(const char *title, const struct answer *answers, int count, struct ask *asks, int *asked)
{
        const char *folder = 0;

        for (*asked = 0; *asked < count;)
        {
                struct ask *ask = &asks[(*asked)++];
                const char *said = answers[*asked - 1].said;
                unsigned long length;

                ask->folder = 0;
                wallpaper_pick_words(ask->words, "/files", title, folder);
                if (!wallpaper_pick_answer(said, answers[*asked - 1].used))
                        return 0;
                if (judge(said) == TAKEN)
                        return said;
                length = wallpaper_pick_folder(said, strlen(said));
                if (length && (ask->folder = malloc(length + 1)))
                        memcpy(ask->folder, said, length), ask->folder[length] = 0;
                folder = ask->folder;
        }
        return 0;
}

static void asks_free(struct ask *asks, int asked)
{
        for (int at = 0; at < asked; at++)
                free(asks[at].folder), asks[at].folder = 0;
}

int main(void)
{
        const char *base = getenv("TMPDIR") && getenv("TMPDIR")[0] ? getenv("TMPDIR") : "/tmp";
        size_t room = strlen(base) + sizeof "/wallpaper_pick.XXXXXX";
        char *folder = malloc(room), *cwd;
        struct sockaddr_un where;
        int listener;

        if (!folder)
                return 2;
        snprintf(folder, room, "%s/wallpaper_pick.XXXXXX", base);
        if (!mkdtemp(folder) || chdir(folder) != 0)
                return perror(folder), 2;
        if (!(cwd = getcwd(0, 0)))
                return perror("getcwd"), 2;
        put("a.png", png, sizeof png, 0644);
        put("b.jpg", jpg, sizeof jpg, 0644);
        put("notes.txt", (const unsigned char *)"not a picture\n", 14, 0644);
        put("fake.png", fake, sizeof fake, 0644);
        put("empty.png", 0, 0, 0644);
        put("secret.png", png, sizeof png, 0000);
        put("huge.png", png, sizeof png, 0644);
        if (truncate("huge.png", (off_t)MOST + 1) != 0 || symlink("a.png", "link.png") != 0 || mkdir("folder", 0700) != 0 ||
            symlink("folder", "folder-link") != 0 || symlink("nowhere.png", "dangling.png") != 0 || mkfifo("fifo", 0600) != 0)
                return perror("scratch"), 2;
        memset(&where, 0, sizeof where);
        where.sun_family = AF_UNIX;
        snprintf(where.sun_path, sizeof where.sun_path, "socket");
        if ((listener = socket(AF_UNIX, SOCK_STREAM, 0)) < 0 || bind(listener, (struct sockaddr *)&where, sizeof where) != 0)
                return perror("socket"), 2;

        // The rows of the judge: what each file is taken as, and whether it was opened to be told.
        {
                static const struct
                {
                        const char *name;
                        int verdict, opened;
                } rows[] = {
                    {"a.png", TAKEN, 1},           {"b.jpg", TAKEN, 1},          {"link.png", TAKEN, 1},
                    {"notes.txt", NOT_PICTURE, 1}, {"fake.png", NOT_PICTURE, 1}, {"empty.png", NOT_PICTURE, 1},
                    {"huge.png", NOT_PICTURE, 1},  {"folder", FOLDER, 0},        {"folder-link", FOLDER, 0},
                    {"/dev/null", DEVICE, 0},      {"/dev/zero", DEVICE, 0},     {"fifo", SPECIAL, 0},
                    {"socket", SPECIAL, 0},        {"missing.png", MISSING, 0},  {"dangling.png", MISSING, 0},
                    {"secret.png", UNREADABLE, 0},
                };

                for (size_t at = 0; at < sizeof rows / sizeof rows[0]; at++)
                {
                        char what[160];
                        int verdict;

                        // Root reads a file of mode 0 all the same: that row is a person's.
                        if (rows[at].verdict == UNREADABLE && geteuid() == 0)
                                continue;
                        verdict = judge(rows[at].name);
                        snprintf(what, sizeof what, "%s is %s%s (judged %s%s)", rows[at].name, verdict_name[rows[at].verdict],
                                 rows[at].opened ? "" : ", never opened", verdict_name[verdict], opened ? ", opened" : "");
                        check(what, verdict == rows[at].verdict && opened == rows[at].opened);
                }
        }

        // The rows of the answer: the first path, absolute and ended by its NUL, or none.
        {
                static const struct
                {
                        const char *said;
                        size_t used;
                        unsigned long length;
                } rows[] = {
                    {"", 0, 0},                   // Cancel, or the window shut: nothing written
                    {"/a.png", 6, 0},             // cut short: Files ended as it wrote
                    {"/a.png", 7, 6},             // whole
                    {"a.png", 6, 0},              // not absolute
                    {"/a.png\0/b.png", 14, 6},    // two (a program's -multiple): the first
                    {"\0/a.png", 8, 0},           // an empty first path
                    {"/", 2, 1},                  // the root, whole (a folder: the judge refuses it)
                };

                for (size_t at = 0; at < sizeof rows / sizeof rows[0]; at++)
                {
                        char what[96];

                        snprintf(what, sizeof what, "the answer row %zu is a path of %lu bytes", at, rows[at].length);
                        check(what, wallpaper_pick_answer(rows[at].said, rows[at].used) == rows[at].length);
                }
                check("no answer at all (a null) is none", wallpaper_pick_answer(0, 4) == 0);
                check("the folder of /home/x/a.png is /home/x", wallpaper_pick_folder("/home/x/a.png", 13) == 7);
                check("the folder of /a.png is /", wallpaper_pick_folder("/a.png", 6) == 1);
                check("a path that is not absolute has no folder", wallpaper_pick_folder("a.png", 5) == 0 && wallpaper_pick_folder(0, 3) == 0);
        }

        // The rows of the flow: the wallpaper is set from the picker's answer alone, a path typed to the verb is Files' title, and a file
        // refused is asked for again in its folder.
        {
                char *picture = absolute(cwd, "a.png"), *other = absolute(cwd, "b.jpg"), *place = absolute(cwd, "folder");
                char *text = absolute(cwd, "notes.txt");
                size_t length = strlen(picture), both_room = length + 1 + strlen(other) + 1;
                char *both = malloc(both_room);
                const char *words[7], *set;
                struct ask asks[4];
                int asked;

                if (!both)
                        return 2;
                memcpy(both, picture, length + 1), memcpy(both + length + 1, other, strlen(other) + 1);

                set = flow(picture, (struct answer[]){{"", 0}}, 1, asks, &asked);
                check("a picture's path typed to the verb, and Files answers nothing: nothing is set", !set && asked == 1);
                check("and the typed path is only Files' title: /files -pick open -title PATH",
                      !strcmp(asks[0].words[0], "/files") && !strcmp(asks[0].words[1], "-pick") && !strcmp(asks[0].words[2], "open") &&
                          !strcmp(asks[0].words[3], "-title") && asks[0].words[4] == picture && !asks[0].words[5]);
                asks_free(asks, asked);
                check("with no title, Files is asked with three words", wallpaper_pick_words(words, "/files", 0, 0) == 3 && !words[3]);
                check("with an empty title, the same", wallpaper_pick_words(words, "/files", "", 0) == 3 && !words[3]);
                check("a folder that is not absolute is not given", wallpaper_pick_words(words, "/files", 0, "here") == 3 && !words[3]);
                set = flow("Open a picture", (struct answer[]){{picture, length + 1}}, 1, asks, &asked);
                check("Files answers a picture's path, whole: that picture is set", set == picture && asked == 1);
                asks_free(asks, asked);
                set = flow(other, (struct answer[]){{picture, length}}, 1, asks, &asked);
                check("Files answers a path cut short: nothing is set, whatever was typed", !set && asked == 1);
                asks_free(asks, asked);
                set = flow(0, (struct answer[]){{both, both_room}}, 1, asks, &asked);
                check("Files answers two paths: the first is set", set == both && !strcmp(set, picture));
                asks_free(asks, asked);
                set = flow(0, (struct answer[]){{"a.png", 6}}, 1, asks, &asked);
                check("Files answers a path that is not absolute: nothing is set", !set && asked == 1);
                asks_free(asks, asked);
                set = flow("Open a picture", (struct answer[]){{text, strlen(text) + 1}, {picture, length + 1}}, 2, asks, &asked);
                check("Files answers a text: nothing is set by it, Files is asked again in its folder with the same words, and the picture "
                      "it answers then is set",
                      set == picture && asked == 2 && !asks[0].words[5] && !strcmp(asks[1].words[4], "Open a picture") && asks[1].words[5] &&
                          !strcmp(asks[1].words[5], cwd) && !asks[1].words[6]);
                asks_free(asks, asked);
                set = flow(0, (struct answer[]){{place, strlen(place) + 1}, {"", 0}}, 2, asks, &asked);
                check("Files answers a folder: the judge refuses it, Files is asked again where it was, and a Cancel then sets nothing",
                      !set && asked == 2 && asks[1].words[3] && !strcmp(asks[1].words[3], cwd) && !asks[1].words[4]);
                asks_free(asks, asked);
                set = flow(0, (struct answer[]){{"/dev/null", 10}, {"", 0}}, 2, asks, &asked);
                check("Files answers a device: never opened, Files is asked again in /dev, and a Cancel then sets nothing",
                      !set && asked == 2 && asks[1].words[3] && !strcmp(asks[1].words[3], "/dev"));
                asks_free(asks, asked);
                free(picture), free(other), free(place), free(text), free(both);
        }

        close(listener);
        {
                static const char *const names[] = {"a.png", "b.jpg", "notes.txt", "fake.png", "empty.png", "secret.png", "huge.png",
                                                    "link.png", "folder-link", "dangling.png", "fifo", "socket"};

                for (size_t at = 0; at < sizeof names / sizeof names[0]; at++)
                        unlink(names[at]);
                rmdir("folder");
                if (chdir("/") == 0)
                        rmdir(folder);
        }
        free(cwd), free(folder);
#ifdef WALLPAPER_PICK_BEFORE
        printf("before (any name opened and read, its bytes alone judged): %d passed, %d failed\n", passed, failed);
#else
        printf("after (wallpaper_pick.h): %d passed, %d failed\n", passed, failed);
#endif
        return failed != 0;
}
