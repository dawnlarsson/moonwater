#!/usr/bin/env python3
"""The split of src/canvas/compositor.c into the files of src/canvas/compositor/ (4d3b986a), and the carry of work across it.

    python3 test/compositor_split.py --check            the split as it stands: compositor.c includes the parts there are, each once
                                                        and in the cut list's order; put back, the parts are one text with no part's
                                                        include left, which test/differential.py's compositor_text gives and in
                                                        which the four sections the core_state lane cuts for CHECK_canvas_cells are
                                                        each once; every mutation of test/ui_mutations.py that edits the compositor
                                                        names the file its text is in
    python3 test/compositor_split.py --carry BRANCH [--split REV]
                                                        BRANCH's commits since the commit the split was made on, each cut the same
                                                        way, as commits on the split: refs/heads/carried/BRANCH
    python3 test/compositor_split.py --prove BRANCH     --carry onto a scratch split of where BRANCH left main, and the carried tree
                                                        held to the views of BRANCH unsplit (gcc -E -P of the shell, the build tool
                                                        and every check section that includes the compositor); nothing is kept

compositor.c stays the one translation unit it was: each part holds one run of it, in its order, and compositor.c includes
them where the runs were. The cut list (CUTS) is names, not line numbers: a run starts at a function (its name) or at a
section's own opening line, and goes on to the next entry. The split was applied by this tool's --apply (4d3b986a), which,
with the check it made in a copy of the tree before, is gone now that the parts are the source: what a branch from before
the split needs is the carry, which cuts each of its commits' compositor.c by the same list. The general tool for the next
splits is test/split.py.
"""

import argparse
import ast
import hashlib
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile


def source_text(path, **options):
    """path's text, and for a file test/split.py cut in parts (path.c includes each part, path/part.c, where its text
       stood) the text it had before the cut: each part put back in its place, without its header, its includes as
       path.c had them."""
    path = pathlib.Path(path)
    text = path.read_text(**options)
    folder = path.parent / path.stem
    if path.suffix != ".c" or not folder.is_dir():
        return text

    def part(match):
        body = (folder / match.group(1)).read_text(**options)
        head = re.match(r"/\*\n {8}\S*%s/%s: .*?\n\*/\n\n" % (re.escape(path.stem), re.escape(match.group(1))), body, re.S)
        return re.sub(r'^(\s*#\s*include\s+")\.\./', r"\1", body[head.end():] if head else body, flags=re.M)
    return re.sub(r'^#include "%s/([\w.]+)".*\n' % re.escape(path.stem), part, text, flags=re.M)


ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'test/assembly'))
from inventory import function_header, lex  # noqa: E402

SOURCE = 'src/canvas/compositor.c'
PARTS = 'src/canvas/compositor'

# The cut list, in the file's order: each entry starts a run at a function (its name) or at a section's opening line (its
# text), and the run goes on to the next entry. 'compositor.c' is a run that stays in compositor.c itself. The text before
# the first entry (the header, the switches, ui/ui.c, the sound server's page and gpu.c with its stand-ins) stays too.
CUTS = [
    ('compose.c', 'compositor_px1',
     "the look on the processor and the card's frames: windows, lines, corners, the panel's tabs, the scene and its plan"),
    ('keymap.c', '/* ---- keymap: what a key means ---- */',
     'what a key means: the layouts, dead keys and the held modifiers'),
    ('pointer.c', '/* ---- pointer: what a hand means ---- */',
     "what a hand means: the gain, the repeat, the shake, the pointer's shapes and its picture"),
    ('outputs.c', '/* ---- outputs: the screens one desktop spans ---- */',
     "the screens one desktop spans: a point and a window kept on them, the snap's rules, a screen's cells"),
    ('compositor.c', 'compositor_predict_px',
     "the kernel's DRM and evdev interface and the compositor's own state"),
    ('pacing_rows.asm.c', 'prows_next',
     'compositor row-bitset, atomic door-pop, and vblank/pacing primitives in assembly'),
    ('damage.c', 'compositor_area',
     "what changed: rectangles and damage, landings and glides, the snap preview's state, a row's pixels and runs, the frames and the bands"),
    ('glass.c', 'compositor_glass_reach',
     "the glass under the panel and the tabs: the grain, the frost, the blur and its scene"),
    ('scanout.c', '/* ---- a window shown straight from its buffer ---- */',
     'what the card scans out: a window straight from its buffer, the record, the flip and its time, the planes, a turned screen'),
    ('gpu_host.c', 'compositor_gpu_publish',
     "the card's part of a present: the render node's state, the scene and the window lists drawn on it, its hangs and its wake"),
    ('present.c', 'compositor_metric_publish',
     "a present: the metrics, the loop's tick and the frame composed and shown"),
    ('kms.c', 'compositor_said',
     'the card: the displays and their modes, the scanouts and plates, the space taken, the card found and opened, the cursor plane'),
    ('session.c', 'compositor_virtual',
     'the session: a machine that slept, the settings read and published, the input devices found, the doors and their threads'),
    ('manage.c', 'compositor_stack_remove',
     'the windows: the stack and the keys, grips and dividers, tiles and the grid, places, a row taken and let go, the keyboard on the screen, the clipboard, popups'),
    ('scenes.c', 'compositor_scenes_fit',
     "the Scenes overview's layout: a Scene's windows in a grid (no overlap), the strip of Scene cards, the hit test"),
    ('mobile.c', 'compositor_mobile_safe_of',
     "mobile mode: every app a fullscreen Scene in the safe area, the status bar, the screens at their density's scale"),
    ('wallpaper.c', 'compositor_wallpaper_draw',
     "each Scene's wallpaper: its word kept and asked for, the miniatures of the words, the editor over a Scene"),
    ('input.c', 'compositor_latency',
     "what a person does: the keys and the chords, the volume, the hand's motion and buttons, the prediction, the wheel and the pad, the marks and touch"),
    ('iio.c', 'compositor_iio_read',
     'the IIO sensors read as sysfs gives them: the accelerometer, the ambient light, the proximity, and the directory walk'),
    ('sensors.c', 'compositor_sensors_step',
     'what the sensors do to the built-in screen: turned by the device in mobile mode, the backlight by the light'),
    ('access.c', 'compositor_access_step',
     'the desktop with no mouse to hand: a controller (and next a switch, the keys as a pointer, dwell) as the pointer and the actions'),
    ('tray.c', 'compositor_tray_look',
     "the tray: the bus's StatusNotifierItems and the X11 icons, their pictures, places, presses and menus"),
    ('cast.c', 'compositor_cast_present',
     "the capture engine's video: the shares' rings, made when the person picks and composed into at the presents"),
    ('compositor.c', 'compositor_table_memfd',
     'the table and its doors, the signals and uevents, a headless screen, the options, the startup and the loop'),
]

END_MARKER = re.compile(r'\s*/\* ---- end of .* ---- \*/\s*$')
INCLUDE = re.compile(r'^(\s*#\s*include\s+")(?!/)', re.M)
UNINCLUDE = re.compile(r'^(\s*#\s*include\s+")\.\./', re.M)
PART_LINE = re.compile(r'^#include "compositor/([\w.]+)".*\n', re.M)

# The preprocessor's view the split is held to: the types row's (test/run gate_types), the build without the shim and the
# card, the build tool, and test/checks.c the way freestanding_check builds every section that includes the compositor
# (check_sections: the CHECK_ names of the conditional each #include of compositor.c in test/checks.c sits in).
FREESTANDING = ['-O2', '-march=x86-64', '-fno-builtin', '-fno-stack-protector']
VIEWS = [
    ('programs/shell.c', ['-O2', '-DCONFIG_MOONWATER_WAYLAND']),
    ('programs/shell.c', ['-O2', '-DSHELL_NO_WAYLAND', '-DSHELL_NO_GPU']),
    ('src/build/build.c', ['-O2', '-DCONFIG_MOONWATER_WAYLAND']),
]


def check_sections(text):
    """The sections of test/checks.c that include the compositor: for each #include of it, the CHECK_ names of the innermost
       conditional around it that names any."""
    open_at, names = [], []
    for line in text.split('\n'):
        word = re.match(r'\s*#\s*(\w+)', line)
        word = word.group(1) if word else ''
        if word in ('if', 'ifdef', 'ifndef'):
            open_at.append(line)
        elif word in ('elif', 'else') and open_at:
            open_at[-1] = line
        elif word == 'endif' and open_at:
            open_at.pop()
        elif word == 'include' and re.search(r'"[^"]*src/canvas/compositor\.c"', line):
            found = next((re.findall(r'\bCHECK_\w+', at) for at in reversed(open_at) if re.search(r'\bCHECK_\w+', at)), [])
            if not found:
                raise Refused('test/checks.c includes the compositor in no CHECK_ section: %s' % line.strip())
            names += [name for name in found if name not in names]
    if not names:
        raise Refused('test/checks.c includes the compositor nowhere: the sections to hold the split to are not known')
    return names

# The tools that name compositor.c by path, and what the split does to each.
DIFFERENTIAL = 'test/differential.py'
PERFORMANCE = 'test/performance_coverage.py'
MUTATIONS = 'test/ui_mutations.py'


class Refused(Exception):
    pass


# The mutations of ui_mutations.py that edit compositor.c and did not apply before the split either (the carry leaves them naming
# compositor.c).
STALE = []


def line_states(text):
    """For each line, from 1: whether a cut may go before it, which is outside every comment, string, directive and brace, and
       inside no conditional but the file's own guard. Returns the list (index 0 unused) and the guard's depth."""
    states = [False]
    in_block = continued = False
    brace = cond = guard = 0
    lines = text.split('\n')
    for at, line in enumerate(lines):
        states.append((not in_block and not continued, brace, cond))
        if continued:
            continued = line.endswith('\\')
            continue
        if not in_block and line.lstrip().startswith('#'):
            word = re.match(r'\s*#\s*(\w+)', line)
            word = word.group(1) if word else ''
            if word in ('if', 'ifdef', 'ifndef'):
                cond += 1
            elif word == 'endif':
                cond -= 1
            elif word == 'define' and not guard and re.match(r'\s*#\s*define\s+MOONWATER_CANVAS_COMPOSITOR\b', line):
                guard = cond
            continued = line.endswith('\\')
            in_block = '/*' in line and line.rfind('/*') > line.rfind('*/')
            continue
        i, n = 0, len(line)
        while i < n:
            if in_block:
                close = line.find('*/', i)
                if close < 0:
                    break
                in_block, i = False, close + 2
                continue
            if line.startswith('/*', i):
                in_block, i = True, i + 2
                continue
            if line.startswith('//', i):
                break
            c = line[i]
            if c in '"\'':
                i += 1
                while i < n and line[i] != c:
                    i += 2 if line[i] == '\\' else 1
                i += 1
                continue
            brace += c == '{'
            brace -= c == '}'
            i += 1
    if not guard:
        raise Refused('%s: no #define MOONWATER_CANVAS_COMPOSITOR guard found' % SOURCE)
    return [False] + [s[0] and s[1] == 0 and s[2] == guard for s in states[1:]], guard


def functions(text):
    """Every top-level function body: its name, the line its header starts on and the line of its closing brace."""
    tokens, _ = lex(text)
    depth, header, found, current = 0, [], [], None
    for token in tokens:
        if token.value == '{':
            if depth == 0:
                name = function_header(header)
                current = (name.value, header[0].line if header else token.line) if name else None
            depth += 1
        elif token.value == '}':
            depth -= 1 if depth else 0
            if depth == 0:
                if current:
                    found.append((current[0], current[1], token.line))
                current, header = None, []
        elif depth == 0:
            if token.value == ';':
                header = []
            else:
                header.append(token)
    return found


def cut_lines(text):
    """The line each entry of CUTS starts at."""
    lines = text.split('\n')
    clean, _ = line_states(text)
    bodies = functions(text)
    named = {}
    for name, head, close in bodies:
        named.setdefault(name, []).append((head, close))
    starts = []
    for part, start, _ in CUTS:
        if start.startswith('/*'):
            found = [at + 1 for at, line in enumerate(lines) if line.strip() == start]
            if len(found) != 1:
                raise Refused('%s: the section line %r is there %d times, not once' % (part, start, len(found)))
            at = found[0]
            if not clean[at]:
                raise Refused('%s: the section line %r (line %d) is inside a comment, a brace or a conditional' % (part, start, at))
            starts.append(at)
            continue
        if len(named.get(start, [])) != 1:
            raise Refused('%s: the function %s is defined %d times in %s, not once' % (part, start, len(named.get(start, [])), SOURCE))
        head = named[start][0][0]
        before = max([close for _, h, close in bodies if close < head] or [0])
        at = next((line for line in range(before + 1, head + 1) if clean[line]), None)
        if at is None:
            raise Refused('%s: no line between the end of the function before %s (line %d) and its header (line %d) is outside '
                          'every conditional: name the function the conditional starts with instead' % (part, start, before, head))
        # The blank lines and a section's end line after the function before stay with it; a run that stays in compositor.c
        # takes the blank lines before it, so it stands apart from the #include lines above it.
        while at < head and (not lines[at - 1].strip() or END_MARKER.match(lines[at - 1])):
            at += 1
        while part == 'compositor.c' and at - 1 > before and not lines[at - 2].strip() and clean[at - 1]:
            at -= 1
        if not clean[at]:
            raise Refused('%s: the cut before %s (line %d) is not at a clean line' % (part, start, at))
        starts.append(at)
    for (part, start, _), at, (next_part, next_start, _), next_at in zip(CUTS, starts, CUTS[1:], starts[1:]):
        if next_at <= at:
            raise Refused('%s (%s, line %d) does not come after %s (%s, line %d): CUTS is in the file\'s order' %
                          (next_part, next_start, next_at, part, start, at))
    return starts


def split(text):
    """The new compositor.c and {part: text}, and the plan: (part, first line, last line, functions)."""
    lines = text.splitlines(keepends=True)
    starts = cut_lines(text)
    bounds = list(zip(starts, starts[1:] + [len(lines) + 1]))
    bodies = functions(text)
    head = ''.join(lines[:starts[0] - 1])
    main, parts, plan = [head], {}, []
    seen = set()
    for (part, start, what), (first, after) in zip(CUTS, bounds):
        run = ''.join(lines[first - 1:after - 1])
        inside = [name for name, h, _ in bodies if first <= h < after]
        plan.append((part, first, after - 1, inside))
        if part == 'compositor.c':
            main.append(run)
            continue
        if part in seen:
            raise Refused('%s is named twice in CUTS: a part is one run of the file' % part)
        seen.add(part)
        parts[part] = INCLUDE.sub(r'\1../', run)
        main.append('#include "compositor/%s" // %s\n' % (part, what))
    return ''.join(main), parts, plan


def flatten(main, parts):
    """compositor.c with each part in the place of its #include, the inverse of split."""
    return PART_LINE.sub(lambda m: UNINCLUDE.sub(r'\1', parts[m.group(1)]), main)


# ---- the tools that name compositor.c ----

def compositor_text_source():
    return '''def compositor_text(root):
    """src/canvas/compositor.c as one text, each of its parts (src/canvas/compositor/*.c, which it includes in its order) put
       back in the place of its #include: the text the sections below are read from, as it was before the file was cut in
       parts (test/compositor_split.py)."""
    def part(match):
        text = (root / "src/canvas/compositor" / match.group(1)).read_text()
        return re.sub(r'^(\\s*#\\s*include\\s+")\\.\\./', r'\\1', text, flags=re.M)
    return re.sub(r'^#include "compositor/([\\w.]+)".*\\n', part, (root / "src/canvas/compositor.c").read_text(), flags=re.M)


'''


def rewrite_differential(text):
    read = '(root / "src/canvas/compositor.c").read_text()'
    if read not in text:
        return text
    first = text.index(read)
    start = text.rfind('\ndef ', 0, first) + 1
    return text[:start] + compositor_text_source() + text[start:].replace(read, 'compositor_text(root)')


def rewrite_performance(text, main, parts):
    """A row whose evidence is compositor.c names the file of the split that holds all its routines (compositor.c first)."""
    files = [(SOURCE, main)] + [('%s/%s' % (PARTS, part), body) for part, body in parts.items()]

    def one(match):
        names = match.group(3).split()
        held = [path for path, body in files if all(re.search(r'\b%s\b' % re.escape(name), body) for name in names)]
        if not held:
            raise Refused('%s: no file of the split compositor names all of %s' % (PERFORMANCE, ' '.join(names)))
        return match.group(1) + held[0] + match.group(2) + match.group(3) + match.group(4)
    return re.sub(r"(cover\('\w+', ')src/canvas/compositor\.c(', ')([^']*)(')", one, text)


def p_text(path, main, parts):
    return main if path == SOURCE else parts[path.rsplit('/', 1)[1]]


def evaluate(node, names):
    if isinstance(node, ast.Constant):
        return node.value
    if isinstance(node, ast.Name):
        return names[node.id]
    if isinstance(node, ast.BinOp) and isinstance(node.op, ast.Add):
        return evaluate(node.left, names) + evaluate(node.right, names)
    raise Refused('%s: line %d: an argument the split cannot read' % (MUTATIONS, node.lineno))


def mutations(text):
    """The mutations of test/ui_mutations.py: (path variable node, path, old)."""
    tree = ast.parse(text)
    names, rows = {}, []
    for statement in tree.body:
        if isinstance(statement, ast.Assign) and len(statement.targets) == 1 and isinstance(statement.targets[0], ast.Name):
            target = statement.targets[0].id
            if isinstance(statement.value, ast.Constant) and isinstance(statement.value.value, str):
                names[target] = statement.value.value
            elif target == 'M' and isinstance(statement.value, ast.List):
                for row in statement.value.elts:
                    if isinstance(row, ast.Tuple) and len(row.elts) == 4 and isinstance(row.elts[0], ast.Name):
                        rows.append((row.elts[0], names[row.elts[0].id], evaluate(row.elts[2], names), evaluate(row.elts[1], names)))
    return names, rows


def rewrite_mutations(text, main, parts, original):
    """Each mutation of compositor.c names the file of the split its text is in. One whose text is not exactly once in
       compositor.c before the split does not apply now (ui_mutations.py says NOT APPLIED), and is left as it is."""
    names, rows = mutations(text)
    lines = text.splitlines(keepends=True)
    edits, wanted = [], {}
    for node, path, old, name in rows:
        if path != SOURCE:
            continue
        if original.count(old) != 1:
            STALE.append(name)
            continue
        found = [p for p in [SOURCE] + ['%s/%s' % (PARTS, part) for part in parts] if p_text(p, main, parts).count(old) == 1]
        if len(found) != 1:
            raise Refused('%s: the mutation %r finds its text in %d files of the split compositor, not one: a cut falls inside '
                          'it, or it is there more than once' % (MUTATIONS, name, len(found)))
        if found[0] == SOURCE:
            continue
        variable = 'C_' + found[0].rsplit('/', 1)[1][:-2].upper()
        wanted[variable] = found[0]
        edits.append((node.lineno, node.col_offset, len(node.id), variable))
    for line, column, length, variable in sorted(edits, reverse=True):
        lines[line - 1] = lines[line - 1][:column] + variable + lines[line - 1][column + length:]
    text = ''.join(lines)
    where = re.search(r'^C = "src/canvas/compositor\.c"\n', text, re.M)
    if wanted and not where:
        raise Refused('%s: no line C = "src/canvas/compositor.c" to put the parts\' names beside' % MUTATIONS)
    wanted = {name: path for name, path in wanted.items() if names.get(name) != path}
    if wanted:
        text = text[:where.end()] + ''.join('%s = "%s"\n' % item for item in sorted(wanted.items())) + text[where.end():]
    return text


# ---- the checks ----

def run(command, cwd, **options):
    return subprocess.run(command, cwd=str(cwd), capture_output=True, **options)


def preprocessed(tree, source, flags):
    done = run(['gcc', '-E', '-P'] + flags + [source], tree)
    if done.returncode:
        raise Refused('gcc -E %s %s in %s failed:\n%s' % (' '.join(flags), source, tree,
                                                         done.stderr.decode(errors='replace')[-2000:]))
    return done.stdout


# The indentation of a line of the preprocessor's output, which carries nothing: gcc -E prints a line at its column while it
# tracks columns and with one space after.
INDENT = re.compile(rb'^[ \t]+', re.M)


def indented(a, b):
    return sum(x != y for x, y in zip(a.split(b'\n'), b.split(b'\n')))


def first_line(a, b):
    return next(at + 1 for at, (x, y) in enumerate(zip(a.split(b'\n'), b.split(b'\n'))) if x != y)


def first_difference(a, b):
    a, b = a.split(b'\n'), b.split(b'\n')
    for at, (x, y) in enumerate(zip(a, b)):
        if x != y:
            return 'line %d: before %r, after %r' % (at + 1, x[:160], y[:160])
    return 'one is a prefix of the other (%d and %d lines)' % (len(a), len(b))


def compare_views(before_tree, after_tree):
    """gcc -E -P of every view in before_tree and in after_tree: byte-identical, or identical but for the indentation GCC gives
       a line once it has stopped tracking columns."""
    sections = check_sections(source_text(before_tree / 'test/checks.c'))
    for source, flags in VIEWS + [('test/checks.c', FREESTANDING + ['-D' + name]) for name in sections]:
        before, after = preprocessed(before_tree, source, flags), preprocessed(after_tree, source, flags)
        label = 'gcc -E -P %s %s' % (' '.join(flags), source)
        if before == after:
            say('%s: byte-identical (%d bytes, sha256 %s)' % (label, len(after), hashlib.sha256(after).hexdigest()[:16]))
            continue
        if INDENT.sub(b'', before) != INDENT.sub(b'', after):
            raise Refused('%s differs after the split: %s' % (label, first_difference(INDENT.sub(b'', before), INDENT.sub(b'', after))))
        say('%s: identical but for the indentation of %d lines from line %d (%d bytes): GCC lays a line out at its '
            'column only while it still tracks columns, which it stops doing once a translation unit this large has used '
            'their room (LINE_MAP_MAX_LOCATION_WITH_COLS), and how soon depends on how the text is cut in files; every '
            'token and every line is the same' % (label, indented(before, after), first_line(before, after), len(after)))


def compositor_text_of_differential():
    """test/differential.py's own compositor_text, as that file defines it (read by its syntax tree, not imported)."""
    import ast
    source = (ROOT / DIFFERENTIAL).read_text()
    tree = ast.parse(source)
    found = [node for node in tree.body if isinstance(node, ast.FunctionDef) and node.name == 'compositor_text']
    if len(found) != 1:
        raise Refused('%s defines compositor_text %d times, not once' % (DIFFERENTIAL, len(found)))
    scope = {'re': re}
    exec(compile(ast.Module(body=found, type_ignores=[]), DIFFERENTIAL, 'exec'), scope)
    return scope['compositor_text']


def check_now():
    """The split as it stands, held to what the tools that read it need (the usage above says what)."""
    main = (ROOT / SOURCE).read_text()
    named = PART_LINE.findall(main)
    order = [part for part, _, _ in CUTS if part != 'compositor.c']
    there = sorted(path.name for path in (ROOT / PARTS).glob('*.c'))
    if named != order:
        raise Refused('%s includes %s, not the parts of the cut list in its order (%s)' % (SOURCE, ' '.join(named), ' '.join(order)))
    parts = {name: (ROOT / PARTS / name).read_text() for name in named if (ROOT / PARTS / name).is_file()}
    missing = [name for name in named if name not in there]
    extra = [name for name in there if name not in named]
    orphan = [name for name in extra if not name.endswith('.asm.c') or not any(name in body for body in parts.values())]
    if missing or orphan:
        raise Refused('%s holds %s, and %s includes %s' % (PARTS, ' '.join(there), SOURCE, ' '.join(named)))
    say('%s includes the %d parts there are, each once, in the cut list\'s order' % (SOURCE, len(named)))
    flat = flatten(main, parts)
    if PART_LINE.search(flat) or any(PART_LINE.search(body) for body in parts.values()):
        raise Refused('a part includes a part: the parts put back are not one text')
    if compositor_text_of_differential()(ROOT) != flat:
        raise Refused('%s: compositor_text does not give the parts put back in their places' % DIFFERENTIAL)
    say('the parts put back are one text, %d lines, and %s\'s compositor_text gives it' % (flat.count('\n'), DIFFERENTIAL))
    for name in ('backend: the look on the CPU', 'keymap: what a key means', 'pointer: what a hand means',
                 'outputs: the screens one desktop spans'):
        start, end = '/* ---- %s ---- */' % name, '/* ---- end of the %s ---- */' % name.split(':')[0]
        if flat.count(start) != 1 or flat.count(end) != 1 or flat.index(end) < flat.index(start):
            raise Refused('canvas_sources: the section %r is not once in the compositor, its end after it' % name.split(':')[0])
    say('test/differential.py canvas_sources: the backend, keymap, pointer and outputs sections are each once, each ended')
    _, rows = mutations((ROOT / MUTATIONS).read_text())
    files = {SOURCE: main}
    files.update({'%s/%s' % (PARTS, name): body for name, body in parts.items()})
    held, stale = 0, []
    for _, path, old, name in rows:
        if path not in files:
            if path.startswith(PARTS + '/'):
                raise Refused('%s: the mutation %r names %s, which is no part' % (MUTATIONS, name, path))
            continue
        if files[path].count(old) == 1:
            held += 1
            continue
        elsewhere = [other for other, body in files.items() if other != path and body.count(old) == 1]
        if elsewhere:
            raise Refused('%s: the mutation %r names %s, and its text is in %s' % (MUTATIONS, name, path, elsewhere[0]))
        stale.append(name)
    say('test/ui_mutations.py: %d of its compositor mutations find their text once in the file they name' % held)
    for name in stale:
        say('test/ui_mutations.py: %r finds its text in no file of the compositor (it says NOT APPLIED)' % name)
    return 0


# ---- carrying a branch across the split ----

def git(*args, env=None, data=None):
    done = subprocess.run(['git'] + list(args), cwd=str(ROOT), capture_output=True, env=env, input=data)
    if done.returncode:
        raise Refused('git %s: %s' % (' '.join(args[:2]), done.stderr.decode(errors='replace').strip()[-1200:]))
    return done.stdout.decode(errors='replace').strip()


def shown(rev, path):
    """A file's text at rev, or None where rev has no such file."""
    done = subprocess.run(['git', 'show', '%s:%s' % (rev, path)], cwd=str(ROOT), capture_output=True)
    return done.stdout.decode() if done.returncode == 0 else None


def cut_at(rev):
    """rev's compositor.c cut, with the tools rewritten for it: {path: text} for the split's files."""
    text = shown(rev, SOURCE)
    if text is None:
        raise Refused('%s has no %s' % (rev, SOURCE))
    try:
        main, parts, _ = split(text)
    except Refused as refusal:
        raise Refused('%s: %s' % (rev[:12], refusal))
    if flatten(main, parts) != text:
        raise Refused('%s: the parts put back are not its compositor.c' % rev[:12])
    files = {SOURCE: main}
    files.update({'%s/%s' % (PARTS, part): body for part, body in parts.items()})
    for tool, rewrite in ((DIFFERENTIAL, lambda t: rewrite_differential(t)), (PERFORMANCE, lambda t: rewrite_performance(t, main, parts)),
                          (MUTATIONS, lambda t: rewrite_mutations(t, main, parts, text))):
        before = shown(rev, tool)
        if before is not None:
            files[tool] = rewrite(before)
    return files, text


def tree_with(index, base, files, patch=None):
    """A tree: base's, with patch applied three ways (the changes of a commit outside compositor.c) and then files written."""
    env = dict(os.environ, GIT_INDEX_FILE=str(index))
    git('read-tree', base, env=env)
    if patch:
        git('apply', '--cached', '--3way', '--whitespace=nowarn', env=env, data=patch)
    for path, text in files.items():
        blob = git('hash-object', '-w', '--stdin', data=text.encode())
        git('update-index', '--add', '--cacheinfo', '100644,%s,%s' % (blob, path), env=env)
    return git('write-tree', env=env)


def functions_of(text):
    return [name for name, _, _ in functions(text)]


def ambiguous(old, new):
    """The functions new has and old does not that sit between two old functions of different parts."""
    main, parts, plan = split(new)
    part_of = {name: index for index, (_, _, _, inside) in enumerate(plan) for name in inside}
    known, order, found = set(functions_of(old)), functions_of(new), []
    for at, name in enumerate(order):
        if name in known:
            continue
        before = next((order[k] for k in range(at - 1, -1, -1) if order[k] in known), None)
        after = next((order[k] for k in range(at + 1, len(order)) if order[k] in known), None)
        # A function before the first cut is compositor.c's own prelude's (-1).
        here, there = part_of.get(before, -1), part_of.get(after, -1)
        if before and after and here != there:
            found.append('%s (between %s of %s and %s of %s)' % (name, before, plan[here][0] if here >= 0 else 'the prelude',
                                                                  after, plan[there][0] if there >= 0 else 'the prelude'))
    return found


def split_commit(rev, index):
    """A commit on rev that is rev with its compositor.c cut (a scratch split, for --prove): its hash."""
    files, _ = cut_at(rev)
    tree = tree_with(index, rev + '^{tree}', files)
    return git('commit-tree', tree, '-p', rev, '-m', 'canvas: compositor.c cut in parts (a scratch split, test/compositor_split.py)')


def carry(branch, split_rev, index):
    """branch's commits since split_rev's parent, cut the same way, as commits on split_rev: the last one's hash."""
    parent = git('rev-parse', split_rev + '^')
    tip = git('rev-parse', branch + '^{commit}')
    if subprocess.run(['git', 'merge-base', '--is-ancestor', parent, tip], cwd=str(ROOT)).returncode:
        raise Refused('%s does not descend from %s, the commit the split was made on: rebase it onto %s (or onto main from '
                      'before the split) and carry it again' % (branch, parent[:12], parent[:12]))
    if tip == git('rev-parse', 'HEAD') and git('status', '--porcelain', '--untracked-files=no'):
        raise Refused('%s is checked out here with edits not committed: commit them first, then carry' % branch)
    commits = git('rev-list', '--reverse', '--topo-order', '%s..%s' % (parent, tip)).split()
    if any(len(git('rev-list', '--parents', '-n', '1', commit).split()) != 2 for commit in commits):
        raise Refused('%s has a merge since %s: rebase it into a line of commits and carry it again' % (branch, parent[:12]))
    base_text = shown(parent, SOURCE)
    carried, previous = git('rev-parse', split_rev), parent
    for commit in commits:
        files, text = cut_at(commit)
        odd = ambiguous(base_text, text)
        if odd:
            raise Refused('%s adds functions at a cut, where the part they belong to is not known: %s. Move each after a function '
                          'of the part it belongs to and carry again' % (commit[:12], '; '.join(odd)))
        # The files the cut writes are the commit's own, cut and rewritten, and the seal is resealed after the carry, so neither is
        # in the patch of the commit's other changes.
        excluded = [':(exclude)' + path for path in list(files) + ['test/function_audit.seal']]
        patch = subprocess.run(['git', 'diff', '--binary', '--full-index', previous, commit, '--', '.'] + excluded,
                               cwd=str(ROOT), capture_output=True).stdout
        tree = tree_with(index, carried + '^{tree}', files, patch)
        author = git('log', '-1', '--format=%an%x00%ae%x00%aI%x00%B', commit).split('\0', 3)
        env = dict(os.environ, GIT_AUTHOR_NAME=author[0], GIT_AUTHOR_EMAIL=author[1], GIT_AUTHOR_DATE=author[2])
        carried = git('commit-tree', tree, '-p', carried, env=env, data=author[3].encode())
        say('%s -> %s %s' % (commit[:12], carried[:12], author[3].split('\n')[0][:90]))
        previous = commit
    return carried, len(commits)


def tree_dir(rev, into):
    """rev's files in the directory into (and the built GPU kernels), for the preprocessor."""
    into.mkdir(parents=True, exist_ok=True)
    archive = subprocess.run(['git', 'archive', rev], cwd=str(ROOT), capture_output=True)
    if archive.returncode:
        raise Refused('git archive %s failed' % rev)
    subprocess.run(['tar', '-x', '-C', str(into)], input=archive.stdout, check=True)
    (into / 'artifacts').mkdir(exist_ok=True)
    shutil.copy2(ROOT / 'artifacts/gpu_kernels.inc', into / 'artifacts/gpu_kernels.inc')
    return into


def say(text):
    print('  ' + text)


def carry_main(arguments):
    """--carry and --prove."""
    branch = arguments.carry or arguments.prove
    with tempfile.TemporaryDirectory(prefix='compositor-carry-') as scratch:
        scratch = pathlib.Path(scratch)
        index = scratch / 'index'
        if arguments.prove:
            base = git('merge-base', branch, 'origin/main')
            split_rev = split_commit(base, index)
            print('a scratch split of %s, where %s left main: %s' % (base[:12], branch, split_rev[:12]))
        else:
            split_rev = arguments.split or git('log', '--diff-filter=A', '--format=%H', 'HEAD', '--', PARTS + '/compose.c').split('\n')[-1]
            if not split_rev:
                raise Refused('no commit on HEAD made %s: the split is not on this branch yet (name it with --split REV)' % PARTS)
        print('carrying %s onto %s:' % (branch, split_rev[:12]))
        carried, count = carry(branch, split_rev, index)
        if arguments.prove:
            print('%s unsplit against %s carried, preprocessed:' % (branch, carried[:12]))
            compare_views(tree_dir(branch, scratch / 'unsplit'), tree_dir(carried, scratch / 'carried'))
            print('the carry holds for %s (%d commits)' % (branch, count))
            return 0
    name = branch if not re.fullmatch(r'[0-9a-f]{7,40}', branch) else branch[:12]
    git('update-ref', 'refs/heads/carried/' + name, carried)
    print('carried/%s is %s, %d commits on %s; in the branch\'s worktree: git reset --hard carried/%s, then rebase onto main' %
          (name, carried[:12], count, split_rev[:12], name))
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument('--check', action='store_true', help='hold the split as it stands to what the tools that read it need')
    mode.add_argument('--carry', metavar='BRANCH', help="carry BRANCH's commits across the split: refs/heads/carried/BRANCH")
    mode.add_argument('--prove', metavar='BRANCH', help='--carry onto a scratch split of where BRANCH left main, and hold the '
                      'carried tree to the views of BRANCH unsplit; nothing is kept')
    parser.add_argument('--split', metavar='REV', help='the split commit to carry onto (default: the one on HEAD that made the parts)')
    arguments = parser.parse_args()
    try:
        if arguments.check:
            return check_now()
        return carry_main(arguments)
    except Refused as refusal:
        print('compositor_split: %s' % refusal, file=sys.stderr)
        return 1


if __name__ == '__main__':
    sys.exit(main())
