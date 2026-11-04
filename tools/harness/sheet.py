#!/usr/bin/env python3
"""Lays a capture folder out as one labelled contact sheet, for a quick look."""
import sys
from pathlib import Path
from PIL import Image, ImageDraw
folder = Path(sys.argv[1]); files = sorted(folder.glob("*.png")); files = [f for f in files if f.name != "sheet.png"]
cols, w, h = 5, 320, 180
rows = (len(files) + cols - 1) // cols
sheet = Image.new("RGB", (cols * w, rows * (h + 14)), (30, 30, 30)); d = ImageDraw.Draw(sheet)
for i, f in enumerate(files):
    x, y = i % cols * w, i // cols * (h + 14)
    sheet.paste(Image.open(f).convert("RGB").resize((w, h)), (x, y + 14)); d.text((x + 2, y + 1), f.stem, fill=(255, 255, 0))
sheet.save(folder / "sheet.png")
