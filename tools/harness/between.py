#!/usr/bin/env python3
"""Compares the old renderer with Noktus at a moment between ticks, from a capture made with --renderer kazarov --mirror --moment. Fails if a scene is missing or below the bar.

"moved" is how much of today's picture differs from the tick itself: where it's 0 the scene didn't move, and the comparison proves little about motion."""
import json, sys
from pathlib import Path

import numpy as np
from PIL import Image


def load(path):
    return np.asarray(Image.open(path).convert("RGB"), np.int16)


def edges(picture):
    steps = np.abs(np.diff(picture.mean(-1), axis=1))
    return steps[steps > 2].sum() / steps.size  # dithering's noise is no edge, and only one renderer has it


BAR = 99.9

# Today's renderer carries a picture of the screen along with the camera, though it was taken for this very moment, which leaves a second copy of the world beside the first. Noktus doesn't, so
# these differ from it wherever the camera moves. Each should match its tick for sharpness instead.
DOUBLED_TODAY = {"attract", "dungeon_sun_moon", "matataki_turning", "town_matataki"}

folder = Path(sys.argv[1])
# Older captures don't say what drew them, but only the old renderer writes <scene>.between.png, so one without it counts as missing below.
if any(r.get("renderer") == "noktus" for r in json.loads((folder / "capture.json").read_text())):
    sys.exit("this needs a capture made with --renderer kazarov --mirror --moment: otherwise it compares Noktus with itself")
scenes = {r["name"] for r in json.loads((folder / "capture.json").read_text())}
if not scenes:
    sys.exit("the capture has no scenes")
compared = set()
print(f'{"scene":24} {"moved %":>8} {"same %":>7} {"within 8 %":>10} {"max":>4}   {"tick within 8 %":>15}')
worst = 100.0
doubled = False
for path in sorted(folder.glob("*.noktus.between.png")):
    name = path.name.split(".")[0]
    if name not in scenes or not (folder / f"{name}.between.png").exists():  # another capture's, or this scene failed
        continue
    compared.add(name)
    today = load(folder / f"{name}.between.png")
    noktus = load(path)
    tick = load(folder / f"{name}.png")
    d = np.abs(today - noktus).max(-1)
    moved = np.abs(today - tick).max(-1)
    # Against the tick itself: a renderer that ignored motion would score this much anyway.
    still = np.abs(noktus - tick).max(-1)
    within = 100 * (d <= 8).mean()
    if name in DOUBLED_TODAY:
        sharpness = edges(noktus) / edges(tick)
        stirred = 100 * (still > 8).mean()
        print(f"{name:24} differs from today by design: {sharpness:.3f} of its tick's sharpness, {stirred:.2f}% away from it")
        # A renderer that didn't move at all would draw the tick and be exactly as sharp. Written so that nothing to compare fails too.
        doubled = doubled or not (0.97 <= sharpness <= 1.05 and stirred >= 0.5)
    else:
        worst = min(worst, within)
    print(f'{name:24} {100 * (moved > 8).mean():8.2f} {100 * (d == 0).mean():7.2f} {within:10.2f} {int(d.max()):4}   {100 * (still <= 8).mean():15.2f}')
print(f"lowest within 8: {worst:.2f}, {len(compared)} of {len(scenes)} scenes")
if compared != scenes or worst < BAR or doubled:
    print("missing:", sorted(scenes - compared))
    sys.exit(1)
