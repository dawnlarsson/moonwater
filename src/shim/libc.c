/*
        libmoonwater-c.so: lib.c's memory and string routines under the C library's own names, for programs of a bowl
        Dawn Larsson - Apache-2.0 license
        github.com/dawnlarsson/moonwater

        A program of a bowl is linked to its distribution's C library, glibc (Arch, Debian, Fedora, Steam's runtime) or musl
        (Alpine), and every memcpy it makes is that library's. Preloaded, this library's names come first: the dynamic loader
        binds the program's memcpy, and every other library's, to the first object in the search order that defines it, and
        a preloaded object is ahead of the C library. Nothing else changes: the C library's own calls inside itself are bound
        when it was linked and stay its own, and every name this library does not define is the C library's as before.

        Assembly only, as lib.c is: this file adds no C body, and what it adds to lib.c's routines is the few instructions
        that make a C library's contract out of one of them (a length test before a copy, a count of wide characters turned
        into bytes). test/libc_shim.c builds the library unstripped and fails if a symbol in its text is not one of lib.c's
        routines or one named here.

        The names (src/shim/libc.map) are the ones whose meaning is the C standard's, POSIX's or glibc's and nothing more, and
        which the C standard keeps for the implementation (str, mem and wmem followed by a lower case letter), so that no
        program can have one meaning something else. Left out, each for its reason:
          - the ctype, case folding and collating names: glibc's and musl's follow setlocale, and lib.c's are the C locale's;
          - strdup, strndup and anything else that allocates: the C library's free would be handed lib.c's pointers;
          - setjmp and longjmp: glibc mangles the pointers in its jmp_buf and keeps the signal mask in it;
          - atoi, strtol and the other number readers: errno, the locale's white space and its digits;
          - the math names: glibc's are already one SSE4.1 instruction where one exists, and its wrappers set errno;
          - zlib's crc32 and adler32: not names the C standard keeps, so a library that is not zlib may export its own.
        strtok's hidden pointer is lib.c's: every call a program makes reaches this one, and the C libraries' own callers use
        their strtok_r.

        memcpy is memmove here (LIBRARY_MEMCPY_OVERLAPS): glibc's x86_64 memcpy has been its memmove since 2.14, and
        memcpy@GLIBC_2.2.5 promises overlap to every binary linked before that, so a program that copies onto itself works
        under glibc and must go on working. On x86_64 the two are one body (memory_copy_apart, which keeps memmove's
        promise in userspace), and every name here that copies jumps to it.

        The _chk names are glibc's checked copies, which a program built with _FORTIFY_SOURCE calls when it knows how large
        the destination is: the same work after one comparison, and the same end when the destination is too small (the
        message glibc's __chk_fail writes, SIGABRT with its default action restored and unblocked, then exit_group). musl has
        none of them and no program of musl calls one.

        The processor is asked what it has when the library is loaded: moonwater_cpu_detect is an .init_array entry of its
        own, run by the dynamic loader before the program's constructors. A call made before that, from the constructor of a
        library loaded earlier, takes the bodies every x86_64 runs, which are correct and only slower.

        Built into the byte arrays in src/bowl.c with:
          clang -target x86_64-linux-gnu -std=gnu11 -O2 -fPIC -shared -nostdlib -ffreestanding -fno-builtin -fno-stack-protector \
                -fvisibility=hidden -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-ident -ffunction-sections -fdata-sections \
                -fuse-ld=lld -Wl,-soname,libmoonwater-c.so,--version-script=src/shim/libc.map,--gc-sections,-z,now,-Bsymbolic \
                -Wl,--hash-style=both,--build-id=none,-s -o libmoonwater-c.so src/shim/libc.c
*/
#if defined(__i386__)
/*
        The i386 build is a library with nothing in it. glibc's preload names /usr/local/$LIB/libmoonwater-c.so, and $LIB is
        lib32 (Arch) or lib/i386-linux-gnu (Debian) in a 32-bit process, which would otherwise say "cannot be preloaded"
        at every start of every 32-bit program (Steam's client, a 32-bit game, Wine's 32-bit side). lib.c has no i386
        bodies, so a 32-bit program keeps its C library's routines whole. Built with:
          clang -target i386-linux-gnu -shared -nostdlib -fuse-ld=lld -Wl,-soname,libmoonwater-c.so,--build-id=none,-s \
                -o libmoonwater-c.so src/shim/libc.c
*/
#include "libc.asm.c"
#else
#define STANDARD_NO_ENTRY 1             // no _start: the program has its own
#define LIBRARY_MEMCPY_OVERLAPS 1       // memcpy is memmove's body (above)
#include "../lib.c"

#if !X64
#error "libmoonwater-c.so is x86_64 only for now: the other architectures' bowls keep their C library's routines"
#endif

#include "libc.asm.c"
#endif
