# 16. Asset tools: making models, textures, animations, floors and towns

## The gap

The engine now takes pack textures and models ([12](12-new-assets.md)), and will take more with dungeons
([13](13-dungeon-modding.md)) and towns ([14](14-town-modding.md)). Modders need a way to make them that fits the
game's rules. Today Noktus exports textures and models, and the game reads an edited glTF or PNG as it is, so no
import step is needed. But nothing checks a model or a picture before the game does, and nothing builds a pack.

[10 authoring tools](10-authoring-tools.md) covers data tools (quests, reload, an inspector). This file is about
assets.

## How other games do it

- **Skyrim's community tools** (Outfit Studio, NifSkope, the Blender NIF plugin) exist because the game's rules
  (skeletons, weights, materials) are strict. The best ones check those rules and fix what they can, like copying
  weights from a reference body.
- **Minecraft's Blockbench** is a model editor made for one game. It knows the format, previews in the game's style
  and exports straight into a pack. It's a big reason Minecraft model mods are so common.
- **Stardew** modders use Tiled with the game's tilesets, and SMAPI reloads maps while the game runs.

The lesson: tools that know the game's rules, start from the game's own files, and put the result straight into a pack.

## What exists today

**Noktus** (checked at a3ff3eae, 2026-12-06):

- **Export:** `noktus-convert export-png` writes every texture level as PNG, with the texture documents and the
  models' glTF bundles. `noktus-convert export-model` writes each model as a `.glb` of its own for Blender, its
  pictures in it, with a `model_export` document beside it (its source, shadow model, clips and frame roles). Both are
  buttons on the launcher's Mods page, "For mod makers" (docs/LAUNCHER_PLAN.md, slice 12; docs/MODEL_FRAMEWORK.md,
  "Exported for modders").
- **No import step:** a pack's PNG or KTX2 at a level's path and a pack's `.glb` at its export path are read as they
  are (docs/PC.md; docs/MODEL_FRAMEWORK.md, section 6).
- **Checks only in the game:** a model or picture that breaks a rule is refused as it loads, with the reason in the
  log. There's no checker to run first.
- `darkcloud --export-gameplay <dir>` writes the item, fishing, dungeon, enemy floor and Georama tables as documents
  to start a pack from.
- `DC_TEXTURE_DUMP=<dir>` writes every texture the game enters as PNG (`port/src/game/texture.cpp`).
- The owner means to move both exports into a modding toolkit later (docs/LAUNCHER_PLAN.md, slice 12, 2026-12-01).

**MoonMod** has a full set, built for its renderer, that carries over:

- **`tools/chr`:** a Blender add-on and scripts that export a character to glTF and rebuild it on a template pack.
  - It checks the rules (bone names and numbers, 32 bones, 4 weights, material names, cloth vertex order).
  - It fixes DC1's local bind matrices for Blender.
  - A round-trip test proves an unchanged rebuild is byte-identical.
- **`tools/model_replacer.py`:** a GUI that dumps meshes, previews and fits a replacement, and installs it as a pack.
- **`tools/textures/texture_pack.py`:** dump (a headless tour, or while you play), upscale (an ESRGAN-style model or
  Lanczos, with alpha and edge handling), and a check of the size each picture is kept at.
- **`tools/anim`:** a browser animation editor (three.js) for any character or monster.
  - Rotate, move, two-bone IK, a timeline and a travel preview.
  - Motion checks that catch limb snaps.
  - It saves straight into a mod.
- **[dc1tk](https://github.com/Jeffiest/dc1tk)** `maps-export` and `floor-build`, for authored floors.

## Proposal

One tool set, `noktus-modkit`. Each tool can be built alone.

A separate set of tools covering the parts that need nothing from the engine (check, pack, textures, a Blender
add-on, the animation editor, a floor painter, a town editor) exists, but isn't published yet. It was written against
the pack layout of an earlier draft of proposal 12, so it would need moving to the paths packs use now. It could
become `noktus-modkit`.

**a. Export everything.** Models and textures are done (`export-model`, `export-png`). Left:

- tilesets as `tileset` JSON plus glTF parts;
- room layouts as grids;
- towns as JSON plus glTF.

**b. `noktus-modkit check`.** It runs every rule the engine will run, before the game does, and says what's wrong in
plain words:

- the pack model checks the game runs today (joints named as frames, 8 joints a vertex, pictures at most 4096, a
  million vertices);
- texture sizes (the game's, or 2, 4 or 8 times it);
- pictures a material names that neither the pack nor the game has;
- tileset parts that exist;
- room templates that can be crossed.

The engine and the tool share one rules file, so they can't disagree.

**c. `noktus-modkit pack`.** It takes a folder of edits and writes a ready pack: `modpack.json`, the assets and the
documents, each file at the game's path it replaces. It also bakes KTX2 when that's wanted.

**d. A Blender add-on.** `export-model` chains the game's local bind matrices into glTF's inverse binds itself
(MODEL_FRAMEWORK.md, section 4, "Skins"), and Blender takes each bone's rest from them. **To verify:** whether that
makes MoonMod's bind-matrix fix unnecessary for every rig. What's left of MoonMod's `tools/chr` add-on:

- press Check (runs b) and Install (runs c into a chosen pack, at the model's export path);
- warn while editing when a vertex gets a 9th joint or a new bone is added.

**e. Textures.** MoonMod's `texture_pack.py` carries over: upscale and check sizes. Its dump and keyed names aren't
needed, since `export-png` gives each level at the path a pack replaces. See [17](17-texture-packs.md) for packs
that ship no game art.

**f. Animations.** MoonMod's browser editor, loading rigs from the exported glTF instead of `.chr`. It saves `motion`
documents ([12](12-new-assets.md)) and runs the motion checks.

**g. Floor painter** (browser). It shows a tileset's parts, paints room templates and fixed floors as grids of part
kinds, and previews generated floors for any seed. The preview calls the engine's own generator through a CLI
(`darkcloud --dump-floor <dungeon> <floor> <seed>`), so it shows exactly what the game builds.

**h. Town editor** (browser). It places parts on a town's grid with altitude, previews footprints and checks the
building rules from [14](14-town-modding.md).

**i. Preview in the game.**

- `--preview-model <id>` opens a turntable of one model with its motions, and `--preview-floor` opens a floor.
- With [10](10-authoring-tools.md)'s reload, pack assets update while the game runs.
- The game's `--screenshot` takes a picture of each, so every pack can come with pictures of what it changed.

## How to build it

1. **b and c first.** The checker and packer are what every other tool calls.
2. **e, textures.** The engine side is built, so this is the quickest win for players (high-res packs).
3. **a, export the rest,** kind by kind as each becomes moddable.
4. **d, the Blender add-on.**
5. **i, preview in the game,** plus `--dump-floor`.
6. **g, the floor painter,** and **h, the town editor.**
7. **f, the animation editor port.**

## How to test it

- **Round trip for every kind:** export, then check, then pack, and the game draws it as without the pack. For models
  this is measured by hand on Toan (MODEL_FRAMEWORK.md, section 6); it needs to run over every model, on a machine
  with the disc, since exports are disc-derived and never leave it.
- **Bad samples:** a set of deliberately bad models, textures, rooms and towns, each with the one message the checker
  must give. It works like the validator's broken cases (`tools/datapacks/tests/cases.py`, a companion PR).
- **Tools and engine agree:** every bad sample is also loaded by the game headless, and the engine must refuse it with
  the same rule.
- **Pictures:** `tools/harness` scenes for the preview modes.

## Effort and risks

- **Effort:** b and c take about a week. e takes 2 to 3 days (mostly carried over). d takes about a week. i takes
  about a week. g and h take 1 to 2 weeks each. f takes about a week.
- **Risk:** the tools and the engine drifting apart. One shared rules file and the "tools and engine agree" test
  prevent that.

## Works with

- [12](12-new-assets.md), [13](13-dungeon-modding.md), [14](14-town-modding.md): what these tools make.
- [10](10-authoring-tools.md): reload in the game and the inspector.
- [11](11-getting-mods.md): `pack` writes the same pack file the launcher installs.

## Open questions

- Should the browser tools ship inside the launcher, or as a separate download? The owner already plans to move the
  exports out of the launcher into a toolkit.
- Should MoonMod's tools be ported or rewritten? Porting keeps lessons already paid for (the bind-matrix fix, the motion
  checks, the upscale edge handling).
