# Modding proposals for Noktus

These are things the best-modded games let modders do that MoonMod's API, and so the API proposal in
`docs/MOD_API.md` (a companion PR), doesn't. MoonMod is [github.com/Jeffiest/MoonMod](https://github.com/Jeffiest/MoonMod);
paths given as MoonMod's are in that repo.
Each file says how Noktus could do one of them. **Every proposal is its own file and stands alone.** Take the ones you
want and delete the rest. None needs another to work. Where one would make another better, its file says so under
"Works with".

Every file has the same parts:

- the gap;
- how other games handle it;
- what Noktus and MoonMod have today (17 is laid out by build step instead);
- the proposal, with JSON sketches;
- how to build it, in steps;
- how to test it;
- effort and risks;
- open questions.

## The comparison

The games compared:

- **Minecraft:** Fabric and Forge mods, datapacks, resource packs.
- **Skyrim:** plugins, SKSE, Papyrus, the Creation Kit.
- **Factorio:** Lua prototypes and runtime scripts.
- **Stardew Valley:** SMAPI and Content Patcher.
- **RimWorld:** XML defs and Harmony.
- **World of Warcraft:** UI addons.
- **Garry's Mod.**

| # | Proposal | The best at it | MoonMod today | Noktus today |
|---|---|---|---|---|
| 01 | [Hook points](01-hook-points.md): mods take part in the game's decisions | RimWorld (Harmony), Minecraft (Mixins), Skyrim (SKSE) | `scripts.override`, 2 of 6 hooks working | none; build-up links, prices, loot and floor lists are data |
| 02 | [Changeable events](02-changeable-events.md): cancel or change what's about to happen | Forge, Bukkit/Paper | events are notices after the fact | none for packs; fishing's catch notices in C++ |
| 03 | [Conditions everywhere](03-conditions.md): JSON that applies only when something is true | Stardew (Content Patcher) | scripts only | quests' `when`, nowhere else |
| 04 | [Tags](04-tags.md): groups any pack can add to | Minecraft | none | item traits, weapon abilities and traits, fixed in code |
| 05 | [Monsters and AI as content](05-monsters-and-ai.md) | RimWorld, Skyrim, Factorio | change a monster's model, stats and drops; no new kinds, no AI | monster IDs and every floor's list in data (`enemy_floors`); the table itself in code |
| 06 | [Data on single objects](06-object-data.md): this sword, this monster | Minecraft (item components), Forge and Fabric attachments | per save only | per-copy number state on custom bag items (`state`), saved in `chronicle.dat`; weapons have no per-copy ID |
| 07 | [Mod screens](07-ui-screens.md) built from the game's widgets | WoW, Factorio | notices, choices, sheets, HUD bars | `dc::ui` with Catalogue and Tracker, not open to packs; quests can open a shop |
| 08 | [Effects, lights and materials](08-effects-and-materials.md) | Minecraft (Bedrock particles, shader packs), Skyrim (ENB), Garry's Mod | six built-in bursts | 256 lights; normal and occlusion maps on the world; pack glTF materials (glow, unlit, tint); no lights, particles or material patches for packs |
| 09 | [Conflicts between mods](09-mod-conflicts.md): who wins, and saying so | Skyrim (load order, LOOT, xEdit), Factorio | first claim wins; co-op required-mods check | load order, later wins; a bad file refused per pack; build-up links merge and say so; the launcher shows `modpack.json` |
| 10 | [Authoring tools](10-authoring-tools.md) | Skyrim (Creation Kit), Stardew (Tiled) | animation editor | datapacks read at start-up; `--export-gameplay`; launcher exports; no editors or reload |
| 11 | [Finding and updating mods](11-getting-mods.md) | Factorio, Minecraft launchers | packs, live on/off | launcher Mods page (on/off, order, `modpack.json` details); ZIP packs skipped; no pack updates |
| 12 | [New assets](12-new-assets.md): models, textures, animations, sounds from a pack | Minecraft resource packs, Skyrim loose files | textures up to 8x, mesh and character replacement, appended motions, new sounds | textures at 1, 2, 4 or 8x, models on the game's frames, cloth, sounds replaced, custom weapons' and attachments' own models, pack icons for any custom item; no new model, motion or sound IDs, no new bones |
| 13 | [Dungeon modding](13-dungeon-modding.md): layouts, tilesets, rooms, new dungeons | Minecraft worldgen data, roguelike room templates | bigger generator, new floors, mixed tilesets, one-map runs | loot, two rules, keys, monster lists and map pictures in data; generator, tilesets and floor counts fixed |
| 14 | [Town modding](14-town-modding.md): Georama parts, villagers, new towns | Stardew, The Sims, Cities: Skylines | 32 new parts with models, 4 villagers; DC2 free build | retune the 24 parts and Atla, pack pictures; no new parts, villagers or towns |
| 15 | [Shader packs](15-shader-packs.md): looks, post shaders, material texture sets | Minecraft (Iris/OptiFine, Bedrock Vibrant Visuals), ReShade, ENB | fog and lights per floor | shaders built into the exe; player settings in `config.json`, finer tunables only as environment variables; normal and occlusion maps on world surfaces |
| 16 | [Asset tools](16-asset-tools.md): export, check, pack, Blender, floor and town editors | Blockbench, Skyrim's Outfit Studio, Tiled | Blender character add-on, texture tool, animation editor | `export-png` and `export-model`; edited glTF and PNG read as they are; no checker or packer |
| 17 | [Texture packs that ship no game art](17-texture-packs.md): recipes built on the player's machine | Dolphin/PCSX2 texture packs, Minecraft resource packs | textures up to 8x, built locally | pack textures at 2, 4 or 8x with fallback and Game Size; no generated layer |

MoonMod has five things most of these platforms lack, and Noktus should keep them:

- **Permissions and a sandbox.** Most platforms give mods the whole machine.
- **A strict call contract:** `value, nil` or `nil, {code, message}`.
- **Phases.**
- **Live reload.**
- **A required-mods check** for multiplayer.

## If only some get built

Most value for the work, in order: 09 conflicts, 03 conditions, 04 tags, 01 hook points, 06 object data, then 05
monsters and AI.

- **09, 03 and 04** are data only. They fit Noktus's JSON datapacks as they are today, with no scripting needed.
- **01 and 06** are easiest to put in while the engine is being restructured, and hard to add afterwards.
- **07, 08, 10 and 11** can come any time. 08 depends most on the renderer's own plans.

**For assets (12 to 17)**, pack textures at up to 8x and pack models on the game's frames are built since these were
first written. The order that gets the most out soonest now:

1. **15 tier 1:** looks as data, with color grades. It's safe and needs no scripting.
2. **16 b and c:** the checker and the packer, which every other asset tool calls.
3. **12 step 1:** every pack read going through one place, with a per-file log, so a pack author can see what was used.
4. Then 12's new IDs and motions, and 13 and 14, as far as wanted. 15 tiers 2 and 3 follow the renderer's plans.

## Conventions used in the sketches

- **Document fields:** every document has `schema_version`, `kind` and `id`, like Noktus's own datapacks.
- **Ids:** they look like `pack:name`, with `vanilla:` for the game's own and `chronicle:` for the shipped packs.
  - **Item ids are real.** Noktus's `vanilla:` and `chronicle:` item ids are used as they are.
  - **Monster ids are real** since 2026-11-29: Noktus names each monster table row (`vanilla:dran`,
    `vanilla:cave_bat_enhanced`; docs/ENEMIES.md).
  - **Dungeon and event ids are placeholders.** Most documents number dungeons (0 to 6); `georama_atla` names them
    without a namespace (`shipwreck`). The sketches use made-up `vanilla:` names (`vanilla:shipwreck`). Quest-event ids
    like `vanilla:boss_2_defeated` are made up too.
- **Scripts:** "a script" means a Luau mod script, once Noktus has one. Every proposal says what works without scripts.
- **Schemas:** each new `kind` would get a JSON Schema in `tools/datapacks/schema/` and cases in `validate.py --self-test`
  (both from the datapack schemas PR).
- **Tests:** screenshots and no-change checks use `tools/harness`. The game's own hooks (`--jump`, `--input`,
  `--screenshot`) cover the rest, and the few the tests also ask for (`--map-seed`, `--dump-state`, `--save-on-exit`,
  `--menu`) are proposals; Noktus has none of them yet.
- **Effort:** estimates are rough, for one person who knows the code.
