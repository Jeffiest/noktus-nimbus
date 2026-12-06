# Mod API proposal

MoonMod's Lua mod API written up one call at a time, as a starting point for a script API in Noktus. It's a
proposal: Noktus has none of these calls. Written against a3ff3eae (2026-12-06).

The overview, one line per operation with the build order, is [docs/MOD_API.md](../../docs/MOD_API.md).

## What's here

- `ops/<domain>.json`: 47 domains, 392 operations and 89 events. Each operation has its arguments and result as JSON
  Schemas, the ways it fails, when it may be called (phase) and what the mod must declare (permission), a Lua example,
  and how MoonMod does it. Where the call only registers or patches static content, it also shows the same thing as a
  datapack document.
- `schema/api_domain.schema.json`: the shape of an `ops` file.
- `catalog.base.json`: every operation and event MoonMod exposes, with its domain, phase, permission and games. The
  `ops` files have to agree with it.
- `usage.json`: how often each operation is called by the 24 mods and examples in MoonMod, counted 2026-11-29. The
  tiers in the overview come from it.
- `check_ops.py` and `build_api.py`.

## Running it

Needs Python 3.10 or newer and the `jsonschema` package (`pip install jsonschema`), only for `check_ops.py`.

```
python tools/modapi/check_ops.py --strict           # every file matches the schema and the catalog, nothing missing
python tools/modapi/build_api.py                    # rewrites docs/MOD_API.md
python tools/modapi/build_api.py --check            # exit 1 if docs/MOD_API.md is out of date
python tools/modapi/build_api.py --out build/modapi # also the full reference: API.md, api.json, noktus-api.d.luau
```

The full reference is about 1.3 MB of Markdown, so it isn't committed; `build/` is ignored.

## Datapack examples

An operation's datapack example uses Noktus's own kind where there is one: `weapon`, `item`, `weapons_patch`,
`weapon_buildup_patch`, `item_common_patch` and `prices_patch`. Those six examples pass `tools/datapacks/validate.py
--check-ids` (the datapack schemas PR, #15) at a3ff3eae, apart from the two icon pictures they name, which a pack would
have to hold. `check_ops.py` itself only checks an example's `kind` and `schema_version`. Every other kind (shops,
monsters, dungeon extensions, motions and so on) is proposed, and its note says so; the `dungeon_rules` ones are
proposed fields on the existing document.

## To verify

- **To verify:** `noktus-api.d.luau` has not been loaded by luau-analyze or luau-lsp. It's generated from the schemas
  and only uses plain Luau types, but nothing has checked that it parses.
- **To verify:** the phases, permissions and error codes are MoonMod's. Whether Noktus wants the same phases (it has no
  script host yet) is open.
- The usage counts are a snapshot of MoonMod's mods and will drift as they change; they only order the work.
