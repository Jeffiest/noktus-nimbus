# 14. Town modding: Georama parts, villagers and new towns

## The gap

Georama is the other half of Dark Cloud, and packs can only retune it: what a part needs, which of the existing models it
uses, what Atla a floor gives, and the pictures it's painted with. A pack can't add a house with its own model, a new
villager, new building rules or a new town.

## How other games do it

- **Stardew Valley:** new buildings, NPCs (with schedules, dialogue and gift tastes) and whole new map areas are the
  most popular content mods. All of them are Content Patcher data plus Tiled maps.
- **Minecraft** structures and villages are data (jigsaw pools of templates), and new villager professions are data.
- **Cities: Skylines and The Sims** live on new buildable assets, each a model plus a small definition (footprint,
  cost, what it does).

The lesson: a buildable thing is a model plus a definition (footprint, requirements, what it gives). A person is a
model plus a home, a schedule, lines and requests.

## What exists today

**Noktus:**

- **Towns are disc files** under `gedit/<eNN>/`: `mapinfo.cfb`, the `scene.scn`, `mds.pak`, `img.pak` and part
  archives whose `.pts` files name the LOD, shadow and collision models.
- **Grid and parts:** a town has up to 4 areas of 16x16 cells, each cell with part, altitude and code. There are 24
  parts per town, plus 16 river and 6 road parts.
- **Data** (docs/GEORAMA.md, checked at a3ff3eae, 2026-12-06): `georama_parts` gives each town's 24 parts (`max`,
  `stackable`, `picture`, `name_message`, `kind`, up to 6 elements with requirements, up to 4 existing model names,
  the villager) and its element records. `georama_atla` gives each dungeon's Atla. Both are read at start-up, and can
  only retune or reassign what exists. A document that names something that doesn't exist is refused whole, and the
  compiled tables stay. `darkcloud --export-gameplay` writes both as a starting point.
- **Pictures:** a pack replaces a town's textures like any texture's, and the surface maps of its parts
  (docs/SURFACE_DETAIL.md covers towns, interiors and Georama parts). **To verify:** a pack model at a part's export
  path replacing that part's model, as for any model the game loads (docs/MODEL_FRAMEWORK.md, section 6).

**MoonMod:**

- **New parts:** `georama.register` adds up to 32 part variants per town, with their own scene model and their own
  footprint (1 to 32 cells).
- **Villagers:** up to 4 new villagers.
- **Towns:** a town camera, roads between towns, and copied fields (`locations.register`).
- **DC2:** `georama.rules_set` loosens the building rules (overlap, edges, river, ground, stock). It was built as the
  Free Build mod.

## Proposal

**1. New parts.**

```json
{
  "schema_version": 1,
  "kind": "georama_part",
  "id": "mymod:windmill",
  "town": "vanilla:norune",
  "name": "mymod.windmill.name",
  "picture": "mymod/icons/windmill.png",
  "model": { "lod": ["mymod:windmill", "mymod:windmill_lod1"], "shadow": "mymod:windmill_shadow", "collision": "mymod:windmill_col" },
  "footprint": { "size": [2, 2] },
  "max": 1,
  "elements": [
    { "id": "mymod:windmill.sails", "requires": { "has_item": "mymod:sail_cloth" } }
  ],
  "atla": [{ "dungeon": "vanilla:divine_beast_cave", "floor": 6 }],
  "gives": { "villager": "mymod:miller" }
}
```

- **Models:** they come from [12](12-new-assets.md)'s model ids if built, or from an existing part's models.
- **Limits:** the 24-part limit per town gets raised. A save keeps the part's id, so removing the pack later leaves an
  empty plot with a note, not a broken save.

**2. Building rules,** as MoonMod's DC2 Free Build mod showed people want:

```json
{
  "schema_version": 1,
  "kind": "georama_rules",
  "id": "mymod:free_build",
  "overlap": false,
  "ignore_requirements": false,
  "altitude_steps": true,
  "stock": "unlimited",
  "rotate": "any"
}
```

**3. Villagers.** A model, a home part, where they stand or walk and when, their lines (language keys) and their
requests. A request is a quest (Noktus reads `quest` documents, docs/QUEST_FRAMEWORK.md; its schema is
[`quest.schema.json`](../../tools/datapacks/schema/quest.schema.json), in a companion PR), so a villager's request
uses the quest framework as is.

```json
{
  "schema_version": 1,
  "kind": "villager",
  "id": "mymod:miller",
  "model": "vanilla:villager_e01_03",
  "home": "mymod:windmill",
  "places": [{ "part": "mymod:windmill", "spot": "door", "time": "day" }],
  "talk": ["mymod.miller.hello", "mymod.miller.weather"],
  "requests": ["mymod:miller_wants_a_mill"]
}
```

**4. New towns.** Areas and their grid size, the ground model, the river and road parts, the part list, the music, and
the way in from the world map.

This is the biggest step. It needs a ground model from [12](12-new-assets.md), and the save's per-town arrays to grow.
That should go through a versioned extension, not by changing retail's layout.

## How to build it

1. **Raise the part limit**, and let `georama_parts` add parts with ids beyond the 24 (still using existing models).
   Saves record ids for added parts.
2. **Models for new parts** from packs: the LOD, shadow and collision set, loaded the way `.pts` files are today.
3. **`georama_rules`.**
4. **Villagers.** Start with a standing villager with lines, then places by time, then requests through quests.
5. **New towns.**

## How to test it

- **Save round trip:** place a pack part, save, load, check it's there. Remove the pack, load, check for an empty plot
  and the note, not a crash.
- **Validator:** footprints fit a 16x16 area, elements' `requires` use the condition vocabulary, villagers' `home`
  exists, and language keys exist.
- **Headless:** `--jump edit:<map>` starts the game in a town, `--input` drives the pad from a script and
  `--screenshot` keeps the last picture (docs/PC.md). A run opens the Georama, places a pack part and keeps the
  picture as a `tools/harness` scene.
- **No-change check:** `tools/harness/run.sh` with no packs shows no difference.

## Effort and risks

- **Effort:** step 1 takes about a week. Step 2 is about a week. Step 3 takes 2 to 3 days. Step 4 takes 1 to 2 weeks.
  Step 5 takes 2 to 3 weeks.
- **Risk:** the save. Each step above stores ids, not raw slots, so packs can come and go.

## Works with

- [12](12-new-assets.md): part and villager models.
- [03](03-conditions.md): conditions on parts and rules.
- [06](06-object-data.md): data on a placed part.
- [16](16-asset-tools.md): a town editor.

## Open questions

- How free should rules be by default? Retail's rules are part of the puzzle, so loosening them should probably stay a
  pack's choice.
- Villager schedules: does Dark Cloud need time-of-day walking at first, or is "stands here" enough?
