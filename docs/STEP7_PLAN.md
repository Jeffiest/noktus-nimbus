# Step 7 plan

**Proposed 2026-11-11.** The owner chose questions 2 to 5 the same day, as recommended: see [DECISIONS.md](DECISIONS.md). Slice 0 begun on their go-ahead.

Step 7 in [BUILD_ORDER.md](BUILD_ORDER.md): the scene goes linear with a neutral tone map, a first pass over the game's blends follows at once, then per-pixel light from the game's presets, a sun arc with the moon fading in, event script lights, thunder, an ambient floor (GI tier 1), real part lamps and fires, interiors' painted light kept as lightmaps, and a minimum brightness on faces. Done when each time of day looks correct in every scene, and dark maps stay dark.

## Where it starts

Read from the code on 2026-11-11, and measured where it says so:

- **Everything is in gamma.** The scene is RGBA16F holding today's gamma values (step 5). Textures are sampled as stored, blends happen on gamma values, and the output pass sends the picture as it is in SDR, or decodes it with gamma 2.2 for HDR.
- **Light is per vertex and per draw.** `mesh.vert` sums up to 4 directional lights over ambient, saturating at twice a texture's brightness (`kBrightest`, 255/128), and each `MeshDraw` carries its own `Lighting`. Nothing is lit per pixel, and there are no point lights.
- **The clamp.** `draw2d.frag` clamps what it writes to 0..1, as an 8-bit target would. That stopgap was agreed to go when the scene goes linear: see [DECISIONS.md](DECISIONS.md).
- **Linear, measured in step 5.** Today's colours blended in linear, with no lighting or tuning, in `MoonSea/disc-derived/runs/linear-preview`. Half the scenes barely change: the median is 2.9% of pixels off by more than 16 levels. Fog and haze change a lot, mostly darker: `attract` 57%, `matataki_fog` 38%, `town_muska` 33%, `town_matataki` 28%.
- **The game's light data** is in the survey under "Lighting, shadow and water survey" in `MoonSea/MoonSea-notes.md`. In brief:
  - cfg presets by time;
  - event scripts setting lights;
  - 27 part lamp records;
  - about 490 fire records, none of which lights anything today;
  - `CFakePointLight` on the player near town fires;
  - interiors with morning, evening and night textures.

## Order of work

From what changes least towards what changes most. Linear stays behind a switch until slice 2 is accepted, so the game never ships with blends that are wrong.

Every slice ends with all 54 scenes captured, slice 0's included. Exact comparison still holds wherever nothing should change: the interface, unlit 2D, and every slice with the switch off. Where light changes on purpose, the owner judges side by side, with slice 0's numbers beside the pictures. As in step 6, no difference passes quietly.

0. **Time of day in the harness.** Built 2026-11-11: what was added is in [the harness README](../tools/harness/README.md). Norune, Matataki, Queens and Muska each have morning, day, evening and night, and so does Norune's interior `i01h01`. The dark dungeon floor is `dungeon_moon_sea` (62% of it near black). **Gaps:** `town_map4` has one time, and there's no fire-lit dungeon floor: Divine Beast Cave's is still in its tutorial pages at frame 3,000, so sub map 40's braziers stand in. Run on step 5's linear preview, `looks.py` marks `main_menu` and `bait_board` as darks lifted (the pause screen's darkening, by 9.5 levels) and `attract` as darks crushed, for slice 2.
   - Each town gets scenes at morning, day, evening and night. A Chronicle hook sets the clock on a jump, in `port/src`, never `ps2/src`.
   - Add an interior at each of its times, a dark dungeon floor, a fire-lit floor and a thunder moment.
   - A "looks correct" report goes with the pictures:
     - side-by-side sheets;
     - mean brightness and colour in a grid of regions;
     - how much of the picture is near black, against the reference, which is how "dark maps stay dark" gets checked rather than assumed.
1. **Linear, behind `DC_NOKTUS_LINEAR`.** Built 2026-11-11 (`VulkanHost::linear`; Chronicle reads `DC_NOKTUS_LINEAR=1`). What was built differs from the first plan in three ways, all for later slices to take further:
   - **Linear blending, not yet linear shading.** Each draw shades as today, in the display's encoding (texture times colour, light and fog), and decodes only what it writes, so blends work on light. Textures stay 8-bit and aren't read through sRGB views; filtering stays in the encoding. Linear shading comes with per-pixel light in slice 3, which is where it means something.
   - **The frame's finish.** Until it, the screen and effect surfaces hold linear light; at it (`FinishScene`, a compute pass in place, no extra image) the screen is tone-mapped (SDR) and encoded, and every surface still holding linear light is encoded with it, not tone-mapped, so it can be brought back exactly; from then the frame runs exactly as before: the interface, 2D over the frame, anti-aliasing, the output pass, the feedback copies. It comes at the first of: the interface laid on the screen; 2D on the screen in the Overlay, Menu, Fade, Title or Screen passes, or a full-frame (Cover or Window) picture outside depth of field and the shadows' darkening; a copy that would mix kinds; the frame's end. Copies keep to one kind: linear light never goes into an 8-bit texture, and a surface holding a finished picture is brought back to linear, exactly, before linear light is drawn or copied onto part of it (water copies part of the screen every frame). The cost of encoding surfaces without the tone map: a surface's highlights drawn back after the finish clip where the screen's eased, as Divine Beast Cave's torch shimmer shows (closer to the picture with linear off than tone-mapping them was: a mean 5.2 levels off in the flame, against 6.2). Traced in the harness: towns, Georama, fishing and the temple finish at the frame's end or a loading fade; the title, opening and attract at their own full-frame pictures; Divine Beast Cave and Demon Shaft when the interface is laid on the screen during the Effects pass, so their later effects blend in the encoding. No copy finished a frame early. Every surface holding linear light is encoded at every finish, at its full size, whether it's read again or not: a cost to measure. Two smaller costs from review: an only-encoded surface copied onto the finished screen can carry values past 1 to the interface and anti-aliasing until the output pass clamps them; and pictures of the finished screen (the last frame, for feedback, and grabs after the finish) are eased again when drawn back into the linear scene, so feedback trails' highlights settle a little dimmer.
   - **The clamp per draw stays,** as the GS's texture function saturates; what's gone is the 8-bit target's clamp, so light added up passes white and the tone map eases it.
   - **The tone map's offset for darks is off** (`VulkanHost::tone_map_toe`, Chronicle's `DC_NOKTUS_TONE_TOE`): Khronos PBR Neutral's reference 0.04 cancels the specular lift of PBR surfaces, which the game's haven't, and crushes its darks: Queens at night 50.6 to 25.9 in mean brightness, near black 7% to 56% of the picture; four of five scenes tried marked darks crushed. For the owner to confirm.
   - **Checked:** `tests/linear.cpp` (16 checks: blending in light, untouched art and grey round trips, white to 241, added light unclipped, fades and the interface as before, grabs and copies both ways, surfaces not finished twice, near white kept in a surface for ten frames without drifting), `tools/validate.sh` clean; all 54 scenes with it off identical to the reference but the two known text scenes. With it on (`runs/step7-linear-on4/looks`), as step 5's preview found: most scenes barely change; nothing's darks lift any more (the pause screen's darkening is the game's again); the skies and haze of Matataki, Muska and Queens darken most (Muska's sky by up to 127 levels), `attract` and `muska_night` gain near black. The cause, for slice 2: the game fades sky layers and additive light by vertex colour, which shading applies before decoding, so a layer at half strength gives a fifth of its light, not half. **To verify:** HDR on the owner's display (the finish leaves light past white for the output pass there, and a picture read back in HDR clips it); cost, while the machine is shared.
2. **The first pass over the blends.**
   - **Fog** is mixed in the shader. It keeps today's look by mixing in display encoding, since fog is a colour the game paints, not a medium yet. Step 11 revisits it with haze.
   - **Blends:** alpha-blended surfaces and effects stay linear, as PBR wants.
   - **Tuning:** where a scene goes wrong, the effect's own colour or alpha is tuned by class, and each change is listed. The preview's worst scenes come first: attract, Matataki's fog, Muska.
   - **Effects reading the scene:** depth of field, haze and water now read linear float.
   - **Default:** once the owner accepts the result, linear becomes the default and the switch goes.
3. **Per-pixel light.**
   - The same lights as today, with diffuse light worked out for each pixel in a mesh fragment shader of its own.
   - No specular: the game's surfaces are rough, and Stage 2's material maps add it.
   - Light past twice the texture's brightness no longer clips per channel. It reaches the tone map, which eases it, and in HDR it becomes highlights. This is the first place the look changes on purpose.
4. **The scene's light, in Noktus's words.**
   - **Light for the whole tick:** a sun and a moon, the ambient floor and the fog, in place of copies on every draw. Per-draw adjustments stay per draw: `CHARA_AMBIENT`, the `__T` boost, tints.
   - **Sun arc** (survey decision 4): the sun's direction follows the time of day along an arc, with the presets' colours. The sun fades out as the moon fades in.
   - **Scripted lights still win:** what event scripts and the title and opening set is unchanged.
   - **Thunder** becomes a flash of light rather than a tint.
   - **Ambient** becomes the ambient floor, from each scene's retail `AMBIENT`.
5. **Point lights.**
   - Small real lights with a limited radius (decision 5):
     - fires (`CFireOmni`, `PT_FIRE`, and town and interior fire records);
     - the 27 part lamps;
     - the Atlamillia lamp.
   - They're drawn by clustered forward lighting: see the owner's question 3.
   - Each light keeps a key, so it moves between ticks like everything else. A fire's flicker comes from its own animation.
   - `CFakePointLight` goes once the fire it faked lights the player.
6. **Interiors, faces and the frame-name flags.**
   - **Interiors:** their painted morning, evening and night light stays as lightmaps (decision 1). The map isn't lit a second time, and real light falls only on characters and moving things.
   - **Faces and eyes** (`__C`) are lit, with a minimum brightness (decision 2).
   - **`__T` and `__APP`:** `__T` keeps its flat look (decision 7). `__APP` stays additive, with a light of its own where it's a lamp.
7. **Every time of day.** Every scene at each time, in the game, judged by the owner. The sun's lowest point, light strengths and the ambient floor are tuned by eye, and dark maps stay dark. Then step 7 is done.

## Speed

The speed goal in [DECISIONS.md](DECISIONS.md) stands. Per-pixel light and clustering add GPU work. Each slice measures GPU time by pass on the 54 scenes, and the owner measures the laptop at slices 3 and 5.

**Not measured while the owner's other project is building (2026-11-11):** the machine isn't steady enough for timing then, so those numbers wait.

## For the owner

1. **This plan,** and the order of the slices.
2. **The tone map.** Decided 2026-11-11, as recommended: Khronos PBR Neutral.
   - It leaves colours up to about 0.8 exactly as they are and eases only what's brighter, so most of the picture stays as today's while bright light stops clipping.
   - ACES shifts hues and adds contrast. AgX washes out saturated colour. Neither suits "look like Chronicle".
   - Inferred, not measured: the first pictures come in slice 1.
3. **Point lights.** Decided 2026-11-11: clustered forward, as recommended. A small compute pass sorts lights into a grid of the view, and each pixel reads only its own cell's lights.
   - The alternative is a short light list per draw. It's simpler, but breaks on the large map meshes drawn piece by piece from one mesh, which would need every fire on the floor.
   - Clustered is what modern forward renderers use, and steps 8 and 9 build on it.
4. **The interface outside linear.** Decided 2026-11-11, as recommended: kept in display encoding and laid over after the tone map, so retail 2D stays exact.
   - The cost: 2D among the scene (`Layer2D::World`) is linear like the scene, so a sprite in the world may blend a little differently from one on the interface.
5. **Fog's look kept** in slice 2 by mixing it in display encoding, until step 11. Decided 2026-11-11, as recommended, since otherwise towns go darker, as the preview shows.

## Not in this step

- Shadow maps (step 8): the stencil volumes and `kage__*` stay.
- Ambient occlusion, probes and bounce (step 9).
- Water's own pass (step 10).
- Final effect tuning and haze from depth (step 11).
- Presets' numbers (step 12).
