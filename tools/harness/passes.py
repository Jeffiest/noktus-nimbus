#!/usr/bin/env python3
"""Reads a capture folder's pass traces. Exit status 1 if any draw is unnamed, escaped the count, sits in a layer the renderer's rules disagree with, or reached Noktus in another pass."""
import json, sys
from pathlib import Path

folder = Path(sys.argv[1]); bad = 0
print(f'{"scene":24} {"ticks":>6} {"counted":>9} {"drawn":>9} {"off ticks":>9} {"unnamed":>8} {"outside":>8} {"2d wrong":>9} {"differs":>8} {"noktus":>7} shapes')
for path in sorted(folder.glob("*.passes.json")):
    t = json.loads(path.read_text()); name = path.name.split(".")[0]
    print(f'{name:24} {t["ticks"]:6} {t["counted"]:9} {t["drawn"]:9} {t["mismatched_ticks"]:9} {t["unnamed"]:8} {t.get("outside",0):8} {t.get("layer_wrong",0):9} {t.get("layer_differing",0):8} {t.get("noktus_differing",0):7} {len(t["shapes"])}')
    bad += t["mismatched_ticks"] != 0 or t["unnamed"] != 0 or t.get("layer_wrong", 0) != 0 or t.get("copy_unsaid", 0) != 0 or t.get("noktus_differing", 0) != 0
print(f"{bad} scenes with unnamed, uncounted or wrongly layered draws, copies Noktus can't say yet, or ticks whose passes Noktus recorded differently")
sys.exit(1 if bad else 0)
