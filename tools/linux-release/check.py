#!/usr/bin/env python3
"""Checks a Linux release folder runs on the oldest system a release supports, Ubuntu 22.04: check.py <folder>.

Every program and library in it may need glibc 2.35 at most, no C++ library from the system (libc++ is linked in), and only the libraries
any desktop has or the release carries, and may look for them in its own folder alone. Libraries opened at run time (SDL3's display and
sound backends, the launcher's libcurl) are optional, and not checked. Run by tools/linux-release/inside.sh before the release is zipped."""

import os
import re
import subprocess
import sys

OLDEST_GLIBC = (2, 35)  # Ubuntu 22.04, Linux Mint 21
# What a player's system gives every program, the Vulkan loader, and what the release carries beside them.
ALLOWED = {"libc.so.6", "libm.so.6", "libdl.so.2", "libpthread.so.0", "librt.so.1", "libgcc_s.so.1", "ld-linux-x86-64.so.2",
           "libvulkan.so.1", "libSDL3.so.0"}


def is_elf(path):
    with open(path, "rb") as f:
        return f.read(4) == b"\x7fELF"


def main(folder):
    problems = []
    checked = 0
    for top, _, names in os.walk(folder):
        for name in names:
            path = os.path.join(top, name)
            if os.path.islink(path) or not is_elf(path):
                continue
            checked += 1
            shown = os.path.relpath(path, folder)
            symbols = subprocess.run(["objdump", "-T", path], capture_output=True, text=True, check=True).stdout
            glibc = {tuple(int(n) for n in v.split(".")) for v in re.findall(r"\bGLIBC_(\d+\.\d+(?:\.\d+)?)\b", symbols)}
            newest = max(glibc, default=(0, 0))
            if newest[:2] > OLDEST_GLIBC:
                needing = sorted({line.split()[-1] for line in symbols.splitlines()
                                  if f"GLIBC_{'.'.join(map(str, newest))}" in line})
                problems.append(f"{shown} needs glibc {'.'.join(map(str, newest))} ({', '.join(needing[:6])})")
            if re.search(r"\b(GLIBCXX|CXXABI)_", symbols):
                problems.append(f"{shown} needs the system's C++ library")
            dynamic = subprocess.run(["readelf", "-d", path], capture_output=True, text=True, check=True).stdout
            # Its own folder alone: an empty entry is the current folder, and a build machine's path is anyone's to fill.
            for paths in re.findall(r"\((?:RPATH|RUNPATH)\)\s+Library r(?:un)?path: \[([^\]]*)\]", dynamic):
                if paths.split(":") != ["$ORIGIN"]:
                    problems.append(f"{shown} looks for libraries in {paths!r}, where only its own folder ($ORIGIN) is safe")
            if name in ("darkcloud", "noktus-launcher") and "$ORIGIN" not in dynamic:
                problems.append(f"{shown} doesn't look in its own folder for the SDL3 beside it")
            for needed in re.findall(r"\(NEEDED\)\s+Shared library: \[([^\]]+)\]", dynamic):
                if needed not in ALLOWED:
                    problems.append(f"{shown} needs {needed}, which neither every system nor the release has")
            print(f"check: {shown}: glibc {'.'.join(map(str, newest))} at most")
    if checked == 0:
        problems.append("no programs in the folder")
    for problem in problems:
        print(f"check: {problem}", file=sys.stderr)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
