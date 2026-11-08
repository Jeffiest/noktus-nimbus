#!/usr/bin/env python3
"""Totals the classes Noktus gave draws, across a capture folder's pass traces: by class, by pass, and by the rule that decided."""
import json, sys
from collections import Counter, defaultdict
from pathlib import Path

folder = Path(sys.argv[1])
by_class, by_rule = Counter(), Counter()
by_pass = defaultdict(Counter)
scenes_with = defaultdict(set)
for path in sorted(folder.glob("*.passes.json")):
    scene = path.name.split(".")[0]
    for entry in json.loads(path.read_text()).get("classes", []):
        by_class[entry["class"]] += entry["draws"]
        by_rule[(entry["class"], entry["rule"])] += entry["draws"]
        by_pass[entry["pass"]][entry["class"]] += entry["draws"]
        scenes_with[(entry["class"], entry["rule"])].add(scene)
total = sum(by_class.values())
print(f"{total} draws classed\n")
classes = [name for name, _ in by_class.most_common()]
for name, draws in by_class.most_common():
    print(f"{name:13} {draws:10} {100 * draws / max(total, 1):5.1f}%")
print("\nBy rule:")
for (name, rule), draws in sorted(by_rule.items(), key=lambda item: -item[1]):
    print(f"{name:13} {draws:10}  {len(scenes_with[(name, rule)]):2} scenes  {rule}")
print("\nBy pass:")
print(f'{"":14}' + "".join(f"{name:>13}" for name in classes))
for name, counts in sorted(by_pass.items(), key=lambda item: -sum(item[1].values())):
    print(f"{name:14}" + "".join(f"{counts[c]:13}" for c in classes))
