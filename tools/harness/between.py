#!/usr/bin/env python3
"""Compares today's renderer with Noktus at a moment between ticks, from a capture made with --mirror --moment. Fails if a scene is missing or below the bar.

"moved" is how much of today's picture differs from the tick itself: where it's 0 the scene didn't move, and the comparison proves little about motion."""
import json, sys
from pathlib import Path

import numpy as np
from PIL import Image


def load(path):
    return np.asarray(Image.open(path).convert("RGB"), np.int16)


BAR = 99.9

folder = Path(sys.argv[1])
scenes = {r["name"] for r in json.loads((folder / "capture.json").read_text())}
compared = set()
print(f'{"scene":24} {"moved %":>8} {"same %":>7} {"within 8 %":>10} {"max":>4}   {"tick within 8 %":>15}')
worst = 100.0
for path in sorted(folder.glob("*.noktus.between.png")):
    name = path.name.split(".")[0]
    compared.add(name)
    today = load(folder / f"{name}.between.png")
    noktus = load(path)
    tick = load(folder / f"{name}.png")
    d = np.abs(today - noktus).max(-1)
    moved = np.abs(today - tick).max(-1)
    # Against the tick itself: a renderer that ignored motion would score this much anyway.
    still = np.abs(noktus - tick).max(-1)
    within = 100 * (d <= 8).mean()
    worst = min(worst, within)
    print(f'{name:24} {100 * (moved > 8).mean():8.2f} {100 * (d == 0).mean():7.2f} {within:10.2f} {int(d.max()):4}   {100 * (still <= 8).mean():15.2f}')
print(f"lowest within 8: {worst:.2f}, {len(compared)} of {len(scenes)} scenes")
if compared != scenes or worst < BAR:
    print("missing:", sorted(scenes - compared))
    sys.exit(1)
