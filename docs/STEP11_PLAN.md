# Step 11 plan

**Agreed by the owner, 2026-11-18**, questions 1 to 4 decided as recommended; question 5 taken as recommended, to show at slice 4.

Step 11 in [BUILD_ORDER.md](BUILD_ORDER.md): the final re-tuning of every 3D effect for linear colour, on top of step 7's first pass. Depth of field
with a character rule, heat haze from depth, shimmer, lens flare (async depth), title trails and fog, frame feedback per tick (items 14 to 18 of the
renderer inventory in `MoonSea/MoonSea-notes.md`). Done when every effect passes side by side. Also on it since step 7: modern fire in place of the
heat bridge, and glows for the dungeons' halos.

## Where it starts

From a survey of Chronicle's and Noktus's code (2026-11-17, read, not run) and the harness's 55 scenes captured with linear light on and off
(`runs/step11-linear`, `runs/step11-gamma`).

**Side by side today:** linear light against off differs in nearly every scene, by steps 7 to 10's light (shadows, occlusion, water), not by effects:
`town_queens` 54 levels darker on average (its shade, STEP8 question 2), the towns 10 to 15, the title 1.4 (its trails and fog within a few levels).
The harness's scenes hold few effects, so effects need scenes of their own (slice 1) before anything can be judged side by side.

**Already done in earlier steps:**

- Modern depth of field and heat haze (step 7, 2a.1), replacing the game's layered snapshots; heat haze reads depth (item 16), depth of field and
  haze read depth as a texture (item 18).
- Mid-frame grabs (item 15) are render-graph steps (step 6, slice 6); water reads its own copy (step 10).
- Bloom, emissive surfaces and town fires' halos as glows (step 7, 2a.2), fires' light as point lights (step 7, 3).
- Fires' heat in place of the game's shimmer, as a bridge ([HEAT.md](HEAT.md)).

**What's left, by effect:**

- **Everything the game blends draws in the display's encoding** (the bridge, DECISIONS 2026-11-11): the first blended draw of a frame converts the
  screen to the encoding, and it stays so until depth of field or the finish. Effects, see-through surfaces, sky, water's game layers, the bee swarm.
  Light falls only on the solid world; effects add as the game's did, clamped at white, and never bloom.
- **Fires** (`CFireOmni`): towns, interiors, dungeons, the opening and the attract movie. Core and glow sprites drawn from a texture the game composes
  each tick (`blender`), additive and fogged, and a large halo. In towns, interiors and two of the opening's scenes the halo is a glow. In the
  dungeons the heat bridge ends the scene's light before the fires near the camera are drawn, so they keep the game's halo; the opening's first scene
  and the attract movie never ask for glows.
- **Battle and dungeon effects:** element trails and sparks, hit marks, heals, the swing trail, bombs and the shock wave (additive sprites); shot and
  magic effects, Atlamillia effects, chest, escape, character change, trap circle and cursors (meshes, blend from their data); footstep dust and floor
  items (alpha); the bee swarm (subtractive). All in the Effects pass but the bees.
- **Town effects:** smoke, Matataki's spray, the fishing float's rings (additive particles); ripples; thunder (light, already added as light).
- **Lens flare** (item 17): eight sprites and a full-screen tint, hidden behind geometry by a depth read that lags a tick. Its full-screen tint is a
  Window draw, which may end the frame's linear light early (inferred, to check).
- **Previous-frame feedback** (item 14): the title's trails (alpha 35), the opening's (40, the genie's 105) and the attract movie's (35) blend the
  last frame back each display frame, so at 120 frames a second a trail should fade twice as fast as at 60 (inferred from the code, to measure). The title's fog redraws the last frame in
  bands, likewise. The copy is taken after the interface.
- **Title, opening and attract** are one pass each, with their trails, fog and water inside (STATUS, Noticed): they need splitting first.
- **Fog** is mixed in the display's encoding for everything, additive effects included (DECISIONS: kept until step 11).
- **Depth of field** is drawn before the characters, so characters are never blurred, however far.

## Slices

In order, smallest and least visible first. Each is measured on the 55 scenes and new effect scenes, side by side with linear light off, and
reviewed before commit.

1. **Effect scenes for the harness.** The 55 scenes hold few effects: add battle scenes (a swing, a hit, a bomb, magic, an Atlamillia, the bees,
   a chest), the town's smoke, spray and float rings, the lens flare, and each fire kind, by scripted input. Nothing drawn changes.
2. **Title, opening and attract split into named passes** for their trails, fog and water, as the towns' are. Nothing drawn changes.
3. **Feedback once a tick** (item 14): the trails and the title's fog take the last tick's finished picture, not the last display frame's, so they
   look the same at any frame rate; taken before the interface, so the interface never trails.
4. **Lens flare** (item 17): whether the sun is hidden is read on the GPU in the same frame (its points tested against the scene's depth), not a
   tick late through the game; the flare's sprites added as light, so its full-screen tint no longer ends the frame's light.
5. **Effects as light.** The bridge's end for effects: an additive effect adds its light into the linear scene (emissive), matched so one layer over
   a mid-grey background adds what the game's did; alpha-blended effects composite in light; subtractive ones darken in light. Stacked layers may
   pass white and bloom, as light does (question 2). Each effect checked side by side.
6. **Fog in light** (question 3): fog mixed in linear light, its colour decoded and its strength remapped so a town's mid-distance looks as the game's;
   an additive effect deep in fog fades rather than turning the fog's colour.
7. **Modern fire** (question 1): Noktus draws each fire from Chronicle's place, kind, size and flicker: flame, glow, light and heat, in place of the
   game's sprites and its `blender` composite. The heat bridge (`EndLinearLight`) goes, and the dungeons' fires near the camera glow as the towns' do.
8. **Depth of field's character rule** (question 4).

## For the owner

Decided 2026-11-18: modern fire now, stacked effects bloom, fog in light remapped, characters blurred by distance (the followed one always sharp).

1. **Modern fire now?** DECISIONS put particles in Stage 2 (2026-11-03). Slice 7 brings fire's forward, fire alone (smoke, spray and the rest stay
   the game's sprites, as light): the flame drawn by Noktus, generated, holding no disc content. Or keep the game's flame sprites, drawn as light
   (slice 5), and only end the bridge so the dungeons' fires glow. Recommended: fire now, since the bridge and the dungeons' halos end with it.
2. **Stacked effects past white?** In the game a stack of additive sprites saturates to white and stops. As light it can pass white and bloom, which
   is how a modern effect reads, and in HDR it's a real highlight. Recommended: let them bloom, with the effects' light tunable by eye.
3. **Fog in light?** Mixed in light, a town's distance changes: what step 7 previewed went darker. Remapped to keep the game's mid-distance look,
   the near and far ends change a little. Recommended: fog in light, remapped, for the owner to judge by eye; or keep it as now.
4. **What's the character rule?** Today characters are drawn after the depth of field and stay sharp at any distance, as the game had them. Options:
   keep that; or blur characters as the world is, by their distance, so a villager far off softens with the houses behind them. Recommended: blur by
   distance, with the character the camera follows always sharp.
5. **Lens flare:** keep the game's eight sprites, driven by the new occlusion and drawn as light (recommended, as the game's art), or a modern flare
   drawn from bloom.

## Not in this step

- Smoke, spray and other particles as Noktus's own (Stage 2, DECISIONS).
- Presets' numbers for effects (step 12).
- The optimisation pass (STATUS, Noticed).
