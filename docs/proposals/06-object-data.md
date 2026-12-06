# 06. Data on single objects: this sword, this monster

## The gap

Mods often need to remember something about one thing, not a whole kind of thing: how many kills this sword has, who
forged it, which monster on this floor is cursed, what a placed house part was renamed to. MoonMod can only store data
per save. Noktus has a place for it on bag items only, and only for the item's own pack.

## How other games do it

- **Minecraft** gives every item stack data components (1.20.5 and later, replacing free-form NBT). They are typed,
  declared and saved with the stack, and mods register their own.
- **Fabric and Forge attachments** do the same for entities, blocks and the world. A mod declares a typed attachment,
  and the game saves it and optionally syncs it to clients.
- **Skyrim** keeps extra data on each placed reference, and SKSE plugins add their own with a co-save next to the save.

The lesson: declared, typed, namespaced data on instances, saved beside the game's own data.

## What exists today

- **MoonMod:** save-level storage only.
- **Noktus (2026-12-06):**
  - **A co-save.** `chronicle.dat` beside each `save.dat` holds what retail's image can't, one chunk per framework, each
    with a tag, version, length and CRC, kept under a hash of the `save.dat` it belongs to. A chunk nothing reads is
    written back unchanged, and `save.dat` stays retail's (docs/PC.md, "Saves"; `port/src/save/extension.cpp`, since
    2026-10-28).
  - **State on copies of bag items.** An item whose document declares `state` (names to starting numbers) and
    `state_version` keeps state in each copy: a handle from `0x1000` to `0x7E00`, an `instance` that stays its own for
    good, and the numbers (`item::NewCopy`, `item::FindCopy`; docs/ITEM_FRAMEWORK.md, "Copies"). Copies are saved in
    `chronicle.dat`, and one whose item is gone loads as an orphan that keeps its ID, instance and state. Fishing writes
    a kept fish's `size` this way (`port/src/fishing/angler.cpp`).
  - **What copies don't cover:** values are numbers only; the keys are the item's own, declared in its document, so
    another pack can't add one; and nothing but engine code changes a copy's state after it's made.
  - **Weapons and attachments have no per-copy id.** A custom one is saved in `save.dat` as its base, and
    `chronicle.dat`'s `WEAP` and `WATT` chunks name its id and where it sits (a character's slot, storage)
    (`port/src/item/weapon_save.cpp`, `attachment_save.cpp`). Vanilla weapons are known only by their slot.
  - Nothing for characters, monsters, Georama parts or floors. The bestiary's `BSTY` chunk counts per monster kind, not
    per monster.

## Proposal

A mod declares each key it wants to store:

```json
{
  "schema_version": 1,
  "kind": "object_data",
  "id": "mymod:kills",
  "on": "weapon",
  "type": "int",
  "default": 0,
  "max": 999999,
  "saved": true,
  "synced": true
}
```

- **`on`:** `weapon`, `item_stack`, `character`, `monster`, `georama_part` or `floor`.
- **`type`:** bool, int, float, string, or a small list or map of those, with a size cap per key.
- **`saved`:** whether it goes in the save. A monster's data is always dropped with its floor.
- **`synced`:** whether co-op sends it to the other player.

**Without scripts**, declared data is still useful:

- a quest condition can read it (`object_data_at_least`, if [03](03-conditions.md) is built);
- a status screen can show it (if [07](07-ui-screens.md) is built).

**With scripts:**

```lua
events.after("vanilla:monster.killed", function(e)
    local w = e.by:weapon()
    w:set("mymod:kills", w:get("mymod:kills") + 1)
end)
```

**Where it's stored.** In a chunk of its own in `chronicle.dat`, which Noktus already has: versions, CRCs, an old save
without the chunk, and chunks nothing reads are all handled; a save without this one loads with defaults. What's left is
the rule for a removed pack: its data is kept but not used, and the mods report lists it. Putting the pack back brings it
back, as orphan items already do.

**On bag items, copies are the base.** A declared key on `item_stack` becomes a key in a copy's state, open to any
pack and to types beyond numbers. An item with no `state` of its own gets copies once some pack declares a key on it.

**The hard part: knowing which weapon is which.** Weapons move between the equipped slot, the bag, storage and trades.
They can also break. Each weapon gets a stable instance when it's created, as copies have, kept in the side chunk next to
its slot, and every place the engine moves a weapon updates the slot. `WEAP` and `WATT` already find custom ones by
slot at save and load; the rest is keeping that in step between saves. Item stacks that split and merge need a rule
too: a split copies the data, and a merge keeps the larger stack's. **To verify:** how copies behave when a stack
splits or merges today; docs/ITEM_FRAMEWORK.md only says a handle found in two places becomes two copies.

## How to build it

1. **Side chunk.** Register one more `chronicle.dat` chunk (`save::ExtensionRegister`, as `WEAP` and `WATT` do) for
   declared keys. The file around it is built.
2. **Declarations on bag items**, on top of copies: other packs' keys, and strings, bools and small lists.
3. **Weapon ids.** Find every function that creates, moves, swaps, trades or destroys a weapon. Each one keeps the id
   table in step. This step decides whether the proposal works for weapons.
4. **Declarations and get/set** for weapons.
5. **Characters, georama parts and floors**, which are simpler because they don't move.
6. **Monsters** (on the floor only).
7. **Co-op sync** for `synced` keys.

## How to test it

- **Unit tests:** gtest for a round trip of every type through save and load, an old save with no chunk, and a removed
  pack's data kept.
- **Moves:** a test does every weapon move (equip, unequip, store, take out, trade, break, build up) and checks the
  data follows the weapon.
- **Headless:** using a throwaway save folder and the proposed `--save-on-exit` and `--dump-state` hooks, set a value,
  move the weapon, save, reload and read it back.
- **No-change check:** `tools/harness/run.sh` shows no difference.

## Effort and risks

- **Effort:** about a week to two, less than before since the co-save and copies exist. Step 3 is most of it.
- **Risk:** a missed weapon move means data attached to the wrong sword. The move matrix test is the guard, and it
  should grow whenever new code moves weapons.

## Works with

- [03 conditions](03-conditions.md): conditions that read object data.
- [07 screens](07-ui-screens.md): showing it.
- [05 monsters](05-monsters-and-ai.md): per-monster state for brains.

## Open questions

- The game already keeps a kept fish's size on its copy. Should it use declared keys too? For example, weapon kill
  counts as a built-in key for an achievements screen.
- What caps should there be: per key, per object, per pack?
