#!/usr/bin/env python3
"""
test/hot_set.py: whether the part of the shell a start touches ends inside the first 2 MiB of the image.

src/build/spark.ld ends that part, the hot set, at spark_hot_end, and a product link (kernel/profile/any passes
-Wl,--defsym=SPARK_HOT_LIMIT=0x200000) refuses an image whose hot set ends more than SPARK_HOT_LIMIT bytes past
SPARK_BASE: the page cache then holds it as one huge page and a start maps it with one entry. The refusal comes at
the end of an image build and says nothing of how near the limit a link that passes is. This says how much of it
the hot set takes, how much is left and which sections take the most, for a link map or a linked shell, or for a
shell it links itself as build_spark does (src/build/build.c: the program_flags of artifacts/.config, or of
kernel/profile/any and the architecture's profile, less -flto and the strips), with the limit lifted so that a hot
set past it is measured rather than refused.

    python3 test/hot_set.py MAP|ELF          a link map (-Wl,-Map=MAP) or a linked shell (artifacts/shell.elf)
    python3 test/hot_set.py --build          link programs/shell.c with the product's flags, here, and measure it
        [--arch x64|arm|riscv] [--cc CC]     the profile and compiler (x64; gcc, or the cross gcc for another arch)
        [--artifacts DIR] [--keep DIR]       the image build's artifacts (artifacts/: its .config, configuration
                                             header and GPU kernels, which the shell needs); where the shell and
                                             its map are kept

Run from anywhere; --build compiles from the tree this file is in, takes some minutes and about 6 GB at its peak
with gcc. Exit 0 when the hot set ends inside the limit, 1 when it ends past it, 2 when it could not be measured.
On ba3c8a128 the x86_64 shell's hot set was 2,099,799 bytes, 2,647 past the limit, with 1.55 MB of it read only data
a start mostly never reads: whatever is .rodata.* is ahead of spark_hot_end, and COLD_RODATA (src/lib.c) is how a
large table is not.
"""

import argparse
import os
import platform
import re
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ARCHES = {"x64": ("x86_64", ("x86_64", "amd64")), "arm": ("aarch64", ("aarch64", "arm64")),
          "riscv": ("riscv64", ("riscv64",))}
#       build_spark's own: the ELF keeps its symbols, and -flto would discard the layout spark.ld makes.
DROPPED = {"-flto", "-s", "-Wl,--strip-all", "-Wl,--strip-debug", "-Wl,-x", "-Wl,-s"}
LIMIT_FLAG = re.compile(r"^-Wl,--defsym=SPARK_HOT_LIMIT=(0x[0-9a-fA-F]+|[0-9]+)$")


def number(text):
    return int(text, 16) if text.lower().startswith("0x") else int(text)


def profile_limit():
    """SPARK_HOT_LIMIT as the product passes it, from kernel/profile/any."""
    for line in open(os.path.join(ROOT, "kernel/profile/any")):
        found = re.search(r"--defsym=SPARK_HOT_LIMIT=(0x[0-9a-fA-F]+|[0-9]+)", line)
        if found and line.startswith("#> program_flags"):
            return number(found.group(1))
    return None


def read_map(path):
    """SPARK_BASE, spark_hot_end, SPARK_HOT_LIMIT and the input sections (name, address, size) of a GNU ld map."""
    values = {}
    sections = []
    pending = None
    for line in open(path, errors="replace"):
        found = re.match(r"^\s+0x([0-9a-f]+)\s+(SPARK_BASE|spark_hot_end|SPARK_HOT_LIMIT) = ", line)
        if found:
            values.setdefault(found.group(2), int(found.group(1), 16))
            continue
        found = re.match(r"^ (\.\S+)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s", line)
        if found:
            sections.append((found.group(1), int(found.group(2), 16), int(found.group(3), 16)))
            pending = None
            continue
        found = re.match(r"^ (\.\S+)\s*$", line)
        if found:
            pending = found.group(1)
            continue
        if pending:
            found = re.match(r"^\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s", line)
            if found:
                sections.append((pending, int(found.group(1), 16), int(found.group(2), 16)))
            pending = None
    return values.get("SPARK_BASE"), values.get("spark_hot_end"), values.get("SPARK_HOT_LIMIT"), sections


def read_elf(path):
    """The same three values and the sized symbols (name, address, size) of a 64-bit ELF's symbol table."""
    data = open(path, "rb").read()
    if data[:4] != b"\x7fELF" or data[4] != 2:
        return None, None, None, []
    order = "<" if data[5] == 1 else ">"
    shoff, = struct.unpack_from(order + "Q", data, 0x28)
    shentsize, shnum = struct.unpack_from(order + "HH", data, 0x3a)
    headers = [struct.unpack_from(order + "IIQQQQIIQQ", data, shoff + i * shentsize) for i in range(shnum)]
    values = {}
    symbols = []
    for header in headers:
        if header[1] != 2:  # SHT_SYMTAB
            continue
        strings = headers[header[6]]
        for at in range(header[4], header[4] + header[5], 24):
            name_at, _, _, _, value, size = struct.unpack_from(order + "IBBHQQ", data, at)
            end = data.index(b"\0", strings[4] + name_at)
            name = data[strings[4] + name_at:end].decode(errors="replace")
            if name in ("SPARK_BASE", "spark_hot_end", "SPARK_HOT_LIMIT"):
                values.setdefault(name, value)
            elif size:
                symbols.append((name, value, size))
    return values.get("SPARK_BASE"), values.get("spark_hot_end"), values.get("SPARK_HOT_LIMIT"), symbols


def report(path, wanted, shown=12):
    """Print what the hot set of PATH takes and answer the exit status."""
    with open(path, "rb") as stream:
        elf = stream.read(4) == b"\x7fELF"
    base, end, limit, pieces = read_elf(path) if elf else read_map(path)
    if base is None or end is None:
        print("%s: no SPARK_BASE or spark_hot_end in it: not a spark link of src/build/spark.ld" % path)
        return 2
    #   A link made with the limit lifted (0) is measured against the product's.
    limit = limit or wanted
    if not limit:
        print("%s: no SPARK_HOT_LIMIT, in the link or in kernel/profile/any" % path)
        return 2
    used = end - base
    #   What each piece takes is up to the next one: a string section the linker merged into one before it keeps
    #   its own size in the map and overlaps the rest.
    inside = sorted((at, size, name) for name, at, size in pieces if base <= at < end)
    inside = [(name, at, min(size, (inside[i + 1][0] if i + 1 < len(inside) else end) - at))
              for i, (at, size, name) in enumerate(inside)]
    print("%s: the hot set is %d bytes of %d (SPARK_BASE 0x%x to spark_hot_end 0x%x): %s"
          % (path, used, limit, base, end,
             "%d to spare" % (limit - used) if used <= limit else "%d PAST THE LIMIT" % (used - limit)))
    if not elf:
        data = sum(size for name, _, size in inside if name.startswith((".rodata", ".srodata", ".data.rel.ro")))
        print("  read only data %d bytes of it, code %d" % (data, sum(size for _, _, size in inside) - data))
    print("  the largest %s in it:" % ("sections" if not elf else "symbols"))
    for name, at, size in sorted(inside, key=lambda piece: -piece[2])[:shown]:
        print("  %9d  0x%x  %s" % (size, at, name))
    return 0 if used <= limit else 1


def product_flags(arch, artifacts):
    """The program_flags build_spark links with, in order: artifacts/.config's when it is this architecture's
    (every profile of the image composed), or else the two profiles every image has."""
    lines = []
    composed = os.path.join(artifacts, ".config")
    built = None
    if os.path.isfile(composed):
        built = next((line.split()[2] for line in open(composed, errors="replace")
                      if line.startswith("#> arch ") and len(line.split()) > 2), None)
    sources = [composed] if built in ARCHES[arch][1] else [
        os.path.join(ROOT, "kernel/profile/any"), os.path.join(ROOT, "kernel/profile/arch", arch)]
    for source in sources:
        for line in open(source):
            if line.startswith("#> program_flags"):
                lines += line.split()[2:]
    return sources, lines


def build(arguments):
    triple, machines = ARCHES[arguments.arch]
    cc = arguments.cc or ("gcc" if platform.machine().lower() in machines else triple + "-linux-gnu-gcc")
    if not shutil.which(cc):
        print("no %s here to link the %s shell with (--cc names another)" % (cc, arguments.arch))
        return 2
    artifacts = os.path.abspath(arguments.artifacts)
    sources, flags = product_flags(arguments.arch, artifacts)
    words = [cc, "programs/shell.c"]
    limit = None
    for word in flags:
        found = LIMIT_FLAG.match(word)
        if found:
            limit = number(found.group(1))
            word = "-Wl,--defsym=SPARK_HOT_LIMIT=0"
        if word not in DROPPED:
            words.append(word)
    if limit is None:
        print("the flags of %s pass no SPARK_HOT_LIMIT, so the product's is not known" % " and ".join(sources))
        return 2
    if "clang" in subprocess.run([cc, "--version"], capture_output=True, text=True).stdout:
        words.append("-fdefer-ts")
    for define, name, needed in (("MOONWATER_CONFIG", "moonwater_config.h", False),
                                 ("MOONWATER_GPU_KERNELS", "gpu_kernels.inc", True),
                                 ("MOONWATER_GPU_I915_KERNELS", "gpu_i915_gen9.inc", True)):
        path = os.path.join(artifacts, name)
        if os.path.isfile(path):
            words.append('-D%s="%s"' % (define, path))
        elif needed:
            print("no %s: the GPU's kernels the shell is built with, which an image build writes there"
                  " (or ./build gpu-kernels and ./build gpu-i915)" % path)
            return 2
        else:
            print("no %s: linked with the default configuration, not an image's" % path)
    keep = arguments.keep or tempfile.mkdtemp(prefix="moonwater-hot-set-")
    os.makedirs(keep, exist_ok=True)
    elf, mapped = os.path.join(keep, "shell.elf"), os.path.join(keep, "shell.map")
    words += ["-w", "-static", "-no-pie", "-nostdlib", "-nostartfiles", "-T", "src/build/spark.ld",
              "-Wl,--build-id=none", "-Wl,-e,_start", "-Wl,--no-warn-rwx-segments", "-Wl,-Map=" + mapped, "-o", elf]
    print("linking the %s shell with the flags of %s" % (arguments.arch, " and ".join(sources)))
    done = subprocess.run(words, cwd=ROOT, capture_output=True, text=True)
    try:
        if done.returncode or not os.path.isfile(mapped):
            print("the shell did not link:\n" + (done.stdout + done.stderr)[-3000:])
            return 2
        return report(mapped, limit)
    finally:
        if not arguments.keep:
            shutil.rmtree(keep, ignore_errors=True)


def main():
    parser = argparse.ArgumentParser(description="the hot set of a spark image against SPARK_HOT_LIMIT")
    parser.add_argument("path", nargs="?", help="a link map or a linked shell")
    parser.add_argument("--build", action="store_true", help="link the shell with the product's flags and measure it")
    parser.add_argument("--arch", default="x64", choices=sorted(ARCHES))
    parser.add_argument("--cc")
    parser.add_argument("--artifacts", default=os.path.join(ROOT, "artifacts"))
    parser.add_argument("--keep")
    arguments = parser.parse_args()
    if arguments.build == bool(arguments.path):
        parser.error("a map or a shell, or --build")
    return build(arguments) if arguments.build else report(arguments.path, profile_limit())


if __name__ == "__main__":
    sys.exit(main())
