#!/bin/sh
#
#       The kernel's half of phone support: a profile's hooks.
#
#           sh mobile/kernel.sh apply       (the profile's pre hook)
#           sh mobile/kernel.sh pack [IMAGE] (the profile's post hook)
#
#       apply: phones and boards, the files Linux does not have yet, laid
#       over linux/. mobile/devices/FAMILY/kernel/ is shaped like the kernel
#       tree, and a profile names the families it carries:
#
#           #> devices sm7150
#
#       Every file there is copied to the same path under linux/, and a device
#       tree source among them is added to its directory's Makefile, so the
#       kernel's own dtbs target builds it. These are the files a family's
#       mainline work has that the kernel we build has not taken yet: device
#       trees first, and drivers where the kernel has none. A family's files
#       leave once mainline has them.
#
#       A file the kernel already has is not overwritten: that would be a
#       change to Linux made by a copy, and it stops the build instead. Files
#       copied on an earlier build that no family names now are removed
#       (artifacts/devices.applied), so dropping a family drops its files.
#
#       pack: each phone's device tree, and the boot image its bootloader
#       takes. A profile lists its phones, one line each:
#
#           #> phone NAME DTB HEADER
#
#       NAME is what the image is called (dist/boot-NAME.img), DTB the device
#       tree under arch/arm64/boot/dts/, and HEADER the Android boot header
#       version the phone's bootloader takes. The kernel goes in gzipped, the
#       way every Qualcomm bootloader of these years takes it, with the
#       profile's command line in the header, since such a bootloader always
#       passes a command line of its own and a built-in one is then never
#       read. The same Image is dist/bootaa64.efi, for a phone whose
#       bootloader chains to UEFI.
#
set -eu
. src/build/host.sh
die() { printf 'mobile: %s\n' "$*" >&2; exit 1; }

apply() {
        manifest=artifacts/devices.applied
        families=$(key devices)
        [ -d linux ] || die "no linux/ to lay the files over"

        wanted=$(mktemp)
        trap 'rm -f "$wanted"' EXIT
        for family in $families; do
                case $family in *[!a-z0-9_-]*|'') die "bad family name '$family'" ;; esac
                root=mobile/devices/$family/kernel
                [ -d "$root" ] || die "no $root"
                (cd "$root" && find . -type f | sed 's#^\./##') >> "$wanted"
        done
        sort -u -o "$wanted" "$wanted"

        #       What an earlier build copied and nothing names now.
        if [ -f "$manifest" ]; then
                for path in $(sort -u "$manifest" | comm -23 - "$wanted"); do
                        case $path in */../*|../*|/*) die "refusing path $path" ;; esac
                        rm -f -- "linux/$path"
                done
        fi

        for family in $families; do
                root=mobile/devices/$family/kernel
                for path in $(cd "$root" && find . -type f | sed 's#^\./##'); do
                        target=linux/$path
                        if [ -f "$target" ] && ! grep -qxF "$path" "$manifest" 2>/dev/null; then
                                cmp -s "$root/$path" "$target" || die "$path is in Linux already: $family would change it by a copy"
                        fi
                        mkdir -p "$(dirname "$target")"
                        cmp -s "$root/$path" "$target" 2>/dev/null || cp "$root/$path" "$target"
                        case $path in
                        arch/*/boot/dts/*.dts)
                                makefile=$(dirname "$target")/Makefile
                                dtb=$(basename "$path" .dts).dtb
                                grep -q "[ =]$dtb\$" "$makefile" ||
                                        printf 'dtb-y += %s\n' "$dtb" >> "$makefile"
                                ;;
                        esac
                done
        done
        cp "$wanted" "$manifest"
        printf 'devices: %s file(s) from %s\n' "$(wc -l < "$wanted" | tr -d ' ')" "${families:-no family}"
}

pack() {
        #       An image named is packed in place of the kernel's own: the
        #       exported image after the link group's stamp (build.sh).
        image=${1:-}
        [ -n "$image" ] || image=$(key_one kernel_image) || exit 1
        flags=$(key make_flags)
        cmdline=$(key cmdline)
        [ -f "$image" ] || die "no $image"
        rows=$(grep '^#> phone ' artifacts/.config | sed 's/^#> phone //') || true
        [ -n "$rows" ] || exit 0
        mkdir -p dist
        gzip -9 -n -c "$image" > artifacts/Image.gz
        #       A phone's root rides in the ramdisk, not in the kernel: the
        #       bootloader refuses an unpacked kernel much past 85 MB, and the
        #       profile leaves CONFIG_INITRAMFS_SOURCE empty for it. The same
        #       files the kernel would have taken (fs/), owned by root.
        ramdisk=
        if grep -qx 'CONFIG_INITRAMFS_SOURCE=""' linux/.config; then
                [ -d fs ] || die "no fs/ to make the root of"
                (cd fs && find . | LC_ALL=C sort | cpio -o -H newc -R 0:0 --quiet) | gzip -9 -n > artifacts/root.cpio.gz ||
                        die "the root did not pack"
                ramdisk=artifacts/root.cpio.gz
        fi
        dtbs=$(printf '%s\n' "$rows" | awk '{print $2}' | tr '\n' ' ')
        (cd linux && make -s $flags $dtbs) || die "the device trees did not build"
        set -- $rows
        while [ $# -ge 3 ]; do
                name=$1 dtb=$2 header=$3
                shift 3
                case $name in *[!a-z0-9_-]*|'') die "bad phone name '$name'" ;; esac
                ./build bootimg "dist/boot-$name.img" "v$header" artifacts/Image.gz \
                        "linux/arch/arm64/boot/dts/$dtb" "$cmdline" $ramdisk || die "boot-$name.img"
        done
}

case ${1:-} in
apply) apply ;;
pack) shift; pack "$@" ;;
*) die "usage: sh mobile/kernel.sh apply|pack" ;;
esac
