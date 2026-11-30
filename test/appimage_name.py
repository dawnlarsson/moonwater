#!/usr/bin/env python3
"""
test/appimage_name.py: the name an AppImage's file is given, in the two places that make it, held to each other and
to their bounds.

ui_apps_appimage_name (src/canvas/ui/ui.c) names an AppImage in ~/Applications for the launcher's list, in the
compositor and in every program that lists the apps, into a room of 64 bytes on its caller's stack; name_of, in the
appimage profile's helper (the Python in src/bowl.c's bowl_appimage_script), names it for the folder it is unpacked
into and the entry it is listed by. The file's name is whatever a download, an archive or a bowl's program called it.

The two functions are cut out of the sources as they are, the C one built with its caller's room under
AddressSanitizer, and both run over the same names:

    every name is the same from both, 48 bytes at most, and made of the id's bytes alone
    a stem of 65 to 246 bytes writes nothing past the room (it wrote up to 182 bytes past it)
    no name is "." or "..", which the helper joins to a folder it then takes away whole

    python3 test/appimage_name.py --scratch DIR [--tree OLD]

--tree reads another tree's sources (an older one, to see the rows fail). It needs a C compiler with
AddressSanitizer: clang, or Homebrew's at /opt/homebrew/opt/llvm/bin/clang.
"""

import argparse
import ast
import os
import random
import re
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FAILED = []

HARNESS = r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef unsigned long positive;
typedef int b32;
#define address_to *
#define memory_copy memcpy
%s
/* One stem a line, in hex; the name it is given, in hex, a line each. The stem is in a block of its own length, so a
   read past it is seen, and the name in the 64 bytes its caller has (ui_apps_appimages). */
int main(void)
{
        static char line[4096];
        while (fgets(line, sizeof line, stdin))
        {
                size_t digits = strcspn(line, "\n"), length = digits / 2;
                char *stem = malloc(length ? length : 1);
                char name[64];
                positive made;
                for (size_t at = 0; at < length; at++)
                {
                        unsigned int byte = 0;
                        sscanf(line + 2 * at, "%%2x", &byte);
                        stem[at] = (char)byte;
                }
                made = ui_apps_appimage_name(stem, length, name);
                if (made != strlen(name))
                        printf("!length\n");
                else
                {
                        for (positive at = 0; at < made; at++)
                                printf("%%02x", (unsigned char)name[at]);
                        printf("\n");
                }
                fflush(stdout);
                free(stem);
        }
        return 0;
}
'''


def check(what, held, said=''):
    print(('ok    ' if held else 'FAIL  ') + what)
    if not held:
        FAILED.append(what)
        if said:
            print(said.rstrip())


def c_function(text, name, needed=True):
    found = re.search(r'(?m)^static [^\n;]*\b%s\([^\n]*\n\{\n.*?\n\}\n' % re.escape(name), text, re.S)
    if not found and needed:
        sys.exit('appimage_name: %s is not in src/canvas/ui/ui.c as a function of its own' % name)
    return found.group(0) if found else ''


def helper_name_of(tree):
    """name_of as the helper has it: the script's C string read as the text it is, and that one function of it run."""
    with open(os.path.join(tree, 'src', 'bowl.c'), encoding='utf-8') as source:
        text = source.read()
    begin = text.index('static const char bowl_appimage_script[] =')
    body = text[begin:text.index('";\n', begin) + 1]
    script = ''.join(ast.literal_eval(piece) for piece in re.findall(r'(?m)^\s*("(?:[^"\\]|\\.)*")', body))
    found = re.search(r'(?m)^def name_of\(path\):\n(?:[ \t]+[^\n]*\n)+', script)
    if not found:
        sys.exit('appimage_name: the helper in src/bowl.c has no name_of')
    space = {'os': os, 're': re}
    exec(found.group(0), space)
    return space['name_of']


def compiler():
    """The compiler's words: Homebrew's clang on a Mac, with the SDK it does not find by itself."""
    for candidate in ('/opt/homebrew/opt/llvm/bin/clang', shutil.which('clang'), shutil.which('cc')):
        if candidate and os.path.exists(candidate):
            if sys.platform == 'darwin':
                sdk = subprocess.run(['xcrun', '--show-sdk-path'], capture_output=True, text=True).stdout.strip()
                return [candidate] + (['-isysroot', sdk] if sdk else [])
            return [candidate]
    sys.exit('appimage_name: no C compiler here')


def names_of(binary, stems):
    """The C function's name for each stem, or None for the ones from where it stopped (the sanitizer's words too)."""
    given = ''.join(stem.hex() + '\n' for stem in stems).encode()
    done = subprocess.run([binary], input=given, capture_output=True, timeout=120,
                          env={'ASAN_OPTIONS': 'detect_leaks=0:abort_on_error=0', 'PATH': '/usr/bin:/bin'})
    lines = done.stdout.decode().split('\n')[:-1]
    made = [None if line.startswith('!') else bytes.fromhex(line) for line in lines]
    return made + [None] * (len(stems) - len(made)), done.stderr.decode('utf-8', 'replace')


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--scratch', required=True, help='a directory of this test\'s own, for the built harness')
    parser.add_argument('--tree', default=ROOT, help='the tree whose sources are read (this one)')
    options = parser.parse_args()
    os.makedirs(options.scratch, exist_ok=True)

    with open(os.path.join(options.tree, 'src', 'canvas', 'ui', 'ui.c'), encoding='utf-8', errors='replace') as source:
        ui = source.read()
    room = re.search(r'(?m)^#define UI_APPS_APPIMAGE_NAME[^\n]*\n', ui)
    cut = (room.group(0) if room else '') + c_function(ui, 'ui_apps_id_byte') + \
        c_function(ui, 'ui_apps_appimage_dash', needed=False) + c_function(ui, 'ui_apps_appimage_name')
    unit = os.path.join(options.scratch, 'appimage_name.c')
    binary = os.path.join(options.scratch, 'appimage_name')
    with open(unit, 'w') as out:
        out.write(HARNESS % cut)
    subprocess.run(compiler() + ['-O1', '-g', '-w', '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                                 '-o', binary, unit], check=True)
    name_of = helper_name_of(options.tree)

    # Names of a length the room has always held: the two say the same, in the id's bytes, 48 at the most.
    random.seed(20261130)
    alphabet = b'abcXYZ019._+-- \\\t\x01\xc3\xa5\xff'  # no '/': a file's name has none
    stems = [b'', b'a', b'-', b'---', b'krita-5.2.2-x86_64', b'My App (1)', b' lead and trail ', b'--a--b--', b'a' * 48,
             b'a' * 49, b'a' * 47 + b'-b', b'a' * 47 + b'--', b'-' + b'a' * 48, b'a' * 48 + b'-', b'\xc3\xa5pp', b'.', b'..',
             b' .. ', b'-.-', b'...', b'.' * 48, b'.a.', b'a/b', b'a\nb']
    stems += [bytes(random.choice(alphabet) for _ in range(random.randrange(0, 60))) for _ in range(600)]
    stems = [stem for stem in stems if b'\0' not in stem and b'/' not in stem]
    made, said = names_of(binary, stems)
    same = [stem for stem, name in zip(stems, made)
            if name is None or name.decode('latin-1') != name_of(os.fsdecode(stem + b'.AppImage'))]
    check('%d names of up to 59 bytes: the launcher\'s and the helper\'s are one' % len(stems), not same,
          'first that differs: %r\n%s' % (same[0] if same else b'', said[-600:]))
    check('each is 1 to 48 bytes of letters, digits and . _ + -',
          all(name is not None and re.fullmatch(rb'[A-Za-z0-9._+-]{1,48}', name) for name in made))
    dots = [stem for stem, name in zip(stems, made) if name is not None and not name.strip(b'.')]
    check('none is ".", ".." or dots alone, which are no names in a folder', not dots,
          'a stem named so: %r' % (dots[0] if dots else b''))
    helper_dots = [stem for stem in stems if not name_of(os.fsdecode(stem + b'.AppImage')).strip('.')]
    check('nor is the helper\'s, which takes the folder of that name away whole', not helper_dots,
          'a stem named so by name_of: %r' % (helper_dots[0] if helper_dots else b''))

    # Names past the room: a file's name is 255 bytes, and its stem 246.
    long_stems = [b'a' * 63, b'a' * 64, b'a' * 65, b'a' * 100, b'-a' * 100, b'a.' * 123, b'x' * 246, b' ' * 200 + b'a' * 46,
                  b'a' * 46 + b' ' * 200]
    long_stems += [bytes(random.choice(alphabet) for _ in range(random.randrange(60, 247))) for _ in range(200)]
    long_stems = [stem for stem in long_stems if b'\0' not in stem and b'/' not in stem]
    made, said = names_of(binary, long_stems)
    stopped = [stem for stem, name in zip(long_stems, made) if name is None]
    check('%d stems of 60 to 246 bytes write nothing past the 64 bytes their caller has' % len(long_stems), not stopped,
          'stopped at a stem of %d bytes:\n%s' % (len(stopped[0]) if stopped else 0,
                                                   '\n'.join(said.split('\n')[:6])))
    differ = [stem for stem, name in zip(long_stems, made)
              if name is not None and name.decode('latin-1') != name_of(os.fsdecode(stem + b'.AppImage'))]
    check('and the launcher\'s and the helper\'s names for them are one', not stopped and not differ,
          'first that differs: %r' % (differ[0] if differ else b''))

    print('appimage_name: %s' % ('every check holds' if not FAILED else '%d failed' % len(FAILED)))
    sys.exit(1 if FAILED else 0)


if __name__ == '__main__':
    main()
