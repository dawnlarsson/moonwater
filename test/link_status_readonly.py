#!/usr/bin/env python3
"""
test/link_status_readonly.py: a status of the link writes nothing. Every verb of `moonwater link` that only says
what is kept (link, link group, link group NAME, link group key, link key, link port, link transport, link doctor,
link paths, ...) is run against a link state with a machine, a group and a key, and every file under the state
directory is held to its sha256, its modification time and its inode before and after: none may change. The
groups file is one written before 2026-09-30, its record's old check field (a SHA-256 of the secret) still in it,
which link_groups_for_change scrubs: a status that took the write path changed those 32 bytes and rewrote the
file. A verb that changes something (link group add - with the same key, link group NAME allow ..., a new group,
link transport auto) must change a file, so the test cannot hold by nothing ever being saved, and the old check
is gone after a change.

The Mac's link (src/waterlink/mac.c) is built into a scratch directory and run there with HOME a scratch home of
its own, as test/link_key_gate.py does. It never reads or writes the user's own ~/Library/Application Support/
moonwater, and refuses to run where the scratch home would be the real one.

    python3 test/link_status_readonly.py --scratch DIR [--binary PATH]

DIR is made if it is not there and must not be the real home or inside its Library. --binary runs a link built
already (an older one, to see the test fail) in place of building mac.c from this tree. Mac only.
"""

import argparse
import base64
import hashlib
import os
import pwd
import re
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CLANG = '/opt/homebrew/opt/llvm/bin/clang'
ANSI = re.compile(rb'\x1b\[[0-9;]*m')
FAILED = []
RECORD = 128          # struct link_group_record
CHECK_AT = 64         # its check field: namespace[32], key[32], check[32]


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


class Machine:
    """The link at a scratch HOME: every run gets this environment and no other."""

    def __init__(self, binary, home, real_home):
        home = os.path.realpath(home)
        if home == real_home or inside(home, os.path.join(real_home, 'Library')):
            sys.exit('link_status_readonly: refusing the real home ' + real_home)
        self.binary = binary
        self.home = home
        self.state = os.path.join(home, 'Library', 'Application Support', 'moonwater')
        if self.state == os.path.join(real_home, 'Library', 'Application Support', 'moonwater'):
            sys.exit('link_status_readonly: refusing the real link state ' + self.state)
        os.makedirs(os.path.join(home, 'Library', 'Application Support'), exist_ok=True)

    def run(self, words, stdin_path=None):
        """No controlling terminal (a session of its own), standard input from a file: a script's run."""
        env = {'HOME': self.home, 'PATH': '/usr/bin:/bin', 'LANG': 'C'}
        with open(stdin_path or os.devnull, 'rb') as given:
            done = subprocess.run([self.binary] + words, stdin=given, capture_output=True,
                                  env=env, start_new_session=True, timeout=120)
        return done.returncode, ANSI.sub(b'', done.stdout + done.stderr)

    def files(self):
        """Every file under the state directory: its sha256, modification time and inode, by its path there."""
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

    def groups(self):
        with open(os.path.join(self.state, 'link.groups'), 'rb') as read:
            return read.read()


EMPTY = hashlib.sha256(b'').hexdigest()


def changes(before, after, notes=None):
    """What changed, file by file. An empty lock file made where there was none is the look at who holds a lock
    (host_lock_owner opens the lock file to ask, and makes it): it holds nothing and is said in notes, not here."""
    said = []
    for name in sorted(set(before) | set(after)):
        if name not in before and name.endswith('.lock') and after[name][0] == EMPTY and notes is not None:
            notes.append('%s made, empty' % name)
        elif name not in before:
            said.append('%s made' % name)
        elif name not in after:
            said.append('%s removed' % name)
        else:
            was, now = before[name], after[name]
            what = [w for w, a, b in zip(('bytes', 'mtime', 'inode'), was, now) if a != b]
            if what:
                said.append('%s: %s changed' % (name, ', '.join(what)))
    return said


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--scratch', required=True, help='a directory of this test\'s own')
    parser.add_argument('--binary', help='a link built already, in place of building src/waterlink/mac.c')
    options = parser.parse_args()
    real_home = os.path.realpath(pwd.getpwuid(os.getuid()).pw_dir)
    scratch = os.path.realpath(options.scratch)
    if scratch == real_home or inside(scratch, os.path.join(real_home, 'Library')):
        sys.exit('link_status_readonly: --scratch must not be the real home or inside its Library')
    os.makedirs(scratch, exist_ok=True)
    home = os.path.join(scratch, 'home')
    shutil.rmtree(home, ignore_errors=True)

    binary = options.binary
    if not binary:
        binary = os.path.join(scratch, 'moonwater')
        build('src/waterlink/mac.c', binary)
    machine = Machine(binary, home, real_home)

    # The state: this machine's key, a machine linked by hand, and a group joined by its key.
    code, said = machine.run(['link', 'key'])
    check('link key makes this machine\'s key in the scratch state', code == 0 and machine.files(), said)
    code, said = machine.run(['link', 'add', 'wolf', base64.b64encode(os.urandom(32)).decode()])
    check('link add wolf KEY links a machine', code == 0, said)
    key_path = os.path.join(scratch, 'key-lab')
    with open(key_path, 'wb') as out:
        os.fchmod(out.fileno(), 0o600)
        out.write(b'lab:' + base64.b64encode(os.urandom(32)) + b'\n')
    code, said = machine.run(['link', 'group', 'add', '-'], key_path)
    check('link group add - joins group lab', code == 0 and b'in group lab' in said, said)

    # A groups file of before 2026-09-30: the record's check field holds a SHA-256 of the secret.
    groups_path = os.path.join(machine.state, 'link.groups')
    old_check = hashlib.sha256(b'the secret of a file written before 2026-09-30').digest()
    with open(groups_path, 'r+b') as out:
        out.seek(CHECK_AT)
        out.write(old_check)
    check('the groups file holds one record with an old check', len(machine.groups()) == RECORD and
          machine.groups()[CHECK_AT:CHECK_AT + 32] == old_check)

    # Every status: nothing under the state directory may change.
    statuses = [
        ['link'],
        ['link', 'group'],
        ['link', 'group', 'lab'],
        ['link', 'group', 'key'],
        ['link', 'group', 'key', 'lab'],
        ['link', 'key'],
        ['link', 'port'],
        ['link', 'transport'],
        ['link', 'doctor'],
        ['link', 'paths'],
        ['link', 'pad'],
        ['link', 'help'],
    ]
    for words in statuses:
        before = machine.files()
        code, said = machine.run(words)
        notes = []
        moved = changes(before, machine.files(), notes)
        check('%s writes nothing%s%s' % (' '.join(words), (': ' + '; '.join(moved)) if moved else '',
                                         (' (note: %s)' % '; '.join(notes)) if notes else ''),
              not moved, said if moved else b'')
    code, said = machine.run(['link', 'group', 'lab'])
    check('link group lab still says the group, its grants and its fingerprint',
          code == 0 and b'in group lab; its members may' in said and b"group lab's key fingerprint is" in said,
          said)
    check('... and the old check is where it was', machine.groups()[CHECK_AT:CHECK_AT + 32] == old_check)

    # Every change: something under the state directory changes.
    other_key = os.path.join(scratch, 'key-other')
    with open(other_key, 'wb') as out:
        os.fchmod(out.fileno(), 0o600)
        out.write(b'other:' + base64.b64encode(os.urandom(32)) + b'\n')
    changing = [
        (['link', 'group', 'add', '-'], key_path, 'link.groups'),
        (['link', 'group', 'lab', 'allow', 'shell', 'run'], None, 'link.groups'),
        (['link', 'group', 'fresh'], None, 'link.groups'),
        (['link', 'group', 'add', '-'], other_key, 'link.groups'),
        (['link', 'transport', 'auto'], None, None),
    ]
    for words, stdin_path, which in changing:
        before = machine.files()
        code, said = machine.run(words, stdin_path)
        after = machine.files()
        moved = changes(before, after)
        held = code == 0 and moved and (not which or before.get(which) != after.get(which))
        check('%s changes the state%s' % (' '.join(words), (': ' + '; '.join(moved)) if moved else ''),
              held, said)
        if words[:4] == ['link', 'group', 'add', '-'] and stdin_path == key_path:
            check('... and the old check is scrubbed by that change',
                  machine.groups()[CHECK_AT:CHECK_AT + 32] == bytes(32))

    print('link_status_readonly: %d failed' % len(FAILED) if FAILED else 'link_status_readonly: every check holds')
    return 1 if FAILED else 0


if __name__ == '__main__':
    sys.exit(main())
