#!/usr/bin/env python3
"""The motion check: for each scene captured with capture.py --motion, moves the first frame (the last tick drawn halfway) along the second's motion (at the
tick's end) and compares it with the second, on the pixels whose history counts (reactive 0). A right vector brings the first frame's pixel to where the second
has it, so moved along the vectors the error falls below where it is with none; where nothing moves the two match either way. Each scene's motion is also
drawn as <scene>.motion.png for checking by eye: direction as hue, length as brightness (full at a hundredth of the picture), reactive in magenta."""
import json, sys
from pathlib import Path

import numpy as np
from PIL import Image


def bilinear(image, x, y):
    h, w = image.shape[:2]
    x = np.clip(x, 0, w - 1)
    y = np.clip(y, 0, h - 1)
    x0 = np.floor(x).astype(int)
    y0 = np.floor(y).astype(int)
    x1 = np.minimum(x0 + 1, w - 1)
    y1 = np.minimum(y0 + 1, h - 1)
    tx = (x - x0)[..., None]
    ty = (y - y0)[..., None]
    top = image[y0, x0] * (1 - tx) + image[y0, x1] * tx
    bottom = image[y1, x0] * (1 - tx) + image[y1, x1] * tx
    return top * (1 - ty) + bottom * ty


folder = Path(sys.argv[1])
bad = 0
print(f'{"scene":24} {"moving %":>9} {"error, none":>12} {"error, moved":>13} {"history %":>10}')
for meta_path in sorted(folder.glob("*.motion.json")):
    name = meta_path.name[: -len(".motion.json")]
    meta = json.loads(meta_path.read_text())
    w, h = meta["width"], meta["height"]
    first = np.asarray(Image.open(folder / f"{name}.first.png").convert("RGB"), float)
    second = np.asarray(Image.open(folder / f"{name}.second.png").convert("RGB"), float)
    motion = np.fromfile(folder / f"{name}.motion.f32", np.float32).reshape(h, w, 2)
    reactive = np.fromfile(folder / f"{name}.reactive.f32", np.float32).reshape(h, w)
    ys, xs = np.mgrid[0:h, 0:w].astype(float)
    # Pixel centres: where each was is its centre plus the motion, in pixels.
    moved = bilinear(first, xs + motion[..., 0] * w, ys + motion[..., 1] * h)
    trusted = reactive == 0
    # Moving by half a pixel or more: below that, resampling blurs the frame by more than the move changes it, and says nothing of the vectors.
    moving = trusted & (np.hypot(motion[..., 0] * w, motion[..., 1] * h) >= 0.5)
    none = np.abs(first - second).mean(-1)
    along = np.abs(moved - second).mean(-1)
    pick = moving if moving.any() else trusted
    e_none = none[pick].mean() if pick.any() else 0.0
    e_moved = along[pick].mean() if pick.any() else 0.0
    print(f'{name:24} {100 * moving.mean():9.2f} {e_none:12.3f} {e_moved:13.3f} {100 * trusted.mean():10.1f}{"" if meta["continues"] else "  (follows nothing)"}')
    angle = (np.arctan2(motion[..., 1], motion[..., 0]) / (2 * np.pi)) % 1.0
    length = np.clip(np.hypot(motion[..., 0], motion[..., 1]) / 0.01, 0, 1)
    # Fully saturated hue, as HSV's sextants give it.
    hue = np.clip(np.stack([np.abs(angle * 6 - 3) - 1, 2 - np.abs(angle * 6 - 2), 2 - np.abs(angle * 6 - 4)], -1), 0, 1)
    view = hue * length[..., None]
    view = view * (1 - reactive[..., None]) + np.array([1.0, 0.0, 1.0]) * reactive[..., None]
    Image.fromarray((view * 255).astype(np.uint8)).save(folder / f"{name}.motion.png")
    # Moved along its vectors, a scene that moves should match better than left where it was.
    if moving.mean() > 0.01 and e_moved > e_none:
        bad += 1
print(f"{bad} scenes where moving along the vectors matched worse than not moving")
sys.exit(1 if bad else 0)
