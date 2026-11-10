#!/bin/sh
#
#       Rebuilds the Settings reference frames from source, and writes them as PNGs.
#
#           sh tools/settings_ref.sh OUT.png [--page NAME] [--theme light|dark] [--scale 50..200]
#                                            [--switch light|dark --after OUT2.png]
#           sh tools/settings_ref.sh --all DIR
#
#       One frame: the page NAME (a sidebar group, Machine by default) of the Settings window, drawn by the kit's
#       own painter (ui.c's ui_paint_into, the processor) at the window's size of 700 by 520 logical pixels at the
#       scale, in the theme. With --switch, the Theme row is then set to that theme through the window's own
#       change path, the verb runs, and the page is drawn again into --after.
#
#       --all DIR makes the reference set: every sidebar page in light at 100 per cent (DIR/PAGE_light_100.png), the
#       Canvas page in dark at 100, in light at 150 and at 200, and the Canvas page switched to dark (DIR/Canvas_switch_to_dark.png,
#       from the light Canvas frame).
#
#       The answers for every verb, and the fixtures (the battery, the window table), are in test/checks.c's
#       settings-ref section; the verb seam is settings.c's SETTINGS_VERB_FAKE. Nothing is read from the machine.
#
#       The processor is the freestanding stack, an ELF program of raw system calls, so it builds and runs on
#       Linux only. This script runs it in a Linux instance on this Mac: the Lima VM named by LIMA_VM (default:
#       default), an arm64 Ubuntu. The tree is copied into the instance (the Mac's mount of the worktree is
#       read-only there), built, run once per frame, and the frames copied back and converted.
#
#       Needs: limactl and the instance running, with gcc, rsync and tar inside it; python3 on this Mac makes
#       the PNGs (tools/settings_ref_png.py).
#
set -eu

usage() {
        echo "usage: sh tools/settings_ref.sh OUT.png [--page NAME] [--theme light|dark] [--scale 50..200] [--switch light|dark --after OUT2.png]" >&2
        echo "       sh tools/settings_ref.sh --all DIR" >&2
        exit 2
}

here=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
jobs=$tmp/jobs.txt
map=$tmp/map.txt
: > "$jobs"
: > "$map"
n=0

# One frame: a job line for the instance, and the local path its PPM is converted to.
add_job() {
        n=$((n + 1))
        printf '%s %s %s %s %s\n' "$n" "$1" "$2" "$3" "$4" >> "$jobs"
        if [ -n "$5" ]; then
                printf '%s %s\n' "$n" "$5" >> "$map"
        fi
        if [ "$4" != - ]; then
                printf '%sa %s\n' "$n" "$6" >> "$map"
        fi
}

check_scale() {
        case $1 in
        [0-9] | [0-9][0-9] | [0-9][0-9][0-9]) ;;
        *) echo "settings_ref: scale is a percent, 50 to 200, not $1" >&2; exit 2 ;;
        esac
        if [ "$1" -lt 50 ] || [ "$1" -gt 200 ]; then
                echo "settings_ref: scale is 50 to 200, not $1" >&2
                exit 2
        fi
}

check_theme() {
        case $1 in
        light | dark) ;;
        *) echo "settings_ref: theme is light or dark, not $1" >&2; exit 2 ;;
        esac
}

if [ "${1:-}" = --all ]; then
        [ "$#" -eq 2 ] || usage
        dir=$2
        mkdir -p "$dir"
        for page in Machine Canvas Display Input Scrolling Sound Taskbar Time Network Wi-Fi Bluetooth USB Power Boot; do
                add_job "$page" light 100 - "$dir/${page}_light_100.png"
        done
        add_job Canvas dark 100 - "$dir/Canvas_dark_100.png"
        add_job Canvas light 150 - "$dir/Canvas_light_150.png"
        add_job Canvas light 200 - "$dir/Canvas_light_200.png"
        # The switch: the Canvas page at light 100 is changed to dark through the Theme row; its frame after the change is the picture.
        add_job Canvas light 100 dark "" "$dir/Canvas_switch_to_dark.png"
else
        [ "$#" -ge 1 ] || usage
        out=$1
        shift
        page=Machine
        theme=light
        scale=100
        switch=-
        after=
        while [ "$#" -gt 0 ]; do
                case $1 in
                --page) page=$2 ;;
                --theme) theme=$2 ;;
                --scale) scale=$2 ;;
                --switch) switch=$2 ;;
                --after) after=$2 ;;
                *) usage ;;
                esac
                [ "$#" -ge 2 ] || usage
                shift 2
        done
        check_theme "$theme"
        check_scale "$scale"
        if [ "$switch" != - ]; then
                check_theme "$switch"
                [ -n "$after" ] || { echo "settings_ref: --switch needs --after OUT2.png" >&2; exit 2; }
        fi
        add_job "$page" "$theme" "$scale" "$switch" "$out" "$after"
fi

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

# The tree, without its history. --delete keeps the copy to this tree's files; the build tool and the generated
# kernels are rebuilt below from the copied source.
rsync -a --delete --exclude .git --exclude /build --exclude /artifacts \
        -e "ssh -F $ssh_config" "$here/" "$host:$remote/"
rsync -a -e "ssh -F $ssh_config" "$jobs" "$host:$remote/settings-ref-jobs.txt"

ssh -F "$ssh_config" "$host" "env REMOTE=$remote OUTDIR=$outdir sh -s" <<'REMOTE_SCRIPT'
set -eu
cd "$REMOTE"
rm -rf "$OUTDIR"
mkdir -p "$OUTDIR"

# The flags test/run's freestanding() gives an arm64 program: no outline atomics, which the freestanding stack
# has no libgcc for.
arch_flags=
case $(uname -m) in
aarch64 | arm64) arch_flags=-mno-outline-atomics ;;
esac

# The build tool: ./build, which build.sh would make on Linux. build.sh itself is not used because its bootstrap
# passes clang the -fdefer-ts flag, which Ubuntu's clang does not have.
gcc -O2 -static -nostdlib -nostartfiles -fno-stack-protector -fno-builtin -w $arch_flags \
        -o build src/build/build.c
./build gpu-kernels

# The check binary: test/checks.c's settings-ref section, linked the way freestanding() links it.
gcc -O2 -static -nostdlib -nostartfiles -fno-stack-protector -fno-builtin -w $arch_flags \
        -T src/build/spark.ld -Wl,-e,_start -Wl,--build-id=none -Wl,--no-warn-rwx-segments \
        -DCHECK_settings_ref -fwhole-program -o "$OUTDIR/settings-ref" test/checks.c

# Each frame: the fonts the kit draws with (ui.c's UI_FONT_*), from the tree, then the job's page, theme and scale.
while read -r index page theme scale switch; do
        [ -n "$index" ] || continue
        echo "frame $index: $page $theme $scale switch=$switch"
        if [ "$switch" = - ]; then
                "$OUTDIR/settings-ref" fonts/inter/Inter-Regular.ttf fonts/inter/Inter-Bold.ttf \
                        fonts/ibm-plex-mono/IBMPlexMono-Regular.ttf "$OUTDIR/$index.ppm" "$page" "$theme" "$scale"
        else
                "$OUTDIR/settings-ref" fonts/inter/Inter-Regular.ttf fonts/inter/Inter-Bold.ttf \
                        fonts/ibm-plex-mono/IBMPlexMono-Regular.ttf "$OUTDIR/$index.ppm" "$page" "$theme" "$scale" \
                        "$switch" "$OUTDIR/${index}a.ppm"
        fi
done < settings-ref-jobs.txt
REMOTE_SCRIPT

# Copy the frames back and convert each to the PNG it was asked for.
ssh -F "$ssh_config" "$host" "tar -C $outdir -cf - ." | tar -C "$tmp" -xf -
while read -r index path; do
        [ -n "$index" ] || continue
        case $index in
        *a) index=${index%a}; ppm=$tmp/${index}a.ppm ;;
        *) ppm=$tmp/$index.ppm ;;
        esac
        mkdir -p "$(dirname "$path")"
        python3 -I "$here/tools/settings_ref_png.py" "$ppm" "$path"
done < "$map"
