#!/bin/sh
# The session bus (src/dbus) end to end: the sessionbus tool running on a private /run with a private /root for the settings,
# and clients that are not ours talking to it: sd-bus (busctl), libdbus (dbus-send, dbus-monitor), GDBus (gdbus and Python's Gio).
#
#     unshare -rm sh test/dbus_e2e.sh SHELL [WORKDIR]
#
# SHELL is the shell binary, reached by the name `sessionbus`. One line a row: "ok NAME" or "FAIL NAME ...", and the exit status is
# the number of failures.
shell=$1
work=${2:-$(mktemp -d)}
failures=0
mkdir -p "$work/bin"
ln -sf "$shell" "$work/bin/sessionbus"
mount -t tmpfs tmpfs /run || exit 1
mount -t tmpfs tmpfs /root || exit 1
mkdir -p /run/moonwater
address=unix:path=/run/moonwater/bus

row()
{
        if [ "$1" = ok ]; then echo "ok $2"; else echo "FAIL $2 ${3:-}"; failures=$((failures + 1)); fi
}

echo dark > /root/canvas.theme
"$work/bin/sessionbus" > "$work/bus.log" 2>&1 &
bpid=$!
i=0
while [ ! -S /run/moonwater/bus ] && [ $i -lt 100 ]; do sleep 0.1; i=$((i + 1)); done
if [ ! -S /run/moonwater/bus ]; then
        row FAIL "the session bus listens on /run/moonwater/bus" "$(tail -3 "$work/bus.log")"
        exit 1
fi
row ok "the session bus listens on /run/moonwater/bus"
mode=$(stat -c %a /run/moonwater/bus)
[ "$mode" = 666 ] && row ok "and is open to every user, as the Wayland socket is" || row FAIL "and is open to every user" "mode $mode"

[ "$(cat /run/moonwater/color-scheme 2> /dev/null)" = dark ] && row ok "the bus keeps the scheme of the moment in a file beside its socket: dark" ||
        row FAIL "the bus keeps the scheme of the moment in a file beside its socket" "$(cat /run/moonwater/color-scheme 2>&1)"
if command -v busctl > /dev/null 2>&1; then
        out=$(busctl --address="$address" call org.freedesktop.portal.Desktop /org/freedesktop/portal/desktop org.freedesktop.portal.Settings ReadOne ss org.freedesktop.appearance color-scheme 2>&1)
        [ "$out" = "v u 1" ] && row ok "sd-bus (busctl) reads the color-scheme: v u 1" || row FAIL "sd-bus (busctl) reads the color-scheme" "$out"
        out=$(busctl --address="$address" call org.freedesktop.DBus /org/freedesktop/DBus org.freedesktop.DBus GetNameOwner s org.freedesktop.portal.Desktop 2>&1)
        [ "$out" = 's ":1.1"' ] && row ok "and the portal's name is owned by :1.1" || row FAIL "and the portal's name is owned by :1.1" "$out"
        out=$(busctl --address="$address" --list 2>&1 | grep -c "^:1\.\|^org\.")
        [ "$out" -ge 2 ] && row ok "and lists the names on the bus" || row FAIL "and lists the names on the bus" "$out"
        out=$(busctl --address="$address" introspect org.freedesktop.portal.Desktop /org/freedesktop/portal/desktop 2>&1 | grep -c "SettingChanged")
        [ "$out" -ge 1 ] && row ok "and introspects the portal: SettingChanged is there" || row FAIL "and introspects the portal" "$out"
        # The buttons of a program's own title bar: unsaid, GTK 4 drew a close button alone (its fallback, menu:close).
        out=$(busctl --address="$address" call org.freedesktop.portal.Desktop /org/freedesktop/portal/desktop org.freedesktop.portal.Settings ReadOne ss org.gnome.desktop.wm.preferences button-layout 2>&1)
        [ "$out" = 'v s "menu:minimize,maximize,close"' ] && row ok "sd-bus reads the title bar's buttons: a minimise beside the close" ||
                row FAIL "sd-bus reads the title bar's buttons: a minimise beside the close" "$out"
fi
if command -v dbus-send > /dev/null 2>&1; then
        out=$(dbus-send --bus="$address" --print-reply --dest=org.freedesktop.portal.Desktop /org/freedesktop/portal/desktop org.freedesktop.portal.Settings.ReadOne string:org.freedesktop.appearance string:color-scheme 2>&1)
        case $out in
        *"uint32 1"*) row ok "libdbus (dbus-send) reads the color-scheme: uint32 1" ;;
        *) row FAIL "libdbus (dbus-send) reads the color-scheme" "$out" ;;
        esac
        out=$(dbus-send --bus="$address" --print-reply --dest=org.freedesktop.DBus /org/freedesktop/DBus org.freedesktop.DBus.ListNames 2>&1)
        case $out in
        *"org.freedesktop.portal.Desktop"*) row ok "and ListNames names the portal" ;;
        *) row FAIL "and ListNames names the portal" "$out" ;;
        esac
fi
if command -v gdbus > /dev/null 2>&1; then
        out=$(gdbus call --address "$address" --dest org.freedesktop.portal.Desktop --object-path /org/freedesktop/portal/desktop --method org.freedesktop.portal.Settings.ReadAll "['org.freedesktop.appearance']" 2>&1)
        case $out in
        *"'color-scheme': <uint32 1>"*) row ok "GDBus (gdbus) reads all of org.freedesktop.appearance" ;;
        *) row FAIL "GDBus (gdbus) reads all of org.freedesktop.appearance" "$out" ;;
        esac
        # GTK 4 reads its settings as one ReadAll of org.gnome.*: the button layout is in it.
        out=$(gdbus call --address "$address" --dest org.freedesktop.portal.Desktop --object-path /org/freedesktop/portal/desktop --method org.freedesktop.portal.Settings.ReadAll "['org.gnome.*']" 2>&1)
        case $out in
        *"'org.gnome.desktop.wm.preferences': {'button-layout': <'menu:minimize,maximize,close'>}"*) row ok "GDBus reads all of org.gnome.*: the title bar's buttons have a minimise" ;;
        *) row FAIL "GDBus reads all of org.gnome.*: the title bar's buttons have a minimise" "$out" ;;
        esac
        gdbus monitor --address "$address" --dest org.freedesktop.portal.Desktop > "$work/monitor.out" 2>&1 &
        mpid=$!
        sleep 1
        echo light > /root/canvas.theme
        sleep 2
        [ "$(cat /run/moonwater/color-scheme 2> /dev/null)" = light ] && row ok "and the file says light once the theme is" || row FAIL "and the file says light once the theme is" "$(cat /run/moonwater/color-scheme 2>&1)"
        kill $mpid 2> /dev/null
        wait $mpid 2> /dev/null
        if grep -q "SettingChanged.*color-scheme.*uint32 2" "$work/monitor.out"; then
                row ok "gdbus monitor sees the theme turn light: SettingChanged color-scheme 2"
        else
                row FAIL "gdbus monitor sees the theme turn light" "$(tail -3 "$work/monitor.out")"
        fi
        echo dark > /root/canvas.theme
        sleep 1.5
fi
# The board: the compositor's table as a plain file (as a headless compositor leaves it), large and sparse, which the bus maps when
# a notification comes and writes the program's issue into; the notices popup and the tray's dot read it there.
truncate -s 1G /run/moonwater/windows
# The wire alone (no library): a portal request's Response against its answer, and how long a refusal takes.
python3 "$(dirname "$0")/dbus_raw.py" "$address" > "$work/raw.out" 2>&1
result=$?
cut -c1-500 "$work/raw.out"
grep -q "^ok \|^FAIL " "$work/raw.out" || { row FAIL "the raw client ran" "$(tail -3 "$work/raw.out")"; result=0; }
failures=$((failures + result))
if command -v gdbus > /dev/null 2>&1; then
        out=$(timeout 5 gdbus call --address "$address" --dest org.freedesktop.portal.Desktop --object-path /org/freedesktop/portal/desktop --method org.freedesktop.portal.FileChooser.OpenFile "" "Upload" "{'handle_token': <'cli'>}" 2>&1)
        case $out in
        "(objectpath '/org/freedesktop/portal/desktop/request/"*"/cli',)") row ok "gdbus: FileChooser.OpenFile answers the path of its handle_token at once" ;;
        *) row FAIL "gdbus: FileChooser.OpenFile answers the path of its handle_token at once" "$out" ;;
        esac
        out=$(timeout 5 gdbus call --address "$address" --dest org.freedesktop.Notifications --object-path /org/freedesktop/Notifications --method org.freedesktop.Notifications.Notify "gdbus" 0 "" "Hello" "from gdbus" "[]" "{'urgency': <byte 1>}" "int32 -1" 2>&1)
        case $out in
        "(uint32 "*",)") row ok "gdbus: Notify is answered an id: $out" ;;
        *) row FAIL "gdbus: Notify is answered an id" "$out" ;;
        esac
        if grep -aq "Hello - from gdbus" /run/moonwater/windows; then row ok "and its words are on the desktop's board, under the program's name"; else row FAIL "and its words are on the desktop's board"; fi
fi
rm -f /run/moonwater/windows
if python3 -c 'import gi' 2> /dev/null; then
        python3 "$(dirname "$0")/dbus_gio.py" "$address" /root > "$work/gio.out" 2>&1
        result=$?
        cut -c1-500 "$work/gio.out"
        failures=$((failures + result))
else
        echo "skipped: no PyGObject"
fi

# Noise at the socket: bytes that are no authentication, a flood, a connection left silent, and the bus is as it was.
python3 - "$address" << 'PY'
import os, socket, sys, time
path = sys.argv[1].split("=", 1)[1]
def raw(data, read=False):
    s = socket.socket(socket.AF_UNIX)
    s.connect(path)
    s.settimeout(2)
    try:
        s.sendall(data)
        got = s.recv(4096) if read else b""
    except (OSError, socket.timeout):
        got = b""
    s.close()
    return got
raw(b"GET / HTTP/1.1\r\n\r\n")
raw(os.urandom(100000))
raw(b"\0" + b"AUTH EXTERNAL " + b"zz" * 300 + b"\r\n")
raw(b"\0AUTH ANONYMOUS\r\nBEGIN\r\n" + os.urandom(3000))
good = raw(b"\0AUTH ANONYMOUS\r\n", read=True)
print("ok the bus answers an authentication after noise" if good.startswith(b"OK ") else "FAIL the bus answers an authentication after noise %r" % good)
idle = []
for _ in range(40):
    s = socket.socket(socket.AF_UNIX)
    s.connect(path)
    idle.append(s)
for s in idle:
    s.close()
PY
sleep 0.5
echo dark > /root/canvas.theme
sleep 1.5
if kill -0 $bpid 2> /dev/null; then row ok "the bus is alive after noise, a flood of connections and bytes that are no protocol"; else row FAIL "the bus is alive after noise" "$(tail -3 "$work/bus.log")"; fi
out=$(busctl --address="$address" call org.freedesktop.portal.Desktop /org/freedesktop/portal/desktop org.freedesktop.portal.Settings ReadOne ss org.freedesktop.appearance color-scheme 2>&1)
[ "$out" = "v u 1" ] && row ok "and still answers" || row FAIL "and still answers" "$out"

# A FIFO where a setting's file is (2026-11-04): the bus opened each file to read it and would wait on a FIFO for a writer for ever.
rm -f /root/canvas.motion
mkfifo /root/canvas.motion
echo light > /root/canvas.theme
sleep 1.5
out=$(timeout 5 busctl --address="$address" call org.freedesktop.portal.Desktop /org/freedesktop/portal/desktop org.freedesktop.portal.Settings ReadOne ss org.freedesktop.appearance color-scheme 2>&1)
[ "$out" = "v u 2" ] && row ok "a FIFO where a setting is does not hold the bus: it reads the theme turn light and answers" || row FAIL "a FIFO where a setting is does not hold the bus" "$out"
rm -f /root/canvas.motion
echo dark > /root/canvas.theme
sleep 1.5

# A client inside a user namespace mapping container uid 1000 to host uid 0 (as a bowl does) sends EXTERNAL "1000" while
# SO_PEERCRED on the host reports uid 0. Map gid 1000 too so GDBus's SCM_CREDENTIALS message carries a valid group.
if command -v unshare > /dev/null 2>&1 && unshare -U --map-user=1000 --map-group=1000 true 2> /dev/null; then
        if command -v gdbus > /dev/null 2>&1; then
                out=$(unshare -U --map-user=1000 --map-group=1000 gdbus call --address "$address" --dest org.freedesktop.portal.Desktop --object-path /org/freedesktop/portal/desktop --method org.freedesktop.portal.Settings.ReadAll "['org.freedesktop.appearance']" 2>&1)
                case $out in
                *"'color-scheme': <uint32 1>"*) row ok "a bowl-style user namespace GDBus client (uid 1000 -> outer 0) authenticates" ;;
                *) row FAIL "a bowl-style user namespace GDBus client (uid 1000 -> outer 0)" "$out" ;;
                esac
        fi
        if command -v dbus-send > /dev/null 2>&1; then
                out=$(unshare -U --map-user=1000 --map-group=1000 dbus-send --bus="$address" --print-reply --dest=org.freedesktop.portal.Desktop /org/freedesktop/portal/desktop org.freedesktop.portal.Settings.ReadOne string:org.freedesktop.appearance string:color-scheme 2>&1)
                case $out in
                *"uint32 1"*) row ok "a bowl-style user namespace libdbus client (uid 1000 -> outer 0) authenticates" ;;
                *) row FAIL "a bowl-style user namespace libdbus client (uid 1000 -> outer 0)" "$out" ;;
                esac
        fi
        if command -v busctl > /dev/null 2>&1; then
                out=$(unshare -U --map-user=1000 --map-group=1000 busctl --address="$address" call org.freedesktop.portal.Desktop /org/freedesktop/portal/desktop org.freedesktop.portal.Settings ReadOne ss org.freedesktop.appearance color-scheme 2>&1)
                [ "$out" = "v u 1" ] && row ok "a bowl-style user namespace sd-bus client (uid 1000 -> outer 0) authenticates" || row FAIL "a bowl-style user namespace sd-bus client (uid 1000 -> outer 0)" "$out"
        fi
fi

# The settings' directory mounted over after the bus started (an installed machine's data partition on /root, 2026-11-19): the bus
# watches the new one, reads its theme, says the change, and hears the next one. Before, it kept the directory under the mount: dark for
# ever on a light desktop, and the browser with it.
echo dark > /root/canvas.theme
sleep 1.5
mkdir -p "$work/data"
echo light > "$work/data/canvas.theme"
if command -v gdbus > /dev/null 2>&1; then
        gdbus monitor --address "$address" --dest org.freedesktop.portal.Desktop > "$work/monitor2.out" 2>&1 &
        mpid=$!
        sleep 1
fi
mount --bind "$work/data" /root || row FAIL "a directory is mounted over the settings' one" "mount --bind"
sleep 2.5
out=$(busctl --address="$address" call org.freedesktop.portal.Desktop /org/freedesktop/portal/desktop org.freedesktop.portal.Settings ReadOne ss org.freedesktop.appearance color-scheme 2>&1)
[ "$out" = "v u 2" ] && row ok "a settings directory mounted over the bus's own after it started is read: the theme there is light, color-scheme 2" ||
        row FAIL "a settings directory mounted over the bus's own after it started is read" "$out"
if [ -n "${mpid:-}" ]; then
        kill $mpid 2> /dev/null
        wait $mpid 2> /dev/null
        grep -q "SettingChanged.*color-scheme.*uint32 2" "$work/monitor2.out" && row ok "and SettingChanged says color-scheme 2" ||
                row FAIL "and SettingChanged says color-scheme 2" "$(tail -3 "$work/monitor2.out")"
fi
echo dark > /root/canvas.theme
sleep 1.5
out=$(busctl --address="$address" call org.freedesktop.portal.Desktop /org/freedesktop/portal/desktop org.freedesktop.portal.Settings ReadOne ss org.freedesktop.appearance color-scheme 2>&1)
[ "$out" = "v u 1" ] && row ok "and a change written there is heard: the theme dark, color-scheme 1" || row FAIL "and a change written there is heard" "$out"
umount /root 2> /dev/null

# The bus ends when asked, and takes its socket with it.
kill -TERM $bpid 2> /dev/null
i=0
while kill -0 $bpid 2> /dev/null && [ $i -lt 30 ]; do sleep 0.1; i=$((i + 1)); done
if [ ! -S /run/moonwater/bus ] && ! kill -0 $bpid 2> /dev/null; then row ok "the bus ends on SIGTERM and removes its socket"; else row FAIL "the bus ends on SIGTERM and removes its socket"; fi
exit "$failures"
