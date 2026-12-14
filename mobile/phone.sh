#!/bin/sh
#
#       A phone in fastboot, from the machine it is plugged into.
#
#           sh mobile/phone.sh boot [NAME]      run this build from memory
#           sh mobile/phone.sh install [NAME]   write it to the boot partition
#           sh mobile/phone.sh info             what the phone says of itself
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
#       - Sizes: an image larger than max-download-size or than the boot
#         partition is refused before it is sent.
#       - Booting OKAY means taken, not started: the phone is watched until
#         it leaves fastboot, and one that stays is a failure.
#
set -eu
say() { printf 'phone: %s\n' "$*" >&2; }
die() { say "$*"; exit 1; }

#       The fastboot interface (class ff, subclass 42, protocol 03) in sysfs,
#       its device node and its two bulk endpoints.
find_phone() {
        for i in /sys/bus/usb/devices/*:*; do
                [ "$(cat "$i/bInterfaceClass" "$i/bInterfaceSubClass" "$i/bInterfaceProtocol" 2>/dev/null |
                        tr -d '\n')" = ff4203 ] || continue
                u=${i%:*}
                dev=/dev/bus/usb/$(printf %03d "$(cat "$u/busnum")")/$(printf %03d "$(cat "$u/devnum")")
                iface=$(cat "$i/bInterfaceNumber")
                in= out=
                for e in "$i"/ep_*; do
                        [ "$(cat "$e/type" 2>/dev/null)" = Bulk ] || continue
                        case ${e##*/ep_} in
                        [89a-f]?) in=${e##*/ep_} ;;
                        *) out=${e##*/ep_} ;;
                        esac
                done
                [ -n "$in" ] && [ -n "$out" ] && return 0
        done
        return 1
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

mode=${1:-}
name=${2:-}
case $mode in boot | install | info) ;; *) die "usage: sh mobile/phone.sh boot|install|info [NAME]" ;; esac
case $name in *[!a-z0-9_-]*) die "not a phone's name: $name" ;; esac

if ! wait_phone 1; then
        say "waiting for a phone in fastboot on $(hostname): hold power and volume down until it says FASTBOOT"
        wait_phone 600 || die "no phone came to fastboot on $(hostname) in ten minutes"
fi
product=$(var product)
[ -n "$product" ] || die "the phone at $dev does not say what it is"
unlocked=$(var unlocked)
slot=$(var current-slot)
suffix=${slot:+_$slot}
max=$(var max-download-size)
boot_size=$(var "partition-size:boot$suffix")
dtbo_size=$(var "partition-size:dtbo$suffix")
vendor_boot=$(var "partition-size:vendor_boot$suffix")
say "$product, bootloader ${unlocked:+unlocked $unlocked, }slot ${slot:-none (not A/B)}, boot ${boot_size:-?}, dtbo ${dtbo_size:-none}${vendor_boot:+, vendor_boot $vendor_boot}"
[ "$mode" != info ] || exit 0
[ "$unlocked" != no ] ||
        die "$product's bootloader is locked: it boots only what its maker signed (unlock it with the maker's tool, which wipes the phone)"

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
[ -z "$max" ] || [ "$size" -le $((max)) ] || die "$image is $size bytes, and $product takes at most $((max)) at once"
header=$(./build bootimg-info "$image" | sed -n 's/^header_version //p')
[ -z "$vendor_boot" ] || [ "${header:-0}" -ge 3 ] ||
        say "$product has a vendor_boot partition and $image a version $header header: its bootloader may want version 3 or 4"

if [ -n "$dtbo_size" ] && [ $((dtbo_size)) -gt 0 ]; then
        fb "erase:dtbo$suffix" || die "could not erase dtbo$suffix"
        say "erased dtbo$suffix: its overlays stop a mainline device tree from booting (the stock ROM's dtbo.img puts Android's back)"
fi

if [ "$mode" = install ]; then
        [ -z "$boot_size" ] || [ "$size" -le $((boot_size)) ] ||
                die "$image is $size bytes, and boot$suffix holds $((boot_size))"
        say "writing $image to boot$suffix"
        fb "flash:boot$suffix" "$image" || die "writing boot$suffix failed"
        fb reboot || true
else
        fb reboot-bootloader || true
        wait_gone 15 || die "the bootloader did not start again"
        wait_phone 60 || die "the phone did not come back to fastboot"
        say "booting $image from memory"
        fb boot "$image" || die "$product would not take $image"
fi

if wait_gone 20; then
        say "$product left fastboot: Moonwater is starting"
else
        die "$product said OKAY and stayed in fastboot: its bootloader would not start $image"
fi
