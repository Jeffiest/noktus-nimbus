# 10. Authoring tools

## The gap

Every document a pack contains today is written by hand in JSON, checked by restarting the game. That's fine for small
packs, but it's the reason big content mods don't get made. (Textures and models have their own path: export, edit,
put back; see [16](16-asset-tools.md).)

## How other games do it

- **Skyrim's Creation Kit** is the gold standard. Every record type has a form, you can place things in the world and
  edit dialogue, and the tool writes the plugin. It's a big part of why Skyrim's mod scene is the size it is.
- **Stardew Valley** modders use Tiled, a general map editor, for maps, and Content Patcher JSON for the rest. The
  game reloads changed files while running.
- **RimWorld** has a dev mode in game: spawn anything, inspect anything, and see def errors live.
- **Factorio** ships a map editor in the game.

The lesson: you don't need a Creation Kit on day one. Fast reload, an in-game inspector and an editor for the hardest
format give most of the benefit.

## What exists today

- **The datapack schemas and validator** (`tools/datapacks/`, a companion PR):
  - JSON Schemas for the datapack kinds, in `schema/`;
  - `validate.py`;
  - editor settings (`vscode-settings.json`) that give autocomplete and error marks in VS Code.
- **MoonMod's animation editor** (`tools/anim`) runs in a browser and checks motions as you edit them.
- **Noktus** (checked at a3ff3eae, 2026-12-06):
  - datapacks are read once at start-up (`datapacks::Load`, `port/src/app/gameloop.cpp`), so a change needs a
    restart (docs/ITEM_FRAMEWORK.md, "Datapacks");
  - a document the game can't use is named in the log (`config: <path>: <reason>`) and skipped;
  - `darkcloud --export-gameplay <dir>` writes the item, fishing, dungeon, enemy floor and Georama tables as documents,
    a starting point for a pack;
  - the launcher's Mods page turns packs on and off and orders them, and exports textures and models for modders
    (docs/LAUNCHER_PLAN.md).

## Proposal

A set of tools, each useful alone. They are ranked by value for the work.

**a. The datapack validator and schemas, shipped with the game.** They're written (in the companion PR). They need a home
in the release and a line in the modding docs.

**b. Reload in game.** A debug key reloads datapacks without restarting. Only data the game reads at use time reloads
(loot, prices, quests not yet started, fishing). Data read at load says "restart needed". Every reload writes the
change report from [09](09-mod-conflicts.md) if it's built.

**c. An inspector in game.** It's a debug overlay. Point at a monster, an item on the floor or a georama part to see:

- its id and number;
- its tags, if [04](04-tags.md) is built;
- its object data, if [06](06-object-data.md) is built;
- which pack last changed it.

It's like RimWorld's dev mode, without the spawning to start with.

**d. A quest editor in a browser.** Quests are stage machines in JSON: stages, rules, options and steps. That's the
hardest format to write by hand and the easiest to draw. It shows a graph of stages with rules as arrows, a form per
step and the condition vocabulary as a picker. It loads and saves the same JSON, and it needs no engine change at all.

**e. A floor editor in a browser.** It edits each floor's monster list, main and back side, by species ID, and writes
the `enemy_floors_patch` files Noktus already reads. It warns where a story floor's list changes length or order, and
where a list passes nine kinds.

**f. A georama part editor**, for the georama parts and Atla files, which already have schemas.

**g. The animation editor**, ported from MoonMod for new monster motions, once [05](05-monsters-and-ai.md) has brains
that take motion ids.

## How to build it

1. **Ship a** with the release.
2. **d, the quest editor.** It's a web page using the datapack schemas, and it's the biggest win that touches no engine
   code.
3. **b, reload in game.** The datapack loader needs to be able to run twice. Use-time data swaps in place, and
   load-time data is refused with a message.
4. **c, the inspector.** It's a debug overlay using `dc::ui`.
5. **e, f and g** as the content they edit becomes moddable.

## How to test it

- **Editors:** a round trip. Each editor loads every shipped document of its kind (Enhanced Fishing's quests, the floor
  tables, the georama files), saves without edits, and the file must be unchanged. Output always passes `validate.py`.
- **Reload:** a headless run reloads a changed loot table mid-run, and the next chest uses the new table. The game's
  `--dungeon-open` hook opens the nearest chest; reading what it gave needs a new hook to dump the bag. A changed
  load-time field gives the "restart needed" message.
- **Inspector:** a `tools/harness` scene with the overlay on, aimed at a fixed monster. Noktus has no switch to fix a
  floor's seed yet, so this needs one.

## Effort and risks

- **Effort:** d takes about a week, b 1 to 2 weeks, c about a week, and e and f a few days each.
- **Risk:** reload in game can leave stale pointers to data that was swapped. Keep it to use-time data and keep it a
  debug feature at first.

## Works with

- [09](09-mod-conflicts.md): the report after each reload.
- [04](04-tags.md) and [06](06-object-data.md): what the inspector shows.
- [05](05-monsters-and-ai.md): the floor and animation editors.

## Open questions

- Should the tools be browser tools beside the game, like MoonMod's animation editor, or inside the game with an
  immediate-mode UI? Browser tools are easier to build and can't crash the game. In-game tools can show the real scene.
