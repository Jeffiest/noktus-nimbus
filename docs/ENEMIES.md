# Enemies

What the port knows of the enemies as data: an ID for each species, and each dungeon's floor lists, read from a
document packs can change (`port/src/enemies/`). The species themselves are retail's compiled monster table
(`MonstorTable`, `port/src/game/monstorunit.cpp`).

## Species IDs

Each of the monster table's 167 entries has an ID, `vanilla:` and its name (`port/src/enemies/species.cpp`):
`vanilla:cave_bat`, and its Demon Shaft copy `vanilla:cave_bat_enhanced`. Where one name has more entries, the
ID says which: each dungeon's mimics (`vanilla:mimic_divine_beast_cave`), the Demon Shaft's stronger ones
(`vanilla:mimic_demon_shaft_enhanced_2`), a boss's parts and effects (`vanilla:dark_genie_right_hand`).

## Floors

`gameplay/enemies/floors.json` (kind `enemy_floors`) holds what retail compiled into
`monstorunit_floor_data.inc` (`BtEnemyLayoutList`): for each dungeon, `floors` and `back_floors`, a list for each
floor of the species it lays out, by ID, at most nine (the kinds a floor loads). The boss floors list their bosses.
Three story floors lay out none and have empty lists, and so does the back side of every floor that hasn't one.
Every floor of the dungeon is listed, the Gallery of Time with one more than its floor select shows. A monster's
place on a floor is still chosen by the dungeon's code; retail's per-floor numbers that nothing reads are left out.

What a pack can't do, or must take care with:

- **A story floor's script places monsters by their place in the list** (`_SET_MONSTOR_ID`): such a floor keeps
  its list's length and order. A shorter list leaves the monsters it asks for past the end out (the log says so),
  and another order places other monsters than its story's.
- **A built floor with an empty list** has no monsters.
- **The models share one arena:** nine large species can overrun it, which stops the game with the arena's message.
- **Bosses and their parts** load as any species, but they need their own floor's script and map to work.

It is read as the item documents are (docs/ITEM_FRAMEWORK.md, "Datapacks"), with a copy as compiled tracked in
`port/gameplay/enemies/floors.json`. Each pack's `floors.patch.json` (kind `enemy_floors_patch`) then applies over
it, the lowest priority's first: a row names a dungeon, and its `floors` and `back_floors` map floor numbers
(from one) to the lists that replace theirs. A patch that cannot be used (a list of more than nine, a floor the
dungeon hasn't) is reported and left out whole; an ID no species has is reported and left out of its list.

The dungeon loads a floor's species from these lists as the floor starts (`enemies::FloorSpecies`), and the
journal's bestiary shows each monster's floors from them, so a pack's floors are the bestiary's too.
