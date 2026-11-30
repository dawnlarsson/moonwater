#!/usr/bin/env python3
"""
test/link_security.py: the link's security rows and its fuzz loops, built and run in a scratch home.

test/link_security.c holds the regressions (a stranger's stream connection is nobody's carrier, a cookie proves
nothing, a greeting moves a record only to a network's place, a session writes the places file only so often, a key
line that fills its room is refused). test/link_fuzz.c runs every parser that reads another machine's bytes, or a
file a person may have been handed, over random and mutated inputs under AddressSanitizer and
UndefinedBehaviorSanitizer for a bounded time.

Both are built as the Mac's link is (src/waterlink/mac.c: the tree's sources in one unit, entered at lib.c's _start)
and run with HOME a home of this test's own, as test/link_status_readonly.py does. They keep records under
$HOME/Library/Application Support/moonwater, so each refuses to start unless $HOME/.moonwater-test-scratch is
there, which is made here and nowhere else; and this refuses a scratch directory that is the real home or inside
its Library.

    python3 test/link_security.py --scratch DIR                 the regression rows
    python3 test/link_security.py --scratch DIR --fuzz 120      the fuzz loops, 120 seconds in all
    python3 test/link_security.py --scratch DIR --tree OLD      the rows built against another tree's src
                                                                (an older one, to see them fail)

DIR is made if it is not there. --seed N starts the fuzz loops from another seed (the one used is printed, and a
crash is found again from it). Mac only.
"""

import argparse
import os
import pwd
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CLANG = '/opt/homebrew/opt/llvm/bin/clang'
MARKER = '.moonwater-test-scratch'


def inside(path, under):
    return path == under or path.startswith(under + os.sep)


def build(tree, source, out, sanitize):
    """The unit at test/NAME built against tree's src: the test's own file is always this tree's."""
    sdk = subprocess.run(['xcrun', '--show-sdk-path'], capture_output=True, text=True, check=True).stdout.strip()
    words = [CLANG, '-isysroot', sdk, '-w', '-fdefer-ts', '-fno-stack-protector', '-e', '_start']
    words += ['-O1', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
              '-fno-omit-frame-pointer'] if sanitize else ['-O2']
    unit = os.path.join(ROOT, 'test', source)
    if os.path.realpath(tree) != os.path.realpath(ROOT):
        # The unit includes ../src/...: a copy of it beside the other tree's src finds that tree's.
        os.makedirs(os.path.join(tree, 'test'), exist_ok=True)
        unit = os.path.join(tree, 'test', source)
        shutil.copyfile(os.path.join(ROOT, 'test', source), unit)
    subprocess.run(words + ['-o', out, unit], cwd=tree, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--scratch', required=True, help='a directory of this test\'s own')
    parser.add_argument('--tree', default=ROOT, help='the tree whose src the rows are built against (this one)')
    parser.add_argument('--fuzz', type=int, metavar='SECONDS', help='run the fuzz loops for this long, not the rows')
    parser.add_argument('--seed', type=int, default=0, help='the fuzz loops\' seed (0: the clock)')
    options = parser.parse_args()
    real_home = os.path.realpath(pwd.getpwuid(os.getuid()).pw_dir)
    scratch = os.path.realpath(options.scratch)
    if scratch == real_home or inside(scratch, os.path.join(real_home, 'Library')) or inside(real_home, scratch):
        sys.exit('link_security: --scratch must not be the real home, hold it, or be inside its Library')
    os.makedirs(scratch, exist_ok=True)
    home = os.path.join(scratch, 'home')
    shutil.rmtree(home, ignore_errors=True)
    os.makedirs(os.path.join(home, 'Library', 'Application Support'))
    if os.path.realpath(home) == real_home:
        sys.exit('link_security: refusing the real home ' + real_home)
    with open(os.path.join(home, MARKER), 'w') as out:
        out.write('a scratch home of test/link_security.py\n')

    fuzz = options.fuzz is not None
    source = 'link_fuzz.c' if fuzz else 'link_security.c'
    binary = os.path.join(scratch, 'link_fuzz' if fuzz else 'link_security')
    build(options.tree, source, binary, sanitize=fuzz)
    env = {'HOME': home, 'PATH': '/usr/bin:/bin', 'LANG': 'C',
           'ASAN_OPTIONS': 'abort_on_error=0:detect_leaks=0:exitcode=99',
           'UBSAN_OPTIONS': 'print_stacktrace=1:halt_on_error=1:exitcode=99'}
    words = [binary]
    if fuzz:
        words += [str(max(1, options.fuzz)), str(options.seed)]
    with open(os.devnull, 'rb') as nothing:
        done = subprocess.run(words, stdin=nothing, env=env, cwd=scratch, start_new_session=True,
                              timeout=(options.fuzz or 0) + 600)
    sys.exit(done.returncode)


if __name__ == '__main__':
    main()
