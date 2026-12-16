# Incident response

This file holds two things: the steps we follow when a public disclosure puts
Moonwater's network stack, keys or trust data at risk, and the log of every
incident handled that way. Each log entry gives the dates, the commits that
fixed it, and the tests that fail if the fix is removed. Add an entry in the
same session as the fix, and put the commit hashes in it before the session ends.

Times are UTC unless a `+02:00` follows. Commit times are the author dates in
`git log`, which carry the committer's offset.

## Procedure

1. Find out whether the data is ours. Search `src/net/anchors.inc` for the root
   or CA, `src/net/net.c` for the key or algorithm, `src/net/ct_logs.inc` for a
   log. A disclosure about a library we do not use (Brotli, WPS, TLS session
   resumption) gets a one-line "not applicable, because" in the log, with the
   grep that shows it.
2. Reproduce with a key or input anyone can make. The eMudhra keys were
   numbers below 256, so the test mints the same shape in `small_p384_key`
   (`test/differential.py`). A regression row that needs the vendor's secret
   proves nothing.
3. Contain at the narrowest point that works, in this order. Refuse the key by
   its SPKI hash in `tls_blocked_keys`; that survives a trust-store
   regeneration. Drop a root through `ANCHORS_LEFT_OUT` in the anchors
   regenerator, never by hand-editing `anchors.inc`, so the file still
   regenerates byte for byte. Do not rely on revocation or Certificate
   Transparency as the fix: both are off or soft-fail at the default tier, and
   the attacker is on the path.
4. Prove the fix catches the attack. Disable the new check in a scratch copy
   and confirm the new rows fail. A row that passes both ways tests the shape
   of the chain, not the check.
5. Commit to main, then run the net lane on the box from a clean export of
   `HEAD` (the working tree may hold someone else's edits). Fuzz a deep run on
   the parser the bug touched: `MOONWATER_FUZZ_SECONDS` alone does nothing,
   because every target is also capped at 20,000 runs; raise
   `MOONWATER_FUZZ_RUNS` as well. Run the mutation lane on the function you
   added (`--harness net_mutation --functions '^name$' --oracle full`) and kill
   every survivor in your own lines.
6. Write the entry below and list what is still open.

## Log

### MW-2026-235: the Wi-Fi station's filter is let make its EAPOL packet socket with no protocol, as the socket is now made

| | |
|---|---|
| Status | Confinement changed, 2026-12-16, the commit that adds this entry (`git log -S 'MW-2026-235' -- incident_response.md`), which also carries the change |
| Class | none exploitable: a sandbox's filter brought in line with the calls its program makes; availability (no join at all) |
| Attacker | none: the change is the station's own call, and what a protocol-0 packet socket can do the station could already do |
| Moonwater exposure window | none widened past what the station had: its `bind` was never argument-checked (a filter cannot read the address it points at), so an EAPOL socket could always be bound to another ethertype |
| Tests that fail without it | none in the tree (the wifi lane needs an image with hwsim). Seen on toco (aarch64, ath10k): every join answered "the confined Wi-Fi station ended without a word"; with `print-fatal-signals` the kernel showed SIGSYS with `x8` 56 (openat of `/sys/devices/soc0/serial_number`), and once that was read before the filter, SIGSYS with `x8` 198 (socket, `AF_PACKET`, `SOCK_DGRAM \| SOCK_CLOEXEC`, protocol 0) |

**What it was.** The station (`radio_station_run`, src/sh/host/radio.c) joins under a seccomp filter that kills it for any
call outside its list (`radio_filter_build`). Two calls added since the filter was written were outside it, on every
machine and architecture: `8f6faa026` made `net_packet_open` create its socket with protocol 0 and name the ethertype at the
bind, so the ARP probe hears its own link only, and the EAPOL socket shares that function, where the filter took only
`htons(ETH_P_PAE)`; and `a110eb06c` gave a card with a random address the machine's own address, read from the SoC's serial
inside the station, which opens a file. The phone was the first machine to join with both in.

**The change.** `socket(AF_PACKET, SOCK_DGRAM, 0)` is allowed beside `socket(AF_PACKET, SOCK_DGRAM, htons(ETH_P_PAE))`,
the type still checked against `SOCK_NONBLOCK | SOCK_CLOEXEC` and every other family, type and protocol still killed. A
packet socket made with no protocol hears nothing until it is bound. The serial is read once per process
(`host_own_serial`, src/sh/host/nl80211.c), and the station reads it before it confines itself, so the filter still opens no
file. A station that ends on a signal before its status now says which (`WIFI_REFUSE_SIGNAL`, SIGSYS as "a call its
confinement refuses"), so the next call outside the filter is told rather than silent.

**Still open.** The station's `bind` is still unchecked; a check would need the address copied where the filter can see it
(a `SECCOMP_RET_USER_NOTIF` broker), which nothing here has. The wifi lane (`sh test/run wifi`, an image with hwsim)
should have caught both, since every hwsim join opens the EAPOL socket and hwsim's addresses are locally administered: it
is the run to make on a fresh image.

### MW-2026-234: a network's sign-in page, the first web page the machine reads and acts on by itself, is hostile input

| | |
|---|---|
| Status | Hardened on arrival, 2026-12-16, the commits that add captive-portal sign-in (`git log -S 'MW-2026-234' -- incident_response.md`); no release read a portal before them |
| Class | CWE-601 (a redirect to another scheme or site), CWE-201 and CWE-359 (a form's words or a cookie sent where the page did not come from), CWE-918 (a portal that points the machine at itself or its own network), CWE-20 (option 114 and the page taken whole) |
| Attacker | whoever runs the network the machine joins, or answers on it before the real portal does: a café's access point, a hostile one with the café's name, anyone on the open network who answers DHCP or the probe |
| Moonwater exposure window | none: the rules below came with the feature |
| Tests that fail without it | `CHECK_portal` (`sh test/run portal`, test/checks/net.c): `urls: javascript: is refused`, `urls: file: is refused`, `urls: data: is refused`, `cookies: a public suffix's and another site's are refused, and nothing goes elsewhere`, `cookies: a host-only cookie stays with its host, a domain one goes to the site`, `site: two under one public suffix are not`, `site: an address is only itself`, `loopback and this network are refused as a portal's hosts`, `voucher: the card form is not chosen, the voucher's is, and it has a password`, `dhcp: an option 114 that is no URI is left out` |

**What it is.** After a lease the watcher starts a prober (src/sh/host/portal.c) that asks
`http://cp.cloudflare.com/generate_204` for its 204 and, when something else answers, reads the sign-in page and may send its
form. The page, its redirects, its cookies, its terms page and the DHCP option that names it (RFC 8910, option 114) all come
from the network's operator, so every one is read as an attacker's.

**The rules.** Every request is made in a confined child (`net_apart`, its seccomp filter) and its answer is read whole, as
lines a parent believes only when the child said them all (`portal_record_believed`). The prober and its children are held
to the lease's link and its name server: `SO_BINDTODEVICE` on every socket (`net_socket_bind`, src/net/net.c), which fails
closed, so a request never leaves by another route, and names are asked only of the lease's server. A URL is followed only
when it is `http` or `https` after resolution (`portal_resolve`: `javascript:`, `file:`, `data:` and every other scheme are
refused), and a host that is an address in 0/8, 127/8 or 224/3 and up is refused. Redirects are followed as a browser follows
them, to `HTTP_HOPS`, a POST repeated only to its own host and `security http off` honoured. A cookie is kept for the host
that set it, or for a `Domain` that is that host's own site and not a public suffix (`tls_public_suffix`); a `Secure` cookie
set over plain HTTP is refused, and the jar is sent only to the hosts it was kept for. A form is sent only to its action's
host when that is the page's registrable domain or a host of the portal's own redirect chain (`portal_submit`), never
elsewhere. A form with a password, or one that asks for a card (by its field names and autocomplete words), is never sent by
the machine on its own: it waits for the person's press in the sign-in window, and a card is not typed there at all (the
browser's). A kept acceptance (/root/wifi.portals, 0600) keeps no password. Every buffer grows from the response's own
length (byte stores), bounded by the HTTP client's limits; option 114 is taken only as one piece of visible ASCII under 256
bytes. The network's name and the page's words reach the screen with their control bytes as blanks.

**What is still open.** A sign-in page on HTTPS read while the clock is unset fails its certificate's dates (the clock
waits for the portal to let it through), so such a page is the browser's until the clock is set. A form built by script is
not run: the window offers the browser for it.

### MW-2026-233: the floodlight register's device sat in memory made read-only after boot, so any misc device registered later oopsed the kernel

| | |
|---|---|
| Status | Fixed, 2026-12-16, the commit that adds this entry (`git log -S 'MW-2026-233' -- incident_response.md`), which also carries the fix |
| Class | CWE-664 (a resource kept in a state its users cannot work with); availability |
| Attacker | anything that makes the kernel register or remove a misc device after boot: a driver that probes late (a DSP's FastRPC channel as the DSP comes up), a hot-plugged device whose driver makes a misc node, a module. On toco the ADSP's own start did it, with no one asking |
| Exposed since | `68a8443b7` (2026-09-10, `Put every runtime allowance in one array, in plain sight`), which marked `floodlight_device` `__ro_after_init` |
| Reachable | `misc_register` and `misc_deregister` (drivers/char/misc.c): `list_add` at the head of `misc_list` writes the `prev` link of the device registered last, which is `floodlight_device` (it registers at `late_initcall`) |
| Tests that fail without it | none in the tree. Seen on toco (v7.4-rc5): `Unable to handle kernel write to read-only memory at virtual address ffff8000814cfaf0`, `pc : misc_register+0x158`, from `fastrpc_rpmsg_probe` in the `qcom_glink_work` worker; the address is `x9 + 8`, the list link of a miscdevice in `.data..ro_after_init`, where System.map has `floodlight_device` and no other miscdevice |

**What it was.** The misc layer keeps its devices on one linked list, and the list's links live in each `struct miscdevice`.
`floodlight_device` was `__ro_after_init`, so its links became read-only when init ended. The next registration after that
wrote into them and took a permission fault; the probe's worker died with it, and on the phone that froze the machine (the
glink worker carries every DSP channel). `058e1f43a` turned FastRPC off to get past it, which left the ADSP's sensors domain
with nobody to answer it.

**The fix.** `floodlight_device` is writable. What the attribute was there to protect, its file operations, is the const
`floodlight_ops` in rodata and stays read-only; only the pointer to it shares a structure with the list links, which have to
be writable. FastRPC is on again in the phone profile.

**Still open.** A check that some misc device registers after `late_initcall` in a booted guest (and the kernel lives) is the
row to add. The other `__ro_after_init` objects in src/moonwater are plain values no kernel list links into.

### MW-2026-232: a tree walk that stopped early gave its discard stack, a mapping of its own, to the allocator's free shelves

| | |
|---|---|
| Status | Fixed, 2026-12-14, the commit that adds this entry (`git log -S 'MW-2026-232' -- incident_response.md`); the fix itself is `4bcaee8c8` (`lib.util: parallel_tree_discard gives its stack back with memory_release`) |
| Class | CWE-762 (mismatched memory management routines), CWE-590 (free of memory not on the heap) |
| Attacker | whoever lays out a tree that a pooled walk (find, du, ls -R and the other tree tools) stops early in: a reader that closes the pipe, `find -quit`, a directory that cannot be reopened. They choose the depth and the fan-out, and so the stack's size; they do not write its neighbouring bytes |
| Exposed since | `b39059b46` (2026-11-19, `lib.util.c: fix ten bugs and maximize lib.c asm reuse`), which moved the discard stack onto `memory_reserve` |
| Reachable | `parallel_tree_discard` (src/lib.util.c), called by `parallel_tree` when a walk stops with records still standing |
| Tests that fail without it | `CHECK_lock` (`sh test/run lock`): its tree rows stop a walk 600 directories deep; without the fix the arm64 native run dies with SIGSEGV in `memory_give` under `lock_tree` and the lane prints no verdict on any machine |

**What it was.** `memory_reserve` grows a store as an anonymous mapping of its own, page-aligned, with no allocator tag in
front of it, and `memory_release` is its free. The discard freed it with `memory_give`, which reads the size-class tag from
the eight bytes below the pointer. With the page in front unmapped, that load faulted. With it mapped, its last eight bytes
were read as a class: a small one pushed the mapping onto the thread's free shelf, where a later `memory_take` of that class
could hand out the same pages again while they were also unmapped or reused, and a large one sent it to
`allocator_give_slow` as a mapping it never made.

**The fix.** The discard gives the stack back with `memory_release`, which unmaps the store `memory_reserve` grew.

**Severity.** Medium. Any early-stopped deep walk crashed where the page before the stack was unmapped; where it was mapped,
the allocator could give one region out twice. No control of the bytes read as the tag has been shown.

**Still open.** Other `memory_reserve` stores in src/lib.util.c are freed with `memory_release` (checked by reading); no
build-time check ties the two together.

### MW-2026-230: a window program could change its app_id while the compositor copied it, so the identity read was a different name

| | |
|---|---|
| Status | Fixed, 2026-12-13, the commit that adds this entry (`git log -S 'MW-2026-230' -- incident_response.md`); the fix itself is `2560b2539` (`window: read a client's app_id byte once per step`) |
| Class | CWE-367 (the value checked is not the value used: a time-of-check, time-of-use race on a byte another process writes) |
| Attacker | a window program, which maps the window table read-write; it writes its own row's app_id |
| Exposed since | `190291616` (2026-11-20, `input, window: aggressively boil down input dispatch, touch/evdev, and window helpers`), which wrote `windows_copy_word_clean` as it stands here |
| Reachable | `windows_app_id_read` (src/canvas/window.c), called by `compositor_identity_take` (src/canvas/compositor/manage.c) and `host_debug` (src/sh/host/debug.c) |
| Tests that fail without it | none that is deterministic. The race needs a second thread: a hosted harness (pthreads, `cc -static -O2 -pthread`) flips one byte between `q` and NUL; the old copy stored `?` into the identity in 3720 of 2,000,000 rounds, the fixed copy in none. The existing `identity:` rows in `test/checks/draw.c` pass on both and do not catch it |

**What it was.** The copy tested the byte that ends the word, then read the byte again to store it. A writer that changed the
byte between the two reads made the reader store `?` where the word ended, so the identity was a different string from the one
the window program had set. Memory was not exposed: the copy is bounded by `WINDOWS_APP_ID - 1` and always terminates.

**The fix.** One read of the writer's byte per step: the end test and the store use the same value.

**Severity.** Low. The effect is text in an identity (a name shown or logged for a window), the writer is the window program
whose identity it is, and no memory is read or written out of bounds.

**Still open.** The race has no check row that fails without the fix in a freestanding build; the hosted harness above is not
yet in `test/`.

### MW-2026-231: a client's pinch request before the window table existed wrote through a null pointer in the compositor

| | |
|---|---|
| Status | Fixed, 2026-12-13, the commit that adds this entry (`git log -S 'MW-2026-231' -- incident_response.md`); the fix itself is `b6a728846` (`wayland: pinch-wanted write checks the table, as the other row actions do`) |
| Class | CWE-476 (a null pointer dereference) |
| Attacker | a client connected to the Wayland socket that asks for the pinch gesture (`zwp_pointer_gestures_v1`) |
| Exposed since | `db11845ba` (2026-11-04, `wayland: zwp_pointer_gestures_v1 pinch`) |
| Reachable | `compositor_wl_row_do` (src/canvas/wayland_host.c), case `WAYLAND_DO_PINCH_WANT`, dispatched from the Wayland row vtable |
| Tests that fail without it | none yet. The Wayland row-action dispatch has no check row; a check that builds a host row with `compositor.table == NULL` and dispatches `WAYLAND_DO_PINCH_WANT` is the one to add |

**What it was.** `WAYLAND_DO_PINCH_WANT` stored into `compositor.table->pinch_wanted[row]` with no test that the table is
mapped. Every neighbouring case (place, min size, max size) tests `compositor.table` first.

**The fix.** The store is guarded by the same test as those cases.

**Still open.** Severity is not assessed. Whether `compositor.table` can be NULL while a client is connected is not shown; the
neighbouring cases guard it, so the fix matches them, but the claim that a client can reach the null store needs checking before
the entry is read as exploitable. The check row above is not written.

### MW-2026-229: an image stamped with a link group's key was published readable by every account of the machine

| | |
|---|---|
| Status | Fixed, 2026-11-30, the commit that adds this entry (`git log -S 'MW-2026-229' -- incident_response.md`). The images already in dist are as they were made: `chmod 600 dist/boot*.efi`, or build again |
| Class | CWE-732 (a file that holds a key published with a mode others read) |
| Attacker | another account of the machine that builds (on a Mac every account is in `staff`, and a home is 0750 to it by default), or anything that reads its files as one |
| Reachable | `image_receive` (build.sh), for a build with `--groupkey` or a kept default group: the image fetched from the build host after its stamp |
| Tests that fail without it | none: read, and `sh -n build.sh`. Seen on the Mac of this tree: `dist` 0755, `dist/bootx64.efi` 0644, stamped the same day |

**What it was.** The group's key file is the owner's alone (`.moonwater-groups`, 0700, the key 0600), never on a command
line and never printed; the stamp writes it into the image, where it is as plain as the image is, and `link group` says so:
anybody who holds an image of the group can join it, with every grant the group gives. `image_receive` then published the
image 0644, in a `dist` it takes as it is when no other user can write it (`artifact_directory_safe` passes 0755). So the
key that was kept from every other account in one file was readable by them all in the next.

**The fix.** An image fetched while a group is stamped is published 0600; one with no group in it is 0644 as before.

**Still open.** A build on the machine itself (`build_local`) leaves the image's mode to the build tool; `dist` is not made
private when it is there already; and the stamp's fingerprint line (`group_fingerprint`) says a fingerprint for a key file
that holds no key (the stamp itself refuses such a file, so no image is made of one).

### MW-2026-228: the desktop's icons opened what slid under a double press, opened pipes and devices, and the alert of a file nothing opens said its name raw

| | |
|---|---|
| Status | Fixed, 2026-11-30, the commit that adds this entry (`git log -S 'MW-2026-228' -- incident_response.md`) |
| Class | CWE-367 (the icon looked at is not the icon opened), CWE-241 (a file of an unexpected type handed on), CWE-150 (a name's control and reading-order bytes in a system alert) |
| Attacker | whoever can put a file in ~/Desktop or name one there: a bowl's program, an archive unpacked there, a download, a file a linked machine pushed |
| Reachable | `icons_press` and `icons_open` (src/canvas/ui/icons.c, new 2026-11-30), in the compositor; `open_last_way` (src/canvas/ui/open.c, since `91f474f68`, 2026-11-24), for every target the open tool is handed |
| Tests that fail without it | none that the code before can be held to: `test/desktop_icons.c` has the two rules (`press:`, `opens:`, nine rows) as icons.h now states them; icons.c and open.c are not built on a Mac |

**What it was.** A double press opened the icon at the place pressed, and the folder is read again at the next present after
any change in it: a file made between the two presses, with a name that sorts earlier, moved every icon after it one place,
and the second press opened what had slid under the hand. A pipe, a socket or a device in the folder (or a link to one) was
handed to the open tool, which opens its target to tell its type; Files hands on plain files only. And where no app opens a
target, the alert said `No app here opens` and the target as its bytes are: a newline in a file's name began a line of the
alert the name's author wrote, and a reading-order mark turned the rest.

**The fix.** The second press opens only when its place holds the icon the first chose, which is kept by its name across a
reading (`icons_press_again`); an icon is opened only when it is a folder or a plain file (`icons_mode_opens`); the alert
says the target through `ui_label_foreign`, as the icon's own label is said, and the clipboard still gets the target itself.

**Still open.** The folder is read whole, each entry looked at (a link followed), at the next present after every change,
on the compositor's own thread: a program that keeps changing ~/Desktop, or a link there into a filesystem that does not
answer, holds the desktop. A debounce, and a look that follows no link into another filesystem, are the owner's to choose.

### MW-2026-227: a Settings switch on whose server does not run showed off and could not be turned off

| | |
|---|---|
| Status | Fixed, 2026-11-30, the commit that adds this entry (`git log -S 'MW-2026-227' -- incident_response.md`) |
| Class | CWE-451 (the interface shows a state the machine is not in), CWE-655 (the safe act is the one with no control) |
| Attacker | none needed: the person's own belief that the SSH server, the link's listener or Bluetooth sharing is off |
| Reachable | `settings_row_activate` (src/canvas/ui/settings.c), for every switch with `down` words (registry.c: `ssh`, `link`, `bluetooth share`), since `9f32eee15` (2026-11-30) |
| Tests that fail without it | `test/settings_state.c`, `a press of a switch that is down` (the rule before fails two of its rows: `-DSETTINGS_STATE_BEFORE` exits 1 on them) |

**What it was.** A switch whose word is on and whose verb says `not running` is shown off, with why in the banner. A switch
turns from what it shows, so every press of that row ran `ssh on` again: the row had no way to say off, the word stayed
on, and `ssh_keep_machine` tries the server again at every backoff, so it came up by itself once what stopped it was gone
(the profile's files recorded again, a key added), behind a switch the person had seen off and pressed. Only the command
line (`moonwater ssh off`) took the word back.

**The fix.** A press of a row that is down sends off (`settings_state_down_press_on`, src/canvas/ui/settings_state.h): the
word is taken back and the banner's line goes with it. The press after it is on, and the verb tries again; a press that
says on by itself asks again at once.

**Still open.** `link off, still running` (the listener did not stop) is shown as plain off with nothing in the banner
once the failed verb's own line is gone (src/waterlink/command.c says it; the row's down words are `not running` only):
the switch says off while the listener still takes sessions.

### MW-2026-226: an AppImage's file name of 74 bytes or more overflowed the stack of the compositor, and one that came to `..` emptied ~/Applications

| | |
|---|---|
| Status | Fixed, 2026-11-30, the commit that adds this entry (`git log -S 'MW-2026-226' -- incident_response.md`) |
| Class | CWE-121 (a stack buffer written past its end), and for the helper CWE-22 (a name taken from a file's joined to a folder that is then removed) |
| Attacker | whoever names a file in /root/Applications: a bowl's program (its user is the machine's root to the file system, and none of root's powers outside the bowl), an archive unpacked there, a download saved there. The file must be root's, a plain file, not writable by others; nothing of it is read |
| Reachable | `ui_apps_appimage_name` from `ui_apps_appimages` (src/canvas/ui/ui.c, since `5916f6651`, 2026-11-24), wherever the appimage profile is installed: the compositor's taskbar, the launcher, Settings and Software, each as the machine's root; and `name_of` in the profile's helper (src/bowl.c), at `appimage FILE`, `appimage add` and `appimage remove` |
| Tests that fail without it | `test/appimage_name.py` (4 of its 6 rows on fc3cb2fa7, the overflow as AddressSanitizer's stack-buffer-overflow at a stem of 65 bytes); `CHECK_compositor_hand`, the two `apps: sec:` rows (not run: the box) |

**What it was.** The launcher names an AppImage by its file's stem, sanitised, 48 bytes at most. It wrote every byte of the
stem into its caller's `name[64]` and counted the 48 afterwards: a file's name is 255 bytes, so a stem of 65 to 246
wrote up to 182 bytes past the room, of letters, digits, `.`, `_`, `+` and `-`, in a process built with no stack protector.
At the least the desktop stops at every start while the file is there; it was not tried further. The helper's name for
the same file is the folder it unpacks into, which it first takes away whole (`shutil.rmtree`): a stem that sanitises to
`..` (`" .. .AppImage"`) named `~/Applications/.appimage/..`, so running that AppImage, or removing it, emptied
~/Applications. An AppImage that is run can do as much itself; the name alone should not.

**The fix.** `ui_apps_appimage_name` takes the dashes off the stem's ends first and writes 48 bytes and an end, whatever
the stem's length; and in both places a name of dots alone is `app`, as an empty one is. The two give the same name for
every stem, which `test/appimage_name.py` holds them to (the C function and the helper's Python, cut out of the sources).

### MW-2026-225: `link group add -` read a key line that filled its room as text past the room

| | |
|---|---|
| Status | Fixed, 2026-11-30, the commit that adds this entry (`git log -S 'MW-2026-225' -- incident_response.md`) |
| Class | CWE-170 (a copy with no end), CWE-126 (a read past a buffer) |
| Attacker | none found: whoever writes the command's own standard input, which is the person running it or the file they name |
| Reachable | `link_group_text_take` (src/waterlink/command.c), since `2f626d926` (2026-11-17); found reading the key gate of 2026-11-30 |
| Tests that fail without it | `test/link_security.py`: `key line: a line that fills its room is refused, or ends inside it` |

**What it was.** One line of standard input is read into `LINK_GROUP_LINE + 1` bytes and `LINK_GROUP_LINE` of them copied
to the caller's `made`, which has that many: a line of 128 characters or more left `made` with no end, and
`link_group_text_parse` spans it as a string, past `made` into the stack until a byte that is no name's. It then refuses
(no name is that long), and nothing read is said or kept, so nothing was disclosed. **The fix.** A line that fills the
room is refused before the copy: no key is that long (a name of 31, a colon and 44 of base64).

### MW-2026-224: a linked machine could have the listener write the places file with every frame it sent

| | |
|---|---|
| Status | Fixed, 2026-11-30, the commit that adds this entry (`git log -S 'MW-2026-224' -- incident_response.md`) |
| Class | CWE-770 (no bound on a file write a far end asks for) |
| Attacker | a linked machine, with any grants or none: its session's frames on `LINK_KEY_PUBLIC` |
| Reachable | `link_public_heard` (src/waterlink/service.c), new with the public route on 2026-11-30, whatever `link public` says here |
| Tests that fail without it | `test/link_security.py`: `public: and a session changes it LINK_PUBLICS_MOST times and no more` |

**What it was.** A machine says its public address once a session; the listener kept whatever each such frame said, and
each one that differed from the last was link.places read, written whole beside its name, synced and renamed, as root.
A far end that said another address with every frame had the disk written thousands of times a second for as long as its
session lived. The same was foreseen for a name (`LINK_NAMES_MOST`) and for a hardware id (once a session).

**The fix.** A session changes the file `LINK_PUBLICS_MOST` (4) times; the address it said already is no write and is
not counted. What an announcement may name is unchanged: a unicast address with a port, never a relay's stand-in or a
place of Bluetooth's (rows of the same test). An address is still any unicast one, loopback and private ones among them,
which is where a linked machine can already have this one dial by being heard there.

### MW-2026-223: a greeting that came on Bluetooth, through a relay or off the modem wrote no network's place into a member's record

| | |
|---|---|
| Status | Fixed, 2026-11-30, the commit that adds this entry (`git log -S 'MW-2026-223' -- incident_response.md`) |
| Class | CWE-20 (a place written to a record with no check that it is one a network has) |
| Attacker | a holder of a group's secret (a member, or whoever has a stick of the group), who greets over RFCOMM, back through a relay it is, or over the audio modem, naming any member's key: a greeting proves the group's secret and not the key it names |
| Reachable | `link_pair_keep` (src/waterlink/nearby.c), the move of a record the group paired |
| Tests that fail without it | `test/link_security.py`: three of the `greeting:` rows |

**What it was.** `link_pair_keep` moved the record of a member its group paired to wherever the greeting came from.
`link_place_learn` and `link_peer_moved` refuse a place of Bluetooth's (bluetooth.c: "never kept in a machine's record") and
a relay's stand-in; this one did not, and with the Bluetooth carrier and the relay (both 2026-11-30) a greeting comes from
either, as it always could from the modem's nowhere (`::`, port 0). The record's one address was then no address: the
direct route dialled a place nothing is sent to, and a relay asked for the member refused it, until the member greeted
again over a network. No key is involved: every session still proves the member's own.

**The fix.** The record moves only to an address `link_address_unicast` takes (0100::/64 and `::` are not); the greeting is
stamped all the same, so it is not taken twice.

### MW-2026-222: a stream connection anybody opened from a peer's address and port was sent that peer's session

| | |
|---|---|
| Status | Fixed, 2026-11-30, the commit that adds this entry (`git log -S 'MW-2026-222' -- incident_response.md`) |
| Class | CWE-290 (a source address taken for an identity), CWE-940 (a channel's far end not verified before it is used) |
| Attacker | no key at all: a program on a linked machine, another machine behind its NAT (a port-preserving mapping), or a radio with its Bluetooth address, who connects to the listener's TCP port (link transport tcp or auto) or RFCOMM channel from the address and port a session's place has |
| Reachable | `link_send_to`, `link_transport_tell`, `link_batch_flush` (src/waterlink/service.c), `link_tcp_room` (stream.c), `link_bluetooth_send` (bluetooth.c), each of which found a connection by its place alone (`link_tcp_for`); and `link_tcp_heard`, which counted a cookie reply as a datagram carried |
| Tests that fail without it | `test/link_security.py`: the `stream:` and `cookie:` rows (6 of 9 fail on fc3cb2fa7) |

**What it was.** A session is where its place is, and a place was a connection whenever one was open to it. `link_tcp_accept`
(and `link_bluetooth_accept`) take a connection from any address and keep it at that address and port; the session whose
place that is then sent its sealed datagrams on it and not on UDP, and, since a stream sends nothing again
(`waterlink_transport_stream`), stood still. The stranger read only ciphertext, and was closed after `LINK_TCP_FIRST` (5 s)
for carrying nothing, and could connect again. Under load it was not closed: an initiation that passes mac1 (the
listener's public key is all it takes) is answered with a cookie, `link_server_initiation` said the datagram was kept,
and `link_tcp_heard` counted it as carried, so the connection was a heard one, past the strangers' bounds and held for
`LINK_TCP_IDLE`.

**The fix.** `link_tcp_carrying` (stream.c): a place's datagrams go on a connection this machine dialled, one it took that
has carried a datagram the link kept, or the one the datagram being taken came on (so an initiation, a cookie and a
greeting are still answered where they came from). A cookie reply marks the datagram as kept and nothing proved
(`link_tcp_self.cookied`), and is not counted. And `link_tcp_dial`, which handed back whatever connection was at the place
it was asked to dial, closes one taken from there and not yet heard, and dials (a commit of its own, after this one): the
stranger's connection otherwise kept this machine from falling back to TCP for that peer for as long as it was held.

**Not run.** `CHECK_waterlink_service` (`test/checks/waterlink.c`) reads with no errors for x86_64, aarch64 and riscv64
Linux (`clang -fsyntax-only`) with its one changed row and one new one; it was not run on the box.

### MW-2026-221: `bowl bus` signalled whatever process a pidfile's number named, past the int kill(2) reads

| | |
|---|---|
| Status | Fixed, 2026-11-30, the commit that adds this entry (`git log -S 'MW-2026-221' -- incident_response.md`) |
| Class | CWE-20 (a number from a file is not range-checked) and CWE-190 (the 64-bit value is handed to a syscall that reads a 32-bit pid_t) |
| Attacker | whoever can write `/run/dbus/relay.pid` or `/run/dbus/pid`; the bus's own pidfiles, read by `bowl_bus_kill` (src/bowl.c) |
| Reachable | the bus's pidfile reads (`bowl_bus_kill`, `bowl_bus_stop`, `bowl bus` start) |
| Tests that fail without it | `CHECK_bowl`, `bus kill leaves alone a pid past the int a kernel's kill reads` (`test/checks/bowl.c`, `bus_kill_pids`) |

**What it was.** `bowl_bus_kill` read the pid from a pidfile with `string_digits_max`, which keeps 64 bits, then passed it to
`kill(2)` through `system_call_2`. The kernel reads `pid_t`, the low 32 bits of the register. A pidfile naming 2^32 plus a
process signalled that process, and 2^32 itself was passed as 0, which signals the caller's own process group. The only
guard was `pid > 1`, which the wide value passes.

**How it was exposed.** A pidfile that a bowl or a stale write can name. The bus starts by calling `bowl_bus_kill` on
`relay.pid`, and `bowl bus stop` calls it on both files.

**The fix.** `pid <= BOWL_PID_MAX` (4194304, the kernel's 64-bit `PID_MAX_LIMIT`): a number past it names no process and
nothing is sent.

**Tests that fail without it.** `CHECK_bowl`, `bus kill leaves alone a pid past the int a kernel's kill reads`: the
check forks a child that sleeps, writes its pid plus 2^32 into a pidfile, runs `bowl_bus_kill`, and reports whether the
child died. Measured on the box on 2026-11-09 when the fix was first written (built from that tree and from a copy with the
bound removed): without the fix the row failed in four of its tiers and the child was signalled; with it the row passed and
the child lived. The positive row, a pidfile naming the child's own pid, still ends the child with the fix. This tree's
port of the test has not been run: the box was down when it was moved onto the current tests.

**Still open.** The pidfile names a pid with no check that the process is the bus's own (no ownership or start-time
check); a stale number that the kernel reuses still receives SIGTERM. That is a separate design item.

### MW-2026-203: a GLOBIGNORE in a script's environment chose which files the script's globs reached

| | |
|---|---|
| Status | Fixed, 2026-11-16, the commit that adds this entry (`git log -S 'MW-2026-203' -- incident_response.md`) |
| Class | Shell policy taken from the environment: the pathname expansion of a script filtered by a list its caller chose |
| Attacker | 1, and 8 against a more privileged script: whoever sets the environment a shell script runs with (the caller of a `system()` or `popen()` in a setuid program, a service or cron line that passes its environment on, a sudo rule that keeps the variable) |
| Reachable | src/sh/expand.c, the pathname expansion's `env_get("GLOBIGNORE")`, in the bash and bash --posix personalities (`bash`, `rbash`, and whatever runs `bash -c` or a bash script) |

**What happened.** Bash takes GLOBIGNORE as the list of names a pathname
expansion leaves out only when the shell assigns it while -p is off (its
`sv_globignore` runs on assignment and never for a variable that came with the
environment): a GLOBIGNORE the shell was started with is visible as a variable
and filters nothing, for every identity and with or without -p. Measured with
the pinned bash 5.3.20 and Ubuntu's 5.2.21, as root, as nobody, with real and
effective ids 65534 and the saved id 0, and with real 65534 and effective and
saved 0. This shell read the list from the variable at every expansion, so a
GLOBIGNORE in the environment applied from the script's first line:
`GLOBIGNORE='*'` left every pattern the script globbed as its literal self
(an `rm -f /tmp/build/*` removed nothing, a `for f in /etc/x.d/*` ran once on
the pattern), and a narrower list hid exactly the files the caller chose from a
check that globbed for them. The privileged utility's rows showed it with
GLOBIGNORE=* under the saved identity (`glob:<*>` where bash lists the
directory). dash has no GLOBIGNORE, and the dash and sh personalities never
read it.

**The fix.** The pathname expansion reads GLOBIGNORE only once the shell has
assigned it with -p off (`glob_ignore_assigned`, set by `env_write_noted`, the
step the variable table's writes go through); a value from the environment
stays a plain variable, and `GLOBIGNORE=$GLOBIGNORE` in the script is how a
script that wants it takes it, as in bash.

**Tests that fail without the fix.** The shell lane's `globignore-environment`
family (test/differential.py `shell_lang_globignore_environment`): the shell
started with GLOBIGNORE `*`, `one` or `t*` in its environment, as root, as
nobody and under the privileged utility's two mixed identities, with -p, +p,
`-p -o privileged +o privileged` or none, in all four personalities, globbing
before and after assigning the variable; against the pinned bash 5.3.20 and
dash 0.5.13.4, 48 of 96 on the parent (every bash and bash --posix case red)
and 96 of 96 with the fix. The `privileged` utility, 134 of 136 on the parent
(fcb1a34fc1e0c25d and d257e427ba932a33, identity saved, GLOBIGNORE=*) and 136
of 136 with the fix.

**Still open.** NOT RUN on arm64 and riscv64 (the lane builds the host shell
only). An assignment under -p after one without it changes the list here,
where bash keeps the list the earlier one set. Other variables bash reads only
on assignment were not audited for the same shape.

### MW-2026-202: a key a program made was the same to a window as a key the person pressed

| | |
|---|---|
| Status | Fixed, 2026-11-15, this commit (the mark); the settings that need it read it in their own commits |
| Class | Input a local program injects taken for the person's own; a confused deputy for anything a window lets the person at the machine change |
| Attacker | 1 or 8 where /dev/uinput or /dev/uhid can be opened (root by default; any group a distribution gives them); any program that is a window of the table, whose keys the on-screen keyboard's ring carries; a Wayland client, through whatever the shim injects |
| Reachable | src/canvas/compositor/session.c `compositor_input_add` (where a device is classified) and `compositor_post` (where every event to a window is written), src/canvas/compositor/input.c `compositor_input_read` |

**What it was.** Every event the compositor posted to a window's ring looked the
same whatever made it: a key read from the laptop's keyboard, one a program typed
through uinput (or a uhid device it made, with any bus, vendor, name and phys it
liked), the on-screen keyboard's keys (which its program writes into the table),
and whatever the compositor posts on its own. A window that wants to let only the
person at the machine change something (the ssh server on, root's login on, a
key added: the owner's "settings are king") had nothing to tell them apart by.

**The fix.** `WINDOW_EVENT_VIRTUAL` (0x8000, `src/canvas/window.c`) is set in the
flags of every KEY, BUTTON, MOTION and WHEEL event unless the compositor itself
read it from a device it found to be the machine's own; a PINCH has no such bit
(0x8000 is its end there). A device is the machine's own when the node opened,
by its device number (statx of the descriptor read, so a node that took the
name since is not the one asked about), resolves through `/sys/dev/char` to a
path under the kernel's `devices/` and not under `devices/virtual/`, where uinput
and uhid make theirs; a link that cannot be read is not. Nothing a program
writes into a device's identity is read. The origin is set by
`compositor_input_read` alone, for the span of its own posts, and cleared on its
return, so a post from anywhere else is marked: the default is virtual.

**What is marked and what is not.** uinput devices (ydotool, input remappers,
Steam's virtual pads): marked. uhid devices, and so a **Bluetooth LE keyboard
that bluez brings up through uhid: marked**: uhid's creator writes its bus
(HID_ID 0005 included), name and phys, and nothing on the kernel side that a
program with `/dev/uhid` cannot forge tells bluez's device from any other. A
classic Bluetooth keyboard through the kernel's hidp hangs under its hci and is
not marked. The on-screen keyboard's keys are marked: its program asks for them
through its row, and the compositor did not make them from a press it read; a
machine with only a touch screen cannot confirm such a setting by the on-screen
keyboard, but its taps on a window's own buttons are BUTTON events read from the
touch device and are not marked. The headless compositor's `-i` file is no input
node and is marked. A key's repeat by the kernel is the same device's read and
is not marked; a lead the compositor takes away on a timer, and releases it makes
for a window that lost the keys outside a read, are marked. A Wayland client's
injected input, if the shim ever takes one, enters outside a device's read and
is marked.

**What it does not stop.** A process that can mount over `/sys` in the
compositor's mount namespace, or replace the compositor, is root of the machine
already. The mark says where an event came from, not who pressed: a person's
keyboard is physical whoever is at it.

**Rows.** CHECK_terminal: the classification over resolved paths (USB, i8042, an
ACPI button, a platform's hotkeys, an I2C pad, hidp, a VM's virtio-input are the
machine's own; uinput, uhid, a path not under devices, none are not; a pipe and
no descriptor are not); through the reader and `compositor_post` with the
device's origin given by hand (no input device is on the machine the rows were
written on): a key from a device of the machine's own unmarked and its kernel
repeat too, the origin gone after the read (a post after it marked), a key from
a device not found to be the machine's own marked, a button, a motion and a
wheel posted outside a read marked, a pinch never given the bit. NOT RUN: a real
uinput, uhid or Bluetooth device (none here).

### MW-2026-201: a subsurface's buffer read at every compose, and one released while it was still read

| | |
|---|---|
| Status | Fixed, 2026-11-15, this commit |
| Class | Client memory read by the compositor after the commit (a layer read in place); a release sent while another hold remained (the client draws into a buffer still read) |
| Attacker | 1 or 8: any program that can open `/run/moonwater/wayland-0`, which is mode 0666, a bowl's programs included |
| Reachable | src/canvas/wayland_host.c `compositor_wl_row_layers`, `compositor_wl_layers_frames`, from `wl_surface.commit` of a subsurface (src/canvas/wayland.c `wayland_layers`); src/canvas/wayland.c `wayland_let_go` |

**What happened.** Until this change a subsurface's picture was copied into
its window's picture at its commit, and the client's buffer was read only
then. With a window's subsurfaces as layers of their own (`row_layers`), each
is read where its client keeps it at every compose that draws it, as a whole
window's lent picture already was: a client can cut the pool's file, grow
the pool so its mapping moves, destroy the subsurface, the buffer or the
pool, or kill itself between the commit and the compose. Separately, and
before this change, `wayland_let_go` told a client its buffer was released
at every let go of a hold, not at the last: a buffer held twice (a window's
picture with subsurfaces that is also its lent picture) was released while
the compositor still read it, and a client that redraws into a released
buffer drew into the picture on the screen.

**The fix.** A layer is read only while the shim holds its buffer as a lent
picture's (`lent`, `lent_gone`); a buffer a layer stops being read from is
let go of only once a frame has been drawn without it, and one of a
subsurface that goes (destroyed, taken off its parent, its parent gone) is
kept in the client's list of them (`gone`, `WAYLAND_GONE`) until then; the
host is told before any of it (the layers it keeps are replaced, or laid into
the window's picture when it refuses them). A pool cut under a layer is read
as the zero pages the SIGBUS handler maps (its first and last pixel are read
at the commit, as a lent picture's are, and the layer is refused there); a
pool that moves moves its layers with it (`compositor_wl_remap`). A client's
row closing or the client going lets go of the layers with the row. A layer
is bounded: WAYLAND_LAYERS a window, COMPOSITOR_LAYERS in all, the window's
rectangle, a buffer the processor reads at its own size, no transform. And
`wayland_let_go` releases a buffer when its last hold goes. Layers are off
where `/run/moonwater/layers-off` is there when the compositor starts (every
subsurface laid into its window's picture as before), for a comparison on a
card in one restart.

**Tests that fail without the fix.** CHECK_wayland (lane `wayland`),
`test_layers`: "the buffer it replaced is not released before a frame is
drawn", "a subsurface given no buffer is handed no more, and its buffer is
held until a frame is drawn", "a subsurface destroyed while it is a layer is
handed no more, its buffer held", red with `wayland_let_go` as it was (the
first two) and with the layers' holds taken out. test/wayland_layers.py,
"a subsurface's file cut while it is read in place, the compositor goes on
and the next client is drawn", run by hand against the headless compositor;
the lane's end-to-end run was NOT RUN here (it needs libwayland's client and
scanner).

**Still open.** A dma-buf layer is read by the card through its import: no
card here, NOT RUN.

### MW-2026-200: a client could be told its buffer was free while a card job still read it, and tear the desktop's frame

| | |
|---|---|
| Status | Contained: both release points wait on `compositor_card_reads`, the door's taken (compositor_take, 2f46b9dd) and the Wayland shim's releases (`row_busy`, 54cbc391), and the card's present goes without a wait by default since the commit that says so (`git log -S 'present-wait' -- src/canvas/compositor.c`); the entry was added with the present (`git log -S 'MW-2026-200' -- incident_response.md`), when it was opt-in. Since `git log -S 'clients-held' -- src/canvas/compositor.c` the loop reads its clients while the jobs run, the hold below the owner's opt-in `/run/moonwater/clients-held`, and the third writer, the Wayland host's own copy of a client's picture into the window table, writes the picture a job does not read (`compositor_card_reads_picture`) |
| Class | A release race: a program is told a buffer is free (a native window's "taken", a Wayland wl_buffer.release) while a job of the card that composes the desktop still reads it in place |
| Attacker | Any window program, native or Wayland, in any bowl: it only draws into a buffer the compositor said it may draw into. It reads nothing and runs nothing of the compositor's; the harm is the desktop's frame, which can show half its new picture over half its old one, or anything it writes into the buffer then, for the frame the job drew |
| Reachable | src/canvas/compositor.c `compositor_card` (the present's jobs, `compositor_card_go`, `compositor_card_done`), `compositor_take` (the door's taken), src/canvas/wayland.c `wayland_gone_let`, `wayland_drawn_rows`, `wayland_presented_rows` (the releases) |

**What it is.** A present the card draws reads every window's picture where it
is: a native window's front buffer in the window table, a Wayland client's
own buffer (shm or dma-buf) where the compositor lent it. With every job
waited for in place (the present until now) no job reads a picture once its
present returns, so what the loop then tells a program is true. The present
without a wait returns while its job runs, about a millisecond on the owner's
card (its debug: the card's present 711 us mean, its jobs 934 us), and the
loop goes on reading the programs: a native window that shows its next frame
is told at once that its old front is taken (`compositor_take`), a Wayland
client that commits twice has the buffer the first commit replaced let go at
the second (`wayland_gone_let`), and each then draws into the buffer the job
is reading.

**The fix.** While a present's jobs are on the card and younger than
`GPU_LATE_NS` (16 ms) the loop reads no client: no door, no doors' knock, no
Wayland socket (`compositor_loop_wanted`, `compositor_card_clients_held`); the
input devices are read and forwarded all the same. The frame's callbacks and
presentation feedbacks, and the shim's releases at a drawn frame
(`compositor_wl_frame`, `compositor_wl_presented`), wait for the jobs' end
(`compositor_card_done`). Past 16 ms the clients are read again, since a
client not read for a hung job's two seconds is ended by its toolkit's own
watchdog; from then until the fence signals or the hang path ends the job,
`compositor_card_reads(row)` says the row's picture is the job's: the door's
taken is held for it (P5's 2f46b9dd, given back by `compositor_card_release`),
and the shim's release of a buffer a commit replaced is to be queued on it
(P4's `row_busy`, not landed). Held by CHECK_gpu_kit `gpu_card_rows`: on the
fake card's fence that never signals, the present is held, the poll list has
the input devices and the job's sync_file but no door and no Wayland socket
while the job is younger than 16 ms and has them after, `compositor_card_reads`
is the row's until the hang path runs and nothing after it, and a native row
held for the job is told its picture was taken when the fence says done.

**Still open.** Nothing of the race: the Wayland shim's hold (`row_busy`, 54cbc391)
queues a release of a buffer read in place while `compositor_card_reads` says
the row is busy, and lets it go at the next drawn or presented frame, the
client's socket read all along. The extra wait of a client's request under the
hold was the job's time, about 0.7 to 0.9 ms mean on the owner's card, 1.0 ms
on the box (its debug, "handed to the fence"), and more under a game's load.

**The hold let go of (fp L7, 2026-11-23).** The loop reads its clients while
the jobs run, as it does with a flip in flight. Three writers could reach a
picture a job reads in place: a native window (held by its door's taken,
`compositor_take`), a Wayland client (held by `row_busy`), and the Wayland
host itself, which copies a client's picture into the window's table picture
where it is not lent, in place into the one shown when nothing pins it. That
one was kept off it only by the hold; it now writes the other picture while a
job reads the shown one (`compositor_card_reads_picture`, from the rows and
fronts the present recorded in `compositor_card_after`), from a copy of it,
and a second commit in the same job writes that one in place, which no job
reads. A window's list that finds the card busy waits for the job with no turn
counted against it (`compositor_lists_later`), so lists are not refused for
the doors read meanwhile. Held by CHECK_gpu_kit `gpu_card_rows`: the clients
are read while a job runs, and with `hold_clients` the hold is as it was.

### MW-2026-199: `setup update usb` wrote whatever disk had the install's name when the answer came

| | |
|---|---|
| Status | Fixed, 2026-11-15, the commit that adds this entry (`git log -S 'MW-2026-199' -- incident_response.md`) |
| Class | Time-of-check to time-of-use on a device name (a name resolved before a question, used after it); a disk the person did not name had its system partition written |
| Attacker | 5: somebody at the machine who unplugs the install's disk or stick while the question waits and plugs in another, which the kernel gives the same names (`sdb`, `sdb1`) and the same device numbers |
| Reachable | src/sh/host.c `host_update_stick_locked` (`moonwater setup update usb`), and the same mount in `host_rollback_locked` (`setup rollback`) and `host_update_locked` (`setup update`) |

**What happened.** `setup update usb` resolved the install's partitions by
their GPT identities (`host_install_refresh`) when it started, looked at the
stick, and then asked for yes with nothing mounted, for as long as the person
took. After the answer it looked at the stick again, by its bytes, and mounted
the install's system partition by the name it had resolved before the
question. A disk put in the install's place while the question waited is
given the next free names, which are the ones the install had, so it was that
disk's first partition that was mounted read-write and had
`\EFI\BOOT\BOOTX64.EFI`, `\EFI\moonwater\previous.efi` and the copies beside
them written over, with whatever it held there. `setup rollback` resolved the
name again after its question, but within two seconds of the last look it took
the cached name, and like the update it mounted the name and never asked what
the mount was. Shown in the lifted harness below against the parent's host.c:
a disk swapped in while the answer waited, and one swapped in between the look
after the answer and the mount, were written (`written: bbbb-1`).

**The fix.** After the question the install's names are resolved afresh from
the partition identities the question was about (`host_system_mount`, which
clears the cache first): a disk that has none of them, or has them under
another disk's name, is refused and nothing is written. And what is mounted is
asked about once it is mounted (`host_mounted_is`): the device numbers of the
mount, the disk sysfs puts those numbers under, and the PARTUUID their uevent
names, which must be the install's disk and system partition. A descriptor
opened on the node would not have pinned it, since mount(2) looks a block
device up by its numbers and the next disk can be given the same ones; the
mount holds the device it opened, so that device is the one judged, and one
taken away after the look leaves the mount on a device whose writes fail. The
update from this session's own image and the rollback mount the same way.

**Tests that fail without the fix.** `moonwater_setup` (test/differential.py,
run by `sh test/run cli`): `host_update_stick_locked` and
`host_rollback_locked` lifted out of host.c with `host_install_refresh`, and
`host_mounted_is` and `host_system_mount` where the tree has them, against a
machine of three tables in which a second disk takes the first's names and
numbers. 8 of 8 on the fix; 3 of 8 on the parent (`--root` a parent tree),
whose update wrote the disk swapped in while the answer waited, one swapped in
between the look after the answer and the mount, and one swapped in with yes
said in the command, and whose rollback wrote the second and the third.

**Still open.** The harness stubs the mount and sysfs; the real kernel's
device numbering on a swap and the install lane's guest scene of an update
from a stick were not run where this was written (no image could be built).
A disk made to carry the install's partition identities (they are in its GPT,
which anybody who has read it can copy) and swapped in under the install's
name is still the install as far as this can tell. `setup use` binds the data
partition after its question by a name resolved afresh by identity
(`host_attach`, past the two seconds the cache keeps), but does not ask what
the mount is.

### MW-2026-198: any program may post to the desktop's notices, so every part of a notification is capped

| | |
|---|---|
| Status | Contained by design from the first commit that serves it, 2026-11-15, the commit that adds this entry (`git log -S 'MW-2026-198' -- incident_response.md`) |
| Class | A shared sink any client writes to: flooding the desktop's board, spoofing through the text's bytes, and reading or ending another program's notifications |
| Attacker | Any program that can connect to `/run/moonwater/bus`, in any bowl, as many connections as its uid has (96) |
| Reachable | src/dbus/dbus.c `dbus_notify_call`, `dbus_portal_notification`, `dbus_notice_post`, `dbus_foreign`; src/dbus/service.c `sessionbus_notices` (root, writing the compositor's table) |

**What it is.** The session bus serves org.freedesktop.Notifications and the
portal's org.freedesktop.portal.Notification, and the sessionbus, which runs as
root, puts what they are told on the desktop's board, the compositor's table
that the notices popup, the tray's dot and Settings read. Nothing about a
poster is trusted: it is any program of any bowl.

**The caps, each held by a row of CHECK_dbus `db_test_notifications` and
killed by a mutant in test/dbus_mutations.py.** The bus keeps `DBUS_NOTICES`
(4) notifications, every program's together, and the oldest gives way to a new
one (told NotificationClosed reason 1), so the board's 32 slots, which the
GPU's, the sound card's and the kernel's notices share, lose 4 at most however
much is posted. A program's name is cut to 23 bytes and its summary and body
together to 191, each at a character's end (a character cut by the cap is not
half put down), and the walk stops where the room ends, so a body of 256 KiB
costs what one of 191 bytes does. A client posts `DBUS_NOTICE_BURST` (8) and the
bus `DBUS_NOTICE_ALL` (32) in each 10 s, and one past either is LimitsExceeded:
the board's lock and the readers' copy are not driven by a loop. A notification
lives what it names, from 1 s to 30 min (none named is 30 min), and 0 is until
it is closed or gives way. Its text is put down as the kit draws a stranger's
words (`ui_label_foreign`): a control byte is its picture (an escape U+241B, a
newline U+240A, delete U+2421), and a C1 control, the embeddings, overrides and
isolates (U+202A to U+202E, U+2066 to U+2069), U+200E, U+200F, U+061C, the line
and paragraph separators, the zero width space, the word joiner and the byte
order mark are U+FFFD, so nothing in a notification moves the text around it or
reads as something else. Only its poster replaces it (replaces_id, or the
portal's id) or closes it, and CloseNotification is answered alike whether the
id is the caller's or not; NotificationClosed is sent to the poster alone, so no
client learns another's ids or when its notifications end.

Who may write the board: the table is root's (the compositor's memfd, opened
through its `/proc` by root or handed to the desktop's own programs by
`/dev/spark`), and the sessionbus is root; a program of a bowl reaches the board
only through Notify and these caps. What it can make the board's readers do: the
tray's dot counts any issue, so a program can light it, and keep it lit by
posting again, within the caps; only amber, since every notification is filed a
warning (a critical one too), and the red stays what the system says of itself.
That is accepted: lighting the dot is what a notification is for.

**Still open.** A notification's words are the poster's: a program may post one
in another's name ("Chromium"), as on any desktop. The board files it under the
program's name, so a program named as a Settings option's row (`canvas gpu`)
would be listed under that option until Settings leaves notifications out of
its rows (the change was sent to the architect for the UI agent; the board's
code, `WINDOWS_ISSUE_NOTIFICATION`, is window.c's since 1833071d). Actions, icons and markup are not offered (GetCapabilities is `body`
alone), so a click does nothing.

### MW-2026-197: any program could own the session bus's accessibility, secrets and notifications names and be sent every bowl's keys, passwords and notices

| | |
|---|---|
| Status | Fixed for org.a11y.Bus, org.freedesktop.secrets and org.freedesktop.Notifications, 2026-11-15, the commit that adds this entry (`git log -S 'MW-2026-197' -- incident_response.md`); open for the input-method and wallet names (below) |
| Class | Impersonation of a well-known service on a shared bus (name squatting); disclosure of keystrokes, screen text, stored passwords and notification text across bowls |
| Attacker | Any program that can connect to `/run/moonwater/bus`: every program of every bowl is told the address (bowl.c sets `DBUS_SESSION_BUS_ADDRESS`), and all of a bowl's programs are the same mapped uid, so the bus cannot tell one bowl's from another's |
| Reachable | src/dbus/dbus.c `dbus_bus_call` (RequestName), `dbus_request_name` |

**What happened.** The session bus serves no accessibility bus, no secret
service and no notification server, and RequestName gave any of those names to
the first client that asked, with nothing to tell it from a real service. A
GTK 4 or Qt program asks `org.a11y.Bus` for `GetAddress` at its start and then
connects to the address it is answered and sends there, over AT-SPI, every
text it shows and every key it is given; libsecret, and with it Chromium (when
not told `--password-store=basic`), Electron and VS Code, stores a profile's
passwords with whoever owns `org.freedesktop.secrets`; and Chromium, GLib's
GNotification and libnotify send every notification's text, a sign-in code
among them, to `org.freedesktop.Notifications`. One bus serves every bowl and
the host, so a program in one bowl that owned one of those names was sent what
the programs of every other bowl meant for the desktop. Read from the code; no
attack was run against a real browser here.

**The fix.** The three names are the bus's to keep (`dbus_kept`,
`dbus_name_kept`): RequestName of one is
`org.freedesktop.DBus.Error.AccessDenied`, with or without the flags that ask to
replace an owner, so nobody owns the first two and a call to one is
ServiceUnknown in the call (a median of 15 us over the socket), which is what a
program is told on a desktop with no such service, and what GTK 4's synchronous
ask for the accessibility bus needs to start at once. The third is the bus's own
service's since MW-2026-198, which serves it. A name that only begins like one kept
(`org.a11y.Bus2`) is a client's as any other.

**Tests that fail without the fix.** CHECK_dbus `db_test_kept` (lane `dbus`):
each kept name is AccessDenied to RequestName and to a RequestName that asks to
replace, has no owner, and a call to it is ServiceUnknown; two mutants in
test/dbus_mutations.py ("a kept name owned by whoever asks first", "the
accessibility bus a client's") turn it red. test/dbus_raw.py, run by
test/dbus_e2e.sh against the sessionbus: "a client may not own NAME:
AccessDenied" for the three.

**Still open.** Names whose owner is sent keystrokes or keys in some
configurations, and which a person may run a real service under on this bus,
so refusing them would break that service: `org.fcitx.Fcitx5`,
`org.fcitx.Fcitx`, `org.freedesktop.portal.Fcitx`, `org.freedesktop.IBus`,
`org.freedesktop.portal.IBus` (a GTK, Qt or SDL program configured for fcitx
talks to its input method over this bus and sends it every key), and
`org.kde.kwalletd5`, `org.kde.kwalletd6` (Chromium on a KDE desktop, or told
`--password-store=kwallet`, keeps its passwords there). One bowl's program
owning one of them is sent another bowl's keys or passwords. Whether one bowl's
program may serve another bowl's clients is the owner's to decide; the broker
could tell bowls apart (it runs as root and could read the peer's mount
namespace, `/proc/PID/ns/mnt`, at the accept) and keep a name's calls inside the
bowl that owns it, which was described to the architect and not built. The
other names a program owns (a media player's MPRIS name, a tray's) are still
first come, first served, across bowls.

### MW-2026-196: clients' descriptors filled the compositor's table and were numbered as the clipboard's

| | |
|---|---|
| Status | Fixed, 2026-11-13, the commit that adds this entry (`git log -S 'MW-2026-196' -- incident_response.md`) |
| Class | Resource exhaustion of a shared table (descriptors), and a fixed descriptor number reused (a descriptor closed under its holder); denial of new windows, devices and clients, loss of the clipboard |
| Attacker | 1 or 8: programs that can open `/run/moonwater/wayland-0`. One uid that is not the compositor's is held to 8 connections, which is about 680 descriptors with its dma-bufs; it takes a second uid, or the session's own clients beside it, to pass 900 |
| Reachable | src/canvas/wayland_host.c `compositor_wl_read` and `compositor_wl_accept`; src/canvas/compositor.c `compositor_clip_keep`, `compositor_clip_clear` |

**What happened.** A descriptor a client sends beside a request is installed in
the compositor's own descriptor table by the kernel, and the shim keeps up to
28 a client that it has not yet used, the four planes of each of 8 buffer
parameter objects and the client's dma-bufs. Nothing counted them against the
table. The compositor ran at the limit it was started with (the kernel's 1024),
so 32 clients leaving 28 descriptors each filled it: the next `recvmsg` lost its
descriptors (MSG_CTRUNC) and that client was dropped, a window's door could not
be opened again, an input device plugged in could not be opened, and `accept4`
failing with EMFILE leaves the listening socket readable, which is a loop that
turns without waiting.

The clipboard keeps its two selections at descriptors 900 and 901
(`WINDOWS_CLIP_FD`), "a number nothing else is given": a copy is put there with
`dup3`, which closes whatever is at the number, and a paste opens that number
of the compositor's through `/proc`. The kernel gives every new descriptor the
lowest free number, so once 900 were open a client's descriptor or its
connection was number 900. The next copy closed it under the shim, which went
on using the number as that client's (reading the clipboard's memfd as the
client's connection, or mapping it as the client's buffer) and closed the
clipboard's descriptor when it let the client go. Shown with a raw client
(test/wayland_crowd.py) against a headless compositor built from the parent
tree: 32 connections, 28 descriptors of `/dev/zero` each;
`/proc/PID/fd/900` and `901` of the compositor read `/dev/zero`, and at a
limit of 1024 one of the 32 was no longer answered.

**The fix.** Three things. The compositor raises its own limit at its start to
4096 or the hard limit (`compositor_descriptors_room`), under which everything
the shim's caps let every client hold at once fits, with 256 numbers over: an
assertion in wayland_host.c holds the caps to it. The last 256 numbers of the
limit are the compositor's own (`compositor_descriptor_crowded`): a connection
the kernel numbers among them is closed at the accept, and a client that sends
a descriptor numbered among them is dropped with what it sent, so where the
limit could not be raised it is the client that is refused and the socket is
never left readable. And the clipboard's two numbers are held from the start
by `/dev/null` (`compositor_clip_reserve`), which takes a selection's place
again when the selection is let go of, so the kernel has neither number to
give.

**Tests that fail without the fix.** The gate's gpu-kit check (test/checks.c
`descriptor_rows`): the numbers are /dev/null's from the start and after a
selection is let go of, the next descriptor made is at neither, and a client
whose descriptor is numbered in the compositor's share is dropped with it;
with `compositor_clip_clear` closing the number two rows fail, and with the
read not asking, the check ends at the row. test/wayland_e2e.sh (lane
`wayland`): "a table's worth of clients' descriptors leaves every client
answered and the clipboard's numbers the compositor's", run by hand against a
headless compositor from the parent tree (it printed the two numbers as
`/dev/zero`, and a client lost at a limit of 1024) and from the fix (`kept`).
The lane itself was NOT RUN where this was written: it needs libwayland's
client and scanner, which were not there.

**Still open.** The confusion after the number was reused was reasoned from
the code and not driven to its end here (no copy was made while a client held
number 900). A machine whose hard limit is below 4096 gives the clients less
than their caps allow and drops the client that passes the line, a client that
kept to its caps among them. The X window manager's socket, the doors and the
sound server's socket are the compositor's own and are counted in the 256 by
an assertion. A system-wide shortage of files (ENFILE) still leaves `accept4`
failing with the socket readable.

### MW-2026-195: a pool on a file the client serves held the compositor in a page fault

| | |
|---|---|
| Status | Fixed, 2026-11-13, `93dab6d` |
| Class | Unbounded wait on a peer inside the main loop (a page fault another process answers); denial of the whole session, and of its end |
| Attacker | 1 or 8: any program that can open `/run/moonwater/wayland-0` and can mount or reach a FUSE filesystem (a user namespace is enough), or hand over a file of a network filesystem |
| Reachable | src/canvas/wayland_host.c `compositor_wl_map`, from `wl_shm.create_pool` (src/canvas/wayland.c); `compositor_wl_dmabuf_map` by the same reasoning |

**What happened.** `wl_shm.create_pool` takes a descriptor, and the compositor
mapped any regular file of the size named. It reads a pool's pixels in its own
loop: copied at the commit, or, for a whole window's buffer, at every compose
(`compositor_wl_lend`, which also touches the first and last pixel at the
commit). A file's pages come from wherever the file lives. On a FUSE mount
they come from the process that serves the mount, which can be the client, and
which need never answer the READ. The compositor then sleeps in the page fault
(`request_wait_answer`, state D). No window is drawn, no input is read, no
other client is answered. Once the request has been read by the server the
wait is not ended by a signal: SIGKILL stayed pending for as long as the
client held the request, so the session could not be ended either. Shown with
a raw client that serves a one-file FUSE mount from a user namespace, hands
the file to `wl_shm.create_pool` and shows a 256 by 256 window from it: a
second client's `wl_display.sync` had no answer in three seconds, and
`/proc/PID/stack` of the compositor read `fuse_readahead` under
`filemap_fault` with `ShdPnd` holding SIGKILL.

**The fix.** A pool is mapped only when its file is on a filesystem whose
pages the kernel holds itself: tmpfs (a memfd, `/dev/shm` and the runtime
directory are that), ramfs or hugetlbfs, asked with `fstatfs`
(`compositor_wl_memory_file`). Anything else is refused as a descriptor that
is not shared memory, `wl_shm`'s `invalid_fd`. A dma-buf is told by its
filesystem too (`DMA_BUF_MAGIC`) before the ioctl that used to tell it, since
an ioctl on a FUSE file is also the server's to answer or to sit on.

**Tests that fail without the fix.** test/wayland_e2e.sh (lane `wayland`), "a
pool on a file the client serves itself (FUSE) is refused, and the compositor
answers the next client", whose client is test/wayland_held.py. Run by hand
against a headless compositor built from the parent tree (it printed `frozen`)
and from the fix (`refused`). The lane itself was NOT RUN where this was
written: it needs libwayland's client and scanner, which were not there.

**Still open.** The dma-buf half is by reading: there was no card and no
dma-buf to hand the compositor here, so `DMA_BUF_MAGIC` from `fstatfs` on a
real dma-buf was not seen. A file on a slow or dead disk was a smaller form of
the same wait and is refused with the rest; a client that made its pools in a
directory on disk is now refused, and none is known to. The clipboard's pipes
are read on a thread with a deadline and are not this.

### MW-2026-194: a pool grown under a picture shown in place ended the compositor

| | |
|---|---|
| Status | Fixed, 2026-11-12, `6d94ffa` |
| Class | Stale pointer after a mapping moves (use after unmap); denial of the whole session |
| Attacker | 1 or 8: any program that can open `/run/moonwater/wayland-0`, which is mode 0666, a bowl's programs included |
| Reachable | src/canvas/wayland_host.c `compositor_wl_remap`, from `wl_shm_pool.resize` (src/canvas/wayland.c) |

**What happened.** A window whose whole buffer is committed is not copied: the
compositor reads the picture where the client keeps it (`compositor_wl_lend`),
and remembers the address of its first pixel and of the pool's mapping. A pool
that grows is remapped with `mremap` and may move; `compositor_wl_remap`
updated the pool's own record and not the lent pictures in it, so the row kept
an address that was no mapping any more. The next compose of that window, with
no commit of its own to lend it again, read it and the compositor died of
SIGSEGV (the handler that maps zeros over a cut pool is SIGBUS's). Every
window went with it. Shown with a raw client and a headless compositor: three
pools, a 256 by 256 window shown from the middle one, the middle one grown
sixteen times, a second window opened over the first and closed; status 139.

**The fix.** After a successful `mremap`, every lent picture whose mapping was
the old address is moved by the same distance and its mapping set to the new
one.

**Tests that fail without the fix.** test/wayland_e2e.sh (lane `wayland`): "a
pool grown under a picture shown in place moves the picture with it, and the
compositor goes on". The scene's client was run by hand against a headless
compositor built from the parent tree (compositor dead, status 139) and from
the fix (alive, the client kept), with the pool-cut scene's neighbour still
refused as before. The lane itself was NOT RUN where this was written: it
needs libwayland's client and scanner, which were not there.

**Still open.** The card's address of a lent dma-buf is not a pool's and does
not come this way. Found with five other compositor findings the same day that
are not fixed yet (a desktop turned off for good by four quick compositor
ends, the X window manager keeping a row past its window's unmap, a lost flip
event stopping one screen, only `/dev/dri/card0` opened, a poll list two
entries short).

### MW-2026-193: the ARP conflict probe heard every interface until it was bound

| | |
|---|---|
| Status | Fixed, 2026-11-12, `8f6faa0` |
| Class | Reply accepted off the wrong link (identity: interface); datagram queue archaeology (attack queue 2) |
| Attacker | 3, a station on another link of a machine with two |
| Reachable | src/sh/net.c `net_packet_open`, read by `net_arp_conflict` before a lease is taken |

**What happened.** The probe's packet socket was made with the ARP protocol and
bound to the interface afterwards. A packet socket made with a protocol is
hooked to that protocol on every interface at once, and what queued before the
bind stays queued; the receive takes no source, so the interface was never
asked. An ARP for the offered address arriving on another link in that window
read as a conflict on this one: the client sent DHCPDECLINE for a good address,
held the link off ten seconds and took no lease, and the server marked the
address unusable. Repeated, the link never got an address. Shown on Linux 6.18
with two veth pairs: made with the protocol then bound, the socket returned a
frame from the other pair; made with protocol 0 and bound with the protocol, it
returned none. `dhcp_frames_open` already made its socket the second way.

**The fix.** `socket_new(AF_PACKET, SOCK_DGRAM | SOCK_CLOEXEC, 0)`; the bind,
which already carried the protocol and the index, names both together.

**Tests.** `storage_test_arp_probe` (test/checks.c) still passes; no row sends
ARP on a second link inside the window, which is a few system calls wide.

**Still open.** A station on the same link can still claim any offered address,
which is what an ARP probe is for.

### MW-2026-192: a certificate's SCTs were counted, not the logs that made them

| | |
|---|---|
| Status | Fixed, 2026-11-12, `433d50b` |
| Class | Policy count met by a duplicate (Certificate Transparency) |
| Attacker | A CA that mis-issues and chooses the certificate's contents; tight tier, or `security ct on` |
| Reachable | src/net/net.c `tls_ct_holds` |

**What happened.** A leaf of more than 180 days is asked for three SCTs from
logs of two operators, one of them a log still current. Every SCT that verified
was counted, with nothing remembering which log it was from, so a list of log
A's SCT, log B's and log B's again met three with two logs. The two-operator
rule held.

**The fix.** An SCT whose log has counted already is passed over.

**Tests that fail without the fix.** CHECK_net, beside "no more than sixteen
SCTs of a list are read": the fixture's three SCTs rebuilt hold, and two of
them with a copy of one do not ("sec: two logs' SCTs and a copy of one are not
three logs"). RED with the pass-over removed, GREEN with it.

**Still open.** Nothing in this count. CT is asked only at the tight tier.

### MW-2026-191: a name constraint spelled outside DER constrained nothing

| | |
|---|---|
| Status | Fixed, 2026-11-12, `e532a43` |
| Class | Parser differential: a constraint another validator enforces, accepted here and then never applied |
| Attacker | 3 or 4, serving a chain from a constrained CA key they hold, where the constraint's bytes are not one of the nine DER GeneralName tags (a CA that signs what a requester sent, or an owner-added anchor's PKI) |
| Reachable | src/net/net.c `tls_name_allowed`, from `tls_parse_extensions` and the path walk |

**What happened.** A subtree's base was entered under whatever tag it carried.
One that was not a GeneralName tag -- `[2]` constructed, a long-form tag, a
plain OCTET STRING -- parsed, and then matched no name's form, so it neither
permitted nor excluded anything: a CA held to `example.com` issued for
`evil.test`. Compared against OpenSSL 3.0.13 on the same bytes: OpenSSL reports
a permitted-subtree violation for the first two spellings and an invalid CA for
the third, an excluded subtree spelled the same way included. The subjectAltName
reader already held a name to the nine tags; this function did not.

**The fix.** The base's tag is one of `a0 81 82 a3 a4 a5 86 87 88`, or the
constraints are refused, which refuses the certificate that carries them.

**Tests that fail without the fix.** CHECK_net, the `tls_name_allowed` table:
four rows ("a dNSName base spelled constructed is refused", "a base under a
long-form tag is refused", "a base that is an OCTET STRING is refused", "an
excluded dNSName spelled constructed is refused"). RED with the allow-list
out, GREEN with it.

**Still open.** `tls_parse_cert` still takes a few signed-but-malformed fields
OpenSSL refuses (unique identifiers out of order or empty, the bodies of
otherName, directoryName and ediPartyName in a subjectAltName, an issuer or
subject that is not a Name inside). None changes a decision here; holding them
needs a run of the public-host corpus first.

### MW-2026-190: a pairing code stayed in the process list for the five minutes it was good

| | |
|---|---|
| Status | Fixed, 2026-11-12, `9956b4e` |
| Class | Secret in argv |
| Attacker | 1, a local user, below the locked tier (which hides other users' processes) |
| Reachable | src/waterlink/command.c `link_pair_there` |

**What happened.** `moonwater link NAME CODE` cleaned the code into its own
bytes and then waited up to five minutes with the argument as typed, readable
in `/proc/PID/cmdline`. While it waits this machine has a group of one open
under that code that gives every grant. A group's secret was already wiped from
the arguments for this reason; a code was not. The same commit makes `link
group leave NAME forget` refuse with a status when the machines could not be
locked or read, and has a client that follows a peer to a new address write the
machines only under their lock (it read and wrote without checking the lock, so
it could put back a grant a `link deny` took away in between).

**The fix.** `crypto_forget(typed, ...)` once the code is taken.

**Tests.** None runs here: the row needs another process to read the command
line during the wait. By reading only.

**Still open.** SECURITY.md already accepts the code in root's shell history.
The code is thirty bits and its key is derived with nothing but the waiting
machine's name as salt, so whoever records one greeting on the network can
work the code out offline (2^30 slow derivations) and ahead of time for a
known name; what that buys ends when the code is used or expires, which is why
MW-2026-185 mattered. A longer code or a PAKE is the fix, and is a design
change.

### MW-2026-189: a peer with files alone could read where every other machine is, and switch the link off

| | |
|---|---|
| Status | Fixed, 2026-11-12, `ae2cb3f` |
| Class | The link's own files outside the list that protects them |
| Attacker | A linked machine granted `files` and nothing else |
| Reachable | src/waterlink/service.c `link_path_is_own`, asked by push and pull |

**What happened.** `files` is every file root has but the link's own.
`/root/link.places` (the key and address of every machine heard), `/root/link`
(the switch), `/root/link.port` and `/root/link.transport` were not on the
list. Shown between two namespaces: `link pull b /root/link.places FILE`
succeeded for a peer with `files` alone. The same peer could write the places,
which say where this machine dials the others, or push `off` to the switch.

**The fix.** The four are on the list, protected by inode and by name as the
rest are.

**Tests that fail without the fix.** CHECK_waterlink_service `own_files` and
`missing_own_files`, whose lists now name the four (twenty rows more); the
link lane asks a pull of the places and a push to the switch.

**Still open.** `files` is root's files by design: a peer granted it can write
what root runs. The list keeps it from widening its own grants or taking the
key, not from being root.

### MW-2026-188: the mDNS reader was a copy of the listener, keys included, and an empty datagram ended it

| | |
|---|---|
| Status | Fixed, 2026-11-12, `7b97c3d` |
| Class | Containment: a confined parser holding what it is confined from; cheap input to a fork (attack queue 3) |
| Attacker | Any host on the link (the fork); anyone who finds a parser bug in the reader (the keys) |
| Reachable | src/waterlink/nearby.c `link_mdns_child`, `link_mdns_read_apart` |

**What happened.** The reader runs apart "because the listener is root and
keeps the link's key" (SECURITY.md). It is forked from the listener after the
key is loaded, so its memory held the link's private key, the cookies' secret,
every session's AES keys and frame buffers, every group's key and pre-shared
key, and the datagrams last opened; and the listener sends what the reader
calls the question, up to 259 bytes, back onto the network. A reader taken
over had the machine's identity to send. Separately, a UDP datagram of no
bytes to port 5353 was passed to the reader as a record of no bytes, which a
sequenced socket reads as its end: the reader exited and the next packet
forked and confined another, so each empty datagram cost the root listener a
fork. And a reader reaped by the listener's own wait was still sent SIGKILL by
number afterwards.

**The fix.** `link_secrets_forget` unmaps the sessions' frames and wipes the
listener's state in the child before it confines itself or reads; a packet
shorter than a DNS header is not sent to the reader; a reader that was waited
for is not signalled.

**Tests that fail without the fix.** CHECK_waterlink_service `mdns_apart`:
"a packet of no bytes, or of fewer than a header, is no reading and costs no
reader" and "a copy of the listener that has forgotten the link holds none of
it". RED with the length test out and with one wipe removed, GREEN as fixed.
`security_hygiene` holds the reader to forgetting, then confining, then
reading.

**Still open.** The audio modem's key is not wiped in the reader (modem.c was
out of this work's scope). The reader still names ports that become greeting
destinations, sixteen bits a greeting; it has nothing left worth sending.

### MW-2026-187: a member could be kept under a name another machine has

| | |
|---|---|
| Status | Fixed, 2026-11-12, `524e01c` |
| Class | Name collision in the machines file |
| Attacker | A holder of a group's secret |
| Reachable | src/waterlink/nearby.c `link_name_for`, from `link_pair_keep` |

**What happened.** A member whose name is taken gets the name with three to
six digits of its key. The walk looked up every name it made but the last, so
with the name and its three, four, five and six digit forms all taken, the
six digit one was handed out again. A member holding the secret greets under
five invented keys offering those names (it learns the victim's key prefix by
opening its greeting), and the victim's own first greeting is then kept under
a name another record has. `link allow NAME`, `link remove NAME` and `link
NAME` go by the first match, and a remove moves the last record into the hole.

**The fix.** `link_name_for` says whether the name it ends on is free, and a
greeting with no free name keeps nobody.

**Tests that fail without the fix.** CHECK_waterlink_service: "with every
suffix taken there is no name, where the last one made was given to a second
machine". RED with the answer forced true, GREEN as fixed.

**Still open.** One group's members can still fill all 64 places of the
machines file with invented keys, after which nothing pairs; a ceiling per
group is a decision about how large a group may be.

### MW-2026-186: `cancel` and `doctor` were verbs a machine could be called

| | |
|---|---|
| Status | Fixed, 2026-11-12, `88a2035` |
| Class | Verb/name namespace collision, MW-2026-041 again |
| Attacker | Operator confusion; a group member offering the name |
| Reachable | src/waterlink/service.c `link_words` |

**What happened.** `link cancel` and `link doctor` became verbs without
joining the words no machine may be called. `link add cancel KEY` was taken,
and a member greeting under either name was kept under it; `moonwater link
cancel`, meant as a terminal on that machine, then ended every wait for a
pairing code. The tree's own row for this, `names_and_words`, which loops
over the verbs, was red, in a check section that had stopped compiling
(the kit's switches, `b7d62e9`), so nothing reported it.

**The fix.** Both words in `link_words`.

**Tests that fail without the fix.** CHECK_waterlink_service
`names_and_words`: "and none of the verbs link has, port among them".

**Still open.** Nothing ties the dispatcher's table to `link_words` but that
row; it is the row that must run.

### MW-2026-185: a pairing code outlived a reboot by the uptime it was made at

| | |
|---|---|
| Status | Fixed, 2026-11-12, `f51b705` |
| Class | Expiry by a clock that restarts; stale authenticated state kept across a boot |
| Attacker | Anyone on the network who has or works out the code after an unclean reboot |
| Reachable | src/waterlink/nearby.c `link_group_spent`; src/waterlink/command.c `link_pair_waiting` and the status page |

**What happened.** A code's record says when it runs out in seconds since
boot, and is written to `/root/link.groups` with a sync. Nothing tied it to
the boot it was made in. A machine that lost power during `link pair` an hour
into a boot came back with a record that read as an hour from running out:
the listener, started by the switch the pairing had set, announced and swept
under it again, and whoever used the code was linked with every grant a code
gives. The five minutes the thirty-bit code relies on were gone. The status
page said the code had thousands of seconds left, and a new `link pair` was
refused as already waiting.

**The fix.** No code is given more than `LINK_PAIR_SECONDS`, so a record with
more than that left is spent, by the one rule the listener, the wait and the
status page ask; the listener drops it from the file at its next turn.

**Tests that fail without the fix.** CHECK_waterlink_service `pairing_codes`:
"a code from the boot before, with more time left than a code is given, lets
nobody in", with a neighbour that has exactly its five minutes and is open.
RED on the parent tree, GREEN after.

**Still open.** A code is live again if the new boot's uptime comes within
five minutes below the old record's time before the listener's first turn
drops it; the listener's turn is at most half a second after it starts.

### MW-2026-184: the monitor wrote an interface's name and the hostname to the terminal with their control bytes

| | |
|---|---|
| Status | Fixed 2026-11-09 (hardening: a control byte in either name is drawn as `?`, one for one, so the cell keeps its width) |
| Class | CWE-150 (an escape sequence from a name the kernel or a peer chose is not neutralised before the terminal), under CWE-20 (the name's bytes are not checked where they are drawn) |
| Attacker | whoever sets a network interface's name in the network namespace the monitor reads (it needs CAP_NET_ADMIN there), or whoever sets the hostname, which is root or a client that takes a name from a DHCP lease and writes it; no other input. The monitor reads the hostname from the kernel (`uname`), not from a file a user can write |
| Moonwater exposure window | from `ffbd8a95a` (2026-09-13, the commit that has these two writes in `src/sh/monitor.c`) to the fixing commit, about two months |
| Fixed by | the commit that adds this entry (`src/sh/monitor.c`, `monitor_shown`, used by `monitor_header` and `monitor_networks`) |
| Tests that fail without it | `CHECK_sensors`, four rows in `sensors_names` (`test/checks.c`): `an interface's escape bytes are not written`, `and an interface's control bytes are question marks`, `a hostname's escape bytes are not written`, `and a hostname's control bytes are question marks` |

**What it was.** `monitor_networks` drew each interface's name with `string_to_field_bulk` and `monitor_header` drew the
hostname with `writer_field_bulk`, both straight from the snapshot's bytes. A name that carried ESC, BEL or a C0 control
reached the terminal as it was: an operating-system command (OSC 52 sets the clipboard, OSC 0 the window title) or a cursor
move, written by a monitor that runs on a screen a person reads. The process list already spells its names through
`terminal_safe_field` (tools.c), and the differential asserts that it does (`monitor renders command names through the same
boundary`); the two cells this entry names were the ones left out.

**How it was reproduced.** `sh test/run sensors` on the box, with the four rows above and the monitor as it was before the
fix. Each row builds a snapshot whose interface is named `ESC ] 0 ; X BEL` (`\x1b]0;X\x07`) or passes that as the hostname,
then reads the terminal text the monitor writes:

```
sensors-x86_64 1216 of 1220
sensors-arm64  1216 of 1220
sensors-riscv64 1216 of 1220
               3648 of 3660
  FAIL an interface's escape bytes are not written: ...
  FAIL a hostname's escape bytes are not written: ...
```

Four rows on each of the three architectures, twelve of 3660. After the fix the same run is `3660 of 3660`.

**The fix.** `monitor_shown` copies a name into a terminated buffer and draws each byte below a space and DEL as `?`. A
name with only printable bytes is unchanged, so no good input moves, and the cell keeps its width (a spelled `\xNN` would
widen it and push the row's columns out of line).

**Still open.** The other escapers in the tree spell a control byte as `\xNN` (`writer_terminal_name`, `radio_display`, and
`terminal_safe_field` for process names). The monitor's two cells use `?` because they are fixed-width; a reviewer who wants
the spelled form in the monitor can change `monitor_shown` to `writer_hex_escaped` with the cell's width taken from the
spelled length.

### MW-2026-183: the logger's clock-sync check gave adjtimex a 104-byte buffer on 32-bit builds (stack out-of-bounds write)

| | |
|---|---|
| Status | Fixed 2026-11-09 |
| Class | Memory safety: stack out-of-bounds write (CWE-787) in `logger`, in a 32-bit build only |
| Attacker | a local account that runs `logger` with the RFC 5424 format (`-n`, or `-4`) on a 32-bit Linux build; the kernel writes the struct past the array |
| Moonwater exposure window | from `f763f40fa` (2026-09-09 08:53:48 +0200, `logger` reports the kernel's clock sync state) to the fixing commit (2026-11-09). No 32-bit build is shipped, so no shipped image had it |
| Fixed by | this entry's commit (`src/sh/tools.c`, `logger_clock_synced`) |

**What it was.** `logger_clock_synced` declared `positive words[26]` for the buffer adjtimex fills. On a 32-bit build `positive` is 32 bits, so the array was 104 bytes. A 32-bit kernel's `struct timex` is 128 bytes (208 on 64-bit, measured on the box), and adjtimex writes all of it even for a read-only call (modes 0). The write ran 24 bytes past the array on the stack.

**The fix.** The array is sized in bytes: 208, which is 26 words on 64-bit (unchanged) and 52 words on 32-bit. The word indices (maxerror 3, status 5, time 9 and 10) name the same kernel fields in both widths.

**Tests that fail without it.** No lane can run a 32-bit shell (the box has no 32-bit libc). The check is a compile-time size: `char buffer_holds_timex[(sizeof(positive[LOGGER_TIMEX_WORDS]) >= 128) ? 1 : -1]` with `positive` as a 32-bit unsigned int. Before the fix clang refuses it ("declared as an array with a negative size"); after, it compiles. The 128-byte figure is the 32-bit uapi layout worked out by hand, not measured.

**Still open.** Whether a 32-bit Linux build becomes a target; none has been built or run.

### MW-2026-182: the build tool's argument vectors were written past their 512 entries (a compile ran through sudo)

| | |
|---|---|
| Status | Fixed 2026-11-09 (memory safety: stack out-of-bounds write in the build tool; a flag list cut short is refused, not dropped) |
| Class | Memory safety: out-of-bounds write (CWE-787) on a stack array of 512 pointers; silent truncation of an argument list (CWE-754) |
| Attacker | local: whoever sets the build's environment or profile words (`SPARK_CPPFLAGS`, a profile's `program_flags`, the kernel profiles and `make_flags` on the command line). No network path. |
| Moonwater exposure window | from `a05c6d00b` (2026-09-09 16:03:20 +02:00, the spark packer: the link's eight words written after a split that may fill the vector) to the fixing commit |
| Fixed by | the commit that adds this entry (`src/build/build.c`) |
| Tests that fail without it | `HarnessBuildTools.test_spark_words_past_the_argument_vector_are_refused_before_compiling` in `test/differential.py` (harness `build_tools`): 505 words in `SPARK_CPPFLAGS` print no refusal and the spark compile starts |

**What it was.** `build_add_split` appends a list of words to a 512-entry vector and stops at `room - 1`, so a list of
500 or more words leaves the vector at 511 entries. Five callers then wrote more words, and a null, after it with no room
check: the spark link (eight words and the null, after `SPARK_CPPFLAGS`), the freestanding link (the entry word and
the null), the install command, the kernel's `make` flags (the `KCFLAGS` word and the null), and the boot command (the
emulator's device words). Those writes went past `words[511]`. Observed on the box with `BUILD_TRACE=1 ./build spark
programs/utilities out` and `SPARK_CPPFLAGS` of 505 words: the compile was started through `/usr/sbin/sudo`, with its
argument list cut at 512 entries; with 300 words the same command runs unprivileged with all 341 words. The launcher
takes the sudo path only when the command's `privileged` flag is set, and this command's flag is not set anywhere on
that path, so the write past the array must have changed a neighbouring field (not confirmed with a debugger). The list
the compiler got was then not the one the caller built.

**The fix.** Each caller that appends words after a split keeps the room those words need (`BUILD_ARGUMENT_ROOM - 8`
for the spark link, `- 1` for each freestanding split, `- 2` for the install and `make` lists, `- 32` and `- 28` for the
two boot splits, `- 2` for the arch-profile list), and `build_add_split` refuses a list it cannot place completely with
`build failed: too many words for one command` instead of cutting it short. The kernel profile list refuses more than
511 profiles the same way.

**Still open.** `build_words_of` stops silently when a list is longer than its 8 KiB text store (`BUILD_WORD_ROOM`),
so a `SPARK_CPPFLAGS` past 8 KiB still drops its tail without a message. The argument parser for `build_local` still
takes at most 511 profile names from the command line without a message. Whether the sudo spawn came from a corrupted
field of the command record (as the stack layout suggests) was not confirmed by a debugger.

### MW-2026-171: stat padded a directive's width to a gigabyte from a format of fifteen bytes

| | |
|---|---|
| Status | Fixed on main, 2026-11-09 (resource use from the format string: output size, no memory written) |
| Class | Unbounded resource use from input (CWE-400), and a width the reference refuses |
| Attacker | none outside the machine: the format is whatever the person or script running `stat -c` passes |
| Moonwater exposure window | from `ea2be8881` (2026-09-27, the stat format engine) to the fixing commit |
| Fixed by | the commit that adds this entry (`src/sh/file.c` `stat_digits`, `stat_spec_read`, `stat_out_text`, `stat_out_number`, `stat_out_epoch`) |
| Tests that fail without it | `files_stat_refused_widths` in `test/differential.py`: 0 of 5 before the fix, 5 of 5 after, against GNU stat |

**What it was.** `stat_digits` read a width or precision digit by digit and stopped multiplying once the value reached
100000000. So `%99999999999s` padded its field to 1000000002 bytes, and `%10000000000s` to 100000001 bytes, from a
format of fifteen bytes. GNU's stat hands the directive to printf, which refuses a width past INT_MAX, so GNU prints
nothing for that directive (`a%99999999999sb` gives `ab`). The same cap padded the epoch fields (`%99999999999.9X`)
to about a gigabyte, where GNU clamps their width and precision at INT_MAX.

**The fix.** `stat_digits` reads exactly up to INT_MAX and saturates one past it. A number or text directive whose
width or precision is past INT_MAX prints nothing (`stat_spec.refused`). The epoch fields clamp their width and
precision to INT_MAX, as GNU does. No output changes for any width or precision up to INT_MAX that was exact before.

**Tests that fail without it.** `files_stat_refused_widths` in `test/differential.py` (run by the `files` lane):
five formats, each read to one megabyte at most, compared with the reference's stdout, stderr and status.

**Still open.** The epoch fields with a width or precision of INT_MAX still write two gigabytes, as GNU does. The
`ls -l --time-style=+%99999999999` directive writes 2147483675 bytes for one file, where GNU's ls writes 38. Its
formatter is `date_shape` in `src/sh/file.c` at line 51019, past the range this entry changes, and it was not changed here.

### MW-2026-181: the machine named to build on could be an ssh option (argument injection, a command run on the builder's own machine)

| | |
|---|---|
| Status | Fixed 2026-11-09 |
| Class | CWE-88 argument injection into ssh and rsync, ending in CWE-78 command execution through `-oProxyCommand=` |
| Upstream | OpenSSH 10.6 (2026-10-06) refuses command-line user names holding `$` or a backslash, because untrusted input reached ProxyCommand or Match exec as shell injection; 10.3 (2026-04-02) fixed the same door for `%u` in Match exec. The shape here is the destination word itself, which ssh also reads as an option when it begins with a dash. |
| Attacker | Whoever sets the build host without being the person running the build: `MOONWATER_BUILD_HOST` or `--host` from a CI job, a wrapper script or an environment a pull request controls. A person typing it on their own command line crosses nothing. |
| Moonwater exposure window | `--host` in `build.sh` from `232195192` (2026-08-25 23:15:05 +02:00); in the C tool from `ef53b00c6` (2026-09-09 16:16:16 +02:00); `test/onbox` (reads `MOONWATER_BUILD_HOST` too); to the fixing commit |
| Fixed by | the commit that adds this entry (`git log -S 'MW-2026-181' -- incident_response.md`); `build.sh`, `src/build/build.c` `build_host_valid`, `test/onbox` |

**What it was.** The build host reaches `ssh` as its destination word (`ssh -n -o BatchMode=yes -o ConnectTimeout=20 HOST uname -m`, `... HOST true`, the copy and the build) and `rsync` as `HOST:path`, from `build.sh` (the Mac's own code), from `src/build/build.c` (`build_remote`, `build_remote_fetch`) and from `test/onbox`, with no check and no `--`. `ssh` reads a word that begins with a dash as an option, so `--host '-oProxyCommand=touch MARKER'` ran the command on the machine doing the build before any connection was made; `MOONWATER_BUILD_HOST` took the same value. Shown with a copy of `build.sh` on a box, its marker file made.

**The fix.** A host that begins with a dash, or holds a blank or a control byte (a newline included), is refused before either tool starts: `case` in `build.sh` and `test/onbox`, `build_host_valid` in `build.c`, saying "not a machine to build on". `user@host`, a fully qualified name, an alias from `~/.ssh/config` and `ssh://` spellings are untouched.

**Tests that fail without it.** `python3 test/differential.py --harness build_tools` (the lane that runs it already existed): `test_a_build_host_that_is_an_option_is_refused_before_ssh_runs` gives `--host HOST`, `--host=HOST` and `MOONWATER_BUILD_HOST` six hostile names (an `-oProxyCommand=`, `-p2222`, a lone dash, a blank, a newline, a tab) on two routes, the C tool and `build.sh` as the Mac runs it (the test names the machine Darwin), with `ssh` and `rsync` replaced by stubs that note a call: every row must be refused with the message and with no stub called and no marker made, and an ordinary name must still reach `ssh` on both routes. `test_onbox_refuses_a_host_that_is_an_option` does the same for `test/onbox`. On the parent both are red (the tool answers "Checking -oProxyCommand=...", "cannot reach" from the stub; onbox exits 0 and calls the stubs); with the fix 18 of 18 pass. The parent `build.sh` beside the fixed tool is red on the Mac route alone.

**Still open.** Nothing passes `--` before the destination as a second guard; the check above is the only one.

### MW-2026-180: grep -r read through a link swapped in after its walk had listed the name (symlink following, race)

| | |
|---|---|
| Status | Fixed 2026-11-09 |
| Class | CWE-59 and CWE-367: a time-of-check to time-of-use race that follows a symlink; information disclosure of any file the grep can read |
| Upstream | The same shape as GNU sed `-i --follow-symlinks` (CVE-2026-5958, published 2026-04-20; fixed in sed 4.10): a name is checked, then opened by name. GNU grep -r is not affected: 0 of 20 rounds of the race below read through a link. |
| Attacker | A writer of a tree that a more privileged user searches with `grep -r` (a shared directory, a spool, a checkout): the attacker needs to see the output, and to win a race that the repro wins in 10 of 12 rounds |
| Moonwater exposure window | the recursive walk by name from `e6086e321` (2026-08-28 11:56:16 +02:00); the parallel walk that the repro measures from `ed4ed2dd5` (2026-09-15 09:12:27 +02:00); to the fixing commit |
| Fixed by | the commit that adds this entry (`git log -S 'MW-2026-180' -- incident_response.md`); `src/sh/text.c` `grep_open`, `grep_tree`, `grep_tree_leaf` |

**What it was.** `grep -r` lists a directory with getdents, decides from each entry's type whether it is a file or a directory, and opens it later by name. `-r` follows no link below the directory it is given (only `-R` does), and the listing skipped a link, but the opens did not refuse one: the pool opened a child directory, and a leaf opened a file, with no `O_NOFOLLOW`; and every file the walk handed back to the line loop (`-C`, `-o`, `--color`, a file the leaf could not read whole) was opened by its full path, which follows a link at every step. A name exchanged for a link to a file outside the tree between the listing and the open was read through, and its lines were printed with the tree's own name. Every other tree walker (find, du, chmod, chown, cp, rm) already passed `O_NOFOLLOW`; grep passed 0.

**The fix.** With `-r`, the pool opens child directories with `O_NOFOLLOW` (the `open_flags` argument of `parallel_tree`, as find passes it) and a leaf opens its files with `O_NOFOLLOW`. A file handed back to the line loop is opened by `grep_open` with openat2 beneath the walk's root descriptor, resolved with `RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS | RESOLVE_NO_MAGICLINKS`, so a link at any step is an error (the kernel's `EAGAIN` for a rename that raced it is retried). A name given on the command line, a link given as the root, and everything under `-R` are followed as before.

**Tests that fail without it.** `python3 test/differential.py --harness grep_tree_race --binary ours=PATH` (the text lane runs it): a forked child exchanges, as fast as it can, 4 directories with links to a directory outside, 4 nested pairs and 24 files with links to a file outside, while grep -r runs in four shapes (the parallel walk, and `-C1`, `-o`, `--color=always`, which hand every file to the line loop), 12 rounds each. On the parent the four race rows are red: 10, 11, 12 and 12 of 12 rounds printed the outside marker (7 of 11 rows pass). With the fix all 11 rows pass, and the controls that nothing racing is searched exactly as before pass in both: every file of the tree is found, `-r` does not enter a link, `-R` does, and a link named as the root is followed. Three one-line mutants each turn a row red: no `O_NOFOLLOW` on the leaf's open (1 row), the deferred open not beneath the root (4 rows), no `open_flags` on the pool (1 row).

**Still open.** `-R` follows links by definition and is raced the way GNU's is. A kernel without openat2 (before 5.6) is given a component walk by no-follow descriptors in its place (`system_open_parent_nofollow`, as tar uses); it was exercised by a scratch build in which openat2 answered `ENOSYS`, which passes the same rows, and no lane builds it.

### MW-2026-170: a present record's screen frames were written world-readable (0644) into a directory any account can list

| | |
|---|---|
| Status | Fixed 2026-11-09 |
| Class | Permissions on a file created (CWE-732), and information in a file a user may read (CWE-200): screen contents |
| Attacker | any local account, while a recording runs: `moonwater canvas record SECONDS` (root's request) writes up to eight frames of each class, of the whole screen |
| Moonwater exposure window | from `75657e50e` (2026-11-04 21:57:44 +01:00, the frames of a recording and their writer) to the fixing commit (2026-11-09) |
| Fixed by | this entry's commit, the one whose subject begins "canvas: the present record's frames are the owner's alone" (`src/canvas/record.h` `compositor_record_write_ppm`) |

**What it was.** `compositor_record_write_ppm` created each frame of a recording, `frame-SEQ-CLASS.ppm` (and the `tear-before` and `tear-after` neighbours), with mode 0644 under `/run/moonwater/record`. The frame is the scanout's pixels at the present: whatever was on the screen, a password typed in a window or a document. The directory is made 0755 by the compositor (root), so any local account could list it and read the frames.

**Reachability.** A recording is asked for by root only (`host_canvas_record` in `src/sh/host.c` writes the request as root). The frames are written while it runs, for as long as the recording lasts, and they are not removed afterwards.

**The fix.** The frame files are created 0600. The report and the state stay 0644: they say only counts, and `moonwater canvas record report` reads the report as the person who asks.

**Tests that fail without it.** `CHECK_terminal` `record: a frame file is 0600, the screen's pixels are the owner's alone` (in `record_rows`): it is checked where `/run/moonwater/record` can be written. The lane's user cannot write there, so the row says so and is not counted; run in a private mount namespace (`unshare -rm`, with a tmpfs over `/run`) the row fails on the old `record.h` (`FAIL record: a frame file is 0600`) and passes on the new one.

**Still open.** The directory stays 0755, so the names of the frames (the sequence and the class) are listed by any account. The frames already written by an earlier compositor keep their mode, since an existing file keeps its mode when it is truncated.

### MW-2026-169: a present record's frame copy ran past its block when the screen changed size during a recording (out-of-bounds write in the root compositor)

| | |
|---|---|
| Status | Fixed 2026-11-09 |
| Class | Out-of-bounds write in the root compositor (CWE-787): a block made for one screen size, written at another |
| Attacker | none on the machine: the trigger is a change of screen size while `moonwater canvas record` runs (a screen connected or taken away, or the arrangement moving the space); the program is root's compositor |
| Moonwater exposure window | from `75657e50e` (2026-11-04 21:57:44 +01:00, the present record's classified frames and their block) to the fixing commit (2026-11-09) |
| Fixed by | this entry's commit, the one whose subject begins "canvas: the present record's block is made again" (`src/canvas/record.h` `compositor_record_capture`) |

**What it was.** `compositor_record_alloc` makes the record's block once, at the first frame of a recording, for the screen's size then: three frames and a quarter-size ring. It returns early while the block exists. `compositor_record_capture` copies each frame at the size the compositor has now (`compositor.width` and `height`, which the layout sets at the scanout's change), so once the screen was larger than the block's size, a frame ran past the block's three frames into the ring and, for a screen several times larger, past the end of the mapping (a SIGSEGV in the root compositor). The block was freed only when the recording ended.

**Reachability.** The layout changes the size on a screen change (a display connected or disconnected, the arrangement, a mode change). A recording is started by root (`moonwater canvas record`), so the write is reached by the machine's own screen change during a recording, not by a program.

**The fix.** A frame whose size differs from the one the block was made for frees the block, and the recording's frames start over at the new size; the next frame makes the block for it.

**Tests that fail without it.** `CHECK_terminal` `record: a frame of a screen that changed size is copied into a block made for that size` (in `record_rows`, called from the terminal check's main). With the old `record.h` it fails, and with it the terminal check's later rows (the glyph and touch rows, which read the state the failing row leaves) fail as well: 5 failures against 0.

**Still open.** The frames of a recording before and after a size change are not compared with each other (by design: they are different screens). `compositor_record_classify` uses the block's size, which is the frame's size now.

### MW-2026-166: a window's language word, which every program may write, was made into a file path without a check

| | |
|---|---|
| Status | Fixed 2026-11-09 (hardening: the path is checked where it is made; one file is the most it could name) |
| Class | CWE-22 (a path from shared state that is not checked: `..` and `/` in the code's bytes) and CWE-20 (the language word is not validated where the kit reads it) |
| Attacker | a program that maps the compositor's window table (every window program maps it read-write, `windows_take` in `src/canvas/window.c`, and its comment says a peer may write any of it); no other input |
| Moonwater exposure window | from `0e411f857` (2026-11-03 17:51:23 +01:00, the language table: `ui_kit_language_take` reads `table->language` and `language_take` makes a path from its bytes) to the fixing commit, about 6 days |
| Fixed by | the commit that adds this entry (`src/canvas/ui/ui.c` `language_take`, with `language_code_ok`) |
| Tests that fail without it | `CHECK_terminal`, `language: a table word that is no code (bytes that would make a path) is English, and no file is named by it` (`test/checks.c`, the language block) |

**What it was.** The compositor writes a language code into the table only after it passes `windows_language_code` (two or
three lower-case letters). The kit's readers take the word from the table where it sits (`ui_kit_language_take`) and
`language_take` packed its low bytes into a path: `/usr/share/moonwater/language/` followed by the code's bytes and
`.txt`. A word whose bytes are `..` and `/` made `/usr/share/moonwater/language/../.txt`, which is the file
`/usr/share/moonwater/.txt`, and the file was read and parsed as a language if it existed.

**How it was exposed.** Only the one name above: three bytes is the most the word carries, so `..` and `/` are the most
a path can climb, and every other name the word could make ends in `.txt` inside the language directory. Nothing was
written, no other file was opened, and the file's lines are used only as keyed words of the kit's text. The fix refuses
any word that is not two or three lower-case letters (English, as the table's zero is), so no path is made of it.

**The fix.** `language_code_ok` (ui/ui.c) answers whether the word is that shape, and `language_take` takes English for
a word that is not. A valid code is unchanged, and so is the compositor's own path.

**Tests that fail without it.** `CHECK_terminal`, `language: a table word that is no code (bytes that would make a path)
is English, and no file is named by it`: the table's word is set to `..` and `/`, the kit takes it, and the code is left as
the word (`language.code` is not 0). Run on the box (gcc, `CHECK_terminal` built from this tree and from a copy with the
guard removed): without the fix 4139 checks, 1 failure (this row); with it, 4139 checks, 0 failures.

**Still open.** Nothing known. The table's word is still written by any window program; the kit no longer makes a path of a
word that is not a code, which is the only use of it.

### MW-2026-166: a printf width or integer precision made awk write as many bytes as the number said

| | |
|---|---|
| Status | Fixed 2026-11-09 |
| Class | Unbounded resource use from input (CWE-400): the padding a conversion wrote had no bound, so the output was as large as the width or precision the format or the input gave |
| Attacker | a program's input: a record used as a printf format (`printf $0`), or a width or precision taken from a field or argument; or whoever writes the program text |
| Reachable | src/sh/awk.c, `awk_sprintf`, where the padding and the zero fill of a conversion are written |
| Exposure window | from 4615b6f2f (2026-08-28, the commit that first carried the printf conversions) to the fix |
| Fixed by | the commit with the subject "awk: a printf width or integer precision past 64 MiB is refused" |

**What happened.** `awk_sprintf` computed the padding of a conversion as the
width less the length of the text, and the zero fill of an integer as its
precision less its digits, and wrote both with `awk_builder_fill`. Nothing
bounded either number. `BEGIN { printf "%-*d|\n", 300000000, 1 }` wrote 300
MB of output (the unfixed binary, 2026-11-09, `printf ... | wc -c` gave
300000002), and a precision of 67108867 wrote 67 MB of zeros. The reference
gawk writes the same bytes, so the output is not the defect; the defect is that
one format string or one record chooses how much memory and output the process
gives.

**Fix.** A conversion whose padding or zero fill is more than `AWK_PAD_MAX`
(2^26 bytes, 64 MiB, the same bound the places of a `%f` already have) is
refused before any byte is written: `out of memory`, status 2. Every width or
precision that writes at most 64 MiB is written as before. The bound is ours:
gawk has none.

**Regression check.** `awk_caps` in `test/differential.py` (the awk lane,
`AWK_CHECKS`): `printf "%-*d|\n", 67108866, 1` and `printf "%.67108867d|\n", 1`
must be refused with status 2 and `out of memory`, and `printf "%5d|..."` must
still print what it printed. Before the fix the two refused cases exit 0 with
67 MB out; after it they exit 2.

### MW-2026-167: an NF or field assignment made awk hold as many fields as the number said

| | |
|---|---|
| Status | Fixed 2026-11-09 |
| Class | Unbounded resource use from input (CWE-400): an assignment to NF or to a field past the end grew the field table to the index given, with no bound |
| Attacker | a program's input: a field number taken from a record (`$$1 = "x"`), or the number assigned to NF; or whoever writes the program text |
| Reachable | src/sh/awk.c, `awk_nf_written` and `awk_field_grow`, reached from every assignment to NF or to a field beyond NF |
| Exposure window | from 4615b6f2f (2026-08-28, the commit that first carried the field assignments) to the fix |
| Fixed by | the commit with the subject "awk: an assignment to NF or to a field past 2^21 fields is refused" |

**What happened.** `awk_nf_written(want)` and `awk_field_grow(want)` reserved
`want + 1` field slots of 32 bytes each and then wrote each slot. `want` is
the index as awk reads it, clamped to the 32-bit range, so `NF = 2147483647`
asked for 64 GB of slots, and the loops that follow (`for (b32 i = want + 1;
...)`) add one to a 32-bit value that is already the largest. Measured on the
unfixed binary under a 4 GB address-space limit: `BEGIN { NF = 100000000 }`
took 3.2 GB of slots and succeeded in 4 seconds, and `BEGIN { $100000000 = "x" }`
did the same; gawk fails both at that limit. Without the limit the same
assignment has no bound but the machine's memory.

**Fix.** An assignment that makes more than `AWK_FIELDS_MAX` fields (2^21, 64
MiB of slots) is refused, `out of memory`, status 2, before anything is
reserved. Splitting a record is not affected: a record's own fields are bounded
by its length, and they are counted by the splitter, not by these two functions.

**Regression check.** `awk_caps` in `test/differential.py`: `NF = 2097153`,
`$2097153 = "x"` must be refused with status 2 and `out of memory`;
`NF = 2097152` and `$2097152 = "x"` must print 2097152. Before the fix the
refused cases print the number and exit 0 (measured on the unfixed binary:
`NF = 2097153` printed 2097153 and exited 0); after the fix they exit 2.

**Still open.** Nothing in this entry changes gawk's answer for field numbers
between 2^21 and 2^31, which gawk writes. That is a deliberate bound, and the
number can be raised with `AWK_FIELDS_MAX` if a program needs more.

### MW-2026-168: grep -R dropped a tree entry it could not look at, with no message, and exited 0

| | |
|---|---|
| Status | Fixed on main, 2026-11-09 |
| Class | Unchecked error (CWE-754): a failed lookup of a tree entry was taken for "not there", so the walk went on without a word and the run ended with status 0 over entries it never read |
| Attacker | none needed: a dangling symbolic link in a tree that someone searches with `grep -R` |
| Reachable | src/sh/text.c `grep_tree_enter`, where `grep_entry_kind` returns 0 for an entry it cannot stat (a link under -R whose target is missing) and the entry was skipped with `continue` |
| Exposure window | the `continue` is in the parent of d36009218 (2026-09-30, retire grep_walk), where the same skip sits in the walk's own stat block; the first commit that wrote it was not traced |
| Fixed by | the commit that carries this entry |

**What happened.** `grep -R` classifies an entry by stat when the directory
gives no type, and for a symbolic link it follows the link (only `-R` does).
A link whose target does not exist fails that stat. `grep_entry_kind` answered
0 and the walk dropped the entry with no diagnostic, and the search went on to
its end with status 0. GNU grep names the entry, says "No such file or
directory" and exits 2.

Measured on the box before the fix, with `grep` built with the undefined-
behaviour traps:

    grep -R needle d      stdout d/a:needle; stderr none; status 0
    GNU grep -R needle d  stdout d/a:needle; stderr "grep: d/dang: No such file or directory"; status 2

The fix reads the entry as a regular file when it cannot be classified, so the
open that follows says why, through the same path an operand takes. A link
that is not dangling, a file that cannot be read, and -r (which does not follow
links) keep the answers they had.

**Regression check.** `test/differential.py`, `_TEXT_GREP_LINK_EXTRA`: nine
spellings over the `text_links` fixture (the text set with `tree/gone.txt`, a
dangling link), `-R` with -c, -l, -L, -q, -h, -s and plain, and `-r`. Before the
fix the candidate failed three of them: the plain spelling and -s with status
0 against GNU's 2, and the plain and -q spellings with no stderr line; after it
the grep matrix passes in full.

### MW-2026-165: a touch's handles drew past the terminal's window picture (out-of-bounds write in the terminal)

| | |
|---|---|
| Status | Fixed 2026-11-04 |
| Class | Memory safety: out-of-bounds write (the overlay's knobs and the actions bar written up to pad_y rows past the picture) |
| Attacker | none outside the machine: the trigger is the user's own touch selection (a long press on a word, then the handles drawn on a line near the bottom of the window); the program in the terminal is the one that is written past |
| Moonwater exposure window | from `6987a6d65` (2026-11-04 13:32:22 +01:00, the terminal's touch selection with handles and the bar) to the fixing commit |
| Fixed by | `4b1a2879e` (`src/canvas/ui/terminal.c` `terminal_overlay`) |

**What it was.** The terminal's overlay (the handles and the actions bar) is drawn by the kit into the window's picture, through a kit whose origin is the grid's: `pad` columns in and `pad_y` rows down from the window's corner. The kit was given the window's whole width and height, so `ui_fill` clipped to a picture `pad_y` rows taller than the real one. A knob hung 2 * 6 px below a line on the last row (the handle's reach), past the paper that is `pad_y` rows high (6 px at a text of 19 px cells), was written into the `pad_y` rows after the picture. A guard row that draws a selection on the bottom line into a picture with sentinel words after it found 93 words written past the end.

**The fix.** The overlay's kit is clipped to the window less the paper: width `terminal.width - pad`, height and bottom `terminal.height - pad_y`, so no write leaves the picture. A knob or the bar that cannot fit in the paper is cut at the paper's edge.

**Tests that fail without it.** `CHECK_terminal` `terminal: a handle on the last line draws nothing past the end of the picture` (in the touch long press block of `check_pointer`): the selection is put on the cursor's row of a full screen, the window's geometry is that of a 19 px text (pad_y 6), and 16 rows of sentinels follow the picture. Without the fix the row fails (93 words written past the picture, gcc and clang); with it, nothing is written. The mutant `terminal overlay's kit is the whole window` in `test/ui_mutations.py` is red on that check.

**Still open.** Whether the words past the picture belong to another buffer of the terminal process (the picture is the compositor's window buffer, and the bytes after it were not inspected); the guest run of the handles is pending.

### MW-2026-164: a touch long press on a terminal word faulted the terminal (NULL face in the actions bar's labels)

| | |
|---|---|
| Status | Fixed 2026-11-04 |
| Class | Denial of service: NULL pointer dereference in the terminal process (`font_find` reads field 0x6c of a NULL face) |
| Attacker | none outside the machine: the trigger is the user's own touch long press on a word of the terminal, after which the actions bar is drawn about 200 ms later |
| Moonwater exposure window | from `6987a6d65` (2026-11-04 13:32:22 +01:00, the terminal's touch selection with handles and the bar) to the fixing commit |
| Fixed by | `cbadf48c8` (`src/canvas/ui/terminal.c` `terminal_fonts`) |

**What it was.** The actions bar's labels are measured and drawn by the kit's text code with the kit's faces (`ui->regular`, `ui->bold`). The terminal's kit (`terminal.ui`) gets its engine from `ui_engine_open_sized` and was never given a regular or bold face: the grid draws through the terminal's own faces, and nothing set the kit's. So the first label measured passed `font_find` a NULL face, which faulted (`mov 0x6c(%rdi)`), and the terminal process ended. The window froze with no selection and no bar. The guest's kernel log showed `terminal[151]: segfault at 6c ... in shell` at the time of the long press.

**The fix.** `terminal_fonts` sets `terminal.ui.regular` to the grid's plain face and `terminal.ui.bold` to its first bold face (or the plain one).

**Tests that fail without it.** `CHECK_terminal` `touch: the terminal's kit has the faces its own text is drawn with (the bar's labels)`, and the bar row `touch: the actions bar is drawn over the selection, its labels in the terminal's faces`. Without the fix the first reports FAIL and the second faults: a gdb backtrace on the box is `font_find` from `font_extent` from `ui_kit_measure` from the overlay's draw of the bar. The mutant `terminal kit has no faces (the bar's labels fault)` in `test/ui_mutations.py` is red.

**Still open.** The guest run of the long press with the fix (screenshot of the handles and the bar) is pending.

### MW-2026-129: a window's door, its wake, the clipboard's door or keys.fire held by its pipe's lock froze the compositor

| | |
|---|---|
| Status | Fixed 2026-11-04 |
| Class | Denial of service: an uninterruptible wait of the root compositor's only loop on a lock another process holds |
| Attacker | a window's program, or whatever holds an end of one of the compositor's FIFOs (root today: they are 0600, MW-2026-020); the machine script for keys.fire |
| Moonwater exposure window | from `c793b422` (2026-10-11 19:16 +02:00, the compositor and its doors) to the fixing commit |
| Fixed by | `7aa4762fe` (`src/canvas/compositor.c` `compositor_doors`) |

**What it was.** Every read, write and open of a pipe takes the pipe's lock first, whatever O_NONBLOCK says, and poll takes
none (the Wayland shim's clipboard had the same fault, MW-2026-113). A process with an end of a FIFO can keep that lock: a
splice into the pipe from a socket that has nothing to say holds it while it waits, and one out of it into a socket that
is full does too, and no signal frees the one that waits for it. The compositor's loop drained a window's door when it was
knocked on, opened the door again when it closed, wrote a byte to a window's wake whenever the window had news, drained
the clipboard's door, and opened and wrote keys.fire for a chord: a program holding its own door's or wake's lock (or the
script holding keys.fire's) stopped every frame, the pointer and the keys for as long as it liked.

**The fix.** No read, write or open of those FIFOs is made on the loop. Each row has a thread (and the clipboard's door and
keys.fire one between them) that drains its door, opens it again when it closes and writes its wake; the loop polls the
doors itself (poll takes no lock), takes what a knock says from the table at once, does not poll a door its thread has,
and hears through an eventfd when the thread is done: the row is read again then (a knock that came before the drain is
taken) and a row whose door closed is let go once its new door is open, so a program that takes the row finds one. A
chord's line goes into a ring the thread says to keys.fire. A held lock now holds that row's thread alone.

**Cost.** A program's wake is one thread hop later: from `compositor_knock` to the program's ppoll returning, 2.35 us at the
median and 5 to 6 us at p99 on the loop, against 4.5 to 4.6 us and 10 to 11 us through the row's thread (the box, two
pinned cores of CCD0, 20,000 wakes each, twice). A knock reaches the loop as before. 33 threads more, idle in ppoll.

**Tests that fail without it.** `CHECK_terminal` `check_compositor_doors_held`: with a door's and a wake's locks held by
splices from idle sockets, the loop's knock, its wake and a close of the door return at once (in a child the check waits
three seconds for). With the threads asked nothing (every drain and write on the loop, as before) the child is still in the
door's read after three seconds and is killed (1 failure, gcc). A headless compositor with the threads, run as root of a
user namespace, showed forty windows opened and closed in turn (rows let go and taken again through the threads' reopen),
eight at once, and a window after them all, and lived.

**Still open.** The wake's hop could be taken off a window's own path only with a wake that is no pipe (an eventfd passed to
the program), a change of the window protocol.

### MW-2026-128: a headless compositor's window table could be truncated under it

| | |
|---|---|
| Status | Fixed 2026-11-04 (hardening: root-only, a headless compositor) |
| Class | Denial of service: SIGBUS in the root compositor from a file truncated under its mapping |
| Attacker | whatever can write the table (root today, MW-2026-050) |
| Moonwater exposure window | from `0b5d97442` (2026-10-14 13:51 +02:00, the memfd for a compositor with a card) to the fixing commit |
| Fixed by | `4b64825fa` (`src/canvas/compositor.c` `compositor_table`) |

**What it was.** A compositor with a card keeps its window table in a memfd sealed against shrinking and growing, linked at
`/run/moonwater/windows`. A headless one (`-H`, a test's) kept it in a plain file there, which anything that can open it
for writing can truncate: the compositor's next read of a page past the new end is SIGBUS, and it ends.

**The fix.** The table is the sealed memfd whether there is a card or not; the plain file is left for when there is no
memfd. What a card does with the memfd (udmabuf, handing it to `/dev/spark` for programs) is still only with a card.

**Tests that fail without it.** `CHECK_terminal` `check_compositor_table_sealed`: in a child that is root of a user
namespace with a `/run` of its own, the table made as `compositor_table` makes it with no card is cut through its path
and read; the seal refuses the cut and the read is answered. With the plain file the child is ended by SIGBUS (1 failure,
gcc). Where no user namespace can be made the row says NOT RUN.

**Still open.** Nothing.

### MW-2026-127: a window could make itself a popup of the focused window for the clipboard

| | |
|---|---|
| Status | Fixed 2026-11-04 (hardening: every table writer is root today, MW-2026-050) |
| Class | Authorization decided from a field the requester writes (CWE-639 class): the clipboard's owner of a popup |
| Attacker | a window's program; reachable by a non-root program only if the table is ever opened to one |
| Moonwater exposure window | from `76914efe` (2026-10-30 16:03 +01:00, the clipboard) to the fixing commit |
| Fixed by | `f7890bb92` (`src/canvas/compositor.c` `compositor_clip_root`) |

**What it was.** A paste is answered READY only to the window with the keys, or to a popup of it, after a press of the
person's on that row. Which window a popup belongs to was read from the row's `popup_parent` in the table, which its program
writes at any time; the compositor's own record of a popup's window (`compositor_popup_parent`) is taken once, with the
first picture. A window that wrote the focused window's row there after it showed was taken for that window's popup: a
press on it (which does not give it the keys) let it paste what the person copied in the focused window.

**The fix.** `compositor_clip_root` walks the compositor's own record (`compositor_popup_root`), which the Wayland shim's
paste uses too; a real popup's answer is the same.

**Tests that fail without it.** `CHECK_text_engine` section `clipboard`: a window that writes the focused window as its
popup parent, and is none, is refused a paste after its own press. With the old walk it is READY (1 failure, gcc).

**Still open.** Nothing in the clipboard's rules; the shared table's other per-row trust is the design (MW-2026-050).

### MW-2026-126: the compositor relied on the Wayland shim to ignore SIGPIPE

| | |
|---|---|
| Status | Fixed 2026-11-04 (hardening: a build without the Wayland shim) |
| Class | Denial of service: the root compositor ended by a signal its own writes raise |
| Attacker | none outside root: the machine script closing keys.fire between the compositor's open and write, or the sound server going while a volume is told |
| Moonwater exposure window | for a build with `CONFIG_MOONWATER_WAYLAND=n`, from `c793b422` (2026-10-11 19:16 +02:00) to the fixing commit; a default build ignored it from `compositor_wl_start` |
| Fixed by | `beb66f7f4` (`src/canvas/compositor.c` `compositor_pipe_ignore`) |

**What it was.** A write to a pipe or a socket whose reader has gone raises SIGPIPE, which ends a process that does not
ignore it. The compositor writes chords into keys.fire, which it opens only while the script reads it (the script can close
it between the open and the write), and volumes into the sound server's socket. Only the Wayland shim ignored SIGPIPE, when
it started; the audio control client sends with MSG_NOSIGNAL, keys.fire's write did not.

**The fix.** `compositor_signals`, where the compositor sets its signals up, ignores SIGPIPE itself.

**Tests that fail without it.** `CHECK_terminal` `check_compositor_pipe_ignored`: a child that writes to a pipe with no
reader after `compositor_pipe_ignore` is answered EPIPE and lives. With the line out it is ended by SIGPIPE (1 failure, gcc).

**Still open.** Nothing.

### MW-2026-125: the compositor's reads of /root followed links and waited on FIFOs

| | |
|---|---|
| Status | Fixed 2026-11-04 (hardening: root-only) |
| Class | Link following and a blocking open in a root process (CWE-59, CWE-833 class) |
| Attacker | root, or whatever can write /root and /run/moonwater (nothing else can) |
| Moonwater exposure window | from `c793b422` (2026-10-11 19:16 +02:00, the compositor) to the fixing commit |
| Fixed by | `86b44c0b3` (`src/canvas/compositor.c` `COMPOSITOR_SETTING_OPEN`, `compositor_script_say`) |

**What it was.** The compositor reads its settings from files of /root (`compositor_word`, `compositor_text`, the
keyboard's layout), the keys list and the sound server's page from /run, and writes chords into the machine script's FIFO
`/run/moonwater/keys.fire`. Every one was opened through a link, and the reads with a blocking open: a FIFO with no writer
put in a setting's place held the compositor in the open for ever (no frame, no input), and a link in keys.fire's place had
the chord written into whatever file it named.

**The fix.** Those reads are opened `O_NOFOLLOW | O_NONBLOCK` (`COMPOSITOR_SETTING_OPEN`): a link or a FIFO is no file
there, and is read as nothing. keys.fire is opened `O_NOFOLLOW` beside the `O_NONBLOCK` it had. The files the compositor
writes (places, the volume) were already `O_NOFOLLOW` and renamed into place.

**Tests that fail without it.** `CHECK_terminal` `check_compositor_setting_opens`: a link in a setting's place is not read
through (as a word or a file's text), a FIFO in its place is read at once as nothing (in a child the check waits two seconds
for), and a link in keys.fire's place is not written through. Without `O_NOFOLLOW` two rows are red, without `O_NONBLOCK`
one (gcc).

**Still open.** The fonts the compositor maps (`-f` and the fallbacks) may be links on purpose and are opened as before.

### MW-2026-124: the compositor read the card's connector list past what the kernel wrote

| | |
|---|---|
| Status | Fixed 2026-11-04 (hardening) |
| Class | Out-of-bounds read on the stack (CWE-125): a count trusted from the second of two calls |
| Attacker | (5) a physical peripheral: a DisplayPort MST dock or hub whose ports come and go between the compositor's two GETRESOURCES calls |
| Moonwater exposure window | from `13d03ddf` (2026-10-26 19:24 +01:00, every screen of the card read) to the fixing commit |
| Fixed by | `7fc4c5eae` (`src/canvas/compositor.c` `compositor_connected_read`) |

**What it was.** The card's connectors are asked for twice, as DRM wants: how many, then the list into room for that
many (16 at most, a stack array). `drm_mode_getresources` writes no more ids than the room it is given and then answers
how many connectors there are now, which is more when a connector was made between the two calls (an MST port). The
compositor looped to that count, reading ids from past the ones written and past the array, and asked the card about
each. It is a read and the ids go only to GETCONNECTOR, which refuses one that is not a connector; nothing was written.

**The fix.** The count is held to the room given (the first answer) after the second call, for the connectors and the
crtcs. The other lists the compositor asks twice for were already right: a connector's modes and encoders (copied by the
kernel only whole, and the compositor uses them only then), a property's enums (copied up to the room and counted
against it); a property's values and the EDID blob are the next two entries.

**Tests that fail without it.** `CHECK_terminal` `check_compositor_card_lists`, against the checks' fake card (answering
as the kernel answers, `card_fake_control`): a card listing two connectors that says forty the second time is asked of
those two and no other. Without the clamp the row is red (1 failure, gcc).

**Still open.** Nothing of this shape in the compositor's DRM calls.


### MW-2026-138: a font's lookups could try subtables that the shaping budget never paid for

| | |
|---|---|
| Status | Fixed on main, 2026-11-04 |
| Class | Denial of service: shaping work a font file chooses, outside the op budget |
| Moonwater exposure window | 2026-11-04 00:07 +01:00 (`72ba74c80`, right to left text and shaping) to the fix, under a day |
| Fixed by | the commit that adds this entry |
| Tests that fail without it | `CHECK_font_shape`, `costly lookups: a line of 4096 runs out of its budget in the costly lookups, and the last never runs` |

**How it was exposed.** Arabic and Hebrew runs are shaped through a face's GSUB and GPOS lookups under a budget of
FONT_OPS (2048) operations a code point, as HarfBuzz bounds its own; the budget was charged for rules matched, glyphs
scanned and nested lookups, but not for the subtables a lookup tries at each glyph (up to 256), each a coverage search.
A face whose plan is 63 lookups of 256 subtables that cover every glyph and never apply was 16128 uncharged tries a
code point: 0.68 s to lay one line of 4096 Arabic-Indic digits, and the fuzzer met 0.6 s for a few words. Reachable
with a font the person sets for the desktop and Arabic or Hebrew text on the screen.

**The fix.** `font_try_subtables` charges one operation a subtable tried and stops when the budget is spent. Measured
on every Arabic, Urdu and Hebrew face on the box over generated paragraphs, a real face spends at most 425 operations
and 328 tries a code point (Noto Nastaliq Urdu; under 30 and 8 for the others), so the budget is not reached and the
hb-shape parity rows of CHECK_font_shape are unchanged; the same line now takes 0.09 s.

### MW-2026-137: the editor opened a device to find out it was not a file

| | |
|---|---|
| Status | Fixed on main, 2026-11-04 |
| Class | Side effects of opening a device or FIFO a link names (denial of service: a watchdog armed, a tape rewound, a waiting writer let go) |
| Moonwater exposure window | 2026-10-30 16:59 +01:00 (`3f919186`, the editor) to the fix, about 4 days 18 hours |
| Fixed by | the commit that adds this entry |
| Tests that fail without it | `CHECK_terminal`, `editor hostile: a FIFO with a writer waiting on it is refused, and the writer is not let go` |

**How it was exposed.** `editor_load` opened the path to read (O_RDONLY, O_NONBLOCK) and only then asked fstat
whether it was a regular file, and `editor_check_disk` opened it again the same way each time the window got the
keys. A link named like a document (`notes.txt -> /dev/watchdog`, left in an archive or a shared directory) opened as
root armed the machine's hardware watchdog, and its close without the magic byte left it running: the machine
reset a minute later. Opening a tape device rewinds it at its close, and opening a FIFO releases a writer blocked on
it, which is what the check uses.

**The fix.** The path is opened O_PATH first, which opens nothing; fstat on that decides, and only a regular file is
opened to be read, through /proc/self/fd of the pin, so the file read is the file looked at. The changed-on-disk look
uses O_PATH alone.

**The check.** A FIFO named notes.txt with a child blocked opening it to write: the editor refuses it and the child
must still be blocked 300 ms later. With the old open put back (the mutant) the child's open returns at once.

### MW-2026-136: a font of a few hundred kilobytes held font_load for seconds, and a kern table every pair

| | |
|---|---|
| Status | Fixed on main, 2026-11-04 |
| Class | Denial of service: work a font file chooses, without a ceiling |
| Moonwater exposure window | 2026-10-09 17:38 +02:00 (`697155d9a`, the text engine) to the fix, about 26 days |
| Fixed by | the commit that adds this entry |
| Tests that fail without it | `CHECK_font`, `kerning: a GPOS of 65535 kern features of 65535 lookups each loads in well under 50 ms` (4.2 s without the ceiling, 5 us with it) and `kerning: a kern table of 65535 subtables walks a ceiling of them a pair, 20000 pairs in well under a quarter second` (2.5 s against 10 ms) |

**How it was exposed.** `font_load` collects the kern feature's lookups from GPOS (`font_kern_lookups`) by walking
the default language's feature indices, and each kern feature's lookup indices, as far as the 16-bit counts say,
where the shaping plan caps the same walks (1024 scripts, 4096 features, 128 steps). A GPOS of 263 KB whose default
language names one kern feature 65535 times, of 65535 lookups, is 4.3 billion reads at load: 4.2 seconds on the box,
minutes with the lookups all distinct. The font a person sets for the desktop (/root/font) is loaded by the
compositor and every app as they start, so a downloaded font set there kept the desktop from coming up. The kern
table's walk (`font_kerning_units`, for a face whose GPOS kerns nothing) went through as many subtables as the table
claims, 65535 six-byte ones for every pair laid. Found by this pass's font fuzzer (a mutated case of 2.8 s).

**The fix.** The walk at load reads at most 4096 lookup indices (FONT_KERN_READS), 1024 scripts and 4096 features,
as the plan does; the kern table's walk stops at 256 subtables (FONT_SUBTABLES, the GPOS walk's ceiling). No real
face is near either.

### MW-2026-135: a font's metrics past 16384 px wrapped in 32 bits

| | |
|---|---|
| Status | Fixed on main, 2026-11-04 (hardening: wrong sizes and a signed overflow, no memory written) |
| Class | Integer truncation and signed overflow on metrics a font file chooses |
| Moonwater exposure window | 2026-10-09 17:38 +02:00 (`697155d9a`, the text engine) to the fix, about 26 days |
| Fixed by | the commit that adds this entry |
| Tests that fail without it | `CHECK_font`, `arithmetic: a cell as wide as an advance of 65535 units in an em of 16 is held at 16384 px, not wrapped` and `arithmetic: an advance past 16384 px is held there too` |

**What it was.** `font_fixed` turns font units into 16.16 pixels as units * size * 1024 / units per em, worked in 64
bits and handed back in 32. A file may say an em is 16 units and an advance 65535 (both pass the load), which is
2^34 at the terminal's 64 px and 2^42 at the largest size: the result wrapped, so the terminal's cell from such a face
was one pixel wide at some sizes and negative at others, and `font_cell_find` then shifted a cell width of up to two
such cells left by 16 in 32 bits, a signed overflow. No array was indexed by the wrapped values (the atlas and the
cell drawing clip and check their sizes), so this is wrong sizes from a hostile font, not memory corruption. The
value is now held at 16384 px either way (2^30 in 16.16, which leaves room to add a few) and the shift is in 64 bits.

### MW-2026-134: the text engine's dot pass did arithmetic on stack words it never wrote

| | |
|---|---|
| Status | Fixed on main, 2026-11-04 (hardening: undefined behaviour, no memory written) |
| Class | C undefined behaviour: a read of uninitialised automatic storage and a signed overflow on it |
| Moonwater exposure window | 2026-10-30 13:03 +01:00 (`b1727b531`) to the fix, about 5 days |
| Fixed by | the commit that adds this entry |
| Tests that fail without it | the font fuzzer's clang trap build (`font_dots`, font.c's last loop, seed 7 case 24); `CHECK_font`'s new row `arithmetic: the dot pass over a stem and a dot, its stack full of extremes, ...` runs the pass on a scribbled stack, but a plain build answers the same either way and gcc's trap build folds the read |

**What it was.** `font_dots` keeps a box for each contour that is a dot and none for the others, then in its last
loop took `box[c][2] - box[c][0]` for every contour before asking whether it was a dot. For a stem (every dotted
letter has one) those were whatever the stack held, and a difference of two of them could overflow, which a
compiler may treat as impossible. The value was never used, so nothing wrong was drawn, and nothing past an array
was read: this is undefined behaviour removed, not an exposure. Found by this pass's fuzzer (clang, UBSan trap at
the line), and by the compositor's reviewer through a window title.

### MW-2026-163: a program under a seccomp filter or a tracer could start programs neither saw, through /dev/spark

| | |
|---|---|
| Status | Fixed on main, 2026-11-04 |
| Class | Sandbox bypass: an exec made outside the system call a seccomp filter judges, and a child a ptrace supervisor is not told of |
| Moonwater exposure window | 2026-08-24 15:34 +02:00 (`e6b1208d`, spawn through /dev/spark) to the fix, 72 days |
| Fixed by | the commit that adds this entry |
| Tests that fail without it | `--harness core_state`, `a seccomp-filtered caller is refused the exec its filter would not see`, `a traced caller is refused the launch a tracer would not see` and their two `the refusal reads nothing, starts nothing and holds nothing` rows (87,428 of 87,432 with the refusal taken out) |

**How it was exposed.** SPARK_IOCTL_SPAWN (/dev/spark, mode 0666) starts a program with kernel_clone(CLONE_VM |
CLONE_UNTRACED) and kernel_execve in the child: no execve, execveat, fork, vfork, clone or clone3 system call is made.
A sandbox that refuses those calls with seccomp and allows ioctl therefore did not stop a new program image. Bowls
mount devtmpfs at /dev, so a third-party sandbox inside one (a browser's, a service manager's SystemCallFilter, bwrap
with a filter) has the device. CLONE_UNTRACED also kept the child from a tracer following forks. Booted proof (the
ring-0 pass's subagent, x86_64 KVM): uid 65534 under a filter refusing fork and execve got EPERM for both and then
started a program through the request. The child kept the filter, NO_NEW_PRIVS and its Landlock domain, so what was
escaped is the exec itself; Floodlight's own filter already refuses the request by its number. Now do_spawn refuses
(EPERM, before it reads the request) a caller whose seccomp mode is not disabled or that is being traced. The shell
falls back to fork and exec on any refusal, so a filtered or traced shell still runs everything, through calls its
filter and its tracer see.

### MW-2026-133: a large file cut short by another program killed the editor and every tab's unsaved work

| | |
|---|---|
| Status | Fixed on main, 2026-11-04 |
| Class | Denial of service with data loss (SIGBUS on a truncated file mapping) |
| Moonwater exposure window | 2026-10-30 16:59 +01:00 (`3f919186`, the editor) to the fix, about 4 days 18 hours |
| Fixed by | the commit that adds this entry |
| Tests that fail without it | `CHECK_terminal` dies with SIGBUS (status 135) at `editor hostile: a mapped file cut short under it reads zeros past the cut, its start as it was, and says it changed` |

**How it was exposed.** A file of 8 MiB or more is mapped, not read, and the document's pieces point into the
mapping. When any process that can write the file truncates it (its owner, a program rewriting it in place,
logrotate's copytruncate on a log the person has open), the kernel takes the pages past the new end out of every
mapping, and the editor's next read of one (a scroll, a search, a save) is SIGBUS. The editor died, with the
unsaved changes of every tab. The check's own comment already recorded the class: a sibling check truncating a
shared file killed the arm64 run.

**The fix.** The first mapping installs a SIGBUS handler (SA_SIGINFO): a fault inside a tab's mapping maps
anonymous zero pages over the rest of that mapping (MAP_FIXED, the compositor's pattern for a client's cut pool in
wayland_host.c), marks the tab changed on disk and returns, so the read finishes with zeros. A fault anywhere else is
handed to the handler that was there before. The person sees NULs where the file was cut and the changed-on-disk
line, and every other tab is untouched.

**The check.** A 9 MiB file is opened (mapped), truncated to 4096 bytes by the check, and read at 8 MiB: the bytes
must be zeros, the first page as it was, and the tab marked changed. With the handler's installation taken out (the
mutant) the check process dies by SIGBUS there.

### MW-2026-153: a tray format of braces wrote past the tray's text in the compositor

| | |
|---|---|
| Status | Fixed on main, 2026-11-04 |
| Class | Out-of-bounds write (up to three bytes past a 384-byte buffer in the compositor's taskbar state); memory corruption from a setting |
| Attacker | none without root: the format is `moonwater taskbar tray FORMAT` (root's), and the overflow needs a host name of 26 bytes or more (`moonwater name`, root's; a bowl's UTS namespace has its own) |
| Moonwater exposure window | 2026-10-30 15:14 +01:00 (`85de761b`, the tray format) to the commit that adds this entry; no exposure to a program that is not root |
| Fixed by | the commit that adds this entry (`src/canvas/ui/taskbar.c` `taskbar_tray_render`) |

**What it was.** `taskbar_tray_render` fills `tray_text` (`4 * SETTING_TRAY_MOST`, 384 bytes) from the person's format
(at most 96 bytes, which `setting_tray_valid` checks): a name in braces goes through `taskbar_tray_put`, which stops at
the room, and a plain character through a branch that does too, but `{{` and `}}` (a brace itself) wrote the brace and
the end after it with no look at the room. `{host}` is 6 bytes of format and up to 31 of text, so fifteen of them fill
the 384 bytes, and each `{{` after them wrote a byte and a NUL one further past the buffer, into `tray_chars`; the count
of characters that follows then read on past the text. The validator takes that format.

**The fix.** The two branches write while there is room for the brace and the end, as every other branch does. The host
name's file is `taskbar_host_file`, a seam a check points at a file of its own, as `battery_root` is.

**Tests that fail without it.** CHECK_terminal, the tray format rows: `taskbar_host_file` at `/proc/version` (a first
line of 31 printable bytes and more), a format of fifteen `{host}` and three `{{` (96 bytes, which the validator takes):
the text must end inside its buffer and the field after it (`launcher`, a sentinel) must be untouched. Without the fix
the 384 bytes hold no NUL (1 failure of 3655, gcc on the box); with it, none. The run without the fix is the mutant (the
seam in, the guard out).

### MW-2026-162: on the locked tier the ext4 readdir ports allocated with flags taken from the wrong register

| | |
|---|---|
| Status | Fixed on main, 2026-11-04 |
| Class | Ring-0 calling-convention error (an allocator called with the arguments of another signature): unzeroed memory taken as zeroed, allocation flags chosen by the caller's leftover registers |
| Moonwater exposure window | 2026-10-07 18:42 +02:00 (`b7c5be64`, sec_mem_locked partitions the kmalloc caches) to the fix, 28 days, on images of the locked tier only |
| Fixed by | the commit that adds this entry |
| Tests that fail without it | `--harness kernel_ports`, the six rows `ext4_htree_store_dirent: with the caches partitioned (random\|typed) the allocator is given a token and then kzalloc's flags` on x86_64, arm64 and riscv64 (54 of 60 with the parent's kernel.c) |

**How it was exposed.** ext4_dir_open and ext4_htree_store_dirent in kernel/kernel.c (asm, all three architectures,
since `a3d76922`) call `__kmalloc_noprof(size, GFP_KERNEL | __GFP_ZERO)`. With CONFIG_KMALLOC_PARTITION_CACHES, which
kernel/profile/sec_mem_locked turns on, slab.h declares `__kmalloc_noprof(size_t, kmalloc_token_t, gfp_t)`. So the
flags were read as the token, and the flags the allocator used were whatever the third argument register held:
- for ext4_dir_open, the caller's own third argument (in the x86_64 build examined, the opener's open(2) flags);
- for a new arena chunk, the object size on x86_64 and the minor hash being stored on arm64 and riscv64 (zero for
  ".", read off the disk for a casefolded and encrypted directory).
The arena depends on zeroed memory: a node's `next` is never written. Without __GFP_ZERO a chunk with stale bytes
sends call_filldir after a wild pointer and free_rb_tree_fname into kfree of one. The tier as shipped also sets
init_on_alloc=1, which zeroes these objects anyway, so the bug as shipped was wrong allocation flags: no direct
reclaim, and bits an opener or an image can choose, such as __GFP_MEMALLOC (the emergency reserves) and __GFP_NOFAIL.
The default and the other tiers do not partition the caches and were not affected. Now each call puts a token in the
second register and the flags in the third when the option is on: the call's own address under the random partition,
as `_CODE_LOCATION_` gives the C, and 0 under the typed one. The default build's asm is byte for byte what it was.
The harness stub takes the token signature when the option is defined and asks for exactly kzalloc's flags.

### MW-2026-132: the editor's save followed a directory swapped for a link after the file was opened

| | |
|---|---|
| Status | Fixed on main, 2026-11-04 |
| Class | Write redirection through a symlink race (time of check to time of use), as root; a save under a name cut short |
| Moonwater exposure window | 2026-10-30 16:59 +01:00 (`3f919186`, the editor) to the fix, about 4 days 18 hours |
| Fixed by | the commit that adds this entry |
| Tests that fail without it | `CHECK_terminal`, `editor hostile: a save after the file's directory was swapped for a link writes nothing through the link`, `... and writes the directory the file was opened in`, `editor hostile: its save is refused, and the name cut short is not written` |

**How it was exposed.** The editor resolved a file's path once, at open (through /proc/self/fd), and the save wrote
`DIR/.NAME.editing` and renamed it over `DIR/NAME` by that path. O_NOFOLLOW and O_EXCL guard only the last component,
so a directory of the path could be replaced after the open: a user who owns `/home/u/d` gives root `d/passwd` to
read, root opens it in the editor (the person runs as root), the user renames `d` away and makes `d` a link to `/etc`,
and root's Ctrl+S writes the document over `/etc/passwd`. The time between the open and the save is a person's, so the
race is not a race. A second way to the wrong name: /proc's name of a file whose real path is over 511 bytes came back
cut by readlinkat, and the save went to the cut name (a new file beside the real one, or a second name of it).

**The fix.** The directory the file is in is opened (O_PATH) when the file is, and kept with the tab; its entry for the
name must be the file just opened (device and inode), or the tab can show the file but not save it. The save creates
the temporary file and renames it by name in that directory (openat, renameat2 against the descriptor), so no path is
walked at save time. A path readlinkat cut short holds no directory. A file that is not there yet holds the directory
of the name it will be saved as.

**The checks.** The swap row opens `sub/note.c`, renames `sub` away, makes `sub` a link to another directory and saves:
nothing may appear through the link and the moved directory must hold the save. The cut row opens a file whose real
path is 600 bytes, with a second name (a hard link) of exactly the cut length, and saves: the save must be refused and
the cut name untouched. Mutants: the directory opened again by path at save time turns the swap rows red; the
length guard taken out turns the cut row red.

### MW-2026-123: a copy naming a FIFO held the compositor in its open

| | |
|---|---|
| Status | Fixed 2026-11-04 |
| Class | Denial of service by a blocking open in the root compositor; a confused-deputy open of whatever a program names (CWE-367 class: the open is of what the row says, not of what was checked) |
| Attacker | a window's program (root today, as every table writer is: MW-2026-050), after a press of the person's on its window; and `moonwater clipboard set`'s fields in the header, which any table writer can fill |
| Moonwater exposure window | from `76914efe` (2026-10-30 16:03 +01:00, the clipboard) to the fixing commit |
| Fixed by | `0edafad3` (`src/canvas/compositor.c` `compositor_clip_open`) |

**What it was.** A copy is a sealed memfd the program names in its row (`clip_offer_fd`, with its pid), and the compositor
opens it again through `/proc/PID/fd/N` to check and keep it. It opened whatever the descriptor was with a blocking read
open: a FIFO the program holds open for reading with no writer made that open wait for a writer for ever, and the
compositor with it -- no frame, no input, no pointer, the whole desktop stopped until a writer came (the kernel's Ctrl-Alt-
Backspace is the only way out). A terminal opened so would become the compositor's controlling terminal if it had none (no
O_NOCTTY), and a device's open is its driver's to act on (a watchdog's open arms it). The checks after the open (seals,
size, UTF-8) came too late for any of that.

**The fix.** The descriptor's file is taken with `O_PATH`, which opens nothing; `statx` on that hold must say a regular
file (a memfd is one); only then is it opened, through the hold's own `/proc/self/fd` entry (so the file opened is the one
looked at, whatever the program does to its descriptor meanwhile), and with `O_NONBLOCK | O_NOCTTY`. The seal, size and
text checks follow as before. A copy is rare (a gesture), so the two calls more cost nothing that is measured.

**Tests that fail without it.** `CHECK_text_engine`, section `clipboard`: a FIFO opened for reading with no writer offered
as a copy, in a child the check waits two seconds for: declined at once and the compositor not held. With the old open the
child is still in the open after two seconds and is killed (status 9, 1 failure). An anonymous pipe's end does not show it:
the kernel waits for a writer only on a FIFO with a name, which is why the row makes one.

**Still open.** A regular file on a FUSE mount is still opened (its open is the FUSE daemon's, which may wait); the table
is root's, so only root can name one. The program side's paste (`windows_clip_fetch`) opens `/proc/clip_pid/fd/900` with
`clip_pid` read from the shared table, which any table writer may rewrite: by design while the table is root's.

### MW-2026-122: the lift of a long press went to the next program in a closed window's row

| | |
|---|---|
| Status | Fixed 2026-11-04 |
| Class | Stale index after free (a row number kept past its window): input delivered to another window, and a clipboard gesture with it |
| Attacker | a program that opens a window when another closes, under a finger held on a touch screen (timing, no privilege beyond being a window) |
| Moonwater exposure window | from `fcfac726` (2026-11-01 23:59 +01:00, the long press) to the fixing commit |
| Fixed by | `33ce8bff` (`src/canvas/compositor.c` `compositor_leave`) |

**What it was.** A finger held still on a touch screen is a long press: `compositor_touch_tick` takes back the left press,
sends the right button, and keeps the row under the finger in `compositor.touch.hold_row`; the lift that ends the press
is a left release (WINDOW_KEY_CANCEL | WINDOW_KEY_HOLD) posted to that row. `compositor_leave`, which frees a row when its
program has gone, cleared every other row the hand keeps (the press, the drag, the resize, the close button under a
finger, the buttons held) but not this one. Rows are taken lowest first, so the next window opened is in the row that was
just freed: a window that closed under a held finger had the lift posted into the next program's ring, a release of a
press it never had. And `compositor_post` takes every button event as a gesture of the person's on the row
(`compositor_clip_gesture`), which is what lets a window copy and, holding the keys, paste for 1.5 s: a window opened
with the keys (MOONWATER_ASKED) at that moment could read the clipboard with nobody having touched it.

**The fix.** `compositor_leave` lets `touch.hold_row` go with the row, as it does `touch.closing`: the lift then goes
nowhere.

**Tests that fail without it.** `CHECK_terminal` `check_compositor_touch_hold_gone`: a long press held on the window in
row 1, the window closed and a new one shown in row 1, the finger lifted: nothing is posted to row 1, and row 1 has no
gesture. Without the line both rows are red (2 failures, gcc).

**Still open.** The clipboard's gesture rule takes any button event the compositor posts, including the releases it makes
up itself (a cancel, a long press's right click); every one of those follows a real press on the same window, so none
other than this one was found to reach a window the person did not touch.



### MW-2026-161: Control-Alt-Backspace as Canvas went off could hang the canvas thread and every later Canvas request

| | |
|---|---|
| Status | Fixed on main, 2026-11-04 |
| Class | Kernel deadlock (lock order: a kthread joined under a lock the kthread takes) |
| Moonwater exposure window | 2026-10-06 12:34 +02:00 (`cdd7decf`, the reclaim chord) to the fix, 29 days |
| Fixed by | the commit that adds this entry |
| Tests that fail without it | `--harness canvas_lifetime`, `the thread's reclaim waits for no lock its joiner holds` (16 of 17 with the parent's canvas_reclaim) |

**How it was exposed.** canvas_thread_stop joins the canvas thread with kthread_stop, and its callers hold
canvas_list_lock while it does (it asserts so with lockdep_is_held): canvas_turn_off, which is `moonwater desktop off`
and the Control-Alt-Shift-Backspace work, and client_unregister for the last card. The file's lock order says this is
safe because the thread takes only desktop.lock. But the thread answers Control-Alt-Backspace (canvas_suspend_check),
and canvas_reclaim took canvas_list_lock to list the cards. A reclaim asked for, while a program held the card, in the
moment between a turn-off taking the lock and the input handler going away, left the thread waiting for the lock and
the turn-off waiting for the thread, both uninterruptibly. Everything after them that takes the lock waited too, and
that includes the SPARK_CANVAS_STATUS request any user may make on /dev/spark. The window is short and needs a key
pressed at the machine, so this is a local hang, not an escalation. Now canvas_reclaim takes the cards from
desktop.outputs under desktop.lock. Those are the cards desktop_taken asked about, so the thread takes no lock its
joiner holds. The check runs the real canvas_reclaim with canvas_list_lock held by a joiner and counts waits for it.

### MW-2026-160: any user read root's bound command lines from /dev/spark, all but the first byte

| | |
|---|---|
| Status | Fixed on main, 2026-11-04 |
| Class | Kernel information disclosure to an unprivileged caller (a secret the caller was meant to read as empty) |
| Moonwater exposure window | 2026-09-16 07:19 +02:00 (`fc1ad81b`, the whole line readable by anyone) to 2026-09-29 12:34 +02:00 (`75d016d0`, meant to hide it), then all but byte 0 to the fix: 49 days in all |
| Fixed by | the commit that adds this entry |
| Tests that fail without it | `--harness core_state`, `a refusal does not hand the line back to the caller it refused, not one byte of it` and `a line somebody set reads as empty, and not the default, without CAP_SYS_ADMIN` (87,425 of 87,427 with the one-byte clear put back) |

**How it was exposed.** `SPARK_IOCTL_BIND` on `/dev/spark` (mode 0666) answers a GET, and a refused SET, with
`bind_answer` (src/moonwater/moonwater.c). It copied the row's whole line into `request->command` with `strscpy` to
compare it with the event's default, and for a caller without CAP_SYS_ADMIN cleared `command[0]` only; `copy_to_user`
then sent the whole 312-byte struct back. A bound line runs as root and is the text the settings' GET is
CAP_SYS_ADMIN for ("a command can carry a secret"): a booted kernel gave uid 65534 with no capabilities the bytes
`pa_cli set_network 0 psk "hunter2-SECRET-psk"` of a line root bound to volume_up. Lines the image's settings
apply at boot were exposed on every boot, and bowls mount devtmpfs at /dev, so a bowl program could read them too.
The harness rows tested `!request.command[0]` and passed. Now the whole field is zeroed; the two rows compare all 256
bytes with zero.

### MW-2026-121: a window's least size could win over its buffer's room, and the stretch wrote past the buffer

| | |
|---|---|
| Status | Fixed 2026-11-04 (hardening: not reachable with the shipped scale presets) |
| Class | Out-of-bounds write in the root compositor (CWE-787): a clamp in the wrong order |
| Attacker | none in the shipped configuration; the root-only `-s` option at 7 or 8 on a screen under 768 pixels, or a screen narrower than 192 pixels at the 200 percent preset |
| Moonwater exposure window | from `e00c3a73` (2026-10-11 22:17 +02:00, the first resize) to the fixing commit |
| Fixed by | `b010ceaf` (`src/canvas/compositor.c` `compositor_want`) |

**What it was.** `compositor_want` is where every size a window is asked to be passes (the hand's resize, a divider, a
tile, a placement, a fit after a scale). It held the size to the least a window is at the desktop's scale, 96 by 48 times
the scale, and to the most, the largest screen, which is also the room every window's buffer has; but the least was the
first test of one conditional, so a size below the least took the least even where the least was past the most. At 800
percent the least is 768 by 384: on a 256-pixel screen the window was made 768 by 384, and `compositor_stretch` filled
that size into a buffer 256 pixels a row, through the rows after it and into the buffer after it -- the window's other
buffer, the next row's (another window's pixels) when it showed its second, and past the table's end for row 31. The
hosted fuzz of this pass found it (SIGSEGV against a PROT_NONE page after the table, in `memory_fill_u32` from
`compositor_stretch` from `compositor_scale_fit`), with the run-learning read (`memory_runs_u32`) faulting the same way.

**Reachability.** The desktop's scale is the displays line's, one of the presets 50 to 200 (`windows_scale_ok`), or 100;
at 200 the least is 192 by 96, and the most is the largest screen connected, so a real screen never meets it. `-s` takes
25 to 800 and is on the compositor's command line, which only the root machine script writes (it passes none). So this
is a latent memory-safety defect, fixed because the fix is free and the write is in the root process.

**The fix.** The least first and the most last: the room of the buffer is the final word whatever the scale.

**Tests that fail without it.** `CHECK_terminal` `check_compositor_least_scale`: at 800 percent on a 256-pixel screen a
window asked 10 by 10 is no larger than the screen, and none of its other buffer or the next row's two buffers (filled
with a pattern) is written. The old order turns both rows red (2 failures, gcc).

**Still open.** `compositor_stretch` trusts `compositor.w` and `h` to be inside the buffer; every writer of them is
bounded now (`compositor_take` and `compositor_want`), and a guard there was left out as it is on the resize path.

### MW-2026-120: a pointing device's 32-bit counts overflowed the compositor's sums of them

| | |
|---|---|
| Status | Fixed 2026-11-04 |
| Class | Signed integer overflow (undefined behaviour) on device-supplied input; the wheel and the pointer moved the other way |
| Attacker | (5) a physical peripheral: a USB HID device whose report descriptor declares 32-bit relative fields |
| Moonwater exposure window | the wheel's `value * 120` and the counts' `raw_x += value` from `c793b422` / `34945374` (2026-10-11 19:16 +02:00 and 2026-10-12 08:42 +02:00), the place's `real_x += accel` from `c9d0df3b` (2026-11-02 19:23 +01:00), to the fixing commit |
| Fixed by | `7173b431` (`src/canvas/compositor.c` `compositor_counts`) |

**What it was.** The compositor (root) reads every pointing device through evdev, whose `value` is any 32 bits the
device sent; the kernel passes a HID device's relative fields through at the width its descriptor declares, so a USB
device anyone can make reports REL_X or REL_WHEEL of 2^31 - 1. `compositor_input_read` multiplied a notch by 120 in an
int (2^31 - 1 times 120 wraps to -120: a notch down became a notch up), added a report's counts into an int (two of
2^31 - 1 wrapped to -2: the pointer went left), and `compositor_report` added each report's accelerated move into the
place before the read ended and the pointer was kept on a screen (twenty reports at 500 percent pass 2^31). All three are
undefined behaviour the optimizer may build on, in the root compositor's input path; with UBSan in trap mode the hosted
fuzz of this pass trapped on the third within 20,000 steps.

**Impact.** No memory was touched: every place is kept on a screen (`compositor_screen_keep_point`) before it is used as
a coordinate. What a device could do was make the pointer and the wheel go the other way, which a device that is a
keyboard already outdoes by typing. The fix is that the behaviour is defined, not a boundary closed.

**The fix.** `compositor_counts` adds in 64 bits and holds the sum to `WINDOW_COORD_MAX` either way; the wheel's notch,
the raw counts (a mouse's and a touchpad's) and the place after acceleration go through it. A device that reports what
devices report sees no change: every legal value is far inside the bound.

**Tests that fail without it.** `CHECK_terminal`, `check_compositor_wheel`, three `device:` rows: a notch of 2^31 - 1
turns the window the way the device said (`last == WINDOW_COORD_MAX`; -120 before), two counts of 2^31 - 1 in a report
put the pointer at the right edge (it went left before), and twenty reports of 2^31 - 1 at 500 percent in one read put it
at the right edge too. Each of the three sums put back as it was turns its own row red (3573 checks, 1 failure each, gcc).

**Still open.** Nothing of this class in the compositor's input path; a tablet's and a touch screen's places go through
`compositor_tablet`, which was already bounded.




### MW-2026-131: the editor's save made a mode-0 file readable by all, and root's save of another user's set-id program root's

| | |
|---|---|
| Status | Fixed on main, 2026-11-04 |
| Class | Information leak (file permissions widened); privilege escalation (a set-user-id file changing owner to root) |
| Moonwater exposure window | 2026-10-30 16:59 +01:00 (`3f919186`, the editor) to the fix, about 4 days 18 hours |
| Fixed by | the commit that adds this entry |
| Tests that fail without it | `CHECK_terminal`, `editor hostile: a file of mode 0 is saved mode 0, not readable by everyone` and `editor hostile: a set-user-id file whose owner the save cannot keep loses its set-id bits (as root it keeps both)` |

**How it was exposed.** A save writes a new file beside the old one and renames it over it (`editor_save`). It gave
the new file `tab->mode ? tab->mode : 0644`, so a file of mode 0 (Fedora's /etc/shadow and gshadow, any file a
person locked with chmod 0) came back 0644, readable by every user. It never gave the new file the old file's owner,
and the person runs as root, so every file root saved became root's; with the mode kept, a set-user-id or set-group-id
program that belonged to another user (an unprivileged user's own `chmod 4755` binary, which runs as that user) was
root's set-user-id program once root opened it in the editor and pressed Ctrl+S, whatever its bytes were.

**The fix.** The new file is written mode 0600, then given the old file's owner and group (fchown) and its exact mode
before it takes the name. A save that cannot give the old owner (a person who is not root saving someone else's file)
drops the set-user-id and set-group-id bits. A file that was not there before keeps 0644.

**The checks.** The mode-0 row saves a file whose read mode is 0 (set as root would read it, since only root can open
one) and asks for mode 0 after; the set-id row saves a 4755 file whose recorded owner is another uid, and as a user who
cannot chown it asks for 0755 (as root, for the other uid and 4755). Each fails with its part of the fix taken out
(the 0644 fallback put back; the bits kept when chown fails).

### MW-2026-130: the editor read a dangling link's target past its end

| | |
|---|---|
| Status | Fixed on main, 2026-11-04 |
| Class | C memory safety: a string read past an unterminated buffer (stack over-read), a save written to a wrong name |
| Moonwater exposure window | 2026-11-01 21:58 +01:00 (`67ab3242`) to the fix, about 2 days 12 hours |
| Fixed by | the commit that adds this entry |
| Tests that fail without it | `CHECK_terminal`, `editor hostile: a link to nothing yet, by an absolute name, opens a new file of exactly that name` |

**How it was exposed.** `editor FILE` where FILE is a symbolic link to a file that does not exist yet opens a new
file at the link's target (`editor_load`). readlinkat writes the target and no terminator, and an absolute target was
then copied with `string_copy_bounded`, which takes the source's length first: it read on through the stack after
the 512-byte buffer to the first zero, and the tab's path became the target with whatever the stack held after it
(cut at 511 bytes). A save then created that file instead of the one the link names. Anyone who can leave a link
where the person opens files (a shared directory, an archive, a project checkout) chooses the target; the stack's
bytes chose the rest of the name.

**The check.** The row writes the stack the editor's next call uses with bytes that are not a zero, opens a link to an
absolute name that does not exist, and asks for that name exactly. With the terminator taken out (the mutant) the
row fails: the path is the target with the stack's bytes after it.


### MW-2026-080: the clipboard and paste were designed against snooping and paste injection before either existed

| | |
|---|---|
| Status | Designed in, 2026-10-30; no exposure (Canvas had no clipboard and no paste before) |
| Class | Clipboard snooping, clipboard hijack, terminal paste injection (ESC [ 201 ~), hostile copied text on a terminal |
| Moonwater exposure window | none |
| Landed by | `76914efe` (service, terminal paste filter, threat model), `6839ce20` (seal) |
| Tests that fail without it | `CHECK_text_engine` section `clipboard`: dropping the focus rule turns 225 checks red, the seal check 2, the gesture rule 165, the ESC filter 4172 |

**Why an entry with no incident.** The threat model is in `.github/SECURITY.md` (The clipboard (Canvas)). The defences were planted as
bugs before landing, as step 4 of the procedure asks of a fix: each was removed in a scratch copy and the check went
red. Open: bowl programs have no clipboard (a Wayland bridge is undecided); OSC 52 is refused on purpose.

### MW-2026-001: eMudhra intermediate CA keys computable by anyone

| | |
|---|---|
| Status | Fixed on main, 2026-10-23 |
| Class | Weak key generation in a public CA; forged TLS server certificates |
| Moonwater exposure window | 2026-09-14 16:38 to 2026-10-23 03:25, 38 days 10 hours 47 minutes |
| After public report | 2026-10-17 18:05 to 2026-10-23 03:25, 5 days 9 hours 20 minutes |
| Fixed by | `47cc1cc8` (fix), `08d96ebb` (anchor count check, audit seal) |
| Hardening after the fix | `d958266a` (refuses any EC key anyone can compute, with or without a list) |
| Related | `38ddcbc9` (runs the official Wycheproof vectors in the crypto lane) |

**What happened upstream.** eMudhra generated eight intermediate CA keys in a
key ceremony on 2025-04-30 with too little entropy. The six TLS intermediates
(EM DV, OV and EV TLS CA, each in a G3B and a G3C copy) chain to emSign Root
TLS CA - G3 and then to emSign ECC Root CA - G3. The two OV code-signing
intermediates are the other pair. Each key is a P-384 key whose private scalar
is below 256; the scalars are 156, 230, 115, 56, 155, 4, 66 and 237, and we
recovered all eight ourselves by trying every scalar below 4096 against the
published public-key hashes. Sectigo (AAA Certificate Services) cross-signed
the same public keys, so a hash of the key covers both copies. Anyone could
compute the private keys from the public certificates; Scott Helme reported
doing it in under a second.

| When (UTC) | Event |
|---|---|
| 2025-04-30 | Key ceremony that produced the weak keys |
| 2026-10-17 18:05 | Report reaches the Chrome Root Program |
| 2026-10-17 19:45 | Chrome blocks the six TLS intermediates by key hash (CRLSet) |
| 2026-10-17 22:59 | Firefox block (OneCRL) reaches default installs |
| 2026-10-18, 19 | eMudhra revokes all eight certificates |
| 2026-10-19 | Apple blocks them; Android receives a block via Play Services |
| 2026-10-20 | Microsoft blocks them; Mozilla removes emSign ECC Root CA - G3 (NSS 3.131.1) |
| 2026-10-23 03:25 | Moonwater fix `47cc1cc8` |
| about 2026-10-27 | Chrome's removal of the same root reaches all devices (announced) |

**How Moonwater was exposed.** The trust store has carried the Mozilla server
roots since `d00160d6` (2026-09-14 18:38 +02:00); before that commit it held
three hardcoded anchors, none of them eMudhra. emSign ECC Root CA - G3 was one
of the 120 roots. A server presenting `leaf <- weak intermediate <- root` was
accepted at the default tier, for three reasons:

- The default tier does not require Certificate Transparency. Logged-SCT
  checking exists only at the tight tier (`MOONWATER_STRICT_NET=2`, added in
  `dc56c493`, 2026-10-11 23:19 +02:00). A build at the tight tier refused an
  unlogged certificate and was not exposed.
- Revocation checking (`43ee3519`, 2026-10-09) is soft-fail at the default
  tier: a CRL or OCSP answer that cannot be obtained counts as "no answer" and
  the chain is accepted (`tls_revocation_holds` refuses only at the tight
  tier). The forger's leaf carries no pointers. The genuine intermediate
  certificate does carry one, signed in by the root, and from 2026-10-18 and 19
  the root's CRL listed it; but that CRL is fetched over plain HTTP, and an
  attacker who is on the path drops the fetch. Before 2026-10-18 nothing listed
  the intermediates at all.

An attacker needed a network position to serve the chain. Every client that
goes through `tls_verify_chain` was affected: wget and fetch, NTS key
establishment, and DNS over TLS. The worst case is NTS on a machine whose clock
has never been set: its first answer is believed, so a forged NTS server could
have set the clock to any time after the build date, and every later
certificate decision follows the clock. On a clock that is set, a step past 2
seconds needs a second server's agreement and cannot go back before the last
authenticated time (`clock.good`).

Checked and not exposed. The bowl root-filesystem downloads: every row is a
SHA-256 compiled into `src/bowl.c` or an OpenPGP signature against a pinned
key, and a row that pins nothing is refused, so a forged mirror certificate
serves a file that fails the digest. `moonwater setup update` writes the build
that is running onto a disk and downloads nothing.

**Evidence of exploitation.** None known. Moonwater keeps no log of accepted
chains, so a past acceptance cannot be ruled out from our side. Chrome reports
that no certificate chaining to the six TLS intermediates had been logged to
Certificate Transparency before it blocked them, which bounds only the
CT-visible part.

**The fix (`47cc1cc8`).**

- `tls_blocked_keys` in `src/net/net.c` holds the SHA-256 of each key's DER
  SubjectPublicKeyInfo, the same naming Go, Chrome and Mozilla use.
  `tls_verify_chain` refuses a leaf with one of those keys, never uses a
  served intermediate with one as a step of the path, and refuses a
  caIssuers-fetched certificate with one. The user sees "has been revoked".
  The check runs at every tier.
- emSign ECC Root CA - G3 is out of `src/net/anchors.inc` (119 roots, 39232 key
  bytes), through `ANCHORS_LEFT_OUT` in the regenerator. The bundle the file is
  generated from (Arch ca-certificates-mozilla 3.129) still lists the root, so
  a regeneration from it must keep that entry.

**Tests that fail without the fix.**

- `tls_chains`, five rows. A bench root signs the blocked key 156: a leaf under
  one intermediate, an intermediate in the middle of a chain, and a leaf
  holding the key are refused as revoked (OpenSSL accepts all three). The next
  scalar, 157, is accepted, so the check is not "any small key". A served
  certificate of the blocked key that nothing in the chain needs is accepted.
- With the comparison in `tls_key_blocked` replaced by `if (0)` in a scratch
  copy, the three refusal rows fail ("wget accepts a chain the standards matrix
  says to refuse") and 18 of 21 rows hold.
- `--harness anchors` recomputes the eight hashes from the eight scalars and
  compares them with the table in `net.c`; it also holds `anchors.inc` to 119
  roots. `CHECK_net` checks that neither the Name nor the key of the dropped
  root is an anchor.
- Results on the box from a clean export of `HEAD` after the fix: net lane
  230514 of 230514 on x86-64, 230452 of 230452 on arm64 and riscv64,
  `tls-chains` 1916 of 1916, `anchors` 481 of 481.

**Hardening after the fix (`d958266a`).** The blocklist only helps once someone
names the keys. `tls_small_keys` in `src/net/anchors.inc` holds a key hash for
k*G, k = 1 to 1024, on P-256 and P-384, and `tls_key_blocked` refuses any
certificate whose EC key is on it, at every tier. The eMudhra keys (k below 256)
would have been refused on 2026-10-17 with no list. The same commit audits the
119 built-in roots for the defect (`--harness anchors --weak`): no EC root is
k*G for k below 2^20; no RSA root has a prime factor under 2^24, shares a prime
with another root, falls to 100,000 steps of Fermat's method, or carries the
ROCA fingerprint. The detector fires on planted keys of each kind. What this
does not cover: a weak key that is not a small scalar (a key from a bad but
non-trivial generator), RSA keys on served intermediates (no runtime screen),
and keys outside P-256 and P-384.

Found on the way. The libFuzzer target for path building and anchors
(`tls_verify_fuzz`) did not compile from 2026-10-11 (`dc56c493`, which made the
chain call `tls_trust_holds`) to 2026-10-23: its lift stubbed the old function
name. The fuzz lane's first gate also failed whenever it ran first in a
process, so the failure was not read. Both are fixed (`20734c17`, `d958266a`).
For those 12 days the chain verifier was covered by the unit lanes and
`tls_chains` but not by the fuzzer. Results on the box from a clean export of
`d958266a`: net lane 230515 of 230515 on x86-64 and at the tight tier, 230453
of 230453 on arm64 and riscv64, `tls-chains` 1932 of 1932.

Deep fuzz after the fix, on `20734c17` plus the tests: eight parsers (DER,
OCSP, CRL, TLS handshake, chain verification, HTTP at the default and tight
tiers, DNS, DHCP) for 20 minutes each with the 20,000-run cap lifted, one seed
each, ASan and UBSan: no crash and no sanitizer report. That is 20 minutes a
parser, not an assurance.

**Still open.**

- A machine is fixed only after it boots an image built from `47cc1cc8` or
  later. This entry records the commit on main, not a deployment.
- emSign Root CA - G1, C1 and C3 are still trusted. Chrome is reviewing G1.
  Check the CCADB list and drop them through `ANCHORS_LEFT_OUT` if a root
  program removes one.
- Removing a root or key no longer needs a rebuild: `moonwater security block
  add SHA256|FILE` refuses a key at runtime, `security trust remove` and
  `block add` take an anchor out, and the list is kept in the settings block
  and carried by install and update (`6f93271d`, `19558fe7`, `ef52a335`,
  `d55611a2`). A built-in block (the eMudhra keys, the small-key screen) cannot
  be lifted from the CLI. A next incident of this kind is first handled with
  `block add` on the key hashes, then the source change follows. Not yet
  covered: the mutation lane has not run on the overlay code, and a signed
  feed that would deliver blocks without a person typing them is designed, not
  built.
- Nothing watches for CA incidents. This one was found on 2026-10-23 during a
  review of recent disclosures, 5 days 7 hours 40 minutes after the first
  browser block.

**Sources.** Press and vendor posts, read on 2026-10-23; the primary records
(Mozilla bug 2083449, the CCADB posts) were not read.
[Chrome](https://blog.google/security/protecting-chrome-and-android-users-from-compromised-emudhra-intermediate-ca-certificates/),
[The Hacker News](https://thehackernews.com/2026/10/eight-emudhra-ca-keys-compromised.html),
[Dennis Jackson's list of affected certificates](https://emudhra.we-have-a-problem.com/).
The eight key hashes were taken from Go's fix
(`golang/go@7f86f957633e`) and from Jackson's `impacted-intermediates.json`;
they agree, and the scalars above reproduce them.

### MW-2026-030: locale status lines printed a disk's /root words raw

| | |
|---|---|
| Status | Fixed on the worktree branch, 2026-10-26 (awaiting cherry-pick to main) |
| Class | Terminal escape / line injection from attacker-controlled on-disk state printed by a root process |
| Attacker | 6 (controls the data partition or the booted stick while the machine is off) and, today, a root-launched bowl program (case R), which can write `/root`. Not a genuinely unprivileged kernel uid (case U): `/root` is 0700 root-owned, so case U cannot plant these files. |
| Fixed by | (worktree) `src/sh/host.c` locale sinks, `test/differential.py` rows |

**What happened.** `moonwater keyboard`, `moonwater timezone`, `moonwater ntp`,
`moonwater time sync` and `moonwater status` print words they read from `/root`
with a bare `%s`: `/root/keyboard` (`locale_keyboard_say`), `/root/timezone`
and `/root/timezone.mode` (`locale_zone_line`, `locale_status_lines`,
`locale_zone_how`'s country of an auto mode, and the `timezone auto` error that
names the kept zone when the network cannot be asked), `/root/ntp.server` and
`/root/ntp.nts.servers` (`locale_ntp_status`, `locale_nts_status`), and the
server that answered a time query (`locale_ntp_answered`, named in the
`time:`/`time moved` lines of `moonwater time sync`). A `%s`
argument is sent through `plain_out`/`plain_err` (src/sh/file.c), which escapes
ESC and the C1 controls but by design keeps a newline, a tab and valid high
UTF-8 ("a line or a tab is the text's own"). `host_read_word` strips only the
trailing newline of a word, so an embedded one survives. A disk whose
`/root/timezone` reads `Europe/Berlin\n[Moonwater] ...` makes `moonwater
status` print a second line that looks like the machine's own; a word with a
bidi override (U+202E) reorders the terminal line. The genuine writers
(`locale_keyboard_set`, `locale_zone_set`, `locale_nts_servers`) validate
against a table or a name grammar, so a word only becomes malformed when it is
planted on disk, never through the CLI.

**How it was reproduced.** In a booted guest (serial root shell), planting the
word and reading the output raw with `od -c`:

```
printf 'us\n[Moonwater] INJECTED keyboard line' > /root/keyboard
moonwater keyboard | od -c
0000000   [   M   o   o   n   w   a   t   e   r   ]       k   e   y   b
0000020   o   a   r   d       u   s  \n   [   M   o   o   n   w   a   t
0000040   e   r   ]  \n
```

and the same with `/root/timezone` (~70 bytes of forged line) and
`/root/ntp.server`. The word reaches the sink identically however it is
planted, so the sandbox rows below plant it as the run's own root.

**The fix.** Each sink spells the `/root` word through `writer_terminal_name`
(`%w`) instead of `%s`. `writer_terminal_name` escapes control bytes, tab and
high bytes to `\xNN` inside the formatter, before any writer, so the newline,
the tab and the bidi override can no longer forge a line or reorder one. A
legitimate keyboard code, zone name, country code or NTP hostname is ASCII and
is shown unchanged, so no good input moves. Fixed at the sink, not the source,
because the words are also read by other programs (the compositor watches
`/root/keyboard`): the reader is left alone and each printer is made safe.

**Tests that fail without the fix** (`--harness moonwater_cli`, lane `cli`):

- `moonwater keyboard spells a newline in a /root word, not a forged line`
- `moonwater timezone spells a newline in a /root word, not a forged line`
- `moonwater ntp spells a newline in a /root word, not a forged line`
- `moonwater timezone spells a bidi override in /root/timezone, not raw`
- `moonwater timezone spells a newline in /root/timezone.mode, not a forged line`
- `moonwater timezone auto spells the kept zone in its error, not a forged line`

Each plants a hostile word under `/root` in the cli sandbox (no network), runs
the verb, and reads the output raw. On the pre-fix `host.c` (the sinks reverted
to `%s`) the newline rows see a bare `[Moonwater]`-shaped line and the bidi row
sees the raw U+202E, and are RED; on the fixed tree the bytes are spelled
`\xNN` on the verb's own line and the rows are GREEN. The `time:`/`time moved`
server lines (`locale_ntp_answered`) are the same change but need a real NTP
answer to fire, which the offline sandbox cannot give, so they are fixed as a
one-line-per-sink hardening with no row of their own; the server name they
print is the same `/root`-chosen word the `moonwater ntp` row covers.

**Still open.** The fix covers the locale cluster. Other verbs that print a
disk's or a device's word were audited and route through an escaper already:
SSIDs through `radio_display`, USB product/serial through `usb_shown`/`usb_key`,
link peer names through `link_name_good`, the machine name through `name_valid`,
an image's build through `host_plain_line`, DNS servers as numeric addresses.
A general-purpose high-byte escape of non-ASCII names (bidi in an SSID that may
legitimately be non-ASCII) is a separate decision and is not changed here.
### MW-2026-040: a Waterlink group grant taken back left its members holding it

| | |
|---|---|
| Status | Fixed on the worktree branch, 2026-10-26; awaiting cherry-pick to main |
| Class | Stale authorization: revoking a grant from a group did not reach the machines the group had already paired |
| Attacker | A linked peer (attacker 8) that was paired through a group, after the operator narrowed the group's grants to take an authority back |
| Reachable | `moonwater link group NAME SECRET allow GRANT...`, src/waterlink/command.c `link_group_join` |

**What happened.** A machine joins a group with a set of grants
(`link group lab SECRET allow run shell`). Every peer that later pairs itself
through that group is written into `/root/link.peers` with the group's grants
copied into its own `may` word (`link_pair_keep`, src/waterlink/nearby.c), and
carries the group's mark. When the operator then narrows the group
(`link group lab SECRET allow shell`, dropping `run`), the old code wrote the
new grants onto the group record alone. The peers keep the `run` bit in their
own records, and `link_request`/`link_sessions_granted` read authority from the
peer record, not the group. So a machine the operator believed they had taken
`run` from went on running commands as root. Revoking a grant from a group was
silently a no-op for everyone already in it; the only way to take it back was
`link remove` or `link deny` on each peer by name, which the operator has no
reason to know they must do.

This is the group analogue of the revocation the lane already proves for a peer
named by hand (`link deny NAME run`). A group is the form made for a fleet, so
it is the form whose revocation matters most.

**Reproduced.** In the two-namespace link lane (`sh test/run link`), machine a
pairs itself to b through group `lab` (granted `run shell`). b runs
`link group lab SECRET allow shell`, then a runs
`moonwater link run <a> 'echo kept-run'`: on the old code the command runs and
prints `kept-run` (status 0). The peer line on b still reads
`may shell run files, in group lab`.

**The fix.** `link_group_join`, when `allow` narrows a group's grants, computes
`taken = old_may & ~new_may`, and, under the peers lock it already holds, clears
those bits from every peer carrying the group's mark before it saves the group
record. Members lose the authority first (peers written, then the group), so a
failure between the two files leaves less granted than asked, never more; a
peers file that cannot be read or written changes neither. A grant the group
*starts* giving is not pushed onto existing members (they are each given more by
name as before). Machines paired by hand carry mark 0 and are never touched. The
verb now says how many members lost what.

**Tests that fail without the fix.** `waterlink-link` (`test/differential.py
--harness waterlink_link`, run by `lane_link` / `sh test/run link`), the group
block, new rows:
- `sec: a machine lab paired may no longer run once b takes run from lab` —
  RED on the parent tree (the far command runs, status 0, `kept-run`), GREEN
  after (`run is not granted`, status 255, no output).
- `sec: and keeps shell, which lab still grants, and files, which lab never
  did` — holds that narrowing takes only the dropped bit, not every bit.
- `sec: a machine paired by hand keeps the run lab took from its members` —
  holds that mark-0 records are untouched.
- `saying lab's grants again as they are takes nothing from its member` —
  a no-op `allow` of the current grants changes nothing.

Box run (`/home/dawn/sec-4`): parent tree `waterlink-link` 198 of 202 (the two
new `sec:` grant rows and the `port` row below red); with the fix 201 of 202.
The one remaining red (`a FIFO at the groups and the machines is read as
nothing`) is a pre-existing lane failure unrelated to this change (a FIFO
planted at `/root/link.groups` by the harness as root; present on the parent
tree before any of my edits) and is reported separately as open.

**Still open.** `link_pair_keep` copies grants at pairing time by design (a
member's record is its own authority), so this fix keeps the two in step only at
the moment the group is narrowed; a grant the group gives is still a
pair-time snapshot. The mutation lane has not been run on the new branch in
`link_group_join`.

### MW-2026-041: a machine could be named `port`, colliding with the `port` verb

| | |
|---|---|
| Status | Fixed on the worktree branch, 2026-10-26; awaiting cherry-pick to main |
| Class | Verb/name namespace collision; a peer name that shadows a command word |
| Attacker | Operator error weaponized by confusion: `link port ...` meant for a peer named `port` instead moves this machine's own listener |
| Reachable | src/waterlink/service.c `link_words`, used by `link_name_good` |

**What happened.** `moonwater link port [N|auto]` became a verb in `b5ec7de8`
(2026-10-06), but `port` was not added to `link_words`, the list of words
`link_name_good` refuses as machine names. So `link add port KEY HOST`
succeeded, and a machine called `port` could be linked. Afterwards
`moonwater link port` (meant as "a terminal on the machine called port") is read
as the port verb and prints this machine's listener port; `moonwater link port
22360` (meant as "run `22360` on port"? — or simply a fat-fingered peer command)
is read as `link port 22360` and silently rebinds this machine's own Waterlink
listener to UDP 22360 at the next `link on`. The other verb words
(`on`, `off`, `pair`, `add`, `log`, …) are all refused as names; `port` was the
one that slipped through when the verb was added, so the one reserved word a
machine could still be called.

No peer could exploit this against another machine — a peer name is chosen
locally — but it is a real confused-deputy footgun: a name the operator picks
for a peer turns a later `link port` from a command on that peer into a change
to the local listener. The invariant the other verb words already keep (a
machine is never called by a word link uses) was violated for exactly one word.

**Reproduced.** Link lane, new row in the existing "a machine cannot be called
WORD" loop: `moonwater link add port KEY` succeeds on the parent tree (the peer
is stored) and the row `a machine cannot be called port` is RED; with `port`
added to `link_words` the add is refused (`is not a name`) and the row is GREEN.

**The fix.** `port` added to `link_words` in src/waterlink/service.c, one line,
so `link_name_good` refuses it as it refuses every other verb word. A peer
already saved under the name `port` from before the fix still reads (the stored
record is not re-validated against the word list); `link remove port` drops it.

**Tests that fail without the fix.** `waterlink-link`, the "a machine cannot be
called WORD" loop, `port` added to the word tuple: RED on the parent tree, GREEN
after. Box run as above.

**Still open.** Nothing further; the three-letter and shorter codes are a
separate space (`link_code_shaped`) and were never names.
### MW-2026-044: the locked tier left SMT on for processors the kernel counts as unaffected

| | |
|---|---|
| Status | Fixed on main, 2026-10-30 (4f011e7b) |
| Class | Hardening that did not take: a boot parameter that does less than its name |
| Attacker | A local program in a locked-tier machine, using sibling-thread (SMT) side channels |
| Reachable | The locked tier's kernel command line (`sec_locked`), on any processor the kernel does not list as vulnerable to an SMT-sensitive attack (found on a Zen 5) |

**What happened.** The locked tier asked for `mitigations=auto,nosmt`. `nosmt`
under `mitigations=` disables simultaneous multithreading only on processors
the kernel counts as vulnerable. On a processor it counts as unaffected,
including the Zen 5 the tier lane boots on, SMT stayed on, so a locked machine
ran sibling threads of different programs on one core with the tier's own name
saying otherwise.

**The fix.** `nosmt=force`, which turns SMT off whatever the processor is.

**Test.** The tier lane's SMT row: the old locked image was 15 of 16 (the SMT
row red), the new one is 16 of 16 in three boots.

### MW-2026-050: the compositor's window table was handed to any program

| | |
|---|---|
| Status | Fixed on the sec-5 worktree, 2026-10-26 (coordinator cherry-picks to main) |
| Class | Missing authorization on a shared root resource; confused-deputy keystroke injection into a root shell, and disclosure of a root window's pixels |
| Attacker | (8) a compromised bowl program, (1) a local unprivileged process |
| Fixed by | this commit (`src/canvas/window.c`, `src/canvas/canvas.c`, `src/canvas/compositor.c`) |

**What it was.** The compositor (a root process) shares its window state as one
mapping, `/run/moonwater/windows`: a header, then every window's two pixel
buffers and every window's input ring (`event_head`, `event_type`, `event_a`,
`event_b`, `focus`, `lift`, `pid`), all writable by whoever maps it. The design
has every window program map the whole table and read and write the fields of
its row; it presumes mutual trust. Two things let a program that is not a
trusted desktop program in: the file and its door FIFOs were made `0666`
(world read-write, `compositor_table`/`compositor_table_memfd`), and the kernel
handed a descriptor of the table to any caller of `/dev/spark`'s
`WINDOWS_IOCTL_TABLE_GET` with no capability check (`windows_table_get`,
`src/canvas/canvas.c`) -- the comment even said "any program takes a descriptor
of it". The `WINDOWS_IOCTL_TABLE_SET` giver side already required
`CAP_SYS_ADMIN`; the get side did not.

A program that maps the table can: read the pixel buffer of any window,
including the Canvas terminal that runs a **root** shell (screen-scrape a
password as it is typed, a key, anything on screen); write into the focused
window's event ring to inject keystrokes into that root shell (a confused
deputy: arbitrary commands as root); set `focus`, bump `lift`, and overwrite
`pid`. The terminal the machine script starts (`desktop_terminal`) is a root
shell, so injection there is root command execution.

**Reachability, case R and case U.** Today a bowl program started from root (the
Canvas terminal, the serial shell, a `/bowls/bin` launcher -- a KDE session
`moonwater desktop` starts is one) runs as real kuid 0 with full capabilities
and sees the host `/run/moonwater` (agent 4's finding; agent 1 is making bowl
programs a real unprivileged uid). So **case R** (today): a root-launched bowl
already has `CAP_SYS_ADMIN` and is inside the trust boundary -- root is not a
wall, and this fix does not claim to stop it; that is the bowl boundary agent 1
closes. **Case U** (a genuinely unprivileged kernel uid: a local user outside
bowls now, and every bowl program after agent 1's fix): before this fix such a
process took the table through the ioctl and read and wrote it; after it, the
ioctl returns `EPERM` and the `0600` files return `EACCES`. The fix is what
makes case U safe regardless of where the bowl boundary ends up.

Which window-table requests stay available to a non-root program: **none.**
Every legitimate window-table program is root (the compositor, and the
terminal, log, launcher and settings the root machine script starts); a
KDE/Chrome-style client speaks Wayland/X, not this table. Isolated unprivileged
windows are not a feature today, and the single shared writable mapping could
not enforce per-row isolation if they were (that needs a per-client protocol).
So the boundary is root/not-root, and nothing a real client does breaks.

**How it was reproduced.** A static helper `tableget` on a stick, in a booted
guest with the compositor up: it opens `/dev/spark`, calls
`WINDOWS_IOCTL_TABLE_GET`, maps the result and reads the live output size out of
the header, then does the same dropped to uid 65534. On `final-head.efi` (main
before the fix) the unprivileged run mapped the table (`GET ok 1280x800`) and
the files were `666`; on an image built from the fix the unprivileged run is
refused (`GET denied 1`) while root still succeeds, and the files are `600`.
Lane `canvas`, scenario `g1` (`CANVAS_ONLY=g1 sh test/run canvas`).

**The fix.**
- `src/canvas/window.c`: `WINDOWS_MODE` is `0600`, the one mode the compositor
  gives the table, its memfd and the door FIFOs.
- `src/canvas/canvas.c` `windows_table_get`: `if (!capable(CAP_SYS_ADMIN))
  return -EPERM;` before it hands out a descriptor, matching
  `windows_table_set`. `capable(CAP_SYS_ADMIN)` is against the initial user
  namespace, so a process that is only root in its own namespace (an
  `unshare -r` bowl) is refused.
- `src/canvas/compositor.c`: the table file, its memfd and the door FIFOs are
  created and `fchmod`ed `WINDOWS_MODE` instead of `0666`.

**Tests that fail without the fix.**
- `canvas` lane, scenario `g1`, four rows: g1.1 root still takes the table
  (`ok`), g1.2 an unprivileged process is refused it (`denied`), g1.3 the table
  is `600`, g1.4 the doors are `600`. Run against `final-head.efi` (pre-fix)
  g1.2 reads `ok`, g1.3 and g1.4 read `666`.
- `CHECK_socket` `windows_header`: two rows pin `WINDOWS_MODE == 0600` and
  `(WINDOWS_MODE & 0077) == 0`; a flip back to `0666` fails them.

**Still open.**
- The single shared writable table remains the design. A program that is root
  (case R bowls today, and root itself -- root is not a wall) is inside it. An
  isolated unprivileged window would need a per-client protocol, not this
  mapping; that is an owner decision, not built here.
- Behaviour change, stated: `moonwater debug` run by a non-root user can no
  longer read the Canvas readout (it used the same open path) and prints "no
  compositor is running". The verb is a diagnostic; its code is in the
  contended `src/sh/host.c` and was left unchanged to merge cleanly.
- The memfd route (`/run/moonwater/windows` as a `/proc/<pid>/fd` symlink) was
  already held for non-root by `/proc` tracing when the table is a memfd; the
  `0600` mode is what holds the regular-file fallback (a headless or no-card
  compositor) and a local non-root user there.
- The door FIFOs being `0600` also stops a non-root local process knocking the
  compositor's door loop (the per-turn read bound added earlier capped the
  work; this removes the reach).
### MW-2026-020: a compositor window door any program may hold open against its row

| | |
|---|---|
| Status | Fixed on this branch, 2026-10-26 (awaiting cherry-pick) |
| Class | World-writable control FIFO a root process acts on; denial of service |
| Attacker | (1) a local unprivileged process; (8) a bowl program once it is a genuine unprivileged uid. A root-launched bowl today is host uid 0 (case R, agent 4's finding) and reaches it as root; that path is moot once bowls are an unprivileged uid, but the hole remains for case U |
| Fixed by | this commit (`src/canvas/window.c`, `src/canvas/compositor.c`) |

**What it was.** The compositor (`/compositor`, root) gives each window a row of
a shared table and a FIFO door at `/run/moonwater/window.N` (and a wake beside
it, `window.N.wake`). `compositor_table` made both with mode `0666`
(`mknodat 0010666` then `fchmodat 0666`). The compositor frees a row --
`compositor_leave`, which takes the window off the screen, gives its pixels
back and clears its pid -- when the door's poll returns `POLLHUP`, which a read
end sees only when the door's *last writer* has closed, i.e. when the program
that owns the window has ended.

A door the whole machine may write is a door the whole machine may hold open. A
local process that is not the window's owner opens `window.N` for writing and
keeps it open; the writer count never falls to zero when the real owner ends,
so the compositor never hears it leave and never frees the row. The window
stays as a ghost, and with all thirty-two doors held and the windows behind
them gone, no row is ever free again: the desktop can open no new window. (A
flood of knock bytes on a held door also keeps the root compositor's poll loop
hot, bounded at 64 reads a turn but woken every turn.)

**Why it is denial of service and not worse.** The window *table* -- every
field a program and the compositor read and write, and the pixels -- is the
compositor's `memfd`, published as a symlink to `/proc/PID/fd` of the root
compositor. A process that is not root (or the compositor's own user) cannot
open that descriptor (`ptrace_may_access`), so it cannot map the table and
cannot be a window at all; the door carries only a content-free knock that
tells the compositor to re-read the row's fields, which only root can have
written. So the exposure is the row never freed (a dead window's pixels held,
new windows refused), not reading or writing another window's state.

**Reproduced.** Booted guest (`final-head.efi`, current main, the Canvas
desktop up):

```
# stat -c %a /run/moonwater/window.0            -> 666
# setpriv --reuid 1000 --regid 1000 --clear-groups \
      sh -c 'exec 9>/run/moonwater/window.0'    -> succeeds (a non-root
                                                   program holds the door)
# as uid 65534: head -c 16 /run/moonwater/windows -> denied (cannot map the
                                                     table: knock-only)
```

On an image built from the fix the door is `600` and the non-root open is
denied (`EACCES`).

**The fix.** `WINDOWS_DOOR_MODE` is `0600` (`src/canvas/window.c`), and
`compositor_table` makes the door and its wake with it (`src/canvas/compositor.c`).
Every window is a program a desktop session started, which is root, and the
compositor is root, so a root-only door breaks no client that can function (a
non-root program cannot map the table and so cannot be a window). A future
design that wants an unprivileged program to be a window must hand it the door
and the table as descriptors, not leave a world-writable FIFO on the machine's
shared `/run`.

**Tests that fail without the fix.**

- `desktop` lane, the M5 terminal check, two rows: `M5 a window door is
  root-owned 0600` (got `666` on the pre-fix image, `600` on the fix) and `M5 a
  non-root program cannot open a window door` (got `opened`, then `denied`).
- `checks.c` `windows_client`, row `a window door is root-only`, pins
  `WINDOWS_DOOR_MODE == 0600 && (WINDOWS_DOOR_MODE & 0077) == 0` (kit/term
  lane); it is red if the constant is put back to `0666`.
- Red-on-old shown by hand: the exact commands the M5 rows parse, run against
  `final-head.efi`, print `MODE=666` and `NONROOT=opened`; against the fix's
  image, `MODE=600` and `NONROOT=denied`.

**Still open.**

- The fallback table at `WINDOWS_TABLE` for a machine with no card
  (`compositor_table`'s no-`memfd` branch) is still made `0666`; a headless
  machine has no desktop, but it could be `0600` too, left for a follow-up.
- Reclamation is still `POLLHUP`-only. Binding a row's freeing to the owner
  pid's liveness (`kill(pid, 0)`) would reclaim a dead owner's row even if a
  squatter holds the door, and is the deeper fix should an unprivileged
  window-client design ever reopen the door to non-root. Not built.
- The mutation lane has not been run on the changed lines.
### MW-2026-010: a program of a bowl started by root is the machine's root

| | |
|---|---|
| Status | Fixed at the hardened bowl tier on the worktree branch, 2026-10-26; default tier unchanged (owner's decision, below) |
| Class | Confused-deputy / sandbox escape: a compromised bowl program (attacker 8) acts as host root |
| Attacker | 8 (a taken-over program of a bowl: a browser, a KDE component), and by the same mechanism anything a bowl runs |
| Found by | This review and, independently, agent 4, 2026-10-26 |

**What happened.** A bowl's programs run in a user namespace. `bowl_become_user`
(src/bowl.c) made the namespace with `ul_namespace_map("/proc/self/uid_map",
BOWL_USER_ID, uid, 1, ...)`, mapping the bowl user's inside id 1000 to the
launcher's *outside* id. When the launcher is root -- the Canvas terminal, the
serial console, every `/bowls/bin` launcher the machine runs, the whole KDE
session -- that outside id is 0, so the bowl program was the machine's root to
the kernel: `id -u` reads 1000 inside, but every file it creates is root's,
every file root owns is its own, and a signal it sends is root's. The
non-isolated ("fast") view also keeps the host's `/root` and `/run/moonwater`.
This was deliberate (commit `6b81fbd2`, "the machine still sees root ... so the
home, /etc, the runtime directory and the devices a compositor opens need no
other mode"), left in that commit as "the one behaviour change to decide on";
it was never reconciled with attacker 8, under whom it means a compromised bowl
program is unconfined root.

**How it was reproduced.** A disposable QEMU guest on the build box, image of
current main (`final-head.efi`) with the KDE/Alpine bowls disk, driven from the
root serial shell. As a bowl program (`bowl /bowls/alpine /bin/sh -c ...`):

    id                      -> uid=1000(user) ...
    cat /proc/self/uid_map  -> 1000 0 1          (inside 1000 == host root)
    grep CapEff /proc/self/status -> 000001ffffffffff
    od -An -tx1 /root/link.key  -> the 32 bytes of the machine's private link key
    echo ... > /root/main.moonwater.sh ; ls -ln  -> written, owner 0 0, mode 644
    kill -0 1               -> succeeds

The written `/root/main.moonwater.sh` is a root-owned, non-group/non-world
writable regular file, which passes the machine script's own validation
(test/run rows at `1-ow`/`1-gp`/`1-nl`/`1-if`) and is sourced and run as root
at the next event: full root code execution and persistence. Agent 4 reproduced
the same, reading `/root/link.key`.

**The fix (worktree branch).** At the hardened bowl tier
(`MOONWATER_STRICT_BOWL >= STRICT_TIGHT`, profile `sec_bowl_hardened` and the
locked tier) `bowl_become_user` now drops the launch to a *real* unprivileged
kernel id before it makes the namespace: it sets the supplementary groups a
desktop's devices need (`video`, `render`, `input`, `audio`, `tty` -- not
`disk` or `kmem`), `setresgid`/`setresuid` to 1000, restores `PR_SET_DUMPABLE`
(the drop cleared it, which would refuse the id-map writes), makes a user
namespace mapping 1000 to 1000 (identity), keeps that namespace's capabilities
across exec for nested launches and a browser's own sandbox (they are the
namespace's, not the host's: root is unmapped, so they reach nothing the
machine owns), and sets `PR_SET_NO_NEW_PRIVS`. The fast view binds a home the
user owns (`/home/user`, prepared 0700 before the drop) over `/root`, so the
session has a writable HOME and the machine's `/root` is out of view; the
runtime directory `/run/user/1000` is prepared as the user's (replacing the
`-> /run/user/0` symlink the mapped-root design left). It fails closed: a step
it cannot take refuses the launch, where the default tier runs it as root.
`bowl setup`, `bowl --root`, `bowl udev`, `bowl bus` and a bare `bowl ROOT`
console shell stay root inside the bowl's own tree, as before. The default tier
is unchanged, 1:1 with before.

Proven in a guest built from this branch at `sec_bowl_hardened`
(`/home/dawn/sec-1-img`): a bowl program from root reads `uid_map` `1000 1000
1`, cannot read `/root/link.key` (hidden), cannot write the machine's real
`/root/main.moonwater.sh` (its write lands in its own `/home/user`, the real
`/root` untouched), and cannot `kill -0 1`; after `bowl udev` sets the DRM nodes
to 0660 group `video`/`input`/`render` it opens `card0`, `renderD128` and
`event0`; and the KDE session's `kwin_wayland`, `plasmashell` and `kded6` run as
`user` (uid 1000) with a working `wayland-0` socket and nested launches
(`dbus-run-session` -> `startplasma-wayland`) succeed.

**Tests that fail without the fix.** `sh test/run desktop` with
`MOONWATER_BOWL_TIER=hardened` against a hardened-bowl image, three rows in
`lane_desktop` (test/run): "a bowl program started by root is a real
unprivileged kernel id, not root" (uid_map host side), "and cannot read a 0600
secret the machine keeps under /root", "and cannot signal a root process of the
machine". Built OLD (this review's `src/bowl.c` reverted to HEAD) at the same
tier (`/home/dawn/sec-1-old-img`), the same three in the same guest read `host
uid 0`, `READ`, `CAN` -- red; built from the fix they read `nonzero`, `hidden`,
`refused` -- green. The lane's existing weston rows ("finds the screen", "draws
its shell: a panel and a body, neither black") run weston as the bowl user and
so also cover that the confined compositor still draws. The rows are gated by
`MOONWATER_BOWL_TIER`, as the firewall and usb lanes gate their tiers, because
the default tier is intentionally 1:1 with before.

**What is still open.**

- **Owner decision (behaviour change for legitimate users).** The confinement
  is at the hardened bowl tier only; the default tier still runs a bowl program
  started by root as the machine's root, by the owner's deferred decision from
  `6b81fbd2`. Promoting it to the default would move a desktop session's config
  from the machine's `/root` into `/home/user` and could affect a setup that
  reads `/root` from inside a bowl. Recommended to promote once the full KDE
  session (seat-managed, via `lane_desktop` with a network) is confirmed to
  draw at the hardened tier.
- The full `lane_desktop` weston draw at the hardened tier was not run offline
  (base.img has no weston/seatd and the lane installs them over the network);
  the building blocks were verified by hand (device-node access for the dropped
  id, kwin/plasmashell running as 1000 with a Wayland socket). KWin's "Failed to
  open drm node" in a hand-run session was the absent seat manager, not the id
  change.
- The `moonwater security packages` and `sudo` switches (coordinator, API on
  main at `12f31f6b`) are enforced separately; this entry is the id drop only.

### MW-2026-011: `moonwater security packages off` is enforced in the bowl launcher

| | |
|---|---|
| Status | Enforced on the worktree branch, 2026-10-26 |
| Class | Hardening control (attacker 8): a bowl's programs running the distribution's package manager |
| Related | `12f31f6b` (the switch, its settings entry, `security_switch_on`) |

**What this is.** The owner's `packages` switch (`12f31f6b`) says whether a
bowl's programs may run the distribution's package manager -- on by default, off
(and refused as on) at the bowl's tight tier. The switch, its publishing to
`/run/moonwater/security` and the accessor `security_switch_on` landed on main;
this is the enforcement half in `bowl.c`. A package manager, run in a bowl's
isolated view, is root in the bowl's own system tree and can install or replace
anything in it -- a persistence and tampering surface a taken-over program of a
bowl (attacker 8) should not reach once the owner has closed it.

**The enforcement.** `bowl_main` (src/bowl.c), before any namespace is entered,
refuses a launch that is a known package manager (by executable name,
`bowl_needs_isolated`, with `zypper` added) or that asks for a root-in-the-tree
view (`--root`, `--isolated`, an auto-isolated manager) when
`security_switch_on("packages")` is false: "the package manager is off for the
programs of a bowl". It is asked host-side on purpose -- a fast program's view
keeps the host's `/run`, so a program that reaches `bowl` by its launcher reads
the machine's switch, not a bowl's own tmpfs `/run` (which would answer the
default). `bowl setup` and `bowl profile`, the owner's own host actions, are
dispatched above this point and stay allowed.

**Tests that fail without the fix.** `sh test/run desktop`, two rows in
`lane_desktop` (test/run): with `moonwater security packages off`,
`bowl /bowls/alpine /sbin/apk --version` is refused; with it on, `apk` runs and
prints its version. Proven in a guest with the Alpine bowl: on an image built
from this, packages off refuses apk and packages on runs it
(`apk-tools 3.0.6-r0`); on an image with the gate removed (12f31f6b present, so
the switch exists and publishes), packages off still runs apk -- red.

**Still open.** The name check does not catch a package manager copied to
another name (a canonical-path check in the bowl was not added; at the hardened
tier a renamed manager run in a fast view is the unprivileged id of MW-2026-010
and cannot write the root-owned tree anyway, and at the default tier this is a
residual). The `sudo` switch's enforcement (the CLI's own root check, which must
distinguish a bowl's namespace-root from the test harness's `unshare -Urmnu`) is
a separate change in `host.c` and is not in this entry.

### MW-2026-042: a bowl's guest could have the host's files copied into its own configuration

| | |
|---|---|
| Status | Fixed on the worktree branch, 2026-10-26; awaiting cherry-pick to main |
| Class | Link following: a path inside a guest tree resolved by the host, read and written into the guest |
| Attacker | A guest: a bowl archive from a mirror, or whatever runs as root inside a bowl, that plants a link at one of the files the bowl rewrites |
| Reachable | `bowl --isolated ROOT ...`, `bowl setup`, the landing of a tree (`bowl_configure`, `bowl_write_resolv`), src/bowl.c |

**What happened.** The bowl rewrites a guest's `/etc/hosts` (an isolated entry
keeps the guest's own and adds the machine's line), `/etc/pacman.d/mirrorlist`,
`/etc/pacman.conf`, `/etc/apk/repositories` and the Nix seed, and reads each
before it writes. The reads joined the root onto the path (`/bowls/x` +
`/etc/hosts`) and gave the string to `file_slurp` or `file_read_once_at`, so
the *host* resolved it. An absolute link in the guest (`/etc/hosts ->
/root/wifi`, `/etc/shadow`, `/root/link.key`) named the host's file. The write
is safe (the parent is opened without following a link and the new file is
renamed over the name), but what it wrote was the host file's first four
kilobytes with the machine's line after it: the host's file, in a copy of mode
0644 inside the guest, readable by every program in the guest. The same read
was a blocking open, so a FIFO at the name held the verb.

**Reproduced.** `/bowls/x/etc/hosts -> /root/hostsecret` (a host file holding
`secret-from-the-host`), then `bowl --isolated /bowls/x /bin/true`: the guest's
`/etc/hosts` reads `secret-from-the-host` and `127.0.1.1 box`. With a FIFO at
the name the run ends at its limit (124). Nothing else was needed: a guest
that can make a link in its own tree.

**The fix.** `bowl_slurp_in_root` opens the path with `bowl_open_in_root`
(absolute links resolve inside the guest, nothing climbs above it: the rule
`bowl_has` and the program lookups already keep), nonblocking, and reads it
only when it is a regular file. The six reads use it with `file_slurp`'s
capacity. A name the guest does not have inside itself is a file that is not
there. A hosts file past the room it is read into is no longer written back
cut (it is left as it is).

**Tests that fail without the fix.** The cli lane (`sh test/run cli`,
`--harness moonwater_cli`), the rows after "a FIFO at /etc/resolv.conf": the
guest's hosts file holds no line of the host's and starts with the machine's
own `127.0.0.1 localhost`, and the FIFO run does not end 124. Red on the parent
shell, green after. Commits: fdbd44d0 (the read; aab14b5a on the worktree branch), 10773ac5 (the cut write).

**Still open.** The other reads of the guest are in-root already
(`bowl_open_in_root`: programs, the unpacked archive's markers); the writes
open the parent without following a link. The bowl's configuration files are
read once and written once, with no lock against a guest that swaps a
directory for a link between the two; the write's parent is opened without
following, so the swap can only send a write to a different name inside the
tree it already owns.

### MW-2026-043: `bowl profile desktop remove` could delete a host file through a link a guest made

| | |
|---|---|
| Status | Fixed on main, 2026-10-30 (f889784b); the FIFO half in 64cb4690 |
| Class | Link following: a path inside a guest tree resolved by the host, here for removal and append |
| Attacker | A guest: whatever runs as root inside a bowl, or a bowl archive that plants a link at a profile's marker |
| Reachable | `bowl profile desktop remove` and the install of a profile (`bowl_profile_*` in src/bowl.c), run by root on the host |

**What happened.** A bowl profile keeps a marker in the guest's tree (the
desktop profile's `/root/desktop`). The marker's path was joined onto the
bowl's root and handed to the host's open, read and remove, so the host
resolved it. A guest that made `ROOT/root/desktop` an absolute link to the
host's `/root/desktop` (the file that says the desktop is on) had `bowl
profile desktop remove` delete the host's file; an install appended to it. The
same class had two blocking opens of guest files (`/etc/passwd`, the bus
service files): a FIFO there held `bowl bus run` and `bowl bus` for ever
(64cb4690).

**The fix.** The marker is opened, read and removed inside the bowl's root
(`bowl_open_in_root`: absolute links resolve inside the guest, nothing climbs
above it), nonblocking, and a FIFO or any file that is not regular is not a
marker. The guest's links stay in the guest.

**Tests that fail without the fix.** The cli lane's bowl rows: with the link in
place the parent shell deletes the host's `/root/desktop` and the fixed shell
keeps it `on`; the unit rows (bowl 1506/1506, tight 1508/1508); the FIFO rows
ended at their limit (124) on the parent and return at once after.

**Related.** MW-2026-042 is the same class on the guest's configuration reads.

### MW-2026-070: a Waterlink member paired in the half second after its group was taken back

| | |
|---|---|
| Status | Fixed on the worktree branch, 2026-10-30; awaiting cherry-pick to main |
| Class | Use after revocation through a race (CWE-362): the listener acted on its cached copy of a group after the authoritative record was removed or changed, with nothing holding the change back until the copy was read again |
| Attacker | (8) a machine that was paired through a group and is being put out of it, or anyone who holds the group's old secret or a code taken back |
| Reachable | src/waterlink/nearby.c `link_pair_keep`, from `link_server_initiation` for every member's greeting |
| Moonwater exposure window | 2026-09-23 15:17 +02:00 (`a4d6fb80`, group pairing) to 2026-10-30 12:55 +01:00 (`082c7023`): 36 days 22 hours 38 minutes |
| Fixed by | `082c7023` |

**How it was found.** The class review for CVE-2026-98432 (Linux IPv4 TCP:
a connection request's IP options buffer handed to the accepted socket by
pointer and freed while another CPU answering a retransmitted SYN still read
it). This is not that bug: it is the class's general form in Moonwater's own
code, an object one side frees while another side still acts on its own
reference to it, with no grace period between them. No upstream timeline
applies.

**What happened.** The listener keeps a copy of `/root/link.groups` in
`link_nearby` and reads the file again at most twice a second
(`link_nearby_reload`). `link_pair_keep` decided from that copy whether the
group a greeting opened was still open, and gave a new member the copy's
grants. Every command that changes the groups file (`link group`, `link group
leave`, `link pair` and its code taken back) does it under the peers lock and
returns at once. So for up to half a second after a command returned, the
listener paired by what the command had just taken away:

- `link group leave NAME forget` removes the group, then removes every machine
  it paired, and prints how many. A member greeting in the window (a member
  being put out greets as fast as it likes; each greeting needs only a newer
  stamp) was written back to `/root/link.peers` with the group's grants. The
  record stays after the listener reads the file again, since nothing removes
  a member of a group that is gone: `forget` silently did not forget.
- `link group NAME SECRET allow GRANT...` that drops a grant (MW-2026-040)
  takes it from the members, but a member new in the window was given the
  copy's wider grants, for good.
- `link group NAME NEWSECRET` (a secret that leaked, rotated) still let the
  old secret pair a new member in the window.
- A pairing code the waiting machine took back (`link_pair_close`, after
  "stopped, and the code no longer works") still paired a machine in the
  window.

**Reproduced.** CHECK_waterlink_service drives the real command and listener
functions: it pairs a member, runs `link_group_leave("office", true)`, and
delivers the member's next greeting to `link_server_initiation` before the
listener reads the file again; likewise a narrowed record, a re-keyed record,
`link_pair_close` on a code and a groups file at 0644. On the parent nearby.c
the member is back in the peers file and greeted back each time. A concurrent
stress (scratch copy of the check, not committed) ran the command side in a
forked process -- join, wait 0.7 s, `link_group_leave(..., true)`, wait 1.2 s
past the listener's next look, count members left -- against this process
running the real `link_nearby_reload` and greeting as the member as fast as it
could, in its own user, mount and network namespace, built with
`MW_UBSAN=1 MW_HARDEN=1` flags, 180 s each: the parent nearby.c kept a
forgotten member after 95 of 95 cycles (344,377 greetings); the fix after 0 of
95 (350,048 greetings), with no sanitizer trap in either.

**The fix.** The copy now only says which keys a greeting may open.
`link_group_held` reads the record with the copy's key and namespace from the
groups file, under the peers lock `link_pair_keep` already holds, and the open
check (code flags, expiry, expected name) and the new member's grants come
from that record; `DONE` in either the file or the copy closes a code, since
the copy is set first and the file write may fail. A group the file no longer
holds, or a file that cannot be read (as the listener's next look would also
treat it), pairs nobody and moves nobody. The cost is one read of a file of at
most 1 KiB per greeting that reaches pairing, after its handshake.

**Tests that fail without the fix.** `CHECK_waterlink_service`
(`sh test/run waterlink`, the service half), `group_revocations`:
- `sec: a group left with its machines forgotten takes none of them back
  before the listener reads the file again`
- `sec: a member new to a group narrowed since the listener read it is given
  what the group gives now, not what it took back`
- `sec: a group given another secret is opened by the old one no more, before
  the listener reads the file again`
- `sec: a code taken back lets nobody in, before the listener reads the file
  again`
- `sec: a groups file that cannot be read pairs nobody`

Box run (`/home/dawn/handoff-red`, `/home/dawn/handoff-fix`, x86_64): parent
nearby.c with the new checks 1000 checks, 5 failures (the five above); the fix
1000 of 1000, and 1000 of 1000 again built with the `MW_UBSAN` + `MW_HARDEN`
flags and with `MW_UBSAN` + `-ftrivial-auto-var-init=pattern`. The `greetings`
check now writes its group to the file as the code and freshness checks did.

`waterlink_pre_fuzz` (`python3 test/differential.py --harness
waterlink_pre_fuzz`, in the waterlink lane): its lift reads the groups file
through a `link_groups_read` stand-in over the driver's own copy, and a
greeting's mode 64 takes the group out of that copy after the listener's was
set. The invariant `a group the file no longer holds let a machine in` aborts
the parent nearby.c on the new seed `groups_taken_back_since_read.bin`; with
the fix, 21 seeds under libFuzzer ASan/UBSan are clean.

**Still open.** The listener still greets other members from its copy for up
to half a second after `link group leave` (`link_pair_begin`): that offers
this machine to them, which they accept by their own groups, and gives them
nothing here. A session already open when a member is forgotten ends within a
second (`link_sessions_granted`), as for a peer removed by name. The mutation
lane has not been run on `link_group_held`.

### MW-2026-204: every bowl read the keyboard through its raw HID node, and a granted bowl through the input group

| | |
|---|---|
| Status | Fixed on main, 2026-11-18 (COMMIT_BOWL) |
| Class | Device exposure: an input device's raw reports readable by a sandboxed program |
| Attacker | 8 (a taken-over program of a bowl), and any bowl program on the hardened tier the input grants name |
| Found by | The game-controller pass (agent "controllers"), 2026-11-18, on box |

**What happened.** A bowl's view keeps the machine's `/dev`. Its `/dev/input`
was masked and `/dev/uinput` bound to `/dev/null` (`bowl_input_mask`), but the
raw HID nodes were left alone: `/dev/hidraw0` and `hidraw1` on box are the
Keychron keyboard's interfaces, 0600 root, and a bowl program on the default
tier is root to the kernel (MW-2026-010), so `bowl /bowls/alpine sh -c 'exec
3</dev/hidraw0'` opened it, and its reads are the key reports as typed.
`/dev/uhid` (not on box's kernel) would have let one make a HID device of its
own. Separately, a bowl the input grants named (`/etc/moonwater/input-bowls`,
the steam profile's) was given the input group, gid 104, whose nodes are every
event node of the machine, the keyboards' included: on the hardened tier,
where the bowl's user is a real uid, that group was the whole grant and the
keyboards came with it. The mask itself is a mount the bowl's own namespace
owns: `umount /dev/input` inside any bowl takes it away (checked on box).

**The fix.** Every bowl's view has each `/dev/hidraw*` and `/dev/uhid` bound
to `/dev/null` with the rest of the mask (`bowl_hidraw_mask`). A granted bowl
gets no input group any more: a keeper process of the machine's root, started
by the launch before the id drops (`bowl_pad_keeper`), enters the bowl's mount
namespace and makes `/dev/input` a tmpfs of its own holding a node, owned by
the bowl's user, for each pad, joystick and accelerometer (`window_input_game`)
and js node; binds a node of the user's over each game controller's hidraw
node (report descriptor Joystick, Gamepad or Multi-axis with no keyboard,
keypad, pointer or mouse collection, or Valve's 28de) and `/dev/null` over the
rest; and binds a node of the user's over `/dev/uinput`. It follows the
kernel's uevents for the life of the namespace, so a pad plugged in later and
the pad Steam Input makes appear (92 us from `UI_DEV_CREATE` to the game
holding it, on box). On the hardened tier the user owns those nodes only, so a
mount it takes away leaves the machine's nodes, root's and gid 104's, closed to
it. On the default tier the bowl is still the machine's root (MW-2026-010's
owner decision): the masks there keep programs that do not mean to read the
keyboard from it, and a program that means to can remove them.

**Tests that fail without the fix.** On box, an ungranted scratch bowl: the
image's shell shows `/dev/hidraw0 f2:0`, the fixed one `1:3`; a granted one
lists only the pad's `event`/`js` nodes and `.moonwater`, with every hidraw
node `1:3` and `/dev/uinput` `10:223` owned by the bowl's user. The bowl check
rows (pad bits, report descriptors, uevent fields, the Steam session's SDL
words): 1661 checks and 1 failure, the vgem probe's row, which fails on main
too (1650 and 1).

**Open.** A hidraw node made after an ungranted bowl started is not masked
(the default tier's root opens it; the hardened tier's user cannot). The
`input` lane's granted rows now go through the keeper; not run on a booted
image in this pass.

### MW-2026-205: the desktop session wrote the KDE bowl's PAM file by the host's path

| | |
|---|---|
| Status | Fixed on main, 2026-11-18 (the commit that adds this entry) |
| Class | Link following: a path inside a guest tree resolved by the host, here for a write as the host's root |
| Attacker | A guest: whatever runs as root inside the desktop's Alpine bowl (a package's install script), which can put a link at `/etc/pam.d/kde` |
| Reachable | Every start of the desktop profile's session (`bowl_desktop_session` in src/bowl.c), run by the host's root |

**What happened.** The session made the KDE screen locker's PAM file with a
shell redirect on the host: `printf '...' > /bowls/alpine/etc/pam.d/kde`. The
host's shell resolved that path, so a link a guest left at the name was
followed out of the bowl, and the next desktop start wrote three PAM lines
over any file of the machine the link named (a host file truncated and
rewritten as root). Found by the userspace design survey (2026-11-18), the
same class as MW-2026-043.

**The fix.** The file is written inside the bowl's own view, as its root
(`bowl /bowls/alpine /bin/sh -c "... > /etc/pam.d/kde"`): a link there resolves
in the guest, to nothing the bowl's own programs could not write already. A
check row holds the line to that shape, and a new row holds every profile's
session to no write into a bowl by the host's path (`> /bowls/`, `>> /bowls/`,
`tee /bowls/`).

**Tests that fail without the fix.** CHECK_bowl's rows "The desktop session
gives the KDE locker a PAM file ... in the bowl's own view" and "No profile's
session writes a file into a bowl by the host's path": the parent's line holds
`> /bowls/alpine/etc/pam.d/kde`, which both reject (1677/1677 with the fix,
in box's build bowl).

**Related.** MW-2026-043 (the desktop profile's marker removal through a guest
link).

**Since.** The desktop profile is gone (2026-11-18, the KDE removal: Moonwater is
Canvas first): `bowl_desktop_session`, its PAM line and the two check rows named
above were removed with it. The row that holds every profile's session to no
write into a bowl by the host's path stays, and covers the profiles left.

### MW-2026-206: a terminal's reply to a query echoed the name the program asked for into the shell's input

| | |
|---|---|
| Status | Fixed on main, 2026-11-22 (`d5961ebe7`) |
| Class | A terminal reply that echoes program-chosen text into the input of the shell behind it (XTGETTCAP, DCS `+q`) |
| Attacker | Any program whose output reaches a terminal window: a hostile file a person prints with `cat`, or a remote host over `ssh`. Output is enough; no input is needed |
| Reachable | src/canvas/term.c `dcs_answer`, the `+q` branch, in the Canvas terminal. The reply is written to the shell's standard input, and `answering()` is only a room check on that buffer, so the branch is always reached |

**What happened.** The reply to a DCS `+q` query was `ESC P 0 + r`, then the
requested name raw, then ST. The name is bytes the program chose; `osc_finish`
accepts printable bytes (0x20 to 0x7e) and bytes from 0x80. The reply reached
the shell as typed input with no newline, so the text sat pre-typed at the
prompt and ran only when the person pressed Enter. The echo was written in
`69e8855bd` (2026-11-10, "terminal: answer XTVERSION, DECRQSS and XTGETTCAP").

**The fix.** An unknown name gets the bare `ESC P 0 + r ESC \` reply the
protocol defines, with no name in it (`d5961ebe7`, in `dcs_answer`).

**Tests that fail without the fix.** `check_term_parameters` in
test/checks/apps.c, the row "term hostile: an XTGETTCAP for a name we do not
answer is 0+r with no echo of the name". It feeds `DCS +q rm -rf x ST` and
requires the bytes to the shell to be exactly `ESC P 0 + r ESC \`. The row has
not been run: CHECK_terminal does not build on main yet (the gate's repair is
pending), so neither the fixed nor the unfixed result is measured.

**Related.** `69e8855bd`, the commit that added the reply.

### MW-2026-207: any process named osk was granted the on-screen keyboard's keys

| | |
|---|---|
| Status | Fixed on main, 2026-11-22 (`dfc753acc`, with `b5fc4689e`) |
| Class | Identity by name: the keyboard role went to a process whose executable inode and name matched the on-screen keyboard's, not to the keyboard the launcher started |
| Attacker | Root only. The window table is mode 0600 (`WINDOWS_MODE`, src/canvas/window.c), and a process that can write it can already inject input through uinput. The role sends its keys into the focused window |
| Reachable | src/canvas/compositor/manage.c `compositor_osk_is`, and `compositor_take_first`, which keeps `WINDOW_KEYBOARD` on a row only through it |

**What happened.** `compositor_osk_is` accepted a row's pid when its
`/proc/PID/exe` had the same inode and device as the compositor's own
executable, and its `/proc/PID/comm` was `osk`. The on-screen keyboard is
compiled into that same binary (src/sh/shell.c includes ui/osk.c), so both
tests hold for any process that runs the moonwater binary under the name osk:
a symlink named `osk` (Linux takes `comm` from the path given to execve), or
`prctl(PR_SET_NAME, "osk")` from any moonwater process. The granted row then
drained the key ring and posted each key to the focused window. Both routes
were read from the code; neither was run on the box. The check was introduced
by `e50cb36b2` (2026-11-04, "the keyboard flags count only from the on-screen
keyboard's own process"). A Wayland or X client cannot reach it: the shim
writes the table, not the client.

**The fix.** The grant takes a row only when its pid is the one the launcher
recorded at its fork (`osk_pid`) and `windows_owner_ok` holds for the claim the
compositor took when the row opened (`dfc753acc`). `windows_owner_ok` refuses
a pid that changed or was reused, since a new process has a new start time.
The keyboard's child records its own pid in the table before it execs
(`b5fc4689e`), so the recorded pid is on file before the keyboard can claim its
row. The name and the inode are no longer read.

**Tests that fail without the fix.** None. `dfc753acc` adds no check row, and
the row the draft describes (a test process with comm `osk` and an exe symlink
named osk must not get WINDOW_KEYBOARD) is not written. The compositor_hand
section of the check suite segfaults at HEAD (exit 139), so the row could not
run in any case.

**Related.** MW-2026-202 (a key a program made was the same to a window as a
key the person pressed), the class this grant fed. `e50cb36b2`.

### MW-2026-208: a font's multiple substitution wrote the string it read, so a line showed the wrong glyphs

| | |
|---|---|
| Status | Fixed on main, 2026-11-22 (`fb71920cd`) |
| Class | Correctness on hostile input: a substitution with no output buffer wrote its results into the string it was reading. No write lands outside the string |
| Attacker | Whoever supplies a font face that a program lays text with: a font file a person installs or opens |
| Reachable | src/canvas/font.c `font_gsub_apply`, kinds 2 (multiple), 3 (alternate) and 4 (ligature), reached from the reverse branch of `font_apply_string` (a type 7 extension whose first subtable is a type 8 reverse chain) |

**What happened.** A reverse-chain lookup runs its subtables with no output
(`s->output` is false), so `font_output_glyph` wrote to `s->out`, which in that
branch is the input `info[]`. A multiple substitution (kind 2) or a ligature
(kind 4) overwrote glyphs it had yet to read. The writes are bounded by the
string, so the damage is the wrong glyphs laid for that face. The path was
introduced by `72ba74c80` (2026-11-04, the right-to-left text engine).

**The fix.** Kinds 2, 3 and 4 are refused where there is no output
(`if (!s->output || ...)`, `fb71920cd`), so a reverse chain takes only single
substitutions, which replace one glyph in place.

**Tests that fail without the fix.** CHECK_font in test/checks/font.c, the rows
"reverse: a multiple substitution is refused where the string is not output"
and "reverse: the glyph it reads is left alone". The draft's mutant run, with
the guard taken out, failed 2 of the 321 font rows; I did not re-run it.

**Related.** `72ba74c80`, the commit that added the reverse branch.

### MW-2026-209: a text line with many combining marks overran its layout buffer

| | |
|---|---|
| Status | Fixed on main, 2026-11-22 (`71b7829bf`) |
| Class | Out-of-bounds write: a laid line's shown bytes were copied past the end of their buffer, over the layout's own fields |
| Attacker | Whoever writes a text file that a person opens in an editor, a code view or a Files text view |
| Reachable | src/canvas/ui/ui.c `ui_text_layout_line`, the copy of each cluster's shown bytes. Every text area and code view lays out its visible lines, and in wrap mode every line |

**What happened.** The shown bytes of a laid line sit in `shown[UI_TEXT_CLUSTERS * 8]`
inside the static `ui_text_lay` (the buffer was made in `3eab5d74a`,
2026-10-30, "Text widgets over the engine"). A cluster can show up to 32 bytes,
and a line lays out up to 2048 clusters. A line of 2048 clusters with four
combining marks each shows 2048 times 9 bytes, which is 18432 against a buffer of
16384. The copy ran on into `shown_length` and `count`, which follow the buffer
in the same struct, so the copy corrupted its own write index.

**The fix.** The layout stops before a cluster that would pass the buffer's end
(`if (l->shown_length + shown_size >= sizeof(l->shown)) break;`), so the rest of
a longer line is not laid out (`71b7829bf`).

**Tests that fail without the fix.** `check_kit_text_lines` in test/checks/kit.c,
called from test/checks/apps.c and added by `71b7829bf`. It lays out 2048
clusters of an `e` and four U+0301 and requires `shown_length` below the
buffer's size, `count` at most `UI_TEXT_CLUSTERS`, and a NUL after the shown
bytes. The row has not been run: test/checks/settings.c does not compile on
main (the gate owns it), so it was not run against the old ui.c either.

**Related.** `3eab5d74a`, the commit that sized the buffer.

### MW-2026-210: the touch trace log was created world-readable

| | |
|---|---|
| Status | Fixed on main, 2026-11-22 (`53b9bc6d1`) |
| Class | File permissions: a debug log of touch events and the kit's decisions was created mode 0644 |
| Attacker | Any local account, while the trace switch file `/run/moonwater/touch-trace` exists (root creates it) |
| Reachable | src/canvas/window.c `window_trace_write`, both `openat` calls that create `/run/moonwater/touch-trace.log` |

**What happened.** The trace log was opened with `O_CREAT` and mode `0644` from
`b5ce32101` (2026-11-04, "touch trace: a file switch writes the touch events and
the kit's decisions to /run/moonwater/touch-trace.log"), so any local user could
read the trace while the switch was there. The switch is a debug switch and is
off by default.

**The fix.** Both opens create the file with mode `0600` (`53b9bc6d1`). The mode
applies only when the file is made, so a log already on disk keeps the mode it
has.

**Tests that fail without the fix.** None. `53b9bc6d1` adds no check row. The
draft's check, a stat of the created log for mode 0600, is not written.

**Related.** `b5ce32101`, the commit that added the trace.

### MW-2026-211: a client past 65,536 syncobj timelines aliased timeline 0

| | |
|---|---|
| Status | Fixed on main, 2026-11-22 (`02be8f63b`) |
| Class | Integer truncation: a 16-bit slot index wrapped, so one timeline's points and releases were applied to another |
| Attacker | Any program that can open `/run/moonwater/wayland-0`, which is mode 0666. Its effect reaches the client's own timelines and fences only |
| Reachable | src/canvas/wayland.c `wayland_syncobj_request` (import_timeline), the surface's acquire and release point setters, `wayland_syncobj_check` and `wayland_syncobj_take`, and the buffer's release timeline |

**What happened.** The timeline index was kept in `unsigned short` fields
(`pending_sync_acq_slot`, `pending_sync_rel_slot` and `rel_timeline`, added in
`488fe99ce`, 2026-11-14), and `import_timeline` allocated timelines with no cap.
Past index 65535 the index wrapped to 0 in those fields, while the reference
counts used the full index. A client's acquire or release point could then land
on timeline 0, so a live handle could be dropped early or a release signalled
on the wrong timeline. The reach was the client's own timelines and fences; the
draft found no handle of another client reached.

**The fix.** An import past index 0xffff is refused and its timeline freed
(`02be8f63b`, in `wayland_syncobj_request`).

**Tests that fail without the fix.** `test_syncobj_timeline_cap` in
test/checks/wayland.c: 65536 imports must succeed and the 65537th must raise one
client error. Without the cap the 65537th succeeds. The row has not been run:
the wayland check build does not link on main (mremap and musl link errors in
test/checks, which the gate owns).

**Related.** `488fe99ce`, the commit that added the fields.

### MW-2026-212: a chain of subsurfaces had no depth limit, so one client could overflow the compositor's stack

| | |
|---|---|
| Status | Fixed on main, 2026-11-22 (`5e73b8e0c`) |
| Class | Unbounded recursion over a client's object graph: flatten and the subsurface walks recurse once per level |
| Attacker | Any program that can open `/run/moonwater/wayland-0`, which is mode 0666 |
| Reachable | src/canvas/wayland.c `wayland_subcompositor_request` (get_subsurface, which refused only a cycle), `wayland_flatten`, `wayland_sub_apply_children`, and the layer walks (`wayland_layers_walk`, `pick_node`) |

**What happened.** A subsurface could hang from any surface that was not a
cycle, so a client could build a chain as deep as its surfaces allowed, and the
walks that draw and route a window's picture recurse once per level. The
recursion came in with subsurfaces, in `f8a5c5b8f` (2026-11-03, "Wayland
subsurfaces: wl_subcompositor and wl_subsurface in the shim"): its
`wayland_flatten` recurses, and its get_subsurface checked only for cycles. The
draft named `e70ccdb13` (2026-11-14) as the introduction; that commit changed
the recursion's arguments, but the recursion itself dates from `f8a5c5b8f`. A
deep enough chain overflows the compositor thread's stack, and so takes the
whole compositor down with one client. The draft did not drive a chain to that
depth, so the depth at which the stack runs out was not measured.

**The fix.** An attach is refused when the parent's level, plus one, plus the
subtree's height, passes `WAYLAND_SUB_LEVELS` (32) (`5e73b8e0c`).

**Tests that fail without the fix.** `test_subsurface_depth` in
test/checks/wayland.c: a chain of 39 subsurfaces must give exactly one client
error, at the 33rd attach. Without the cap there is no error. The row has not
been run (the wayland check build does not link on main).

**Related.** `f8a5c5b8f`, the commit that added the recursion.

### MW-2026-213: a client's far-future commit stamp held its own stream for as long as it liked

| | |
|---|---|
| Status | Fixed on main, 2026-11-22 (`6aec4587e`) |
| Class | Unbounded client time: a commit stamp was stored as given and held the client's stream until that time |
| Attacker | Any program that can open `/run/moonwater/wayland-0`. The effect is on its own surface and stream |
| Reachable | src/canvas/wayland.c, the commit timer branch for `wp_commit_timing` `set_timestamp` (the stamp was stored with no bound), and `wayland_timing_wake`, which turns the stamp into a hold |

**What happened.** `set_timestamp` stored any stamp, billions of seconds ahead,
and the compositor held that client's commits until it. Only the client's own
surface and stream froze, and its stash filled, so this is self-denial of
service; the draft found no other client held. Introduced by `c51df5212`
(2026-11-04, "wayland: wp_fifo and wp_commit_timing, each kept per window for
the compositor to read").

**The fix.** A stamp more than one second ahead is clamped to one second ahead
(`6aec4587e`).

**Tests that fail without the fix.** The hostile block in test/checks/wayland.c
after the vblank check: a stamp 4.3e9 seconds away must be due within 1100 ms.
The row has not been run (the wayland check build does not link on main).

**Related.** `c51df5212`, the commit that added the stamp.

### MW-2026-214: the compositor drained an on-screen keyboard's key ring up to a head the writer set, with no bound

| | |
|---|---|
| Status | Fixed on main, 2026-11-22 (`12211a8ae`) |
| Class | Unbounded loop over a table field: the drain of the keyboard's key ring ran from the tail to the head, one key per step, and the head was whatever the writer last stored |
| Attacker | A writer of the window table: the keyboard row's own process, or a process with CAP_SYS_ADMIN that maps the table (root; the table is mode 0600 and TABLE_GET needs CAP_SYS_ADMIN, MW-2026-050). The same trust as MW-2026-207 |
| Reachable | src/canvas/compositor/manage.c `compositor_osk_read`, the drain, which runs on the compositor thread. The writer's own bound is in src/canvas/window.c `windows_keyboard_send`, which a writer that skips it does not have |

**What happened.** `compositor_osk_read` drained `while (osk_tail != osk_head)`,
posting each key to the focused window. The head is an unsigned counter the
writer stores, so a head far ahead made the compositor thread post as many
keys as the distance before it did anything else. A well-behaved writer never
gets more than `WINDOWS_OSK` keys ahead: `windows_keyboard_send` refuses a key
when `head - tail >= WINDOWS_OSK`. Only a writer that skips that check can make
the distance large. The drain was introduced by `bc336a207` (2026-11-04, the
on-screen keyboard as a kit app).

**The fix.** When the ring is more than `WINDOWS_OSK` keys ahead, the tail is
moved to `head - WINDOWS_OSK`, so only the newest keys are drained
(`12211a8ae`, two statements in `compositor_osk_read`).

**Tests that fail without the fix.** None. `12211a8ae` adds no check row.

**Related.** MW-2026-207 (the keyboard role whose ring this is). `bc336a207`,
the commit that added the drain.

### MW-2026-215: the compositor opened a clipboard offer's fd through a pid the window table holds, which a table writer sets

| | |
|---|---|
| Status | Fixed on main, 2026-11-22 (`16e74328d`, `c8678e509` for the compositor's opens; `40d3d77d9` for the seal; `35257a5b3` for the row that gates it). Closed: the residual is accepted under the root-only model (below) |
| Class | Confused deputy: the compositor opened `/proc/PID/fd/N` for a clipboard offer or a drag, with PID read from the table rather than the compositor's own |
| Attacker | A writer of the window table: root, or a process with CAP_SYS_ADMIN that maps the table (MW-2026-050). The file it names must be a regular file that passes the clipboard seal and trailer checks |
| Reachable | src/canvas/compositor/manage.c `compositor_clip_open`, called from `compositor_clip_set_memfd` (a client's clipboard offer by fd) and `compositor_dnd_name_ext_types` (a drag's offered type); src/canvas/wayland_host.c, the drag pull |

**What happened.** `compositor_clip_open(pid, fd)` took `pid` from
`table->clip_pid`. The compositor writes that field itself when it starts
(manage.c `compositor_clip_start`), but any writer of the table can change it.
An offer that named fd N then opened `/proc/<pid>/fd/N` of another process: the
compositor, as root, took that process's regular file and kept it as the
clipboard if it had the clip seals and held valid UTF-8 text with the trailer.
So the reach is another program's clipboard copy, not an arbitrary file. The
open was introduced by `76914efe6` (2026-10-30, the clipboard as an OS service
of the compositor's).

**The fix.** The compositor keeps its own pid in `compositor_clip_self`, set in
the same statement that writes the table's copy, and opens its offers and its
drag pull through it (`16e74328d`, `c8678e509`). The table's copy is still
written, for the clients that read it.

**Closing.** The four reads (`windows_clip_read_type`, `windows_drag_types`,
and `host_clip_types` and `host_clipboard` in src/sh/host.c) all go through
`windows_clip_map`, which requires the seal rule (`40d3d77d9`): an unsealed or
tampered clip is refused. The table is root-only (0600). A writer of the table
can choose which sealed clip a paste reads, by writing `clip_pid`. The seal
rule means the clip read cannot be tampered with, and the read is limited to a
file sealed against write, grow and shrink. This is inside the root-only model;
it is accepted, not fixed.

**Tests that fail without the fix.** `35257a5b3` adds the row `te_clip_seal_gate`
(test/checks/canvas.c), which checks that a clip read is refused when its file is
not sealed. It compiles; it has not run on the box, because CHECK_canvas exits
139 on main (a harness failure, the gate's). `16e74328d` and `c8678e509` add no
check row.

**Related.** MW-2026-050 (who may map the table). `76914efe6`, the commit that
added the open through the table's pid.

### MW-2026-216: a spawn that raced a tracer's or a seccomp filter's arrival could start a child the watch did not see

| | |
|---|---|
| Status | Fixed on main, 2026-11-22 (`45c4d3265`). A narrower residual is open (below) |
| Class | Time of check to time of use: the watch check (is the caller traced or under a seccomp filter) ran once, before the blocking user copies and the mutex wait, and the child was cloned after them |
| Attacker | A program a supervisor watches (traced, or under a filter) that spawns while the watch is being applied. `/dev/spark` is mode 0666 and the spawn ioctl needs no capability, so any local program can make the call; the watch is what it gets around |
| Reachable | src/moonwater/spark.c `do_spawn` (SPARK_IOCTL_SPAWN, dispatched from src/moonwater/core.c `device_ioctl`), and `spawn_enter`, the child's entry before `execve`. The child is cloned with `CLONE_UNTRACED`, so it is never traced by its parent's tracer |

**What happened.** `d02f1e08d` (2026-11-04, "spark: a caller a seccomp filter or
a tracer watches is refused SPARK_IOCTL_SPAWN") refuses the spawn ioctl to a
watched caller, so the shell forks and execs instead and the child stays under
the watch. The check ran at the top of `do_spawn`. Between it and the clone,
`do_spawn` copies the arguments and the environment from user space and waits on
a mutex. A tracer that attached, or a TSYNC seccomp filter applied by another
thread of the same process, during those steps was not seen, and the child was
cloned unwatched. This is the window `d02f1e08d` set out to close. The bug was
in the code from 2026-11-04 to 2026-11-22.

**The fix.** `do_spawn` checks again after the copies and the mutex wait, just
before the clone (`45c4d3265`). The new task checks again in `spawn_enter`
before `execve`. The new task's check reads its own seccomp mode, which it
copied from the caller at clone, so it catches a filter that was in place at the
clone.

**Residual, narrowed, not closed.** A seccomp filter in place at the clone is
caught by the child's own test in `spawn_enter`, because the child copies the
caller's mode at the clone. A tracer that attaches to the caller between
`do_spawn`'s last test and the clone (a few instructions with no sleep between
them) is not caught: the child is cloned `CLONE_UNTRACED`, so its own ptrace
field is always 0 and `spawn_enter`'s ptrace test cannot see it, where a fork in
that window would have been followed by a tracer using `PTRACE_O_TRACEFORK`. The
fix would be for `spawn_enter` to test the spawning task's ptrace state before
`execve`. A watch that arrives after that is the same as one that arrives after
a fork, which neither path can catch.

**Tests that fail without the fix.** None. `45c4d3265` touches
src/moonwater/spark.c and the function audit seal only; there is no check row.
Nothing in the repo runs the race, so the claim is by reading the code.

**Related.** `d02f1e08d` (the watch check this window opens under). MW-2026-050
is not related; the spawn ioctl's caller is any local program.

### MW-2026-217: a composite glyph's components were read past the glyph's bytes, so a hostile font drew another glyph's outline

| | |
|---|---|
| Status | Fixed on main, 2026-11-22 (`c96fc2213`) |
| Class | Correctness on hostile input: the arguments of a composite glyph's component were read after the glyph's end, into the next glyph's bytes in the same font table. No read leaves the font file |
| Attacker | Whoever supplies a font face that a program lays text with: a font a person installs or opens |
| Reachable | src/canvas/font.c `font_outline`, the composite branch (component flags and arguments), in every program that rasterises a face |

**What happened.** The component loop checked `p + 4 > limit` only before the
flags and the child index. The arguments (two bytes or four, or a byte pair for
the offsets) were read after that check and were never compared with the glyph's
end. A composite whose arguments ran past the glyph read the bytes of the
following glyph and drew them as its own offsets. The reads are bounds-checked
by `font_u16`, `font_i16` and `font_u8` against the whole face, so the reach is
the font file and no memory outside it. Introduced by `697155d9a` (2026-10-09,
the TrueType outlines in font.c). Same class as MW-2026-208: hostile input gives
wrong output, and the record is kept for that reason.

**The fix.** After the arguments, `if (p > limit) return FONT_BAD;`
(`c96fc2213`).

**Tests that fail without the fix.** None. `c96fc2213` adds no check row (font.c
and the function audit seal only). The claim is by reading the code.

**Related.** MW-2026-208 (same face, a substitution that wrote its input).
`697155d9a`, the commit that added the composite reads.

### MW-2026-218: the kernel was built without the VMSCAPE mitigation, so a guest could steer its own hypervisor's branch predictor

| | |
|---|---|
| Status | Fixed on main, 2026-11-24 (the commit "kernel: the VMSCAPE mitigation and every r8169 firmware file") |
| Class | Missing CPU mitigation: a guest's branch-predictor state reached the host's userspace VMM (Spectre v2 against qemu) |
| Attacker | Code running inside a KVM guest on an affected Intel or AMD part |
| Reachable | Any x64 image with KVM (profile limbo); the box reported `vmscape: Vulnerable` in /sys/devices/system/cpu/vulnerabilities |

**What happened.** `MITIGATION_VMSCAPE` is a prompt whose Kconfig default is y
with KVM. The kernel configuration is composed from allnoconfig, which answers
every prompt n, so each mitigation must be named in sec_baseline.x64.
VMSCAPE came after the list was written in `b7c5be644` (2026-10-07) and was
never added. Every other `MITIGATION_*` option in arch/x86/Kconfig is listed.

**The fix.** `CONFIG_MITIGATION_VMSCAPE=y` in kernel/profile/sec_baseline.x64.
The kernel then issues one IBPB on the return to userspace after a VM exit,
and only on a part that reports the bug, so a machine running no guest pays
nothing.

**Tests that fail without the fix.** None in the tree. After a boot of the
fixed image, /sys/devices/system/cpu/vulnerabilities/vmscape reads
`Mitigation: IBPB before exit to userspace` on the box.

**Related.** The same read of the box showed `tsa: Vulnerable: No microcode`
and `spec_rstack_overflow: Vulnerable: Microcode, no safe RET`. Those are the
processor's microcode at 0x0b404023, below AMD's EntrySign cutoff 0xb404031.
The kernel loads no unlisted patch below that cutoff, so they wait on a BIOS
update. Not a bug in the tree.

### MW-2026-219: the sound server took every program of a bowl for root, so any of them recorded what plays and the loopback

| | |
|---|---|
| Status | Fixed on main, 2026-11-24 (the commit "Sound server: a program of a bowl is not root ...") |
| Class | Wrong identity: a privilege granted by uid alone, where a user namespace maps another user to it |
| Attacker | Any program run in a bowl (a browser's page through its sandbox escape, a game, a Flatpak app) |
| Reachable | Every desktop with the sound server on: a bowl maps its own user to the machine's root, so SO_PEERCRED says uid 0 |

**What happened.** The sound server's root (`pulse_client_open`, `c->root = uid == 0`, since `b711e3106`) may record the
monitors (everything that plays) and the loopback microphone, see and kill every program's streams, and set the server's
defaults and every device's volume. A bowl runs its programs as its user 1000, which its user namespace maps to the
machine's uid 0 (with none of root's powers in the machine's namespace), and the kernel tells a socket's peer in the
reader's namespace: uid 0. So every bowl program was root to the sound server. The fix of the loopback's capture in
`1a3ef5918` ("block non-root loopback capture") held only for a program whose uid on the machine was not 0, which no bowl's
is. Checked on the box: from the Arch bowl, `parec -d auto_null.monitor` and `parec -d moonwater.loopback` each recorded,
and `pactl set-default-sink` changed the default.

**The fix.** `audio_peer_uid` (src/audio/service.c): a client whose uid is 0 but whose user namespace
(`/proc/PID/ns/user`) is not the server's own gets an id of its namespace's instead (`AUDIO_UID_BOWL` with the namespace's
inode), which is no uid of the machine's and never root. A bowl's programs share it, so they see their own streams, play,
and record a capture device (a real microphone) as any user does; the monitors, the loopback, other programs' streams and
the defaults stay root's. A namespace that cannot be read is not root either.

**Tests that fail without the fix.** None in the tree: the identity comes from the kernel. On the box (the sound server of
the tree in namespaces of its own, the loopback on, the Arch bowl's libpulse): before, both records got their bytes and the
default sink was set; after, both are `Access denied`, the default sink is refused, and `pacat` still plays a second.

**Related.** The capture engine's rule is the same: a bowl's program shares the screen only through the ScreenCast portal
and the person's pick in the share app; the rings are reached only through the compositor's /proc, which a bowl's program
cannot open. Found with it, and not fixed here: a bowl's program can create and replace files in /run/moonwater (it is the
machine's root to the file system), so the window table's link and the doors there are not the desktop's alone. The capture
engine follows the table's link only to the compositor of its own user namespace (src/cast/service.c).

### MW-2026-220: `mount` listed a mount's fstype with its control bytes, which a FUSE user names

| | |
|---|---|
| Status | Fixed on main, 2026-11-30, the commit that adds this entry |
| Class | CWE-150 (an escape or control sequence from a user-chosen name that reaches a terminal unneutralised), CWE-20 (the listing takes the name whole) |
| Attacker | an unprivileged user who mounts a FUSE filesystem through `fusermount3` and names its subtype with control bytes; the bytes reach the terminal of whoever runs `mount` with no operand, which is root when root lists the table |
| Moonwater exposure window | from `e443c1afd` (2026-09-23), which spelled the target and the source and left the fstype whole, to the fixing commit |
| Tests that fail without it | `CHECK_storage_io`, `mount listing spells fstype control bytes as '?'` (`test/checks/storage.c`) |

**What it was.** `mount` with no operand printed each mount as source, target, `type` and options. The target and, at the
safe level, the source were written through `file_write_controls_hidden`, which spells a control byte as `?`; the fstype
went through `%s` and was written whole. A FUSE daemon names its subtype (`fuse.<subtype>` in mountinfo), and the kernel
escapes only space, tab, newline and backslash in that column, so an ESC from the subtype reached the terminal. `findmnt`
already spelled the same column as `\x1b`.

**The repro.** A minimal libfuse3 daemon mounted with `-o subtype=$'evil\033[2Jx'` on a directory under the user's control.
`mount | cat -v` printed `... type fuse.evil^[[2Jx (rw,...)` with the ESC byte raw; `findmnt -o TARGET,FSTYPE` printed
`fuse.evil\x1b[2Jx`.

**The fix.** The listing's line is written by `storage_mount_list_row` (`src/sh/storage.c`), which spells the fstype with
the same `file_write_controls_hidden` as the target. A printable fstype is written as it was.

**Tests that fail without the fix.** `CHECK_storage_io` (`sh test/run storage_io`): `mount listing spells fstype control
bytes as '?'`, which writes a crafted entry through `storage_mount_list_row` and compares the bytes.

**Still open.** None in this entry. The `--no-canonicalize` symlink check in `storage_mount_command` (`file_look` with
no-follow, then `mount(2)` by name) has a window between the two calls; it is a policy question, not fixed here.

## Reviews with no exposure found

Disclosures read against the code on 2026-10-23, each with the check that was
made. Advisory numbers are as secondary sources gave them; none was checked
against NVD. A row here is evidence the class was looked at on that date, not a
promise about later code.

| Class (public disclosure) | Result | Check made |
|---|---|---|
| Host treated as IP by one component and as a name by another (Node.js, Oct 2026) | Not exposed | `string_to_host` takes strict dotted quads only; the connect path and `tls_general_name_match` classify a host by that one function; `--harness tls_hostnames` holds the name check to OpenSSL over 1531 pairs, NUL bytes and partial wildcards included |
| X.509 name-constraint bypass via wildcards, case, mixed name types, unconstrained middle CA (wolfSSL, GnuTLS, pyca, Go, AWS-LC, 2026) | Not exposed | `tls_chains --random`: 1,500 random constrained chains over three seeds, none accepted that OpenSSL refuses; wildcard under an excluded subtree refused, including in another letter case |
| ECDSA edge cases: r or s of 0, point at infinity, invalid curve points, DER laxness (Psychic Signatures 2022, OSEC-2026-13) | Not exposed | Official Wycheproof vectors through the production crypto on x86-64, arm64 and riscv64: 8837 of 8837 each (`MOONWATER_WYCHEPROOF`, lane `net_crypto`) |
| CurveBall (explicit EC parameters), MD5 or SHA-1 signatures, inner and outer signature algorithm mismatch | Not exposed | `tls_parse_cert` accepts the P-256 and P-384 OIDs only, ECDSA-SHA2 and RSA-PKCS1-SHA2 only, and requires the two algorithm fields to match |
| DHCP option injection into scripts or lease files (dracut, FreeBSD dhclient, TP-Link, 2026); TunnelVision, option 121 routes (2024) | Not exposed | The client asks for options 1, 3 and 6 and reads 1, 3, 6, 51, 54, 58 and 59 as binary values; no route option is read. Since MW-2026-234 it also asks for 114 (the captive portal's API, RFC 8910), the one string it takes: one piece of visible ASCII under 256 bytes, used only as an https URL by a confined child, never by a script or a file another program reads as code |
| Credentials carried across a redirect (curl 2026 series; wget CVE-2021-31879) | Not exposed | The HTTP client has no userinfo, `Authorization`, cookies, netrc or proxy; userinfo in a URL or `Location` is refused |
| Brotli decoder write (Node.js, Oct 2026); response decompression bombs | Not exposed | No Brotli in the tree; the client sends no `Accept-Encoding` and decodes no content encoding |
| TLS session-ticket forgery (nginx, Oct 2026) | Not exposed | The client offers no PSK and resumes nothing |
| WPS setup bypass (Broadcom, Oct 2026) | Not exposed | No WPS code |
| Unbound source-port side channel; DNS cache poisoning in general | Not exposed | The stub draws a CSPRNG source port per query on its own connected socket, randomizes the question's letter case, checks the ID and the echoed question |
| PwnEscape, CVE-2026-99999 (kernel IPv4 checksum offset, Oct 2026) | Not reachable as configured | The profiles have no TUN or vhost; AF_PACKET with a virtio header needs CAP_NET_RAW. Kernel pinned at 7.3; confirm `ip_check_csum_start` is in the tarball at the next fetch |
| CVE-2026-98432 (kernel IPv4 TCP use-after-free: `tcp_v4_syn_recv_sock` hands `ireq->ireq_opt` to the child socket by pointer, and a plain `kfree()` races a replayed-SYN reader; kernel CNA CVSS 9.8, Oct 2026) | Not vulnerable (upstream fix present) | Pinned Linux 7.3 (tarball git-archive `c03c1a14`, sha256 `87363c2…`) carries the fix `e3f33b0a1d89` (Dumazet; shipped in 7.2.10 and 7.3). Every free of a published `ip_options_rcu` is RCU-deferred: `inet_sock_destruct` `kfree_rcu` (net/ipv4/af_inet.c:164), `tcp_v4_reqsk_destructor` `kfree_rcu` (net/ipv4/tcp_ipv4.c:1212), IP_OPTIONS replace `kfree_rcu(old, rcu)` (net/ipv4/ip_sockglue.c:1110). Both readers are under `rcu_read_lock`: `tcp_v4_send_synack` (tcp_ipv4.c:1195) and `inet_csk_route_req` (inet_connection_sock.c:767). `tcp_v4_syn_recv_sock` keeps a single owner (tcp_ipv4.c:1765/1788); the syncookie (syncookies.c:446) and reuseport-migration (`inet_reqsk_clone` + `reqsk_migrate_reset`, inet_connection_sock.c:913/975) paths share the same RCU-deferred free. IPv6 duplicates (`ipv6_dup_options`, net/ipv6/tcp_ipv6.c) so it is unaffected. Our only net edit is the read-only `mw_net_silent_gate` RST/ICMP guard; the built tree is byte-identical to the pristine tarball on af_inet.c/inet_connection_sock.c/ip_sockglue.c/syncookies.c, and tcp_ipv4.c differs only by that guard, not the option path. MPTCP/NETLABEL/NETFILTER are off under allnoconfig in every profile combination. Tripwire: `sh test/run kit` row `kernel_cve` goes red if a later fetch reverts `inet_opt`/`ireq_opt` to a plain `kfree` (proven green on 7.3, red on the pre-fix free). KASAN soak deferred (shared box under load avg 22); recipe below |
| NTP time shifting (published attacks on ntpd, 2021 and after) | Bounded | A set clock steps at most 2 s on one server's word; a bigger step needs a second server; no step goes back before the last authenticated time. No cumulative cap across polls (about 2 s per poll, polls at 4 to 30 minutes) |
| Wi-Fi downgrade and Dragonblood (WPA3 to WPA2, SAE timing) | Read, not exercised today | SAE with hash-to-element, hunting fixed at 40 whole passes, PMF required where offered, and a network joined with WPA3 is never joined with WPA2 (`src/sh/host.c`) |
| Output file named by the server (wget CVE-2016-4971 and the Content-Disposition family); a symlink planted where the file will go | Not exposed | A hostile local server against the built shell: `Content-Disposition` names with `../`, with an absolute path and with `filename*`, and redirects to `..%2f`, `/../` and a query holding `../`. Every file landed inside the working directory, named from the requested URL, not from the header or the redirect. A `Location` holding a newline or ESC byte is refused. An existing `index.html` symlink was not followed (wget wrote `index.html.1`, the target was unchanged) |
| Hostile server: redirect loops, huge or many headers, lengths past 2^64, slow drip | Bounded | 20 redirections, then exit 8. The head is capped at 16 KiB (`HTTP_HEAD_MAX`): a 64 MiB header line and 2 million headers were refused in under a second at 13 to 14 MB resident. `Content-Length: 99999999999999999999` and a chunk size of 2^64-1 are refused. A one-byte-per-half-second drip is held for as long as the read timeout resets, as GNU wget does |
| Unsigned bootstrap downloads | Not exposed | Every bowl row is a compiled-in SHA-256 or a pinned OpenPGP key; a row that pins nothing is refused (`src/bowl.c`) |
| SSH (Terrapin, regreSSHion) | Not applicable to the tree; exposed by choice while `moonwater ssh on` (reviewed 2026-11-15) | No SSH implementation in the tree. `bowl profile ssh` runs Alpine's OpenSSH 10.3p1 from Moonwater's settings, off by default (.github/SECURITY.md, the ssh server): Terrapin (CVE-2023-48795) is not reached, since the ciphers are AES-GCM alone and the server has strict key exchange; regreSSHion (CVE-2024-6387) was fixed in 9.8, and its class (a fault before authentication) is what the port exposes while the server is on, bounded by `LoginGraceTime 20`, `MaxStartups 3:50:10`, `PerSourceMaxStartups 2` and the time limit. A package update changes the files, which the server refuses until `bowl profile ssh install` records them again |
| An object handed to a longer-lived owner by pointer and freed while another reader still holds it (CVE-2026-98432, Linux TCP request IP options, Oct 2026; reviewed 2026-10-30) | One exposure, MW-2026-070 | The network stack is single-threaded per process, so the class was read as: a callback or nested call freeing what its caller holds, a pointer kept across a buffer that moves, a cached copy acted on after its record changed, and lengths read twice. Waterlink sessions are unmapped only from the turn, never from a frame's sink, and apply reloads the link after every sink call; TLS lends spans only while nothing receives; the overlay refresh copies anchor keys and never runs mid-verification; the CRL cache's slots are not held across calls; netlink restarts restore plain-value state; DNS clamps a MSG_TRUNC length; every confined child's answer is read whole, then checked and used on the parent's own copy; the pool's ordered ring frees nothing before every worker has left. The group-pairing copy was the exposure |

## CVE-2026-98432 dynamic proof (deferred)

The source verdict above was read from the pinned tarball and from the built
tree, and the `kernel_cve` tripwire in `sh test/run kit` fails if a later fetch
reverts the two frees to a plain `kfree()`. A KASAN runtime soak was not run:
the shared box was at load average 22 with ~3 GB free while another workload
held it, and a sanitizer kernel build (needed twice, once mutated) would have
contended destructively. The recipe for the owner, when the box is free:

1. Seed a copy tree: `git archive` HEAD into `/home/dawn/cve98432-tree/src`,
   `cp -a` `artifacts/linux-7.3.tar.xz` and its `.sign` in from
   `/home/dawn/kde-fix-tree/artifacts`, then
   `taskset -c 24-31 sudo sh build.sh arch/x64 debug_none limbo sec_default serial sec_sanitize`
   (add `desktop wifi` only if the association path is wanted; loopback alone
   exercises the race).
2. Boot it like the `ring0` lane (`-enable-kvm -smp 4`, `-serial stdio`,
   `console=ttyS0 panic=-1`). In the guest, run an exerciser that opens a TCP
   listener on loopback, connects clients whose SYNs carry Record Route /
   Timestamp options (`setsockopt(IP_OPTIONS)`), completes and closes the child
   on one thread while other threads replay the captured SYN to the same
   4-tuple via `IP_HDRINCL` raw sockets so `tcp_check_req -> tcp_v4_send_synack`
   runs concurrently; also set `net.ipv4.tcp_syncookies=2` and drive the
   listener-overflow path. Require zero KASAN reports for 5-10 minutes.
3. Prove the test can fail: in a scratch build only, change
   `inet_sock_destruct` (net/ipv4/af_inet.c:164) back to the plain
   `kfree(rcu_dereference_protected(inet->inet_opt, 1));` and, if the race is
   too narrow in the time budget, add a scratch-only `udelay()` between the
   child's detach and free. KASAN should then report a slab-use-after-free in
   `ip_options_build` / `tcp_v4_send_synack` / `inet_csk_route_req`. Say plainly
   if the window was widened.
