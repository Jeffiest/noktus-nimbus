#!/usr/bin/env python3
"""Compares two capture folders scene by scene. Exit status 1 if any scene differs or is missing."""
import argparse, json, sys
from pathlib import Path

import numpy as np
from PIL import Image

HERE = Path(__file__).resolve().parent


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--diffs", type=Path, help="folder for amplified difference images")
    options = parser.parse_args()
    scenes = json.loads((HERE / "scenes.json").read_text())["scenes"]
    if options.diffs:
        options.diffs.mkdir(parents=True, exist_ok=True)
    bad = 0
    print(f'{"scene":24} {"result":10} {"pixels":>9} {"%":>7} {"max":>4}  box')
    for scene in scenes:
        name = scene["name"]
        a, b = options.reference / f"{name}.png", options.candidate / f"{name}.png"
        if not a.exists() or not b.exists():
            print(f"{name:24} MISSING")
            bad += 1
            continue
        x = np.asarray(Image.open(a).convert("RGB"), np.int16)
        y = np.asarray(Image.open(b).convert("RGB"), np.int16)
        if x.shape != y.shape:
            print(f"{name:24} SIZE {x.shape} {y.shape}")
            bad += 1
            continue
        d = np.abs(x - y).max(-1)
        changed = d > scene.get("tolerance", 0)
        n = int(changed.sum())
        if n == 0:
            print(f'{name:24} {"identical":10} {0:9} {0:7.3f} {int(d.max()):4}')
            continue
        bad += 1
        ys, xs = np.nonzero(changed)
        print(f'{name:24} {"DIFFERENT":10} {n:9} {100 * n / d.size:7.3f} {int(d.max()):4}  {xs.min()},{ys.min()} {xs.max()},{ys.max()}')
        if options.diffs:
            Image.fromarray(np.clip(d * 8, 0, 255).astype(np.uint8)).save(options.diffs / f"{name}.png")
    print(f"{len(scenes) - bad} of {len(scenes)} scenes pass")
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
