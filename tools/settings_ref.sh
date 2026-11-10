#!/bin/sh
#
#       Rebuilds the Settings reference frame from source, and writes it as a PNG.
#
#           sh tools/settings_ref.sh OUT.png
#
#       The frame is the page the Settings window opens at (its first group, Machine), drawn by the kit's
#       own painter (ui.c's ui_paint_into, the processor) at the size the window opens at (700 by 520) at
#       100 per cent, on the light theme with the kit's standard accent. The rows' values come from the
#       verbs the window runs, and those are answered by a fixed seam (test/checks.c's settings-ref and
#       settings.c's SETTINGS_VERB_FAKE), so the frame is the same on every run.
#
#       The processor is the freestanding stack, an ELF program of raw system calls, so it builds and runs
#       on Linux only. This script runs it in a Linux instance on this Mac: the Lima VM named by LIMA_VM
#       (default: default), an arm64 Ubuntu. The tree is copied into the instance (the Mac's mount of the
#       worktree is read-only there), built, run, and the frame copied back.
#
#       Needs: limactl and the instance running, with gcc, rsync and python3 inside it. Python on this Mac
#       makes the PNG (tools/settings_ref_png.py).
#
set -eu

if [ "$#" -ne 1 ]; then
        echo "usage: sh tools/settings_ref.sh OUT.png" >&2
        exit 2
fi
out=$1

here=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
vm=${LIMA_VM:-default}
ssh_config=$HOME/.lima/$vm/ssh.config
host=lima-$vm

if [ ! -r "$ssh_config" ]; then
        echo "settings_ref: no Lima instance $vm ($ssh_config); start it or set LIMA_VM" >&2
        exit 1
fi

remote_home=$(ssh -F "$ssh_config" "$host" 'printf %s "$HOME"')
remote=$remote_home/moonwater-ref-build
outdir=$remote_home/moonwater-ref-out

# The tree, without its history. --delete keeps the copy to this tree's files; the build tool and the
# generated kernels are rebuilt below from the copied source.
rsync -a --delete --exclude .git --exclude /build --exclude /artifacts/gpu_kernels.inc \
        -e "ssh -F $ssh_config" "$here/" "$host:$remote/"

ssh -F "$ssh_config" "$host" "env REMOTE=$remote OUTDIR=$outdir sh -s" <<'REMOTE_SCRIPT'
set -eu
cd "$REMOTE"
mkdir -p "$OUTDIR"

# The flags test/run's freestanding() gives an arm64 program: no outline atomics, which the freestanding
# stack has no libgcc for.
arch_flags=
case $(uname -m) in
aarch64 | arm64) arch_flags=-mno-outline-atomics ;;
esac

# The build tool: ./build, which build.sh would make on Linux. build.sh itself is not used because its
# bootstrap passes clang the -fdefer-ts flag, which Ubuntu's clang does not have.
gcc -O2 -static -nostdlib -nostartfiles -fno-stack-protector -fno-builtin -w $arch_flags \
        -o build src/build/build.c
./build gpu-kernels

# The check binary: test/checks.c's settings-ref section, linked the way freestanding() links it.
gcc -O2 -static -nostdlib -nostartfiles -fno-stack-protector -fno-builtin -w $arch_flags \
        -T src/build/spark.ld -Wl,-e,_start -Wl,--build-id=none -Wl,--no-warn-rwx-segments \
        -DCHECK_settings_ref -fwhole-program -o "$OUTDIR/settings-ref" test/checks.c

# Its run: the fonts the kit draws with (ui.c's UI_FONT_*), from the tree.
"$OUTDIR/settings-ref" fonts/inter/Inter-Regular.ttf fonts/inter/Inter-Bold.ttf \
        fonts/ibm-plex-mono/IBMPlexMono-Regular.ttf "$OUTDIR/settings_main_light_100.ppm"
REMOTE_SCRIPT

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
ssh -F "$ssh_config" "$host" "cat $outdir/settings_main_light_100.ppm" > "$tmp/settings_main_light_100.ppm"
python3 -I "$here/tools/settings_ref_png.py" "$tmp/settings_main_light_100.ppm" "$out"
