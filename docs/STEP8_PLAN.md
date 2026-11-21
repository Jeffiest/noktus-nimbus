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

- **Slice 3, dungeons and interiors, and contact shadows, 2026-11-16** (the owner's decisions 13 and 14 of that day).
  - **Every main light is a sun for shadows.** A dungeon's main light (`Draw_MainUnit`, 800 units) and an interior's (`MainDraw`, 600) are given as
    the shadowed light, as the towns' sun and moon are, and the game's own shadows give way wherever one was given (`SunShadows`, no longer only
    outdoors; `EdFadedShadow`; the dungeons' `MGEndDrawShadow`).
  - **Only what stands casts, indoors and underground.** Tried first with the maps casting too: their ceilings, decks and canopies put every floor in
    shade, and the Wise Owl Forest lost its green main light to a blue ambient. So indoors and in the dungeons the map receives and doesn't cast
    (the mirror's `casts_shadow`: the Ground pass casts only outdoors); characters, monsters and moving parts cast onto it.
  - **Dungeon maps cast up to a height, 2026-11-21** (decision 12, the owner's choice after seeing only Toan cast). The map, its chests and Atla
    cast again in the dungeons, cut at a height in the world (`MeshDraw::cast_up` and `cast_height`): `shadow.vert`'s `CUT` variant clips each
    caster there by `gl_ClipDistance`, the plane carried into the object's own space. Chronicle cuts 20 units above the player's feet
    (`render::SetMapCastsBelow`), just above Toan's head: in Divine Beast Cave the walls lean in from about 30 up, and by 60 shade the whole floor.
    Without clip distances a cut caster casts nothing, as before. `world_casts` stays off underground, so ambient occlusion still takes the main
    light there. `tests/light.cpp` checks a cut caster casts below the cut alone, the cut staying put as it moves. Interiors are unchanged.
  - **The dungeons' self-lit maps are lit** (`render::SetPaintedLit` around `DrawMap`, `frame.cpp`): a frame named 'C' takes half its painted colour
    as ambient and half from the main light, which is made as strong as lets a floor it falls on show its painted colour exactly (from no lower than
    a cosine of 0.35). Unshadowed floors look as before; a shadow takes half, as the game's dungeon shadows did (0x40). Lamps (`FrameNameIsLight`)
    stay lights. The shipwreck's map was 1,212 of 1,302 frames self-lit; the Wise Owl Forest's and the interiors' maps were mostly lit already.
  - **Interiors' maps take the room's fires** (point lights), over the light painted in their textures: at night, the lamp's pool lies on the wall
    over the painted one, as decision 13 accepts.
  - **No shadow from lower than 27 degrees** (decision 3), for every main light: the shadow map's direction is held there (`ShadowsFallingFrom`),
    the light itself unchanged. Matataki's in fog grew shorter; Moon Sea's was already at it.
  - **Contact shadows** (Noktus's `Renderer::AddContactShadow`, `ContactShadow`): a squat ellipsoid standing where something stands (its radius
    along the ground, seven tenths of that up and down), taking from the ambient and the scene's lights of lit surfaces in the scene (only where the sun's shadow map doesn't reach, 2026-11-16: in full sun it was a dark disc round the feet over the real shadow, and at dawn and night, the ambient then most of the light, still one beside it), not characters'
    (the Characters pass), the most right under it, less on what doesn't face up. Keyed, so it moves between ticks. The 16 nearest the camera a
    frame, each tested by every lit pixel. Chronicle gives one under every character and monster whose shadow the game draws (`CCharacter::DrawShadow`,
    `DrawShadowMonstor`): 9 units round at scale 1, taking 0.7 right under. `tests/light.cpp`. Under the feet in town map 4 the floor goes from 19 to
    8 levels.
  - **Measured:** all 55 scenes; beside the contact shadows round the feet, the dungeons and interiors change only where characters' real shadows fall.
- **Casters out of view, 2026-11-16** (the owner's report: shadows flickered as the camera turned, what cast them culled). The game drops each object
  whose box is off the screen, so its shadow went with it. `MeshDraw::shadow_only`: a draw cast into the sun's cascades and drawn nowhere else (not on
  the screen, in a reflection, the probe or ambient occlusion). Chronicle keeps a culled frame whose box, swept the way the sun's light falls as far
  as the shadows reach, still meets the view, and gives it so. The sweep takes the whole reach, the ground's height under a frame being unknown
  there: about a tenth more draws in Matataki and Queens, the GPU's time the same. `tests/light.cpp` checks such a draw casts and isn't seen. The
  towns' areas, which the game also culls whole, are large and weren't seen to drop casters.

## For the owner

1. ~~Dungeons and interiors~~ decided 2026-11-16: the painted surfaces lit (decision 13), built in slice 3. **To judge in play:** characters' shadows
   on dungeon and interior floors, and the interiors' fires over their painted light.
2. **The towns' look:** Queens and other close-built towns are much darker in the shade of their buildings than retail. Judge in play: shorter
   shadows (a higher lowest sun) or a lighter shade are both possible.
3. ~~Characters under a faint or flat light~~ decided 2026-11-16: contact shadows, always (decision 14), built in slice 3. **To judge in play:** their
   size and strength, and their cost on the laptop. In full sun they darkened on top of the real shadow (the owner: "looks kinda bad", 2026-11-16): where the sun's shadow map reaches they now darken nothing (and after the owner's look at dawn and night in Matataki, the same day, not the ambient either).
4. **Contact shading:** the `_k` shade meshes weren't seen in the harness's towns, and stay; the `kage` cards go where real shadows stand in.
