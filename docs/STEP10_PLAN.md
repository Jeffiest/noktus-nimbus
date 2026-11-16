# Step 10 plan: water

**Proposed 2026-11-15** and begun the same day, on the owner's direction to carry on through Stage 1 ("continue your work to complete stage 1 until
you need my input").

Step 10 in [BUILD_ORDER.md](BUILD_ORDER.md): one water pass reading the scene, replacing the frame grabs; colour by depth; real reflections. Town,
dungeon, title and attract surfaces, and rivers. Done when water looks better everywhere, and fishing and `in_water` behave exactly as before.

## Where it starts

From the survey ("Water" in `MoonSea/MoonSea-notes.md`) and Chronicle's `port/src/game/water.cpp` on 2026-11-15:

- **`CWater`:** a grid of heights (`Hamon`) over a flat quad, drawn by `DrawVu1` (a `PORT_OVERRIDE`).
  - Each vertex samples a copy of the frame where it lands on the screen, shifted by the slope of the heights (`distortion`).
  - The result is tinted by one colour for the surface (`SetColor`), and blended as the game's state says.
  - The heights don't lift the surface (`height_scale` 0 in every sample): only the sampling ripples.
- **The port's refraction** keeps things in front of the water from being pulled into it, with three targets:
  - a picture of the frame;
  - "water visible": the flat surface under the frame's depth test;
  - "water refracted": the rippled samples of "water visible" by their coverage.
  
  It is a frame-copy trick of the kind the owner's decision of 2026-11-15 replaces ("Chronicle says what and where; Noktus decides how it's drawn").
- **Where it's used:** town `WATER_SURFACE` (21 surfaces in 18 cfgs), dungeon `PT_WATER` (16 cfgs, the nearest surface only), the title and the
  attract movie.
- **Rivers and lakes** are map geometry with scrolling textures (`river_parts`), not `CWater`. There are no reflections anywhere: "reflection" is a
  mirrored cloud draw.
- **Gameplay**, kept exactly: `FishingSetWaterLevel`, the line and float's buoyancy, fish drawn under the surface and seen through it, `in_water`
  from `PT_WATER` bounds (splashes, sounds, walking), and the heal zones sharing that flag. None of it is in the drawing.

## Slices

1. **Water as Noktus's own, the same look.** Chronicle gives the surface as an ordinary mesh at the point in the frame the game draws it: its grid of
   vertices in the world, its tint and blend, and each vertex's ripple shift as a screen-placed uv, marked as water drawn from what's behind it
   (`MeshDraw::refracts`). Noktus refracts the screen as drawn so far, from a copy, in one draw: shifted by the ripple, and falling back to the pixel's
   own place where the shifted sample is nearer than the water. That replaces the three targets and the frame picture. Compared with today's pictures,
   it should be the same or near it. Slices 2 and 3 may want a call of its own, to carry the water's colour and what it reflects.
2. **Colour by depth.** Seen through more water, what's below takes more of the water's colour and less of its own (decision 11), from the scene's
   depth under the surface. Dungeon pits and town ponds checked by eye: **for the owner**.
3. **Reflections.**
   - The sky's colour and the scene reflected, as far as the screen shows it (screen-space reflections), mixed by the angle the surface is seen at
     (Fresnel).
   - Where a reflection leaves the screen, it falls back to the sky's colour.
   - Low keeps the sky alone.
   - **For the owner:** how strong, and whether rivers (map geometry) take part.
4. **Rivers.** The towns' rivers and lakes, drawn from the map's water parts, join the water pass, their scrolling textures kept as the pattern
   (decided 2026-11-16, built).

## Built

- **Slice 1, 2026-11-15.** `MeshDraw::refracts`:
  - **How it's drawn.** At such a draw, Noktus copies the screen as drawn so far and draws the mesh with the scene's depth attached read-only. Each
    pixel samples the copy where it lands, shifted by its uv (`UvSource::Screen`).
  - **Depth.** A sample nearer than the water itself is not used; the pixel's own place is taken instead (`draw2d.frag` with `REFRACT`).
  - **What it ignores.** The copy's alpha (as the game's texture alpha, fixed at full).
  - **What it writes.** No motion.
  - **Chronicle.** `CWater`'s draw (`water.cpp`) gives its rippled surface once, inside `render::RefractionScope`, wherever Noktus draws. The three
    targets and the frame picture stay only for Kazarov's renderer.
  - **Water that writes depth** (the dungeons'; the towns', the title's and the attract movie's don't) is drawn without writing it, then drawn again as
    depth alone, since depth can't be written while it's read. What's drawn after it behind it stays hidden, as on the PS2. Water reads the screen, so
    it's never moved in the frame's order.
  - **Where it can't be drawn from the screen as it stands** (into a surface, after the split, against the interface's depth), it's drawn from the last
    frame's picture, as the game's fallback was.
  - **Tests:** `tests/water.cpp`. What stands in front of the water isn't pulled into it, what's behind is seen shifted exactly as asked, and the water
    is hidden by what stands in front of it. Water writing depth is drawn the same, and what comes after it behind it stays hidden.
  - **Gaps:** each surface copies the whole screen and restarts the rendering twice. The water writes no motion, so TAA may smear its ripples.
  - **Measured:**
    - Of the 55 scenes, only `fishing_sign` changed, on 115 pixels along the bottom edge of the screen, where the copy is clamped.
    - `e02_morning` draws water every frame and is identical.
    - The harness's dungeon scenes draw no `CWater` surface.

- **Slice 1, fixed the same day:** water was marked untextured, so its colour was divided as an untextured mesh's is, which drew it at half its
  brightness. `fishing_sign`'s edge now differs from before the slice by 14 levels at most, where the copy is clamped at the screen's edge.
- **Slice 2, real water, 2026-11-15,** on the owner's direction that day ("more like real water ... in a PBR like way", "a slight shift to a fantasy
  blue if the water is too dull and grey"). On by default (`VulkanHost::water_clarity` 40; 0, or Chronicle's `DC_NOKTUS_WATER_CLARITY=0`, for water as
  the game drew it). In `draw2d.frag` with `REFRACT`, in linear light:
  - **Placement:** the water's own projection and its inverse are carried in its unused light slots, so its depth and reflections don't depend on the
    frame's lights. Its surface's normal comes from its pixels' places in the eye's space.
  - **Seen through:** what's behind (shifted by the ripple, as in slice 1) loses each channel with the depth of water between, red first
    (Beer-Lambert). The water's own colour, lit by the sky's brightness (the frame's fog colour, the horizon's), is scattered back in what's taken.
  - **Its colour:** the game's tint where it has one. Where it's grey, a fantasy blue: the towns' water is a clear 128, 128, 128.
  - **Reflected:** a ray from the eye bounced off the surface, marched over the screen's depth in 16 growing steps. Where it passes behind something
    drawn, it sees that, shifted by the ripple, fading to the sky towards the screen's edges; leaving the screen, it sees the sky (the fog colour).
    It is mixed in by Fresnel (Schlick, 0.02 square on), so water seen from above shows mostly what's under it, and at a glancing angle mirrors.
  - **Tests:** `tests/water.cpp`. The game's look (clarity 0), and through 40 units of the game's clear water, red falls and blue rises.
  - **Measured:**
    - In the harness, only `fishing_sign`'s strip of water at the screen's edge changes.
    - Run on to frame 1,000 at the fishing lake, the far water leans blue and reflects the waterfall and the sky. Judged by the owner in play.
  - **Lit by:** the brighter of the sky (fog) and the light on what's under the water, so a dungeon's black fog doesn't leave its water without
    colour.
  - **Only unlit water** takes it: its light slots carry the projection.
  - **Gaps:**
    - No highlight from the sun yet: its light is in the world's frame, the water's normal in the eye's.
    - What's drawn after the water (in the towns, Toan and the villagers) isn't reflected: the reflection reads the screen as it stood before.
    - TAA may smear the ripples, since water writes no motion.
    - The depth is in the eye's units, which follow the game's view scale, so the same clarity may read differently between maps.
    - Cost: up to 16 steps of the march for each water pixel. To be timed on the owner's laptop.

- **Slice 2 after the owner's first look, 2026-11-15.** The owner found the water "too flat and thus looks more like a mirror especially at high
  angles", "too opaque" to see the fish, "about 50% more clear" wanted, and its polygons showing. Measured at Matataki's lake (`--town-place
  640,0,1100,1` and `700,0,1170,0`):
  - **Why it read as a mirror:** Fresnel was right (2% from above, about 10% at the shore's 24 degrees), but where a reflection left the screen it
    showed the fog's colour, 0.35 in linear light, while the sky the frame draws is 0.09: the game's fog never fully reaches its colour. Over a lake bed
    of 0.002 to 0.007, that veil hid it from every angle. The sky is now what the frame drew along the top of the screen (8 reads), not less than a
    quarter of the fog's colour (looking down, the top of the screen is the bed); a reflection leaving by the top takes what's at the edge above it.
  - **Waves:** eight, laid where the water is in the world, in metres (`VulkanHost::world_units_per_metre`; Chronicle gives 10, Toan standing about
    14), so they stay put as the camera moves and as the dungeons' water is moved to the nearest pool. They run from 2.6 m down to 0.15 m, their
    directions turning by the golden angle so they don't repeat, moving as deep water's do and slowed for a lake, in slow gusts. Each fades where a
    pixel covers too much of it. Their slope tilts the normal the Fresnel and the reflection use, and bends what's seen through (where the tilt takes
    the surface's place, through the water's own projection), fully from 0.8 m of depth. The plane's axes reach the eye's space from how the world's
    place and the eye's change across a pixel. Time is the ticks', as the heat's. `kObjectWater` carries the water's world placement in `normal_axes`
    and `world_u`, and the frame on the target in `world_v`, so a letterboxed frame's bars aren't taken for sky.
  - **Clearer:** `water_clarity` 60 by default (from 40), the half again the owner asked.
  - **Tests:** `tests/water.cpp`: real water's waves sway what's seen through it from tick to tick; the game's water holds still.
  - **Gaps:**
    - The game's ripple is still a shift for each vertex of its coarse grid, interpolated across each triangle: the waves mask its facets rather than
      remove them. The lake bed seen through clearer water is the map's own low-polygon ground.
    - Untested: that the waves hold still in the world while the camera moves, horizontal water seen at a slant (the case the axes are solved for),
      the sky taken from the frame, and letterboxing.
    - `kSkyOfFog` (a quarter of the fog's colour as the least sky) was measured at one lake.
    - The sky is read 8 times for each water pixel, though it's the same for the whole frame: once a frame would do.
    - No quality setting yet: the quality table's "Reflections, Low: sky only" and its empty water row aren't built, and the clarity is read at start.
  - **To verify, by the owner:** the waves' size and speed; whether the fish now show in the fishing game; the dock view of their screenshot, which the
    harness didn't reach (the shore and overhead views did). The constants are at the top of the water's part of `draw2d.frag`.

- **Slice 3, planar reflections, 2026-11-15,** on the owner's decision that day (DECISIONS: "I strongly dislike screenspace reflections over water
  when rotating the camera"). On by default (`VulkanHost::planar_reflections`; Chronicle's `DC_NOKTUS_REFLECTIONS=screen` for screen-space ones).
  - **How (`FindReflection`, `RenderReflection` in `renderer.cpp`):** after the sun's shadows and before anything reaches the screen, the nearest
    water drawn from what's behind it gives its plane. Its rest height is the median of its points, since the game's ripples lift its grid by up to 7 units. The tick's solid
    world (opaque and cutout meshes on the screen, and the sky) is drawn again from the camera mirrored in that plane, into an image half the screen's
    size. Everything below the plane is cut away (`kObjectClipped`; the plane rides in `previous_mvp`, which a surface's draw never uses). Each mesh
    drawn gets a second set of constants after the tick's own. Culling turns round in the mirror. Everything solid in the tick is in it, whatever the
    order it was drawn in, so the towns' characters, drawn after the water, are reflected too.
  - **The water reads it** where the pixel is, swayed by the waves' tilt and the game's ripple (`kWaveMirror`), in place of the march over the
    screen. Other water within 1.5 units of the same plane reads it too. Water in other planes still marches.
  - **Also fixed:** water's place on the screen was carried from its vertices and interpolated with perspective across each triangle, which bent
    what's seen through and reflected along the game's coarse grid. Water now takes its place from where it's drawn and only its ripple from its
    vertices.
  - **Tests:** `tests/water.cpp`: a red post standing on the water, drawn after it, shows in the planar reflection and not in the screen-space one.
  - **Measured:** offscreen at 1280×720 on the RTX 3070, the shore's frame took 2.09 ms against 2.06 with screen-space reflections. Of the 55 harness
    scenes, only `fishing_sign`'s strip of water changed.
  - **Characters' poses:** meshes in the reflection are posed before it's drawn, as the sun's casters are, so a character is reflected in the pose it's
    drawn in.
  - **Gaps:**
    - No quality setting yet: planar is on unless switched off, until the presets (step 12) put it at High.
    - A mesh posed more than once in a tick is reflected in the pose it holds as the frame begins, as for the sun's shadows.
    - Every solid mesh is recorded twice; meshes wholly below the water aren't skipped, since their boxes aren't known while a frame is played.
    - Where the reflection draws nothing (what the game draws flat or blended), the water shows the frame's sky there.
    - The reflection is drawn as the game's surfaces are: lit by the game's own lights, without the screen's linear light, the sun's shadows or the
      point lights (fires), and without the game's blended draws (its fog layers, effects, see-through surfaces). So a reflected scene can read
      brighter or plainer than the scene itself, the sky above all.
    - One plane a frame. Water elsewhere marches over the screen until generic cube maps (below) catch what it misses.
    - The dungeons' water (moved to the nearest pool) and the title's and attract movie's aren't checked yet.
    - To be timed on the owner's laptop.
- **Slice 4, generic cube maps for screen-space reflections, planned:** below High, reflections march over the screen as now, and where they miss
  (leaving the screen, or nothing found), they read a cube map in place of the frame's sky colour.
  - **4a, generated from the sky** (agreed with the owner, 2026-11-15): a small cube map made from the frame's own sky: the sky drawn above, the
    horizon's haze, the ground below. Made each frame, so it follows the time of day. **Built the same day:**
    - `sky_cube.comp` fills a 32-texel cube in the world's directions, in linear light, at the frame's first water, from the screen just copied for
      it. Above, the sky along the top of the frame; at the horizon, at least a third of the fog's colour; below, the horizon darkened.
    - Up is the scene's light's, or else the water's plane, or else y.
    - The water reads it (binding 6, `kWaterEnvironment`) along its reflection, turned into the world by the eye's turn (in an unlit draw's unused
      linear light slots).
    - It's used wherever the screen-space march finds nothing, in place of the frame's sky colour and the guess from the frame's top edge, and
      wherever the planar reflection drew nothing.
    - **Test:** a screen-space reflection that finds nothing shows the red sky the frame drew. It doesn't tell the cube from the sky colour it
      replaced, since both come from the same sky.
    - **Seen at the shore:** with screen-space reflections, the dock's posts no longer show where the march missed. The top-edge guess caught them,
      and the cube, made of the sky alone, can't. That's what 4b is for.
    - **Gaps:** `kSkyOfFog` is defined in both `sky_cube.comp` and `draw2d.frag`; each water pixel still reads the frame's sky 8 times for its light,
      which the cube could hold once a frame.
  - **4b, the ideal: made from each area** (the owner, 2026-11-15): a cube map of the area itself, drawn around a point with the same redraw as the
    planar reflection (six faces). It takes 4a's place, and is the same machinery as step 9's probes. **Built the same day, as a probe
    (`RenderProbeFace`):**
    - Each frame, one face of the cube is drawn from the camera's place into a 32-texel surface. At the frame's first water it's laid over that
      face's sky by what it covers, so nothing drawn keeps the sky. A whole cube takes six frames, so it follows the area, the time of day and
      Georama's changes without being told.
    - A cube's faces turn a camera's hand round, so where the camera's isn't mirrored, the probe turns the meshes' culling round (`Faced`).
    - What's drawn: the tick's solid world and its sky, as the planar reflection's, but not characters (they'd fill it with Toan's back) and not
      water.
    - Until all six faces are drawn (from the start, after a frame without water, or when the camera has moved more than 5 metres since the last
      face), the faces still missing are the sky's (4a).
    - Only without planar reflections (with them, the cube fills only what the mirror missed, and 4a's does), and only on the linear scene, as the
      cube holds linear light.
    - **Test:** without planar reflections, a tall post drawn after the water and culled on its back, which the screen-space march can't see,
      shows in the water once the probe has drawn round. Without the culling turned round it doesn't.
    - **Seen at the shore,** with screen-space reflections: the water shows the area's own sky dome where the march misses, near what the planar
      reflection shows. The posts are too thin for 32 texels a face.
    - **Gaps:**
      - A third set of each mesh's constants, and the solid world recorded again each frame for 32 texels: a face every few frames, or only while the
        camera moves, would cost less.
      - The probe stands at the camera, not by the water; a probe fixed in each area is the owner's ideal's fuller form, with step 9's.
      - Lit by the game's own lights, as the reflection is.
      - Probes placed in the area, rather than one at the camera, are step 9's.
- **Slice 4, rivers and lakes, built 2026-11-16** (the owner's decision 15: "Real water, texture kept"). The towns' rivers and lakes are the
  water pieces `CEditGround::DrawWater` draws in the water pass over each river or lake cell (`river_parts[7]`), and the map's fixed water.
  - **Noktus:** `MeshDraw::water_pattern`: a refracting, unlit draw whose uvs are a texture's (`UvSource::Mesh`) is real water as `CWater`'s
    surfaces are, at its own place on the screen, with that texture laid over it as its pattern (binding 8). The pattern's brightness bends what's
    seen through the water by its slope across the screen (40 pixels a unit), and it's laid over at 35%, by its own alpha. Lying flat the water is
    drawn whole, whatever the game's blend; standing upright, the pattern is drawn whole at its own alpha, as the game drew it. Where water can't be
    drawn from the screen, the pattern as it is, at its own alpha. `tests/water.cpp`: the water's red along its middle spreads 2 levels without a
    pattern, 227 with.
  - **One copy for a run of water** (from review): a river is drawn a tile at a time, so water drawn one after another now shares the copy of the
    screen taken before the first; anything else drawn between takes a fresh one. A copy each would have cost a whole screen's copy a tile, and
    each tile would have seen the tiles before it, tinted twice along their borders.
  - **Chronicle:** `render::RiverWaterScope` around `DrawWater`; the mirror makes a textured draw inside it real water with its texture as the
    pattern, if it's opaque or mixes by alpha (not a layer it adds) and is mapped by its own uvs. A frame whose world box stands taller than half its narrower width (a waterfall: Queens' `taki`, Matataki's falls) is left as the game
    drew it, lit: as real water it lost its white falling water.
  - **Seen:** Queens' canal goes from a murky green to clearer water reflecting the pale sky; Matataki's falls are as before, the pool at their
    foot real water. 4 of the 55 scenes change, only there.
  - **For the owner:** the pattern's share and flow in play, with a river of your own in Georama (the harness's save shows none).

- **Ray tracing, kept in mind, not wired (the owner, 2026-11-15):**
  - A ray-traced reflection would take the planar one's place for water, and could serve every surface. It fills the same image the water already
    reads, so `Water()` wouldn't change.
  - It needs acceleration structures of the scene: the meshes' buffers made with the acceleration-structure build-input usage, and a top level
    rebuilt each tick from the same records the reflection replays.
  - It needs a hit shader to light what's hit as the screen does, and so the same lighting functions in a form a hit shader can call.
  - It needs a denoiser that follows the motion vectors FSR and DLSS already take.
  - It needs hardware that has it: the owner's laptop T1200 has no ray-tracing cores.
  - None of it is built.

## For the owner

0. **Decided 2026-11-15:** real water, a fantasy blue where the game's is grey (DECISIONS). The owner judges slice 2 in play: its blue, how clear it
   is, and how strongly it reflects.
1. **Decided 2026-11-15:** water's look changes by default (DECISIONS).
2. ~~Ambient occlusion in Stage 1 or 2~~ answered 2026-11-15: screen-space (GTAO) in Stage 1, step 9; baked AO in Stage 2.
