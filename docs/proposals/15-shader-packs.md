# 15. Shader packs: let players change how the game looks

## The gap

The renderer is good, and nobody can change it except by changing the engine. Minecraft shows how much players care
about this: shader packs are some of its most downloaded mods, and they turn the same blocks into a different-looking
game.

## How other games do it

- **Minecraft Java: OptiFine and Iris.** A shader pack is a zip of GLSL programs for the renderer's named stages:
  `gbuffers_*` for each kind of geometry, `shadow`, `deferred*`, `composite*` and `final`.
  - A properties file defines options, and the game builds a settings screen from them.
  - Iris compiles packs at runtime and swaps them without restarting.
  - The cost: packs depend on the renderer's internals, so they break when it changes, and a bad one can freeze the
    GPU.
- **Minecraft Bedrock "Vibrant Visuals"** went the other way. No custom shaders; instead resource packs give each
  texture a texture set (color, a metal/emissive/roughness map, a normal or height map) and the game's own lighting
  uses them. Packs also tune fog, water, sky and lighting with JSON.
- **ReShade** works on any game: post-process shaders on the final picture, plus depth. Noktus already keeps depth clean
  "for tools such as ReShade" (its DECISIONS.md).
- **Skyrim ENB** replaces lighting and post-processing through a hooked graphics API.

The lesson: three different things, with very different costs. Tuning the existing look as data is safe. Post-process
shaders at named points are mid-risk and very popular. Replacing the whole pipeline (Iris-style `gbuffers`) is the most
powerful and breaks every time the renderer changes.

## What exists today

- **Noktus** (checked at a3ff3eae, 2026-12-06):
  - **Shaders are GLSL** (`src/vulkan/shaders/`) compiled to SPIR-V at build time by `glslangValidator` and embedded
    in the executable as headers (`CMakeLists.txt`; used by `src/vulkan/pipelines.cpp`). Nothing is loaded at runtime
    except the pipeline cache.
  - **The frame:** sky probe, cascaded shadows, GTAO-style AO, clustered lights (up to 256), planar reflections,
    water, bloom, glow, fire, depth of field, haze, heat, tone mapping (Khronos PBR Neutral), then SMAA or TAA. HDR10
    and scRGB output are supported.
  - **Materials** (`include/noktus/material.hpp`): a colour texture, tint, an emissive factor, blend and lit/fog
    switches. There is no roughness or metal.
  - **Surface detail:** the world's surfaces (towns, interiors, Georama and dungeon parts) get a normal map and an
    occlusion map that the converter bakes from the game's own textures, handed over with the draw
    (`MeshDraw::detail_normal`, `detail_occlusion`). A pack can replace either at any size (docs/SURFACE_DETAIL.md).
    Characters carry per-vertex occlusion baked from their shape (docs/MODEL_FRAMEWORK.md).
  - **Player settings** are in `config.json` in the save folder (`video.*`: render scale, AA, shadows, AO, lights,
    reflections, water, glow, surface detail, pack textures; docs/PC.md).
  - **Finer knobs** are only environment variables (`DC_NOKTUS_BLOOM`, `DC_NOKTUS_AO_STRENGTH`,
    `DC_NOKTUS_WATER_CLARITY`, `DC_NOKTUS_TONE_TOE`). More tunables sit in `VulkanHost` with no file to set them.
- **MoonMod:** no shader or post-processing API. Only fog and lights per floor (`dungeons.lighting_set`).

## Proposal

Four tiers, each separate. Tier 1 alone is already worth having.

**Tier 1: "looks" as data.** No shader code. A `look` document sets the renderer's existing tunables and adds a color
grade, by place and time:

```json
{
  "schema_version": 1,
  "kind": "look",
  "id": "mymod:storybook",
  "name": "mymod.storybook.name",
  "settings": {
    "bloom": 0.6,
    "ao_strength": 1.2,
    "water_clarity": 0.8,
    "tone_map_toe": 0.15,
    "saturation": 1.1,
    "color_grade": "mymod/looks/storybook_lut.png"
  },
  "places": [
    { "where": { "in_dungeon": "vanilla:moon_sea" }, "settings": { "color_grade": "mymod/looks/moon_lut.png" } },
    { "where": { "in_town": true, "time": "night" }, "settings": { "bloom": 0.9 } }
  ]
}
```

- **Color grades:** a `color_grade` is a 3D lookup table stored as a PNG strip, applied in the tone-map pass
  (`finish.comp`). It's the one new shader feature this tier needs.
- **Choosing:** the player picks a look in the video settings.
- **Safety:** nothing here can crash the GPU.

**Tier 2: post-process shader packs.** Pack GLSL runs at a few named points in the frame, with fixed inputs:

| Point | Runs | Inputs |
|---|---|---|
| `before_tonemap` | in linear HDR, after bloom | color (HDR), depth, motion vectors |
| `after_tonemap` | before AA | color (display), depth |
| `final` | after AA, before output | color, depth |

```json
{
  "schema_version": 1,
  "kind": "shader_pack",
  "id": "mymod:painterly",
  "passes": [
    { "at": "after_tonemap", "shader": "mymod/shaders/kuwahara.frag", "scale": 1.0 },
    { "at": "final", "shader": "mymod/shaders/paper.frag", "textures": { "paper": "mymod/paper.png" } }
  ],
  "options": [
    { "id": "radius", "type": "int", "min": 1, "max": 8, "default": 4, "label": "mymod.radius" },
    { "id": "paper", "type": "bool", "default": true, "label": "mymod.paper" }
  ]
}
```

- **Compiling:** shaders are compiled at load with the glslang library. The build only runs the `glslangValidator`
  program, so linking the library into the game is a new dependency and the owner's call. They're checked with
  `spirv-val`, and given their inputs through a fixed set of bindings in a header the engine provides.
- **Options:** they become specialization constants, or a small uniform block. A settings screen is built from them,
  the way Iris builds one from shader properties.
- **Failures:** a compile error turns the pack off with the error shown. If the GPU is lost while a pack is on, the
  pack starts off next time.

**Tier 3: material texture sets** (the Bedrock approach). Packs give textures extra maps, beside the levels they
already replace:

```
textures/<folder>/<first level>.png
textures/<folder>/<first level>_n.png        normal (built, world surfaces only)
textures/<folder>/<first level>_o.png        occlusion (built, world surfaces only)
textures/<folder>/<first level>.mer.png      metal, emissive, roughness
```

The renderer's own lighting uses them. Normal and occlusion maps are already drawn for world surfaces. What's left
needs Noktus to take roughness, metal and an emissive map, normal maps on characters and items, and the lit shader to
use them. That's a renderer feature first and a modding feature second, so it's SirFancyBacon's call.
It's also the tier that makes the biggest difference to how the game looks with a good texture pack.

**Tier 4, not proposed: replacing the pipeline.** Iris-style packs that rewrite geometry and lighting shaders depend on
every internal detail of the renderer and break with each change. Tiers 2 and 3 give most of the look for a fraction of
the cost. If tier 4 is ever wanted, it should come after the renderer has stopped changing.

## How to build it

1. **Tier 1 tunables:** move the environment-variable knobs and the useful `VulkanHost` tunables into a `look` structure
   that a document can set, with today's values as the vanilla look.
2. **Color grade LUT** in `finish.comp`.
3. **Looks per place and time,** with easing between them (MoonMod already eases lighting between zones).
4. **Runtime glslang and one point (`final`),** with the input header, validation and the turn-off-on-failure rule.
5. **Options and the settings screen** (with [07](07-ui-screens.md) if built).
6. **The other two points,** with depth and motion vectors.
7. **Tier 3,** if the renderer takes the extra material inputs.

## How to test it

- **Screenshots:** each look and each sample shader pack has a `tools/harness` scene set. With the vanilla look,
  `tools/harness/run.sh` must show no difference.
- **Failure checks:**
  - a pack with a compile error loads with the error and no crash;
  - a pack that reads a binding that doesn't exist is refused at validation.
- **Performance:** GPU time on the harness scenes with each sample pack, against vanilla. **To verify:** which tool
  measures it now; `tools/harness/perf.py` left with Kazarov's renderer (docs/PERFORMANCE.md).
- **Device lost:** a test build forces the device-lost path with a pack on, then checks the pack starts off next time.
  This tests the recovery without needing a real GPU hang.

## Effort and risks

- **Effort:** steps 1 to 3 take about a week. Step 4 is about a week. Steps 5 and 6 are about a week. Step 7 is
  renderer work, sized by SirFancyBacon.
- **Risks:**
  - a pack shader can hang the GPU;
  - the named points become an API the renderer has to keep.
  Fixed inputs, a short list of points, validation and auto-off keep both small.

## Works with

- [08](08-effects-and-materials.md): particles and lights.
- [12](12-new-assets.md): the texture files tier 3 uses.
- [03](03-conditions.md): the `where` conditions on looks.
- [07](07-ui-screens.md): the options screen.

## Open questions

- Should a look or shader pack be allowed to turn off settings the player chose (AO, bloom), or only add to them?
- Should tier 2 run before or after the HUD? Most players expect post effects not to blur the menus, so before, with the
  HUD drawn after.
