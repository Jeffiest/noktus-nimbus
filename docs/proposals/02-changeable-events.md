# 02. Changeable events: cancel or change what's about to happen

## The gap

MoonMod has 89 events, and every one is a notice after the fact: an item was picked up, a monster died, a floor started.
A mod can react, but it can't stop the pickup or turn the spawn into a different monster. Noktus has no events for mods.

## How other games do it

- **Forge's event bus:** many events are cancellable (`setCanceled`), and some carry a result the mod can set.
- **Bukkit/Paper:** this is the whole model. Nearly every player action has an event a plugin can cancel, such as
  `PlayerInteractEvent` and `BlockBreakEvent`.
- **SMAPI (Stardew):** mostly after-the-fact events. That is a common complaint, and mods reach for Harmony instead.

The lesson: pair each event as "before" (can cancel or change) and "after" (a notice of what really happened).

## How this differs from 01

[01 hook points](01-hook-points.md) adjust a value inside a decision, like the damage number. This proposal is about
whole happenings, like "a pickup is about to happen". If 01 is built, each "before" event can be a hook point underneath.
If it isn't, this proposal stands on its own with a plain event bus.

## What exists today

- **MoonMod:** 89 after-events, notification only.
- **Noktus (2026-12-06):** none a pack can use. In C++, fishing alone publishes after-events: `fishing::OnCatch` and
  `fishing::OnLost` (`port/src/fishing/framework.hpp`; docs/FISHING_FRAMEWORK.md, "Events and quests"). A listener can't
  change the catch. Quest documents' `counters` count catches through them, so a pack can follow catches, but nothing
  else.

## Proposal

Each event has a definition:

```json
{
  "schema_version": 1,
  "kind": "event_def",
  "id": "vanilla:item.pickup",
  "phase": "simulation",
  "fields": { "item": "item_id", "count": "int", "who": "character", "where": "place" },
  "before": { "cancellable": true, "changeable": ["item", "count"] },
  "after": {}
}
```

**From a script:**

```lua
events.before("vanilla:item.pickup", function(e)
    if e.item == "vanilla:gold_bullion" and not quest.at_stage("mymod:greed", "done") then
        e:cancel("mymod.too_early")   -- a language key the game can show
    end
end)

events.after("vanilla:item.pickup", function(e)
    -- e.changed_by lists the mods that changed or tried to cancel it
end)
```

**Rules:**

- Every "before" handler runs, in priority then load order, and sees `e.cancelled` and the changes so far. One handler
  can undo another's cancel, and the last word wins.
- After the "before" handlers, the engine checks the changed fields (the item exists, the count is in range).
- "After" fires only if the event went ahead, with the final values and a `changed_by` list. A player or modder can
  then see who changed what.
- A cancelled event fires `.cancelled` instead of `.after`, with the reason.

**First events:**

| Event | Cancel means | Change means |
|---|---|---|
| `vanilla:item.pickup` | item stays on the floor | a different item or count |
| `vanilla:item.use` | item not used | — |
| `vanilla:monster.spawn` | no spawn | a different monster |
| `vanilla:chest.open` | stays shut | different contents |
| `vanilla:shop.buy` | no sale | — |
| `vanilla:character.swap` | swap refused | — |
| `vanilla:georama.place` | part not placed | — |
| `vanilla:dialogue.show` | line skipped | a different line |

MoonMod's 89 events come across as the `.after` halves, with a table from old names to new ones.

## How to build it

1. **Event bus.** Payload structs are generated from the definitions, so C++ and the docs share one source.
2. **First events.** Fire `item.pickup` and `monster.spawn` at their one place each in the code.
3. **The definitions dump**, which `tools/modapi` and the validator read.
4. **The rest of the table**, and then MoonMod's after-events. Fishing's `OnCatch` and `OnLost` become the bus's
   `vanilla:fish.caught` and `vanilla:fish.lost` after-events, keeping their listeners.
5. **Script binding**, once there is scripting.

## How to test it

- **Unit tests:** gtest for ordering, cancel, undo-cancel, a bad change being refused, and `changed_by`.
- **Pickup check:** a test mod cancels every pickup on floor 1. A headless run walks over an item, and the proposed
  `--dump-state` hook (not in Noktus yet) shows the bag unchanged.
- **No-change check:** `tools/harness/run.sh` with no packs shows no difference.

## Effort and risks

- **Effort:** the bus takes about 2 days. Each event site takes about half a day.
- **Risk:** a few retail paths may do half the work before the point where the event fires. Each event site needs to be
  at the true start of the happening, and checked by its test.

## Works with

- [01](01-hook-points.md) as the mechanism underneath.
- [03](03-conditions.md) so a datapack can cancel an event with no script, e.g. "no pickups of X while Y".

## Open questions

- In co-op, does the host decide "before" events and send the outcome?
- Should datapack-only cancels be allowed (`kind: event_rule`), or are cancels scripts only?
