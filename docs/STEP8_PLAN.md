# Step 8 plan

**Proposed 2026-11-14,** begun the same day on the owner's go-ahead ("continue to work on lighting and shadows until you need my input or they are
complete").

Step 8 in [BUILD_ORDER.md](BUILD_ORDER.md): shadow maps, with `SHADOW_MODEL` meshes as possible proxies; dungeon parts cast; the sun's lowest angle tuned by
eye; `kage__*` and `_k` removed, with a per-map check for lost contact shading.

## Where it starts

From the survey ("Lighting, shadow and water survey" in `MoonSea/MoonSea-notes.md`) and the code on 2026-11-14:

- **The game's shadows are stencil volumes** of separate low-poly meshes (`SHADOW_MODEL`: 351 of 640 villagers, 150 of 176 monsters, 24 of 386 town
  parts), cast along light 0 onto a flat plane under the caster, all darkened by one fixed amount. Noktus draws them as the `ShadowVolume` class: counted
  into the stencil, then one darkening that fog fades (`shadow_fog.frag`).
- **Characters** cast through `CCharacter::DrawShadow` → `MGDrawShadowFast` → `DrawShadowPass` (Chronicle's `mglib.cpp`). **Town parts** cast through
  six `EdFadedShadow` calls, which since step 7's slice 4b fade with the sun and moon. **Dungeon map parts cast none.**
- **Painted shade:** about 50 `kage__*` alpha cards, 57 `_k` shade meshes that don't move with the time of day, and the interiors' textures with furniture
  shadows painted on floors and walls (kept, decision 1).
- **Light:** since step 7, every lit mesh on the linear scene is lit for each pixel in linear light. The towns' light 0 follows the sun and moon
  (`EdSunAndMoonLight`), never lower than about 27 degrees (`EdLimitShadowLight`'s limit kept). Each draw carries its own lights; the scene the point
  lights light is the camera's when the first light is given.

## What it becomes

- **One shadowed light, the sun or moon,** given for the tick with the world's camera: a direction, and which of each draw's lights it is. A lit mesh
  in that scene loses that light where something stands between it and the light, softly (filtered), and keeps its ambient and every other light. So a
  shadow is as dark as the light it takes away, no longer one fixed darkening: deep at noon, faint at dusk, none where the light is faint already.
- **Cascaded shadow maps** over the camera's view, out to a shadow distance, texel-snapped so they don't shimmer as the camera moves.
- **What casts:** the world's solid meshes (the town's parts and ground, dungeon parts, characters, monsters, moving things), and cutouts (leaves,
  fences) through their alpha. Not skies, effects, water or the interface. The game's own shadow meshes aren't needed as proxies unless the real meshes
  cost too much: measured in slice 1.
- **What goes:** the stencil volumes and their plane, with modern light; `kage__*` and `_k`, map by map, checking each for lost contact shading
  (decision 8). Without modern light, everything stays as the game drew it.

## Slices

1. **Shadow maps in Noktus.** `Renderer::SetSun` (a direction, a shadow distance) given in the world's camera, which also fixes the scene point lights
   light; `DirectionalLight::shadowed` and `MeshDraw::casts_shadow`; cascades rendered from the tick's casters (depth only, cutouts through their
   alpha), between ticks with the casters where they are; the receivers' shadowed light filtered (PCF). Tests: a quad shadowed by a quad, soft at its
   edge, nothing shadowed past the shadow distance or where the light isn't shadowed, steady as the camera moves a little. Time measured on the
   scenes.
2. **Towns.** Chronicle gives the sun and moon as the shadowed light, the world's solid draws cast, and the stencil volumes and the towns' projected
   shadows stop with modern light. Compared by eye at every time of day.
3. **Dungeons and interiors.** Dungeon parts and monsters cast from the dungeon's light 0; in interiors, characters and moving things cast onto the
   painted map, which casts nothing (its shadows are painted).
4. **Painted shade.** `kage__*` and `_k` hidden with modern light, each map checked for lost contact shading; any that's lost is listed for the
   owner.
5. **Tuning.** Shadow distance, softness, bias, the sun's lowest angle (decision 3), and cost on the laptop. The owner judges.

## Built

- **Slice 1, 2026-11-14.** `Renderer::SetSun` (a direction and a shadow distance, in the world's camera, which also fixes the scene point lights
  light), `DirectionalLight::shadowed`, `MeshDraw::casts_shadow`.
  - **Cascades:** three, of 2048 texels, each a sphere around its slice of the view. Slices blend even and growing (0.75). The middle of each is held
    to whole texels; casters up to 2,000 units towards the sun count.
  - **Casters** (solid and cutout draws of the scene that cast) are drawn before anything on the screen, each where it stands at this moment.
    - A mesh posed once in the tick, and not drawn before its pose, is posed first (`PoseCastersEarly`), so its shadow has its body's pose.
    - Meshes made anew each tick are placed once, for the shadow and the screen alike.
    - Cutouts cast by the screen's own alpha rules.
  - **Receivers:** a lit mesh of the scene loses its shadowed lights by a 3×3 filtered comparison, moved a texel and a half off its surface, fading
    out over the last tenth of the shadow distance. It keeps its ambient and other lights, so a shadow is as dark as the light it takes away.
  - **Tests:** `tests/light.cpp` checks the shadow behind a caster, a soft edge, only the sun's light shadowed, only casters casting, none past the
    distance or without a sun, and a posed mesh casting its new pose.
  - **Cost:** about 0.25 ms of GPU time in Norune at 1280×720.
- **Slice 2, the towns, 2026-11-14.** Chronicle's `EdSetLightParam` says the main light is the sun or moon (`render::SetSunShadows`, 1,500 units).
  - The mirror takes the sun's direction from the first lit draw of the world, and marks each draw's light that falls the same way as shadowed. The
    world's lit draws on the screen in the ground, characters and moving parts passes cast.
  - The game's town shadows (`EdFadedShadow`) darken nothing where a sun was given, this tick or the last; nor do the shadow cards (`kage`,
    `FrameNameIsShade`). Past the shadow distance there are none.
  - `DC_NOKTUS_SHADOWS=0` keeps the game's.
  - **Measured:** Norune shows the cliff's, the fence's and Toan's shadows. Queens' narrow streets lie in the shade of its buildings, which is right for
    a 49-degree sun behind 300-unit walls but much darker than retail, for the owner to judge. Muska's rocks shade the sand.

## For the owner

1. **Dungeons and interiors.** Their floors' light is painted in: a dungeon's floors are self-lit (`__C`), and an interior's map is its painted light
   (decision 1). Real shadows take away a light, so they don't show on them, and characters would lose their shadows on the ground. Until a way is
   chosen, both keep the game's own shadows. Two ways:
   - darken a painted surface by a fixed share where it's in shadow, as the game's shadows did, but cast by real shapes from the dungeon's or room's
     light;
   - or light the painted surfaces with the light, so real shadows fall on them as on the towns, which changes their look more.
2. **The towns' look:** Queens and other close-built towns are much darker in the shade of their buildings than retail. Judge in play: shorter
   shadows (a higher lowest sun) or a lighter shade are both possible.
3. **Characters under a faint or flat light.** In Matataki's fog and in town map 4 the main light is faint, so Toan's real shadow is faint too and he
   loses the clear ground shadow the game always drew, which can read as floating. A soft contact shadow under characters (a small darkening at their
   feet, as many games keep beside real shadows) would hold them to the ground: for the owner to choose.
4. **Contact shading:** the `_k` shade meshes weren't seen in the harness's towns, and stay; the `kage` cards go where real shadows stand in.
