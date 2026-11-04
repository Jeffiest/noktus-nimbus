#!/usr/bin/env python3
"""Reads a capture folder's pass traces. Exit status 1 if any draw is unnamed or escaped the count."""
import json, sys
from pathlib import Path

folder = Path(sys.argv[1]); bad = 0
print(f'{"scene":24} {"ticks":>6} {"counted":>9} {"drawn":>9} {"off ticks":>9} {"unnamed":>8} {"outside":>8} shapes')
for path in sorted(folder.glob("*.passes.json")):
    t = json.loads(path.read_text()); name = path.name.split(".")[0]
    print(f'{name:24} {t["ticks"]:6} {t["counted"]:9} {t["drawn"]:9} {t["mismatched_ticks"]:9} {t["unnamed"]:8} {t.get("outside",0):8} {len(t["shapes"])}')
    bad += t["mismatched_ticks"] != 0 or t["unnamed"] != 0
print(f"{bad} scenes with unnamed or uncounted draws")
sys.exit(1 if bad else 0)
