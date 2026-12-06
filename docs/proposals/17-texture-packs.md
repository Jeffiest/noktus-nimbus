# 17. Texture packs that ship no game art

## The goal

Players get sharper textures (upscaled, cleaned up or repainted), and anyone can share a texture pack freely, without
sharing a single pixel that came from the disc.

This builds on pack textures, which Noktus has had since 2026-11-30 (docs/PC.md, "replaces a texture's picture"): a
pack's PNG or KTX2 at a texture level's path replaces it, at the game's size or 2, 4 or 8 times it. It also follows the
rule the project already has for Stage 2's material maps (`docs/DECISIONS.md`, "Material maps"): recipes hold no art,
so they ship; what's generated from the disc stays on the player's machine. The setup already works this way for
surface detail: the converter bakes normal and occlusion maps from the player's own textures (docs/SURFACE_DETAIL.md).

Not legal advice. This is the line most fan projects, emulator texture-pack communities and the project's own rules
draw, kept as strict as it can be.

## What can ship and what can't

Every pixel in a texture pack is one of three kinds:

| Kind | Example | Ships? |
|---|---|---|
| **Original** | repainted from scratch, your own photo, a CC0 texture, a font you have the right to | yes |
| **Derived** | an AI upscale of a disc texture, a disc texture you touched up, a mask traced over one | **never** |
| **Recipe** | "upscale `c01d01` 4x with model X, wrap edges, keep alpha crisp" | yes: it holds no art |

Things that look safe and aren't:

- **Diffs and patches** (xdelta, "difference images"). A patch plus the original rebuilds the derived picture, so the
  patch carries the art in another form. Don't ship them.
- **Small or low-quality versions.** A thumbnail of a disc texture is still a copy.
- **Masks painted over a disc texture.** A mask traced from the art is derived. Masks in a recipe must be rules
  (alpha below 10, this colour range, this rectangle), not pictures.
- **Upscaler models.** A model file is someone else's work with its own licence, and many popular ESRGAN models are
  non-commercial or unclear. A recipe names a model by URL and SHA-256 and the player fetches it, or the pack ships
  only models whose licence allows it (and their licence text).

## How it works for the player

1. They install a texture pack like any datapack: a folder in `datapacks/`, turned on on the launcher's Mods page.
   (The game skips a ZIP pack today; [11](11-getting-mods.md) proposes installing them.)
2. If the pack has a recipe, the launcher says "This pack builds its textures from your copy of the game" and offers
   **Build**. It shows the time and disk space it needs, and the upscaler model it would download (with its licence),
   if any. Nothing downloads without a yes.
3. The build reads the player's own `data.zip`, runs the recipe and writes the results into a generated folder of
   their own: `<save folder>/generated/<pack id>/`. It's never inside the pack, so the pack folder stays shareable.
4. The game loads the pack's original pictures and the generated ones over the game's, per texture, with fallback to
   the game's own where anything is missing or broken.
5. If the pack or its recipe changes, or the data was converted again, the launcher sees it (by hash) and offers to
   build again. Turning the pack off needs no rebuild.

## The pack

```
my_hd_pack/
  modpack.json                     kind "datapack", plus "textures": { "recipe": "recipe/textures.json" }
  recipe/textures.json             the recipe (below)
  textures/chara/<level>.png       an original picture at a game texture level's path, 1, 2, 4 or 8 times its size
  my_hd_pack/...                   pictures for models and items the pack adds
  LICENSES/                        the licence of every model and third-party picture used
  README.md
```

Pictures in the pack are only original ones. The recipe holds everything else. The recipe lives outside `textures/`
so the game never takes it for a texture.

### The recipe

```json
{
  "schema_version": 1,
  "kind": "texture_recipe",
  "id": "my_hd_pack:main",
  "data_version": 3,
  "models": {
    "general": {
      "url": "https://example.org/4x-general.onnx",
      "sha256": "…",
      "licence": "CC0-1.0",
      "scale": 4
    }
  },
  "defaults": { "model": "general", "scale": 4, "edges": "auto", "alpha": "crisp", "keep_black": true },
  "groups": [
    { "match": "textures/chara/**",  "scale": 4 },
    { "match": "textures/dun/d01*/**", "model": "lanczos", "scale": 2, "sharpen": 0.3 },
    { "match": "textures/commenu/font*", "skip": true }
  ],
  "textures": {
    "c01d01": { "scale": 8, "alpha": { "threshold": 128 } },
    "c01d_2": { "use": "textures/chara/c01d_2.png" }
  },
  "expects": { "c01d01": "crc32:5a1f…" }
}
```

- **`groups`**: settings by path pattern, last match wins. `textures` are per-picture overrides.
- **`skip`**: textures to leave alone (fonts, UI glyphs, anything that breaks when sharpened).
- **`use`**: this picture comes from the pack's own original art instead of being generated.
- **`expects`**: the CRC of the disc texture the settings were tuned on, so a recipe made on another release or a
  re-conversion warns instead of quietly producing something different.
- **Steps** are the ones MoonMod's texture tool already runs:
  - wrap edges that tile, so seams stay seamless;
  - bleed colour into transparent areas, so edges don't fringe;
  - alpha upscaled apart and kept crisp;
  - pure black kept black;
  - the result 2, 4 or 8 times the native size along both sides, the sizes Noktus takes.
- **Models**: `lanczos` and `bicubic` are built in and need nothing. ONNX models come from `models`.

## Engine side (Noktus)

Checked at a3ff3eae (2026-12-06), against docs/PC.md and `port/src/render/texture_registry.cpp`:

1. **Packs' pictures at the game's paths, by priority.** Built: a pack's `textures/.../<level>.png` or `.ktx2` stands
   in for the data's level of the same name (`PackPicture`).
2. **Bigger pictures.** Built for 2, 4 or 8 times the first level, still addressed at the game's size. Missing levels
   are made from it. Other sizes are refused.
3. **The generated folder as one more layer**, under the pack that made it: pack originals beat generated pictures,
   and generated pictures beat the game's. Not built.
4. **Per-texture fallback.** Built: a picture of the wrong size, or one the game can't read, is reported once
   (`datapacks: <file>: ...; not used`) and the game's own level is used.
5. **Memory.** Partly built: Options, Display, Pack Textures at Game Size brings every pack picture down to the
   game's size, and the log counts pack textures and their megabytes each time the count doubles. Left: a budget that halves the largest
   first.
6. **Cache.** Packs can already ship KTX2. Left: converting big PNGs to KTX2 once on first load, keyed by the file's
   hash.

So what's left on the engine side for recipes is item 3, plus the budget and the cache.

## The build step (launcher)

The launcher already converts the disc and runs `export-png`, so the build fits beside them: it reads `data.zip`,
decodes the KTX2s, runs the recipe and writes PNGs or KTX2s into `generated/<pack id>/`.

- **Where the upscaling runs.** Lanczos and bicubic need nothing new. ONNX models need ONNX Runtime, which is a new
  dependency, so it's the owner's call. Until then, a recipe with a model would be built by a separate tool.
- **Time.** Lanczos on every texture takes minutes. A 4x model on a mid-range GPU takes about an hour for everything,
  so a build can be stopped and resumed, one texture at a time, keyed by recipe and source hash.
- **Never leaves the machine.** The generated folder isn't under `datapacks/`, a "share" or "export pack" button, if
  the launcher gets one, never includes it, and the files carry a `generated.json` saying where they came from.

## Authoring tools

A separate set of tools does steps 1 to 3 below. It exists but isn't published yet, so this describes what it does
(2026-11-30), not something to run. It writes the pack layout of an earlier draft (an `assets/` folder), so it would
need moving to the paths above.

1. **Recipe mode.**
   - Upscaling with a recipe records the settings it was given instead of making pictures.
   - Settings go on the defaults, a group (a path pattern, where `**` crosses folders) or one picture.
   - A model is named by URL, licence and SHA-256.
   - The disc CRCs a group was tuned on are recorded as `expects`.
   - A preview runs one picture through the recipe, or through steps being tried, and shows the game's picture, the
     result and every extra map side by side.
   - A 3D viewer in the browser puts a recipe's pictures on any model from the player's data. It draws normal maps
     under a light that can move, glow maps at night with bloom, and animated frames playing. The lighting is
     three.js's, so it shows what each map adds rather than exactly what Noktus will draw.
2. **Build** into `<save folder>/generated/<pack id>/`.
   - It writes `generated.json`, with the source CRC and settings hash of each picture.
   - It resumes, redoes only what changed, and warns where `expects` differ.
   - It refuses to write inside the pack or the data.
   - Its author measured all 240 character pictures (`c01d*`) through an eight-step toon recipe in 47 seconds.
3. **The ship check**, run on every pack build, with no way past it.
   - **Exact:** a pack picture's pixels are a disc picture's, under any name, in any format.
   - **Near, first pass:** every disc picture has a 16×16 brightness thumbnail. The pack picture is correlated with
     all of them over their visible texels in one matrix step, alongside a 64-bit difference hash. Each pack picture
     is also tried mirrored, flipped and turned.
   - **Near, final comparison:** each candidate is compared at the disc picture's size, by colour and by brightness
     pattern, both plain and smoothed.
   - **Measured by its author on the disc** (96 disguised copies, 60 originals):
     - every upscaled, blurred, recoloured, mirrored, JPEG'd, sharpened and cropped copy was caught;
     - no original was flagged;
     - a light toon pass was caught;
     - 8 of 12 very heavy ones (5 colour levels plus thick ink) got through.

     It's a safety net, not proof. It takes about 2 seconds a picture.
   - **Generic pictures:** flat colours, gradients and stripes are nobody's art, so they don't count as a match on
     pattern alone.
   - **Built files:** a `generated.json`, the files it lists, or a `generated/` folder.
   - **Patches:** xdelta, BPS, IPS and the like.
   - **Models:** an `.onnx` the recipe doesn't name, a model without a url, SHA-256 and licence, or one with no
     licence text in `LICENSES/`.
   - **Waivers:** `recipe/originals.json` lists your own art that was flagged by mistake, each with a reason. A
     near match then becomes a warning quoting the reason. An exact match can't be waived.

   The disc index (hashes, sizes and thumbnails) is made once, in about a minute, and kept on the player's machine.

## Doing what Minecraft packs do

Minecraft's best-known packs do much more than sharpen: Faithful's redraws, stylised looks, animated water and
lava, glowing ores, PBR (LabPBR normal and specular maps), random mob skins, connected glass, and items that change
picture by name. A Dark Cloud pack can do the same things and still ship no game art. Each one is either a
**step** (code plus numbers, run on the player's own pictures) or the pack's **own art**.

Every step takes an optional rule-mask, `where`. It is made of rules only, never a mask picture: alpha below or
above a value, brighter or darker than a value, near a colour, a saturation, a rectangle, or `not`.

| Step | Does | Writes |
|---|---|---|
| `upscale` | Lanczos, bicubic, nearest or a named ONNX model, with the edge, alpha and pure-black handling | the picture |
| `sharpen`, `grade`, `posterize`, `grain` | unsharp mask; brightness, contrast, saturation, gamma, hue, tint; colour levels; seeded film grain | the picture |
| `palette` | every texel to the nearest of the pack's own colours, with ordered dither (a pixel-art or console look) | the picture |
| `outline` | ink on strong edges and on the cut-out (a cel-shaded look) | the picture |
| `overlay` | the pack's own art over it: stretched or tiled, normal / multiply / screen / add / overlay | the picture |
| `normal` | a tangent-space normal map, from brightness as height | `<first level>_n.png`, Noktus's surface map name (world surfaces only) |
| `material` | metal and emissive by rule, roughness from brightness | `.mer.png` (proposal 15 tier 3) |
| `emissive` | a glow map by rule, with spread | `.emissive.png` |
| `animate` | pulse, flicker, scroll or shimmer frames, with the frame time in `generated.json` | `.frames.png` strip |
| `variants` | seeded hue and brightness variants, each with its own steps | `.variant1.png`… |

A toon pack is a short recipe:

```json
"groups": [{ "match": "textures/chara/**", "steps": [
  { "op": "upscale", "scale": 4 },
  { "op": "posterize", "levels": 6 },
  { "op": "outline", "threshold": 40, "width": 2 },
  { "op": "grade", "saturation": 1.25, "contrast": 1.1 },
  { "op": "normal", "strength": 3 },
  { "op": "emissive", "where": { "brighter_than": 235 }, "spread": 2 },
  { "op": "animate", "kind": "pulse", "frames": 8, "where": { "brighter_than": 200 } }
]}]
```

What each one needs from the engine:

| Minecraft feature | Here | Engine work |
|---|---|---|
| HD and redrawn textures | `upscale` and the steps; `use` for hand-painted originals | built (2, 4 or 8 times); the generated layer |
| Stylised looks (toon, pixel, painterly) | the steps above | nothing beyond that |
| Animated textures (`.mcmeta`) | `animate` | play a `.frames.png` strip at its frame time. The game already animates some pictures by copy and scroll, so the hook exists |
| Emissive (`_e` textures) | `emissive`, `material` | draw the emissive map unlit, after lighting |
| PBR (LabPBR) | `normal`, `material` | normal and occlusion maps built for world surfaces (docs/SURFACE_DETAIL.md, "Packs"); metal and roughness are proposal 15 tier 3 |
| Random textures | `variants` | pick a variant per model instance, by a stable seed |
| Connected textures (CTM) | not a step: it depends on the neighbours in the map | dungeon and town parts choose a tile from their neighbours; the pack names the tile set (its own art or steps) |
| Custom item textures by name or state (CIT) | `use` per condition | a texture swap under [03 conditions](03-conditions.md) |
| Custom sky, fog, colour maps | own art | proposal 15's per-zone looks |

The unpublished tool set above makes all of these files. Noktus draws the pictures and the normal and occlusion maps
of world surfaces today (a pack's normal map: red +u, green +v down the picture, blue not read). It ignores the
other maps and frames until it supports them.

## What a repainter does

Someone repainting by hand starts from the exported PNG, so their picture starts as derived. To ship it, it has to be
their own art: painted over a blank canvas at the same size, using the disc texture only as a reference beside it,
not as a layer. The ship check's near-match test is the safety net here, and it will flag a "repaint" that's really a
filtered copy.

## Build order

1. **Recipe mode, build and ship check.** Built in the separate tool set (2026-11-30), not yet published.
2. **Engine: pack textures at the game's paths, 2, 4 or 8 times.** Built (2026-11-30), with per-texture fallback.
3. **Engine: the generated layer** and the memory budget.
4. **Launcher: Build** with Lanczos and bicubic.
5. **Launcher: ONNX models**, if the owner takes ONNX Runtime.
6. **KTX2 cache** for big pictures.

## How to test it

- **Nothing shipped is derived:** the ship check run on a pack made only of upscales refuses it; on a pack of
  original art and a recipe it passes. A disc texture blurred, shrunk, recoloured or upscaled still gets caught.
- **Same recipe, same pictures:** two builds of one recipe on the same data give identical files (Lanczos exactly;
  ONNX within rounding on the same provider).
- **Fallback:** a pack with a broken PNG, a wrong aspect and a picture over the cap loads, logs three warnings and
  shows the game's own for those three.
- **Screenshots:** with the harness, a pack at 4x gives a sharper picture; turned off, the picture is identical to
  the game's.
- **Performance:** frame time and memory with every texture at 4x, against none.

## Open questions

- Does the launcher get ONNX Runtime, or do model recipes stay a separate tool's job?
- Where does the generated folder live on the Flatpak: the save folder, or the data folder beside `data.zip`?
- Should a recipe be allowed to name several packs' generated layers in order, or does each pack build its own?
- Should packs say which data version (`data_version.json`) they were tuned on, and refuse to build on another?
