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
3. **Only the ambient** (`draw2d.frag`, `LinearLight`): a lit mesh's ambient is multiplied by the occlusion where it's drawn.
   - Not the sun's or a fire's light; not unlit draws (the towns' baked parts, the interiors' lightmaps, which have theirs painted in); not
     the game's blends.
   - Only meshes in the lights' scene on the screen, before the split.
4. **Strength and radius by eye, for the owner;** a setting with the presets (step 12).

## Built

Nothing yet.
