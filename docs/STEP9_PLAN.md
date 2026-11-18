# Step 9 plan: ambient occlusion

**Begun 2026-11-15,** on the owner's decision that day: ambient occlusion in Stage 1, then the audio engine; light probes and bounce light moved
to Stage 2 (DECISIONS).

GI tier 2 in [ARCHITECTURE.md](ARCHITECTURE.md): the ambient floor (tier 1, built in step 7) isn't flat; corners and contact points darken. Done
when they darken where the ambient lights them, direct light (the sun, fires) untouched, at a cost the owner's laptop takes.

## How

1. **Depth first.**
   - Before anything is drawn on the screen, the frame's solid world (opaque and cutout meshes on the screen, of the camera the lights light) is
     drawn again as depth alone, at half the picture's size.
   - It uses the sun's shadow pipeline: depth alone, cutouts tested, from a matrix pushed for each draw.
   - Posed meshes are posed first, as the sun's casters and the reflection's meshes are.
   - The prepass's own depth, not the screen's: the screen's depth isn't whole until the frame is drawn, and its order is the game's.
2. **Occlusion from it** (`occlusion.frag`).
   - For each pixel, how much of the hemisphere above it the depth around blocks: horizon-based samples over a radius in metres
     (`VulkanHost::world_units_per_metre`), the normal from the depth.
   - Then a blur that keeps edges (by depth), at half size.
3. **Only the ambient** (`draw2d.frag`, `LinearLight`): a lit mesh's ambient is multiplied by the occlusion where it's drawn. *Widened
   2026-11-17 (DECISIONS): every light that casts no real shadow; see "Lights" below.*
   - Not the sun's or a fire's light; not unlit draws (the towns' baked parts, the interiors' lightmaps, which have theirs painted in); not
     the game's blends.
   - Only meshes in the lights' scene on the screen, before the split.
4. **Strength and radius by eye, for the owner;** a setting with the presets (step 12).

## Built

2026-11-15, all four parts of "How":

- `RenderOcclusion` in `renderer.cpp`, after the sun's shadows: the depth first, through `Pipelines::OcclusionDepth()` (the shadow's shaders,
  depth compared nearer-is-more), then `occlusion.frag` and `occlusion_blur.frag` at half the screen's size.
- `occlusion.frag`: GTAO (Ground Truth Ambient Occlusion, Jimenez et al. 2016), the owner's choice of 2026-11-15 over the first, HBAO+-like
  sampling. 4 slices turned evenly round the view (built in the eye's space, so perspective doesn't bunch them away from the picture's middle), each
  sampled along its own line on the screen, 4 steps a side, bunched towards the pixel, at texels' middles; the highest horizon each side, what's
  near the radius's edge fading out over its outer 60 %, only what rises above the pixel's surface by 3 degrees; the cosine-weighted light
  between the horizons worked out exactly. Turned by a 4 by 4 pattern. An open surface comes out exactly 1 at any slant.
- `occlusion_blur.frag`: the mean of the 4 by 4 around each texel, of texels within a tenth of its eye distance.
- `draw2d.frag`, `AmbientReaches`: the four texels around a pixel weighed by distance from its own eye distance as well as by place; none within a
  tenth, none applied (glass, a mesh posed differently from its depth).
- Its camera is the lights' scene's, or in a frame without lights the first lit solid mesh's on the screen, so occlusion doesn't come and go
  with the fires in range (`kObjectOccluded` marks what it applies to).
- Characters (`Pass::Characters`) are darkened by the world but never by themselves or each other: the depth first marks them in a mask beside
  it, and `occlusion.frag` leaves a character's samples on characters out. Their own hat brims and hair had darkened their faces in blotches,
  which the owner took for seeing through Toan's head (2026-11-15).
- `VulkanHost::ambient_occlusion`, on by default; Chronicle's `DC_NOKTUS_AO=0` turns it off, to compare.
- Radius 1 metre, strength 2 (the share reaching as GTAO works it out, raised to it), `VulkanHost::occlusion_radius` and `occlusion_strength`,
  samples out to 32 half-size texels (`kOcclusionMostPixels` in `renderer.cpp`). At first radius 1 and strength 1; the owner found it too faint
  (2026-11-17), and it became 2 and 1.5. Once it took lamps' and fires' light as well (Lights, below), the halo round what stands on the ground
  (stools, chests, a counter's foot) was too wide and dark (the owner, the same day): radius 1 again, which keeps the darkening where things
  meet the ground and pulls the halo in. Chronicle's `DC_NOKTUS_AO_STRENGTH` and `DC_NOKTUS_AO_RADIUS` tune them by eye.
- Tested: `noktus_light`, a corner darkens the ambient and eases out, an open wall doesn't; a light casting no shadow and a fire's are darkened,
  the sun's under its shadows isn't.

Measured on the RTX 3070 at 1920 by 1080: 0.1 to 0.5 ms a frame with GTAO (0.1 to 0.3 with the first sampling).

Seen in the harness: corners where walls meet the ground, around pillars, under feet, most in what the sun doesn't reach. Dungeons change
little: their fires light them, and occlusion took only from the ambient.

**Lights, 2026-11-17.** The owner found it not affecting interiors. It was there (shown raw: the floor's joints with the walls, round stools and
frames), but indoors and in dungeons nearly all the light is the main light and fires: the main light, marked the sun's for characters' shadows,
was left to a shadow the room's own furniture never casts (maps cast nothing indoors), and fires cast none. Now `OcclusionReaches` takes from
the ambient, point lights and unshadowed lights, and from the sun's light wherever it doesn't shade by the world's own shadows (past the shadow
distance, or `Sun::world_casts` false: Chronicle gives it only outdoors). In Matataki's bar (`i02h10`) the floor darkens round each stool's foot
and along the counter. Known cost: a wall lamp's pool on the wall right by its bracket is dimmer, the bracket counting as occluding it.

## After

Stage 2 adds two baked layers under GTAO: the world's occlusion baked when converted, and per-character AO maps (DECISIONS, "Ambient
occlusion beyond the screen", 2026-11-16).
