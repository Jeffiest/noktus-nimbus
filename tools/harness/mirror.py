#!/usr/bin/env python3
"""Compares each scene's picture from today's renderer with Noktus's, from a capture made with --mirror."""
import json, re, sys
from pathlib import Path

import numpy as np
from PIL import Image

folder = Path(sys.argv[1])
results = {r["name"]: r for r in json.loads((folder / "capture.json").read_text())}
print(f'{"scene":24} {"same %":>7} {"within 8 %":>10} {"max":>4} {"drawn":>8} {"skipped":>8} {"elsewhere":>9}')
for path in sorted(folder.glob("*.noktus.png")):
    name = path.name.split(".")[0]
    a = np.asarray(Image.open(folder / f"{name}.png").convert("RGB"), np.int16)
    b = np.asarray(Image.open(path).convert("RGB"), np.int16)
    d = np.abs(a - b).max(-1)
    counts = re.findall(r"(\d+)", results.get(name, {}).get("mirror", "0 0 0"))
    while len(counts) < 3:
        counts.append("0")
    print(f'{name:24} {100 * (d == 0).mean():7.2f} {100 * (d <= 8).mean():10.2f} {int(d.max()):4} {counts[0]:>8} {counts[1]:>8} {counts[2]:>9}')
