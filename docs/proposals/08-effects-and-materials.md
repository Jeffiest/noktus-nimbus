# 08. Effects, lights and materials

## The gap

A mod that adds a fire sword wants flames on the blade and orange light on the walls. A monster mod wants a glow. A
texture mod wants its new metal to look like metal under the new renderer. Today a mod can do none of this as data.

## How other games do it

- **Minecraft Bedrock:** particles are JSON, with emitters, lifetimes, curves for size and color, and textures.
- **Minecraft Java:** shader packs (Iris/OptiFine) replace the lighting entirely, and resource packs can add PBR maps
  (LabPBR).
- **Skyrim ENB:** replaces the renderer's post-processing. Meshes carry their own lights and materials.
- **Garry's Mod:** materials are small text files (`.vmt`) that pick a shader and its parameters. Effects are Lua.

The lesson: three separate things, each as data. Particle emitters, attachable lights, and material settings per
texture. Custom shaders are a fourth thing, much riskier, and usually kept apart.

## What exists today

- **MoonMod:** `effects.burst` with six built-in effects.
- **Noktus (2026-12-06):** Noktus Nimbus is a modern renderer (light, shadows, AO, HDR, SMAA, TAA, bloom, water,
  reflections). Packs reach it only through pictures and models.
  - **Lights:** clustered point lights, up to 256 (`kMostPointLights`, `src/vulkan/pipelines.hpp`; the
    `video.lights` setting is 32, 64, 128 or 256). A pack can't add one.
  - **Materials:** `noktus::Material` (`include/noktus/material.hpp`) has albedo, blend, alpha test, `lit`, `fogged`,
    `tint` and `emissive`. There is no roughness or metal.
  - **Normal and occlusion maps, world only.** Since 2026-12-01 towns, interiors and dungeon parts are drawn with a
    normal map and an occlusion map baked from their own textures (`MeshDraw::detail_normal`, `detail_occlusion`;
    docs/SURFACE_DETAIL.md). A pack replaces a map with a picture at its path (`<picture>_n.png`, `<picture>_o.png`).
    Characters, monsters, items and effects have none.
  - **Pack pictures and models.** A pack's PNG or KTX2 at a texture level's path replaces it, up to 8 times the
    detail (docs/PC.md, 2026-11-30). A pack's glTF at a model's export path replaces the model, and is drawn as its
    glTF material says: alpha mode, double-sided, unlit as self-lit, emissive as glowing with its own picture (no
    point light), base colour as a tint
    (docs/MODEL_FRAMEWORK.md, section 6, 2026-12-02). That is the one way a pack makes something glow today.
  - **Glow on the game's own models** is still read from frame names and codes (`FrameNameIsLight` in
    `port/src/game/dataset.cpp`, used in `port/src/game/frame.cpp`).
  - **Effects** are retail's; nothing makes particles from data.

## Proposal

**Particle emitters:**

```json
{
  "schema_version": 1,
  "kind": "particle",
  "id": "mymod:blade_flame",
  "texture": "mymod/flame.png",
  "blend": "additive",
  "rate": 40,
  "lifetime": [0.3, 0.6],
  "velocity": { "min": [0, 0.5, 0], "max": [0, 1.2, 0] },
  "size": { "curve": [[0, 0.2], [1, 0.0]] },
  "color": { "curve": [[0, "#ffd060"], [0.6, "#ff5010"], [1, "#30000000"]] },
  "light": { "intensity": 0.5 }
}
```

**Lights** that attach to something:

```json
{
  "schema_version": 1,
  "kind": "light",
  "id": "mymod:blade_glow",
  "color": "#ff8030",
  "radius": 4.0,
  "intensity": 2.0,
  "flicker": { "amount": 0.2, "speed": 8 }
}
```

**Attaching** works the same for both: a weapon, a monster's bone, a georama part or a map position.

```json
{
  "schema_version": 1,
  "kind": "attach_effects",
  "id": "mymod:fire_sword_fx",
  "to": { "weapon": "mymod:fire_sword", "bone": "blade_tip" },
  "effects": ["mymod:blade_flame", "mymod:blade_glow"],
  "when": { "holding": true }
}
```

**Material settings** per texture, using only what `noktus::Material` already has. A pack can already do this for a
model it replaces, through the glTF's material. A material patch does it for the game's own models without replacing
them: make something glow, or stop glowing, without the frame-name guess, tint it, or switch off lighting and fog:

```json
{
  "schema_version": 1,
  "kind": "material_patch",
  "materials": [
    { "texture": "mon_dran_eye", "emissive": "#40ff40", "emissive_strength": 3.0 },
    { "texture": "e01_lamp", "emissive": null },
    { "texture": "wep_sword_01", "tint": "#e0e8ff" }
  ]
}
```

Roughness and metal would need the renderer to take them first. Normal and occlusion maps it takes already, on world
surfaces, and packs replace those by path; naming one for a character or a weapon waits on the renderer drawing them
there. They're part of [15 shader packs](15-shader-packs.md), tier 3.

**Custom shaders aren't covered here.** They're [15 shader packs](15-shader-packs.md).

**Budgets.** Each pack gets caps on emitters, live particles and lights. Over the cap, the newest is dropped and the
report says so, so one bad pack can't sink the frame rate.

## How to build it

This depends most on how the renderer is built, so the steps are the shape of the work, not a recipe:

1. **Material patches first.** They set fields `noktus::Material` already has, and the patch is checked where
   `FrameNameIsLight` guesses today. A texture's path, the one export-png writes and pack pictures already replace
   (`textures/img/p_0.png`), gives a stable name to patch.
2. **Lights.** Add pack lights to the clustered light list (up to 256), within each pack's cap.
3. **Particles.** Start with CPU simulation and batched quads, drawn in the transparent pass. Move to the GPU later
   only if needed.
4. **Attachment points** to bones, weapons and parts.
5. **Replace MoonMod's six bursts** with particle documents in the vanilla pack, so `effects.burst` becomes "play
   this particle".

## How to test it

- **Screenshots:** a test scene per effect kind, kept as a `tools/harness` scene, compared at the usual size.
- **Performance:** GPU time with the caps maxed, against the same run without the pack. **To verify:** which tool
  measures it; `perf.py` left with Kazarov's renderer (docs/PERFORMANCE.md).
- **Validator:** checks textures exist, curves are ordered, colors parse and values sit inside the caps.

## Effort and risks

- **Effort:** material patches take 2 to 3 days, lights 2 to 3 days (the renderer already takes 256), and particles
  about a week.
- **Risk:** this is the proposal most tied to SirFancyBacon's own work. It should follow his renderer plans, not lead
  them.

## Works with

- [03](03-conditions.md): `when` on attachments.
- [05](05-monsters-and-ai.md): effects on pack monsters.
- [10](10-authoring-tools.md): a particle preview tool.

## Open questions

- How should pack lights share the 256 with the game's own, and with the player's `video.lights` setting?
- Should materials be patched per texture name or per model? A pack's glTF already gives per-model materials.
