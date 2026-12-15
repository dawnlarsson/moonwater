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
#       tree source or a driver's C file among them is added to its
#       directory's Makefile, so the kernel's own build makes it. These are
#       the files a family's mainline work has that the kernel we build has
#       not taken yet: device trees first, and drivers where the kernel has
#       none. A family's files
#       leave once mainline has them.
#
#       A file the kernel already has is not overwritten: that would be a
#       change to Linux made by a copy, and it stops the build instead. Files
#       copied on an earlier build that no family names now are removed
#       (artifacts/devices.applied), so dropping a family drops its files, and
#       a device tree dropped takes its line out of the Makefile with it.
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
#       HEADER may name options after the version, each after a '+':
#       append (the device tree at the end of the kernel), mtk (a MediaTek
#       header on the kernel and the ramdisk), seandroid (Samsung's trailer),
#       page=N and base=ADDR. boot.c says what each does and refuses what it
#       cannot write. A version 3 or 4 phone takes its device tree in
#       vendor_boot, which pack does not write, so its row needs +append. A
#       chain loader row takes no options. A phone that checks AVB takes the
#       vbmeta image of mobile/vbmeta.c, so there is no AVB footer here.
#
set -eu
. src/build/host.sh
say() { printf 'mobile: %s\n' "$*" >&2; }
die() { say "$*"; exit 1; }

#       The tab between a family's directory and a path in the lists apply
#       keeps, so a path with a blank in it stays one field.
tab=$(printf '\t')

#       SHA-256 of a file's contents, as the hex digits alone. sha256sum is
#       on every build host but a Mac, which has shasum.
sha256_of() {
        if command -v sha256sum > /dev/null 2>&1; then
                sha256sum < "$1" | cut -d' ' -f1
        else
                shasum -a 256 < "$1" | cut -d' ' -f1
        fi
}

#       The Makefile line that builds a file laid over the tree: dtb-y for a
#       device tree source, and obj-y for a driver's C file, which is so
#       built into the kernel with no Kconfig symbol of its own (a family's
#       driver goes in only with the device tree that binds it). Anything
#       else, such as a header or a .dtsi, is built by what includes it.
build_line() {
        case $1 in
        */arch/*/boot/dts/*.dts) printf 'dtb-y += %s.dtb\n' "$(basename "$1" .dts)" ;;
        */drivers/*.c) printf 'obj-y += %s.o\n' "$(basename "$1" .c)" ;;
        esac
}

#       Adds a file's build line to its directory's Makefile. The Makefile
#       must already exist: a directory without one would have a new
#       Makefile made with only this line, and nothing built from it.
add_build() {
        line=$(build_line "$1")
        [ -n "$line" ] || return 0
        makefile=$(dirname "$1")/Makefile
        [ -f "$makefile" ] || die "$makefile is missing: $1 has no Makefile to build it from"
        #       Built already when any line of the Makefile ends in the same
        #       target, whatever condition it is under.
        if ! awk -v t="${line##* }" '{ n = split($0, w, /[ =]/); if (w[n] == t) found = 1 } END { exit !found }' "$makefile"; then
                #       A Makefile whose last line has no newline gets one first,
                #       or the line added would join the last one.
                if [ -s "$makefile" ] && [ -n "$(tail -c 1 "$makefile")" ]; then
                        printf '\n' >> "$makefile"
                fi
                printf '%s\n' "$line" >> "$makefile"
        fi
}

#       Takes out the line add_build made. grep's status 1 is only "no line
#       left", and anything else stops here, so a Makefile that could not be
#       read is never truncated.
drop_build() {
        line=$(build_line "$1")
        [ -n "$line" ] || return 0
        makefile=$(dirname "$1")/Makefile
        [ -f "$makefile" ] || return 0
        grep -vxF "$line" "$makefile" > "$makefile.new" || [ $? -eq 1 ] ||
                die "could not read $makefile"
        cat "$makefile.new" > "$makefile"
        rm -f -- "$makefile.new"
}

apply() {
        manifest=artifacts/devices.applied
        [ -d linux ] || die "no linux/ to lay the files over"

        #       Each family once, however many times the profile names it.
        families=""
        for family in $(key devices); do
                case $family in *[!a-z0-9_-]*|'') die "bad family name '$family'" ;; esac
                case " $families " in *" $family "*) ;; *) families="$families $family" ;; esac
        done
        families=${families# }

        wanted=$(mktemp) && stale=$(mktemp) && pairs=$(mktemp) && list=$(mktemp) ||
                die "could not make temporary files"
        trap 'rm -f "$wanted" "$stale" "$pairs" "$list"' EXIT

        #       Every family's files as "directory TAB path", in the order they
        #       are laid, with each path named once.
        for family in $families; do
                root=mobile/devices/$family/kernel
                [ -d "$root" ] || die "no $root"
                (cd "$root" && find . -type f | sed 's#^\./##') > "$list" || die "could not list $root"
                while IFS= read -r path; do
                        printf '%s%s%s\n' "$root" "$tab" "$path" >> "$pairs"
                done < "$list"
        done
        dups=$(cut -d "$tab" -f2 "$pairs" | LC_ALL=C sort | uniq -d | tr '\n' ' ')
        dups=${dups% }
        [ -z "$dups" ] || die "in more than one family: $dups"
        cut -d "$tab" -f2 "$pairs" | LC_ALL=C sort -u > "$wanted"

        #       What an earlier build copied and nothing names now. The old
        #       manifest is read, and only then is the new one written.
        if [ -f "$manifest" ]; then
                LC_ALL=C sort -u "$manifest" | LC_ALL=C comm -23 - "$wanted" > "$stale"
                while IFS= read -r path; do
                        case $path in */../*|../*|/*|'') die "refusing path $path" ;; esac
                        drop_build "linux/$path"
                        rm -f -- "linux/$path"
                done < "$stale"
        fi

        #       Checked for every file before the first is copied, so a file
        #       Linux has stops the build with nothing half laid.
        while IFS=$tab read -r root path; do
                target=linux/$path
                if [ -f "$target" ] && ! grep -qxF "$path" "$manifest" 2> /dev/null; then
                        cmp -s "$root/$path" "$target" ||
                                die "$path is in Linux already: $root would change it by a copy"
                fi
        done < "$pairs"

        while IFS=$tab read -r root path; do
                target=linux/$path
                mkdir -p "$(dirname "$target")"
                cmp -s "$root/$path" "$target" 2> /dev/null || cp "$root/$path" "$target"
                add_build "$target"
        done < "$pairs"

        mkdir -p artifacts
        cp "$wanted" "$manifest"
        printf 'devices: %s file(s) from %s\n' "$(wc -l < "$wanted" | tr -d ' ')" "${families:-no family}"
}

#       A row's options: the words after the '+'s in HEADER. Each is one of
#       the names boot.c takes; boot.c checks the numbers and the pairs.
row_options() {
        case $2 in +|*++*|*+) die "$1: an option is empty in '$2'" ;; esac
        for opt in $(printf '%s\n' "${2#+}" | tr '+' ' '); do
                case $opt in
                append | mtk | seandroid) ;;
                page=* | base=*) ;;
                *) die "$1: option '$opt' is not append, mtk, seandroid, page=N or base=ADDR" ;;
                esac
        done
        repeated=$(printf '%s\n' "${2#+}" | tr '+' '\n' | sed 's/=.*//' | LC_ALL=C sort | uniq -d | tr '\n' ' ')
        repeated=${repeated% }
        [ -z "$repeated" ] || die "$1: an option is given twice: $repeated"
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
        [ -f linux/.config ] || die "no linux/.config: the kernel is not configured"
        mkdir -p dist artifacts

        #       Every row is checked before anything is built, so a bad row
        #       stops the pack before an image is written.
        dups=$(printf '%s\n' "$rows" | awk '{ print $1 }' | LC_ALL=C sort | uniq -d | tr '\n' ' ')
        dups=${dups% }
        [ -z "$dups" ] || die "phone $dups is in the profile more than once: each NAME is one image"
        while read -r name dtb header chain url sum; do
                case $name in *[!a-z0-9_-]*|'') die "bad phone name '$name'" ;; esac
                case $dtb in ''|/*|*..*|*[!A-Za-z0-9._/-]*) die "$name: bad device tree '$dtb'" ;; esac
                case $dtb in *.dtb) ;; *) die "$name: $dtb is not a .dtb" ;; esac
                base=${header%%+*}
                case $base in 0 | 1 | 2 | 3 | 4) ;; *) die "$name: header version '$base' is not 0 to 4" ;; esac
                opts=${header#"$base"}
                if [ -n "$chain" ]; then
                        [ -z "$opts" ] || die "$name: a chain loader takes no boot image options, and this row has '$opts'"
                else
                        row_options "$name" "$opts"
                        case $base in
                        3 | 4)
                                case $opts in
                                *+append*) ;;
                                *) die "$name: a version 3 or 4 phone's device tree is in vendor_boot, which pack does not write; +append puts it in the kernel" ;;
                                esac ;;
                        esac
                fi
                if [ -n "$chain" ]; then
                        case $chain in *[!a-z0-9-]*) die "$name: bad chain loader kind '$chain'" ;; esac
                        case $url in https://*) ;; *) die "$name: a chain loader comes over https, not '$url'" ;; esac
                        case $sum in ''|*[!0-9a-f]*) die "$name: not a SHA-256: '$sum'" ;; esac
                        [ "${#sum}" = 64 ] || die "$name: not a SHA-256: '$sum'"
                elif [ -n "$url" ] || [ -n "$sum" ]; then
                        die "$name: a URL and SHA-256 are for a chain loader, and this row has no kind"
                fi
        done <<ROWS
$rows
ROWS

        gzip -9 -n -c "$image" > artifacts/Image.gz || die "the kernel did not compress"
        #       A phone's root rides in the ramdisk, not in the kernel: the
        #       bootloader refuses an unpacked kernel much past 85 MB, and the
        #       profile leaves CONFIG_INITRAMFS_SOURCE empty for it. The same
        #       files the kernel would have taken (fs/), owned by root.
        ramdisk=
        if grep -qx 'CONFIG_INITRAMFS_SOURCE=""' linux/.config; then
                [ -d fs ] || die "no fs/ to make the root of"
                #       The archive is written before it is compressed, so a
                #       cpio that failed is not hidden by gzip's status.
                (cd fs && find . | LC_ALL=C sort | cpio -o -H newc -R 0:0 --quiet) > artifacts/root.cpio ||
                        die "the root did not pack"
                gzip -9 -n -c artifacts/root.cpio > artifacts/root.cpio.gz || die "the root did not compress"
                rm -f artifacts/root.cpio
                ramdisk=artifacts/root.cpio.gz
        fi
        dtbs=$(printf '%s\n' "$rows" | awk '{print $2}' | tr '\n' ' ')
        (cd linux && make -s $flags $dtbs) || die "the device trees did not build"
        while read -r name dtb header chain url sum; do
                rm -f "dist/boot-$name.img" "dist/boot-$name.chain"
                [ -f "linux/arch/arm64/boot/dts/$dtb" ] || die "$name: $dtb did not build"
                if [ -n "$chain" ]; then
                        chain_get "$url" "$sum" "dist/boot-$name.img" ||
                                die "$name: its $chain loader is not in dist/boot-$name.img"
                        printf '%s\n' "$chain" > "dist/boot-$name.chain"
                        cp "linux/arch/arm64/boot/dts/$dtb" "dist/$name.dtb"
                else
                        ./build bootimg "dist/boot-$name.img" "v$header" artifacts/Image.gz \
                                "linux/arch/arm64/boot/dts/$dtb" "$cmdline" $ramdisk < /dev/null ||
                                die "boot-$name.img"
                fi
        done <<ROWS
$rows
ROWS
}

#       A chain loader, fetched once into artifacts/chain/ and held to its
#       SHA-256 every time it is used: a file that does not match is not
#       booted, and is fetched again. The download goes to a .part name and is
#       checked there, so only a file that matches is renamed into the cache.
#       Called in an || context, where set -e does not stop a failing step,
#       so each step that matters says whether it failed.
chain_get() {
        url=$1 sum=$2 out=$3
        case $url in https://*) ;; *) die "a chain loader comes over https: $url" ;; esac
        case $sum in ''|*[!0-9a-f]*) die "not a SHA-256: $sum" ;; esac
        [ "${#sum}" = 64 ] || die "not a SHA-256: $sum"
        file=${url##*/}
        case $file in ''|.*|*[!A-Za-z0-9._-]*) die "a chain loader's file name is letters, digits, '.', '-' and '_': $url" ;; esac
        cached=artifacts/chain/$file
        mkdir -p artifacts/chain || return 1
        if [ -f "$cached" ] && [ "$(sha256_of "$cached")" = "$sum" ]; then
                :
        else
                rm -f "$cached" "$cached.part" || return 1
                if command -v curl > /dev/null 2>&1; then
                        curl -fsSL --proto '=https' --proto-redir '=https' -o "$cached.part" "$url" < /dev/null
                elif command -v wget > /dev/null 2>&1; then
                        wget -q -O "$cached.part" "$url" < /dev/null
                else
                        die "neither curl nor wget here: a chain loader needs one to fetch $url"
                fi || { rm -f "$cached.part"; say "cannot fetch $url"; return 1; }
                have=$(sha256_of "$cached.part")
                [ "$have" = "$sum" ] || { rm -f "$cached.part"; say "$file is $have, and the profile says $sum"; return 1; }
                mv "$cached.part" "$cached" || return 1
        fi
        cp "$cached" "$out" || return 1
}

case ${1:-} in
apply) apply ;;
pack) shift; pack "$@" ;;
*) die "usage: sh mobile/kernel.sh apply|pack" ;;
esac
