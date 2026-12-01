#!/usr/bin/env python3
"""
test/link_group_admit.py: the key of a group is enough to link. Machines that hold the same group key link with no
pairing, wherever they are: a machine that has another's record (its key and place, as a Mac had the box's) and is
not known there is admitted as the member it is, over UDP and over TCP where UDP is dark, from a place no
announcement of its reaches. Before, a member was greeted only where announcements reach, a code's sweep and a
rename, and a dial greeted nobody: the far member dropped every initiation it made (UNKNOWN-KEY), group key and all.
A machine that holds another key under the group's name, or another group, is still not admitted (GATE, then
UNKNOWN-KEY). A pairing by code with the other machine's address typed, as from another subnet, links. And a member
that has forgotten a machine (one started again from its image) keeps it again when that machine's listener dials it.
And the case of the network of 2026-12-01: a box under link transport auto that has taken a neighbour's greeting
already and drops a stale record's initiations (GATE), its doctor saying taken: 1 greeting before the Mac has sent
anything, and a Mac with the box's record that reaches it over UDP unanswered and then over TCP: the box keeps the
Mac by the Mac's own key, read from its peers file, where a count of greetings is any machine's to raise. --client runs
the Mac of that case alone on another build, as the Mac's link was one from before the box's: on a client from
before 1515119ee the box's doctor says what it said that day (the neighbour's greeting taken, GATE, UNKNOWN-KEY
from the Mac over tcp) and holds no key of the Mac's.

Every machine is a listener on loopback with a scratch HOME of its own, no announcements and no sweep
(WATERLINK_LAN_OFF), a name of its own (WATERLINK_MACHINE_NAME) and ports found free at the start: loopback stands
in for another subnet, which only the place given reaches. The Mac's link (src/waterlink/mac.c) is built into the
scratch directory, or --binary is run in its place (an older one, to see the rows fail). It never reads or writes
the user's own ~/Library/Application Support/moonwater, and refuses to run where a scratch home would be the real
home, hold it or be inside its Library. A command run on a Mac's listener exits 126 (the Mac's link runs no
utilities), so a run is held linked by what it says and by what the far listener counts, not by its status.

    python3 test/link_group_admit.py --scratch DIR [--binary PATH] [--client PATH]

DIR is made if it is not there and must not be the real home, hold it, or be inside its Library. Mac only.
"""

import argparse
import base64
import os
import pwd
import re
import select
import shutil
import socket
import subprocess
import sys
import threading
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CLANG = '/opt/homebrew/opt/llvm/bin/clang'
ANSI = re.compile(rb'\x1b\[[0-9;]*m')
FAILED = []
# A record of the peers file (src/waterlink/waterlink.c, struct waterlink_peer): its key first, 32 bytes.
PEER_RECORD = 96


def check(what, held, said=b''):
    print(('ok    ' if held else 'FAIL  ') + what, flush=True)
    if not held:
        FAILED.append(what)
        if said:
            sys.stdout.write(said.decode('utf-8', 'replace').rstrip() + '\n')


def inside(path, under):
    return path == under or path.startswith(under + os.sep)


def build(out):
    sdk = subprocess.run(['xcrun', '--show-sdk-path'], capture_output=True, text=True, check=True).stdout.strip()
    subprocess.run([CLANG, '-isysroot', sdk, '-O2', '-w', '-fdefer-ts', '-fno-stack-protector', '-e', '_start',
                    '-o', out, 'src/waterlink/mac.c'], cwd=ROOT, check=True)


def low_port(taken):
    """A port nothing has, UDP and TCP, IPv4 and IPv6, and not one handed out already; below 32768, where no
    system's ephemeral range starts, so a listener there is taken for one (link_port_listens)."""
    while True:
        port = 20000 + int.from_bytes(os.urandom(2), 'little') % 12000
        if port in taken:
            continue
        try:
            for family, anywhere in ((socket.AF_INET, '0.0.0.0'), (socket.AF_INET6, '::')):
                for kind in (socket.SOCK_DGRAM, socket.SOCK_STREAM):
                    with socket.socket(family, kind) as held:
                        held.bind((anywhere, port))
        except OSError:
            continue
        taken.add(port)
        return port


class Forward(threading.Thread):
    """TCP on 127.0.0.1:listen, each connection piped both ways to 127.0.0.1:to, and nothing on UDP there: a place
    whose UDP is dark and whose TCP is open."""

    def __init__(self, listen, to):
        super().__init__(daemon=True)
        self.to = to
        self.server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.server.bind(('127.0.0.1', listen))
        self.server.listen(16)
        self.stopped = False

    def run(self):
        pairs = {}
        while not self.stopped:
            ready, _, _ = select.select([self.server] + list(pairs), [], [], 0.2)
            for s in ready:
                if s is self.server:
                    a, _ = self.server.accept()
                    try:
                        b = socket.create_connection(('127.0.0.1', self.to))
                    except OSError:
                        a.close()
                        continue
                    pairs[a], pairs[b] = b, a
                    continue
                try:
                    data = s.recv(65536)
                except OSError:
                    data = b''
                other = pairs.get(s)
                if not data or other is None:
                    for x in (s, other):
                        if x is not None:
                            pairs.pop(x, None)
                            x.close()
                    continue
                try:
                    other.sendall(data)
                except OSError:
                    pass
        for s in list(pairs) + [self.server]:
            s.close()


class Machine:
    """A listener on loopback at a scratch HOME: every run gets this environment and no other."""

    def __init__(self, binary, scratch, name, port, real_home):
        home = os.path.realpath(os.path.join(scratch, name))
        if inside(real_home, home) or inside(home, os.path.join(real_home, 'Library')):
            sys.exit('link_group_admit: refusing a home that is, holds or is inside the Library of the real home ' +
                     real_home)
        shutil.rmtree(home, ignore_errors=True)
        os.makedirs(os.path.join(home, 'Library', 'Application Support'))
        self.binary = binary
        self.home = home
        self.name = name
        self.port = port
        self.on = False

    def run(self, words, stdin_path=None, timeout=120, extra=None):
        env = {'HOME': self.home, 'PATH': '/usr/bin:/bin', 'LANG': 'C', 'WATERLINK_LAN_OFF': '1',
               'WATERLINK_MACHINE_NAME': self.name}
        env.update(extra or {})
        if os.path.realpath(env['HOME']) != self.home:
            sys.exit('link_group_admit: HOME is not the scratch home')
        with open(stdin_path or os.devnull, 'rb') as given:
            done = subprocess.run([self.binary] + words, stdin=given, capture_output=True, env=env,
                                  start_new_session=True, timeout=timeout)
        return done.returncode, ANSI.sub(b'', done.stdout + done.stderr)

    def start(self, transport='network'):
        self.run(['link', 'port', str(self.port)])
        self.run(['link', 'transport', transport])
        code, said = self.run(['link', 'on'])
        self.on = code == 0
        return code, said

    def stop(self):
        if self.on:
            self.run(['link', 'off'], timeout=30)

    def key(self):
        return self.run(['link', 'key'])[1].strip().decode()

    def group(self, scratch, line):
        path = os.path.join(scratch, self.name + '.group')
        with open(path, 'wb') as out:
            os.fchmod(out.fileno(), 0o600)
            out.write(line + b'\n')
        code, said = self.run(['link', 'group', 'add', '-'], path)
        os.remove(path)
        return code, said

    def public(self):
        """This machine's public key, its 32 bytes."""
        return base64.b64decode(self.key())

    def holds(self, key):
        """Whether this machine's peers file has a record of that key, read in the scratch home: by the key itself,
        not by a name or a count of greetings, which another machine could have given it."""
        path = os.path.join(self.home, 'Library', 'Application Support', 'moonwater', 'link.peers')
        try:
            with open(path, 'rb') as read:
                records = read.read()
        except OSError:
            return False
        whole = len(records) - len(records) % PEER_RECORD
        return any(records[at:at + 32] == key for at in range(0, whole, PEER_RECORD))

    def knows(self, name):
        """Whether `link` lists a machine of that name, and its line(s)."""
        said = self.run(['link'])[1]
        lines = [l for l in said.split(b'\n') if l.startswith(b'  ' + name.encode() + b' ')]
        return bool(lines), b'\n'.join(lines)

    def taken(self):
        """The listener's counts since it started: greetings taken, initiations taken, and the doctor's page."""
        said = self.run(['link', 'doctor'])[1]
        greetings = re.search(rb'taken: (\d+) greetings? of a code or group, (\d+) initiations? of a session', said)
        if not greetings:
            return 0, 0, said
        return int(greetings.group(1)), int(greetings.group(2)), said


def linked(said):
    """A client run that reached the machine: it did not say that nothing answered."""
    return b'did not answer' not in said and b'route direct:' not in said


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--scratch', required=True, help='a directory of this test\'s own')
    parser.add_argument('--binary', help='a link built already, in place of building src/waterlink/mac.c')
    parser.add_argument('--client', help='the link the Mac of row 6 runs, its listener and its dial (the rest run '
                                         'the --binary or the build); an older one, to see that row fail')
    options = parser.parse_args()
    real_home = os.path.realpath(pwd.getpwuid(os.getuid()).pw_dir)
    scratch = os.path.realpath(options.scratch)
    if scratch == real_home or inside(scratch, os.path.join(real_home, 'Library')) or inside(real_home, scratch):
        sys.exit('link_group_admit: --scratch must not be the real home, hold it, or be inside its Library')
    os.makedirs(scratch, exist_ok=True)
    binary = options.binary
    if not binary:
        binary = os.path.join(scratch, 'moonwater')
        build(binary)
    binary = os.path.realpath(binary)
    client = os.path.realpath(options.client) if options.client else binary

    taken = set()
    lab = b'lab:' + base64.b64encode(os.urandom(32))
    names = ['ant', 'bee', 'cat', 'dog', 'eel', 'fox', 'gnu', 'hen', 'box', 'owl', 'pig', 'mac']
    machines = {name: Machine(client if name == 'mac' else binary, scratch, name, low_port(taken), real_home)
                for name in names}
    forward = None
    try:
        # 1. Over UDP: ant has bee's record (its key and place), bee has nothing of ant's; both hold lab's key.
        ant, bee, cat, dog = machines['ant'], machines['bee'], machines['cat'], machines['dog']
        for m in (ant, bee):
            code, said = m.group(scratch, lab)
            check('%s joins group lab by its key' % m.name, code == 0 and b'in group lab' in said, said)
        for m in (ant, bee, cat, dog):
            code, said = m.start()
            check('%s listens on udp %d' % (m.name, m.port), code == 0, said)
        code, said = ant.run(['link', 'add', 'bee', bee.key(), '127.0.0.1:%d' % bee.port])
        check('ant has bee\'s record, by its key and place (no code, nothing on bee)', code == 0, said)
        code, said = ant.run(['link', 'bee', 'true'])
        check('udp: ant, a member bee does not know, links with bee on its first run: no pairing (exit %d)' % code,
              linked(said), said)
        known, line = bee.knows('ant')
        check('udp: and bee keeps ant as a member of lab, by ant\'s key',
              known and b'in group lab' in line and bee.holds(ant.public()), line)
        greetings, initiations, page = bee.taken()
        check('udp: bee took ant\'s greeting and then its initiation (%d greetings, %d initiations)' %
              (greetings, initiations), greetings >= 1 and initiations >= 1, page)

        # 2. A machine with another key under lab's name, and one of another group: never admitted.
        code, said = cat.group(scratch, b'lab:' + base64.b64encode(os.urandom(32)))
        check('cat joins a group called lab with another key', code == 0, said)
        code, said = dog.group(scratch, b'other:' + base64.b64encode(os.urandom(32)))
        check('dog joins another group', code == 0, said)
        greeted = bee.taken()[0]
        for m in (cat, dog):
            code, said = m.run(['link', 'add', 'bee', bee.key(), '127.0.0.1:%d' % bee.port])
            check('%s has bee\'s record' % m.name, code == 0, said)
            code, said = m.run(['link', 'bee', 'true'])
            check('%s, in no group with bee, does not link with it' % m.name, not linked(said), said)
            known, line = bee.knows(m.name)
            check('and bee keeps no record of %s' % m.name, not known, line)
        greetings, _, page = bee.taken()
        check('bee took no greeting of theirs, and says UNKNOWN-KEY of their initiations (%d greetings taken, '
              'GATE %s)' % (greetings, 'said' if re.search(rb'dropped \d+ GATE', page) else 'not said'),
              greetings == greeted and re.search(rb'dropped \d+ UNKNOWN-KEY', page) is not None, page)

        # 3. Over TCP, where UDP to the place is dark: fox listens on udp and tcp, and the place eel has for it is
        #    a TCP forwarder to it with nothing on UDP. Both hold lab's key, and fox has nothing of eel's.
        eel, fox = machines['eel'], machines['fox']
        place = low_port(taken)
        for m in (eel, fox):
            code, said = m.group(scratch, lab)
            check('%s joins group lab by its key' % m.name, code == 0, said)
            code, said = m.start('auto')
            check('%s listens on udp and tcp %d' % (m.name, m.port), code == 0, said)
        forward = Forward(place, fox.port)
        forward.start()
        code, said = eel.run(['link', 'add', 'fox', fox.key(), '127.0.0.1:%d' % place])
        check('eel has fox\'s record at a place whose UDP is dark', code == 0, said)
        code, said = eel.run(['link', 'fox', 'true'])
        check('tcp: eel, a member fox does not know, links with fox over tcp: no pairing (exit %d)' % code,
              linked(said) and b'over tcp' in said, said)
        known, line = fox.knows('eel')
        check('tcp: and fox keeps eel as a member of lab', known and b'in group lab' in line, line)

        # 4. A pairing by code with the other machine's address typed, as from another subnet: no sweep or
        #    announcement reaches it, only the place given. Both are in lab as well, for row 5.
        gnu, hen = machines['gnu'], machines['hen']
        for m in (gnu, hen):
            code, said = m.group(scratch, lab)
            check('%s joins group lab by its key' % m.name, code == 0, said)
            code, said = m.start()
            check('%s listens on udp %d' % (m.name, m.port), code == 0, said)
        out_path = os.path.join(scratch, 'gnu.wait')
        with open(out_path, 'wb') as out, open(os.devnull, 'rb') as nothing:
            waiting = subprocess.Popen([binary, 'link', 'pair'], stdin=nothing, stdout=out, stderr=subprocess.STDOUT,
                                       start_new_session=True,
                                       env={'HOME': gnu.home, 'PATH': '/usr/bin:/bin', 'LANG': 'C',
                                            'WATERLINK_LAN_OFF': '1', 'WATERLINK_MACHINE_NAME': 'gnu',
                                            'WATERLINK_PAIR_SECONDS': '40'})
        code_word = None
        until = time.time() + 10
        while code_word is None and time.time() < until:
            with open(out_path, 'rb') as read:
                found = re.search(rb'code ([0-9a-z]{4}-[0-9a-z]{4})', ANSI.sub(b'', read.read()))
            if found:
                code_word = found.group(1).decode()
            else:
                time.sleep(0.1)
        check('gnu waits with a code (%s)' % code_word, code_word is not None)
        if code_word:
            code, said = hen.run(['link', 'gnu', code_word, '127.0.0.1:%d' % gnu.port], timeout=60,
                                 extra={'WATERLINK_PAIR_SECONDS': '30'})
            check('code: hen links gnu by code at its address, from a place no sweep reaches (exit %d)' % code,
                  code == 0 and b'linked with gnu' in said, said)
        try:
            waiting.wait(timeout=60)
        except subprocess.TimeoutExpired:
            waiting.kill()
            waiting.wait()
        with open(out_path, 'rb') as read:
            printed = ANSI.sub(b'', read.read())
        check('code: and gnu\'s wait ends with hen linked (exit %d)' % waiting.returncode,
              waiting.returncode == 0 and b'linked with hen' in printed, printed)
        code, said = hen.run(['link', 'gnu', 'true'])
        check('code: hen reaches gnu after (exit %d)' % code, linked(said) and gnu.taken()[1] >= 1, said)

        # 5. gnu forgets hen, as a machine started again from its image has forgotten every machine: hen's
        #    listener dials gnu again on its own (the keeper), and gnu keeps hen again as a member of lab.
        code, said = gnu.run(['link', 'remove', 'hen'])
        check('gnu forgets hen', code == 0 and not gnu.knows('hen')[0], said)
        until = time.time() + 45
        known, line = False, b''
        while not known and time.time() < until:
            known, line = gnu.knows('hen')
            known = known and b'in group lab' in line
            if not known:
                time.sleep(0.5)
        check('keeper: hen\'s listener dials gnu, and gnu keeps hen again as a member of lab, with no pairing',
              known, line or gnu.taken()[2])

        # 6. As on the network of 2026-12-01. box listens on udp and tcp (auto) in lab and knows nobody; owl, a
        #    neighbour in lab, links with it first, so box has taken a greeting before mac has sent anything, and
        #    pig holds a key box no longer has (a record from before box was started again from its image), whose
        #    initiations box drops GATE. mac, in lab and a listener as well, has box's record and is not known
        #    there: UDP reaches box and is not answered (UNKNOWN-KEY is silent), and the dial goes on over TCP.
        #    The greeting box takes must be mac's own, so mac is looked for in box's peers file by its key.
        box, owl, pig, mac = machines['box'], machines['owl'], machines['pig'], machines['mac']
        for m in (box, owl, pig, mac):
            if m is not pig:
                code, said = m.group(scratch, lab)
                check('%s joins group lab by its key' % m.name, code == 0, said)
            code, said = m.start('auto')
            check('%s listens on udp and tcp %d' % (m.name, m.port), code == 0, said)
        code, said = owl.run(['link', 'add', 'box', box.key(), '127.0.0.1:%d' % box.port])
        check('owl has box\'s record', code == 0, said)
        code, said = owl.run(['link', 'box', 'true'])
        check('live: owl, a neighbour in lab, links with box first (exit %d)' % code, linked(said), said)
        code, said = pig.run(['link', 'add', 'box', base64.b64encode(os.urandom(32)).decode(),
                              '127.0.0.1:%d' % box.port])
        check('pig has a record at box\'s place of a key box does not hold', code == 0, said)
        code, said = pig.run(['link', 'box', 'true'])
        check('live: pig gets no link there', not linked(said), said)
        before, _, page = box.taken()
        check('live: box has taken a greeting, owl\'s, and dropped pig\'s initiations GATE (%d greetings taken)' %
              before, before >= 1 and box.holds(owl.public()) and re.search(rb'dropped \d+ GATE', page) is not None,
              page)
        code, said = mac.run(['link', 'add', 'box', box.key(), '127.0.0.1:%d' % box.port])
        check('mac has box\'s record, by its key and place (no code, nothing on box)', code == 0, said)
        code, said = mac.run(['link', 'box', 'true'])
        check('live: mac, a member box does not know, links with box over udp, then tcp: no pairing (exit %d)' % code,
              linked(said), said)
        greetings, _, page = box.taken()
        check('live: and box keeps mac by mac\'s own key, a greeting of mac\'s taken and not only owl\'s (%d greetings '
              'taken, %d before mac dialled)' % (greetings, before), box.holds(mac.public()) and greetings > before,
              page)
    finally:
        if forward:
            forward.stopped = True
        for m in machines.values():
            m.stop()

    print('link_group_admit: %d failed' % len(FAILED))
    sys.exit(1 if FAILED else 0)


if __name__ == '__main__':
    main()
