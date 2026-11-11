#!/usr/bin/env python3
"""Puts two capture folders side by side, scene by scene, for a "looks correct" judgement where light changes on purpose.

For each scene it writes <out>/<scene>.png: the reference, the candidate, and where the candidate is brighter (red) or darker (blue), from SHOWN_FROM levels
of change up. It also writes <out>/looks.md: a table with the overall brightness, the region of a 4 by 4 grid whose brightness moved most and the one whose
colour moved most, how much of the picture is near black, and how far the reference's near-black pixels moved; then each scene's whole grid of brightness
changes. A scene whose darks moved DARKS_MOVED levels or more is marked, lifted or crushed, and so is one whose near-black share grew or shrank by
SHARE_MOVED points, which the darks' own move misses when what was lit goes dark: "dark maps stay dark" measured rather than assumed.
Nothing here decides whether a scene looks correct; it says where to look. A region's mean can hide changes that cancel inside it, which the panel shows.
"""
import argparse, json
from pathlib import Path

import numpy as np
from PIL import Image

HERE = Path(__file__).resolve().parent
GRID = 4
# Levels of brightness, as displayed, that count as near black.
NEAR_BLACK = 24
# Change in a pixel's brightness, as displayed, that the change panel starts to show: low enough that darks lifting by a few levels show.
SHOWN_FROM = 4
# How far, on average, the reference's near-black pixels have to move for a scene to be marked.
DARKS_MOVED = 4.0
# Points of the picture the near-black share has to grow or shrink by for a scene to be marked.
SHARE_MOVED = 5.0
# How much of the reference has to be near black for its darks to be judged at all, in percent.
DARKS_COUNTED_FROM = 1.0


def brightness(picture):
    """Rec. 709 weights on the displayed values: brightness as the picture is seen, not as light."""
    return picture @ np.array([0.2126, 0.7152, 0.0722], np.float32)


def regions(values):
    """The mean of each cell of a GRID by GRID grid, over the first two axes."""
    h, w = values.shape[:2]
    return np.array([[values[h * r // GRID:h * (r + 1) // GRID, w * c // GRID:w * (c + 1) // GRID].mean(axis=(0, 1)) for c in range(GRID)]
                     for r in range(GRID)])


def change_panel(before, after):
    delta = brightness(after) - brightness(before)
    panel = np.zeros(before.shape, np.float32)
    shown = np.clip((np.abs(delta) - SHOWN_FROM) * 8.0, 0.0, 255.0)
    panel[..., 0] = np.where(delta > 0, shown, 0.0)
    panel[..., 2] = np.where(delta < 0, shown, 0.0)
    return panel


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--out", type=Path, help="defaults to <candidate>/looks")
    parser.add_argument("--only", nargs="*")
    options = parser.parse_args()
    out = options.out or options.candidate / "looks"
    if out.resolve() in (options.reference.resolve(), options.candidate.resolve()):
        parser.error("--out would write over the captures: give it a folder of its own")
    out.mkdir(parents=True, exist_ok=True)
    listed = [s["name"] for s in json.loads((HERE / "scenes.json").read_text())["scenes"]]
    scenes = listed
    if options.only:
        unknown = [s for s in options.only if s not in listed]
        if unknown:
            parser.error(f"not in scenes.json: {', '.join(unknown)}")
        scenes = [s for s in listed if s in options.only]

    rows = ["| scene | brightness | most moved region | colour moved most | near black | darks moved | |", "|---|---|---|---|---|---|---|"]
    grids = []
    for name in scenes:
        a, b = options.reference / f"{name}.png", options.candidate / f"{name}.png"
        if not a.exists() or not b.exists():
            rows.append(f"| {name} | missing | | | | | |")
            continue
        before = np.asarray(Image.open(a).convert("RGB"), np.float32)
        after = np.asarray(Image.open(b).convert("RGB"), np.float32)
        if before.shape != after.shape:
            rows.append(f"| {name} | sizes differ | | | | | |")
            continue
        lit_before, lit_after = brightness(before), brightness(after)
        moved = regions(lit_after) - regions(lit_before)
        r, c = np.unravel_index(np.abs(moved).argmax(), moved.shape)
        colour = np.linalg.norm(regions(after) - regions(before), axis=-1)
        cr, cc = np.unravel_index(colour.argmax(), colour.shape)
        dark = lit_before < NEAR_BLACK
        dark_before = float(dark.mean()) * 100.0
        dark_after = float((lit_after < NEAR_BLACK).mean()) * 100.0
        darks, mark = "", ""
        if dark_before >= DARKS_COUNTED_FROM:
            change = float((lit_after[dark] - lit_before[dark]).mean())
            darks = f"{change:+.1f}"
            mark = "**darks lifted**" if change >= DARKS_MOVED else "**darks crushed**" if change <= -DARKS_MOVED else ""
        if not mark and dark_after - dark_before >= SHARE_MOVED:
            mark = "**more near black**"
        elif not mark and dark_before - dark_after >= SHARE_MOVED:
            mark = "**less near black**"
        rows.append(f"| {name} | {lit_before.mean():.1f} to {lit_after.mean():.1f} | row {r + 1}, column {c + 1}: {moved[r, c]:+.1f} "
                    f"| row {cr + 1}, column {cc + 1}: {colour[cr, cc]:.1f} | {dark_before:.1f}% to {dark_after:.1f}% | {darks} | {mark} |")
        table = ["| " + " | ".join(f"column {i + 1}" for i in range(GRID)) + " |", "|---" * GRID + "|"]
        table += ["| " + " | ".join(f"{v:+.1f}" for v in row) + " |" for row in moved]
        grids.append(f"### {name}\n\n" + "\n".join(table))
        sheet = np.concatenate([before, after, change_panel(before, after)], axis=1)
        Image.fromarray(sheet.astype(np.uint8)).save(out / f"{name}.png")

    skipped = sorted({p.stem for folder in (options.reference, options.candidate) for p in folder.glob("*.png")} - set(listed))
    header = (f"Reference `{options.reference}`, candidate `{options.candidate}`. Brightness is the mean of what's displayed, 0 to 255; regions are a "
              f"{GRID} by {GRID} grid counted from the top left; near black is under {NEAR_BLACK} levels, and darks moved is how far the reference's "
              f"near-black pixels moved on average, given where at least {DARKS_COUNTED_FROM:g}% of it is near black. Each picture in this folder is the "
              f"reference, the candidate, then red where the candidate is brighter and blue where it's darker, from {SHOWN_FROM} levels.\n\n")
    footer = "\n\n## Brightness moved, by region\n\nRows top to bottom.\n\n" + "\n\n".join(grids) + "\n"
    if skipped and not options.only:
        footer += f"\nPictures not in scenes.json, not compared: {', '.join(skipped)}.\n"
    (out / "looks.md").write_text(header + "\n".join(rows) + footer)
    print("\n".join(rows))
    if skipped and not options.only:
        print(f"not in scenes.json, not compared: {', '.join(skipped)}")


if __name__ == "__main__":
    main()
