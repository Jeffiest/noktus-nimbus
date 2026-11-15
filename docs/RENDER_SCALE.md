# Render scale

**Built 2026-11-15** on the owner's direction: a lower resolution for speed, with the menus kept at full resolution, as modern games do.

`SetRenderScale` (and `VulkanHost::render_scale`) sets the picture's size by the window's, each way: from a quarter to 2. Above 1 is supersampling
(step 6, slice 8). Below 1 the scene is drawn smaller and scaled up with Catmull-Rom. In both cases the interface stays at the window's own size.

## The split

At 1, nothing here applies: the frame is drawn as before, on one target the window's size.

At any other scale, a frame is drawn on two targets:

- **The scene** is drawn on `target_`, at the picture's size, as every frame was. The linear scene's finish, bloom, depth of field, haze and
  anti-aliasing all work at this size.
- **At the split**, the scene is finished and anti-aliased, then scaled into `window_`, at the window's size. The scaling uses the output pass's own
  filtering, its values left as they are: Catmull-Rom up, or the four-read footprint average down. From then on `window_` is the screen.
- **After the split**, everything is drawn on `window_` at the window's size: the interface's target (also the window's size) laid on it, the
  menus' models, fades, and whatever else follows.

The split comes once a frame, the first time any of these happens:

- the interface's target is laid on the screen;
- a draw of the interface's class reaches the screen;
- a draw or clear of the `Menu` pass reaches the screen;
- the frame ends.

The title's own pass stays with the scene, so its 3D is finished and lit as at 1. Its interface still splits.

**What doesn't split.** Two cases keep the split from coming early. Both were found in the dungeons on the owner's laptop: there, before them, every
torch glow after the split was drawn at the window's size, and the effects pass took 6 to 11 ms.

- **Before the split, a step that reads the screen** (a grab, a copy from it, the depth of field) doesn't lay what the interface holds of its own. It
  reads the scene alone, and the interface is laid at the split. A copy onto the screen still lays it first, so the copy covers it as before.
- **A fire's heat shimmer** copies the scene above the fire and lays it back wavering, through the interface's layer. Noktus remembers which surfaces
  hold a picture of the screen (grabbed, copied or drawn from one, until they're freed or wholly copied over from a plain picture), and marks 2D
  drawn from them.
  - When the interface's target holds only such pictures, it's laid on the scene at the scene's size, without splitting.
  - At 1 they go into the interface's target as before, so nothing changes there. Drawn straight onto the linear scene instead, they changed colour
    (the flame turned to an orange haze), so they stay in the target.
  - **Gaps:** the opening frames of a cutscene's fire paste the surface before it has been given a picture of the screen, so those frames still
    split early (`cutscene_dbc`, a fifth of its frames). A surface that once held a picture of the screen and is cleared and reused for interface
    art stays marked, and that art is laid at the scene's size when nothing else of the interface's is held. Copies outside a tick, meshes drawn
    into a surface, and the last frame's picture don't mark anything.

**Depth after the split.** A draw that tests depth on `window_` needs depth of the window's size. The scene's depth is carried to it the first time
such a draw comes, each pixel taking the texel under its middle. The interface's own depth is carried the same way, where at 1 it's copied. A frame
whose draws after the split never test depth carries nothing. The carry is chosen by what the GPU can do:

- **a nearest blit**, depth and stencil both, so the shadow volumes' marks come across too;
- **where depth can't be blitted**, drawn from the depth read as a texture (`depth_copy.frag`), with the stencil cleared;
- **where neither works**, only cleared.

**What stays with the scene.** These keep the picture's size and work only before the split:

- motion and TAA's jitter;
- depth of field and haze (skipped after it);
- the shadow volumes' darkening by fog;
- the scene's depth, and the depth reads the game asks for.

The game's feedback picture, the last frame, stays at the picture's size: a frame finished on `window_` is filtered down into it.

**What looks different at a scale other than 1.** Whatever the game draws after the split is drawn at the window's size, after the scene's finish: no
motion or TAA, no tone map or bloom. On most frames that's only the interface and the menus. Where the game lays its interface partway through the
world, it isn't: some floors lay it during the effects pass (Divine Beast Cave and Demon Shaft, as traced in step 7), so their later effects are drawn
sharper and without anti-aliasing over the scaled-up scene.

## Tests

`tests/anti_aliasing.cpp`, at half size:

- the scene is read at the window's size, its flat areas exact and its edges soft over a few pixels;
- the interface over it has hard edges, with TAA too;
- the world drawn after a quad of the interface's layer drawn from a grab is still drawn at the scene's size;
- set back to 1, every edge is as drawn.

## Not yet

- Scaling made for games (FSR, DLSS, XeSS): they take the scene and its motion at the picture's size and give it at the window's, in the split's
  place.
- `object_pixels_`, each mesh's pixel size for the tick, is worked out from the screen at the tick's start. So a mesh drawn after the split uses the
  scene's pixel size.
