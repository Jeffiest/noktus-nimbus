# 12. New assets: models, textures, animations and sounds from a pack

## The gap

Since 2026-12-02 a pack can replace the game's textures (up to 8 times the detail), its models (drawn on the game's own
frames), its sounds, and a custom weapon's or attachment's model and icon. What it still can't do: add a model, an
animation or a sound under an id of its own, give a model new bones, or replace a file the game reads by any other
path. "A new monster with its own model and moves" or "a new sound a script plays" can't be done as a pack.

## How other games do it

- **Minecraft resource packs** are a zip with the game's own folder layout (`assets/<namespace>/textures/...`,
  `models/...`, `sounds/...`).
  - A pack replaces any file by putting one at the same path, and adds new ones under its own namespace.
  - Packs stack in an order the player picks.
  - Textures can be any power-of-two size.
  - Models are JSON, and new items point at new models by id.
- **Skyrim** loads loose files or archives over the game's. A mod's mesh at `meshes/...` simply wins, and new content
  points at new paths. Body and armor mods have their own rules (same skeleton, weights to its bones), checked by tools
  rather than the game.
- **Stardew (Content Patcher)** replaces or edits any image by its game path, including just a rectangle of a sprite
  sheet.

The lesson: packs mirror the game's paths to replace and use their own namespace to add, the player picks the stack
order, and the hard rules (skeletons, sizes) are checked when the pack loads, with a clear message.

## What exists today

**Noktus** (checked at a3ff3eae, 2026-12-06):

- **Packs hold files at the paths they replace** (docs/ITEM_FRAMEWORK.md, "Datapacks"), in the order `datapacks.json`
  gives. Only some readers look in them (`platform/datapacks.hpp`): the gameplay documents, `lang/`, the published
  sounds, texture levels, surface maps, models and icon pictures. The game's other file reads (`DataRead`) don't. A
  ZIP pack is skipped, and packs are read at start-up.
- **Textures** (docs/PC.md, "replaces a texture's picture"; `PackPicture` in `render/texture_registry.cpp`): a PNG or
  KTX2 at a level's path replaces it, at the game's size or with the first level 2, 4 or 8 times it. Missing levels
  are made from it. Any other size is refused with `datapacks: <file>: ...; not used`. Options, Display, Pack Textures
  (`video.pack_textures`) can bring packs down to the game's size. A few textures the game edits by their texels are
  brought down first. Data set up without baking isn't replaced.
- **Surface maps:** a pack's PNG at a world texture's normal or occlusion map path replaces it at any size
  (docs/SURFACE_DETAIL.md, "Packs").
- **Models** (docs/MODEL_FRAMEWORK.md, section 6): a `.glb` or `.gltf` at the path `export-model` wrote it to replaces
  the model, drawn on the game's frames. The game's motions, collision, attach points, cloth and shadow model stay its
  own. The checks (`data/pack_models.cpp`): every joint named as one of the model's frames, at most 8 joints a vertex,
  PNG pictures at most 4096 a side, at most a million vertices. A model that fails is drawn as the game's, with the
  reason in the log. A new bone makes it fall back. Culling still uses the game's bounds.
- **Cloth:** a pack's mesh on a cloth frame that is a grid of the cloth's size reshapes and repaints the cloth
  (docs/MODEL_FRAMEWORK.md, section 8, "Packs' cloth").
- **Custom weapons and attachments** may name a pack glTF as their model, one file or one per place (held, menu,
  pickup), and any custom item may name a PNG or KTX2 as its icon, 32 pixels or 2 to 8 times that
  (docs/ITEM_FRAMEWORK.md, "Custom models", "Icon pictures"). A custom bag item's `model` must still be one of the
  game's (`dun/item/main_data`).
- **Sounds** can be replaced, not added: a sound document, bank, sequence or single WAV is looked up in packs first
  (docs/AUDIO_FRAMEWORK.md; `sound/published.cpp`).
- **Export:** `noktus-convert export-png` and `export-model`, also buttons on the launcher's Mods page, write the
  textures as PNG and each model as a `.glb` with its pictures. The game reads the pack's glTF and PNG as they are, so
  no import step is needed.
- **Animations:** nothing yet. "New bones and actions come later" (MODEL_FRAMEWORK.md, section 6).

**MoonMod** solved most of this for the old renderer:

- **Textures:** `textures/<name>.png` in a mod, by texture name, kept up to 8x the native size or 4096 a side.
  `<name>.<crc>.png` targets one picture of a name that holds several.
- **Meshes:** `models/<texture>.obj|.glb` replaces meshes by their first texture's name, optionally `__<N>v` for one
  vertex count. The new mesh follows the old skeleton by binding to the nearest original vertices. `DC_DUMP_MODELS`
  writes the files to start from.
- **Whole characters:** a `.chr` is exported to glTF, edited in Blender with an add-on that checks the rules, and
  rebuilt on a template pack. An unchanged rebuild is byte-identical.
  - The rules: same bone names and numbers, at most 32 bones per skinned mesh, 4 weights per vertex.
  - The lesson learned: DC1 stores local bind matrices, while glTF and Blender expect world ones.
- **Animations:** a JSON motion format, appended onto a model's own motions by bone name. Bones the file leaves out
  hold idle.
- **Sounds:** new sounds (WAV, FLAC or OGG) from a mod, and music replaced by sequence name.

## Proposal

Steps 1 to 3 of the first version of this proposal are mostly built, in Noktus's own way. What's left:

**1. Every read through packs.** Packs already mirror the game's paths for the kinds above. Route the rest of the
game's reads (`DataRead`) through them too, in load order, and log each file taken and which pack it came from. This
also feeds the record in [09](09-mod-conflicts.md), if that is built. Files a pack adds go under its own name
(`<pack>/...`) by convention, as custom weapons already name theirs by path.

**2. Textures: the rest.** Built: 1, 2, 4 or 8 times along both sides, per level path, so MoonMod's keyed names aren't
needed. Left:

- other sizes of the same aspect, within the same cap;
- `<name>.emissive.png` for what glows (see [08](08-effects-and-materials.md)), and roughness and metal maps when the
  renderer takes them (see [15](15-shader-packs.md)). Normal and occlusion maps already exist for world surfaces.

**3. Models: new bones.** Replacement is built. Left: joints that aren't the game's frames (a cape, a tail), each
carried by the frame above it, and the pack's own bounds for culling.

**4. New models by id.**

```json
{
  "schema_version": 1,
  "kind": "model",
  "id": "mymod:frost_blade",
  "file": "mymod/models/frost_blade.glb",
  "rig": "vanilla:weapon"
}
```

`rig` names the kind of skeleton the model must match: a weapon, a character, a monster's model, a georama part, a
map piece. Custom weapons and attachments already point at a file by path; this adds ids for the rest (custom bag
items, [05](05-monsters-and-ai.md) monsters, [14](14-town-modding.md) parts), which then say
`"model": "mymod:frost_blade"`.

**5. Animations appended by bone name.**

```json
{
  "schema_version": 1,
  "kind": "motion",
  "id": "mymod:toan_spin_slash",
  "model": "vanilla:toan",
  "file": "mymod/motions/spin_slash.glb",
  "animation": "SpinSlash"
}
```

The file can be a glTF animation or MoonMod's motion JSON. The engine adds it after the model's own motions, the way
MoonMod does, and gives it a number that moves and scripts look up by id. The game's own actions keep their frame
numbers, since hit windows depend on them (MODEL_FRAMEWORK.md, "Actions keep their frames").

**6. Sounds: add, not just replace.** New sound effects come in as `sound` documents (WAV, FLAC or OGG) with an id, and
play from scripts, moves or events. New music by sequence name moves into packs too, beside today's custom soundtrack
(docs/SOUNDTRACK.md).

**Ownership and safety:**

- Every asset a pack adds or replaces is listed in a load report. Today the log names refused files and counts pack
  textures, but doesn't list each file taken.
- Turning a pack off brings back the game's own, after a restart.
- Size caps per kind, with the reason logged (built for textures and models).
- Packs stay data: no asset can run code.

## How to build it

1. **Every read through packs,** with the per-file log.
2. **Texture sizes** beyond 2, 4 and 8, and emissive maps.
3. **`kind: model` and new ids**, for custom items first.
4. **Motions appended by bone name.**
5. **New sound ids.**
6. **New bones** in pack models.

## How to test it

- **Round trip:** built. Toan exported and put back unchanged draws as the game's to the eye, and
  `ExportModel.EveryModelLoadsWhole` reads every exported model back (MODEL_FRAMEWORK.md, sections 6 and 10).
- **Validator:** a pack with a broken model (an unknown joint, 9 joints on a vertex, a picture past 4096) is refused,
  naming the rule, in `validate.py` (`tools/datapacks/`, a companion PR) and in the game's log, which already
  names it.
- **Screenshots:** with `tools/harness`:
  - a new weapon model by id shows in the weapon menu;
  - turning every pack off gives the reference pictures back exactly.
- **Headless motion check:** a run plays a new motion and checks its frame count and that the model ends on idle.

## Effort and risks

- **Effort:** step 1 is 2 to 3 days. Step 2 is 2 to 3 days. Steps 3, 4 and 5 are about a week each. Step 6 is 1 to 2
  weeks.
- **Main risk:** steps 4 and 6. New motions and bones touch the motion tables, frame numbers and the shadow models,
  which the replacement work deliberately left the game's.

## Works with

- [05](05-monsters-and-ai.md) monster models;
- [08](08-effects-and-materials.md) emissive maps;
- [14](14-town-modding.md) part models;
- [15](15-shader-packs.md) material texture sets;
- [16](16-asset-tools.md) the tools that make all of this.

## Open questions

- Should every data read go through packs, or only kinds that have been checked one by one, as so far?
- Should whole skeletons be new, or must every new model fit an existing rig at first? A new rig is much more work:
  the motion tables, the shadow model, the attach points.
