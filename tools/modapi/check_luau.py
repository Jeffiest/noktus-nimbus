"""Typecheck the generated Luau definitions, and every operation's Lua example against them, with luau-analyze.

    python tools/modapi/check_luau.py path/to/luau-analyze

luau-analyze has no switch for a definition file, so the definitions are checked as a module: `declare game` becomes a
local. Then each operation's example goes in a `do` block after them. Exit 1 if the definitions themselves have errors.
Errors in the examples are counted by kind and the ones that point at a real difference between an example and its
schemas are listed; the examples are fragments (they use names from the surrounding mod), so those are only reported.
"""

from __future__ import annotations

import argparse
import collections
import re
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_api  # noqa: E402


def module_lines(domains: list[dict]) -> list[str]:
    lines = build_api.write_luau(domains).rstrip("\n").split("\n")
    start = lines.index("declare game: {")
    lines[start] = "local game: {"
    end = len(lines) - 1 - lines[::-1].index("}")
    lines[end] = "} = (nil :: any)"
    return lines


def analyze(analyzer: str, path: Path) -> list[tuple[int, str, str]]:
    try:
        run = subprocess.run([analyzer, "--mode=strict", "--formatter=plain", str(path)], capture_output=True, text=True)
    except OSError as e:
        sys.exit(f"can't run {analyzer}: {e.strerror}")
    found = []
    for line in (run.stdout + run.stderr).splitlines():
        m = re.search(r"\.luau:(\d+):[\d-]+: \(\w+\) (\w+): (.*)", line)
        if m:
            found.append((int(m.group(1)), m.group(2), m.group(3)))
    if run.returncode != 0 and not found:
        sys.exit(f"{analyzer} failed: {(run.stdout + run.stderr).strip()[:300]}")
    return found


def kind_of(message: str) -> str:
    if "but got 'ApiError?'" in message:
        return "assert() given an ApiError as its message"
    if message.startswith("Unknown global"):
        return "names from the surrounding mod"
    if "could be nil" in message:
        return "result used without checking for nil"
    return "differs from its schemas"


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    ap.add_argument("analyzer", help="the luau-analyze executable")
    args = ap.parse_args()
    domains, _, _ = build_api.load()
    lines = module_lines(domains)
    with tempfile.TemporaryDirectory() as tmp:
        defs = Path(tmp) / "definitions.luau"
        defs.write_text("\n".join(lines) + "\n", encoding="utf-8")
        own = [e for e in analyze(args.analyzer, defs) if e[1] in ("TypeError", "SyntaxError")]
        print(f"definitions: {len(own)} errors")
        for n, kind, message in own:
            print(f"  line {n}: {kind}: {message}")
        spans = []
        for doc in domains:
            for op in doc["operations"]:
                first = len(lines) + 1
                lines += [f"do -- {op['name']}", *("  " + l for l in op["example"].split("\n")), "end"]
                spans.append((first, len(lines), op["name"]))
        examples = Path(tmp) / "examples.luau"
        examples.write_text("\n".join(lines) + "\n", encoding="utf-8")
        found = [e for e in analyze(args.analyzer, examples) if e[1] == "TypeError"]
    kinds = collections.defaultdict(list)
    for n, _, message in found:
        op = next((name for first, last, name in spans if first <= n <= last), "?")
        kinds[kind_of(message)].append((op, message))
    print(f"examples: {len(spans)}, {len(found)} type errors")
    for kind, items in sorted(kinds.items(), key=lambda kv: -len(kv[1])):
        print(f"  {len(items)} {kind}, in {len({op for op, _ in items})} examples")
        if kind == "differs from its schemas":
            for op, message in items:
                print(f"    {op}: {message[:160]}")
    return 1 if own else 0


if __name__ == "__main__":
    sys.exit(main())
