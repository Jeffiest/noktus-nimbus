#!/bin/bash
# One command: captures every scene with Chronicle's current build, then compares with the reference.
#   tools/harness/run.sh <label> [reference]
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT=/mnt/Home/GitHub/MoonSea/disc-derived
LABEL="${1:?usage: run.sh <label> [reference]}"
REFERENCE="$ROOT/reference/${2:-noktus-opaque-first}"
OUT="$ROOT/runs/$LABEL"
BUILD=/mnt/Home/GitHub/Chronicle/port/build/sdk-test
rm -rf "$OUT"
"$HERE/sdk.sh" "cd '$HERE' && python3 capture.py --build '$BUILD' --out '$OUT'"
python3 "$HERE/compare.py" "$REFERENCE" "$OUT" --diffs "$OUT/diffs"
