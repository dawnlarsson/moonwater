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
#       (boot) or from its boot partition (install), and nothing else on it
#       is written.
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
#       - The dtbo partition: the bootloader lays the vendor's overlays over
#         the device tree it boots, and a mainline tree has none of the
#         labels they name. The overlay fails, the bootloader says OKAY to
#         the boot and stays in fastboot. Erased, every time (the stock ROM's
#         dtbo.img puts Android's back).
#       - One boot a session: a second fastboot boot fails with "Load Error"
#         until the bootloader starts again, so a boot starts it again first.
#       - A/B phones: every partition is NAME_a or NAME_b, the one
#         current-slot names.
#       - Sizes: a boot image larger than max-download-size or than the boot
#         partition is refused before it is sent. The userdata disk is a
#         sparse image, and goes in pieces of max-download-size (fastboot.c).
#       - Booting OKAY means taken, not started: the phone is watched until
#         it leaves fastboot, and one that stays is a failure.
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

mode=${1:-}
name=${2:-}
case $mode in boot | install | info) ;; *) die "usage: sh mobile/phone.sh boot|install|info [NAME]" ;; esac
case $name in *[!a-z0-9_-]*) die "not a phone's name: $name" ;; esac

if ! wait_phone 1; then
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
say "$product, bootloader ${unlocked:+unlocked $unlocked, }slot ${slot:-none (not A/B)}, boot ${boot_size:-?}, dtbo ${dtbo_size:-none}${vendor_boot:+, vendor_boot $vendor_boot}"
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
if [ -z "$chain" ]; then
        header=$(./build bootimg-info "$image" | sed -n 's/^header_version //p')
        [ -z "$vendor_boot" ] || [ "${header:-0}" -ge 3 ] ||
                say "$product has a vendor_boot partition and $image a version $header header: its bootloader may want version 3 or 4"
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

#       The dtbo partitions, every slot of them, are erased once the install
#       is built, so a failure above leaves the phone as it was. The
#       bootloader lays their overlays over the device tree it boots.
if [ -n "$suffix" ]; then dtbo_parts="dtbo_a dtbo_b"; else dtbo_parts=dtbo; fi
for part in $dtbo_parts; do
        part_size=$(size_of "$(var "partition-size:$part")")
        [ -n "$part_size" ] && [ "$part_size" -gt 0 ] || continue
        fb "erase:$part" || die "could not erase $part"
        say "erased $part: its overlays stop a mainline device tree from booting (the stock ROM's dtbo.img puts Android's back)"
done

if [ -n "$chain" ]; then
        say "writing Moonwater to userdata ($((userdata >> 30)) GB, $((disk_size >> 20)) MB): everything that was on it is erased"
        fb "flash:userdata" "$disk" || die "writing userdata failed"
fi

if [ "$mode" = install ]; then
        say "writing $image to boot$suffix"
        fb "flash:boot$suffix" "$image" || die "writing boot$suffix failed"
        fb reboot || true
else
        fb reboot-bootloader || true
        wait_gone 15 || die "the bootloader did not start again"
        wait_phone 60 || die "the phone did not come back to fastboot"
        again=$(var product)
        [ "$again" = "$product" ] || die "the phone at $dev says it is '$again' now, not $product"
        say "booting $image from memory"
        fb boot "$image" || die "$product would not take $image"
fi

if wait_gone 20; then
        say "$product left fastboot: Moonwater is starting"
else
        die "$product said OKAY and stayed in fastboot: its bootloader would not start $image"
fi
