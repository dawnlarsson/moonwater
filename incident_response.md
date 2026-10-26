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
| DHCP option injection into scripts or lease files (dracut, FreeBSD dhclient, TP-Link, 2026); TunnelVision, option 121 routes (2024) | Not exposed | The client asks for options 1, 3 and 6 and reads 1, 3, 6, 51, 54, 58 and 59 as binary values; no string option is consumed and no route option is read |
| Credentials carried across a redirect (curl 2026 series; wget CVE-2021-31879) | Not exposed | The HTTP client has no userinfo, `Authorization`, cookies, netrc or proxy; userinfo in a URL or `Location` is refused |
| Brotli decoder write (Node.js, Oct 2026); response decompression bombs | Not exposed | No Brotli in the tree; the client sends no `Accept-Encoding` and decodes no content encoding |
| TLS session-ticket forgery (nginx, Oct 2026) | Not exposed | The client offers no PSK and resumes nothing |
| WPS setup bypass (Broadcom, Oct 2026) | Not exposed | No WPS code |
| Unbound source-port side channel; DNS cache poisoning in general | Not exposed | The stub draws a CSPRNG source port per query on its own connected socket, randomizes the question's letter case, checks the ID and the echoed question |
| PwnEscape, CVE-2026-99999 (kernel IPv4 checksum offset, Oct 2026) | Not reachable as configured | The profiles have no TUN or vhost; AF_PACKET with a virtio header needs CAP_NET_RAW. Kernel pinned at 7.3; confirm `ip_check_csum_start` is in the tarball at the next fetch |
| NTP time shifting (published attacks on ntpd, 2021 and after) | Bounded | A set clock steps at most 2 s on one server's word; a bigger step needs a second server; no step goes back before the last authenticated time. No cumulative cap across polls (about 2 s per poll, polls at 4 to 30 minutes) |
| Wi-Fi downgrade and Dragonblood (WPA3 to WPA2, SAE timing) | Read, not exercised today | SAE with hash-to-element, hunting fixed at 40 whole passes, PMF required where offered, and a network joined with WPA3 is never joined with WPA2 (`src/sh/host.c`) |
| Output file named by the server (wget CVE-2016-4971 and the Content-Disposition family); a symlink planted where the file will go | Not exposed | A hostile local server against the built shell: `Content-Disposition` names with `../`, with an absolute path and with `filename*`, and redirects to `..%2f`, `/../` and a query holding `../`. Every file landed inside the working directory, named from the requested URL, not from the header or the redirect. A `Location` holding a newline or ESC byte is refused. An existing `index.html` symlink was not followed (wget wrote `index.html.1`, the target was unchanged) |
| Hostile server: redirect loops, huge or many headers, lengths past 2^64, slow drip | Bounded | 20 redirections, then exit 8. The head is capped at 16 KiB (`HTTP_HEAD_MAX`): a 64 MiB header line and 2 million headers were refused in under a second at 13 to 14 MB resident. `Content-Length: 99999999999999999999` and a chunk size of 2^64-1 are refused. A one-byte-per-half-second drip is held for as long as the read timeout resets, as GNU wget does |
| Unsigned bootstrap downloads | Not exposed | Every bowl row is a compiled-in SHA-256 or a pinned OpenPGP key; a row that pins nothing is refused (`src/bowl.c`) |
| SSH (Terrapin, regreSSHion) | Not applicable | No SSH implementation in the tree; OpenSSH inside a bowl is the distribution's package |
