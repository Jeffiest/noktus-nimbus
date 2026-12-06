# 04. Tags: groups any pack can add to

## The gap

Lots of rules are about groups: "any fishing rod", "any gem", "any undead monster", "the Shipwreck's floors". In Noktus,
item groups are Traits defined in C++, given by fields and raw flag bits like an item's `kind_flags`. A pack can put its
item in some of them, but it can't make a new group at all.

## How other games do it

- **Minecraft tags:** a file per group, `data/<namespace>/tags/items/<name>.json`, holds `"values": [...]` and
  `"replace": false`.
  - Every pack's file for the same tag is merged, so many mods can add to one group.
  - Tags can include other tags (`#minecraft:logs`).
  - Recipes, loot, advancements and game code all ask "is this in the tag?".
- **Forge and Fabric common tags** (`c:ingots`) let unrelated mods agree on groups without depending on each other.

The lesson: groups as data, merged across packs and used by name everywhere.

## What exists today

- **Noktus's item Traits** are code: `Consumable`, `Throwable`, `QuickSlot`, `Attachment`, `Weapon`, `Bait`, `Rod`,
  `Fish`, `Sellable`, `KeyItem`/`QuestItem` and `DungeonKey` (docs/ITEM_FRAMEWORK.md, "Traits", as of 2026-12-06).
  Code asks `item::Def::Has<T>()` and `item::With<T>()`. Quests ask `has_item_with`, which takes six of them by name:
  `fish`, `bait`, `rod`, `key_item`, `quest_item`, `dungeon_key`.
- **Pack items get traits from fields, some of them raw.** A custom item's `rod` object makes it a `Rod` and its `bait`
  object `Bait`; `sort_key` gives `Fish`, `KeyItem` and `QuestItem`, and `stack_kind` `QuickSlot`. `Consumable` and
  `Throwable` still come from raw `kind_flags` bits, and `chronicle:baron_rod` still copies the retail rod's
  `kind_flags` (24).
- **Weapons have named sets of their own.** A custom weapon lists abilities by name (`money_up`, `drain` and the rest)
  and special behaviours as `traits` (`gun`, `needs_element`, `last_form` and others), and weapons and attachments
  name monster families (`dragon`, `undead` ...) for their effectiveness (docs/ITEM_FRAMEWORK.md, 2026-12-05). These are
  fixed lists in code too: a pack sets them per weapon, but can't add a new one or ask "every gun" as a group.
- **MoonMod** has no tags.

## Proposal

A `tag` document, merged across packs in load order:

```json
{
  "schema_version": 1,
  "kind": "tag",
  "id": "vanilla:fishing_rods",
  "of": "item",
  "replace": false,
  "values": ["vanilla:fishing_rod", "chronicle:sea_rod", "chronicle:baron_rod", "#mymod:magic_rods"],
  "optional": ["othermod:bamboo_rod"]
}
```

- **`of`** says what the tag groups: `item`, `weapon`, `monster`, `character`, `dungeon`, `floor`, `georama_part`,
  `fish`.
- **`replace: true`** throws away what earlier packs put in the tag. It's rare and loud, and reported (see
  [09](09-mod-conflicts.md)).
- **Values** in `values` must exist, or the pack is refused with the bad id named.
- **Values** in `optional` are skipped quietly if missing, so packs can mention each other without depending on each
  other.
- **`#other:tag`** includes another tag. Loops are an error.

**Traits become tags.** The engine publishes each Trait as a read-only tag (`vanilla:trait/rod`,
`vanilla:trait/bait` and so on), seeded from the items that have it. Weapon abilities and weapon traits get the same
(`vanilla:ability/drain`, `vanilla:weapon_trait/gun`). Packs can read these from day one without anything in the
engine changing how traits work.

**Stage two:** engine rules ask tags instead of bits. `Rod` and `Bait` already come from a custom item's own `rod` and
`bait` fields, so stage two matters where traits still come from bits: "can this be thrown?" becomes "is it in
`vanilla:trait/throwable`?". A pack then adds to the group by adding to the tag, and `kind_flags` stays as the retail
default.

**Where tags get used:**

- loot entries (`"item": "#vanilla:gems"` picks one from the tag);
- conditions (`has_tag`, if [03](03-conditions.md) is built);
- quest steps (`has_item_with` could take a tag);
- shop stock;
- hook and event rules ([01](01-hook-points.md), [02](02-changeable-events.md)).

## How to build it

1. **Tag loader.** Merge in load order, apply `replace`, expand includes, detect loops and check ids. Make it a
   separate pass after every pack has loaded, so order inside a pack doesn't matter.
2. **Publish Traits as `vanilla:trait/*` tags.**
3. **`--dump-tags`**, which writes every final tag and the packs that added each value.
4. **Read tags** in the places listed above, one at a time.
5. **Stage two**, one Trait at a time: the engine asks the tag. `Consumable` and `Throwable` come first, since they're
   the ones still read from raw bits. Each switch is checked by the baseline staying the same.

## How to test it

- **Unit tests:** gtest for merge order, `replace`, includes, loops, missing and optional values.
- **Validator:** `validate.py --check-ids` learns `#tag` references and checks they resolve. New self-test cases cover
  each error.
- **Throw check:** a test pack makes an item throwable only through the tag (no `kind_flags`). A headless run throws
  it.
- **Fishing check:** `has_item_with` given `#vanilla:trait/rod` holds for Enhanced Fishing's rods as `"rod"` does today.
- **No-change check:** `tools/harness/run.sh` with no packs shows no difference after each stage-two switch.

## Effort and risks

- **Effort:** loading and reading tags takes 3 to 4 days. Stage two takes about a day per Trait.
- **Risk:** low for stage one. Stage two touches gameplay rules, which the baseline guards.

## Works with

- [03 conditions](03-conditions.md): `has_tag`.
- [05 monsters](05-monsters-and-ai.md): monster families as tags.
- [07 screens](07-ui-screens.md): a catalogue screen listing a tag.

## Open questions

- Should monster families (`attachment_kind` in the monster table, `MonsterFamily` in
  `port/include/game/monstorunit.hpp`) become tags, or stay a field? Weapons and attachments already name them in data
  (`families`).
- Should there be a shared `c:` namespace, as Forge and Fabric do, for groups no single pack owns?
