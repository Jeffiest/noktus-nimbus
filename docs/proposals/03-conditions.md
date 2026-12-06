# 03. Conditions everywhere: JSON that applies only when something is true

## The gap

In Noktus's datapacks, only quests can say "when". A patch to an item, a loot table or a price applies always, or not at
all. A modder who wants "this chest has better loot after the second boss" or "this change only if another pack is
loaded" has no way to say it in data.

## How other games do it

- **Stardew Valley's Content Patcher** gives every patch a `When` block: season, day, weather, a flag, a mod being
  installed, a config option, and more. It's the main reason so many Stardew mods need no code at all.
- **Minecraft** gives loot tables, advancements and recipes a shared predicate vocabulary.
- **Minecraft overlays** (1.20.2 and later) apply whole folders of a pack only for some game versions.

The lesson: one condition language for every data file, so a modder learns it once.

## What exists today

- **Noktus quests have a full condition vocabulary:** `at_stage(s)`, `has_item`, `has_item_with`, `has_money`,
  `floor_reached`, `dungeon_started`, `game_flag`, `game_number_at_least`, `map_flag`, `part_placed`, `part_complete`,
  `event_done`, `request_met`, `villager_home`, `party_member`, `var_at_least` and `caught_a_fish`, combined with
  `all`, `any` and `not` (docs/QUEST_FRAMEWORK.md, section 3, as of 2026-12-06). Enhanced Fishing's
  `gameplay/quests/rutys_rods.json` uses it. Quest steps can also branch with `if`.
- **Patches are unconditional.** Patch rows (`items_patch`, `prices_patch`, `dungeon_loot_patch`,
  `enemy_floors_patch`, `weapon_buildup_patch` and the rest) always apply. Packs are read once at start-up, and
  changing them takes a restart.
- **A few fixed checks live in single fields.** A build-up link's `needs` is a check on the held weapon, and a custom
  weapon's `sealed_until_flag` trait waits on a game flag (docs/ITEM_FRAMEWORK.md). Each is its own field with its own
  meaning, not a shared vocabulary.

## Proposal

Take the quest evaluator out into a shared module and allow an optional `when` in three places:

1. **On a whole document.**

   ```json
   {
     "schema_version": 2,
     "kind": "dungeon_loot_patch",
     "when": { "event_done": "vanilla:boss_2_defeated" },
     "...": "rows as today"
   }
   ```

2. **On one patch row.**

   ```json
   {
     "schema_version": 2,
     "kind": "items_patch",
     "items": [
       { "item_no": 177, "stack_kind": 0, "when": { "pack_loaded": "enhanced_fishing" } }
     ]
   }
   ```

3. **On one entry in a list** (a loot entry, a shop line, a fish in a place).

**New conditions** that quests don't need but other files do:

| Condition | True when |
|---|---|
| `pack_loaded` | a datapack is in the load order |
| `config` | a pack's own option has a value (`{"pack": "qol", "option": "x", "is": true}`) |
| `in_dungeon` | the current dungeon is one of these |
| `floor_between` | the current floor is in a range |
| `party_size_at_least` | this many characters have joined |
| `has_tag` | an item, weapon or monster has a tag (only if [04](04-tags.md) is built) |

**When is a condition checked?** This is the main design point, because today datapacks load once and need a restart.

- **Static conditions** (`pack_loaded`, `config`) are checked at load. They work on every document and field.
- **Dynamic conditions** (all the game-state ones) are checked when the game reads the data. That only makes sense
  where the game reads it at use time: a loot roll, a shop's stock, a price, a fishing bite.
- **The validator** knows which fields are read only at load, such as an item's model, and refuses a dynamic condition
  on them with a clear message instead of silently never applying it.

## How to build it

1. **Extract the evaluator** from the quest code (`port/src/quest/`) into `dc::cond`. This changes no behavior, and
   the quest tests prove it.
2. **One shared condition schema** in `tools/datapacks/schema/`, used by `quest.schema.json` and every other schema
   through `$ref`.
3. **Static conditions** on documents and patch rows, checked in the datapack loader.
4. **Audit each document kind.** Note which fields are read at load and which at use. For items, docs/ITEM_FRAMEWORK.md
   ("What a change reaches") already says it: properties and prices are read when needed, a weapon's stats are copied
   when it's obtained. Write it into the schemas (`"x-read": "load"` or `"use"`) so the validator can check it.
5. **Dynamic conditions** on the use-time kinds: dungeon loot, prices, fishing places, and shop stock once it is data
   (retail's shops aren't yet; a quest's own shop is).
6. **`--explain-conditions`**, a log option that says which `when` blocks passed or failed and why.

## How to test it

- **Unit tests:** gtest for the evaluator, with every condition true and false and nested `all`, `any` and `not`.
- **Validator:** new cases in `validate.py --self-test`: a good `when` in each place, an unknown condition, and a
  dynamic condition on a load-time field.
- **Headless run:** a test pack conditions a loot entry on `floor_between`. With a fixed floor seed and the proposed
  `--dump-state` hook, the chest rolls on floors inside and outside the range. Noktus has neither yet
  (proposed as `--map-seed` and `--dump-state`).
- **No-change check:** `tools/harness/run.sh` with no packs shows no difference after the evaluator move.

## Effort and risks

- **Effort:** about a week. Most of it is the per-kind audit in step 4.
- **Risk:** small. The evaluator already exists and is used by quests.

## Works with

- [04 tags](04-tags.md), for `has_tag`.
- [01](01-hook-points.md) and [02](02-changeable-events.md), for conditions in data-only hook and event rules.
- [09](09-mod-conflicts.md), which makes `pack_loaded` meaningful by giving packs ids.

## Open questions

- Should a document whose `when` turns false mid-game un-apply? A loot table would. An item's price is read at the shop,
  so it would too. Anything read at load would not, which is why the validator refuses dynamic conditions there.
- Should packs get a `config` file of their own options, with a menu to change them? See [07](07-ui-screens.md).
