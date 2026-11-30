#!/usr/bin/env python3
"""
test/link_key_gate.py: a group's key changed by hand is asked twice at the terminal (src/waterlink/command.c,
link_key_gate_ask), driven as a person would drive it: the Mac's link (src/waterlink/mac.c) built into a scratch
directory and run there with HOME a scratch home of its own, at a pseudo-terminal that types the answers, or with
no terminal at all. It never reads or writes the user's own ~/Library/Application Support/moonwater.

    python3 test/link_key_gate.py --scratch DIR

DIR is made if it is not there and must not be inside the real home's Library. The pure asking
(test/link_key_gate.c) is built and run first. Mac only: the build line is mac.c's.
"""

import argparse
import base64
import hashlib
import os
import pty
import re
import select
import shutil
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CLANG = '/opt/homebrew/opt/llvm/bin/clang'
PHRASE = b'join anyway'
ANSI = re.compile(rb'\x1b\[[0-9;]*m')
FAILED = []


def check(what, held, said=b''):
    print(('ok    ' if held else 'FAIL  ') + what)
    if not held:
        FAILED.append(what)
        if said:
            sys.stdout.write(said.decode('utf-8', 'replace') + '\n')


def build(source, out):
    sdk = subprocess.run(['xcrun', '--show-sdk-path'], capture_output=True, text=True, check=True).stdout.strip()
    subprocess.run([CLANG, '-isysroot', sdk, '-O2', '-w', '-fdefer-ts', '-fno-stack-protector', '-e', '_start',
                    '-o', out, source], cwd=ROOT, check=True)


def fingerprint(key):
    return hashlib.sha256(b'waterlink group fingerprint' + key).hexdigest()[:8]


def derived(namespace, secret):
    return hashlib.pbkdf2_hmac('sha256', secret, b'waterlink group 1 ' + namespace, 600000, 32)


class Machine:
    """The link at a scratch HOME: every run gets this environment and no other."""

    def __init__(self, binary, home):
        self.binary = binary
        self.home = home
        os.makedirs(os.path.join(home, 'Library', 'Application Support'), exist_ok=True)

    def environment(self, extra=None):
        env = {'HOME': self.home, 'PATH': '/usr/bin:/bin', 'LANG': 'C'}
        env.update(extra or {})
        return env

    def alone(self, words, stdin_path=None):
        """No controlling terminal (a session of its own), standard input from a file: a script's run."""
        with open(stdin_path or os.devnull, 'rb') as given:
            done = subprocess.run([self.binary] + words, stdin=given, capture_output=True,
                                  env=self.environment(), start_new_session=True, timeout=120)
        return done.returncode, ANSI.sub(b'', done.stdout + done.stderr)

    def at_terminal(self, words, stdin_path, answers, extra=None, background=False, limit=60):
        """A pseudo-terminal as the controlling terminal, standard input from the file (the key), and answers
        typed at the terminal: each a (prompt, text) pair, text typed once the prompt has been said since the
        last answer, None for Control-D. background runs the command in a process group of its own, which is
        not the terminal's foreground one."""
        given = os.open(stdin_path, os.O_RDONLY)
        pid, master = pty.fork()
        if pid == 0:
            try:
                os.dup2(given, 0)
                if background:
                    child = os.fork()
                    if child == 0:
                        os.setpgid(0, 0)
                        os.execve(self.binary, [self.binary] + words, self.environment(extra))
                    _, status = os.waitpid(child, 0)
                    os._exit(os.waitstatus_to_exitcode(status) & 0xff)
                os.execve(self.binary, [self.binary] + words, self.environment(extra))
            finally:
                os._exit(127)
        os.close(given)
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
        return os.waitstatus_to_exitcode(status), ANSI.sub(b'', said)

    def key(self, name):
        code, said = self.alone(['link', 'group', 'key', name])
        if code:
            return None
        text = said.strip().split(b'\n')[-1]
        return base64.b64decode(text.split(b':', 1)[1]) if text.startswith(name + b':') else None


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--scratch', required=True, help='a directory of this test\'s own')
    options = parser.parse_args()
    scratch = os.path.realpath(options.scratch)
    real = os.path.realpath(os.path.join(os.path.expanduser('~'), 'Library'))
    if scratch == real or scratch.startswith(real + os.sep):
        sys.exit('link_key_gate: --scratch must not be inside ' + real)
    os.makedirs(scratch, exist_ok=True)
    home = os.path.join(scratch, 'home')
    shutil.rmtree(home, ignore_errors=True)

    pure = os.path.join(scratch, 'link_key_gate')
    try:
        build('test/link_key_gate.c', pure)
        done = subprocess.run([pure], capture_output=True)
        check('the asking with no terminal (test/link_key_gate.c): ' +
              (done.stdout + done.stderr).decode().strip(), done.returncode == 0, done.stdout + done.stderr)
    except subprocess.CalledProcessError:
        check('the asking with no terminal (test/link_key_gate.c) builds', False)

    binary = os.path.join(scratch, 'moonwater')
    build('src/waterlink/mac.c', binary)
    machine = Machine(binary, home)

    keys = {}
    for name in ('a', 'b'):
        keys[name] = os.urandom(32)
        path = os.path.join(scratch, 'key-' + name)
        with open(path, 'wb') as out:
            os.fchmod(out.fileno(), 0o600)
            out.write(b'lab:' + base64.b64encode(keys[name]) + b'\n')
        keys[name + '-path'] = path
    a, b = keys['a'], keys['b']
    print('key a %s, key b %s' % (fingerprint(a), fingerprint(b)))

    # A group this machine is not in, and the same key again: no question, with no terminal.
    code, said = machine.alone(['link', 'group', 'add', '-'], keys['a-path'])
    check('a new group joins with no terminal and no question', code == 0 and b'!!!!' not in said and
          machine.key(b'lab') == a, said)
    code, said = machine.alone(['link', 'group', 'add', '-'], keys['a-path'])
    check('the same key again joins with no question', code == 0 and b'!!!!' not in said and
          b'GROUP-KEY' not in said and machine.key(b'lab') == a, said)

    # Another key, no terminal: refused at once, loudly, and nothing changes.
    code, said = machine.alone(['link', 'group', 'add', '-'], keys['b-path'])
    check('another key with no terminal is refused', code != 0 and machine.key(b'lab') == a, said)
    check('... with the banner, both fingerprints and the reason', b'WARNING: THE KEY OF GROUP lab IS CHANGING' in said
          and fingerprint(a).encode() in said and fingerprint(b).encode() in said and
          b'not joined: the key of lab was not changed: this command has no terminal to ask at' in said, said)

    # At a terminal: each way of answering that is not twice the phrase.
    refusals = [
        ('a wrong first answer', [(b'(120 seconds): ', b'yes')], b'the answer was not join anyway', False),
        ('an empty first answer', [(b'(120 seconds): ', b'')], b'the answer was not join anyway', False),
        ('capitals', [(b'(120 seconds): ', b'Join Anyway')], b'the answer was not join anyway', False),
        ('the end of input first', [(b'(120 seconds): ', None)], b'no answer came from the terminal', False),
        ('a wrong second answer', [(b'(120 seconds): ', PHRASE), (b'again and Enter: ', b'no')],
         b'the answer was not join anyway', True),
        ('an empty second answer', [(b'(120 seconds): ', PHRASE), (b'again and Enter: ', b'')],
         b'the answer was not join anyway', True),
        ('the end of input second', [(b'(120 seconds): ', PHRASE), (b'again and Enter: ', None)],
         b'no answer came from the terminal', True),
    ]
    for what, answers, why, second in refusals:
        code, said = machine.at_terminal(['link', 'group', 'add', '-'], keys['b-path'], answers)
        check('at a terminal, %s refuses and the key stays' % what,
              code != 0 and machine.key(b'lab') == a and why in said and
              b'not joined: the key of lab was not changed' in said and
              (b'ONCE MORE' in said) == second, said)

    # The time runs out (shortened for the test: a longer time is never taken).
    began = time.monotonic()
    code, said = machine.at_terminal(['link', 'group', 'add', '-'], keys['b-path'], [],
                                     extra={'WATERLINK_KEY_GATE_SECONDS': '2'})
    check('no answer in the time refuses by itself, and the key stays',
          code != 0 and machine.key(b'lab') == a and b'2 seconds passed before both answers' in said and
          time.monotonic() - began < 30, said)
    code, said = machine.at_terminal(['link', 'group', 'add', '-'], keys['b-path'],
                                     [(b'(2 seconds): ', PHRASE)], extra={'WATERLINK_KEY_GATE_SECONDS': '2'})
    check('one answer in time and no second refuses when the time runs out',
          code != 0 and machine.key(b'lab') == a and b'ONCE MORE' in said and b'2 seconds passed' in said, said)
    code, said = machine.at_terminal(['link', 'group', 'add', '-'], keys['b-path'], [(b'seconds): ', b'no')],
                                     extra={'WATERLINK_KEY_GATE_SECONDS': '100000'})
    check('a longer time than 120 seconds is never taken',
          b'(120 seconds): ' in said and code != 0 and machine.key(b'lab') == a, said)

    # A terminal this command is not in the foreground of is no terminal to ask at.
    code, said = machine.at_terminal(['link', 'group', 'add', '-'], keys['b-path'], [], background=True)
    check('in the background of its terminal it is refused and the key stays',
          code != 0 and machine.key(b'lab') == a and b"not in its terminal's foreground" in said, said)

    # Twice the phrase: the key changes, and says so.
    code, said = machine.at_terminal(['link', 'group', 'add', '-'], keys['b-path'],
                                     [(b'(120 seconds): ', PHRASE), (b'again and Enter: ', PHRASE)])
    check('at a terminal, join anyway twice changes the key', code == 0 and machine.key(b'lab') == b, said)
    check('... after the banner, with both fingerprints, and GROUP-KEY after',
          said.count(b'!' * 80 + b'\r\n') == 4 and b'THE KEY OF GROUP lab IS CHANGING' in said and
          b'MACHINES THAT HAVE THE OLD KEY (%s) STOP SEEING THIS' % fingerprint(a).encode() in said and
          b"THE GROUP'S GRANTS ARE KEPT ONLY FOR THE NEW KEY (%s)" % fingerprint(b).encode() in said and
          b'NOTHING CAN BE UNDONE BY THIS COMMAND' in said and
          b'ONCE MORE: THE KEY OF GROUP lab CHANGES FROM %s TO %s' % (fingerprint(a).encode(),
                                                                       fingerprint(b).encode()) in said and
          b'GROUP-KEY: group lab had another key here' in said, said)

    # The secret's way in: link group NAME - with the secret on standard input.
    secret_path = os.path.join(scratch, 'secret')
    with open(secret_path, 'wb') as out:
        os.fchmod(out.fileno(), 0o600)
        out.write(b'a secret of the test, long enough\n')
    from_secret = derived(b'lab', b'a secret of the test, long enough')
    code, said = machine.alone(['link', 'group', 'lab', '-'], secret_path)
    check('a secret that derives another key, with no terminal, is refused',
          code != 0 and machine.key(b'lab') == b and
          b'not joined: the key of lab was not changed: this command has no terminal to ask at' in said, said)
    code, said = machine.at_terminal(['link', 'group', 'lab', '-'], secret_path,
                                     [(b'(120 seconds): ', PHRASE), (b'again and Enter: ', b'nope')])
    check('a secret at a terminal with a wrong second answer is refused',
          code != 0 and machine.key(b'lab') == b, said)
    code, said = machine.at_terminal(['link', 'group', 'lab', '-'], secret_path,
                                     [(b'(120 seconds): ', PHRASE), (b'again and Enter: ', PHRASE)])
    check('a secret at a terminal with join anyway twice changes the key to what it derives',
          code == 0 and machine.key(b'lab') == from_secret and
          (b"group lab's key fingerprint is %s" % fingerprint(from_secret).encode()) in said, said)
    code, said = machine.alone(['link', 'group', 'lab', '-'], secret_path)
    check('the same secret again joins with no question', code == 0 and b'!!!!' not in said and
          machine.key(b'lab') == from_secret, said)
    code, said = machine.alone(['link', 'group', 'lab'])
    check('the group joined again with no secret asks nothing', code == 0 and b'!!!!' not in said and
          machine.key(b'lab') == from_secret, said)

    # A second group this machine is not in, by a secret: new, no question.
    code, said = machine.alone(['link', 'group', 'other', '-'], secret_path)
    check('a new group by a secret joins with no question', code == 0 and b'!!!!' not in said, said)

    print('link_key_gate: %d failed' % len(FAILED) if FAILED else 'link_key_gate: every check holds')
    return 1 if FAILED else 0


if __name__ == '__main__':
    sys.exit(main())
