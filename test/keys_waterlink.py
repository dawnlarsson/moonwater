#!/usr/bin/env python3
"""
test/keys_waterlink.py: moonwater keys waterlink, the link's keys, in a scratch home.

The list: every kind the link keeps is a line (this machine, a group with its fingerprint, a machine, a Bluetooth address
and a hardware id no machine has, the modem's key), each id the start of the SHA-256 of its key, and a reading writes
nothing (every file under the state directory held to its bytes, modification time and inode) and says no key: none of
the keys kept is in what it says, as base64, as hex or as bytes. The actions: enable and disable keep the key; block keeps
the record and refuses it (an allow does not lift it, a remove is refused while it stands), unblock lifts it, remove
forgets it; a group's remove without leave or forget is refused and changes nothing. Export writes a group's key as
build.sh keeps it, NAME:KEY, 0600, and not over a file that is there; import takes that file back on another home,
refuses a malformed one, a link and a file too large, and a group's other key with no terminal to ask at; this machine's
key is removed only after remove anyway is typed twice at a terminal. And on loopback, two scratch machines: a machine
blocked gets no link, and unblocked it links again. No secret reaches any line said, the banner's tagged lines among them.

test/keys_state.c (the id, the states, the offers and Settings' reading of a line, no files) is built and run first.

The Mac's link (src/waterlink/mac.c) is built into the scratch directory and run there with HOME a home of its own; it
never reads or writes the user's ~/Library/Application Support/moonwater, and this refuses a scratch directory that is the
real home or inside its Library.

    python3 test/keys_waterlink.py --scratch DIR [--binary PATH]

--binary runs a link built already (an older one, to see the test fail) in place of building mac.c. Mac only.
"""

import argparse
import base64
import hashlib
import os
import pty
import pwd
import re
import select
import shutil
import socket
import struct
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CLANG = '/opt/homebrew/opt/llvm/bin/clang'
ANSI = re.compile(rb'\x1b\[[0-9;]*m')
PHRASE = b'remove anyway'
FAILED = []
PEER = 96                 # struct waterlink_peer
PEER_FLAGS = 32 + 32 + 4 + 4 + 16 + 2   # key, name, may, group, address, port: then flags, 16 bits
PEER_OFF, PEER_BLOCKED, PEER_KEY_BLOCKED = 0x4, 0x2, 0x10
GROUP = 128               # struct link_group_record: namespace[32], then key[32]


def check(what, held, said=b''):
    print(('ok    ' if held else 'FAIL  ') + what)
    if not held:
        FAILED.append(what)
        if said:
            sys.stdout.write(said.decode('utf-8', 'replace').rstrip() + '\n')


def build(source, out):
    sdk = subprocess.run(['xcrun', '--show-sdk-path'], capture_output=True, text=True, check=True).stdout.strip()
    subprocess.run([CLANG, '-isysroot', sdk, '-O2', '-w', '-fdefer-ts', '-fno-stack-protector', '-e', '_start',
                    '-o', out, source], cwd=ROOT, check=True)


def inside(path, under):
    return path == under or path.startswith(under + os.sep)


def key_id(key):
    return hashlib.sha256(key).hexdigest()[:10]


def fingerprint(key):
    return hashlib.sha256(b'waterlink group fingerprint' + key).hexdigest()[:8]


def free_port():
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
        probe.bind(('127.0.0.1', 0))
        return probe.getsockname()[1]


class Machine:
    """The link at a scratch HOME: every run gets this environment and no other."""

    def __init__(self, binary, home, real_home):
        home = os.path.realpath(home)
        if home == real_home or inside(home, os.path.join(real_home, 'Library')):
            sys.exit('keys_waterlink: refusing the real home ' + real_home)
        self.binary = binary
        self.home = home
        self.state = os.path.join(home, 'Library', 'Application Support', 'moonwater')
        if self.state == os.path.join(real_home, 'Library', 'Application Support', 'moonwater'):
            sys.exit('keys_waterlink: refusing the real link state ' + self.state)
        os.makedirs(os.path.join(home, 'Library', 'Application Support'), exist_ok=True)
        self.said = b''

    def environment(self):
        return {'HOME': self.home, 'PATH': '/usr/bin:/bin', 'LANG': 'C'}

    def run(self, words, stdin_path=None):
        """No controlling terminal (a session of its own), standard input from a file: a script's run."""
        with open(stdin_path or os.devnull, 'rb') as given:
            done = subprocess.run([self.binary] + words, stdin=given, capture_output=True,
                                  env=self.environment(), start_new_session=True, timeout=120)
        said = ANSI.sub(b'', done.stdout + done.stderr)
        if words[0] == 'keys':
            self.said += said   # what the keys verbs said, which no key may be in
        return done.returncode, said

    def at_terminal(self, words, answers, limit=60):
        """A pseudo-terminal as the controlling terminal and answers typed at it: each a (prompt, text) pair."""
        pid, master = pty.fork()
        if pid == 0:
            try:
                os.execve(self.binary, [self.binary] + words, self.environment())
            finally:
                os._exit(127)
        said = b''
        mark = 0
        pending = list(answers)
        ends = time.monotonic() + limit
        while time.monotonic() < ends:
            ready, _, _ = select.select([master], [], [], 0.2)
            if ready:
                try:
                    chunk = os.read(master, 4096)
                except OSError:
                    chunk = b''
                if not chunk:
                    break
                said += chunk
            if pending and pending[0][0] in ANSI.sub(b'', said[mark:]):
                mark = len(said)
                text = pending.pop(0)[1]
                os.write(master, b'\x04' if text is None else text + b'\n')
        os.close(master)
        _, status = os.waitpid(pid, 0)
        said = ANSI.sub(b'', said)
        self.said += said
        return os.waitstatus_to_exitcode(status), said

    def path(self, leaf):
        return os.path.join(self.state, leaf)

    def read(self, leaf):
        try:
            with open(self.path(leaf), 'rb') as got:
                return got.read()
        except FileNotFoundError:
            return b''

    def peers(self):
        """The machines, by name: (key, flags)."""
        data, kept = self.read('link.peers'), {}
        for at in range(0, len(data) - PEER + 1, PEER):
            record = data[at:at + PEER]
            name = record[32:64].split(b'\0')[0].decode()
            kept[name] = (record[:32], struct.unpack_from('<H', record, PEER_FLAGS)[0])
        return kept

    def groups(self):
        data, kept = self.read('link.groups'), {}
        for at in range(0, len(data) - GROUP + 1, GROUP):
            kept[data[at:at + 32].split(b'\0')[0].decode()] = data[at + 32:at + 64]
        return kept

    def files(self):
        seen = {}
        for top, _, names in os.walk(self.state):
            for name in names:
                path = os.path.join(top, name)
                facts = os.lstat(path)
                digest = ''
                if os.path.isfile(path) and not os.path.islink(path):
                    with open(path, 'rb') as read:
                        digest = hashlib.sha256(read.read()).hexdigest()
                seen[os.path.relpath(path, self.state)] = (digest, facts.st_mtime_ns, facts.st_ino)
        return seen

    def table(self):
        """keys waterlink as rows: id, kind, name, state, fingerprint, actions."""
        code, said = self.run(['keys', 'waterlink'])
        rows = []
        for line in said.decode('utf-8', 'replace').split('\n'):
            words = line.split()
            if line.startswith('  ') and len(words) == 6 and re.fullmatch(r'[0-9a-f]{10}', words[0]):
                rows.append(words)
        return code, said, rows


def secrets_in(text, secrets):
    """Which of the secrets text holds: each key as base64 (padded or not), as hex either case, or as its bytes."""
    found = []
    for name, value in secrets.items():
        forms = [base64.b64encode(value), base64.b64encode(value).rstrip(b'='), value.hex().encode(),
                 value.hex().upper().encode(), value]
        if any(form and form in text for form in forms):
            found.append(name)
    return found


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--scratch', required=True, help='a directory of this test\'s own')
    parser.add_argument('--binary', help='a link built already, in place of building src/waterlink/mac.c')
    options = parser.parse_args()
    real_home = os.path.realpath(pwd.getpwuid(os.getuid()).pw_dir)
    scratch = os.path.realpath(options.scratch)
    if scratch == real_home or inside(scratch, os.path.join(real_home, 'Library')):
        sys.exit('keys_waterlink: --scratch must not be the real home or inside its Library')
    os.makedirs(scratch, exist_ok=True)
    for leaf in ('one', 'two', 'three', 'four', 'files'):
        shutil.rmtree(os.path.join(scratch, leaf), ignore_errors=True)
    files = os.path.join(scratch, 'files')
    os.makedirs(files)

    binary = options.binary
    if not binary:
        pure = os.path.join(scratch, 'keys_state')
        try:
            build('test/keys_state.c', pure)
            done = subprocess.run([pure], capture_output=True)
            check('the table with no files (test/keys_state.c): ' + (done.stdout + done.stderr).decode().strip(),
                  done.returncode == 0, done.stdout + done.stderr)
        except subprocess.CalledProcessError:
            check('test/keys_state.c builds', False)
        binary = os.path.join(scratch, 'moonwater')
        build('src/waterlink/mac.c', binary)
    one = Machine(binary, os.path.join(scratch, 'one'), real_home)
    two = Machine(binary, os.path.join(scratch, 'two'), real_home)

    # The state: this machine's key, two machines, a group by its key, the modem's key, a Bluetooth address of a
    # machine no longer linked and a hardware id of a key no machine has, blocked.
    code, said = one.run(['link', 'key'])
    public = base64.b64decode(said.strip().split(b'\n')[-1])
    wolf, fox, stray = os.urandom(32), os.urandom(32), os.urandom(32)
    one.run(['link', 'add', 'wolf', base64.b64encode(wolf).decode()])
    one.run(['link', 'add', 'fox', base64.b64encode(fox).decode()])
    one.run(['link', 'bluetooth', 'fox', 'AA:BB:CC:DD:EE:01'])
    one.run(['link', 'remove', 'fox'])
    lab = os.urandom(32)
    lab_file = os.path.join(files, 'lab.key')
    with open(lab_file, 'wb') as out:
        os.fchmod(out.fileno(), 0o600)
        out.write(b'lab:' + base64.b64encode(lab) + b'\n')
    one.run(['link', 'group', 'add', '-'], lab_file)
    code, said = one.run(['link', 'modem', 'key'])
    modem = bytes.fromhex(said.strip().split(b'\n')[-1].decode())
    with open(one.path('link.hwids'), 'wb') as out:
        os.fchmod(out.fileno(), 0o600)
        out.write(stray + os.urandom(16) + struct.pack('<I', PEER_BLOCKED))
    secret = one.read('link.key')
    secrets = {'this machine\'s secret key': secret, 'this machine\'s public key': public, 'wolf\'s key': wolf,
               'fox\'s key': fox, 'group lab\'s key': lab, 'the modem\'s key': modem, 'the stray key': stray}
    check('the state is made: a key, wolf, lab, the modem, a Bluetooth address and a hardware id',
          len(secret) == 32 and 'wolf' in one.peers() and 'lab' in one.groups() and len(modem) == 32)

    # The list.
    before = one.files()
    code, said, rows = one.table()
    kinds = {row[1]: row for row in rows}
    check('keys waterlink lists every kind: this-machine, group, machine, bluetooth, hardware, modem',
          code == 0 and set(kinds) == {'this-machine', 'group', 'machine', 'bluetooth', 'hardware', 'modem'}, said)
    check('... each id the start of the SHA-256 of its key',
          kinds.get('this-machine', [''])[0] == key_id(public) and kinds.get('group', [''])[0] == key_id(lab) and
          kinds.get('machine', [''])[0] == key_id(wolf) and kinds.get('bluetooth', [''])[0] == key_id(fox) and
          kinds.get('hardware', [''])[0] == key_id(stray) and kinds.get('modem', [''])[0] == key_id(modem), said)
    check('... the group with its name and the fingerprint link group lab says',
          kinds.get('group', ['', '', ''])[2:5] == ['lab', 'on', fingerprint(lab)] and
          fingerprint(lab).encode() in one.run(['link', 'group', 'lab'])[1], said)
    check('... wolf on, the hardware id blocked, and what each may do',
          kinds.get('machine', [''] * 6)[2:] == ['wolf', 'on', '-', 'disable,block,remove,export'] and
          kinds.get('hardware', [''] * 6)[3] == 'blocked' and kinds.get('this-machine', [''] * 6)[5].find('remove!') >= 0,
          said)
    code, everything = one.run(['keys'])
    check('keys alone says the count first, then the same table',
          code == 0 and everything.startswith(b'keys 6: waterlink 6\n') and said.strip() in everything, everything)
    check('a reading writes nothing under the state directory', one.files() == before)
    found = secrets_in(said + everything, secrets)
    check('a reading says no key: none of the %d kept, as base64, hex or bytes%s' %
          (len(secrets), (': ' + ', '.join(found)) if found else ''), not found, said)

    # Switched off and on: the key kept.
    machine_id = key_id(wolf)
    code, said = one.run(['keys', 'waterlink', 'disable', 'wolf'])
    check('disable switches wolf off and keeps its key',
          code == 0 and one.peers()['wolf'][0] == wolf and one.peers()['wolf'][1] & PEER_OFF, said)
    code, said = one.run(['keys', 'waterlink', 'enable', machine_id])
    check('enable by its id switches it on, its key the same', code == 0 and one.peers()['wolf'][0] == wolf and
          not one.peers()['wolf'][1] & PEER_OFF, said)

    # Blocked: kept, refused, an allow does not lift it, and a remove is refused while it stands.
    code, said = one.run(['keys', 'waterlink', 'block', machine_id[:6]])
    flags = one.peers()['wolf'][1]
    check('block keeps the record and marks it blocked by its key',
          code == 0 and flags & PEER_BLOCKED and flags & PEER_KEY_BLOCKED and one.peers()['wolf'][0] == wolf, said)
    one.run(['link', 'allow', 'wolf', 'shell'])
    check('an allow of a grant does not lift the block', one.peers()['wolf'][1] & PEER_BLOCKED)
    code, said = one.run(['keys', 'waterlink', 'remove', 'wolf'])
    check('a blocked machine is not removed: forgotten, a group would link it again', code != 0 and
          'wolf' in one.peers() and b'unblock' in said, said)
    code, said, rows = one.table()
    check('the table says it blocked, offering unblock and export',
          any(row[0] == machine_id and row[3:] == ['blocked', '-', 'unblock,export'] for row in rows), said)
    code, said = one.run(['keys', 'waterlink', 'unblock', machine_id])
    check('unblock lifts it, its grants as they were', code == 0 and not one.peers()['wolf'][1] & PEER_BLOCKED, said)
    code, said = one.run(['keys', 'waterlink', 'remove', 'wolf'])
    check('remove forgets it', code == 0 and 'wolf' not in one.peers(), said)
    code, said, rows = one.table()
    check('... and the table no longer has it', not any(row[0] == machine_id for row in rows), said)

    # A group's remove says what becomes of its machines.
    groups_before = one.read('link.groups')
    code, said = one.run(['keys', 'waterlink', 'remove', key_id(lab)])
    check('a group\'s remove with neither leave nor forget is refused, and the groups file is as it was',
          code != 0 and one.read('link.groups') == groups_before and b'leave' in said, said)
    code, said = one.run(['keys', 'waterlink', 'block', 'lab'])
    check('a group is not blocked, and says why', code != 0 and b'link group new' in said, said)

    # Export and import.
    exported = os.path.join(files, 'exported.key')
    code, said = one.run(['keys', 'waterlink', 'export', 'lab', exported])
    written = open(exported, 'rb').read() if os.path.exists(exported) else b''
    check('export writes the group\'s key as build.sh keeps it, NAME:KEY and an end of line',
          code == 0 and written == b'lab:' + base64.b64encode(lab) + b'\n', said)
    check('... owner only, 0600', written and os.stat(exported).st_mode & 0o777 == 0o600)
    check('... and says the fingerprint and that a copy is the group (KEY-SECRET, the banner\'s tag)',
          fingerprint(lab).encode() in said and b'KEY-SECRET:' in said and b'anybody who has a copy' in said, said)
    if not written:
        print('keys_waterlink: %d failed, and nothing past the export can be tried' % len(FAILED))
        return 1
    os.chmod(exported, 0o644)
    code, said = one.run(['keys', 'waterlink', 'export', 'lab', exported])
    check('export over a file that is there is refused, and the file is as it was',
          code != 0 and b'replace' in said and os.stat(exported).st_mode & 0o777 == 0o644, said)
    code, said = one.run(['keys', 'waterlink', 'export', 'lab', exported, 'replace'])
    check('... and with replace writes over it, 0600 again', code == 0 and os.stat(exported).st_mode & 0o777 == 0o600,
          said)
    code, said = two.run(['keys', 'waterlink', 'import', exported])
    check('import of the export joins the group on another home, with its fingerprint',
          code == 0 and two.groups().get('lab') == lab and fingerprint(lab).encode() in said, said)
    bad = os.path.join(files, 'bad.key')
    with open(bad, 'wb') as out:
        out.write(b'lab:not base64 at all\n')
    groups_two = two.read('link.groups')
    code, said = two.run(['keys', 'waterlink', 'import', bad])
    check('a malformed key file is refused with why, and nothing changes',
          code != 0 and b'not a group\'s key' in said and two.read('link.groups') == groups_two, said)
    with open(bad, 'wb') as out:
        out.write(b'hello there\n')
    code, said = two.run(['keys', 'waterlink', 'import', bad])
    check('a file of neither form is refused with why', code != 0 and b'is not a key file this reads' in said, said)
    linked = os.path.join(files, 'linked.key')
    os.symlink(exported, linked)
    code, said = two.run(['keys', 'waterlink', 'import', linked])
    check('a key file that is a link is not followed', code != 0 and b'symbolic link' in said, said)
    large = os.path.join(files, 'large.key')
    with open(large, 'wb') as out:
        out.write(b'lab:' + base64.b64encode(lab) + b'\n' + b'#' * 4096)
    code, said = two.run(['keys', 'waterlink', 'import', large])
    check('a file over the bound is not read', code != 0 and b'at most' in said, said)
    other = os.urandom(32)
    other_file = os.path.join(files, 'other-lab.key')
    with open(other_file, 'wb') as out:
        os.fchmod(out.fileno(), 0o600)
        out.write(b'lab:' + base64.b64encode(other) + b'\n')
    secrets['the other key for lab'] = other
    code, said = two.run(['keys', 'waterlink', 'import', other_file])
    check('another key for group lab with no terminal to ask at is refused, and lab keeps its key',
          code != 0 and two.groups().get('lab') == lab and b'not joined: the key of lab was not changed' in said, said)
    code, said = one.run(['keys', 'waterlink', 'export', key_id(public), os.path.join(files, 'one.pub')])
    code, said = two.run(['keys', 'waterlink', 'import', os.path.join(files, 'one.pub')])
    name = one.table()[2][0][2]   # this machine's name, the first line's
    check('a machine\'s public key exported and imported is a link add, under its name',
          code == 0 and two.peers().get(name, (b'',))[0] == public, said)

    # A group made here: its key not printed.
    code, said = one.run(['keys', 'waterlink', 'new-group', 'made'])
    made = one.groups().get('made', b'')
    secrets['group made\'s key'] = made
    check('new-group makes a group of a new key, says its id and prints no key',
          code == 0 and len(made) == 32 and key_id(made).encode() in said, said)
    code, said = one.run(['keys', 'waterlink', 'new-group', 'made'])
    check('new-group of a group that is here is refused, and its key stays',
          code != 0 and one.groups().get('made') == made, said)

    # This machine's key: removed only at a terminal, after the phrase twice.
    code, said = one.run(['keys', 'waterlink', 'remove', key_id(public)])
    check('this machine\'s key is not removed with no terminal to ask at',
          code != 0 and one.read('link.key') == secret and b'WARNING: THIS MACHINE\'S OWN KEY IS BEING REMOVED' in said,
          said)
    code, said = one.at_terminal(['keys', 'waterlink', 'remove', key_id(public)], [(b'seconds): ', b'yes')])
    check('at a terminal, a wrong answer keeps it', code != 0 and one.read('link.key') == secret, said)
    code, said = one.at_terminal(['keys', 'waterlink', 'remove', key_id(public)],
                                 [(b'seconds): ', PHRASE), (b'again and Enter: ', PHRASE)])
    replaced = one.read('link.key')
    secrets['this machine\'s new secret key'] = replaced
    check('at a terminal, remove anyway twice replaces it with a new key, and says the new id',
          code == 0 and len(replaced) == 32 and replaced != secret and b'is replaced by key' in said, said)
    secrets['this machine\'s secret key, the second'] = replaced

    # On loopback: blocked, a machine gets no link; unblocked, it links again.
    three = Machine(binary, os.path.join(scratch, 'three'), real_home)
    four = Machine(binary, os.path.join(scratch, 'four'), real_home)
    port = str(free_port())
    try:
        for machine in (three, four):
            machine.run(['link', 'port', port])
        key_three = three.run(['link', 'key'])[1].strip().split(b'\n')[-1].decode()
        key_four = four.run(['link', 'key'])[1].strip().split(b'\n')[-1].decode()
        three.run(['link', 'add', 'four', key_four])
        four.run(['link', 'add', 'three', key_three, '127.0.0.1:' + port])
        code, said = three.run(['link', 'on'])
        check('a listener of a scratch home runs on loopback', code == 0, said)
        time.sleep(0.5)
        reach = lambda: four.run(['link', 'three', 'run', '/usr/bin/true'])
        code, said = reach()
        check('four links to three before a block', code != 255 and b'did not answer' not in said, said)
        code, said = three.run(['keys', 'waterlink', 'block', 'four'])
        code, said = reach()
        check('blocked on three, four gets no link', code == 255 and b'did not answer' in said, said)
        three.run(['keys', 'waterlink', 'unblock', 'four'])
        code, said = reach()
        check('unblocked, four links again', code != 255 and b'did not answer' not in said, said)
    finally:
        three.run(['link', 'off'])

    found = secrets_in(one.said + two.said + three.said + four.said, secrets)
    check('no key reached any line said, the banner\'s tagged lines among them%s' %
          ((': ' + ', '.join(found)) if found else ''), not found)

    print('keys_waterlink: %d failed' % len(FAILED) if FAILED else 'keys_waterlink: every check holds')
    return 1 if FAILED else 0


if __name__ == '__main__':
    sys.exit(main())
