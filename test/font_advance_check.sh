#!/bin/sh
# The advance routine's check and timing (test/font_advance_check.c): font_advance (the x86-64 assembly in
# src/canvas/font.c, where there is some) against font_advance_reference, bit for bit over real faces and random ones,
# then the timing of both. Built with the host's clang at -O2 the way build.sh builds lib.c's tools (-w: lib.util.c is not
# warning-clean under clang's -Wall). Linux only: lib.util.c takes its syscalls from the Linux tree.
# Exits 1 on any mismatch.
#   sh test/font_advance_check.sh
set -eu
here=$(cd "$(dirname "$0")/.." && pwd)
cd "$here"
cc=${CC:-clang}
mkdir -p out/font
$cc -std=gnu11 -O2 -w -ffreestanding -fno-builtin -nostdlibinc -fno-stack-protector -static -nostdlib -nostartfiles \
        -I fonts/inter -I fonts/ibm-plex-mono \
        test/font_advance_check.c -o out/font/font_advance_check
out/font/font_advance_check
