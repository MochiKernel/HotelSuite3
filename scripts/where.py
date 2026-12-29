#!/usr/bin/env python3
"""Name the addresses of a crash.txt: python3 -I -B scripts/where.py <crash.txt> [link map]"""
import bisect
import os
import re
import sys

here = os.path.dirname(os.path.abspath(__file__))
path = sys.argv[2] if len(sys.argv) > 2 else os.path.join(here, "../work/link/link/longshot.map")
starts, names, base = [], [], None
with open(path, errors="replace") as f:
    for row in f:       # VMA LMA Size Align, then a section, an input or a symbol, each further to the right
        m = re.match(r"\s*([0-9a-f]+)\s+[0-9a-f]+\s+[0-9a-f]+\s+\d+( +)(.+)", row)
        if not m or len(m[2]) < 16:
            continue
        name = m[3].split(" = ")[0].strip()
        if name == "__executable_start":
            base = int(m[1], 16)
        starts.append(int(m[1], 16))
        names.append(name)
base = base or 0
order = sorted(range(len(starts)), key=starts.__getitem__)
starts, names = [starts[i] for i in order], [names[i] for i in order]
for row in open(sys.argv[1], errors="replace"):
    m = re.search(r"(?:^|\s)\+(0x[0-9a-f]+)", row)
    at = bisect.bisect_right(starts, int(m[1], 16) + base) - 1 if m else -1
    print(row.rstrip() + (f"   {names[at]} + {int(m[1], 16) + base - starts[at]:#x}" if at >= 0 else ""))
