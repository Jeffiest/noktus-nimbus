# 01. Hook points: mods take part in the game's decisions

## The gap

The game decides things in code: how much damage a hit does, what a monster drops, what a shop charges, which character a
floor allows, whether a weapon can build up. A mod can't change any of these decisions without changing the engine.

## How other games do it

- **RimWorld (Harmony) and Minecraft (Mixins)** let a mod patch any method: run code before it, after it, or rewrite it.
  This is very powerful. The cost is that every game update breaks patches, two mods patching the same method fight,
  and none of it can be sandboxed.
- **Fabric** pushes modders toward its events API instead: named, stable points the game calls on purpose. Mixins
  stay as the last resort.
- **Skyrim (SKSE)** hooks native functions by address and gets the same fragility as Harmony.

The lesson: a list of named hook points the engine calls on purpose outlives patching whatever function a modder finds.

## What exists today

- **MoonMod:** `scripts.override` names six hooks. Two work (`native.event.run`, `native.monster.run`), and
  `native.dialogue.show` and `native.combat.before` are reserved.
- **Noktus (2026-12-06):** no hook points and no scripting. Some decisions are already separate functions that would
  make clean first hooks. For example, `dungeon::FloorLimit` in `port/src/dungeon/limits.cpp` has its own tests in
  `port/src/tests/dungeon_limits_test.cpp`.
- **Some decisions became data instead.** Which weapon builds into which, and what it needs, is a chart of links that
  packs add to, change and remove (`weapon_buildup_patch`, `item::BuildUpLinks`; docs/ITEM_FRAMEWORK.md, "Build-up",
  2026-12-05). A custom weapon lists its abilities and special behaviours by name (`abilities`, `traits`). Prices, chest
  loot and each floor's monsters are documents. What data can't say, a rule that depends on the moment, still needs a
  hook.

## Proposal

The engine declares hook points. Each declaration gives:

- an id;
- the phase it runs in;
- the input a handler sees;
- the output a handler may change;
- whether a handler may cancel.

With no handlers, the game behaves exactly as now. The original code is the default, and handlers only adjust what it
produced.

```json
{
  "schema_version": 1,
  "kind": "hook_point",
  "id": "vanilla:combat.damage",
  "phase": "simulation",
  "cancellable": true,
  "input": { "attacker": "entity", "target": "entity", "weapon": "weapon?", "element": "element", "amount": "int" },
  "output": { "amount": "int", "element": "element" },
  "since": "1.1.0"
}
```

These declarations are generated from the engine (`--dump-hooks`), not written by hand, so the list can't drift from the
code.

**From a script:**

```lua
hooks.on("vanilla:combat.damage", { priority = 100 }, function(ctx)
    if ctx.target:has_tag("vanilla:undead") and ctx.element == "holy" then
        ctx.amount = ctx.amount * 2
    end
end)
```

**Without scripts**, a datapack can attach a fixed adjustment:

```json
{
  "schema_version": 1,
  "kind": "hook_rule",
  "id": "mymod:holy_vs_undead",
  "hook": "vanilla:combat.damage",
  "if": { "element": "holy", "target_monster": ["vanilla:skeleton_soldier"] },
  "multiply": { "amount": 2.0 }
}
```

`if` here is a small match on the hook's own inputs. If [03 conditions](03-conditions.md) is built, `if` can take a full
condition instead.

**Rules:**

- Handlers run by priority, then by load order.
- Each handler sees what the one before it left.
- The engine checks the final output (damage is never below 0, an item id must exist).
- A handler that errors is switched off for the session and reported. It never breaks the game.
- Handlers in the `simulation` phase must give the same answer on every machine, for co-op and for repeatable test runs.

**First hook points**, chosen because each is one place in the code where retail makes a decision:

| Hook | Where it decides |
|---|---|
| `vanilla:dungeon.floor_limit` | `dungeon::FloorLimit` |
| `vanilla:combat.damage` | damage after defense and element |
| `vanilla:combat.hit_landed` | a hit connects (stagger, steal) |
| `vanilla:monster.drop_roll` | what a dead monster leaves |
| `vanilla:item.use` | an item's effect |
| `vanilla:shop.price` | buy and sell price at the moment of sale (the tables are already `prices_patch`) |
| `vanilla:weapon.can_build_up` | the build-up check, after the links, which are already data |
| `vanilla:player.thirst_tick` | water loss per tick |
| `vanilla:fishing.bite` | when and what bites |
| `vanilla:georama.part_allowed` | whether a part can go here |

## How to build it

1. **Core.** Write `HookPoint<In, Out>`: a registry by id, with handler lists sorted once after load. A hook with no
   handlers costs one branch.
2. **First hook: `dungeon.floor_limit`.** It is small and already tested. The existing tests must still pass with no
   handlers, plus a new test with one handler.
3. **Add `combat.damage` and `monster.drop_roll`.** These are the two hooks most mods would want.
4. **`--dump-hooks`.** It writes every declaration as JSON. The API build (`tools/modapi`) and the validator (`tools/datapacks`) read it.
5. **`hook_rule` documents** for datapacks.
6. **Script binding**, once Noktus has scripting.
7. **Port MoonMod's `scripts.override` names** onto these hooks, so existing MoonMod mods have somewhere to go.

## How to test it

- **Unit tests:** a gtest per hook, with no handler, one handler, two in priority order, and a handler that errors.
- **Datapack test:** a pack doubles all damage. A headless run with a fixed floor seed fights the same monster with the
  pack and without it. The monster's HP drop must double. This needs two hooks Noktus doesn't have: a floor seed
  (proposed as `--map-seed`) and the proposed `--dump-state`.
- **No-change check:** `tools/harness/run.sh` with no packs must show no difference, so adding hooks changed nothing.
- **Declaration check:** a unit test compares `--dump-hooks` output with a checked-in copy.

## Effort and risks

- **Effort:** the core takes 2 to 3 days. Each hook takes half a day to a day, test included.
- **Main risk:** placing hooks inside code ported from retail without changing behavior. Keeping the original as the
  default, and the baseline check, cover that.
- **Commitment:** hook ids become an API. Renaming one later breaks mods, so ids need a version (`since`) and a
  deprecation rule.

## Works with

- [02](02-changeable-events.md): each "before" event can be a hook point whose output is "cancel or carry on".
- [03](03-conditions.md): full conditions in `hook_rule`.
- [04](04-tags.md): handlers matching on tags instead of lists of ids.

## Open questions

- Should a handler be able to replace the default outright, not just adjust its result? This is more power and more
  breakage.
- How should co-op split it: does the host run simulation hooks and send the results, or do both machines run them?
