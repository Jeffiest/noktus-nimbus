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
- **Previous-frame feedback** (item 14) is already once a tick: the title's trails (alpha 35), the opening's (40, the genie's 105) and the attract
  movie's (35) blend back `LastFrame()`, which Noktus copies from a tick's own finished picture only, never a frame between ticks (`EndFrame`), so a
  trail looks the same at any frame rate. The title's fog redraws Chronicle's own snapshot, taken once a tick.
- **Title, opening and attract** are one pass each, with their trails, fog and water inside (STATUS, Noticed): they need splitting first.
- **Fog** is mixed in the display's encoding for everything, additive effects included (DECISIONS: kept until step 11).
- **Depth of field** is drawn before the characters, so characters are never blurred, however far.

## Slices

In order, smallest and least visible first. Each is measured on the 55 scenes and new effect scenes, side by side with linear light off, and
reviewed before commit.

1. **Effect scenes for the harness.** **Built 2026-11-18:** `effect_swing` (a sword swing and its trail, Cross at 640 in the Wise Owl Forest),
   `effect_atla` and `effect_chest` (`--dungeon-open`), `effect_spray` (Matataki's waterfall); each repeats exactly. Not yet: hits, bombs, magic
   and the bees, which need monsters near or items set to use; the lens flare, whose sun the town camera's fixed pitch keeps out of view from the
   places tried (found in slice 4). Fires were covered already (`cutscene_dbc`, `temple_s40`, the towns at night, `interior_i01h01_night`).
2. ~~Title, opening and attract split into named passes~~ not needed: nothing left in this step depends on it (STATUS, Noticed, keeps the note).
3. ~~Feedback once a tick~~ found built (see above).
4. ~~Lens flare~~ found in place (2026-11-18): the town's flare already reads depth asynchronously, a tick late (`render::ReadDepth`,
   `DepthResult`), and hides the flare correctly behind what stands in front (checked in Muska Lacka at 17:00, the sun behind a hut). Forced on,
   it looks the same with linear light on and off: the game's eight sprites and its full-screen tint, which is strong when the sun is near the
   frame's middle (alpha up to 100 of 128), as the game made it. It shows rarely: the sun's point must be on screen, in the sky, between about 5:45
   and 17:45, and the town camera's pitch is fixed; and the game tests a point some 40 rows below where its sun is drawn. Nothing changed.
5. **Effects as light,** tried 2026-11-18 and not kept; the owner confirmed keeping the game's look on 2026-11-19 (modern effects are Stage 2's
   particles, as fire's were brought forward). What the owner chose, stacked effects passing white to bloom,
   the bridge already gives: the screen holds the encoding in floats, unclamped, so layers add past 1 (two layers over a quarter 249, six 254,
   `tests/linear.cpp`) and the frame's finish decodes them to light past white for bloom; each layer still adds exactly what it added in the game.
   Drawn as light instead (what an additive layer added in the encoding turned to light as over the game's middling dark, a quarter; darkening
   by its alpha raised to 2.2; the Effects pass's alpha sprites blended in light), one layer matched the game only over that dark: Matataki's spray
   over the bright water lost most of its white, the opening's purple lamps and the Atlamillia's green turned to pale blobs, and the torches
   changed little (`runs/step11-fxlight`, `cmp1.png`, `cmp2.png`). So effects stay on the bridge.
6. **Fog in light** (question 3). **Built 2026-11-18, then turned off by default the same day, the owner's choice:** what covers in the scene,
   lit or not (the towns' baked parts are unlit), solid or see-through, can be fogged in light (`FogInLight` in `draw2d.frag`, `kFogInLight`),
   each channel's share set so a surface of 0.35 in the display's encoding fogs exactly as the game's did; darker ones lift more, brighter ones
   less, as fog in light does. Alpha-blended effects (smoke, spray, dust) count as covering too. What adds, takes away or darkens keeps the game's
   mix. `VulkanHost::fog_in_light`, off; Chronicle's
   `DC_NOKTUS_FOG_LIGHT=1` turns it on, to compare. `tests/linear.cpp`: a middling surface half in fog 146 both ways, a dark one 108 in the
   encoding and 132 in light, a see-through one as a solid one.
   - Why off: in play, Matataki's tree house (`matataki_fog`) faded to a ghost while its trunk and vines, see-through and then still on the game's
     mix, stayed clear. Its fog's colour (about 0.5) is far brighter than its distance under linear light (the cliffs' blue about 0.06), so mixed
     in light the far darks lift into one grey: the cliffs lost their colour and the house nearly vanished, see-through parts fogged alike or not
     (`runs/fog-house`, `fog_options.png`). The first measure, a mean of +4 levels over the scene, hid it. The game's mix, kept, is what the old
     renderer shows.
7. **Modern fire** (question 1). **Built 2026-11-18:** `Renderer::AddFire` (`Fire`: foot, height, width, light, fog, key), drawn where it's given
   as light added to the linear scene (`Tick::DrawFires`, `fire.frag`): a tongue of flame rising from its foot, torn into strands by rising,
   turning noise, bending and swaying, dark red through a deep orange and yellow to white at its hottest; generated, with nothing of the game's
   art; hidden pixel by pixel where the scene stands nearer, as a glow is; nothing once the frame's light has ended. Chronicle's `GiveFlame`
   (`firelight.cpp`) gives it from `CFireOmni::DrawFire` in place of the core and flame sprites: foot 6 units below the game's flame middle at
   scale 1, 15 tall and 10 wide, its tip where the game's sprite's top was, light 1.4 (`DC_NOKTUS_FLAME` scales it), fogged as the game's sprite
   was. The dungeons' shimmer copy and the heat bridge's `EndLinearLight` are left out with it, so the dungeons' fires near the camera glow
   as the towns' do; their glows at the dungeons' share of light (0.45, `HaloAsGlow(true)`). `DC_NOKTUS_FIRE_GAME=1` draws the game's flames,
   to compare. `tests/fire.cpp`: light where it stands and none beside, its heart past white, hidden by what's nearer and not by what's beyond,
   nothing in all fog, after the frame's light, or behind the eye. **2026-12-12 (owner's playtest):** its body stands half its width in front
   of its foot, wrapping a torch's head; one burning in a cup (`Fire::cupped`: the towns' fires, `FlameInCup` around their `DrawFire`) a
   fifth of that at its foot, rising to all of it halfway up, so a sconce's bowl seen from below hides what burns inside it.
   - Measured (`runs/fire-all-new` against `runs/fire-all-game`, the same build): only scenes with fires change. Queens' and Matataki's torches
     at night are small upright flames where the game's were round blobs; the temple's braziers and the cave torch's close-up stand partly out of
     the frame, as the game's did.
   - Found on the way: a hash of `fract(sin(...))` loses its fine variation at large inputs in single precision, which flattened the flame in
     the game where the test was fine; a sine-free hash and time kept under 600 seconds fixed it.
   - Not yet: the flame writes no motion, so TAA may soften it as it does the heat.
   - **Flames glow from themselves** (2026-11-18, the owner: a glow beside the flame read as a glowing ball giving the light, not the flame; light
     emitters should glow as a modern game's do). A fire may glow (`Fire::glow`): drawn again at that share of its light into the frame's glows at
     bloom's first level, so bloom spreads its glow from the flame's own shape as it flickers; a far one's half width never under 6 of that
     image's pixels (`kFlameGlowLeastPixels`), its light shared over it, so it doesn't pulse as it moves. Chronicle gives a fire whose halo would
     have been a glow (`HaloGlowWanted`) a glow of 4 (`kFlameGlow`, `DC_NOKTUS_GLOW` scales it; the dungeons' at their share), its halo left out;
     a halo without a flame (a lamp the game shows by its halo alone) keeps the glow (`GiveHaloGlow`). `tests/fire.cpp`: a glowing flame blooms
     round about, not without bloom, and a far one gives about the same light wherever it falls (within 1.25; 1.66 times at a glow's least).
   - **Candles and lamps** (2026-11-18, the owner). Candles (`CCandleEffect`, Matataki's and Muska Lacka's interiors) are the renderer's flame,
     burning calmly (`Fire::calm`: a steady teardrop, hottest low in its heart, a slow lean and a flicker of brightness), from the wick up, the size
     the game's sprite's flame was (`GiveCandleFlame`, 0.8 of its half height tall, 0.55 of its half width wide), glowing at half a fire's glow;
     the halo the game drew round some is left out (`HaloSpared`), the game's flicker still run so its random numbers go as they did. Lamps the
     game shows by their halo alone (two-layer fires drawing only the halo, its core sprite blown up: Norune's and Queens' street lamps, Norune's
     interiors' small ones) are the renderer's flame inside them, 0.6 of a torch's at the halo's scale, seen through their glass as the halo was,
     glowing from itself (`GiveLampFlame`), in place of the glow. `tests/fire.cpp`: a calm flame adds light where it stands and none beside it.
8. **Depth of field's character rule** (question 4). **Built 2026-11-18** in Chronicle: in a town, with the renderer's depth of field and outside
   events, the depth of field is asked for after the characters, shadows and moving parts (`focus_after_characters` in `editloop.cpp`), before the
   effects, so characters blur by their own distance as the world does, and the heat haze sharing the call (Muska's, from about 916 units)
   bends far characters too. The blur begins 600 units out and the camera follows its character from
   under 100, so that one is always sharp. Events (whose backdrop is drawn before the characters), the dungeons' events, the title, opening and
   attract movie, and the game's own depth of field keep the game's place. Measured: the towns change by a level or less but at the edges of the
   followed character's silhouette (Queens' morning, up to 14 levels on 36 pixels of Toan's hat against the blurred street).

## For the owner

Decided 2026-11-18: modern fire now, stacked effects bloom, fog in light remapped (then, seen in Matataki, the game's fog kept by default), characters
blurred by distance (the followed one always sharp).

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
