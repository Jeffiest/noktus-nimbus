#!/usr/bin/env python3
"""Compares each scene's picture from the old renderer with Noktus's, from a capture made with --renderer kazarov --mirror."""
import json, re, sys
from pathlib import Path

import numpy as np
from PIL import Image

folder = Path(sys.argv[1])
records = json.loads((folder / "capture.json").read_text())
# Older captures don't say what drew them, so the pictures have to: two renderers never agree on all of a full set of scenes to the byte.
pairs = [(folder / f'{r["name"]}.png', folder / f'{r["name"]}.noktus.png') for r in records]
pairs = [(a, b) for a, b in pairs if a.exists() and b.exists()]
if not pairs:
    sys.exit("nothing to compare: this needs a capture made with --renderer kazarov --mirror")
said = {r.get("renderer") for r in records}
if "noktus" in said or (said == {None} and all(a.read_bytes() == b.read_bytes() for a, b in pairs)):
    sys.exit("this needs a capture made with --renderer kazarov --mirror: otherwise it compares Noktus with itself")
results = {r["name"]: r for r in records}
print(f'{"scene":24} {"same %":>7} {"within 8 %":>10} {"max":>4} {"drawn":>8} {"skipped":>8} {"elsewhere":>9}')
for shot, path in sorted(pairs):
    name = path.name.split(".")[0]
    a = np.asarray(Image.open(shot).convert("RGB"), np.int16)
    b = np.asarray(Image.open(path).convert("RGB"), np.int16)
    d = np.abs(a - b).max(-1)
    counts = re.findall(r"(\d+)", results.get(name, {}).get("mirror", "0 0 0"))
    while len(counts) < 3:
        counts.append("0")
    print(f'{name:24} {100 * (d == 0).mean():7.2f} {100 * (d <= 8).mean():10.2f} {int(d.max()):4} {counts[0]:>8} {counts[1]:>8} {counts[2]:>9}')
