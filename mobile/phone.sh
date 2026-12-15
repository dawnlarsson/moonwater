#!/bin/sh
#
#       A phone in fastboot, from the machine it is plugged into.
#
#           sh mobile/phone.sh boot [NAME]      run this build
#           sh mobile/phone.sh install [NAME]   run it, and make it what the phone boots
#           sh mobile/phone.sh info             what the phone says of itself
#           sh mobile/phone.sh product          its codename, if one is in fastboot now
#           sh mobile/phone.sh logs             the logs of Moonwater running on it now
#
#       A phone whose profile row names a chain loader (U-Boot) runs
#       Moonwater as an install in its userdata partition, booted as EFI:
#       both boot and install write userdata whole (Android's data is gone),
#       then boot starts the chain loader from memory and install writes it
#       to the boot partition, so the phone starts Moonwater on its own from
#       then on. A phone without one boots dist/boot-NAME.img, from memory
#       (boot) or from its boot partition (install). Both modes boot an
#       unsigned image, so both also write the phone's vbmeta partitions with
#       verification off and empty its dtbo partitions; a version 3 or 4 image
#       has its device tree in vendor_boot, which is written too. Nothing else
#       on the phone is written.
#
#       Run in a build directory, after a build of a phone profile
#       (arch/arm.mobile): dist/boot-NAME.img are its images and ./build
#       speaks fastboot (mobile/fastboot.c) and Odin (mobile/odin.c). sh
#       build.sh --on phone gets here on whichever linked machine the phone is
#       plugged into.
#
#       What a phone is, it says itself: its codename (getvar product)
#       picks the image, dist/boot-CODENAME.img, or one of
#       dist/boot-CODENAME-*.img where a codename shipped with more than one
#       panel and NAME picks it. One variable a call: getvar all hangs
#       Xiaomi's bootloader until the phone is held off. A Samsung says
#       nothing of its model over Download mode, so its image is NAME, or the
#       build's only image.
#
#       The phone list (mobile/phones) is read by the column its own header
#       names, so a column the list does not carry is no value, and is said
#       as a guess where the script needs one.
#
#       What bootloaders do that is in the way, and what is done here:
#
#       - Locked: nothing boots but what the vendor signed, and a locked phone
#         takes no write at all, not even a partial one. It is refused before
#         the first write, saying why: a carrier SKU whose get_unlock_ability is
#         0 cannot be unlocked; otherwise the list's UNLOCK column names the
#         maker's way (Mi Unlock, a Motorola code, a token, ...). Nothing here
#         unlocks, relocks, or runs flashing lock or flash_all_lock.
#       - Critical partitions: a write the bootloader refuses for want of
#         unlock_critical (Fairphone's closes once Android has booted) says how
#         to open it, by rebooting straight to the bootloader. The first write
#         is the vbmeta, so that refusal comes before anything has landed.
#       - Verified boot: a bootloader that checks Android Verified Boot refuses
#         unsigned images. Each vbmeta partition the phone has, both slots on
#         A/B, is written with verification off (build vbmeta: libavb's flags
#         3, no key) before the boot is. The host's --disable-verity flags are
#         not used: recent platform-tools fail them with an AVB_MAGIC error.
#       - The dtbo partition: the bootloader lays the vendor's overlays over
#         the device tree it boots, and a mainline tree has none of the
#         labels they name. The overlay fails, the bootloader says OKAY to the
#         boot and stays in fastboot. Erased, every time (the stock ROM's
#         dtbo.img puts Android's back). A phone that refuses the erase, as
#         Motorola's does, gets a zero-filled image of exactly the partition's
#         size instead: a dtbo of another size fails the bootloader's preflash.
#       - Version 3 and 4 boot images: the device tree is in vendor_boot, a
#         partition of its own. dist/vendor_boot-NAME.img is written with the
#         boot image, and a phone with none is refused before anything is
#         erased.
#       - fastbootd and the bootloader: a logical partition (one in super) is
#         written only by fastbootd, every other partition only by the
#         bootloader's fastboot. Each write asks for its mode, and the phone
#         reboots to it (reboot-fastboot, reboot-bootloader) when it is not
#         in it already. The OEM, flashing and boot commands run only in the
#         bootloader, never in fastbootd.
#       - One boot a session: a second fastboot boot fails with "Load Error"
#         until the bootloader starts again, so a boot starts it again first.
#       - A/B phones: every partition is NAME_a or NAME_b, the one
#         current-slot names. A slot is set active only after every partition
#         written to it is written, boot last, and the bootloader must then
#         name it current-slot. A slot the bootloader marks unbootable is set
#         active as well, or the boot written to it is never tried. A bootloader
#         that refuses set_active in its own fastboot is tried once in fastbootd.
#         A phone with a boot_a and no current slot is refused before any write.
#       - Sizes: a boot image larger than max-download-size or than the boot
#         partition is refused before it is sent. The userdata disk is a
#         sparse image, and goes in pieces no bigger than the smaller of
#         max-download-size and max-sparse-size (fastboot.c). Sizes the
#         bootloader gives are hex, with or without 0x, as AOSP reads them.
#       - Block size: the bootloader's logical-block-size, a decimal 512 or
#         4096 (or 0x-prefixed); without it the list's STORAGE column (eMMC
#         512, UFS 4096); without either, 4096, and that is said as a guess.
#       - fastboot boot refused: a locked bootloader, or one that has the
#         command off, says so. The image is installed to the boot partition
#         instead, and on "Load Error" to the other slot of an A/B phone, unless
#         the row has ARB set: then the current slot takes it.
#       - Booting OKAY means taken, not started: the phone is watched until
#         it leaves fastboot, and one that stays is a failure.
#       - Samsung phones have no fastboot. A Samsung in Download mode (vendor
#         04e8, the CDC data interface with two bulk endpoints) is flashed by
#         build odin: its PIT is saved, BOOT (or RECOVERY where the PIT has no
#         BOOT) gets the image, VBMETA (where the PIT has one) gets the
#         verification-off vbmeta, and the phone is rebooted. An image with no
#         SEANDROIDENFORCE trailer is refused: its row needs +seandroid. Two
#         Samsungs in Download mode are refused. Odin cannot boot an image
#         from memory, so a Samsung takes install only.
#       - Anti-rollback: getvar anti is the bootloader's own counter (Xiaomi's
#         ABL and XBL), not AVB's index, so it is shown and never refused. AVB's
#         index is the rollback_index at a rollback location in each vbmeta. A
#         phone that has raised its index (Motorola, Pixel) refuses an index-0
#         image: STOCK_VBMETA=PATH names the vbmeta.img of its current firmware,
#         and that image's index and location (build vbmeta-info) go into the
#         vbmeta partition's image. The list's ARB column is said when a source
#         names one, and a row with ARB set is never switched to its other slot,
#         which may hold an older bootloader.
#       - Qualcomm 9008 or 900e while waiting: the phone is in emergency
#         download, which takes a programmer its maker signed. Nothing here
#         carries one, so the wait stops and says where to go.
#       - Writers: a row whose WRITER is not fastboot or odin takes its image a
#         way this script does not speak, and is refused before anything is
#         written.
#       - Partitions no write goes to: the bootloader's, the radio's, and the
#         ones that name the phone (EFS, persist, fsg, fsc). Every write goes
#         through one function that checks this first.
#       - Images: when the build wrote dist/SHA256SUMS, each image sent must be
#         the bytes it names. Without that file, the images are not checked.
#
#       Logs: Moonwater on the phone keeps the log of every start (the
#       kernel's, the console's, what pstore held) in a partition of its own
#       that an install over userdata does not write, and gives what has not
#       been read over its USB gadget's second serial port
#       (src/sh/system.c, Logs). After a boot or an install, and before
#       anything is written when the phone is running Moonwater when this
#       starts, they are read (build phonelog) into
#       dist/phone-logs/PRODUCT-TIME.log, and dist/phone-logs/last names the
#       newest. The wait for Moonwater's gadget is three times as long as the
#       last one took on this machine (dist/phone-logs/.wait), and ten
#       minutes when none has been seen yet; it ends at once if the phone
#       comes back in fastboot or emergency download. A phone that never
#       shows itself is said to have sent nothing.
#
#       A phone that does not start Moonwater is in fastboot again, with what
#       was written still on it: the stock ROM's images for the same
#       partitions (boot, vbmeta, dtbo, vendor_boot) flash back over them.
#
set -eu
say() { printf 'phone: %s\n' "$*" >&2; }
die() { say "$*"; exit 1; }

written=
arb=
kind=
dev= iface= in= out=

#       The bulk endpoints of an interface, from sysfs: the in endpoint has 80
#       set in its address, the out endpoint does not. nbulk counts them.
endpoints_of() {
        cin= cout= nbulk=0
        for e in "$1"/ep_*; do
                [ "$(cat "$e/type" 2>/dev/null)" = Bulk ] || continue
                nbulk=$((nbulk + 1))
                case ${e##*/ep_} in
                [89a-f]?) cin=${e##*/ep_} ;;
                *) cout=${e##*/ep_} ;;
                esac
        done
}

#       The fastboot interface (class ff, subclass 42, protocol 03) in sysfs,
#       its device node and its two bulk endpoints. Two phones in fastboot at
#       once are refused: after a reboot the one picked first could be the
#       other, and the image would go to it.
find_phone() {
        found=
        for i in /sys/bus/usb/devices/*:*; do
                [ "$(cat "$i/bInterfaceClass" "$i/bInterfaceSubClass" "$i/bInterfaceProtocol" 2>/dev/null |
                        tr -d '\n')" = ff4203 ] || continue
                u=${i%:*}
                cdev=/dev/bus/usb/$(printf %03d "$(cat "$u/busnum")")/$(printf %03d "$(cat "$u/devnum")")
                endpoints_of "$i"
                [ -n "$cin" ] && [ -n "$cout" ] || continue
                [ -z "$found" ] || die "two phones are in fastboot, at $found and $cdev: unplug one, and try again"
                found=$cdev
                dev=$cdev iface=$(cat "$i/bInterfaceNumber") in=$cin out=$cout
        done
        [ -n "$found" ]
}

#       Moonwater's own gadget on a phone (src/sh/system.c): vendor 1d6b,
#       product 0104, named "Moonwater console and network". Its logs' port is
#       the second serial data interface (class 0a, protocol 00, two bulk
#       endpoints; NCM's data interface is protocol 01), as the gadget links
#       the shell's port first. moonwater says whether the gadget is there at
#       all; ldev, liface, lin and lout name the logs' port when it has one,
#       and lpacket its in endpoint's packet size.
find_moonwater() {
        moonwater= ldev= liface= lin= lout= lpacket=
        for u in /sys/bus/usb/devices/*; do
                [ "$(cat "$u/idVendor" 2>/dev/null)" = 1d6b ] || continue
                [ "$(cat "$u/idProduct" 2>/dev/null)" = 0104 ] || continue
                [ "$(cat "$u/product" 2>/dev/null)" = "Moonwater console and network" ] || continue
                moonwater=$u
                ports=0
                interfaces=$(for i in "$u":*; do
                        [ -d "$i" ] && printf '%s %s\n' "$(cat "$i/bInterfaceNumber" 2>/dev/null)" "$i"
                done | sort)
                while read -r number i; do
                        [ -n "$i" ] || continue
                        [ "$(cat "$i/bInterfaceClass" "$i/bInterfaceProtocol" 2>/dev/null | tr -d '\n')" = 0a00 ] || continue
                        endpoints_of "$i"
                        [ "$nbulk" -eq 2 ] && [ -n "$cin" ] && [ -n "$cout" ] || continue
                        ports=$((ports + 1))
                        [ "$ports" -eq 2 ] || continue
                        ldev=/dev/bus/usb/$(printf %03d "$(cat "$u/busnum")")/$(printf %03d "$(cat "$u/devnum")")
                        liface=$number lin=$cin lout=$cout
                        lpacket=$(cat "$i/ep_$cin/wMaxPacketSize" 2>/dev/null || true)
                done <<LIST
$interfaces
LIST
                return 0
        done
        return 1
}

#       The logs of Moonwater on the phone, into dist/phone-logs (see Logs
#       above). label names the file. Fails, saying why, when none came.
phone_logs() {
        label=$1
        logs_dir=dist/phone-logs
        mkdir -p "$logs_dir" || { say "could not make $logs_dir: the phone's logs were not read"; return 1; }
        kept=$(cat "$logs_dir/.wait" 2>/dev/null || true)
        case $kept in
        '' | *[!0-9]*) bound=600 bound_why="ten minutes, as no start of Moonwater has been seen here yet" ;;
        *) bound=$((kept * 3 + 1)) bound_why="three times the $kept s the last one took" ;;
        esac
        waited_from=$(date +%s)
        if ! find_moonwater; then
                say "waiting for Moonwater on the phone to show its USB console, up to $bound s ($bound_why)"
                while ! find_moonwater; do
                        if find_phone; then
                                say "the phone is in fastboot again: Moonwater did not stay up, and sent no logs"
                                return 1
                        fi
                        find_edl && { say "the phone is in emergency download (9008): Moonwater did not stay up, and sent no logs"; return 1; }
                        if [ $(($(date +%s) - waited_from)) -ge "$bound" ]; then
                                say "Moonwater on the phone never showed itself on USB in $bound s: no logs came back. The phone may still be starting, or its USB device mode is not up; the next boot sends what this one kept"
                                return 1
                        fi
                        sleep 0.5
                done
                printf '%s\n' "$(($(date +%s) - waited_from))" > "$logs_dir/.wait"
        fi
        if [ -z "$ldev" ] || [ -z "$lpacket" ]; then
                say "Moonwater's gadget is on the phone, but without a logs port (a tight or locked build gives none): no logs came back"
                return 1
        fi
        file=$logs_dir/$label-$(date +%Y%m%d-%H%M%S).log
        if said=$(./build phonelog "$ldev" "$liface" "$lout" "$lin" "$lpacket" "$file" "$bound"); then
                set -- $said
                printf '%s\n' "${file##*/}" > "$logs_dir/last"
                if [ "${2:-0}" -gt 0 ]; then
                        say "the phone's logs, $2 bytes through start ${1:-?}: $(pwd)/$file"
                else
                        say "the phone had no logs that were not read already: $(pwd)/$file is empty"
                fi
                return 0
        fi
        if [ -s "$file" ]; then
                printf '%s\n' "${file##*/}" > "$logs_dir/last"
                say "part of the phone's logs came back: $(pwd)/$file"
                return 0
        fi
        rm -f -- "$file"
        say "the phone's logs did not come back: the reason is above"
        return 1
}

#       A Samsung in Download mode: vendor 04e8, and its CDC data interface
#       (class 0a) with two bulk endpoints. The interface is named as Odin takes
#       it, number:alternate, both hex as sysfs spells them. Two of them, from
#       two phones or one, are refused: Odin would flash whichever answered.
find_odin() {
        found= count=0 oiface= oin= oout=
        for i in /sys/bus/usb/devices/*:*; do
                [ "$(cat "${i%:*}/idVendor" 2>/dev/null)" = 04e8 ] || continue
                [ "$(cat "$i/bInterfaceClass" 2>/dev/null)" = 0a ] || continue
                endpoints_of "$i"
                [ "$nbulk" -eq 2 ] && [ -n "$cin" ] && [ -n "$cout" ] || continue
                u=${i%:*}
                count=$((count + 1))
                found=/dev/bus/usb/$(printf %03d "$(cat "$u/busnum")")/$(printf %03d "$(cat "$u/devnum")")
                oiface=$(cat "$i/bInterfaceNumber"):$(cat "$i/bAlternateSetting") oin=$cin oout=$cout
        done
        [ "$count" -le 1 ] || die "$count Samsung download interfaces are plugged in: a Samsung in Download mode is refused next to another. Unplug all but one, and try again"
        [ -n "$found" ] || return 1
        dev=$found iface=$oiface in=$oin out=$oout
}

#       A Qualcomm phone in 9008 (or 900e) is in emergency download, which takes
#       only a programmer its maker signed. Nothing here carries one, so the
#       wait for fastboot stops at once rather than waiting ten minutes.
find_edl() {
        for d in /sys/bus/usb/devices/*; do
                [ "$(cat "$d/idVendor" 2>/dev/null)" = 05c6 ] || continue
                case $(cat "$d/idProduct" 2>/dev/null) in 9008 | 900e) return 0 ;; esac
        done
        return 1
}
#       A MediaTek phone in its boot ROM (0e8d:0003) or preloader (0e8d:2000)
#       is not in fastboot. The preloader also shows for a second or two on
#       every start on its way to the bootloader, so only one seen for 15 s on
#       end (30 polls) is taken as stuck there: mtk_seen counts them.
mtk_seen=0
mtk_watch() {
        if find_mtk; then mtk_seen=$((mtk_seen + 1)); else mtk_seen=0; fi
        [ "$mtk_seen" -lt 30 ] || mtk_stop
}
find_mtk() {
        for d in /sys/bus/usb/devices/*; do
                [ "$(cat "$d/idVendor" 2>/dev/null)" = 0e8d ] || continue
                case $(cat "$d/idProduct" 2>/dev/null) in 0003 | 2000) return 0 ;; esac
        done
        return 1
}
mtk_stop() {
        die "a MediaTek phone is in its boot ROM or preloader download mode, not fastboot, and phone.sh writes nothing to it. Unplug it, hold the key the phone list names for the bootloader (KEY) while it starts, and try again once it shows fastboot"
}
edl_stop() {
        die "a Qualcomm phone is in 9008 (emergency download) mode, which takes an image only through a programmer its maker signed. phone.sh carries none and writes nothing to it: the maker's authorised programmer, through the maker's own tool, or a service centre brings it back. Unplug it, and try again once it reaches fastboot"
}

#       Half seconds, until a phone is there in fastboot (wait_phone). A 9008
#       that shows up meanwhile stops the wait.
wait_phone() {
        n=$(($1 * 2))
        while [ "$n" -gt 0 ]; do
                find_phone && return 0
                find_edl && edl_stop
                mtk_watch
                sleep 0.5
                n=$((n - 1))
        done
        return 1
}

#       The first wait takes whichever phone comes: fastboot, or a Samsung in
#       Download mode, and kind says which.
wait_start() {
        n=$(($1 * 2))
        while [ "$n" -gt 0 ]; do
                if find_phone; then kind=fastboot; return 0; fi
                if find_odin; then kind=samsung; return 0; fi
                if find_edl; then edl_stop; fi
                mtk_watch
                sleep 0.5
                n=$((n - 1))
        done
        return 1
}

#       Half seconds, until the finder (find_phone by default) finds nothing.
wait_gone() {
        finder=${2:-find_phone}
        n=$(($1 * 2))
        while [ "$n" -gt 0 ]; do "$finder" || return 0; sleep 0.5; n=$((n - 1)); done
        return 1
}

fb() { ./build fastboot "$dev" "$iface" "$out" "$in" "$@"; }
#       The phone answers the Odin handshake once per visit to Download Mode,
#       so every command after the first says resume (odin_resumed).
odin_resumed=
odin_cmd() { ./build odin "$dev" "$iface" "$out" "$in" ${odin_resumed:+resume} "$@"; }
var() { fb "getvar:$1" 2>/dev/null | sed "s/^ *//" || true; }

#       A fastboot command whose answer is wanted, for its cause or its result.
#       The answer (the bootloader's INFO lines, and a FAIL's reason) is kept in
#       answer, and printed once the command has ended. False when it failed.
fb_said() {
        if answer=$(fb "$@" 2>&1); then
                [ -z "$answer" ] || printf '%s\n' "$answer" >&2
                return 0
        fi
        [ -z "$answer" ] || printf '%s\n' "$answer" >&2
        return 1
}

#       A size the bootloader says, in bytes. fastboot.c reads the download limits
#       as hex, with or without 0x, as AOSP does, and the partition sizes are read
#       the same way. Anything that is not hex digits is no size, and is said as
#       nothing, not as a shell error.
size_of() {
        hex=$1
        case $1 in 0[xX]*) hex=${1#??} ;; esac
        case $hex in '' | *[!0-9a-fA-F]*) return 0 ;; esac
        [ "${#hex}" -le 16 ] || return 0
        echo $((0x$hex))
}

#       A count the bootloader says in decimal, such as the anti-rollback index,
#       which is no size and is not read as hex.
count_of() {
        case $1 in '' | *[!0-9]*) return 0 ;; esac
        digits=$1
        while [ "${#digits}" -gt 1 ] && [ "${digits#0}" != "$digits" ]; do digits=${digits#0}; done
        echo "$digits"
}

#       fastbootd (is-userspace yes) or the bootloader's own fastboot. A
#       bootloader that does not know the variable is the bootloader's.
phone_mode() {
        if [ "$(var is-userspace)" = yes ]; then echo fastbootd; else echo bootloader; fi
}

#       The mode a partition is written in: a logical partition (one in super)
#       only in fastbootd, and every other partition only by the bootloader.
write_mode() {
        if [ "$(var "is-logical:$1")" = yes ]; then echo fastbootd; else echo bootloader; fi
}

#       The download limits. max is the most one whole download holds, and piece
#       the most one sparse piece holds: the smaller of max-download-size and
#       max-sparse-size, as fastboot.c cuts pieces.
read_limits() {
        max=$(size_of "$(var max-download-size)")
        sparse=$(size_of "$(var max-sparse-size)")
        piece=$max
        if [ -n "$sparse" ] && { [ -z "$piece" ] || [ "$sparse" -lt "$piece" ]; }; then piece=$sparse; fi
}

#       Reboots to the mode a write needs, unless the phone is in it already.
#       The limits are read again after a reboot: the size checks above used the
#       bootloader's, and fastbootd's can be smaller. A bootloader that refuses
#       the reboot says so (reboot-bootloader and reboot-fastboot are not every
#       bootloader's), and the phone stays where it is: its reason is printed,
#       and the phone is rebooted by hand. The wait for the phone to leave is
#       15 s, and to come back is 60 s: one user's log shows a reboot into fastbootd
#       finishing in 11 s, and the AOSP docs give no figure, so 60 s is the
#       margin, not a measurement.
at_mode() {
        now=$(phone_mode)
        if [ "$now" != "$1" ]; then
                say "$now: the next write needs $1, so the phone reboots to it"
                if [ "$1" = fastbootd ]; then fb_said reboot-fastboot || true; else fb_said reboot-bootloader || true; fi
                wait_gone 15 || die "the phone did not leave $now. If its bootloader refused the reboot, the answer is above: reboot the phone to $1 with its own menu (volume keys and the power button), wait for it, and run this again"
                wait_phone 60 || die "the phone did not come back to fastboot within a minute. Wait for it, or unplug it and plug it in again, then run this again. Nothing more was written"
                read_limits
        fi
}

#       A field of the phone list's row named NAME, by the column the list's own
#       header gives it: the "#   COLUMN  ..." lines, in order. Empty when the
#       list has no such column or no such row, and a caller that needs the
#       field says what it guessed instead.
list_field() {
        [ -f mobile/phones ] || return 0
        awk -v want="$1" -v col="$2" '
        /^#   [A-Z][A-Z0-9_]*  / { n++; if ($2 == col) at = n; next }
        /^#/ || NF == 0 { next }
        $1 == want { if (at) print $at; exit }
        ' mobile/phones
}

#       Partitions no write goes to: the bootloader's, the radio's, and the ones
#       that name the phone (its EFS, persist, fsg and fsc). Matched without
#       case, with a slot's _a or _b taken off first, because the names are
#       the same on every slot.
deny_part() {
        p=$(printf '%s' "$1" | tr 'A-Z' 'a-z')
        p=${p%_a}
        p=${p%_b}
        case $p in
        abl | aboot | xbl* | sbl* | tz | hyp | rpm | pmic | keymaster* | keymint* | cmnlib* | devcfg | bootloader | lk | lk2nd | uboot) return 0 ;;
        modem* | dsp | radio | bluetooth | qupfw | efs* | persist* | fsg | fsc) return 0 ;;
        esac
        return 1
}
deny_check() {
        deny_part "$1" || return 0
        die "$1 is never written: it holds the bootloader, the radio, or what names the phone (IMEI, Wi-Fi), and a write there can take them with it. Nothing was written"
}

#       The build's record of its images, in sha256sum's form, dist/SHA256SUMS,
#       when the build wrote one: each image sent must then be the bytes its
#       line names. Without the record that is said, not guessed.
image_record() {
        [ -f dist/SHA256SUMS ] || { say "the build wrote no dist/SHA256SUMS, so $* are not checked against a record"; return 0; }
        for f; do
                want=$(awk -v f="$f" '$2 == f { print $1; exit }' dist/SHA256SUMS)
                [ -n "$want" ] || die "$f has no line in dist/SHA256SUMS, the build's record of its images: nothing was written"
                got=$(sha256sum < "$f" | cut -d' ' -f1)
                [ "$got" = "$want" ] || die "$f is not the image the build recorded (its SHA-256 is $got, the record says $want): nothing was written"
        done
}

#       Every write to a partition goes through here, a flash or an erase, for a
#       fastboot phone and for a Samsung. A partition no write may touch is
#       refused first; the phone is put in the mode the partition needs; and a
#       refused flash says its cause. A partition that landed is listed in
#       written, which set_slot reads.
write_part() {
        deny_check "$2"
        if [ "$kind" = samsung ]; then
                [ "$1" = flash ] || die "a Samsung has no erase: $2 is not erased"
                odin_cmd flash "$2" "$3" || return 1
                written="$written $2"
                return 0
        fi
        at_mode "$(write_mode "$2")"
        if [ "$1" = erase ]; then
                fb_said "erase:$2"
                return
        fi
        if fb_said "flash:$2" "$3"; then
                written="$written $2"
                return 0
        fi
        explain "$answer" "$2"
        return 1
}

#       Writes FILE to PART, in the mode PART needs. A failed write says what
#       to check, and the bootloader's own refusal is printed above it.
flash_part() {
        write_part flash "$1" "$2" && return 0
        say "writing $1 failed: the answer is above. A phone that dropped off USB needs a port on the machine itself, not a hub or a USB 3 port"
        return 1
}

#       Erases PART, in the mode it needs. Fails when the phone refuses.
erase_part() {
        write_part erase "$1"
}

#       A partition the phone refuses to erase is written with a zero-filled
#       image of exactly its size: a dtbo of zeros carries no overlays, which is
#       what the erase was for, and a dtbo of any other size fails the
#       bootloader's preflash check.
zero_part() {
        part=$1 zsize=$2
        [ -z "$max" ] || [ "$zsize" -le "$max" ] ||
                die "$part refuses erase, and is $zsize bytes, more than $product takes in one download"
        head -c "$zsize" /dev/zero > "dist/zero-$part.img" || die "could not make dist/zero-$part.img"
        [ "$(wc -c < "dist/zero-$part.img" | tr -d ' ')" = "$zsize" ] ||
                die "dist/zero-$part.img is not $zsize bytes, the size $part reports: nothing was written"
        flash_part "$part" "dist/zero-$part.img" || die "$part refuses erase, and a zero image was refused too"
        say "zeroed $part, which refuses erase: its overlays stop a mainline device tree from booting"
}

#       The vbmeta partitions a phone has: vbmeta, and the ones Android 10 and
#       later add for the partitions it chains (vbmeta_system, vbmeta_vendor,
#       vbmeta_product, vbmeta_system_ext), each in both slots on A/B.
vbmeta_parts() {
        for vb in vbmeta vbmeta_system vbmeta_vendor vbmeta_product vbmeta_system_ext; do
                if [ -n "$suffix" ]; then echo "$vb"_a "$vb"_b; else echo "$vb"; fi
        done
}

#       STOCK_VBMETA names the vbmeta.img of the phone's current firmware. Its
#       rollback index and location (build vbmeta-info) are the phone's own, and
#       the vbmeta partition's image carries them, so a phone that has raised its
#       index takes the image. Read into stock_index and stock_loc, in decimal.
stock_rollback() {
        [ -f "$STOCK_VBMETA" ] || die "STOCK_VBMETA is $STOCK_VBMETA, which is not a file: nothing was written"
        info=$(./build vbmeta-info "$STOCK_VBMETA") ||
                die "could not read the rollback index of $STOCK_VBMETA (build vbmeta-info): nothing was written"
        stock_index=$(count_of "$(printf '%s\n' "$info" | sed -n 's/^rollback_index //p')")
        stock_loc=$(count_of "$(printf '%s\n' "$info" | sed -n 's/^rollback_index_location //p')")
        [ -n "$stock_index" ] && [ -n "$stock_loc" ] ||
                die "$STOCK_VBMETA has no rollback index and location that can be read: nothing was written"
        say "$STOCK_VBMETA has rollback index $stock_index at location $stock_loc: the vbmeta partition's image carries both"
}

#       Makes PART's verification-off image in OUT. The vbmeta partitions take the
#       stock index and location when STOCK_VBMETA gave them; every other image
#       is made as build vbmeta makes it, at index 0.
vbmeta_make() {
        case $1 in
        vbmeta | vbmeta_a | vbmeta_b)
                if [ -n "$stock_loc" ]; then
                        ./build vbmeta "$2" --rollback-index "$stock_index" --rollback-index-location "$stock_loc" "$1"
                        return
                fi
                ;;
        esac
        ./build vbmeta "$2" "$1"
}

#       A vbmeta write the bootloader refused. A rollback refusal names the option
#       that carries the phone's own index, unless it was given. A chained
#       partition (vbmeta_system and the rest) has an index of its own, which
#       STOCK_VBMETA does not carry and phone.sh does not read. Any other refusal
#       is the bootloader's, and the answer above says it.
vbmeta_refused() {
        case $(printf '%s' "$answer" | tr 'A-Z' 'a-z') in
        *rollback*)
                case $1 in
                vbmeta | vbmeta_a | vbmeta_b) ;;
                *) die "$1 was refused for its rollback index. It is a chained partition with an index of its own, which STOCK_VBMETA does not carry and phone.sh does not read" ;;
                esac
                if [ -n "$stock_loc" ]; then
                        die "$1 was refused with the stock vbmeta's rollback index $stock_index: STOCK_VBMETA must be the vbmeta.img of this phone's current firmware"
                fi
                die "$1 was refused: the phone's stored rollback index is higher than 0; give STOCK_VBMETA=<the vbmeta.img from this phone's current firmware> and run this again"
                ;;
        esac
        die "$1 was refused, and the bootloader's answer and the way out, if it has one, are above. Nothing more was written"
}

#       Each vbmeta partition the bootloader reports a size for gets an image
#       made for it with verification off (build vbmeta). Written before the
#       boot is: a bootloader that checks AVB refuses the unsigned boot against
#       a vbmeta it has not been told to skip. A partition the bootloader
#       reports no size for is not the phone's, and is left alone. The images
#       carry index 0, as build vbmeta makes them, unless STOCK_VBMETA gives the
#       phone's own index and location for the vbmeta partition.
vbmeta_off() {
        stock_index= stock_loc=
        [ -z "${STOCK_VBMETA:-}" ] || stock_rollback
        vb_list=
        for part in $(vbmeta_parts); do
                part_size=$(size_of "$(var "partition-size:$part")")
                [ -n "$part_size" ] && [ "$part_size" -gt 0 ] || continue
                vb_img="dist/vbmeta-off-$part.img"
                vbmeta_make "$part" "$vb_img" || die "could not make the vbmeta for $part"
                vb_bytes=$(wc -c < "$vb_img" | tr -d ' ')
                [ "$vb_bytes" -le "$part_size" ] ||
                        die "$vb_img is $vb_bytes bytes, and $part holds $part_size"
                [ -z "$max" ] || [ "$vb_bytes" -le "$max" ] ||
                        die "$vb_img is $vb_bytes bytes, and $product takes at most $max at once"
                vb_list="$vb_list $part"
        done
        if [ -z "$vb_list" ]; then
                say "$product reports no vbmeta partition's size: verification is left as the phone has it, and a checking bootloader may refuse the boot"
                return 0
        fi
        for part in $vb_list; do
                flash_part "$part" "dist/vbmeta-off-$part.img" || vbmeta_refused "$part"
                say "wrote $part with verification off${stock_index:+ (rollback_index $stock_index)}"
        done
}

#       The unlock ability, as the bootloader's variable or oem's answer gives
#       it: 1 when the phone can be unlocked, 0 for a carrier SKU that cannot.
ability_of() { sed -n -e 's/^.*get_unlock_ability: *\([0-9][0-9]*\).*$/\1/p' -e 's/^\([0-9][0-9]*\)$/\1/p' | tail -n 1; }
unlock_ability() {
        ability=$(var get_unlock_ability | ability_of)
        if [ -z "$ability" ]; then
                at_mode bootloader
                ability=$(fb "oem get_unlock_ability" 2>&1 | ability_of || true)
        fi
}

#       What a locked phone's maker asks for, by the list's UNLOCK column. Nothing
#       here is run: the person does it, and the wait each maker gives is said.
unlock_text() {
        case $1 in
        mi-unlock) say "unlock it with Xiaomi's Mi Unlock: it needs a Mi account that has been in the Community app, the phone online, and a quota. On HyperOS the wait can be weeks. The unlock wipes the phone" ;;
        moto-code) say "unlock it with the code from Motorola's unlock page (it takes the phone's serial and IMEI, and can take up to 7 days online), then fastboot oem unlock with the code. The unlock wipes the phone" ;;
        sony-code) say "unlock it with the code Sony gives for the phone's IMEI, then fastboot oem unlock with it. The unlock wipes the phone" ;;
        lenovo-sn) say "unlock it with the sn.img from Lenovo's unlock page, flashed once as that page says" ;;
        oneplus) say "unlock it with OnePlus's unlock permission, then fastboot flashing unlock. The unlock wipes the phone" ;;
        oneplus-token) say "this OnePlus on T-Mobile wants an unlock token first: get it from OnePlus support. Until it is flashed the bootloader answers 'Please flash unlock token first!'" ;;
        deep-test) say "unlock it with the deep test Realme and Oppo name in their unlock steps, then the bootloader's own unlock" ;;
        fastboot) say "unlock it by typing fastboot flashing unlock yourself: the phone asks for confirmation on its own screen, and the unlock wipes the phone" ;;
        none) say "this phone has no official unlock, so nothing can be written to its bootloader here" ;;
        *) say "unlock it with the maker's own steps: Xiaomi's Mi Unlock (weeks on HyperOS), Motorola's code (up to 7 days online), Samsung's Knox Guard wait (168 hours online in its prenormal state), or a Pixel's OEM unlocking toggle (it needs internet)" ;;
        esac
}

#       A locked bootloader takes no write, so nothing is written, and the cause
#       is named: a carrier SKU that cannot be unlocked, or the maker's way.
refuse_locked() {
        unlock_ability
        if [ "$ability" = 0 ]; then
                die "$product's bootloader is locked, and it is a carrier SKU whose bootloader cannot be unlocked (get_unlock_ability is 0). Nothing was written"
        fi
        unlock_text "$(list_field "$row" UNLOCK)"
        die "$product's bootloader is locked: it boots only what its maker signed, so nothing was written. Unlock it the way said above, then run this again"
}

#       A locked phone is refused before any write. An unlocked one goes on, and
#       so does a row whose UNLOCK says none, since a phone that is unlocked
#       needs no unlock.
unlock_check() {
        case $unlocked in
        no | false | 0) refuse_locked ;;
        '') say "$product does not say whether its bootloader is unlocked: going on" ;;
        esac
}

#       The list's ARB column, said when a source names one. getvar anti is shown
#       in the summary and never refused: it is the bootloader's own counter,
#       which AVB's rollback index does not follow (vbmeta_off, STOCK_VBMETA).
arb_note() {
        [ -n "$arb" ] || return 0
        say "$product's anti-rollback, from the phone list's ARB column, is $arb: the other slot is never switched to here, so an older bootloader on it is not booted"
}

#       The sector a phone's userdata is laid out in: the bootloader's
#       logical-block-size, else the list's STORAGE column (eMMC is 512, UFS
#       4096). Without either, 4096 is a guess, and it is said.
block_size() {
        block=$(var logical-block-size)
        case $block in
        0[xX]*) block=$(size_of "$block") ;;
        *) block=$(count_of "$block") ;;
        esac
        [ -z "$block" ] || return 0
        case $(list_field "$row" STORAGE) in
        emmc) block=512 ;;
        ufs) block=4096 ;;
        *) block=4096
                say "$product does not say its logical block size, and the phone list has no storage for it: 4096 is a guess (eMMC phones take 512)" ;;
        esac
}

#       A row whose WRITER is not fastboot or odin takes its image a way this
#       script does not speak: refused before anything is written.
writer_check() {
        writer=$(list_field "$row" WRITER)
        case $writer in
        '' | - | fastboot | odin) return 0 ;;
        *) die "$row's writer is $writer, and phone.sh writes fastboot phones and Samsung's Download mode only. Nothing was written" ;;
        esac
}

#       The bootloader's own words for the way out of a refused write, when they
#       are words we know. The advice is said; the write stays refused. The
#       partition ($2) is the one written.
explain() {
        case $(printf '%s' "$1" | tr 'A-Z' 'a-z') in
        *"unlock token"*) unlock_text oneplus-token ;;
        *critical*) critical_text ;;
        *"flash permission denied"*) unlock_text moto-code ;;
        *"lock state"*) lock_state_text ;;
        *"preflash validation"*) preflash_text "$2" ;;
        *"command not allowed"*) command_text "$2" ;;
        *"not found"* | *"no such partition"*) partition_text "$2" ;;
        esac
}

#       "Flashing is not allowed in Lock State" (Xiaomi, and others): the
#       bootloader refuses writes it reads as locked. phone.sh read the phone as
#       unlocked, or could not read it, so the test is the bootloader's own state.
#       Nothing here unlocks it.
lock_state_text() {
        say "the bootloader refused the write because it reads the phone as locked. The unlock warning screen the phone shows at boot says 'unlocked' once the unlock has taken. If it does not, the phone is locked, and it is unlocked the maker's way:"
        unlock_text "$(list_field "$row" UNLOCK)"
        say "then run this again. If the phone says unlocked and this still happens, the cause is the bootloader's own, and its answer above is all this script knows. Nothing was unlocked or relocked here"
}

#       A preflash refusal (Motorola's, and others'): the bootloader checks the
#       image against its partition before the write. A dtbo is zero-filled to its
#       partition's size, so it passes. Any other image must be the file this build
#       made: a tool that patched it after its AVB footer was made (Magisk does
#       this to a boot or init_boot, and Motorola's bootloader then refuses it) is
#       refused the same way.
preflash_text() {
        say "the bootloader's preflash check refused $1. A dtbo must be exactly its partition's size, and this script makes it so. Any other image must be the build's own file, unchanged: an image a tool such as Magisk has patched is refused here too, so flash the build's image, not a patched copy"
}

#       A command the bootloader refuses outright. It is refused by the lock
#       state or by the mode, so the mode is named for the person to check.
command_text() {
        say "the bootloader refused the write to $1 with 'Command not allowed'. That usually means its lock state or its mode does not allow the write. Check that the phone's unlock warning screen at boot says 'unlocked', and that the phone is in its bootloader, not fastbootd, then run this again. Nothing was written to $1"
}

#       A partition the bootloader does not have. On a phone with no separate
#       recovery partition, the boot image is the recovery too, and phone.sh
#       writes boot (boot_a or boot_b on a slotted phone) and never recovery. A
#       phone that keeps its kernel under another name is not written here, and
#       the name is said, so the person can see what the phone has.
partition_text() {
        say "the bootloader has no partition called $1, so nothing was written to it. phone.sh writes boot, or boot_a or boot_b on a phone with slots, and never recovery. A phone with no separate recovery partition is the one whose boot image also serves as recovery"
}

#       A write the bootloader refuses for want of unlock_critical. Fairphone's
#       closes once Android has booted, so the way in is the bootloader itself,
#       reached without Android starting. The unlock is typed by the person.
critical_text() {
        say "$product's critical partitions are locked, and unlock_critical is needed for this write. On Fairphone (FP4, FP5, FP6) it closes once Android has booted: reboot straight to fastboot, the bootloader's own screen, without letting Android start. The keys are the phone list's KEY column"
        say "there, type fastboot flashing unlock_critical yourself (this script never unlocks), then run this again"
}

#       The critical partitions' state, from oem device-info. Said, not refused:
#       a write to a critical partition is refused by the bootloader, and that
#       refusal says the way out (critical_text).
critical_note() {
        at_mode bootloader
        device_info=$(fb "oem device-info" 2>&1 || true)
        case $(printf '%s' "$device_info" | tr 'A-Z' 'a-z') in
        *"critical unlocked: no"* | *"critical unlocked: false"*)
                say "$product's critical partitions are locked: a write to one is refused, and that refusal says how to open them" ;;
        esac
}

#       Said once, before the first write: what the phone loses, what this never
#       does, and that the warning screens are not failures.
notice_losses() {
        say "irreversible: Knox goes to 0x1 on a Samsung, Sony's DRM keys go, Widevine L1 drops, and banking apps that check the bootloader's state may refuse"
        say "this never relocks a bootloader and never runs flashing lock or flash_all_lock: a relock would refuse the images written here"
        say "warning screens are normal: an orange unlocked screen on every brand, and a red corrupt one means vbmeta, which is unsigned on purpose. Judge the result by this log, not the splash"
}

#       A Samsung's notes, before its first write: Maintenance mode, Knox, and
#       the OEM lock that Knox Guard's wait comes before.
notice_samsung() {
        say "One UI 8.5 hides Download mode until Maintenance mode is on: if this phone will not show Download mode, turn Maintenance mode on from the phone, and try again"
        say "only BOOT (or RECOVERY) and VBMETA are written, never the bootloader, so SW REV stays where it is. A refused flash can mean OEM unlocking is still off, which comes after Knox Guard's wait (168 hours online in its prenormal state)"
        notice_losses
}

#       Writes the boot image to a slot's boot partition, after the vendor_boot
#       it needs. A slot that must be the one booted (the other slot, or one the
#       bootloader marks unbootable) is then set active. A phone without slots
#       takes it in its one boot partition. The reboot is the caller's.
install_boot() {
        target_suffix=${1:+_$1}
        ensure_vendor "$target_suffix"
        say "writing $image to boot$target_suffix"
        flash_part "boot$target_suffix" "$image" || die "writing boot$target_suffix failed"
        [ -n "$target_suffix" ] || return 0
        if [ "$1" != "$slot" ]; then
                set_slot "$1"
        elif [ "$(var "slot-unbootable:$1")" = yes ]; then
                say "slot $1 is marked unbootable, so a boot written to it would never be tried: it is set active"
                set_slot "$1"
        fi
}

#       The vendor_boot a version 3 or 4 image takes its device tree from, for a
#       slot: written once, whichever path asks first.
ensure_vendor() {
        [ -n "$vendor_image" ] || return 0
        case " $written " in *" vendor_boot$1 "*) return 0 ;; esac
        flash_part "vendor_boot$1" "$vendor_image" || die "writing vendor_boot$1 failed"
        say "wrote $vendor_image to vendor_boot$1: version $header takes its device tree from there"
}

#       A slot is made active only once every partition written to it is written:
#       boot is written last, so its mark is the test. The bootloader must then
#       name the slot current, or the phone is not on the slot that was written.
set_slot() {
        case " $written " in *" boot_$1 "*) ;; *) die "slot $1 is not written whole, so it is not made active" ;; esac
        #       The other slot of a row with ARB set is never switched to: its
        #       bootloader may be older than the one on this slot.
        [ "$1" = "$slot" ] || [ -z "$arb" ] || die "$product's row has ARB set, so slot $1 is not switched to: nothing more was switched"
        at_mode bootloader
        if ! fb "set_active:$1"; then
                #       Some bootloaders refuse set_active in their own fastboot and take
                #       it in fastbootd (OnePlus, in its owners' reports). It is tried
                #       there once; the slot's write is already whole.
                say "set_active:$1 was refused in the bootloader: it is tried once in fastbootd"
                at_mode fastbootd
                fb "set_active:$1" || die "set_active:$1 was refused in fastbootd too: the answer is above. Nothing else was switched. Make slot $1 the active slot in the phone's bootloader, then boot the phone: the Moonwater image is written to it"
        fi
        now=$(var current-slot)
        now=${now#_}
        [ "$now" = "$1" ] || die "set_active:$1 said OKAY, but the bootloader's current-slot is '$now': the phone is not on the slot that was written"
        say "slot $1 is active, and was written whole"
}

#       A boot from memory, one try. The refusal's answer is left in answer.
boot_try() {
        at_mode bootloader
        fb_said boot "$1"
}

#       A Samsung's image is the one NAME names, or the build's only image: its
#       Download mode says nothing of its model, so a build with more than one
#       image is not guessed at.
samsung_image() {
        if [ -n "$name" ]; then
                image=dist/boot-$name.img
                [ -f "$image" ] || die "this build has no $image"
        else
                set -- $(ls dist/boot-*.img 2>/dev/null || true)
                [ "$#" -eq 1 ] || die "a Samsung says no codename over Download mode, so its image is named: --on phone:NAME, one of $(ls dist/boot-*.img 2>/dev/null | sed 's#dist/boot-##; s#\.img##' | tr '\n' ' ')"
                image=$1
        fi
        row=${image#dist/boot-}
        row=${row%.img}
        [ -z "$(cat "dist/boot-$row.chain" 2>/dev/null || true)" ] || die "$row takes a chain loader, and a Samsung takes none"
}

#       A Samsung's bootloader looks for SEANDROIDENFORCE after the image's last
#       section (boot.c's seandroid option). A row that does not carry +seandroid
#       makes an image without it, so the image is refused, and the row is named.
seandroid_check() {
        [ "$(tail -c 16 "$image")" = SEANDROIDENFORCE ] ||
                die "$image has no SEANDROIDENFORCE trailer, which a Samsung's bootloader looks for. Its phone row in kernel/profile/arch/arm.mobile needs +seandroid after its header version (as in v2+seandroid), and the build must run again. Nothing was written"
}

#       Whether odin's info listing names a partition: the name is the last field
#       of each entry line, and the entry's first field is its number.
pit_has() {
        printf '%s\n' "$listing" | awk -v n="$1" '$1 ~ /^[0-9]+$/ && $NF == n { found = 1 } END { exit !found }'
}

#       A Samsung in Download mode: the PIT is read and saved, the boot image goes
#       to BOOT (or RECOVERY), the verification-off vbmeta to VBMETA where the PIT
#       has one, and the phone is rebooted. Every check is made before the first
#       write, and the notes are said before it.
samsung_install() {
        samsung_image
        seandroid_check
        image_record "$image"
        listing=$(odin_cmd info) || die "the phone did not answer as Download mode: boot it to Download mode (Maintenance mode first, on One UI 8.5), and try again. Nothing was written"
        odin_resumed=yes
        odin_cmd pit "dist/pit-$row.pit" || die "the phone's PIT could not be saved to dist/pit-$row.pit: nothing was written"
        if pit_has BOOT; then boot_part=BOOT
        elif pit_has RECOVERY; then boot_part=RECOVERY
        else die "the phone's PIT has neither BOOT nor RECOVERY: nothing was written"
        fi
        notice_samsung
        if pit_has VBMETA; then
                ./build vbmeta dist/vbmeta-off-VBMETA.img vbmeta || die "could not make the vbmeta for VBMETA"
                write_part flash VBMETA dist/vbmeta-off-VBMETA.img || die "VBMETA was refused: the answer is above"
                say "wrote VBMETA with verification off"
        fi
        write_part flash "$boot_part" "$image" || die "writing $boot_part failed: the answer is above"
        say "wrote $image to $boot_part"
        odin_cmd reboot || say "the reboot was not answered: the phone may reboot on its own"
        if wait_gone 20 find_odin; then
                say "the phone left Download mode: Moonwater is starting"
        else
                die "the phone stayed in Download mode after $boot_part was written"
        fi
}

#       A Samsung takes install only: Odin cannot boot an image from memory.
samsung_main() {
        say "a Samsung is in Download mode at $dev, interface $iface: Odin takes its image"
        case $mode in
        boot) die "a Samsung takes no boot from memory, which Odin cannot do: use sh mobile/phone.sh install NAME" ;;
        info) odin_cmd info || die "the phone did not answer as Download mode: boot it to Download mode, and try again" ;;
        install) samsung_install ;;
        esac
}

mode=${1:-}
name=${2:-}
case $mode in boot | install | info | product | logs) ;; *) die "usage: sh mobile/phone.sh boot|install|info|product|logs [NAME]" ;; esac
case $name in *[!a-z0-9_-]*) die "not a phone's name: $name" ;; esac

#       What the phone in fastboot is, for build.sh to build for it alone:
#       one getvar, and only of a phone in fastboot now. Nothing is waited for
#       and nothing is written; no phone, or one that does not answer, prints
#       nothing.
if [ "$mode" = product ]; then
        find_phone || exit 0
        [ -x ./build ] || exit 0
        said=$(fb getvar:product 2> /dev/null | sed "s/^ *//") || exit 0
        case $said in '' | *[!A-Za-z0-9_.-]*) exit 0 ;; esac
        printf '%s\n' "$said"
        exit 0
fi

#       The logs of Moonwater running on the phone now: asked for here, or
#       read before anything is written, since the install over userdata
#       starts the ring's next start after them.
if [ "$mode" = logs ]; then
        [ -x ./build ] || die "no ./build here to read the phone's logs with: build first"
        phone_logs phone || exit 1
        exit 0
fi
#       This run's logs are named in last once they come: one from an
#       earlier run is not this run's.
rm -f dist/phone-logs/last
if [ "$mode" != info ] && [ -x ./build ] && find_moonwater; then
        say "Moonwater is running on the phone: its logs are read before anything is written"
        phone_logs before || true
fi

if ! wait_start 1; then
        say "waiting for a phone in fastboot on $(hostname), or a Samsung in Download mode: with the phone off, hold power and the volume key its fastboot takes (volume down on most phones, volume up on some, both volume keys together on a few) until it says FASTBOOT. A Samsung: its own key combination for Download mode"
        wait_start 600 || die "no phone came to fastboot or Download mode on $(hostname) in ten minutes"
fi
if [ "$kind" = samsung ]; then
        samsung_main
        exit 0
fi
#       The product is asked for with the bootloader's own complaint left on the
#       terminal: why the phone cannot be talked to is what the user needs.
product=$(fb getvar:product | sed "s/^ *//")
[ -n "$product" ] || die "the phone at $dev does not say what it is"
case $product in *[!A-Za-z0-9_.-]*) die "the phone says it is '$product', which is no codename" ;; esac
unlocked=$(var unlocked)
slot=$(var current-slot)
slot=${slot#_}
suffix=${slot:+_$slot}
case $slot in a) other=b ;; b) other=a ;; *) other= ;; esac
#       A phone with boot_a but no current slot: a plain boot would be written to
#       a partition the phone does not have, and the write is refused only after
#       the userdata has been erased. Said here, before anything is written.
if [ -z "$slot" ] && [ -n "$(var partition-size:boot_a)" ]; then
        die "$product has a boot_a partition, but its bootloader names no current slot, so there is no slot for the boot to go to. Nothing was written. In the phone's bootloader, make a slot the active one (fastboot set_active a on a computer with fastboot, or the bootloader's own slot menu), then run this again"
fi
read_limits
boot_size=$(size_of "$(var "partition-size:boot$suffix")")
dtbo_size=$(size_of "$(var "partition-size:dtbo$suffix")")
vendor_boot=$(var "partition-size:vendor_boot$suffix")
fbmode=$(phone_mode)
anti=$(var anti)
say "$product in $fbmode, bootloader ${unlocked:+unlocked $unlocked, }slot ${slot:-none (not A/B)}, boot ${boot_size:-?}, dtbo ${dtbo_size:-none}${vendor_boot:+, vendor_boot $vendor_boot}${anti:+, anti $anti}"
[ "$mode" != info ] || exit 0

#       Which image.
if [ -n "$name" ]; then
        image=dist/boot-$name.img
        [ -f "$image" ] || die "this build has no $image"
        case $name in "$product" | "$product"-*) ;; *) die "$image is not for this phone, which is $product" ;; esac
else
        images=$(ls "dist/boot-$product.img" "dist/boot-$product"-*.img 2>/dev/null || true)
        set -- $images
        case $# in
        0) die "this build has no image for $product: a #> phone row in the profile makes one (it has $(ls dist/boot-*.img 2>/dev/null | sed 's#dist/boot-##; s#\.img##' | tr '\n' ' '))" ;;
        1) image=$1 ;;
        *) die "$product has an image for each panel it shipped with: --on phone:NAME picks one of $(printf '%s\n' "$@" | sed 's#dist/boot-##; s#\.img##' | tr '\n' ' ')" ;;
        esac
fi
size=$(wc -c < "$image" | tr -d ' ')
[ -z "$max" ] || [ "$size" -le "$max" ] || die "$image is $size bytes, and $product takes at most $max at once"
#       Checked here, before anything is erased or written: a boot image too
#       big for its partition must not be found out after the userdata went.
if [ "$mode" = install ]; then
        [ -z "$boot_size" ] || [ "$size" -le "$boot_size" ] ||
                die "$image is $size bytes, and boot$suffix holds $boot_size"
fi
row=${image#dist/boot-}
row=${row%.img}
arb=$(list_field "$row" ARB)
case $arb in - ) arb= ;; esac
chain=$(cat "dist/boot-$row.chain" 2>/dev/null || true)
header=
vendor_image=
if [ -z "$chain" ]; then
        header=$(./build bootimg-info "$image" | sed -n 's/^header_version //p')
        #       A version 3 or 4 image has no device tree: it is in vendor_boot,
        #       which kernel.sh's pack makes as dist/vendor_boot-ROW.img. Its
        #       sizes are checked with the boot's, before anything is erased.
        if [ "${header:-0}" -ge 3 ]; then
                vendor_image=dist/vendor_boot-$row.img
                [ -f "$vendor_image" ] ||
                        die "$image is version $header, whose device tree is in vendor_boot: this build has no $vendor_image"
                [ -n "$vendor_boot" ] || die "$product does not say how large its vendor_boot$suffix is"
                vendor_bytes=$(wc -c < "$vendor_image" | tr -d ' ')
                vendor_size=$(size_of "$vendor_boot")
                [ -z "$vendor_size" ] || [ "$vendor_bytes" -le "$vendor_size" ] ||
                        die "$vendor_image is $vendor_bytes bytes, and vendor_boot$suffix holds $vendor_size"
                [ -z "$max" ] || [ "$vendor_bytes" -le "$max" ] ||
                        die "$vendor_image is $vendor_bytes bytes, and $product takes at most $max at once"
        elif [ -n "$vendor_boot" ]; then
                say "$product has a vendor_boot partition and $image a version $header header: its bootloader may want version 3 or 4"
        fi
fi

#       What is refused before a write, each named: the row's writer, a locked
#       bootloader, and an image that is not the build's. All of it is checked
#       before the disk or any partition is touched. The ARB note is said, not
#       refused (arb_note).
writer_check
unlock_check
arb_note
image_record "$image" $vendor_image

#       A phone that boots through a chain loader runs Moonwater as an install
#       inside userdata: the disk is made here at the size the phone says its
#       userdata is, in its blocks (block_size), with this build's EFI image and
#       the phone's device tree on it (mobile/disk.c). It is a sparse image, and
#       a phone that takes less in one download gets it in pieces (fastboot.c).
#       What userdata held is gone once it is written, so everything that can
#       fail is done before that.
if [ -n "$chain" ]; then
        efi=$(./build key-one kernel_export 2>/dev/null) || efi=dist/bootaa64.efi
        [ -f "$efi" ] || die "this build has no EFI image ($efi) for $chain to boot"
        userdata=$(size_of "$(var "partition-size:userdata")")
        [ -n "$userdata" ] || die "$product does not say how large its userdata is"
        block_size
        disk=dist/userdata-$row.simg
        [ -f "dist/$row.dtb" ] || die "this build has no device tree for $row (dist/$row.dtb)"
        ./build phonedisk "$disk" "$userdata" "$block" "$efi" "dist/$row.dtb" || die "the install did not build"
        disk_size=$(wc -c < "$disk" | tr -d ' ')
        [ -z "$max" ] || [ "$disk_size" -le "$max" ] ||
                say "$disk is $disk_size bytes, and $product takes $max in one download: it goes in pieces of $piece"
fi

#       The first write comes after the notes, said once. The critical state is
#       read from the bootloader first, so a refusal of a critical partition can
#       name its way out.
notice_losses
critical_note

#       The vbmeta partitions come first, so a refusal there leaves the dtbo
#       partitions as they were.
vbmeta_off

#       The dtbo partitions, every slot of them, are erased once the install
#       is built, so a failure above leaves the phone as it was. The
#       bootloader lays their overlays over the device tree it boots.
if [ -n "$suffix" ]; then dtbo_parts="dtbo_a dtbo_b"; else dtbo_parts=dtbo; fi
for part in $dtbo_parts; do
        part_size=$(size_of "$(var "partition-size:$part")")
        [ -n "$part_size" ] && [ "$part_size" -gt 0 ] || continue
        if erase_part "$part"; then
                say "erased $part: its overlays stop a mainline device tree from booting (the stock ROM's dtbo.img puts Android's back)"
        else
                zero_part "$part" "$part_size"
        fi
done

ensure_vendor "$suffix"

if [ -n "$chain" ]; then
        say "writing Moonwater to userdata ($((userdata >> 30)) GB, $((disk_size >> 20)) MB): everything that was on it is erased"
        flash_part userdata "$disk" || die "writing userdata failed"
fi

if [ "$mode" = install ]; then
        install_boot "$slot"
        fb reboot || true
else
        fb_said reboot-bootloader || true
        wait_gone 15 || die "the phone did not leave fastboot for its bootloader. If the answer above refused the reboot, reboot the phone to its bootloader by hand (volume keys and power), wait for it, and run this again. Its userdata is already written, and a new run writes it again"
        wait_phone 60 || die "the phone did not come back to fastboot"
        again=$(var product)
        [ "$again" = "$product" ] || die "the phone at $dev says it is '$again' now, not $product"
        say "booting $image from memory"
        if ! boot_try "$image"; then
                #       A refused boot is installed instead. On "Load Error" the
                #       other slot takes it, since the one the boot was tried on
                #       is the one the bootloader will not load. A row with ARB
                #       set keeps the current slot: switching may land on an
                #       older bootloader, and that can brick the phone.
                target=$slot
                case $answer in *"Load Error"*) [ -z "$other" ] || target=$other ;; esac
                if [ "$target" != "$slot" ] && [ -n "$arb" ]; then
                        say "$product's row has ARB set, so the other slot is not switched to: the current slot takes the boot"
                        target=$slot
                fi
                say "fastboot boot was refused: $image is installed to boot${target:+_$target} instead, and the phone boots that"
                install_boot "$target"
                fb reboot || true
        fi
fi

if wait_gone 20; then
        say "$product left fastboot: Moonwater should be starting now. A phone that shows a recovery menu instead is holding a recovery command in its misc partition: pick 'Reboot system now' there. If it goes back to recovery every time, a phone with no A/B slots is cleared by fastboot erase misc in its bootloader; on a phone with A/B slots, get help before erasing misc, since an erase there can take the slot record with it"
else
        die "$product said OKAY and stayed in fastboot after the boot: its bootloader did not start $image. Unplug the phone, plug it in again, and run this again"
fi

#       What Moonwater says of its start, once it can.
phone_logs "$product" || true
