"""Check tools/modapi/ops/<domain>.json against the schema and the catalog.

    python tools/modapi/check_ops.py                             # every domain, plus overall coverage
    python tools/modapi/check_ops.py tools/modapi/ops/items.json # one or more files
    python tools/modapi/check_ops.py --strict                    # missing operations or events fail too

Needs Python 3.10+ and the jsonschema package. Checks: the file matches schema/api_domain.schema.json; every nested argument/return/payload schema is itself a
valid JSON Schema; every operation and event is in the catalog under this domain, with the catalog's phase,
permission and games; no duplicates; and which of the domain's catalog operations and events are still missing.
Exit 1 on any error (missing entries are reported, not errors, unless --strict).
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

from jsonschema import Draft202012Validator
from jsonschema.exceptions import SchemaError

HERE = Path(__file__).resolve().parent
SCHEMA = json.loads((HERE / "schema" / "api_domain.schema.json").read_text(encoding="utf-8"))
CATALOG = json.loads((HERE / "catalog.base.json").read_text(encoding="utf-8"))
OPS = {o["name"]: o for o in CATALOG["operations"]}
EVENTS = {e["name"]: e for e in CATALOG["events"]}


def check(path: Path) -> tuple[list[str], list[str]]:
    errors: list[str] = []
    missing: list[str] = []
    try:
        doc = json.loads(path.read_text(encoding="utf-8"))
    except OSError as e:
        return [f"{path}: can't read: {e.strerror}"], []
    except json.JSONDecodeError as e:
        return [f"{path.name}: not JSON: {e}"], []
    for e in Draft202012Validator(SCHEMA).iter_errors(doc):
        errors.append(f"{path.name}: {'/'.join(map(str, e.absolute_path)) or '(top)'}: {e.message[:200]}")
    if errors:
        return errors, []
    domain = doc["domain"]
    if path.stem != domain:
        errors.append(f"{path.name}: file name should be {domain}.json")

    def schema_ok(where: str, schema: dict) -> None:
        try:
            Draft202012Validator.check_schema(schema)
        except SchemaError as e:
            errors.append(f"{path.name}: {where}: not a valid JSON Schema: {e.message[:160]}")

    seen: set[str] = set()
    for op in doc["operations"]:
        name = op["name"]
        if name in seen:
            errors.append(f"{path.name}: {name} twice")
        seen.add(name)
        base = OPS.get(name)
        if base is None:
            errors.append(f"{path.name}: {name} is not in the catalog")
            continue
        if base["domain"] != domain:
            errors.append(f"{path.name}: {name} belongs to domain {base['domain']}")
        for key in ("phase", "permission", "games"):
            if op[key] != base[key]:
                errors.append(f"{path.name}: {name}.{key} is {op[key]!r}, the catalog says {base[key]!r}")
        for arg in op["args"]:
            schema_ok(f"{name} arg {arg['name']}", arg["schema"])
        schema_ok(f"{name} returns", op["returns"])
        for ev in op["emits"]:
            if ev not in EVENTS:
                errors.append(f"{path.name}: {name} emits {ev}, which is not a catalogued event")
        if op["declarative"] is not None:
            ex = op["declarative"]["example"]
            if ex.get("kind") != op["declarative"]["kind"] or "schema_version" not in ex:
                errors.append(f"{path.name}: {name} declarative example needs schema_version and kind = {op['declarative']['kind']!r}")
    seen_events: set[str] = set()
    for ev in doc["events"]:
        if ev["name"] in seen_events:
            errors.append(f"{path.name}: event {ev['name']} twice")
        seen_events.add(ev["name"])
        base = EVENTS.get(ev["name"])
        if base is None:
            errors.append(f"{path.name}: event {ev['name']} is not in the catalog")
            continue
        if base["domain"] != domain:
            errors.append(f"{path.name}: event {ev['name']} belongs to domain {base['domain']}")
        if ev["games"] != base["games"]:
            errors.append(f"{path.name}: event {ev['name']}.games is {ev['games']}, the catalog says {base['games']}")
        schema_ok(f"event {ev['name']} payload", ev["payload"])
    missing += [n for n, o in OPS.items() if o["domain"] == domain and n not in seen]
    missing += [f"event {n}" for n, e in EVENTS.items() if e["domain"] == domain and n not in seen_events]
    return errors, missing


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("files", nargs="*")
    ap.add_argument("--strict", action="store_true", help="missing operations or events are errors too")
    args = ap.parse_args()
    files = [Path(f) for f in args.files] or sorted((HERE / "ops").glob("*.json"))
    all_errors: list[str] = []
    done_ops = done_events = 0
    for path in files:
        errors, missing = check(path)
        all_errors += errors
        status = "ok" if not errors else f"{len(errors)} errors"
        print(f"{path.name}: {status}" + (f"; missing {len(missing)}: {', '.join(missing[:12])}" if missing else ""))
        if args.strict and missing:
            all_errors.append(f"{path.name}: {len(missing)} missing")
        if not errors:
            doc = json.loads(path.read_text(encoding="utf-8"))
            done_ops += len(doc["operations"])
            done_events += len(doc["events"])
    for e in all_errors:
        print("  " + e)
    if not args.files:
        print(f"coverage: {done_ops}/{len(OPS)} operations, {done_events}/{len(EVENTS)} events")
    sys.exit(1 if all_errors else 0)


if __name__ == "__main__":
    main()
