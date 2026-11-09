#!/usr/bin/env python3
"""Reads a capture folder's pass traces. Exit status 1 if any draw is unnamed, escaped the count, sits in a layer the renderer's rules disagree with,
or reached Noktus in another pass, or a tick's steps reached Noktus differently. Then lists every step and what Noktus found it reads and writes."""
import json, sys
from collections import Counter
from pathlib import Path

folder = Path(sys.argv[1]); bad = 0; steps = Counter()
print(f'{"scene":24} {"ticks":>6} {"counted":>9} {"drawn":>9} {"off ticks":>9} {"unnamed":>8} {"outside":>8} {"2d wrong":>9} {"differs":>8} {"noktus":>7} {"steps":>6} shapes')
for path in sorted(folder.glob("*.passes.json")):
    t = json.loads(path.read_text()); name = path.name.split(".")[0]
    print(f'{name:24} {t["ticks"]:6} {t["counted"]:9} {t["drawn"]:9} {t["mismatched_ticks"]:9} {t["unnamed"]:8} {t.get("outside",0):8} {t.get("layer_wrong",0):9} {t.get("layer_differing",0):8} {t.get("noktus_differing",0):7} {t.get("steps_differing",0):6} {len(t["shapes"])}')
    bad += t["mismatched_ticks"] != 0 or t["unnamed"] != 0 or t.get("layer_wrong", 0) != 0 or t.get("copy_unsaid", 0) != 0 or t.get("noktus_differing", 0) != 0 or t.get("steps_differing", 0) != 0
    for step in t.get("steps", []):
        steps[(step["step"], step["uses"], name)] += step["ticks"]
print(f"{bad} scenes with unnamed, uncounted or wrongly layered draws, copies Noktus can't say yet, or ticks whose passes or steps Noktus recorded differently")
if steps:
    print("\nSteps, and what Noktus found each reads and writes (ticks, in which scenes):")
    by_use = {}
    for (step, uses, scene), ticks in steps.items():
        entry = by_use.setdefault((step, uses), [0, []])
        entry[0] += ticks
        entry[1].append(scene)
    for (step, uses), (ticks, scenes) in sorted(by_use.items()):
        print(f"  {step:13} {uses:60} {ticks:7}  {', '.join(sorted(scenes)[:4])}{' and more' if len(scenes) > 4 else ''}")
sys.exit(1 if bad else 0)
