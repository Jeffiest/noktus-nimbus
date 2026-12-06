# 09. Conflicts between mods: who wins, and saying so

## The gap

When two packs change the same thing, the later one in `datapacks.json` wins, and in most places nobody is told. A pack
can't say it needs another pack, needs a newer game, or doesn't work with something. And when a player's game acts oddly, there's no
report of which pack changed what.

## How other games do it

- **Skyrim:** load order decides winners, the same rule as Noktus. The community built LOOT, which sorts load order
  from a rules list, and xEdit, which shows every record two plugins both touch. Mod authors ship small patches to
  settle conflicts.
- **Factorio:** `info.json` lists dependencies with version ranges: required, optional (`?`), hidden optional (`(?)`),
  incompatible (`!`) and "load after, but not required" (`~`). Load order comes from the dependencies, and missing or
  wrong ones are shown before the game starts.
- **Fabric:** `fabric.mod.json` has `depends`, `recommends`, `suggests`, `breaks` and `conflicts`.
- **SMAPI:** each manifest lists dependencies and update keys, and SMAPI's log names which mod failed and why.

The lesson: packs say what they need, the game checks it before loading, and the game keeps a record of which pack
changed each thing.

## What exists today

- **Noktus (2026-12-06; docs/ITEM_FRAMEWORK.md, "Datapacks"; `port/src/platform/datapacks.cpp`):**
  - `datapacks.json` gives the load order, and later packs win. The game ships its own packs in `assets/datapacks/`
    with a `datapacks.json` that turns Quality of Life on until the player writes one (since 2026-11-28). A player's
    copy of a pack wins over the game's. A bad `datapacks.json` turns every pack off; a listed pack that's missing, or a
    ZIP, is skipped with a message.
  - A whole document is tried from the highest-priority pack down; one that fails is reported (`config: <path>:
    <reason>`) and the next is used. A patch that fails is refused for its pack and reported, and the other packs'
    patches still apply.
  - Patches combine field by field, the later pack's field winning, with no record of who set what.
  - **Build-up links merge already.** `weapon_buildup_patch` adds, changes and removes single links, so packs adding
    weapons to one chart all keep theirs, and the log says once each time a pack changes or removes a link another
    pack set (docs/ITEM_FRAMEWORK.md, "Build-up", 2026-12-05). `enemy_floors_patch` still replaces a floor's whole list.
  - The shipped packs' `modpack.json` hold `schema_version`, `kind`, `name`, `description` and `version`, and the
    launcher also reads `author`. The game doesn't read it. The
    launcher's Mods page does (`launcher/packs.cpp`): it shows each pack's name, version, author and description, turns
    packs on and off, orders them, and writes `datapacks.json`. It checks no dependencies.
- **MoonMod:** first claim wins in some places, and a required-mods check in co-op.

## Proposal

**1. A pack says who it is and what it needs.** This is `modpack.json`, schema version 2.

```json
{
  "schema_version": 2,
  "kind": "datapack",
  "id": "mymod",
  "name": "My Mod",
  "description": "...",
  "version": "1.2.0",
  "game": ">=1.0.0 <2.0.0",
  "dependencies": [
    { "id": "qol", "version": ">=0.1.0" },
    { "id": "enhanced_fishing", "optional": true },
    { "id": "old_fishing", "incompatible": true }
  ],
  "load_after": ["enhanced_fishing"]
}
```

`id` defaults to the folder name, so today's packs keep working.

**2. The load order is checked.** `datapacks.json` stays the player's choice. Before loading, the engine checks the
order against every pack's needs:

- missing dependency → the pack isn't loaded, with a message;
- wrong version → the pack isn't loaded, with a message;
- incompatible → the pack isn't loaded, with a message;
- wrong order → a warning, plus the order that would work.

**3. A record of every change.** While patches apply, the loader writes down each field it sets: which document,
which row (`item_no` or `id`), which field, which pack, the old value and the new one. When a second pack sets the same
field, that's a conflict. The later pack still wins, as now, but it's now written down.

```json
{
  "schema_version": 1,
  "kind": "datapacks_report",
  "order": ["qol", "enhanced_fishing", "mymod"],
  "refused": [{ "pack": "old_fishing", "why": "incompatible with mymod" }],
  "conflicts": [
    {
      "doc": "items_patch",
      "row": { "item_no": 177 },
      "field": "stack_kind",
      "values": [{ "pack": "qol", "value": 0 }, { "pack": "mymod", "value": 2 }],
      "winner": "mymod"
    }
  ]
}
```

The engine writes it to `logs/datapacks_report.json` at each start. A mods screen can show it if
[07](07-ui-screens.md) is built.

**4. Lists merge instead of being replaced.** Two packs that both add entries to one loot table or shop list should both
get their entries. A patch can say how a list field merges:

```json
{ "dungeon": "vanilla:shipwreck", "entries": { "$merge": "append", "values": [ "..." ] } }
```

The choices are `append`, `prepend`, `remove` and `replace`. The default for each list field is written in its schema.
Build-up links already merge this way, one link at a time, and report when a pack changes another's; this carries the
same rule to loot lists, floor lists and the rest.

## How to build it

1. **Read `modpack.json` in the game**, which only the launcher reads today, with `id` defaulting to the folder name.
2. **Check the order** against dependencies, versions and incompatibilities, with clear messages. The launcher's Mods
   page shows the same result before the game starts.
3. **Keep the record** in the patch-apply code (`ApplyPatches` in `port/src/item/host.cpp` for the item tables, and
   each framework's own), and write the report.
4. **List merge operations.**
5. **Run check.** A test reads the report after each run and fails one with unexpected refusals.

## How to test it

- **Validator:** `validate.py --check-order <datapacks.json>` runs the same checks without the game. New self-test
  cases cover a missing dependency, a cycle in `load_after`, a bad version range, an incompatible pair and each merge
  operation.
- **Unit tests:** gtest for the record: two packs set one field, so there is one conflict and the right winner.
- **Shipped packs:** QoL and Enhanced Fishing, with today's files, must load with no messages. This proves `id`
  defaulting works.

## Effort and risks

- **Effort:** 3 to 5 days. It's cheap for what it gives players and modders.
- **Risk:** very low. Nothing about who wins changes. It adds checks and a report.

## Works with

- [11 getting mods](11-getting-mods.md): a launcher mods page shows the same checks.
- [03 conditions](03-conditions.md): `pack_loaded` needs pack ids.
- [07 screens](07-ui-screens.md): the in-game mods screen.

## Open questions

- Should the engine reorder packs when it can, as Factorio does, or only warn and suggest?
- Should the game's own packs declare a version range for the game? Since 2026-11-28 the game ships them with its own
  `datapacks.json` (Quality of Life on, Enhanced Fishing off), so they always match the build they come with, but a
  player's copy of one, which wins, may not.
