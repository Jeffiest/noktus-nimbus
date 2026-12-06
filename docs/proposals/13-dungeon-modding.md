# 13. Dungeon modding: floors, rooms, tilesets and new dungeons

## The gap

Dungeons are the game, and everything about their shape is fixed:

- how a random floor is built;
- which tileset it uses;
- which floors are hand-made maps;
- how many floors a dungeon has;
- which dungeons exist.

A pack can change the loot, two event rules, the keys each dungeon takes, each floor's monster list, and the
pictures on a map's parts. Nothing about a floor's shape.

## How other games do it

- **Minecraft** worldgen is data: structures, structure sets and jigsaw pools are JSON, and the pieces are templates
  saved from the world with structure blocks. Datapacks add whole new structures without code.
- **Spelunky 2, Brogue and other roguelikes with mods** use room templates: small hand-made rooms the generator picks
  and places, with fixed rules for joining them.
- **Skyrim**'s dungeons are hand-placed from a kit of pieces in the Creation Kit, and new dungeons are the most common
  big mod.

The lesson: generator parameters as data, tilesets as data, hand-made rooms and floors as small grids, and a kit of
pieces the generator snaps together.

## What exists today

**Noktus:**

- **The generator is C++.** `CDungeonMap::buildRandomMap` (`BuildFloorGrid`, `port/src/game/dungeonmap.cpp`) places up
  to 6 rooms (3 to 4 cells a side) on a 16x16 area of a 20x20 grid. It joins each to the nearest, then turns cells
  into part kinds (`MAP_PARTS_*`: roads, walls, doors, dividers, stairs, springs, gates, back-floor parts). A floor
  depends only on its seed, and `DungeonFloorBuild` tests pin 300 seeds' floors
  (`port/src/tests/dungeon_floor_build_test.cpp`).
- **Tilesets are disc files.** Each map has a `dun/<map>.cfg` (a TEIGI text script: fog, ambient, lights, background
  color, each part's model and LOD, fire, water, lights, minimap) and a `dun/mpd_pack/<map>.mpd` pack of its models and
  textures.
- **Fixed maps are chosen by the floor scripts** (`dun/script/dNN/event.stb`, `_SET_DUNGEON_MAP`), which are compiled
  bytecode with no compiler in the repo.
- **Floor counts are compiled** (`MaxFloorTbl` in `dungeonparts.cpp`, `maxFloorTbl__4` in `menu_dungeon.cpp`).
  `floorNum` there is where a dungeon's first half ends, which the loot uses.
- **Data today** (checked at a3ff3eae, 2026-12-06):
  - `dungeon_loot` and `dungeon_rules` (docs/DUNGEON.md);
  - `enemy_floors`: each floor's monster list, front and back (docs/ENEMIES.md);
  - `dungeon_keys`: the items that open each dungeon's locked doors, floor exits and back floor
    (docs/ITEM_FRAMEWORK.md);
  - `georama_atla`: which Atla each floor gives (docs/GEORAMA.md).
- **Pictures and models:** a pack replaces a map part's textures like any texture's, and its surface maps
  (docs/SURFACE_DETAIL.md, "Packs"). **To verify:** a pack model at a map part's export path replacing it, as for
  any model the game loads (docs/MODEL_FRAMEWORK.md, section 6).

**MoonMod:**

- **The generator is pushed much further:**
  - the grid is raised to 96x96 and rooms to 160;
  - `dungeons.set_layout` takes rooms, area and room sizes;
  - floors are seed-deterministic, and uncrossable ones are rebuilt.
- **New floors:** `dungeons.register` adds up to 25 floors per dungeon, optionally with its own map built by external
  tools.
- **Part banks:** a map can mix up to six dungeons' tilesets, because a part number means the same kind of piece in
  every dungeon.
- **One-map runs:** `set_zones` makes a whole run one map of zones joined by gates.
- **Special rooms:** sealed 6x6 boss rooms and rest rooms.
- **Live lighting:** `lighting_set` changes fog and lights live.
- **The map-part table** is written up in MoonMod's `docs/modding/DARK_CLOUD_NOTES.md`.

## Proposal

Five document kinds. Each is useful alone.

**1. Generator settings per floor.** The defaults are exactly retail's.

```json
{
  "schema_version": 1,
  "kind": "floor_layout",
  "id": "mymod:big_floors",
  "applies_to": [{ "dungeon": "vanilla:wise_owl_forest", "floors": [2, 3, 4] }],
  "grid": 32,
  "area": 24,
  "rooms": { "min": 6, "max": 10 },
  "room_size": { "min": 3, "max": 6 },
  "extra_links": 0.2,
  "special_rooms": ["mymod:fountain_room"]
}
```

**2. Tilesets as JSON.** A `tileset` is the `.cfg` as a document: lights, fog, background, and for each part kind its
model, LOD, fire, water and lights. Models come from the game's own `.mpd` or, if [12](12-new-assets.md) is built, from
the pack.

```json
{
  "schema_version": 1,
  "kind": "tileset",
  "id": "mymod:frozen_forest",
  "base": "vanilla:wise_owl_forest",
  "fog": { "near": 40, "far": 260, "color": "#a8c0e0" },
  "ambient": "#506070",
  "parts": {
    "room_wall": { "model": "mymod:ice_wall" },
    "spring": { "model": "mymod:frozen_spring", "light": { "color": "#80c0ff", "radius": 6 } }
  }
}
```

`base` copies a game tileset, so a pack changes only what it lists. The engine reads its own `.cfg` files into the same
structure, so both paths are one code path.

**3. Hand-made rooms and floors as grids of part kinds.** A room template is placed by the generator. A fixed floor is
the whole map.

```json
{
  "schema_version": 1,
  "kind": "room_template",
  "id": "mymod:fountain_room",
  "size": [5, 5],
  "cells": [
    "WWDWW",
    "W...W",
    "D.S.D",
    "W...W",
    "WWDWW"
  ],
  "legend": { "W": "room_wall", "D": "room_door", ".": "room_floor", "S": "spring" },
  "chance": 0.15,
  "once_per_floor": true
}
```

A `fixed_floor` is the same idea at map size. It also says where the stairs, the start and the monsters are.

**4. Floors:** which layout, tileset, monsters ([05](05-monsters-and-ai.md)), limits and Atla each floor has. The
engine asks this before the floor scripts' `_SET_DUNGEON_MAP`. A floor with no document goes to the script as today.

**5. New dungeons.**

```json
{
  "schema_version": 1,
  "kind": "dungeon",
  "id": "mymod:crystal_depths",
  "name": "mymod.crystal_depths.name",
  "floors": 12,
  "floor_defaults": { "tileset": "mymod:frozen_forest", "layout": "mymod:big_floors" },
  "boss_floor": { "fixed_floor": "mymod:crystal_boss", "monsters": ["mymod:frost_dran"] },
  "entrance": { "town": "vanilla:norune", "after": { "event_done": "vanilla:boss_1_defeated" } },
  "keys": "vanilla:default"
}
```

The floor count comes out of the compiled `MaxFloorTbl`, and every per-dungeon table that is sized by it grows. If a
table is too small, it gets bigger.

**Mixed tilesets:** MoonMod's part banks let a floor take different rooms from different tilesets. The same idea works
as `"tileset": ["mymod:frozen_forest", "vanilla:shipwreck"]` with per-room picks.

## How to build it

1. **Generator settings into data.** Retail's numbers become the vanilla `floor_layout`. `DungeonFloorBuild`'s
   pinned seeds already check the same seed builds the same floor before and after.
2. **Read the game's `.cfg` files into a tileset structure**, and load `kind: tileset` documents into the same
   structure.
3. **Room templates** placed by the generator, then fixed floors.
4. **Floor documents** asked before `_SET_DUNGEON_MAP`.
5. **New dungeons:** floor counts and per-dungeon tables from data. Then the entrance, the floor select and the save's
   per-dungeon arrays.
6. **Mixed tilesets.**

## How to test it

- **Same seed, same floor:** `DungeonFloorBuild.BuildsTheSameFloorsAsBefore` pins 300 seeds today. Widen it to every
  dungeon and a thousand seeds.
- **Every floor can be crossed:** for every generated floor, start to stairs is reachable (the same check MoonMod uses
  to rebuild bad floors). This runs on pack layouts and room templates too.
- **Validator:** room templates have valid part letters, a door on an edge, no doors into walls. Tilesets name parts
  that exist.
- **Headless:** enter a floor with a pack tileset and room template (`--jump dungeon:<n>`), and keep the picture as a
  `tools/harness` scene. Noktus has no switch to fix a floor's seed yet, so this needs one.
- **No-change check:** `tools/harness/run.sh` with no packs shows no difference after each step.

## Effort and risks

- **Effort:** step 1 takes 3 to 4 days. Step 2 is about a week. Step 3 is about a week. Step 4 takes 2 to 3 days.
  Step 5 takes 2 to 3 weeks (many tables are sized per dungeon, and the save has per-dungeon arrays). Step 6 is about a
  week.
- **Biggest risk:** new dungeons touch the save format. They should use the side storage idea from
  [06](06-object-data.md), or a versioned save extension, rather than growing retail's arrays in place. Noktus already
  keeps custom weapons and attachments in `chronicle.dat` chunks beside `save.dat` (docs/ITEM_FRAMEWORK.md, "Saves").

## Works with

- [05](05-monsters-and-ai.md): monsters on new floors.
- [12](12-new-assets.md): new tileset models.
- [16](16-asset-tools.md): a floor painter and tileset viewer.
- [03](03-conditions.md): conditions on entrances and room chances.

## Open questions

- Should the floor scripts (`.stb`) be decompiled into data at last, or only bypassed when a document exists?
- Back floors: a floor document could give the back side its own layout and tileset. Is that wanted at first?
