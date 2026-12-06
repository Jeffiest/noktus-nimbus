# Item Framework

Dark Cloud's item data is compiled into the game. The port turns its item tables into JSON
documents, lets datapacks replace them, and registers every item with the traits that say what it
can do, so other code asks the registry rather than keeping its own item tables.

With no datapacks the game behaves exactly as retail, and saves are retail's.

## Items and IDs

An item has a string ID and the number retail's code and saves know it by. IDs are
`namespace:name`, each part lower-case letters, digits and underscores. Retail's items are
`vanilla:` and their enumerator in `port/include/game/itemdata.hpp` without `ITEM_`, in lower case:
`ITEM_BREAD` is `vanilla:bread`, `ITEM_WEAPON_DAGGER` is `vanilla:weapon_dagger`, `ITEM_ATTACH_FIRE`
is `vanilla:attach_fire`. A number with no enumerator is `vanilla:item_<number>`.

`scripts/port/item_ids.py` writes `port/src/item/item_ids.inc` from the header; run it after
changing `enum Item`. CI runs it with `--check`.

## Traits

`item::Def` (`port/src/item/framework.hpp`) is an item's ID, number and traits. Code asks whether an
item has the trait it cares about (`def->Has<item::Bait>()`, `def->Get<item::Sellable>()`), and
`item::With<T>()` lists every item with a trait.

| Trait | Says | Vanilla items get it from |
|---|---|---|
| `Consumable` | heals HP, restores water, grants a status; its volume | `ITEM_DATA::use_flags`, `kind_flags`, `vol` |
| `Throwable` | can be thrown | `ITEMKINDF_THROWABLE` |
| `QuickSlot` | may go in a quick-use slot, stacking or not | `ITEM_DATA::stack_kind` |
| `Attachment` | stats, elements, monster effectiveness | `AttachList` |
| `Weapon` | owner, base stats, durability, holes | `WeaponList` |
| `Bait` | how far fish notice it, whether it is a lure, what species that don't name it think of it | `esa_info` (eaten, liked by none but those that name it) |
| `Rod` | a fishing rod's five stats, which Enhanced fishing reads (docs/FISHING_FRAMEWORK.md, "Rods") | the Fishing Rod, with the stats that change nothing |
| `Fish` | a fish kept as an item | `ITEM_SORT_FISH` |
| `Sellable` | buy and sell price | `PriceList` |
| `KeyItem`, `QuestItem` | a story item, a dungeon's quest item | `ITEM_SORT_KEY_ITEM`, `ITEM_SORT_QUEST` |
| `DungeonKey` | what it opens in which dungeon: a floor's locked room doors, a floor's exit or a back floor's entrance (docs/DUNGEON.md) | `dungeon_keys.json`, below; retail's dungeon scripts as compiled |

The registry refuses an invalid ID, an ID or number registered twice, and a `Weapon` that is also
`Consumable` or an `Attachment`.

## Documents

Each table is one document under `gameplay/items/`:

| Path | `kind` | Rows (key) | Table |
|---|---|---|---|
| `item_common.json` | `item_common` | `records` | `ComItemInfo`, with each item's `model` from `ITEM_NAME_TBL_NEW` |
| `items.json` | `items` | `items` | `ITEM_LIST` |
| `attachments.json` | `attachments` | `attachments` | `AttachList` |
| `weapons.json` | `weapons` | `weapons` | `WeaponList` |
| `bait.json` | `bait` | `bait` | `esa_info` |
| `prices.json` | `prices` | `prices` | `PriceList` |
| `dungeon_keys.json` | `dungeon_keys` | `dungeons` (`dungeon`) | the items each dungeon's scripts take, as `DungeonKey` traits |

```json
{
  "schema_version": 2,
  "kind": "items",
  "items": [
    { "item_no": 199, "sort_key": 6, "unk_02": 0, "use_flags": 0, "kind_flags": 0, "vol": 1,
      "vol_range": 0, "unk_0E": 0, "stack_kind": 2 }
  ]
}
```

`dungeon_keys.json` is not one of retail's tables: each row is a dungeon (0 to 6, as `selectMapNo`
numbers them) with the item IDs that open its floors' locked doors (`locked_door`), its floors' exits
(`floor_exit`) and its back floor's entrance (`back_floor`); an item is listed once in the whole
document, and an ID no loaded item has is reported and left out. The rest of this section is about the
retail tables.

Rows are keyed by `item_no` and hold their table's fields under retail's names. A document must
hold every row of its table and every field of each row. `model` is the name of the item's model
files (lower-case letters, digits and underscores), or `null` for none.

The vanilla documents are tracked in `port/gameplay/items/`, as Dark Cloud 2's gameplay documents
are. The build copies them to `assets/gameplay` beside the game, and the launcher's setup
(`noktus-convert gameplay`) writes them into the data under `gameplay/`. They hold the tables as compiled
(`ItemDocuments.TheTrackedDocumentsHoldTheCompiledTables`).

`darkcloud --export-gameplay <directory>` writes the documents as compiled (the fishing ones too,
docs/FISHING_FRAMEWORK.md, the quality-of-life switches, docs/QOL.md, and the Georama's,
docs/GEORAMA.md), so changing one item means copying its table's document into a pack and editing a
line.

What a change reaches:

- Item properties, attachment stats, icons, names, models, prices and bait radii are read from the
  tables whenever they are needed, so a change takes effect at once.
- A weapon's stats are copied into the weapon when it is obtained, so a change reaches weapons
  obtained after it, not those a save already holds.
- An item's `kind` and `index` and a weapon's `owner` and `hole_num` decide where a save's copies
  sit; a document that changes them is refused. A bait's item is fixed too.

## Datapacks

A datapack is a folder in `datapacks/` beside the data folder, holding files at the paths they
replace. The game also ships packs of its own, in `assets/datapacks/` beside the executable; a listed
pack the player's `datapacks/` lacks is taken from there, and a player's copy wins over the game's.
`datapacks/datapacks.json` lists the active packs, later ones winning:

```json
{ "schema_version": 1, "load_order": ["lures", "bakery"] }
```

A pack holding `gameplay/items/prices.json` replaces the whole price table. A pack that changes a
few items instead holds a patch beside it, `prices.patch.json` (kind `prices_patch`): the rows it
changes, each with its `item_no` and only the fields it changes.

```json
{
  "schema_version": 2,
  "kind": "items_patch",
  "items": [ { "item_no": 177, "stack_kind": 0 } ]
}
```

Every table takes one (`item_common`, `items`, `attachments`, `weapons`, `bait`, `prices`; an
`item_common` row may name a `model`). Each pack's patch is applied, the lowest priority's first, over
the table as the full documents left it, so patches of different items combine and a later pack's
field wins. A patch is checked whole as a full document is: a field retail cannot hold, a fixed field,
an item the table does not hold or one listed twice refuses that pack's patch, reported, and the
others still apply. Packs are read at start-up, so changing them takes a restart.

A document is tried from the highest-priority pack down, then the data's own. The first whose
`schema_version` is 2, whose `kind` matches and whose values fit retail's fields is used; one that
fails prints `config: <path>: <reason>` and the next is tried, down to the compiled table, which
data set up without the documents (before them) uses. The items load once the game has indexed its data. A field the port does
not read is reported and ignored. A bad `datapacks.json` disables every pack; a listed pack that is
missing, or is a ZIP, is skipped.

## Build-up

Which weapons a weapon builds up into is a chart of **links** (`port/src/item/buildup.hpp`), each `from` a weapon `into`
another with what the held weapon `needs`. Vanilla's links are the weapon table's build-up masks as the documents leave
them (`buildup_mask0`, `buildup_mask1`: each bit a place in the owner's run, in retail's order), Mardan Eins and Twei's
needing the Mardan Garayan caught, as retail's rule does, and nothing else. Packs then add, change and remove links with
`gameplay/items/buildup.patch.json`, the lowest priority's first, so packs that add weapons building from, or into, the
same weapon all keep theirs:

```json
{
  "schema_version": 2,
  "kind": "weapon_buildup_patch",
  "links": [
    { "from": "vanilla:weapon_dagger", "into": "vanilla:weapon_crysknife", "needs": { "attack": 30, "ice": 15 } },
    { "from": "vanilla:weapon_baselard", "into": "vanilla:weapon_shamshir", "remove": true }
  ]
}
```

- **Needs:** `attack`, `magic`, the elements (`fire`, `ice`, `thunder`, `wind`, `holy`), the monster families
  (`dragon`, `undead`, `marine`, `rock`, `plant`, `beast`, `sky`, `metal`, `mimic`, `mage`) and `mardan_caught`, the
  Mardan Garayan caught (retail's count, which it clears when Mardan Eins or Twei builds up; a pack's link from any
  other weapon reads the same count and leaves it). A value
  is the least the held weapon must have, a negative one the most of its size, as retail's are; attack and magic take
  -32767 to 32767, the elements and families -127 to 127, compared as retail compares them. A need left out is the
  target's own value, as retail's build-up asks, unless the link says `"unstated": "none"`, when only the stated ones
  count.
- **A link is known by its two weapons.** A new one is added after the ones before it; one that exists changes only the
  needs a pack names, the later pack's winning; `remove` takes one away, and a later pack stating it again brings it
  back at its place with only what that pack says. Each time a pack changes or removes a link another set, the log says
  so once, naming both.
- **Any number of targets:** the build-up list shows five at a time and scrolls past them; vanilla's weapons have three
  at most.
- **Left out and reported, the rest kept:** a link naming a weapon no loaded pack has, another character's weapon, a
  weapon into itself, a broken weapon building up, or a broken or starting weapon as a target; and a link that would
  let a weapon build back into itself through any chain (the earlier links stand, so vanilla's always do). A patch that
  can't be read (a link listed twice, a need out of range, a removed link with needs) is refused whole.
- Saves hold no chart: a weapon's targets are worked out when the menu asks, so changing packs changes what a held
  weapon can become next and nothing it already is.

## Custom items

A pack adds a bag item with a document of its own, `gameplay/items/custom/<namespace>.<name>.json`
(the data may hold some too, read under the packs):

```json
{
  "schema_version": 2,
  "kind": "item",
  "id": "chronicle:test_rod",
  "sort_key": 6,
  "stack_kind": 2,
  "buy_price": 900,
  "sell_price": 450,
  "icon": 56,
  "model": "turisao",
  "text": {
    "en_gb": { "name": "Test Rod", "description": "A rod from a test pack." },
    "fr_fr": { "name": "Canne d'essai", "description": "Une canne d'un pack d'essai." }
  }
}
```

The file's name must be the ID with `.` for `:`, and `vanilla:` is retail's. The fields are
`ITEM_LIST`'s and `PriceList`'s under retail's names, 0 where left out; `icon`, a retail icon number or a picture
(below);
`model`, a model in `dun/item/main_data`; `text`, the name and description by language file, falling
back to English and then to the first given; and an optional `bait` with its `radius`, `lure` (true for
one that comes back to the bag after a catch rather than being eaten, and is never lost; false if left
out) and `default_affinity` (the liking of a species that doesn't name it, 0 if left out;
docs/FISHING_FRAMEWORK.md); and an optional `rod` with any of its stats, `heft`, `control`, `spring`,
`balance` and `lure` (0 to 100, retail's rod's where left out; docs/FISHING_FRAMEWORK.md, "Rods"). A
document
that cannot be read is left out with a `config:` line saying why, and a field one holds that this
version does not read is named in another.

Custom items get numbers from `0x800` in ID order, past the system messages' ids, since the game
looks an item's name up at its number + 100 and its description at its number + 500. Retail's
lookups answer them: `GetCommonItemInfo` and `GetItemData` return the document's rows, prices,
models and icons come from the document, and a name or description the message files lack is the
document's text in the current language (`item::CustomMessage`); the disc's own messages always win.
Retail tells kinds apart by number ranges and takes anything from 257 up for a weapon, so the places
that would take a custom item for one ask `item::KindOf` instead (None, Attachment, Item or Weapon),
and custom items are bag items wherever they go: the bag, quick slots, storage and shops.
`--give` takes custom IDs (`--give chronicle:test_rod`).

## Custom weapons

A pack adds a weapon with a document of its own, `gameplay/items/weapons/<namespace>.<name>.json`:

```json
{
  "schema_version": 2,
  "kind": "weapon",
  "id": "blades:frost_dagger",
  "base": "vanilla:weapon_dagger",
  "stats": { "attack": 40, "speed": 60 },
  "max": { "attack": 90, "magic": 60 },
  "holes": [1, 1, 1, 1, 2],
  "elements": { "ice": 25 },
  "families": { "marine": 12 },
  "exp": { "base": 30, "per_level": 2 },
  "builds_from": [ { "weapon": "vanilla:weapon_shamshir", "needs": { "attack": 30 } } ],
  "builds_into": [ { "weapon": "vanilla:weapon_dusack" } ],
  "text": { "en_gb": { "name": "Frost Dagger", "description": "Cold to the touch." } }
}
```

- **The base**, a vanilla weapon (not a broken one), is the custom weapon in all it doesn't state: its owner, model and
  motions, its icon and price, its special behaviour flags, and every stat left out. `stats` takes `attack`,
  `endurance`, `speed`, `magic` and `durability` (0 to 999), `max` its `attack` and `magic` ceilings, `holes` each
  hole's kind in order (1 or 2, up to six; the base's holes where left out), `elements` and `families` by name as
  build-up's needs are (0 to 127), `exp` its `base` and `per_level`. `text` is as a custom item's. The file's name is
  the ID with `.` for `:`; an ID a custom item already has is left out. A document that cannot be read is left out
  with a `config:` line, a field this version does not read named in another.
- **Numbers** come from the custom items' range, in ID order with them, and retail's lookups answer them:
  `GetCommonItemInfo` (a weapon, the base's icon), `GetWeaponData` (its own row), the name and description from the
  document (`item::CustomMessage`), `item::KindOf` a weapon. `item::WeaponOwner` and `item::WeaponModelIndex` answer the
  base's, and `item::WeaponBase` gives the base where the game picks something by a weapon's number (a dropped
  weapon's model, an event's item, Xiao's shots, Osmond's guns).
- **Build-up:** `builds_from` and `builds_into` are links as build-up's are (`weapon` names the other end), taken after
  vanilla's and before the packs' patches, which may change or remove them. A custom weapon may be a target whatever
  its base, which may be a starting weapon.
- **Saves:** `save.dat` holds a custom weapon as its base, with its own level, stats and attachments, so retail and a
  save without the pack read a real weapon; `chronicle.dat`'s `WEAP` chunk says which of a character's slots and
  storage's were custom, and loading gives them their numbers back. A weapon whose pack is gone plays as its base, under
  the base's name, until the pack returns, and is saved under its own ID meanwhile; the save's board marks such a save.
- `--give` takes a custom weapon's ID (`--give blades:frost_dagger`).
- A save's custom weapon comes back only into a slot of its character's: one whose pack has since given it another
  character's base stays its old base, reported, and is saved as that base from then on.
- **Abilities:** `abilities` lists its own by name, in place of its base's (`[]` for none): `money_up`, `money_down`,
  `quench`, `thirst`, `poison`, `stop`, `steal`, `fragile`, `durable`, `drain`, `heal`, `critical`, `abs_up`
  (`item::kWeaponAbilities`, `WeaponFlag`). An opposed pair (money up and down, quench and thirst, fragile and durable,
  drain and heal) is refused, as the game would cancel it. Abilities are what move between weapons: a synthesis sphere
  carries them, and a weapon levelled with spheres keeps theirs, as in retail.
- **Traits** (below): its base's, with what its `traits` object states over them.
- Town scripts asking which weapon a character holds see a custom weapon's base.
- `icon`: a picture of its own (below), in place of its base's; `model`: a model of its own (below).
- A character's broken and starting weapons keep their rules by their place in the character's weapons (no wear when
  broken, repairs, the stamina trap, what can't be sold or scrapped); a custom weapon is never either.

## Weapon traits

A weapon's special behaviours are traits of its kind (`item::WeaponTraits`, `item::TraitsOf`), never carried to another
weapon by a sphere or anything else (abilities are what transfer). Vanilla weapons have retail's, which the game used to
ask for by number; a custom weapon has its base's, and its document's `traits` may change any of them:

```json
"traits": { "gun": { "fire": "charged", "effect": 1 }, "needs_element": true, "talks": false,
            "unique": { "instead": "vanilla:weapon_bone_slingshot" }, "last_stand": true,
            "sealed_until_flag": null, "clears_mardan_count": false, "last_form": true }
```

| Trait | Retail's | What it does |
|---|---|---|
| `gun` | Osmond's guns (Jackal, Blessing Gun, Skunk, G Crusher, Hexa Blaster, Star Breaker, Supernova, Snail; others held, effect 0) | `fire`: `held` (auto-fire), `charged` (a full gauge, emptied) or `alternate` (the other action); `effect`: which of six shot effects, 0 to 5 |
| `needs_element` | every Ruby weapon; Blessing Gun, Skunk, Hexa Blaster, Supernova | always has an element: the menus refuse none |
| `talks` | Steve, Super Steve | now and then says something while locked on to a named monster |
| `unique` | Steve (instead: Bone Slingshot) | a chest gives `instead` (a vanilla weapon of the same character's, not a broken one) in its place when one is already owned; `null` for none |
| `last_stand` | Lamb's Sword | attack, magic and their ceilings 1.5 times at a fifth of its durability or less, said once as it crosses; a model with a worn form (the Lamb's Sword's) shows it then, and its whole one otherwise |
| `sealed_until_flag` | Serpent Sword (game flag 0x30) | until the flag is set: no wear, no kill experience, and it can't be levelled with powder, scrapped, thrown away, charged or sold; `null` for none |
| `clears_mardan_count` | Mardan Eins and Twei | building up from it resets the Mardan Garayan caught |
| `last_form` | the 14 last weapons | building up into it plays the final fanfare |

A trait the document leaves out is the base's; one it doesn't know is reported. Retail's quirk stays: Thirst both doubles
water drain and gives 10 water on a kill.

## Custom attachments

A pack adds an attachment with a document of its own, `gameplay/items/attachments/<namespace>.<name>.json`:

```json
{
  "schema_version": 2,
  "kind": "attachment",
  "id": "gems:ice_shard",
  "base": "vanilla:attach_ice",
  "stats": { "attack": 2 },
  "elements": { "ice": 6 },
  "families": { "marine": 4 },
  "roll": "speed",
  "abilities": ["durable"],
  "text": { "en_gb": { "name": "Ice Shard", "description": "Cold, and it keeps\na blade whole." } }
}
```

- **The base**, a vanilla attachment (not the synthesis sphere, whose values come from a weapon), is the custom one in all
  it doesn't state: its sort kind (element, stat, gem or slayer), icon, price and pickup model, and every value left out.
  `stats` takes `attack`, `endurance`, `speed`, `magic` (0 to 999), `elements` and `families` by name (0 to 99), `text` as
  a custom item's (a description breaks its lines with `\n`, as the game's do). The file's name is the ID with `.` for
  `:`; an ID a custom item or weapon already has is left out.
- **`roll`:** the stat (`attack`, `endurance`, `speed` or `magic`) a value of 1 to 3 is rolled into when it is obtained, as
  retail's stat attachments' are (by where it came from: a floor, a chest, a shop, a script); a stat attachment's base
  rolls into its own stat unless `roll` is `null`. The value shows over its icon and in its help text (`item::AttachmentRoll`);
  as on retail's, the rolled stat has no other value: `stats` giving it one is refused, and a base's own value in it (a
  gem's) is left out.
- **`abilities`** by name, as a weapon's: they count while it is attached and stay with the weapon at its level-up, as a
  synthesis sphere's do (`AttachmentAbilities`). Opposed pairs are refused.
- **Numbers** come from the custom range with the items and weapons; `GetCommonItemInfo` (an attachment, the base's icon),
  `GetAttachData` (its own row, numbered as itself), `item::KindOf` an attachment, its sort kind its base's
  (`GetAttachKind`), storage finds it, and its pickup message is an attachment's.
- **Getting them:** dungeon loot and fishing prizes name items by ID, so they take custom attachments as they are;
  quest documents' `give_item` gives attachments too; shops wait for the shop stock documents.
- **Saves:** `save.dat` holds a custom attachment as its base, with its own values in its copy, wherever it lies (carried,
  in storage, in a hole of a character's or a stored weapon); `chronicle.dat`'s `WATT` chunk says which were custom, and
  loading gives them their numbers back. A synthesis sphere made from a custom weapon is held in `save.dat` as made from
  that weapon's base, and the chunk gives it back too. Without its pack an attachment plays as its base under the base's
  name (wherever the game names it, by its row or its number: `item::OrphanBaseMessage`), with its own values, and is saved
  under its own ID until the pack returns. Orphan weapons are named the same way.
- `icon`: a picture of its own (below), in place of its base's; `model`: a model of its own in a chest (below).

## Custom models

A custom weapon or attachment may have a model of its own, a pack's glTF (`.glb` or `.gltf`, from the data's root), drawn on
its base's model's frames, which the game still loads underneath (docs/MODEL_FRAMEWORK.md, section 6): `"model":
"models/frost_dagger.glb"` for every place it is seen, or one a place, `{"held": ..., "menu": ..., "pickup": ...}` (a weapon
in hand, in the weapon menus, in a chest; an attachment only `pickup`), a place left out keeping its base's model. Export the
base's model (export-model), keep its node names, and change the mesh.

- The game asks for it as it loads the base's model there (`item::PackModelOf`, `data::pack_models::ItemModel`), the very
  file the document names; its checks are a pack model's, and every mesh must sit on one of that model's frames. One that
  fails leaves the base's game model there (not another pack's replacement of it), said once.
- **One file or one a place:** a weapon's chest model (`dun/item/main_wep`) has other frames than its hand's for 37 of the
  PAL disc's 107 weapons, so for those bases one file can't fit both: export both and give `pickup` its own.
- **Gameplay points:** its nodes named `dcol...` (a weapon's hit line and swing trail) and `eff30` (where shots leave) place
  the base's frames of those names, under the same parent, so a longer or shorter blade hits and trails along its own
  length (owner, 2026-12-05); a node under the converter's `<frame>.rotation` helper has the helper's transform composed in.
  They are placed as the model loads, so a point a weapon's motion keys would be moved back by it. Collision boxes and
  culling stay the base's.
- The weapon menu loads one model a place in the character's run and custom model, so two weapons share it only when both
  match. An orphan shows its base's model.
- Not yet seen in the game: a custom model in a chest (no chest held a custom weapon in the checks); in hand and in the
  weapon menu, checked.

## Icon pictures

A custom item's, weapon's or attachment's `icon` may be a picture in its pack, `"icon": "icons/frost_dagger.png"`: a path the
packs hold (the highest-priority pack's file, as for every pack file; a document in the data folder can't name one), PNG or
KTX2, square, 32 pixels (the game's cell) or 64, 128 or 256 (two to eight times the detail; Options, Display, Pack Textures
at Game Size brings it down). It is drawn wherever the game draws an icon (`RetCTex`: the bag, boards, storage, shops, the
weapon menus, the save screen) and copied into the dungeon's HUD as a cell is (`CopyCustomIcon`), where data set up without
baked textures gets the base's cell instead. A picture that can't be read is said once; a weapon or attachment then shows its
base's cell, a bag item none. Pack Textures at Game Size applies to a picture from the next start. An orphan shows its
base's.

## Copies

An item whose document declares `state`, names to the numbers a new copy starts with, keeps state of
its own in each copy, with `state_version` (the version of its keys) beside it:

```json
"state": { "size": 31.5 },
"state_version": 1
```

Such a copy travels through retail's code under a handle, a number of its own from `0x1000` up to
`0x7E00` (a description is looked up at the number + 500, an `s16`), standing wherever retail keeps
item numbers. Everything the host answers resolves a handle to its item first (`item::Definition`),
and the copy (`item::FindCopy`) holds its item's ID, its instance, a number that stays its own for
good, and its state. `item::NewCopy` makes one; the item's own number in the bag, as a shop sells it,
stands for a copy with the starting state. Handles no longer in the bag, its quick slots or storage
are freed between areas and when saving.

## Saves

`save.dat` stays retail's image: as a save is written, its custom items and copies are taken out of
the bag, the quick slots and storage, leaving the empty slots retail would hold, and kept by ID in
`chronicle.dat` beside it (docs/PC.md, "Saves"), with what is left of each and a copy's instance and
state. A save without custom items is byte for byte retail's and has no `chronicle.dat`. Loading puts
them back in their slots. The same handle found in two places becomes two copies, each with an
instance of its own.

A saved item whose definition is missing, its pack turned off or removed, loads as an orphan: an
"Unknown item" (`item.orphan.name`) that keeps its ID, instance and state, cannot be used or sold,
and is saved again as it was. Once its definition returns it is itself again. The save and load
screens show a "!" after the number of a save holding one.

## Quests

Quests can name items by ID and ask about traits (docs/QUEST_FRAMEWORK.md):
`quest::HasItem("vanilla:bread", 2)` looks the ID up as it is checked and never holds for an ID no
item has, and `quest::HasItemWith<item::Fish>(3)` holds while the player carries three items with the
`Fish` trait between them.
