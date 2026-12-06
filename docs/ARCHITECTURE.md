# Architecture

How the project should work. Most of this is the target, not what exists yet: `STATUS.md` says what's built.
Once something is built, this file must describe it as it really is.

## Shape

- Noktus Nimbus is planned as its own project. For now Chronicle plugs into it as a bridge, because the game code lives
  there. Nothing here may rely on that lasting.
- Noktus exposes its own interfaces. Chronicle adapts to them, never the other way round: no Chronicle or Kazarov types in
  Noktus's public headers.
- The renderer is written fresh. Kazarov's code may be used under its MIT licence with the notice kept, and PS2-shaped parts
  stay behind. Copied code belongs to this project: fixes in Kazarov don't arrive by themselves.
- No Chronicle code is copied into this repo: see "What a divorce can take from Chronicle" in [DECISIONS.md](DECISIONS.md).
- The game submits a scene: meshes, materials, lights, 2D layers. It does not issue draws in sequence.
- A tick is kept as plain data (`src/tick.hpp`), each command with the pass it was given in, and played when it ends. The pass is the last one the game named, which carries over from tick to tick. Updates and copies given between ticks, which go in the next tick when paced, belong to no pass and come before its drawing. Its draws wait for that; making textures and surfaces, and anything done between ticks, still reaches the GPU at once.
- The last two ticks are kept, and each draw is linked to the one it continues (`src/motion`). A frame between ticks plays the last tick again with what moved moved, leaving out its updates and copies. It draws surfaces into stand-ins, so what later ticks read stays as the tick left it, and sees the picture the tick itself saw as the previous frame.
- The renderer owns a render graph: named passes with declared inputs and outputs. Built so far: the steps a frame takes partway through that read what's been drawn (water, depth of field, haze, depth reads) are named by the game around what it does (`Renderer::BeginStep`), kept as nodes of the tick (`Tick::steps`), and each declares what it reads and writes, found from its commands (`src/steps`): the screen's colour and depth, and each texture and surface. A node is played as given, a fence in the order. Passes are still named stretches of drawing; their inputs and outputs come with the passes of steps 7 to 11. With motion asked for (`VulkanHost::motion`), the screen has two more targets beside it, motion and reactive, written by each draw as its class says, from what the frame before drew (`History`).
- No PS2 concepts cross into the renderer: no GS draw state, TBP0/CBP keys, TEXA, palettes or VRAM identity.
- Game logic stays in the game and doesn't change: ticks, fishing, collision, `in_water`.
- Logic ticks and display frames stay separate, with transforms interpolated between ticks.
- Display frames are paced to the display, motion is sampled for when a frame will be shown, less how long before that it's begun, and a tick boundary never stalls. Paced, a render thread plays ticks and draws frames while the game's thread only describes ticks (`src/pacing`, `VulkanHost::paced`). A frame stands behind the newest tick by one tick, a cushion and the frames queued, and a tick waits to be played until frames reach it. Off, each tick is drawn in `EndTick`, which picture comparisons depend on.
- Where the driver and display allow it (`VK_EXT_present_timing`, FIFO, a fixed refresh), each frame is sent with the time it should be seen and begun only as early as it has to be (`PresentSchedule`), so no frame waits to be shown, though getting an image still can. While that lead rises, motion holds for about as long as the rise. Otherwise frames are paced by watching them arrive (`DisplayClock`).
- The interface's 2D, when it's alpha blended, additive or opaque and touches no depth, goes into its own target, laid over the screen (even while a surface is being drawn to) before anything else touches the screen and at the end of the frame, so the order on screen stays the game's. The Menu pass's 3D goes into it too, against a depth of the interface's own, copied from the scene's when first needed each frame, which that pass's depth clears clear: the scene's depth holds only the world. The title, opening and attract movie, the Overlay pass's 3D (some of which stands in the world), and interface 2D using depth still draw straight onto the screen.
- A tick is played in an order of its own (`src/order`): within each stretch of drawing on the screen, the sky first, then the world's opaque meshes nearest first (by how near each mesh's box comes to the eye), then its cutouts, decals and its own blended layers (ground, sky, water, and the title's, opening's and attract's pictures) in the game's order, then what blends in the Characters, MovingParts, Effects and Fishing passes back to front by where its centre lands in depth; blended draws of other passes keep the game's order with the world's layers. Nothing moves past a change of target, a clear, a grab or copy, an update, a depth read, a shadow volume, anything covering the frame or ignoring depth, or the interface.
- Each draw is classed as it's given, from the draw alone (`src/classes`): opaque, cutout, decal, transparent, effect, shadow volume, screen or interface. A texture's class needs what its pixels hold, so the renderer keeps that from every update; what it hasn't seen, it treats as transparent.
- Every pipeline is made when the renderer starts, so none is expected while drawing, and any that is gets counted (`PaceReport::late_pipelines`): a pipeline is only blend, colour writes, lines and mesh, and depth, culling and the stencil are set with each draw. A pipeline cache can be kept between runs in a file the host names. New passes make theirs the same way.
- Each frame the renderer draws is timed on the GPU, where the queue has timestamps: one at its start, one at each change of pass as played, one before its finishing (the interface laid over, the picture kept, the output pass) and one at its end, read back when its slot is next used, so the last one or two frames before a report fall in the next. `PaceReport::gpu` gives the means by pass since the last report. A timestamp is written once everything before it is done, so work running alongside a change of pass counts towards the pass before.
- Up to 6 workers (`src/workers`) sit beside those two threads. When paced they match ticks, and on large ticks they share out per-draw maths. Commands are only recorded on the render thread, and sharing work doesn't change the picture.

## Interface

The public headers are in `include/noktus/`: `types.hpp`, `material.hpp`, `scene.hpp` and `renderer.hpp`. A game describes each tick
through `noktus::Renderer`; `tools/check_interface.sh` keeps PS2 terms out. Materials say how a surface looks, never how
hardware once drew it. Opacity is its own value, separate from light. First draft, 2026-11-03: expect it to grow as the
adapter needs more.

**Skinned meshes** (2026-11-30): `CreateSkinnedMesh` takes a mesh's vertices at rest, each vertex's joints and weights (up to
eight; what the weights leave below 1 stays at rest), each joint's inverse bind and each joint's parent among them. `PoseMesh` gives one matrix per joint, in
its place among the tick's draws, as `UpdateMesh` gives vertices. A compute pass (`skin.comp`) poses the mesh into its own
vertex buffer when the frame plays it, its normals turned with the joints, so every pass that draws it (the screen, the sun's
cascades, ambient occlusion, motion vectors) draws the pose as it draws any mesh. Between ticks the joints are interpolated,
not the vertices: each joint turns about its parent, placed first, so with its parents given a swinging limb keeps its length
and its joints stay together; a joint given no parent moves on its own. The frame before's joints pose the previous positions motion vectors are
read from.

## Planned passes

Draft, to refine. 3D runs in linear HDR; 2D and UI have their own SDR target, so they can stay exact in both modes.

1. Shadow maps
2. Depth prepass
3. Opaque, PBR lit, with motion vectors from here on
4. Sky
5. Water (reads the opaque scene instead of grabbing the frame mid-draw)
6. Transparent, sorted back to front
7. Particles and effects
8. Anti-aliasing, from the motion vectors
9. Post: depth of field, haze, bloom
10. Output transform: SDR or HDR tone map of the same image
11. 2D and UI, drawn to their own SDR target
11. Composite UI over the scene at the player's paper white, dither, present

Work this creates:

- **Every draw needs sorting into a pass.** Retail has no opaque/transparent split (inventory item 5), so each material
  must be classed from its frame-name codes and blend state. Some will need a hand decision.
- **3D effects need re-tuning.** Additive and subtractive blends in linear HDR don't look as they do in gamma space.
- **The tone map must be neutral,** or retail's colours shift everywhere.
- **Depth of field keeps characters sharp** in retail by running before they draw. In a post pass that needs a mask or
  a depth rule.
- **Migrate in steps:** first name today's order as passes and confirm nothing changed, then reorder one pass at a time
  with a comparison after each, so the game keeps running throughout.
- Inventory items 1, 22 and 26 rated "E if kept" no longer apply: those are now real work.

## Colour

3D is linear HDR under PBR rules from step 7. Until then the scene holds today's gamma values, in float from step 5. 2D and UI stay SDR in their own target.

## HDR

Everything shown goes through the output pass (`output.frag`), from a float scene. By default the window gets 8-bit UNORM in `SRGB_NONLINEAR`, dithered. Asked for, it gets HDR10 or scRGB where it's offered: see [STEP5_PLAN.md](STEP5_PLAN.md).

Rules, each aimed at a reason people reach for Special K or RenoDX:

- **Float from scene to output.** RGBA16F throughout. No 8-bit target, clamp or SDR tone map anywhere before the output
  transform, and never an SDR image expanded afterwards.
  Until the scene goes linear in step 7, what a draw writes is clamped as an 8-bit target would, though not what blends make of it: see STEP5_PLAN.md.
- **SDR is the reference.** One graded image, two output transforms. HDR matches SDR through mid-tones and only extends
  highlights, which keeps artist intent and keeps Stage 1's comparison valid.
- **UI at paper white.** From step 6, UI gets its own SDR target and is composited at a player-set brightness, so menus don't glare. It never touches the scene's depth, which stays a clean picture of the 3D world for tools such as ReShade.
  Compositing must keep transparency looking as it does in SDR.
- **True blacks.** Match SDR through gamma 2.2, not the piecewise sRGB curve; the mismatch is the usual cause of raised
  blacks, and dark dungeons would show it.
- **Keep colours honest.** Treat textures as Rec.709. Don't stretch them to wide gamut, or everything oversaturates.
- **Dither before output.** Dark gradients and low-colour PS2 art will band otherwise.
- **Settings:** peak brightness, paper white, and a calibration screen, with defaults read from the display.
- **Screenshots and comparison tools** need an SDR path.

HDR needs real highlights, or it will look like SDR. Retail art has none, so they come from real light, specular, sun,
sky, fires, windows and other emissives. Each emissive gets an intensity in the recipes, with a cap for additive sprites.

Per platform, **to verify**:

- Windows: HDR10, then scRGB swapchains. **The only platform that can be tested:** the user's HDR display is on Windows.
- Linux: needs compositor support. Depends on desktop and driver. Untested, so off until someone can test it.
- macOS: EDR through Metal; check what MoltenVK exposes. Untested, so off until someone can test it.

Testing needs a real HDR display, by the user, on Windows. Software rendering proves nothing here.

## Global illumination and the lightness floor

Goal: a scene never falls below a minimum lightness, and shadowed areas still feel lit, without needing ray tracing.

- **The floor already exists as data.** Each map and time preset has an `AMBIENT` value (387 of them), which is what
  retail's shading never goes below. Use it as the floor. A per-map override in the recipes covers anything that needs
  adjusting.
- **Apply the floor to lighting, never to the final image.** It adds light that surfaces then colour. Lifting pixels
  after tone mapping gives grey, raised blacks: the HDR fault we're avoiding.
- **Baked per-map GI won't work for most of the game.** Towns are built by the player, and dungeon floors are assembled
  from parts at load. Layouts aren't known ahead of time.

Planned tiers, each building on the last:

1. **Ambient floor, sky above and ground below,** using the preset's colours. Cheap, runs everywhere.
2. **Ambient occlusion** so the floor isn't flat: corners and contact points darken.
3. **Light probes built at load.** A coarse grid over the town or floor, rendered at low resolution when the layout is
   set, and again after a Georama edit. Store how much sky each probe sees, so time of day only changes colours and
   needs no rebuild. Characters and props read the grid too. No ray tracing.
4. **One-bounce colour** from sun and fires, in Stage 1 unless it overcomplicates things. Probes that capture the lit
   scene get one bounce almost for free, at a price: lighting changes then need a re-capture. Refresh a few probes per
   frame, since time of day moves slowly, and ignore fire flicker. Build it after tier 3, so it can be cut cleanly.

Interiors, if treated as baked lightmaps, already have this painted in; probes there only matter for characters.

To check: load-time cost, and how to keep near-black dungeons dark.

## Graphics settings

Every setting is tunable, with Low, Medium, High and Ultra presets. Ultra is whatever the limits of the engine are, with
no holding back for today's hardware. Picking a preset sets all of them; changing one shows Custom. Settings go through
`config.json` and the Options screen, in all four languages.

Draft, to refine as each feature exists:

| Setting | Low | Medium | High | Ultra |
|---|---|---|---|---|
| Shadow resolution and distance | Small, near | | | Engine limit |
| Ambient occlusion | Off or cheapest | | | Full |
| Light probes | Sparse, sky only | | | Dense, fast refresh |
| Bounce light | Off | | On | On, fastest refresh |
| Real light count (fires, lamps) | Nearest few | | | All |
| Reflections | Screen-space, generic cube maps where it misses | | Planar on water | Planar on water |
| Water quality | | | | |
| Material maps, parallax | | | | |
| Depth of field, haze, bloom | | | | |
| Anisotropy, anti-aliasing | | | | |

Rules:

- **Low must look the same as or better than Chronicle with Kazarov, and ideally run better.** It may turn features off to get
  there. Chronicle is the visual benchmark, and today's frame time the budget to beat. Each step above Low must be a visible improvement, not just a cost. Artist
  intent holds at every level.
- **Stage 1's comparison with Chronicle uses Low.**
- HDR, brightness and paper white are display settings, separate from the quality presets.
- Each setting takes effect live where possible.

## Asset formats

| Asset | Source (editable) | Shipped | Notes |
|---|---|---|---|
| Models, animation | glTF 2.0 | `.glb` | Model framework already uses glTF |
| Textures | PNG | KTX2 | BC7 on all desktop targets. KTX2 can hold ASTC if someone adds phones later |
| Maps | glTF plus JSON placement | same | The piece a Creation Kit-style editor would edit |
| Game data | JSON documents | same | `schema_version` + `kind`, as ChronicleTwo |
| Model records (route C, interim) | converter output, not edited | buffer views in the bundle's glTF; `motion_records.bin` | What the game's logic still reads by the disc's numbering until its systems are replaced after 1.0: meshes' and collision's arrays, motions' channels and keys, bind matrices, as the disc's words (MODEL_FRAMEWORK.md section 5). Found by the model's name, the only form the game reads models in since C8.2; `motion_records.bin` starts with "MREC" and its version |
| Standard motions (proposed, slice 1 behind `DC_GLTF_MOTIONS=1`) | converter output, not edited | `motions/<hash>-<words>.glb`, one a motion, named by its `models.json` entries' `motion` | Each motion's whole timeline as a glTF 2.0 animation (rotation, scale, translation on nodes named by frame), the rest of its words in buffer views its `extras` name; the game reads it back to the records it plays, word for word (STANDARD_MOTIONS.md) |
| Model handles (route C, C8.2) | in place of each whole model file the model stage converted, in its file or pack | same | "NKMODEL", a version and the source's name: the game finds the documents by it. `model_handles.json` at the data's root lists each file changed with its size and the disc's (the `data.hd2` check reads it). Written by the setup's last step (`noktus-convert handles`), data layout 3 |
| Character configurations, cloth (route C) | JSON profiles (the bundle's `.game.json`, or a plain pack's `.profile.json`) | same | Read by the game: rendered back into the script's syntax for the game's own parsers (MODEL_FRAMEWORK.md section 5, C6), for the very bytes converted; the disc's text where a profile can't be rendered |
| Retail audio | WAV | FLAC or WAV | Already lossy on disc; don't compress again |
| New music, voice | WAV or FLAC | Opus | |
| Scripts | Luau | same | |
| Packaging | folders | zip packs | Fits datapack priority |

CPU architecture doesn't affect any of this: both are little-endian.
