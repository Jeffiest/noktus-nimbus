# 05. Monsters and AI as content

## The gap

A mod can't add a monster, put it on a floor or give it behavior. Dungeon crawlers live on new monsters, and this is the
biggest single thing a Dark Cloud modder would ask for after items.

## How other games do it

- **RimWorld:** a creature is a `ThingDef` in XML that names its body, stats and a think tree. Think trees are behavior
  trees, also XML, built from nodes written in C#. Modders mostly reuse nodes in new arrangements.
- **Skyrim:** an actor in a plugin uses a race, and the race brings the skeleton, animations and combat style. AI
  packages are data with conditions.
- **Factorio:** unit prototypes copy an existing one with `table.deepcopy` and change fields. The AI itself is fixed.

The lesson: a monster is a row that names a behavior by id. Behaviors are code with parameters, and data picks and tunes
them.

## What exists today

- **MoonMod** can change an existing monster's model, stats and drops, but it has no `monsters.register`. MoonMod's
  Vigil mod needed enemy behavior, so it built its own "brains" in Lua, keyed by native model id. They cover 19 melee
  families, with motions and blow frames set by hand.
- **Noktus (checked 2026-12-06; docs/ENEMIES.md, unchanged since 2026-11-29):**
  - Monsters are the `MonstorTable` rows in C++ (167 rows, `port/src/game/monstorunit.cpp`), and each has a real
    ID: `vanilla:cave_bat`, its Demon Shaft copy `vanilla:cave_bat_enhanced`, each dungeon's mimics (`vanilla:mimic_divine_beast_cave`), a boss's parts
    (`vanilla:dark_genie_right_hand`). docs/ENEMIES.md lists them.
  - **Floor lists are data.** `gameplay/enemies/floors.json` (kind `enemy_floors`) lists, for every floor of every
    dungeon, front and back, the species it lays out, at most nine. A pack's `floors.patch.json` (kind
    `enemy_floors_patch`) replaces a floor's whole list. There are no weights in it: retail's per-floor numbers are
    left out because nothing reads them, and where a monster stands is still the dungeon's code. Story floors place
    monsters by their place in the list, so their lists keep length and order. `tools/datapacks` (a companion PR) has schemas and checks for both.
  - The Journal's Bestiary reads the same lists, so a pack's floors show there too. Its save chunk (`BSTY`) keeps a
    record for each monster table entry.
  - Behavior is the retail code ported per family.
  - Chest and clown loot is data (`dungeon_loot`). What a monster drops isn't in any document.
  - **Layer 1's pattern exists for weapons.** Custom weapons and attachments (2026-12-05, docs/ITEM_FRAMEWORK.md) are a
    vanilla `base` plus the fields a pack states, numbered from a range set aside for packs, saved in `save.dat` as
    their base with their ID in `chronicle.dat`, and played as the base while their pack is gone.

## Proposal

Three layers. Each is useful without the next.

**Layer 1: a new monster from an old one.** It copies a base row and changes fields, keeping the base's model, motions
and behavior.

```json
{
  "schema_version": 1,
  "kind": "monster",
  "id": "mymod:frost_dran",
  "base": "vanilla:dran",
  "hp": 900,
  "element_weights": { "fire": 150, "ice": 0, "thunder": 100, "wind": 100, "holy": 100 },
  "abs": 40,
  "money": 120,
  "drops": "mymod:frost_drops",
  "text": { "en_gb": { "name": "Frost Dran" } }
}
```

The engine gives it a number from a range set aside for packs. If the monster pool is too small, the pool gets bigger;
it isn't a reason to say no.

**Layer 2: placing monsters. Mostly built.** Noktus's `enemy_floors_patch` already places any species on any floor:

```json
{
  "schema_version": 2,
  "kind": "enemy_floors_patch",
  "dungeons": [
    { "dungeon": 1, "floors": { "4": ["vanilla:dran", "vanilla:werewolf", "mymod:frost_dran"] } }
  ]
}
```

What's left is small:

- **Pack species in the lists.** Once layer 1 exists, `mymod:frost_dran` resolves like a `vanilla:` ID. Today an ID
  no species has is reported and left out.
- **Adding without restating.** A patch replaces a floor's whole list, so two packs that each add one monster to the
  same floor collide. An `add` / `remove` form, applied in priority order, lets both land. Build-up links
  already work this way (`weapon_buildup_patch`: add, change or remove one link, the log naming whose it changed), so
  the form has a model to copy. This belongs with [09 mod conflicts](09-mod-conflicts.md)' list merge.
- **The nine-kind cap.** Nine large species can overrun the one arena the models share. The cap and the arena are
  raised in the engine, not kept as a rule for packs.

**Layer 3: behavior as data.** Each AI family the retail code has becomes a native "brain" with parameters. Vigil's
measured data is the model for what those parameters are.

```json
{
  "schema_version": 1,
  "kind": "brain",
  "id": "mymod:fast_chaser",
  "uses": "vanilla:melee_chaser",
  "params": {
    "sight": 12.0,
    "attack_range": 2.0,
    "attack_motion": 3,
    "blow_frames": [14, 16],
    "guard_frames": [0, 8],
    "cooldown_frames": 45,
    "move_speed": 1.3
  }
}
```

A monster names it with `"brain": "mymod:fast_chaser"`. A brain written in script comes later, through
[01 hook points](01-hook-points.md) (`vanilla:monster.think`), if that is built.

## How to build it

1. **Move `MonstorTable` into the vanilla datapack as JSON**, the way `weapons.json` is already a tracked data file. A
   test checks the loaded table equals the old C++ rows, field by field.
2. **Base-and-override loading** for `kind: monster`, plus number allocation from a pack range, as the `weapon` and
   `attachment` documents do it. A pack monster also needs a bestiary record.
3. **Raise the monster pool** if adding rows needs it.
4. **`enemy_floors_patch` takes pack species**, and gains `add` / `remove` (see layer 2). The rest of it is built.
5. **One AI family as a parameterized brain.** Start with the simplest melee chaser. Its default parameters must
   reproduce retail exactly.
6. **More families**, one at a time.

## How to test it

- **After step 1:** `tools/harness/run.sh` must show no difference, and a headless soak with a fixed floor seed must match the
  run before the change. A data move must change nothing. Noktus has no floor seed hook yet
  (proposed as `--map-seed`).
- **Gtest:** loaded table equals the old constexpr table; base-and-override; a pack species in a floor list; two
  packs' `add`s to one floor both land.
- **Spawn check:** a test pack adds `frost_dran` to one floor's list. A headless run with a fixed seed enters the
  floor, and the proposed `--dump-state` lists the spawns.
- **Behavior check:** for each brain, a headless fight against the default-parameter version compares the monster's
  position and attack frames with the retail family's over the same input script. They must be identical.

## Effort and risks

- **Effort:** steps 1 to 3 take 1 to 2 weeks; step 4 is now a few days, since the floor lists are already data. Each
  brain family takes 2 to 4 days.
- **Biggest risk:** step 5, untangling family code from retail without changing it. The identical-run check is the
  guard.
- **New models and animations** are a separate problem: see [10 authoring tools](10-authoring-tools.md). Layer 1 needs
  none. A pack can already replace a model with a glTF at its export path, drawn on the game's frames
  (docs/MODEL_FRAMEWORK.md, section 6, 2026-12-02); new bones and motions aren't taken yet. **To verify:** that
  section measures Toan only, not a monster's model.

## Works with

- [04 tags](04-tags.md): families as tags.
- [01 hook points](01-hook-points.md): script brains.
- [06 object data](06-object-data.md): per-monster state, like "enraged".

## Open questions

- Should Vigil's brain table be ported as-is, as a ready-made set of parameters?
- In co-op, how is a pack monster's number agreed between machines? The required-mods check covers the packs, but the
  numbers must also come out the same.
