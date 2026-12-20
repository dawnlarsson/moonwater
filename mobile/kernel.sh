#!/bin/sh
#
#       The kernel's half of phone support: a profile's hooks.
#
#           sh mobile/kernel.sh apply       (the profile's pre hook)
#           sh mobile/kernel.sh pack [IMAGE] (the profile's post hook)
#           sh mobile/kernel.sh target NAME PROFILE  (the rows NAME builds)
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
#       A change to a file Linux has is a patch instead, in
#       mobile/devices/FAMILY/patches/, applied after the files are laid and
#       taken out again when it leaves (lay_patches says how).
#
#       A build for one phone (MOONWATER_PHONE=NAME in the environment, which
#       build.sh --device NAME sets, and --on phone sets from what the phone
#       in fastboot says it is) is slim. NAME is a profile row's, every
#       panel's row of a product (davinci is davinci-samsung and
#       davinci-visionox), or a phone list row's NAME, PRODUCT or CODENAME
#       that a profile row shares a device tree with. Only the families that
#       carry those rows' device trees are laid, and once they are, the
#       kernel's configuration (configured already: the pre hook runs after
#       olddefconfig) loses what other devices need and this one does not:
#
#       - every platform switch (arch/arm64/Kconfig.platforms) but the ones
#         the phone's device tree directory is built under;
#       - every driver another arm64 device tree binds and this phone's does
#         not. The phone's device trees are built and read back, every
#         compatible string in them is a need, and the compatible strings of
#         every arm64 device tree source are what some device has. A
#         driver's strings come from its of_device_id tables, and its option
#         from the Makefile line that builds its file, the way the kernel's
#         scripts/dtc/dt_to_config pairs them (that script runs git grep,
#         and the tree here is no git checkout). A driver stays when its
#         file is built with no option of its own (obj-y), when this phone
#         names any of its strings, when any of them has no vendor
#         (simple-framebuffer, gpio-keys: a bootloader adds such nodes), when
#         it has another way to bind (a PCI, USB, ACPI, platform or other id
#         table, or a platform: alias), or when it reads the machine's own
#         compatible.
#
#       olddefconfig then takes out what only those had under them, and puts
#       back what a kept option selects. A driver this phone's tree binds
#       that went with them stood on something cut: the cut options it
#       depends on, or that selected what it depends on, are given back (the
#       kernel's Kconfig files say which) and the cut made again. When
#       nothing cut explains the loss, the whole configuration is put back,
#       and the build is every driver's, as it is with no NAME. What was cut
#       is said, and kept in artifacts/slim/.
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
#       The phone list (mobile/phones) adds to a row of the same NAME. Its
#       PAGE becomes page=N, its DTBPLACE append, qcdt (a QCDT table, made
#       with build qcdt; version 0 only) or v2, its OFFSETS base= when a base
#       is set, its BOOTIMG seandroid, mtk and dhtb (a 512-byte DHTB header,
#       added here), and its CMDLINE words follow the profile's command line.
#       A value the row contradicts stops the pack. So does one boot.c cannot
#       write: a row sets only base=, so an OFFSETS value that is not boot.c's
#       fixed layout is refused, and pxa, blobpack, override, second and
#       legacy have no writer. A chain loader row reads none of the list's
#       boot-image columns.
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

#       Whether a profile's SHA-256 is 64 lower-case hex digits.
is_sha256() {
        case $1 in '' | *[!0-9a-f]*) return 1 ;; esac
        [ "${#1}" = 64 ]
}

#       The Makefile line that builds a file laid over the tree: dtb-y for a
#       device tree source, and obj-y for a driver's C file (under drivers/
#       or sound/), which is so built into the kernel with no Kconfig symbol
#       of its own (a family's driver goes in only with the device tree that
#       binds it). Anything else, such as a header or a .dtsi, is built by
#       what includes it.
build_line() {
        case $1 in
        */arch/*/boot/dts/*.dts) printf 'dtb-y += %s.dtb\n' "$(basename "$1" .dts)" ;;
        */drivers/*.c | */sound/*.c) printf 'obj-y += %s.o\n' "$(basename "$1" .c)" ;;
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

#       The profile's phone rows, NAME DTB HEADER [CHAIN URL SHA256], from a
#       composed configuration or a profile itself.
rows_in() {
        sed -n 's/^#> phone //p' "$1"
}

#       The profile rows a phone named NAME builds, one name a line, from the
#       rows of FILE: the row NAME; else every row NAME-PANEL (a product that
#       shipped with more than one panel); else the rows whose device tree is
#       that of a phone list row whose NAME, PRODUCT or CODENAME is NAME, or
#       which are named for that row's PRODUCT. Nothing when none is.
target_names() {
        want=$1 file=$2
        case $want in '' | *[!A-Za-z0-9_.-]*) return 0 ;; esac
        found=$(rows_in "$file" | awk -v w="$want" '$1 == w { print $1 }')
        [ -n "$found" ] || found=$(rows_in "$file" | awk -v w="$want" 'index($1, w "-") == 1 { print $1 }')
        if [ -z "$found" ] && [ -f mobile/phones ]; then
                listed=$(awk -v w="$want" '/^#/ || NF == 0 { next }
                        $1 == w || $2 == w || $3 == w { print $4, ($2 == "-" ? "" : $2) }' mobile/phones)
                [ -z "$listed" ] || found=$(rows_in "$file" | awk -v listed="$listed" '
                        BEGIN { n = split(listed, l, "\n"); for (i = 1; i <= n; i++) { split(l[i], f, " "); dtb[f[1]] = 1; if (f[2] != "") product[f[2]] = 1 } }
                        { p = $1; sub(/-.*/, "", p) }
                        ($2 in dtb) || ($1 in product) || (p in product) { print $1 }')
        fi
        [ -z "$found" ] || printf '%s\n' "$found" | awk '!seen[$0]++'
}

#       The device families (mobile/devices/FAMILY) that carry the source of
#       one of the device trees named, each once. A tree Linux has needs none.
families_for() {
        for dtb; do
                for dir in mobile/devices/*/kernel; do
                        [ -f "$dir/arch/arm64/boot/dts/${dtb%.dtb}.dts" ] || continue
                        family=${dir#mobile/devices/}
                        printf '%s\n' "${family%/kernel}"
                done
        done | awk '!seen[$0]++' | tr '\n' ' '
}

#       The phone this build is for, as profile row names on one line, or
#       nothing for every phone. A NAME that names no row stops the build: it
#       was asked for, and building every phone instead would hide that.
slim_target() {
        want=${MOONWATER_PHONE:-}
        [ -n "$want" ] || return 0
        names=$(target_names "$want" artifacts/.config)
        [ -n "$names" ] || die "no phone $want in the profile's #> phone rows or the phone list: the phones are $(rows_in artifacts/.config | awk '{ print $1 }' | tr '\n' ' ')"
        printf '%s\n' "$names" | tr '\n' ' '
}

#       The strings of every compatible property in the device tree source on
#       stdin, one a line: a property may run over several lines to its ';'.
compat_strings() {
        awk '
        !on && /(^|[^A-Za-z0-9_-])compatible[ \t]*=/ { on = 1; sub(/.*compatible[ \t]*=/, "") }
        on {
                rest = $0
                while (match(rest, /"[^"]*"/)) {
                        print substr(rest, RSTART + 1, RLENGTH - 2)
                        rest = substr(rest, RSTART + RLENGTH)
                }
                if (index($0, ";")) on = 0
        }'
}

#       The drivers of drivers/ and sound/, as "CONFIG_X STRING" for each
#       compatible string a driver's of_device_id tables hold and each option
#       that builds its file, and "CONFIG_X !" for a driver that stays
#       whatever the phone's tree says (another id table, a platform: alias,
#       a match on the machine). A file's option is read off the Makefile line
#       that names its object, following a composite object (foo-y +=
#       file.o) to the line that builds foo.o; a file built with no option of
#       its own (obj-y) has none, and is never cut.
driver_map() {
        out=$1
        find linux/drivers linux/sound \( -name Makefile -o -name Kbuild \) -type f > "$out.makefiles" ||
                die "could not list the kernel's Makefiles"
        #       grep says 1 for a batch of files with none in them, which is
        #       no failure: an empty list is.
        find linux/drivers linux/sound -name '*.c' -type f -exec grep -l '\.compatible[[:space:]]*=' {} + > "$out.files" || :
        [ -s "$out.files" ] || die "could not list the kernel's device tree drivers"
        xargs awk '
        function flush() { if (file != "" && why != "") print "K", file, why; why = "" }
        FNR == 1 { flush(); file = FILENAME }
        /\.compatible[ \t]*=[ \t]*"/ {
                rest = $0
                while (match(rest, /\.compatible[ \t]*=[ \t]*"[^"]*"/)) {
                        s = substr(rest, RSTART, RLENGTH)
                        sub(/^[^"]*"/, "", s)
                        sub(/"$/, "", s)
                        if (s != "") print "C", file, s
                        rest = substr(rest, RSTART + RLENGTH)
                }
        }
        match($0, /struct[ \t]+[a-z0-9_]+_device_id/) {
                kind = substr($0, RSTART, RLENGTH)
                sub(/^struct[ \t]+/, "", kind)
                sub(/_device_id$/, "", kind)
                if (kind !~ /^(of|i2c|spi|spmi)$/) why = kind
        }
        /MODULE_ALIAS\("platform:/ { why = "alias" }
        /of_machine_|of_root|of_find_node_by_path\("\/"\)/ { why = "machine" }
        END { flush() }
        ' < "$out.files" > "$out.drivers" || die "could not read the kernel's device tree drivers"
        awk -v list="$out.makefiles" '
        function norm(p) { while (sub(/\/\.\//, "/", p)) ; return p }
        function parse(dir, s,    lhs, rhs, cfg, name, kind, n, w, i) {
                if (!match(s, /^[ \t]*[A-Za-z0-9_.$()-]+[ \t]*[+:]?=/)) return
                lhs = substr(s, RSTART, RLENGTH)
                rhs = substr(s, RSTART + RLENGTH)
                sub(/[ \t]*[+:]?=$/, "", lhs)
                sub(/^[ \t]*/, "", lhs)
                cfg = "-"
                if (match(lhs, /-\$\(CONFIG_[A-Za-z0-9_]+\)$/)) {
                        cfg = substr(lhs, RSTART + 3, RLENGTH - 4)
                        name = substr(lhs, 1, RSTART - 1)
                } else if (match(lhs, /-(y|m|objs)$/)) {
                        name = substr(lhs, 1, RSTART - 1)
                } else return
                kind = name == "obj" ? "o" : "p"
                n = split(rhs, w, /[ \t]+/)
                for (i = 1; i <= n; i++)
                        if (w[i] ~ /^[A-Za-z0-9_.\/-]+\.o$/)
                                gate[norm(dir "/" w[i])] = gate[norm(dir "/" w[i])] "\n" kind " " cfg " " norm(dir "/" name ".o")
        }
        #       The options that build an object, blank-separated, and "!"
        #       among them when some line builds it with no option.
        function resolve(key,    recs, n, i, f, got) {
                if (key in busy) return ""
                busy[key] = 1
                got = ""
                n = split(gate[key], recs, "\n")
                for (i = 2; i <= n; i++) {
                        split(recs[i], f, " ")
                        if (f[2] != "-") got = got " " f[2]
                        else if (f[1] == "p") got = got resolve(f[3])
                        else got = got " !"
                }
                delete busy[key]
                return got
        }
        BEGIN {
                while ((getline mk < list) > 0) {
                        dir = mk
                        sub(/\/[^\/]*$/, "", dir)
                        text = ""
                        while ((getline l < mk) > 0) {
                                if (l ~ /\\$/) { text = text substr(l, 1, length(l) - 1) " "; continue }
                                parse(dir, text l)
                                text = ""
                        }
                        if (text != "") parse(dir, text)
                        close(mk)
                }
        }
        {
                file = $2
                if (!(file in opts)) {
                        obj = file
                        sub(/\.c$/, ".o", obj)
                        opts[file] = resolve(obj)
                }
                if (opts[file] == "" || opts[file] ~ /!/) next
                n = split(opts[file], o, " ")
                for (i = 1; i <= n; i++) print o[i], ($1 == "K" ? "!" : $3)
        }
        ' "$out.drivers" | LC_ALL=C sort -u > "$out" || die "could not pair the drivers with their options"
        rm -f "$out.makefiles" "$out.files" "$out.drivers"
}

#       What the kernel's Kconfig files say of each option, one fact a line:
#       "dep SYM OTHER" where SYM's depends on lines, or an if block around
#       it, name OTHER, and "sel SYM OTHER" where SYM selects OTHER. A help
#       text runs until a line that starts at the margin or a new entry.
kconfig_graph() {
        find linux -name 'Kconfig*' -type f ! -path 'linux/tools/*' -exec awk '
        function names(expr, into,    rest, got) {
                rest = expr
                got = ""
                while (match(rest, /[A-Z][A-Z0-9_]*[A-Z0-9]/)) {
                        got = got " " substr(rest, RSTART, RLENGTH)
                        rest = substr(rest, RSTART + RLENGTH)
                }
                return got
        }
        FNR == 1 { cur = ""; depth = 0; help = 0 }
        help && /^[^ \t]|^[ \t]*(menu)?config[ \t]/ { help = 0 }
        help { next }
        /^[ \t]*(menu)?config[ \t]+[A-Za-z0-9_]+/ {
                cur = $2
                for (i = 1; i <= depth; i++) {
                        m = split(cond[i], w, " ")
                        for (j = 1; j <= m; j++) print "dep", cur, w[j]
                }
                next
        }
        /^[ \t]*(choice|endchoice|comment|menu|endmenu|source|mainmenu)([ \t]|$)/ { cur = ""; next }
        /^if[ \t]/ { cond[++depth] = names(substr($0, 3)); next }
        /^endif/ { if (depth) depth--; next }
        /^[ \t]+(---)?help(---)?[ \t]*$/ { help = 1; next }
        cur != "" && /^[ \t]+depends[ \t]+on[ \t]/ {
                sub(/^[ \t]+depends[ \t]+on[ \t]/, "")
                m = split(names($0), w, " ")
                for (j = 1; j <= m; j++) print "dep", cur, w[j]
                next
        }
        cur != "" && /^[ \t]+select[ \t]+[A-Za-z0-9_]+/ { print "sel", cur, $2 }
        ' {} + > "$1" || die "could not read the kernel's Kconfig files"
}

#       The options set (y or m) in a kernel configuration, one a line.
options_on() {
        sed -n 's/^\(CONFIG_[A-Za-z0-9_]*\)=[ym]$/\1/p' "$1" | LC_ALL=C sort -u
}

#       Cuts linux/.config to the phone whose device trees are named.
slim_cut() {
        label=$1
        shift
        dir=artifacts/slim
        mkdir -p "$dir"
        flags=$(key make_flags)
        [ -f linux/.config ] || die "no linux/.config: the kernel is not configured"
        slim_undo
        rm -f "$dir/kconfig" "$dir/given.back"
        : > "$dir/given.back"
        cp linux/.config "$dir/config.full"
        options_on linux/.config > "$dir/on.before"

        #       The phone's own trees, built and read back with the kernel's
        #       dtc: what the phone has, every node, disabled ones too, since
        #       a bootloader may turn one on.
        (cd linux && make -s $flags "$@") || die "the device trees of $label did not build"
        : > "$dir/need.dts"
        for dtb; do
                linux/scripts/dtc/dtc -q -I dtb -O dts "linux/arch/arm64/boot/dts/$dtb" >> "$dir/need.dts" ||
                        die "could not read $dtb back"
        done
        compat_strings < "$dir/need.dts" | LC_ALL=C sort -u > "$dir/need.compatible"
        #       What any arm64 device has: every device tree source, the
        #       families' included, laid or not.
        find linux/arch/arm64/boot/dts mobile/devices/*/kernel/arch/arm64/boot/dts \
                \( -name '*.dts' -o -name '*.dtsi' \) -type f -exec cat {} + |
                compat_strings | LC_ALL=C sort -u > "$dir/all.compatible" ||
                die "could not read the arm64 device trees"
        driver_map "$dir/drivers"

        #       The platform switches the phone's trees are built under: the
        #       options on the dtb- lines of their directories' Makefiles.
        for dtb; do
                sed -n 's/^dtb-\$(CONFIG_\([A-Za-z0-9_]*\)).*/CONFIG_\1/p' "linux/arch/arm64/boot/dts/${dtb%/*}/Makefile"
        done | LC_ALL=C sort -u > "$dir/platforms.need"
        sed -n 's/^config \([A-Za-z0-9_]*\)$/CONFIG_\1/p' linux/arch/arm64/Kconfig.platforms |
                LC_ALL=C sort -u > "$dir/platforms.all"
        [ -s "$dir/platforms.need" ] || die "no platform switch builds the device trees of $label"

        awk -v dir="$dir" '
        FILENAME == dir "/need.compatible" { need[$0] = 1; next }
        FILENAME == dir "/all.compatible" { have[$0] = 1; next }
        FILENAME == dir "/on.before" { on[$0] = 1; next }
        FILENAME == dir "/platforms.need" { platform_need[$0] = 1; next }
        FILENAME == dir "/platforms.all" { if (($0 in on) && !($0 in platform_need)) print "platform", $0; next }
        {
                if ($2 == "!") keep[$1] = 1
                else if ($2 in need) wanted[$1] = 1
                else if ($2 !~ /,/) keep[$1] = 1
                else if ($2 in have) other[$1] = 1
        }
        END {
                for (o in other) if ((o in on) && !(o in keep) && !(o in wanted)) print "driver", o
                for (o in wanted) if (o in on) print "needed", o
        }
        ' "$dir/need.compatible" "$dir/all.compatible" "$dir/on.before" "$dir/platforms.need" \
                "$dir/platforms.all" "$dir/drivers" | LC_ALL=C sort > "$dir/decided" ||
                die "could not decide the cut"
        awk '$1 != "needed" { print $2 }' "$dir/decided" | LC_ALL=C sort > "$dir/cut.asked"
        awk '$1 == "needed" { print $2 }' "$dir/decided" > "$dir/needed"

        #       The cut, and olddefconfig after it. A driver this phone's
        #       tree binds that went with it stood on something cut: what it
        #       depends on that went, and whatever cut option selected that,
        #       are given back (the kernel's Kconfig files say which), and the
        #       cut is made again, until nothing it needs goes or nothing is
        #       left to give back.
        kept_back=0
        while :; do
                awk -v cut="$dir/cut.asked" '
                BEGIN { while ((getline c < cut) > 0) off[c] = 1 }
                match($0, /^CONFIG_[A-Za-z0-9_]+=/) {
                        name = substr($0, 1, RLENGTH - 1)
                        if (name in off) { print "# " name " is not set"; next }
                }
                { print }
                ' "$dir/config.full" > linux/.config || die "could not write the cut configuration"
                (cd linux && make -s $flags olddefconfig) || die "the cut configuration did not take"
                options_on linux/.config > "$dir/on.after"
                LC_ALL=C comm -23 "$dir/needed" "$dir/on.after" > "$dir/lost"
                [ -s "$dir/lost" ] || break
                [ -f "$dir/kconfig" ] || kconfig_graph "$dir/kconfig"
                awk -v dir="$dir" '
                FILENAME == dir "/kconfig" {
                        if ($1 == "dep") deps["CONFIG_" $2] = deps["CONFIG_" $2] " CONFIG_" $3
                        else sels["CONFIG_" $3] = sels["CONFIG_" $3] " CONFIG_" $2
                        next
                }
                FILENAME == dir "/on.before" { before[$0] = 1; next }
                FILENAME == dir "/on.after" { after[$0] = 1; next }
                FILENAME == dir "/cut.asked" { asked[$0] = 1; next }
                { queue[++n] = $0 }
                END {
                        for (i = 1; i <= n; i++) {
                                s = queue[i]
                                if (s in seen) continue
                                seen[s] = 1
                                if (s in asked) { print s; continue }
                                m = split(deps[s], d, " ")
                                for (j = 1; j <= m; j++)
                                        if ((d[j] in before) && !(d[j] in after)) queue[++n] = d[j]
                                m = split(sels[s], d, " ")
                                for (j = 1; j <= m; j++) if (d[j] in asked) print d[j]
                        }
                }
                ' "$dir/kconfig" "$dir/on.before" "$dir/on.after" "$dir/cut.asked" "$dir/lost" |
                        LC_ALL=C sort -u > "$dir/back"
                if [ ! -s "$dir/back" ]; then
                        cp "$dir/config.full" linux/.config
                        say "$label: the cut took drivers its own device tree binds ($(tr '\n' ' ' < "$dir/lost")), and nothing cut explains it, so the build keeps every driver"
                        return 0
                fi
                kept_back=$((kept_back + $(count_of "$dir/back")))
                LC_ALL=C comm -23 "$dir/cut.asked" "$dir/back" > "$dir/cut.next"
                mv "$dir/cut.next" "$dir/cut.asked"
                cat "$dir/back" >> "$dir/given.back"
        done
        LC_ALL=C comm -23 "$dir/on.before" "$dir/on.after" > "$dir/cut"
        cp linux/.config "$dir/config.cut"
        say "$label: $(count_of "$dir/on.before") options on, $(count_of "$dir/on.after") after the cut. Cut: $(grep -c '^platform ' "$dir/decided" || true) platform switches and $(grep -c '^driver ' "$dir/decided" || true) drivers only other devices' trees bind, less $kept_back given back for what this phone's drivers stand on, and $(LC_ALL=C comm -23 "$dir/cut" "$dir/cut.asked" | count_of -) options only they had under them; $(LC_ALL=C comm -23 "$dir/cut.asked" "$dir/cut" | count_of -) came back, selected by what stays (artifacts/slim/)"
}

#       Lines in a file, or in stdin for '-'.
count_of() {
        if [ "$1" = - ]; then wc -l; else wc -l < "$1"; fi | tr -d ' '
}

#       The configuration as it was made, when linux/.config is still the one
#       the last slim build cut: the build made no configuration since, and
#       a build for every phone, or another phone, starts from the whole one.
slim_undo() {
        [ -f artifacts/slim/config.cut ] && [ -f artifacts/slim/config.full ] || return 0
        if cmp -s linux/.config artifacts/slim/config.cut; then
                cp artifacts/slim/config.full linux/.config
        fi
        rm -f artifacts/slim/config.cut
}

#       The SHA-256 of a file, or '-' when there is none.
sum_or_absent() {
        if [ -f "$1" ]; then sha256_of "$1"; else printf '%s\n' -; fi
}

#       The release of the tree under linux/, as its Makefile spells it
#       (7.4.0-rc5), so what was patched in one release is never read back
#       against another's files.
tree_release() {
        [ -f linux/Makefile ] || return 0
        awk -F '[ \t]*=[ \t]*' '
        $1 == "VERSION" { v = $2 }
        $1 == "PATCHLEVEL" { p = $2 }
        $1 == "SUBLEVEL" { s = $2 }
        $1 == "EXTRAVERSION" { e = $2 }
        $1 == "NAME" { exit }
        END { if (v != "") print v "." p "." s e }' linux/Makefile
}

#       The paths a patch changes, one a line and each once, read off its
#       "diff --git a/X b/Y" lines and its "--- a/X" "+++ b/Y" pairs with the
#       first component taken off, as git apply takes it. A side that is
#       /dev/null (a file made or removed) names nothing; a quoted path is
#       printed as "!" so the caller refuses it.
patch_paths() {
        awk '
        function take(s) {
                sub(/\t.*/, "", s)
                if (s == "/dev/null") return
                if (s ~ /^"/) { print "!"; return }
                if (!sub(/^[^\/]*\//, "", s)) { print "!"; return }
                print s
        }
        /^diff --git / { take($3); take($4); next }
        /^--- / { minus = substr($0, 5); next }
        /^\+\+\+ / && minus != "" { take(minus); take(substr($0, 5)) }
        { minus = "" }
        ' "$1" | awk '!seen[$0]++'
}

#       Fixes to files Linux already has, carried as patches: a family's
#       mobile/devices/FAMILY/patches/NNNN-name.patch, each a unified diff
#       against the kernel tree as git format-patch writes it, with where it
#       comes from in its header. They are applied after the families' files
#       are laid, the families in the profile's order and each family's
#       patches in name order, so two patches that change one file apply one
#       over the other. A patch two families carry byte for byte is applied
#       once.
#
#       Every file a patch changes goes back to what Linux has before the
#       patches are applied again, so a patch removed or changed, or a family
#       dropped, never leaves its change behind. The kernel's own copy of each
#       such file is kept in artifacts/patches.original/, and
#       artifacts/patches.applied says, a line a file, the SHA-256 of that
#       copy and of what the patches made of it. A file in linux/ that is
#       what the patches made is taken back to the copy; one that is not (the
#       tree was extracted again, or the release moved) is the kernel's own
#       already, and its copy is kept afresh. The patches are applied in a
#       scratch tree first, with git apply, which takes a patch whole or not
#       at all and takes no hunk whose context is not exact: one that does
#       not apply stops the build naming it, the hunk git could not place,
#       and the patches before it that change the same file, with linux/ as
#       it was. Only the files whose bytes change are written, so a build
#       with the same patches touches nothing.
#
#       A patch may not change a file a family lays (the family's copy is
#       where that change belongs), nor a Makefile the families add build
#       lines to (the lines would be kept in the kernel's copy of it).
lay_patches() {
        record=artifacts/patches.applied
        saved=artifacts/patches.original
        stage=$(mktemp -d) || die "could not make a scratch directory"
        mkdir "$stage/base" "$stage/tree" || die "could not make a scratch directory"
        : > "$stage/order"
        : > "$stage/sums"
        : > "$stage/touch"
        : > "$stage/old"
        : > "$stage/touch.done"

        #       The patches, in the order they apply, each once by its bytes.
        for family in $families; do
                dir=mobile/devices/$family/patches
                [ -d "$dir" ] || continue
                (cd "$dir" && find . ! -name . -prune -print) > "$stage/list" || die "could not list $dir"
                LC_ALL=C sort "$stage/list" > "$stage/list.sorted"
                while IFS= read -r name; do
                        name=${name#./}
                        case $name in
                        [0-9][0-9][0-9][0-9]-*.patch) ;;
                        *) die "$dir/$name is not a patch named NNNN-name.patch" ;;
                        esac
                        case $name in *[!A-Za-z0-9_.,+-]*) die "$dir/$name: a patch's name is letters, digits and _.,+-" ;; esac
                        [ -f "$dir/$name" ] || die "$dir/$name is not a file"
                        sum=$(sha256_of "$dir/$name")
                        grep -qxF "$sum" "$stage/sums" && continue
                        printf '%s\n' "$sum" >> "$stage/sums"
                        printf '%s\n' "$dir/$name" >> "$stage/order"
                done < "$stage/list.sorted"
        done

        if [ ! -s "$stage/order" ] && [ ! -f "$record" ]; then
                rm -rf -- "$stage"
                return 0
        fi

        #       The files each patch changes, as "patch TAB path", checked.
        #       The Makefiles add_build writes to are those of the laid files
        #       that have a build line.
        while IFS= read -r file; do
                if [ -n "$(build_line "linux/$file")" ]; then
                        printf '%s/Makefile\n' "$(dirname "$file")"
                fi
        done < "$wanted" > "$stage/makefiles"
        while IFS= read -r patch; do
                patch_paths "$patch" > "$stage/paths" || die "could not read $patch"
                [ -s "$stage/paths" ] || die "$patch changes no file: not a unified diff against linux/"
                while IFS= read -r path; do
                        case $path in
                        '!' | '' | /* | ../* | */../* | */.. | *[!A-Za-z0-9_.,+/-]*)
                                die "$patch: a path it changes is not a plain path under linux/ (${path})" ;;
                        esac
                        if grep -qxF "$path" "$wanted"; then
                                die "$patch changes $path, which a family lays: change the family's copy instead"
                        fi
                        if grep -qxF "$path" "$stage/makefiles"; then
                                die "$patch changes $path, which the families add build lines to: carry the change as a family's file or drop it"
                        fi
                        printf '%s%s%s\n' "$patch" "$tab" "$path" >> "$stage/touch"
                done < "$stage/paths"
        done < "$stage/order"
        cut -d "$tab" -f2 "$stage/touch" | LC_ALL=C sort -u > "$stage/new"

        #       What the last build patched, when it patched this release.
        release=$(tree_release)
        [ -n "$release" ] || die "cannot read the kernel's release from linux/Makefile"
        if [ -f "$record" ]; then
                was=$(sed -n 's/^release //p' "$record")
                if [ "$was" = "$release" ]; then
                        grep '^file ' "$record" > "$stage/old" || :
                else
                        say "patches: linux/ is $release, the last patches were applied to ${was:-an unknown release}: its files are taken as the kernel's own"
                        rm -rf artifacts/patches.original
                fi
        fi
        awk '{ print $4 }' "$stage/old" | cat - "$stage/new" | LC_ALL=C sort -u > "$stage/all"

        #       The kernel's own copy of every file in either set, laid in
        #       base/, as "path SUM RESULTS" in known (RESULTS the sums
        #       linux/ may hold now that are the patches' doing).
        : > "$stage/known"
        while IFS= read -r path; do
                case $path in '' | /* | .. | ../* | */../* | */.. | *[!A-Za-z0-9_.,+/-]*) die "$record names $path" ;; esac
                cur=$(sum_or_absent "linux/$path")
                entry=$(awk -v p="$path" '$4 == p { print $2, $3; exit }' "$stage/old")
                from=linux/$path
                results=-
                if [ -n "$entry" ]; then
                        orig=${entry% *}
                        case ,${entry#* }, in
                        *",$cur,"*)
                                results=${entry#* }
                                from=$saved/$path
                                [ "$orig" = - ] || [ "$(sum_or_absent "$from")" = "$orig" ] ||
                                        die "$from is not the copy of linux/$path kept before it was patched (build with --force to extract the kernel again)"
                                [ "$orig" != - ] || from=""
                                ;;
                        *)
                                [ "$cur" = "$orig" ] || say "patches: linux/$path is not what the last build left: taken as the kernel's own"
                                ;;
                        esac
                fi
                if [ -n "$from" ] && [ -f "$from" ]; then
                        mkdir -p "$(dirname "$stage/base/$path")"
                        cp "$from" "$stage/base/$path" || die "could not copy $from"
                fi
                printf '%s %s %s\n' "$path" "$(sum_or_absent "$stage/base/$path")" "$results" >> "$stage/known"
        done < "$stage/all"

        #       The patches applied over the kernel's copies, in the scratch
        #       tree only.
        while IFS= read -r path; do
                [ -f "$stage/base/$path" ] || continue
                mkdir -p "$(dirname "$stage/tree/$path")"
                cp "$stage/base/$path" "$stage/tree/$path"
        done < "$stage/new"
        if [ -s "$stage/order" ]; then
                command -v git > /dev/null 2>&1 || die "no git here: the families' patches are applied with git apply"
        fi
        here=$(pwd)
        while IFS= read -r patch; do
                if ! (cd "$stage/tree" && GIT_CEILING_DIRECTORIES=$stage git apply --verbose --whitespace=nowarn "$here/$patch") > "$stage/out" 2>&1; then
                        sed -n '/^Checking patch/d; /^Hunk #.* succeeded/d; s/^/    /p' "$stage/out" >&2
                        earlier=$(awk -F "$tab" -v p="$patch" '
                                FNR == NR { if ($1 == p) mine[$2] = 1; next }
                                ($2 in mine) && !seen[$1]++ { print $1 }' "$stage/touch" "$stage/touch.done" | tr '\n' ' ')
                        earlier=${earlier% }
                        if [ -n "$earlier" ]; then
                                die "$patch does not apply to linux/ ($release) with $earlier applied before it, changing the same file: the hunk git could not place is above"
                        fi
                        die "$patch does not apply to linux/ ($release): the hunk git could not place is above"
                fi
                awk -F "$tab" -v p="$patch" '$1 == p' "$stage/touch" >> "$stage/touch.done"
        done < "$stage/order"

        #       Kept before linux/ changes: the kernel's copy of each file now
        #       patched, and a record that takes for ours both what the last
        #       patches made and what these make, so a build stopped half way
        #       through the writes below still finds every file's copy.
        mkdir -p artifacts
        : > "$stage/record"
        printf 'release %s\n' "$release" > "$stage/record.mid"
        while read -r path orig results; do
                made=$(sum_or_absent "$stage/base/$path")
                if grep -qxF "$path" "$stage/new"; then
                        made=$(sum_or_absent "$stage/tree/$path")
                        if [ "$orig" != - ]; then
                                mkdir -p "$(dirname "$saved/$path")"
                                cmp -s "$stage/base/$path" "$saved/$path" 2> /dev/null ||
                                        cp "$stage/base/$path" "$saved/$path" || die "could not keep $saved/$path"
                        else
                                rm -f -- "$saved/$path"
                        fi
                        printf 'file %s %s %s\n' "$orig" "$made" "$path" >> "$stage/record"
                fi
                case $results in -) results=$made ;; *) results=$results,$made ;; esac
                printf 'file %s %s %s\n' "$orig" "$results" "$path" >> "$stage/record.mid"
        done < "$stage/known"
        mv "$stage/record.mid" "$record.new" && mv "$record.new" "$record" || die "could not write $record"

        #       linux/ written: what the patches made, and the kernel's own
        #       copy back where no patch changes a file any more.
        changed=0
        while read -r path orig results; do
                from=$stage/base/$path
                grep -qxF "$path" "$stage/new" && from=$stage/tree/$path
                if [ -f "$from" ]; then
                        cmp -s "$from" "linux/$path" 2> /dev/null && continue
                        mkdir -p "$(dirname "linux/$path")"
                        cp "$from" "linux/$path" || die "could not write linux/$path"
                elif [ -e "linux/$path" ]; then
                        rm -f -- "linux/$path"
                else
                        continue
                fi
                changed=$((changed + 1))
                if ! grep -qxF "$path" "$stage/new"; then
                        say "patches: linux/$path is the kernel's own again"
                fi
        done < "$stage/known"

        { printf 'release %s\n' "$release"; cat "$stage/record"; } > "$record.new" &&
                mv "$record.new" "$record" || die "could not write $record"
        while read -r path orig results; do
                if ! grep -qxF "$path" "$stage/new"; then
                        rm -f -- "$saved/$path"
                fi
        done < "$stage/known"
        if [ -d "$saved" ]; then
                find "$saved" -depth -type d -empty -exec rmdir {} \; 2> /dev/null || :
        fi
        printf 'patches: %s patch(es) over %s file(s), %s written\n' \
                "$(count_of "$stage/order")" "$(count_of "$stage/new")" "$changed"
        rm -rf -- "$stage"
}

apply() {
        manifest=artifacts/devices.applied
        [ -d linux ] || die "no linux/ to lay the files over"

        phone_target=$(slim_target)
        phone_target=${phone_target% }
        [ ! -f linux/.config ] || slim_undo
        if [ -n "$phone_target" ]; then
                #       One phone: only the families its trees come from.
                dtbs=$(rows_in artifacts/.config | awk -v t=" $phone_target " 'index(t, " " $1 " ") { print $2 }' | awk '!seen[$0]++' | tr '\n' ' ')
                dtbs=${dtbs% }
                families=$(families_for $dtbs)
                families=${families% }
                say "slim build for $phone_target (${MOONWATER_PHONE}): device trees $dtbs; families ${families:-none, Linux has the trees}; --all-phones builds every phone"
        else
                #       Each family once, however many times the profile names it.
                families=""
                for family in $(key devices); do
                        case $family in *[!a-z0-9_-]*|'') die "bad family name '$family'" ;; esac
                        case " $families " in *" $family "*) ;; *) families="$families $family" ;; esac
                done
                families=${families# }
        fi

        wanted=$(mktemp) && stale=$(mktemp) && pairs=$(mktemp) && list=$(mktemp) ||
                die "could not make temporary files"
        stage=""
        trap 'rm -f "$wanted" "$stale" "$pairs" "$list"; [ -z "$stage" ] || rm -rf -- "$stage"' EXIT

        #       Every family's files as "directory TAB path", in the order they
        #       are laid; a path two families share is checked below.
        for family in $families; do
                root=mobile/devices/$family/kernel
                [ -d "$root" ] || die "no $root"
                #       find's status is kept: a pipe would hide it behind sed's.
                (cd "$root" && find . -type f) > "$list" || die "could not list $root"
                while IFS= read -r path; do
                        printf '%s%s%s\n' "$root" "$tab" "${path#./}" >> "$pairs"
                done < "$list"
        done
        dups=$(cut -d "$tab" -f2 "$pairs" | LC_ALL=C sort | uniq -d | tr '\n' ' ')
        dups=${dups% }
        #       A file more than one family carries (a binding header two SoC
        #       families share) is laid once when every copy is the same bytes;
        #       copies that differ would leave the kernel whichever came last.
        differ=""
        for path in $dups; do
                first=""
                for family in $families; do
                        copy=mobile/devices/$family/kernel/$path
                        [ -f "$copy" ] || continue
                        if [ -z "$first" ]; then
                                first=$copy
                        elif ! cmp -s "$first" "$copy"; then
                                differ="$differ $path"
                                break
                        fi
                done
        done
        [ -z "$differ" ] || die "in more than one family, and not the same:$differ"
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
        lay_patches
        #       The phone pack builds for, read there and by a pack made again
        #       later from a stamped image.
        if [ -n "$phone_target" ]; then
                printf '%s\n' "$phone_target" > artifacts/slim.target
                slim_cut "$phone_target" $dtbs
        else
                rm -f artifacts/slim.target
        fi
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

#       The phone list's row for NAME, if the list has one. A profile row the
#       list lacks is built from the profile alone.
phone_row() {
        [ -f mobile/phones ] || return 1
        awk -v want="$1" '/^#/ || NF == 0 { next } $1 == want { found = 1 } END { exit !found }' mobile/phones
}

#       One column of NAME's row in the phone list, read by the column the
#       list's own header names, as phone.sh reads it. A '-' is a field no
#       source sets, so it reads as nothing.
phone_col() {
        v=$(awk -v want="$1" -v col="$2" '
        /^#   [A-Z][A-Z0-9_]*  / { n++; if ($2 == col) at = n; next }
        /^#/ || NF == 0 { next }
        $1 == want { if (at) print $at; exit }
        ' mobile/phones) || die "could not read mobile/phones"
        case $v in -) v= ;; esac
        printf '%s\n' "$v"
}

#       The options of the header being worked on, each after a '+'. An option
#       the row already has is not added again.
has_opt() {
        case "$opts+" in *"+$1+"*) return 0 ;; esac
        return 1
}
add_opt() { opts="$opts+$1"; }

#       boot.c writes each load address as the base plus a fixed offset, the
#       layout the Qualcomm bootloaders take, and a row can set only base=. So
#       a list offset that is not that fixed one is a layout boot.c cannot
#       write, and the pack stops with the value named.
offset_is() {
        [ "$(( $3 ))" -eq "$4" ] ||
                die "$1: the phone list's flash_offset_$2 is $3, and boot.c writes the $2 at base plus $(printf '0x%x' "$4"); a row sets only base=, so this phone cannot be built yet"
}

#       A row's header with what the phone list says added to its options. The
#       header is printed. A value the row contradicts, or one this script
#       cannot write, stops the pack with the reason. A chain loader row reads
#       none of the list's boot-image columns: its loader builds the image.
#       The phone list's name for a profile row: the row's own name when the
#       list has it, or else the list's row with the same device tree, since a
#       profile may name a phone shortly where the list names it by its tree.
#       Nothing when the list has neither.
list_name() {
        if phone_row "$1"; then
                printf '%s\n' "$1"
        elif [ -f mobile/phones ]; then
                awk -v d="$2" '/^#/ || NF == 0 { next } $4 == d { print $1; exit }' mobile/phones
        fi
}
row_header() {
        name=$1 dtb=$2 header=$3 chain=$4
        base=${header%%+*}
        opts=${header#"$base"}
        name=$(list_name "$name" "$dtb")
        if [ -z "$name" ]; then
                printf '%s\n' "$header"
                return 0
        fi
        list_dtb=$(phone_col "$name" DTB)
        [ -z "$list_dtb" ] || [ "$list_dtb" = "$dtb" ] ||
                die "$name: the phone list's DTB is $list_dtb, and the row's is $dtb"
        list_head=$(phone_col "$name" HEADER)
        [ -z "$list_head" ] || [ "$list_head" = "$base" ] ||
                die "$name: the phone list's HEADER is $list_head, and the row's is header version $base"
        if [ -n "$chain" ]; then
                printf '%s\n' "$header"
                return 0
        fi

        page=$(phone_col "$name" PAGE)
        if [ -n "$page" ]; then
                have=$(printf '%s\n' "$opts" | tr '+' '\n' | sed -n 's/^page=//p')
                if [ -n "$have" ]; then
                        [ "$have" = "$page" ] || die "$name: the row's page=$have, and the phone list's PAGE is $page"
                else
                        opts="$opts+page=$page"
                fi
        fi

        dtbplace=$(phone_col "$name" DTBPLACE)
        case $dtbplace in
        '') ;;
        append) if ! has_opt append; then add_opt append; fi ;;
        qcdt)
                [ "$base" = 0 ] || die "$name: DTBPLACE qcdt is a QCDT table in a version 0 image, and this row is version $base"
                if has_opt append; then die "$name: DTBPLACE qcdt is a QCDT table, which +append cannot carry"; fi
                ;;
        v2) [ "$base" = 2 ] || die "$name: DTBPLACE v2 is header version 2, and this row is version $base" ;;
        volume) die "$name: DTBPLACE volume is the device tree on a chain loader's boot volume, and this row has no chain loader" ;;
        *) die "$name: DTBPLACE '$dtbplace' is not append, qcdt, v2 or volume" ;;
        esac

        for word in $(phone_col "$name" BOOTIMG | tr ',' ' '); do
                case $word in
                seandroid | mtk) if ! has_opt "$word"; then add_opt "$word"; fi ;;
                dhtb) ;;
                second) die "$name: BOOTIMG second is a device tree in the second stage (dtb_second), which boot.c writes only as a QCDT table" ;;
                pxa) die "$name: BOOTIMG pxa is Marvell's PXA header (pxa-mkbootimg), which boot.c does not write" ;;
                blobpack) die "$name: BOOTIMG blobpack is an ASUS BlobTools blob, not an Android boot image" ;;
                override) die "$name: BOOTIMG override is a payload file in place of the kernel, which this script does not take" ;;
                legacy) die "$name: BOOTIMG legacy is a U-Boot legacy ramdisk (mkimage), and this script writes EFI or a chain loader" ;;
                *) die "$name: BOOTIMG '$word' is not one this script knows" ;;
                esac
        done

        offs=$(phone_col "$name" OFFSETS)
        if [ -n "$offs" ]; then
                separate=no
                [ "$dtbplace" != qcdt ] || separate=yes
                if [ "$base" = 2 ] && ! has_opt append; then separate=yes; fi
                base_raw=
                for pair in $(printf '%s\n' "$offs" | tr ',' ' '); do
                        key=${pair%%=*}
                        raw=${pair#*=}
                        case $key in
                        base) base_raw=$raw ;;
                        kernel) offset_is "$name" kernel "$raw" $((0x8000)) ;;
                        ramdisk) offset_is "$name" ramdisk "$raw" $((0x1000000)) ;;
                        tags) offset_is "$name" tags "$raw" $((0x100)) ;;
                        second) [ "$separate" = no ] || offset_is "$name" second "$raw" $((0xf00000)) ;;
                        dtb) [ "$separate" = no ] || offset_is "$name" dtb "$raw" $((0x1f00000)) ;;
                        *) die "$name: flash_offset_$key is not base, kernel, ramdisk, second, tags or dtb" ;;
                        esac
                done
                if [ -n "$base_raw" ] && [ "$(( base_raw ))" -ne 0 ]; then
                        case $opts in
                        *+base=*) die "$name: the row gives base=, and the phone list's OFFSETS base is $base_raw" ;;
                        *) opts="$opts+base=$base_raw" ;;
                        esac
                fi
        fi
        printf '%s%s\n' "$base" "$opts"
}

#       The words a phone's own kernel command line adds to the profile's: the
#       list's CMDLINE column, its ';' read as blanks (a ',' is inside words,
#       as in console=ttyMSM0,115200). The androidboot. words belong to the
#       system a phone shipped with, and the profile's line says the console is
#       the screen and the USB gadget and no earlycon starves the watchdog on
#       toco, so a list that names either stops the pack.
row_cmdline() {
        for word in $(phone_col "$1" CMDLINE | tr ';' ' '); do
                case $word in
                #       pmaports' own initramfs switches: our root is the ramdisk
                #       the pack makes, so these words do nothing here.
                PMOS_* | pmos_*) continue ;;
                androidboot.*) die "$1: CMDLINE $word is an Android boot word, for the system the phone shipped with" ;;
                earlycon* | console=*) die "$1: CMDLINE $word is a serial console, and the profile's console is the screen and the USB gadget" ;;
                esac
                printf '%s ' "$word"
        done
}

#       A Samsung whose bootloader wants a DHTB header has 512 bytes before its
#       image: the string DHTB and 508 zero bytes, as boot-deploy writes them.
prepend_dhtb() {
        { printf 'DHTB'; head -c 508 /dev/zero; cat "$1"; } > "$1.dhtb" &&
                mv -- "$1.dhtb" "$1" || die "$1 did not take its DHTB header"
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
        #       A build for one phone packs only its rows; what an earlier
        #       build packed for the others is taken out of dist/, so nothing
        #       there is from another kernel than this one.
        only=$(cat artifacts/slim.target 2> /dev/null || true)
        if [ -n "$only" ] && [ -n "$rows" ]; then
                for name in $(printf '%s\n' "$rows" | awk -v t=" $only " '!index(t, " " $1 " ") { print $1 }'); do
                        case $name in *[!a-z0-9_-]*|'') continue ;; esac
                        rm -f "dist/boot-$name.img" "dist/boot-$name.chain" "dist/$name.dtb" "dist/$name.qcdt"
                done
                rows=$(printf '%s\n' "$rows" | awk -v t=" $only " 'index(t, " " $1 " ")')
                [ -n "$rows" ] || die "none of the profile's #> phone rows is $only"
        fi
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
                        is_sha256 "$sum" || die "$name: not a SHA-256: '$sum'"
                elif [ -n "$url" ] || [ -n "$sum" ]; then
                        die "$name: a URL and SHA-256 are for a chain loader, and this row has no kind"
                fi
                ( row_header "$name" "$dtb" "$header" "$chain" ) > /dev/null
                if [ -z "$chain" ]; then ( row_cmdline "$(list_name "$name" "$dtb")" ) > /dev/null; fi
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
                #       cpio that failed is not hidden by gzip's status. The
                #       list is made to a file first: in a pipe, a find that
                #       failed would be hidden by the sort and cpio after it.
                (cd fs && find . > ../artifacts/root.list &&
                        LC_ALL=C sort -o ../artifacts/root.sorted ../artifacts/root.list &&
                        cpio -o -H newc -R 0:0 --quiet < ../artifacts/root.sorted) > artifacts/root.cpio ||
                        die "the root did not pack"
                rm -f artifacts/root.list artifacts/root.sorted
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
                        header=$(row_header "$name" "$dtb" "$header" "") || exit 1
                        listed=$(list_name "$name" "$dtb")
                        extra=$(row_cmdline "$listed") || exit 1
                        extra=${extra% }
                        dtbarg=linux/arch/arm64/boot/dts/$dtb
                        if [ "$(phone_col "$listed" DTBPLACE)" = qcdt ]; then
                                ./build qcdt "dist/$name.qcdt" "$dtbarg" < /dev/null || die "$name: its QCDT table did not build"
                                dtbarg=dist/$name.qcdt
                        fi
                        ./build bootimg "dist/boot-$name.img" "v$header" artifacts/Image.gz \
                                "$dtbarg" "$cmdline${extra:+ $extra}" $ramdisk < /dev/null ||
                                die "boot-$name.img"
                        case ,$(phone_col "$listed" BOOTIMG), in
                        *,dhtb,*) prepend_dhtb "dist/boot-$name.img" ;;
                        esac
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
        is_sha256 "$sum" || die "not a SHA-256: $sum"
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
#       The rows a phone's name builds, from the profile named (build.sh asks
#       before it builds); none is a failure, said.
target)
        [ $# -eq 3 ] || die "usage: sh mobile/kernel.sh target NAME PROFILE"
        [ -f "$3" ] || die "no profile $3"
        names=$(target_names "$2" "$3")
        [ -n "$names" ] || die "no phone $2 in $3's #> phone rows or the phone list: the phones are $(rows_in "$3" | awk '{ print $1 }' | tr '\n' ' ')"
        printf '%s\n' "$names"
        ;;
*) die "usage: sh mobile/kernel.sh apply|pack|target" ;;
esac
