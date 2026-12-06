"""Build the mod API proposal's pages from tools/modapi/ops/*.json.

    python tools/modapi/build_api.py               # writes docs/MOD_API.md, the overview
    python tools/modapi/build_api.py --check       # exit 1 if docs/MOD_API.md is out of date
    python tools/modapi/build_api.py --out build/modapi
                                                   # also writes the full reference there (not committed):
        api.json            every domain merged, with each operation's usage (calls, mods) and build tier
        noktus-api.d.luau   Luau type definitions for the whole `game.*` API (a definition file: `declare game: ...`)
        API.md              every domain and operation in full: arguments, results, errors, examples

Tiers (the suggested build order) come from usage.json, a count of the calls MoonMod's own mods make:
  1  used by 3+ mods or called 15+ times: what mods lean on; build these first
  2  used by at least one mod
  3  catalogued but no mod calls it yet
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
OVERVIEW = HERE.parents[1] / "docs" / "MOD_API.md"
LUA_KEYWORDS = {"and", "break", "do", "else", "elseif", "end", "false", "for", "function", "if", "in", "local", "nil",
                "not", "or", "repeat", "return", "then", "true", "until", "while"}
IDENT = re.compile(r"^[A-Za-z_][A-Za-z_0-9]*$")


def tier(use: dict) -> int:
    if len(use["mods"]) >= 3 or use["calls"] >= 15:
        return 1
    return 2 if use["calls"] else 3


def pascal(*parts: str) -> str:
    return "".join(p[:1].upper() + p[1:] for part in parts for p in re.split(r"[_.\-]", part) if p)


def luau_type(schema: dict, indent: int = 1) -> str:
    """JSON Schema -> Luau type expression. Unknown shapes become `any`."""
    if not isinstance(schema, dict) or not schema:
        return "any"
    if "const" in schema:
        c = schema["const"]
        return json.dumps(c) if isinstance(c, str) else ("boolean" if isinstance(c, bool) else "number" if isinstance(c, (int, float)) else "any")
    if "enum" in schema:
        vals = schema["enum"]
        if all(isinstance(v, str) for v in vals):
            return " | ".join(json.dumps(v) for v in vals)
        return "number" if all(isinstance(v, (int, float)) and not isinstance(v, bool) for v in vals) else "any"
    for key in ("oneOf", "anyOf"):
        if key in schema:
            parts = []
            for s in schema[key]:
                t = luau_type(s, indent)
                if t not in parts:
                    parts.append(t)
            return "any" if "any" in parts else " | ".join(f"({p})" if "|" in p and len(parts) > 1 else p for p in parts)
    t = schema.get("type")
    if isinstance(t, list):
        nullable = "null" in t
        rest = [x for x in t if x != "null"]
        inner = " | ".join(luau_type({**schema, "type": x}, indent) for x in rest) or "nil"
        return f"({inner})?" if nullable and "|" in inner else (inner + "?" if nullable else inner)
    if t in ("integer", "number"):
        return "number"
    if t == "string":
        return "string"
    if t == "boolean":
        return "boolean"
    if t == "null":
        return "nil"
    if t == "array":
        return "{ " + luau_type(schema.get("items", {}), indent) + " }"
    if t == "object" or "properties" in schema:
        props = schema.get("properties", {})
        required = set(schema.get("required", []))
        pad = "  " * indent
        fields = []
        extra = False
        for name, sub in props.items():
            if not IDENT.match(name) or name in LUA_KEYWORDS:
                extra = True
                continue
            opt = "" if name in required else "?"
            ty = luau_type(sub, indent + 1)
            if opt and ty.endswith("?"):
                opt = ""
            if opt and "|" in ty and not ty.startswith("("):
                ty = f"({ty})"
            fields.append(f"{pad}{name}: {ty}{opt},")
        ap = schema.get("additionalProperties")
        if isinstance(ap, dict) and ap:
            fields.append(f"{pad}[string]: {luau_type(ap, indent + 1)},")
        elif extra or (not props and ap is not False):
            fields.append(f"{pad}[string]: any,")
        if not fields:
            return "{}"
        return "{\n" + "\n".join(fields) + "\n" + "  " * (indent - 1) + "}"
    if "description" in schema and str(schema["description"]).startswith("function"):
        return "(...any) -> ...any"
    return "any"


def load() -> tuple[list[dict], dict, dict]:
    catalog = json.loads((HERE / "catalog.base.json").read_text(encoding="utf-8"))
    usage = json.loads((HERE / "usage.json").read_text(encoding="utf-8"))
    domains = []
    for path in sorted((HERE / "ops").glob("*.json")):
        doc = json.loads(path.read_text(encoding="utf-8"))
        for op in doc["operations"]:
            use = usage["operations"].get(op["name"], {"calls": 0, "mods": []})
            op["usage"] = use
            op["tier"] = tier(use)
        domains.append(doc)
    return domains, catalog, usage


def write_luau(domains: list[dict]) -> str:
    out = [
        "--!strict",
        "-- Noktus mod API: type definitions, generated by tools/modapi/build_api.py from tools/modapi/ops/*.json.",
        "-- Load as a definition file (luau-lsp / luau-analyze --definitions). Every call returns (value, nil) on success",
        "-- and (nil, ApiError) on failure.",
        "",
        "type ApiErrorCode = \"unsupported\" | \"invalid_argument\" | \"permission_denied\" | \"phase_violation\" | \"failed\"",
        "type ApiError = { code: ApiErrorCode, message: string }",
        "",
    ]
    game_fields = []
    for doc in domains:
        dname = doc["domain"]
        members = []
        for op in doc["operations"]:
            short = op["name"].split(".", 1)[1]
            base = pascal(dname, short)
            params = []
            for arg in op["args"]:
                tname = f"{base}{pascal(arg['name'])}"
                ty = luau_type(arg["schema"])
                if op["callback"] and ty == "any" and "function" in json.dumps(arg["schema"]):
                    ty = "(...any) -> ...any"
                if ty not in ("any", "number", "string", "boolean", "(...any) -> ...any"):
                    out.append(f"type {tname} = {ty}")
                    ty = tname
                pname = arg["name"] if IDENT.match(arg["name"]) and arg["name"] not in LUA_KEYWORDS else f"arg{len(params) + 1}"
                params.append(f"{pname}: {ty}{'' if arg['required'] else '?'}")
            rty = luau_type(op["returns"])
            if rty not in ("any", "number", "string", "boolean", "nil"):
                out.append(f"type {base}Result = {rty}")
                rty = f"{base}Result"
            out.append("")
            members.append(f"    -- {op['summary']}\n    {short}: ({', '.join(params)}) -> ({rty}?, ApiError?),")
        if members:
            game_fields.append(f"  {dname}: {{\n" + "\n".join(members) + "\n  },")
    out += ["declare game: {", *game_fields, "}", ""]
    return "\n".join(out)


def md_schema(schema: dict) -> str:
    return "```json\n" + json.dumps(schema, indent=2, ensure_ascii=False) + "\n```"


GAMES = {"dc1": "Dark Cloud", "dc2": "Dark Chronicle"}


def intro(domains: list[dict], catalog: dict, usage: dict, full: bool) -> list[str]:
    ops = [op for d in domains for op in d["operations"]]
    tiers = {t: [o for o in ops if o["tier"] == t] for t in (1, 2, 3)}
    dc1 = [o for o in ops if "dc1" in o["games"]]
    dc2_only = [o for o in ops if o["games"] == ["dc2"]]
    neither = [o for o in ops if not o["games"]]
    mods = len(usage["scanned"]["mods"])
    where = ("the overview is docs/MOD_API.md" if full else
             "every argument, result, error and example is in the full reference, "
             "`python tools/modapi/build_api.py --out build/modapi` (build/modapi/API.md)")
    lines = [
        "# Mod API proposal" + (": full reference" if full else ""),
        "",
        "<!-- Generated by tools/modapi/build_api.py from tools/modapi/ops/*.json. Edit those, not this. -->",
        "",
        f"A proposal, not an API Noktus has: the {len(ops)} operations and {sum(len(d['events']) for d in domains)} events "
        "of MoonMod's Lua mod API (MoonMod is a mod loader for Dark Cloud and Dark Chronicle), written up per call as a starting point "
        "for a script API in Noktus. It describes what each call does, takes and returns, not how MoonMod's code is "
        f"laid out. The source is `tools/modapi/ops/<domain>.json`, checked by `tools/modapi/check_ops.py`; {where}.",
        "",
        "## How calls work",
        "",
        "- A mod calls `game.<domain>.<operation>(args)`. Arguments and results are JSON-shaped: tables, strings, numbers,",
        "  booleans. Each argument and result is a JSON Schema, so the same file can check a call and generate types",
        "  (the full reference's `noktus-api.d.luau`).",
        "- Success returns `value, nil`. Failure returns `nil, {code, message}` and changes nothing. Codes: `unsupported`,",
        "  `invalid_argument`, `permission_denied`, `phase_violation`, `failed`.",
        "- **Permission** is what the mod must declare in its manifest (`game.read`, `game.write`, `content.register`, ...).",
        "- **Phase** is when the call is safe: `any`, `simulation` (during play), `content` (registration), `ui`, `render`"
        " (inside a draw callback), `input` (inside an input callback) or `load` (while a save is being read).",
        "- **Ownership**: what a mod registers or changes belongs to it and is undone when the mod unloads.",
        "- **IDs**: a mod's content gets IDs in its own namespace; the game's own content has stable IDs. MoonMod uses",
        "  `chronicle:item:148`; Noktus's datapacks use `vanilla:fish_1` and `chronicle:baron_rod`. Picking one scheme",
        "  for both is the first decision to make.",
        "- **As a datapack file**: operations that only register or patch static content also show the same thing as a",
        "  datapack document (`schema_version`, `kind`). Where Noktus already has the kind (`weapon`, `item`,",
        "  `weapons_patch`, `weapon_buildup_patch`, `item_common_patch`, `prices_patch`), the example is one it reads;",
        "  every other kind is proposed.",
        "",
        "## Decide these first",
        "",
        "Two choices are cheap now and expensive once mods depend on them:",
        "",
        "1. **The error shape.** MoonMod returns `nil, {code, message}`. The natural way to call is",
        "   `assert(game.items.give(...))`, but Luau types `assert`'s message as a string, so its checker refuses the",
        "   table (`check_luau.py` counts 247 such calls in the examples), and a host printing the error gets a table,",
        "   not text. Returning `nil, message, code`, as Lua's own `io.open` does, keeps `assert` working and still",
        "   lets a mod branch on the code. The suggestion is that shape; the operations here still show MoonMod's.",
        "2. **One ID scheme.** Lua and datapacks should name the same thing the same way. Noktus's",
        "   `vanilla:bread` / `pack:name` form already covers items, weapons, attachments, species and monsters; the",
        "   suggestion is to use it in the API too, and add `vanilla:` names where the game still numbers things",
        "   (dungeons, floors, shops). The datapack examples here use it; the Lua examples are still MoonMod's.",
        "",
        "## Build order",
        "",
        f"Ranked by how often the {mods} mods and examples in MoonMod call each operation (`tools/modapi/usage.json`,"
        " counted 2026-11-29):",
        "",
        f"- **Tier 1**, {len(tiers[1])} operations: used by 3+ mods or called 15+ times. Build these first.",
        f"- **Tier 2**, {len(tiers[2])} operations: used by at least one mod.",
        f"- **Tier 3**, {len(tiers[3])} operations: catalogued, no mod calls them yet.",
        f"- {len(dc1)} of them work on Dark Cloud in MoonMod, {len(dc2_only)} only on Dark Chronicle (listed for completeness),"
        f" and {len(neither)} on neither yet.",
        "",
        "| Tier 1 operation | Calls | Mods | What it does |",
        "| --- | ---: | ---: | --- |",
    ]
    for op in sorted(tiers[1], key=lambda o: (-len(o["usage"]["mods"]), -o["usage"]["calls"])):
        lines.append(f"| `{op['name']}` | {op['usage']['calls']} | {len(op['usage']['mods'])} | {op['summary']} |")
    lines += ["", "## Domains", "", "| Domain | Operations | Tier 1 | Events | What it covers |",
              "| --- | ---: | ---: | ---: | --- |"]
    for d in domains:
        lines.append(f"| `{d['domain']}` | {len(d['operations'])} | "
                     f"{sum(o['tier'] == 1 for o in d['operations'])} | {len(d['events'])} | {d['summary']} |")
    return lines


def write_overview(domains: list[dict], catalog: dict, usage: dict) -> str:
    lines = intro(domains, catalog, usage, full=False)
    for d in domains:
        lines += ["", f"## `game.{d['domain']}`", "", d["summary"], ""]
        for op in d["operations"]:
            args = ", ".join(a["name"] + ("" if a["required"] else "?") for a in op["args"])
            games = "/".join(op["games"]) or "neither yet"
            extra = f" Datapack kind `{op['declarative']['kind']}`." if op["declarative"] else ""
            lines.append(f"- `{op['name']}({args})`: {op['summary']} *Tier {op['tier']}, {games}.*{extra}")
        if d["events"]:
            lines += ["", "Events: " + ", ".join(f"`{ev['name']}`" for ev in d["events"]) + "."]
    return "\n".join(lines) + "\n"


def write_markdown(domains: list[dict], catalog: dict, usage: dict) -> str:
    lines = intro(domains, catalog, usage, full=True)
    for d in domains:
        lines += ["", f"## `game.{d['domain']}`", "", d["summary"]]
        for op in d["operations"]:
            args = ", ".join(a["name"] + ("" if a["required"] else "?") for a in op["args"])
            games = " + ".join(GAMES[g] for g in op["games"]) or "neither yet"
            lines += [
                "", f"### {op['name']}", "",
                f"`game.{op['name']}({args})`: {op['summary']}", "",
                f"Tier {op['tier']} ({op['usage']['calls']} calls in {len(op['usage']['mods'])} mods) · phase `{op['phase']}` · "
                f"permission `{op['permission'] or 'none'}` · {games}"
                + (" · takes a function" if op["callback"] else "") + (" · mod-owned" if op["owned"] else "")
                + (f" · confidence: {op['confidence']}" if op["confidence"] != "documented" else ""),
                "", op["description"],
            ]
            for a in op["args"]:
                lines += ["", f"**{a['name']}**{'' if a['required'] else ' (optional)'}: {a['description']}", "", md_schema(a["schema"])]
            lines += ["", "**Returns**", "", md_schema(op["returns"])]
            if op["errors"]:
                lines += ["", "**Fails when**", ""] + [f"- `{e['code']}`: {e['when']}" for e in op["errors"]]
            if op["emits"]:
                lines += ["", "**Sends** " + ", ".join(f"`{e}`" for e in op["emits"])]
            lines += ["", "```lua", op["example"], "```"]
            if op["declarative"]:
                dec = op["declarative"]
                lines += ["", f"**As a datapack file** (`kind: {dec['kind']}`)" + (f": {dec['note']}" if dec.get("note") else ""),
                          "", md_schema(dec["example"])]
            if op["moonmod_notes"]:
                lines += ["", f"*How MoonMod does it:* {op['moonmod_notes']}"]
        if d["events"]:
            lines += ["", f"### Events from `{d['domain']}`"]
            for ev in d["events"]:
                lines += ["", f"#### {ev['name']}", "", f"{ev['summary']} {ev['when']}", "", md_schema(ev["payload"])]
    return "\n".join(lines) + "\n"


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    ap.add_argument("--check", action="store_true", help="exit 1 if docs/MOD_API.md is out of date; write nothing")
    ap.add_argument("--out", type=Path, help="also write the full reference (api.json, noktus-api.d.luau, API.md) here")
    args = ap.parse_args()
    if args.check and args.out:
        ap.error("--check writes nothing, so it can't take --out")
    domains, catalog, usage = load()
    overview = write_overview(domains, catalog, usage)
    if args.check:
        current = OVERVIEW.read_text(encoding="utf-8") if OVERVIEW.exists() else ""
        if current.replace("\r\n", "\n") != overview:
            print(f"{OVERVIEW.name} is out of date: run python tools/modapi/build_api.py")
            return 1
        print(f"{OVERVIEW.name} is up to date")
        return 0
    OVERVIEW.write_text(overview, encoding="utf-8", newline="\n")
    n = sum(len(d["operations"]) for d in domains)
    print(f"{len(domains)} domains, {n}/{len(catalog['operations'])} operations -> docs/{OVERVIEW.name}")
    if args.out:
        args.out.mkdir(parents=True, exist_ok=True)
        merged = {"schema_version": 1, "kind": "api", "domains": domains}
        (args.out / "api.json").write_text(json.dumps(merged, indent=1, ensure_ascii=False) + "\n", encoding="utf-8", newline="\n")
        (args.out / "noktus-api.d.luau").write_text(write_luau(domains), encoding="utf-8", newline="\n")
        (args.out / "API.md").write_text(write_markdown(domains, catalog, usage), encoding="utf-8", newline="\n")
        print(f"full reference -> {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
