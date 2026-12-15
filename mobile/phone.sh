#!/bin/sh
#
#       A phone in fastboot, from the machine it is plugged into.
#
#           sh mobile/phone.sh boot [NAME]      run this build
#           sh mobile/phone.sh install [NAME]   run it, and make it what the phone boots
#           sh mobile/phone.sh info             what the phone says of itself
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
#       speaks fastboot (mobile/fastboot.c). sh build.sh --on phone gets here
#       on whichever linked machine the phone is plugged into.
#
#       What a phone is, it says itself: its codename (getvar product)
#       picks the image, dist/boot-CODENAME.img, or one of
#       dist/boot-CODENAME-*.img where a codename shipped with more than one
#       panel and NAME picks it. One variable a call: getvar all hangs
#       Xiaomi's bootloader until the phone is held off.
#
#       What bootloaders do that is in the way, and what is done here:
#
#       - Locked: nothing boots but what the vendor signed. Refused, saying
#         how to unlock.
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
#         Motorola's does, gets a zero-filled image of its size instead.
#       - Version 3 and 4 boot images: the device tree is in vendor_boot, a
#         partition of its own. dist/vendor_boot-NAME.img is written with the
#         boot image, and a phone with none is refused before anything is
#         erased.
#       - fastbootd and the bootloader: a logical partition (one in super) is
#         written only by fastbootd, every other partition only by the
#         bootloader's fastboot. Each write asks for its mode, and the phone
#         reboots to it (reboot-fastboot, reboot-bootloader) when it is not
#         in it already.
#       - One boot a session: a second fastboot boot fails with "Load Error"
#         until the bootloader starts again, so a boot starts it again first.
#       - A/B phones: every partition is NAME_a or NAME_b, the one
#         current-slot names. A slot the bootloader marks unbootable is set
#         active before the boot is written to it, or the write goes where no
#         boot is tried.
#       - Sizes: a boot image larger than max-download-size or than the boot
#         partition is refused before it is sent. The userdata disk is a
#         sparse image, and goes in pieces of max-download-size (fastboot.c).
#       - fastboot boot refused: a locked bootloader, or one that has the
#         command off, says so. install writes the boot partition instead.
#       - Booting OKAY means taken, not started: the phone is watched until
#         it leaves fastboot, and one that stays is a failure.
#       - Samsung phones have no fastboot. A Samsung in Download mode is
#         flashed by build odin (mobile/odin.c), and the wait says so.
#       - Anti-rollback: a Xiaomi bootloader says its index (getvar anti), and
#         that is shown. The index refuses older firmware, which this script
#         never writes.
#
#       A phone that does not start Moonwater is in fastboot again, with what
#       was written still on it: the stock ROM's images for the same
#       partitions (boot, vbmeta, dtbo, vendor_boot) flash back over them.
#
set -eu
say() { printf 'phone: %s\n' "$*" >&2; }
die() { say "$*"; exit 1; }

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
                ciface=$(cat "$i/bInterfaceNumber")
                cin= cout=
                for e in "$i"/ep_*; do
                        [ "$(cat "$e/type" 2>/dev/null)" = Bulk ] || continue
                        case ${e##*/ep_} in
                        [89a-f]?) cin=${e##*/ep_} ;;
                        *) cout=${e##*/ep_} ;;
                        esac
                done
                [ -n "$cin" ] && [ -n "$cout" ] || continue
                [ -z "$found" ] || die "two phones are in fastboot, at $found and $cdev: unplug one, and try again"
                found=$cdev
                dev=$cdev iface=$ciface in=$cin out=$cout
        done
        [ -n "$found" ]
}

#       Half seconds, until the phone is there (wait_phone) or gone (wait_gone).
wait_phone() {
        n=$(($1 * 2))
        while [ "$n" -gt 0 ]; do find_phone && return 0; sleep 0.5; n=$((n - 1)); done
        return 1
}
wait_gone() {
        n=$(($1 * 2))
        while [ "$n" -gt 0 ]; do find_phone || return 0; sleep 0.5; n=$((n - 1)); done
        return 1
}

fb() { ./build fastboot "$dev" "$iface" "$out" "$in" "$@"; }
var() { fb "getvar:$1" 2>/dev/null | sed "s/^ *//" || true; }
#       A size the bootloader says, in bytes: decimal, or hex with 0x. Anything
#       else is no size, and is said as nothing, not as a shell error.
size_of() {
        case $1 in
        0[xX]*[0-9a-fA-F]) hex=${1#??}
                case $hex in *[!0-9a-fA-F]*) ;; *) echo $((0x$hex)) ;; esac ;;
        '' | *[!0-9]*) ;;
        *) digits=$1
                while [ "${#digits}" -gt 1 ] && [ "${digits#0}" != "$digits" ]; do digits=${digits#0}; done
                echo "$digits" ;;
        esac
}

#       A Samsung phone has no fastboot. In Download mode it is Odin's, which
#       mobile/odin.c speaks, so a wait for fastboot is a wait for nothing.
#       Said once, when the wait starts.
samsung_hint() {
        for id in /sys/bus/usb/devices/*/idVendor; do
                if [ "$(cat "$id" 2>/dev/null)" = 04e8 ]; then
                        say "a Samsung is plugged in: Samsung phones have no fastboot, and Download mode is flashed with build odin"
                        return 0
                fi
        done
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

#       Reboots to the mode a write needs, unless the phone is in it already.
#       The download limit is read again after a reboot: the size checks above
#       used the bootloader's, and fastbootd's can be smaller.
at_mode() {
        now=$(phone_mode)
        if [ "$now" != "$1" ]; then
                say "$now: the next write needs $1, so the phone reboots to it"
                if [ "$1" = fastbootd ]; then fb reboot-fastboot || true; else fb reboot-bootloader || true; fi
                wait_gone 15 || die "the phone did not leave $now"
                wait_phone 60 || die "the phone did not come back to fastboot"
                max=$(size_of "$(var max-download-size)")
        fi
}

#       Writes FILE to PART, in the mode PART needs. A failed write says what
#       to check, and the bootloader's own refusal is printed above it.
flash_part() {
        at_mode "$(write_mode "$1")"
        if fb "flash:$1" "$2"; then return 0; fi
        say "writing $1 failed: the answer is above. A phone that dropped off USB needs a port on the machine itself, not a hub or a USB 3 port"
        return 1
}

#       Erases PART, in the mode it needs. Fails when the phone refuses.
erase_part() {
        at_mode "$(write_mode "$1")"
        fb "erase:$1"
}

#       A partition the phone refuses to erase is written with a zero-filled
#       image of its size: a dtbo of zeros carries no overlays, which is what
#       the erase was for.
zero_part() {
        part=$1 zsize=$2
        [ -z "$max" ] || [ "$zsize" -le "$max" ] ||
                die "$part refuses erase, and is $zsize bytes, more than $product takes in one download"
        head -c "$zsize" /dev/zero > "dist/zero-$part.img" || die "could not make dist/zero-$part.img"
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

#       Each vbmeta partition the bootloader reports a size for gets an image
#       made for it with verification off (build vbmeta). Written before the
#       boot is: a bootloader that checks AVB refuses the unsigned boot against
#       a vbmeta it has not been told to skip. A partition the bootloader
#       reports no size for is not the phone's, and is left alone.
vbmeta_off() {
        found=0
        for part in $(vbmeta_parts); do
                part_size=$(size_of "$(var "partition-size:$part")")
                [ -n "$part_size" ] && [ "$part_size" -gt 0 ] || continue
                ./build vbmeta "dist/vbmeta-off-$part.img" "$part" || die "could not make the vbmeta for $part"
                flash_part "$part" "dist/vbmeta-off-$part.img" ||
                        die "$part was refused: if the bootloader says critical partitions, unlock them by hand with flashing unlock_critical"
                say "wrote $part with verification off"
                found=$((found + 1))
        done
        [ "$found" -gt 0 ] ||
                say "$product reports no vbmeta partition's size: verification is left as the phone has it, and a checking bootloader may refuse the boot"
}

mode=${1:-}
name=${2:-}
case $mode in boot | install | info) ;; *) die "usage: sh mobile/phone.sh boot|install|info [NAME]" ;; esac
case $name in *[!a-z0-9_-]*) die "not a phone's name: $name" ;; esac

if ! wait_phone 1; then
        samsung_hint
        say "waiting for a phone in fastboot on $(hostname): hold power and volume down until it says FASTBOOT"
        wait_phone 600 || die "no phone came to fastboot on $(hostname) in ten minutes"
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
max=$(size_of "$(var max-download-size)")
boot_size=$(size_of "$(var "partition-size:boot$suffix")")
dtbo_size=$(size_of "$(var "partition-size:dtbo$suffix")")
vendor_boot=$(var "partition-size:vendor_boot$suffix")
fbmode=$(phone_mode)
anti=$(var anti)
say "$product in $fbmode, bootloader ${unlocked:+unlocked $unlocked, }slot ${slot:-none (not A/B)}, boot ${boot_size:-?}, dtbo ${dtbo_size:-none}${vendor_boot:+, vendor_boot $vendor_boot}${anti:+, anti $anti}"
[ "$mode" != info ] || exit 0
case $unlocked in no | false)
        die "$product's bootloader is locked: it boots only what its maker signed (unlock it with the maker's tool, which wipes the phone)" ;;
esac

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

#       A phone that boots through a chain loader runs Moonwater as an install
#       inside userdata: the disk is made here at the size the phone says its
#       userdata is, in its blocks (4096 on UFS, 512 on eMMC), with this
#       build's EFI image and the phone's device tree on it (mobile/disk.c).
#       It is a sparse image, and a phone that takes less in one download gets
#       it in pieces (fastboot.c). What userdata held is gone once it is
#       written, so everything that can fail is done before that.
if [ -n "$chain" ]; then
        efi=$(./build key-one kernel_export 2>/dev/null) || efi=dist/bootaa64.efi
        [ -f "$efi" ] || die "this build has no EFI image ($efi) for $chain to boot"
        userdata=$(size_of "$(var "partition-size:userdata")")
        [ -n "$userdata" ] || die "$product does not say how large its userdata is"
        block=$(size_of "$(var logical-block-size)")
        [ -n "$block" ] || block=4096
        disk=dist/userdata-$row.simg
        [ -f "dist/$row.dtb" ] || die "this build has no device tree for $row (dist/$row.dtb)"
        ./build phonedisk "$disk" "$userdata" "$block" "$efi" "dist/$row.dtb" || die "the install did not build"
        disk_size=$(wc -c < "$disk" | tr -d ' ')
        [ -z "$max" ] || [ "$disk_size" -le "$max" ] ||
                say "$disk is $disk_size bytes, and $product takes $max in a download: it goes in pieces"
fi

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

if [ -n "$vendor_image" ]; then
        flash_part "vendor_boot$suffix" "$vendor_image" || die "writing vendor_boot$suffix failed"
        say "wrote $vendor_image to vendor_boot$suffix: version $header takes its device tree from there"
fi

if [ -n "$chain" ]; then
        say "writing Moonwater to userdata ($((userdata >> 30)) GB, $((disk_size >> 20)) MB): everything that was on it is erased"
        flash_part userdata "$disk" || die "writing userdata failed"
fi

if [ "$mode" = install ]; then
        #       A slot the bootloader marks unbootable is never tried, so a boot
        #       written to it goes nowhere: set_active clears the mark.
        if [ -n "$suffix" ] && [ "$(var "slot-unbootable:$slot")" = yes ]; then
                fb "set_active:$slot" || die "slot $slot is marked unbootable, and would not be set active"
                say "slot $slot was marked unbootable: it is set active, so the boot written to it is tried"
        fi
        say "writing $image to boot$suffix"
        flash_part "boot$suffix" "$image" || die "writing boot$suffix failed"
        fb reboot || true
else
        fb reboot-bootloader || true
        wait_gone 15 || die "the bootloader did not start again"
        wait_phone 60 || die "the phone did not come back to fastboot"
        again=$(var product)
        [ "$again" = "$product" ] || die "the phone at $dev says it is '$again' now, not $product"
        say "booting $image from memory"
        fb boot "$image" || die "$product would not take $image: its fastboot boot is refused (a locked bootloader, or one with the command off). install writes it to boot$suffix instead"
fi

if wait_gone 20; then
        say "$product left fastboot: Moonwater is starting"
else
        die "$product said OKAY and stayed in fastboot: its bootloader would not start $image"
fi
