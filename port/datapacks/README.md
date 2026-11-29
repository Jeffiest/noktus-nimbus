# Datapacks

Packs the game ships. The build copies each into `assets/datapacks/` beside the executable, and every
package carries them there. Which are on is the player's `datapacks/datapacks.json`, beside the game's
data folder (docs/ITEM_FRAMEWORK.md, "Datapacks"); until a player writes one, the game's own list,
`datapacks.json` here, turns on Quality of Life alone. Packs are read at start-up.

## Enhanced fishing

`enhanced_fishing/`: Dark Cloud 2's brisk bite and tension fight, and Ruty's three rods with her
quest (docs/FISHING_FRAMEWORK.md, "Enhanced fishing").

To turn it on with the Flatpak, whose data folder is
`~/.var/app/io.github.sirfancybacon.noktus-nimbus/data/chronicle/data`, write:

```sh
packs=~/.var/app/io.github.sirfancybacon.noktus-nimbus/data/chronicle/datapacks
mkdir -p "$packs"
echo '{ "schema_version": 1, "load_order": ["enhanced_fishing"] }' > "$packs/datapacks.json"
```

Elsewhere, `datapacks/` sits beside whichever data folder the game uses (`--data`, `DC_DATA`, or the
folder beside the executable). Taking `enhanced_fishing` out of `load_order` goes back to the base
game's fishing; a save holding Ruty's rods keeps them as unknown items until it is back.

A folder of the same name in `datapacks/` is used instead of the game's, for trying changes to it.

## Quality of Life

`qol/`: healing water restores the whole party, an Auto Repair Powder in the bag saves a breaking
weapon, Repair Powder goes in a quick slot, a dungeon's item windows list only the items they take, and
locked doors open with their key (docs/QOL.md). It's on until a player's own list leaves it out; with
Enhanced fishing, name both:

```sh
echo '{ "schema_version": 1, "load_order": ["enhanced_fishing", "qol"] }' > "$packs/datapacks.json"
```

To turn one change off, copy the pack into `datapacks/qol/` and set its switch to `false` in
`gameplay/qol/features.json` or `gameplay/dungeon/rules.json`, or delete `gameplay/items/items.patch.json`
to keep Repair Powder out of the quick slots.
