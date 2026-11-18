# Fires' heat

**Built 2026-11-15** on the owner's decisions of that day (see [DECISIONS.md](DECISIONS.md)): "Chronicle says what and where; Noktus decides how it's
drawn", and "Fires' heat shimmer is replaced by a modern one".

## The game's shimmer

`CFireOmni::DrawRaster`, run for each dungeon fire near the camera (`CDungeonMap::DrawRaster`), on the dungeon floors with wall torches:

- **The copy.** It copies a strip of the screen around the fire into the `blender` texture, each pair of rows shifted sideways by a wave. The edges are
  softened by an alpha mask. It works at PS2 field resolution, half the frame's height.
- **The paste.** It lays the strip back over the fire. That is the shimmer, with no depth: whatever is in the strip wavers, in front of the fire or behind.
- **The glow.** `blender` is also the texture the flames' glow layer is drawn from (`CFireOmni::DrawFire`). In the dungeons, that glow is the copied strip.
  Elsewhere, where the copy never runs, it's the texture's own art.

## What replaces it

- **Chronicle** tells Noktus where each fire is (`render::ApplyHeat`), at the point in the frame where the game drew its shimmer. It still makes the
  copy, because the flames' glow is drawn from it, but doesn't lay it back.
- **Noktus** (`Renderer::ApplyHeat`, `heat.frag`) copies the part of the screen the columns read, then bends what's behind each fire's column of rising
  air.
  - The bend is two rising ripples at the column's own scale, strongest just over the flame and easing out upwards and to the sides.
  - It reads the scene's depth: nothing nearer than the fire is bent, and nothing is bent from in front of it.
  - Each fire is one scissored draw, at the scene's size (so it follows the render scale, and no longer splits the frame early).
- `DC_NOKTUS_HEAT=0` keeps the game's shimmer, for comparison.

## The bridge

The game's paste reached Noktus through the interface's layer. Laying that layer on the screen ended the frame's linear light, so the fires' glows drawn
after it were blended on the finished picture. Blended in the linear scene instead, they wash the torch and the wall around it in orange (measured in
`cutscene_dbc`: the same with bloom off, gone with the linear scene off).

So Chronicle ends the frame's linear light itself after giving the heat (`Renderer::EndLinearLight`, a call of its own, so `ApplyHeat` stays as it
should be once the bridge goes). It does so exactly where the game's paste would have been laid back: `CFireOmni::DrawRaster` notes it, and the dungeon
asks (`TakeShimmerShown`). With that, the torch in `cutscene_dbc` looks as before, the shimmer aside. It stays until
the fires are drawn as Noktus's own: flame, glow, light and heat, from the fire's place and size (the decision on particles, brought forward when the
owner chooses).

**Gaps:**

- When the mirror has no world camera yet, Chronicle gives no heat, and the frame has no shimmer at all. The game's paste is still left out.
- A column at the edge of a letterboxed frame can bend in a few pixels of the bars. The haze keeps to the frame, but the heat's constants have no room
  left for it.
- The bend writes no motion, so TAA softens it, as it does the haze.

## Modern fire

Since step 11 (2026-11-18), with modern fire (Chronicle's `render::ModernFire`), the fires are Noktus's own flames (`Renderer::AddFire`): the game's
copy of the screen into `blender` and the bridge's `EndLinearLight` are left out, and the heat stays as above. `DC_NOKTUS_FIRE_GAME=1` brings the game's
flames and this bridge back, to compare. See [STEP11_PLAN.md](STEP11_PLAN.md), slice 7.

## Tests

`tests/heat.cpp`:

- what's behind the column is bent;
- what's nearer, and everything outside the column, stays as drawn;
- the air moves from tick to tick;
- sources that aren't finite, have no size, or stand behind the eye bend nothing;
- `EndLinearLight` changes nothing without the linear scene, and with it, a glow added after it blends on the finished picture.
