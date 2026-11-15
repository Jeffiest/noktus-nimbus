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
4. **Rivers.** The towns' rivers and lakes, drawn from the map's water parts: whether they join the water pass (refraction and reflections) or keep
   their scrolling textures. **For the owner.**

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
- **Slice 2, the mechanism, 2026-11-15, off by default.**
  - **How it works.** With `VulkanHost::water_clarity` above 0, water in the lit scene (`kObjectInScene`, now also given to water) tints what's
    behind it by its own colour once more for each clarity of depth seen through it, channel by channel (Beer-Lambert). The depth seen through is the
    eye distance from the water's surface to the scene's depth behind it, through the scene's inverse projection, held to eight clarities.
  - **Chronicle's switch.** `DC_NOKTUS_WATER_CLARITY` sets it.
  - **Why it's off.** The towns' water has no colour of its own: `fishing_sign`'s surfaces are 128, 128, 128, alpha 128 (the game's neutral), a
    clear refraction. So a colour by depth needs a colour the game doesn't give (for the owner, below).
  - **Tests:** `tests/water.cpp`. Water at half strength, seen through one clarity, halves what's behind once more.
  - **To do before it's turned on:**
    - It reads depth back to eye distance through the point lights' header, so it only runs in frames with a sun or a point light given, on the
      linear scene; a pit with no torch near would flicker between tinted and flat. Water needs a way back of its own: the draw's inverse
      projection, in its object constants, since the push block is full.
    - The tint multiplies in the display's encoding, as the game's blends do: halving the encoded value is about a fifth in linear light, which the
      clarity's tuning has to allow for.

## For the owner

0. **Water's colour by depth needs a colour.** The towns' water is neutral (a clear refraction), so the decided "tint is water colour by depth" has
   nothing to deepen. Options:
   - **(a)** the map's fog colour, from the game's own data;
   - **(b)** a colour chosen per map, kept in the recipes;
   - **(c)** one deep blue-green for all.

   Recommended: (a) by default, with (b) to override where it looks wrong. Until then it's off.
1. Whether water's look may change in Stage 1 beyond today's (slices 2 to 4), as decision 11 says it does, or only behind a setting.
2. Ambient occlusion appears under Stage 2 in DECISIONS.md and in Stage 1 in BUILD_ORDER.md (step 9). Which is meant?
