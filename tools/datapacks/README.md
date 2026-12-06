# Datapack schemas and validator

JSON Schemas for every JSON document the game reads from a datapack, the data or the save folder, and a validator for
the checks a schema can't make. Point an editor at the schemas and a pack's files get completion, hover text and errors
as they're typed; run the validator before shipping a pack.

Each field's description names the reader it was taken from. Written against `a3ff3eae` (2026-12-06), weapon framework
step 6b included.

## Files

| Path | What it is |
| --- | --- |
| `schema/<kind>.schema.json` | One schema per document kind, JSON Schema draft 2020-12. Each stands alone: the shared pieces are copied into its own `$defs`. |
| `validate.py` | The validator. |
| `vanilla.json` | What the validator needs from the game: retail's item IDs, table rows, fixed fields, weapon holes, weapons' characters and places, attachments, baits, fish species, places, monster IDs and each dungeon's floor count. |
| `vscode-settings.json` | A `json.schemas` block for VS Code. |
| `build_schemas.py` | Writes the three above from this checkout. |
| `tests/examples/` | Hand-written documents, one or more of each kind the game doesn't ship. All must pass. |
| `tests/cases.py` | The broken cases: a shipped document or an example, each with one mistake, and the text it must fail with. |

`schema/`, `vanilla.json` and `vscode-settings.json` are written by `build_schemas.py`: change the script, not them.

## Validating

From the repository's root:

```
python tools/datapacks/validate.py PATH...
python tools/datapacks/validate.py --check-ids PATH...
python tools/datapacks/validate.py --self-test [PATH...]
```

`PATH` is a file, or a folder searched for `.json` files. Each file prints `file: ok (kind)`, or one line per error
with its JSON path:

```
qol\gameplay\items\items.patch.json: $.items[0]: 'stak_kind' is not a field here (did you mean 'stack_kind'?)
```

The exit code is 1 if any file has an error. Warnings print but don't fail. `--quiet` prints only errors, warnings and
the count. It needs Python 3.10 or newer and `jsonschema` (`python -m pip install jsonschema`; checked with 4.26).

The schema is picked by the file's `kind`. Files without one are picked by name: `datapacks.json`, `modpack.json`,
`config.json`, `soundtrack.json`, `lang/<language>.json` and `lang/patches/*.json`. Comments are allowed only where the
game reads with them: `config.json` and `soundtrack.json`. `languages.json`, `data_version.json`, `release.json` and an
export's `hashes/` folder are skipped.

**Always checked**, beyond the schema:

- Duplicate JSON keys. The game keeps only the last one.
- Full item tables hold each row once.
- Fixed fields keep the compiled value: `item_common` `kind` and `index`, `weapons` `owner` and `hole_num`.
- `weapons` and `weapons_patch`: a hole may change its kind but not move or be added (`item::CheckWeapons`).
- A custom item, weapon, attachment, species or quest file is named for its ID, with `:` as `.`, case aside.
- Custom weapons and attachments: no opposed abilities (money up and down, quench and thirst, fragile and durable,
  drain and heal).
- Custom weapons: `traits.unique.instead` is a weapon of the base's character; a weapon isn't named twice in
  `builds_from` or in `builds_into`.
- Custom attachments: the stat it rolls into (its `roll`, or a stat attachment base's own stat) has no stated value but 0.
- `buildup.patch.json`: each link (its `from` and `into`) once.
- `dungeon_keys`: each dungeon once, and each item once in the whole file.
- `dungeon_loot`: each dungeon once.
- `enemy_floors`: each dungeon once, with every one of its floors (15, 17, 18, 18, 15, 26, 100), front and back.
- `enemy_floors_patch`: each dungeon once, and each floor number one the dungeon has.
- `fish`: each kind once, and `id` is `vanilla:fish_<kind>`.
- Fish and species: `max_size` is above `min_size`, and each bait is named once.
- `fishing_places`: each spot once, and each span's second number is not below its first.
- `quest`: every stage and text it names exists.
- `georama_parts` and `georama_atla`: each town, dungeon, part and element once.
- `bank`: `loop_start` is below `loop_end`.

**`--check-ids`** also makes the checks across files the game makes when it loads:

- Every item ID names an item: dungeon keys, loot, fish, prizes, quest steps, conditions, arguments and shop goods.
- Every bait in `food_affinity` names an item with the Bait trait.
- Every species in a place's spawn exists.
- Build-up links, in `buildup.patch.json` and in a custom weapon's `builds_from` and `builds_into`: both weapons exist
  and are the same character's, a weapon doesn't build up into itself, a broken weapon doesn't build up, and a broken or
  starting weapon isn't a target. The game reports such a link and leaves it out.
- A custom weapon or attachment doesn't take an ID a custom item (or, for an attachment, a custom weapon) has.

These checks know retail's items, weapons, baits and species, and every custom one among the files given. Give every
pack you use in one run, so a pack can see what another adds.

`--check-ids` also warns about these:

- An `icon` or `model` path the file's own pack doesn't hold. Another active pack may hold it; if none does, the game
  refuses the document.
- A quest counter that names an unknown species, bait or place.
- A quest text that one of the languages given has no translation for (English is skipped: the quest's own text is
  English).
- A `quest.<id>.<name>` key in a lang file that the quest given has no text for.
- A pack in `datapacks.json` with no folder beside the file.

**`--self-test`** checks `port/gameplay`, `port/datapacks`, `port/lang` and `tests/examples` with `--check-ids`: every
file must pass. Then it writes each case in `tests/cases.py` to a temporary folder and runs it, beside the examples when
it checks IDs: each must fail with its expected text. Every schema must have a case. Paths after `--self-test` are
checked as files that must pass too, such as a game export.

## VS Code

Copy the `json.schemas` array from `vscode-settings.json` into your user settings, or into a pack's
`.vscode/settings.json`. Its URLs are the schemas on this repository's main branch (**To verify**: they resolve only
once this folder is on main). To use the schemas from a checkout instead, with no network:

```
python tools/datapacks/build_schemas.py --local
```

prints the same block with `file:` URLs.

The patterns match the game's own paths (`**/gameplay/items/weapons/*.json`, `**/lang/*.json`...), so they work in any
folder layout the game reads. `config.json` matches only under a `save` folder.

VS Code shows each field's description on hover, completes enum values (retail's item and weapon IDs included) and shows
`errorMessage` and `patternErrorMessage` in place of bare schema errors. It can't make the checks above, so run the
validator too.

## Kinds

Gameplay documents all need `"schema_version": 2` and their `kind` (`native_config::CheckKind`). A full document is read
whole from the highest-priority pack that has a usable one, then the data, then the compiled table. A patch applies over
it from every pack, lowest priority first.

| Kind | File | Reader |
| --- | --- | --- |
| `item_common` | `gameplay/items/item_common.json` | `item::Load`, `PutFields` (`port/src/item/host.cpp`) |
| `items` | `gameplay/items/items.json` | same |
| `attachments` | `gameplay/items/attachments.json` | same |
| `weapons` | `gameplay/items/weapons.json` | same |
| `bait` | `gameplay/items/bait.json` | same |
| `prices` | `gameplay/items/prices.json` | same |
| `<table>_patch` | `gameplay/items/<table>.patch.json`, for each of the six above | `item::ApplyPatches`, `ParsePatch` |
| `item` | `gameplay/items/custom/<namespace>.<name>.json` | `item::ParseCustom` |
| `weapon` | `gameplay/items/weapons/<namespace>.<name>.json` | `item::ParseCustomWeapon`, `ParseTraits` |
| `attachment` | `gameplay/items/attachments/<namespace>.<name>.json` | `item::ParseCustomAttachment` |
| `weapon_buildup_patch` | `gameplay/items/buildup.patch.json` | `item::LoadBuildUp`, `ParsePatch` (`port/src/item/buildup.cpp`) |
| `dungeon_keys` | `gameplay/items/dungeon_keys.json` | `item::LoadDungeonKeys` (`dungeon_keys.cpp`) |
| `dungeon_rules` | `gameplay/dungeon/rules.json` | `dungeon::LoadRules` (`port/src/dungeon/rules.cpp`) |
| `dungeon_loot` | `gameplay/dungeon/loot.json` | `dungeon::LoadLoot` (`loot.cpp`) |
| `dungeon_loot_patch` | `gameplay/dungeon/loot.patch.json` | same |
| `enemy_floors` | `gameplay/enemies/floors.json` | `enemies::LoadFloors` (`port/src/enemies/floors.cpp`, docs/ENEMIES.md) |
| `enemy_floors_patch` | `gameplay/enemies/floors.patch.json` | same |
| `qol_features` | `gameplay/qol/features.json` | `qol::Load` (`port/src/qol/features.cpp`) |
| `fish` | `gameplay/fishing/fish.json` | `fishing::ParseSpecies` (`port/src/fishing/host.cpp`) |
| `fish_species` | `gameplay/fishing/species/<namespace>.<name>.json` | `fishing::ParseCustomSpecies` |
| `fishing_places` | `gameplay/fishing/places.json` | `fishing::ParsePlaces`, stages in `stages.cpp` |
| `fish_prizes` | `gameplay/fishing/prizes.json` | `fishing::ParsePrizes` |
| `quest` | `gameplay/quests/<id>.json` | `quest::LoadDocuments`, `Parser` (`port/src/quest/documents.cpp`) |
| `georama_parts` | `gameplay/georama/parts.json` | `ParseParts` (`port/src/georama/tables.cpp`) |
| `georama_atla` | `gameplay/georama/atla.json` | `ParseAtla` |

The packs' own files and the player's:

| Schema | File | Reader |
| --- | --- | --- |
| `datapacks` | `datapacks/datapacks.json` beside the data, or the game's `assets/datapacks/datapacks.json` | `datapacks::ReadConfig` |
| `modpack` | `<pack>/modpack.json` | none: the game doesn't read it |
| `lang` | `lang/<language>.json` in a pack, beside the game or in the save folder | `LocalizeParse` (`port/src/localize/localize.cpp`) |
| `lang_patches` | `lang/patches/*.json` beside the game or in the save folder | `LocalizeParsePatches` |
| `config` | `<save>/config.json` | `ConfigParse`, `Apply` (`port/src/platform/config.cpp`) |
| `soundtrack` | `soundtrack/soundtrack.json` beside the game | `ReadMapping` (`port/src/sound/soundtrack.cpp`) |

Published sound files (`port/src/sound/published.cpp`). The game looks for them in the active packs first, then in the
data. It doesn't read their `schema_version`.

| Kind | File | Reader |
| --- | --- | --- |
| `sound_pack` | `<pack path>.sound.json`, such as `sound/set/snd0.sound.json` | `sound::FindList` |
| `bank` | `sound/banks/<member>-<hash>.sound/bank.json` | `NoktusBankFromJson` |
| `sequence` | `<pack>.sound/sequences/<member>.json` | `NoktusSequenceFromJson` |
| `sequence_volumes` | `sound/tbl/sqtbl.json` | `sound::SequenceVolumes` |
| `effect_volumes` | `sound/tbl/setbl.json` | `sound::EffectVolumes` |

Shared pieces:

- **Item IDs** are `namespace:name`, each part lower-case letters, digits and underscores (`item::ValidId`). The
  schemas list retail's for completion and take any ID of that form. `vanilla:` is retail's, so custom items, weapons,
  attachments and species can't use it.
- **Text by language** is keyed by the seven language files: `ja_jp`, `en_us`, `en_gb`, `fr_fr`, `de_de`, `it_it` and
  `es_es`.
- **Pack files**: a weapon's or attachment's `icon` and `model`, and a custom item's `icon`, may be a path from a pack's
  root, PNG or KTX2 for an icon, `.glb` or `.gltf` for a model. A custom item's `model` is a retail model name, not a file.

## Where the schemas differ from the game

### Stricter than the game

- **Unknown keys are errors everywhere** (`additionalProperties: false`). Most readers report an unknown key and carry
  on, and some ignore it silently. Only a quest's rules, options, steps, counters, NPC matches and shops refuse unknown
  keys, as the schema does. The schemas refuse them so a typo is caught.
- **Language keys** must be one of the seven language files. The game takes any key, and only shows the one that
  matches the current language, `en_gb`, `en_us` or the first given.
- **Duplicate JSON keys** are errors. The game silently keeps the last.
- **`1.0` is not an integer** in `validate.py`. The game's JSON library keeps it a float, and the readers want integers.
- **Unknown item and weapon IDs are errors** under `--check-ids` in `dungeon_keys`, `dungeon_loot` and build-up links,
  and a build-up link the game would leave out is an error. The game reports them and carries on.
- **Weapon IDs in links** are the named weapons and the pack's own. The game also takes a link to one of retail's five
  unnamed weapon rows (`vanilla:item_330` and the like) when owner and place allow it.
- **Repeats the game takes are errors**: a Georama element given twice in one town; a chest list's floor given twice in
  one dungeon; a species given twice in one spawn table; a pack listed twice in `datapacks.json`.
- **Lang patch `original`** must be 16 lower-case hex digits. The game compares it as a string with its own lower-case
  hash, so any other spelling silently never matches.
- **`config.json`**: a value the game ignores, with a message, is an error. `video.cloth_enhanced_once` must be a
  boolean; the game only asks whether it is there.
- **Counters**: `fish_points` takes no `species` at all. The game also takes an empty string.
- **Sound files**: an integer field must be an integer, though the game silently uses its default in its place; `kind`
  is required; `schema_version` must be 1, though the game doesn't read it.
- **`modpack.json`** follows the two shipped ones, since the game doesn't read it: `schema_version` 1 and kind
  `datapack`, a `name`, an optional `description` and an optional `version` in `major.minor.patch` form.

### Looser than the game

These are things a schema can't see. `validate.py` makes the checks marked (v).

- Whether an ID names an item, weapon, bait or species (v, `--check-ids`).
- A full table's rows each once (v). The schema checks only the count.
- Fixed fields (v).
- Quest stage and text references (v).
- A custom file's name against its ID (v).
- Opposed abilities and an attachment's rolled stat (v).
- Fish sizes, span order and bank loop points (v).
- **Build-up loops**: the game leaves out a link that would let a weapon build back into itself through any chain.
  Nothing here checks it.
- **Removing a link that isn't there**: the game reports it and skips it. Nothing here checks it.
- **Icon pictures and models**: whether a pack holds the file is only warned about, for the file's own pack (v). That a
  picture is square and 32, 64, 128 or 256 pixels, and that a model's meshes sit on its base's frames, aren't checked.
- **Atla rooms**: the game also checks that each half's Atla can lie in a room on that half (`CheckRoom`,
  `chkAtraFloor`). Neither the schema nor the validator does.
- **Sound banks**: indices between programs, sample sets, samples and vags aren't checked, nor whether the WAV exists or
  is 16-bit mono.
- **Sequences**: a channel event's `status` and `data` are checked only as integers.
- **Message keys** in lang files: the key's form is checked, but not whether the message file exists.
- **`config.json` bindings**: action names and key names are any string.
- **Integers the readers don't range-check**, such as quest dungeons, floors, flags and Georama `kind`, are checked only
  as 32-bit integers.
- **Clown offers**: the game drops unknown IDs before it counts the offer's 1 to 64 entries. The schema counts the IDs
  as given.
- **VS Code** treats `1.0` as an integer, as JavaScript can't tell them apart.

### Not pinned down

- **To verify**: pack paths follow `vfs::SafeRelative` and are compared after `vfs::FoldKey`, which live in a submodule
  (`tools/kazarov`) these were written without. A folder name in `datapacks.json` is taken as one segment, not empty, not
  `.` or `..`, with no `/`, `\` or `:`; a pack file's path as relative, with no `..` segment and no `\`; and `FoldKey` as
  ignoring case.
- **To verify**: `config.json` defaults come from `platform/settings.hpp`, in the same submodule. The defaults given are
  the ones `config.cpp`, `config.hpp` and a saved file show; settings with none shown have none in the schema.
- `sqtbl.json` and `setbl.json` take 400 and 3000 rows at most, from `docs/AUDIO_FRAMEWORK.md`; the reader has no limit
  of its own.
- Many retail fields are `unk_*`. Their meaning is unknown, and only their type and range are checked.

## Formats left out

JSON the game reads that no datapack writes, or that the game writes for itself:

- model, character and animation `.game.json` sidecars and the data's `models.json` (a pack's models are glTF files at a
  model's export path, docs/MODEL_FRAMEWORK.md section 6; its textures PNG or KTX2 at a texture's path);
- texture manifests;
- `glyphs.json`;
- text-wipe tuning;
- area card layout;
- save files (`quests.json` and the like);
- Discord IPC messages;
- `release.json`, `data_version.json` and `languages.json`;
- an export's `hashes/` folder.

## Changing them

When a reader changes, change `build_schemas.py` (and `validate.py` for a check a schema can't make), add a case to
`tests/cases.py`, then:

```
python tools/datapacks/build_schemas.py
python tools/datapacks/validate.py --self-test
```

`python tools/datapacks/build_schemas.py --check` writes nothing and fails when `schema/`, `vanilla.json` or
`vscode-settings.json` aren't what it would write, as `scripts/port/item_ids.py --check` does for the item IDs. It needs
only Python. It also goes stale when `port/gameplay`'s tables or `itemdata.hpp` change.
