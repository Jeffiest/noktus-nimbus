# Status

Updated 2026-11-21.

## Now

Stage 1, steps 6 to 10, each built as far as it goes without the owner's eye or answer:

- **Step 6:** done, closed by the owner 2026-11-16: SMAA the default for now, T2x dropped; picking it by the hardware waits for the presets (step 12).
- **Step 7:** linear and real light built (slices 0 to 6); the owner found each time of day looks good so far (2026-11-15).
- **Step 8:** the towns' sun shadows built; dungeons and interiors (their painted maps lit, characters casting onto them) and contact shadows built
  2026-11-16; what stands out of view still casts into it (`shadow_only`), 2026-11-16; dungeon maps cast below a height (pillars, walls, chests,
  not ceilings), 2026-11-21.
- **Step 9:** ambient occlusion built (2026-11-15), its strength and radius for the owner to judge.
- **Step 11:** effects and post, plan agreed 2026-11-18 ([STEP11_PLAN.md](STEP11_PLAN.md)): effect scenes, fog in light (off by default, the owner's
  choice after Matataki), characters blurred by distance and modern fire (Noktus's own flames, the heat bridge gone) built; trails and the lens
  flare found in place; effects kept on the bridge, which already lets stacks bloom (the owner, 2026-11-19); flames, candles and lamps glow from themselves.
  **Step 11 closed 2026-11-19.**
- **Step 10:** real water, planar reflections, the generic sky cube and the area's probe built; rivers and lakes as real water built 2026-11-16.
- **Also built 2026-11-15, on the owner's direction:** render scale with the interface at the window's size, and fires' heat in place of the
  game's shimmer.

Noktus draws the game: the old renderer only runs if `DC_RENDERER=kazarov` asks.

## Next

**Waiting on the owner:**

- **Step 8:** shadows in dungeons and interiors, and contact shadows, in play ([STEP8_PLAN.md](STEP8_PLAN.md)).
- **Step 9:** ambient occlusion in play: its strength and radius ([STEP9_PLAN.md](STEP9_PLAN.md)).
- **Step 10:**
  - water in play: its blue, clarity, waves and reflections, and their cost on the laptop;
  - rivers and lakes as real water in play ([STEP10_PLAN.md](STEP10_PLAN.md)).
- **Left from step 5:** scRGB stutters on the 4090 where HDR10 doesn't; HDR on a laptop whose panel Intel drives.

**Then:**

- the audio engine (A1), resumed 2026-11-19 with step 11 closed (the owner): slice 0, the survey, done ([AUDIO_SURVEY.md](AUDIO_SURVEY.md)); slice 1, output and mixing, built; slice 2, voices, built 2026-11-19 (the SPU2's voice, pools, the synth); slice 3, sequences, built 2026-11-21; slice 4, positional sound, built (Noktus's side; Chronicle's callers with the swap-over); slice 5, reverb, built 2026-11-21 (its strength against the PS2 for the owner's ear); slice 6, the custom soundtrack's recordings, built (Noktus's side); slice 7, the swap-over, built (Noktus plays the game; sounds from their places in surround; 5.1 and 7.1; the interpolation option, cubic by default); the owner approved the audio by ear 2026-11-21 and Kazarov's audio left the build the same day: **A1 done**;
- step 12 (presets, with the optimisation pass), begun 2026-11-21 ([STEP12_PLAN.md](STEP12_PLAN.md));
- step 13 (the old renderer's removal).

## Claims

One line per agent at work. See "Before you start any work" in [AGENTS.md](../AGENTS.md).

| Area | Agent or tool | Since | Task |
|---|---|---|---|
| UI framework completion | Claude | 2026-12-13 | On the owner's direction: every screen of the game's a scene document the framework owns ([UI_FRAMEWORK.md](UI_FRAMEWORK.md), "The game's screens"), done 2026-12-16; next the enhanced looks, one at a time with the owner, and what packs may change on the game's own screens |
| rc.6 fixes | Claude | 2026-12-10 | On the owner's go-ahead, a commit each: the launcher handing Windows focus to the game, a newly shipped default pack switched on once, Generated Vegetation renamed High Detail Meshes, shared stand-in rules, small known bugs |
| Step 8 | Claude | 2026-11-14 | Shadows, on the owner's go-ahead: [STEP8_PLAN.md](STEP8_PLAN.md), slices 1 (shadow maps) and 2 (towns) built, questions for the owner on dungeons, interiors and the towns' look |
| Step 13 | Claude | 2026-11-25 | The old renderer leaves the build, on the owner's go-ahead: [REMOVAL_PLAN.md](REMOVAL_PLAN.md), built; the owner's full playthrough next |
| Launcher and converter | Claude | 2026-11-25 | On the owner's go-ahead: [LAUNCHER_PLAN.md](LAUNCHER_PLAN.md), slices 1 to 12 built (setup packed as data.zip; the game sends the player to it; dcdata, Rust and FFmpeg gone from Chronicle; updates from GitHub releases on a Stable or Nightly channel, waiting on a public repository and release ZIPs; the night-sky look; export-png); next the export in the launcher, then the release pipeline |
| Render scale and fires' heat | Claude | 2026-11-15 | On the owner's direction: the world at a render scale with the interface at the window's size ([RENDER_SCALE.md](RENDER_SCALE.md)), and fires' heat in place of the game's shimmer ([HEAT.md](HEAT.md)) |
| Step 9 | Claude | 2026-11-15 | Ambient occlusion, on the owner's decision: [STEP9_PLAN.md](STEP9_PLAN.md), built, strength and radius for the owner |
| Step 12 | Claude | 2026-11-21 | Presets, with the optimisation pass folded in, on the owner's go-ahead: [STEP12_PLAN.md](STEP12_PLAN.md), slice 0 (measure) done, slice 1 (optimise) done but for the laptop's check: far cascades kept between ticks, lean first playings, sent with the frame shown after, no hidden frame at all, the present schedule's second jump gone; slices 2 to 5 built (every setting a row, the Quality row, its numbers, the first start's pick), and a large window's finishing made cheaper (one draw out, a lighter upscale); slice 6, the owner's checks on each machine, next |
| Step 10 | Claude | 2026-11-15 | Water, on the owner's direction to carry on through Stage 1: [STEP10_PLAN.md](STEP10_PLAN.md), slices 1 (water drawn from what's behind it), 2 (real water, with waves since the owner's first look) and 3 (planar reflections), 4a (generic cube maps from the sky) and 4b (the area's own, a probe at the camera) built |
| Textures and models from datapacks | Claude | 2026-11-30 | On the owner's go-ahead (1.0's mod support, step 3): slices 0 to 2 built (packs found by an index loaded before anything is prepared ahead; textures from packs at the game's size or 2, 4 or 8 times its detail, Pack Textures in Options); models instead as the owner decided on 2026-11-30 (DECISIONS.md, "Models are drawn as standard glTF"): phase 1, the converter's inverse binds as the game's bind pose, built; phase 2, Noktus's skinned meshes (posed on the GPU, joints interpolated between ticks), built; phase 3, the game's skinned models posed on the GPU by palettes from MotionProc2, built behind DC_GPU_SKINNING=1 for the owner's look; phase 4, models drawn from glTF converted ahead: 4.0, the game's logic reads the disc's own model files, built; 4.1, layout 2 (the glTF drawn as the game draws: welded triangles, skins in model space bound as MotionProc2 skins), built; 4.2, the game drawing its models from the glTF (found by their bytes in model_meshes.json, behind DC_GLTF_MODELS=1), built; 4.3, export-model (each model a .glb for Blender), materials from the frames' codes and morphs one target a pose, built; 4.4, drawing from glTF and GPU skinning on by default, measured (up to 17% less GPU time), built, waiting on the owner's look and T1200 checks; phase 5's design for the owner (roadmap/PACK_MODELS.md); M1, materials driving the drawing, built and on by default (pictures identical, tour clean); surface detail (docs/SURFACE_DETAIL.md: normal and occlusion maps from the game's own textures, BC5 and BC4, baked by the model stage, drawn by Noktus, Options row) built (014c3861); per-vertex occlusion from the world's geometry tried and dropped by the owner (2026-12-02: soft on the game's coarse meshes); phase 5, models from datapacks (MODEL_FRAMEWORK.md section 6: the model known by its bytes, the pack's glTF checked and drawn on the game's frames), built (13c28956), Toan's round trip and a changed Toan checked on the disc; characters' occlusion from their own shape, per vertex (MODEL_FRAMEWORK.md, "Occlusion from the shape"), built; M2, shape keys on the GPU, built (10db5a08); buffers in the GPU's own memory where it has room (acea7bad, 0421d694); M3 part 1, the cloth's own mesh and Enhanced cloth the default (every saved setting switched once), built; M3 part 2 measured and dropped (the CPU's skinning costs about 0.01 ms a tick); M3 part 3, datapack models reshaping and repainting cloth (a grid of the cloth's size, matched by its connections), built; M4, route C (the loaders reading the converted documents, the disc's model files then leaving the data): C1, model files known by their converted names, with a check (`DC_ROUTE_C_CHECK=1`), built; C2, the scenes' frames (names, matrices, parents, boxes) from their documents, built, all 6,723 identical to the files and the tour's pictures the same; C3 to C5, the meshes' host data (`ModelData`, every reader of the kept MDT moved to it), collision (`CollisionData`) and motions from converted records (the disc's words, interim), built, all 45,775 meshes and 5,232 motions identical on the disc, C3's tour clean both ways; collision records beside a drawn mesh only where a collision loader reads it (the converter names them from the game's loaders: one on the PAL disc); C6, configurations, cloth and texture animation read from their profiles, rendered for the game's own parsers, built (80667b12), all 2,006 on the disc reading as their text; C7, towns' parts, dungeon scripts and shadow models, verified (every load of 323 town, interior and floor stops through route C, pictures the disc path's); C3.3, a skin the GPU can't pose posed on the CPU with the GPU's arithmetic, normals turned, built (the world map menu's within 0.000004 of MotionProc2's); C8.1, the loaders walking the documents' frames and pack models known by name, built (7352b5f0); C8.2, the disc's model files replaced by handles (data layout 3, 525.9 MB less on the PAL disc), every model read by name from its documents, the disc's paths gone, built (34cc6dfc); C8.3, a fresh setup from the disc measured (567 seconds, 4.39 GB; the tour clean on the folder and on its data.zip, scripted plays clean on the data.zip): route C done |

## Done so far

- 2026-11-03: research: renderer inventory, lighting, shadow and water survey, palette survey, first material map test.
- 2026-11-03: project docs and agent rules written.
- 2026-11-03: step 0: comparison harness in `tools/harness`, 31 scenes, reference in
  `MoonSea/disc-derived/reference/testing-407e52ca`. Repeat runs are identical. Gaps are listed in its README.

- 2026-11-03: step 1: every draw belongs to a named pass, in `port/src/render/passes.hpp` on Chronicle's `noktus`. Proven
  on 31 scenes: no unnamed or uncounted draws, all pixel identical. The measured frames are in
  [FRAME_MAP.md](FRAME_MAP.md).

- 2026-11-03: step 2: every 2D draw on the main screen declares a layer (`render::Layer2D`). In the scene set, 761,003 draws
  checked against Kazarov's rule, none wrong, 24 deliberately different, all pixel identical. Goal changed from deleting
  the guessing, which is in Kazarov, to making it unnecessary. Field units moved to step 3.

- 2026-11-03: step 3 slice 1: Noktus's interface. Slice 2, first part: the adapter in Chronicle's `port/src/render/noktus_adapter`
  takes every draw's state through a material and back. 2,546,532 draws in the scene set, none lost, all pixel identical.
  A draw a material can't say yet goes on unchanged, and a trace counts it. Still to do in slice 2: vertices,
  `MeshConstants`, render targets and frame grabs, and the 36 files that use `gfx` directly.

- 2026-11-03: step 3 slice 2, second part: `ToMeshScene` says a mesh draw's camera, lights, fog, colours and transforms in Noktus's
  words. 1,784,689 mesh draws checked by the trace, none lost. Checked only, not routed: today's renderer gains nothing from
  it. `normal_matrix`, `clip_plane` and `specular` aren't carried: clip planes are never used, `specular` isn't used by the
  shader, and normals follow the transform. **To verify** at step 4. Then the rest of slice 2: 2D vertices, surfaces in the interface, and game code calling the renderer only through
  `port/src/render` (`render/renderer_calls.hpp`), guarded by `tools/check_boundary.sh`. `gfx` types are still used outside the seam.

- 2026-11-03: step 3 slice 3, no code needed. Opacity: `draw3d.cpp` already folds ambient alpha into `diffuse[3]`, which the adapter hands
  over as `MeshDraw::opacity`, and the shader only reads ambient's colour. Text blink: already a draw-time colour on both text paths
  (`dark`, through `GlyphTint` and `DrawGaijiFont`). `SetClut`'s palette write only matters to data with no baked textures,
  and goes with the old renderer at step 13.

- 2026-11-03: step 3 slice 4, interface only. VRAM keys already stop in `port/src/render`, and baked textures are RGBA, so moves already copy
  colours. Added textures and meshes to the interface, with names for recipes. `MakeNoneIcon` still edits raw sheet bytes, which
  matters only once raw files go. Texture names reaching Noktus is step 4's work.

- 2026-11-03: step 3 slice 6, step 3 finished. Raw palette check: flattening is safe. Results under "Textures and palettes" in
  `MoonSea/MoonSea-notes.md`. `gfx` types still appear in game code, and `app`, `main` and `platform` still call `gfx` directly.

- 2026-11-03: step 4 slice 2: Noktus draws 2D from materials. `DC_NOKTUS_MIRROR=<path>` runs it offscreen beside today's renderer and writes its picture, so
  it's built up without breaking the game. `floor_select`, the one pure 2D scene, matches to within 1 of 255 everywhere. All 32 scenes run.

- 2026-11-03: step 4 slice 3: meshes, depth, today's per-vertex lighting and fog, clears and texture copies. Most scenes are 92 to 99.9% within 8 of 255 of
  today's picture. Then stencil shadows and UI anchors: 26 of 32 scenes at 99% or better within 8. Not yet: surfaces and frame grabs, so `title`, `bait_board`, Muska's haze, speech bubbles,
  attract and opening are off. `normal_matrix` proved to be
  the transform's axes at unit length, as the mesh shader now derives it.

- 2026-11-04: step 4 slice 4: surfaces, frame grabs, copies between them and the scene's depth. All 32 scenes are 99.7% or better within 8 of 255 of
  today's picture, `title` and `opening` within 4 everywhere. With the mirror off, 32 of 32 are pixel identical. `CopySceneDepth` hasn't run: no scene takes that path.
  Chronicle's suite: 5 of 853 fail, all in Kazarov's own tests, with Kazarov unchanged. The validation layer is missing from the SDK, `PipelineCache` trips on the
  timestamp, and `GEqualFiltersAroundQuantizedReferences` swaps two pixels on llvmpipe. No baseline run exists. **To verify** on CI.

- 2026-11-04: quality pass before slice 5, at the owner's request. Coordinates, edges and copy rectangles moved to `src/placement`, with unit tests. The renderer split into
  `gpu` (device plumbing, Kazarov's credit), `pipelines` and `renderer`. Layers are declared off the screen too, so Noktus no longer guesses them: the trace checks 797,981 draws,
  none wrong. Copies now keep their place in a tick and work within one image, which they silently didn't before, and no longer stall the GPU. Plain surfaces draw at a whole
  multiple of the frame, as today's renderer does, which took all 32 scenes to 99.98% or better within 8 of 255, interiors within 1. Every code change now gets a second reader: see
  [AGENTS.md](../AGENTS.md).

- 2026-11-04: first second-reader review, with its fixes: retiring between ticks freed what the GPU could still be using, textures couldn't legally be copied from, the shaders used a feature never
  enabled, and the copy into the last frame wasn't visible to the next tick. `tools/validate.sh` now runs the tests under the validation layer, clean. Six game scenes under it, mirror on and off, give the same
  count, so Noktus adds none; a planted error shows up 6,321 times, so the check reaches it.
  What must exist before Noktus owns the window is in [STEP4_PLAN.md](STEP4_PLAN.md).

- 2026-11-04: second review, with its fixes: `BeginTick` hung when the game left a tick unended, as Load and Title from the battle menu do, and a mesh update reached draws already recorded. Clips now cover every
  pixel they touch, lines stay on the frame's pixels, and `tools/validate.sh` fails on a failed test or a layer that didn't load.
  A third and fourth review closed the gap in copies made between ticks, tightened the tests and made `tools/validate.sh` count what it runs and check across submissions, where removing the
  last-frame barrier now fails it. A fifth, of those last fixes, found a texture update whose end wrapped past the bounds check, and `tools/validate.sh` passing on stale or renamed tests: it now builds first and
  runs the tests by name.

- 2026-11-04: step 4 slice 5a: the retained tick. A tick is now plain data (`src/tick.hpp`), played at `EndTick`. All 32 Noktus pictures are byte-identical to the build before it.
  What the game destroys during a tick waits for the tick to be played. A tick's texture updates share one buffer, sized to the tick. Reviewed: that buffer, a frame that survives an exception, and `DrawTo` refusing a dead surface came from it.

- 2026-11-04: step 4 slice 5b: display frames. `DrawBetweenTicks` draws the last tick at any moment since the one before, with objects, the camera, poses, cloth and sprites moved. The rules for what continues what are in `src/motion`.
  Compared with today's renderer at the same moment through `tools/harness/between.py`: all 32 scenes are 99.98% or better within 8 of 255, at moments 0.5 and 0.25, in scenes where up to 35% of the picture moves. Nothing reaches the screen yet: 5c paces these.

- 2026-11-04: step 4 slice 5c: pacing, first part. With `VulkanHost::paced`, ticks hand over to a render thread, which plays each when frames reach it and draws every frame for the moment it will be seen (`src/pacing`, tested against a simulated display). `DC_NOKTUS_WINDOW=1` shows this in a second window. ThreadSanitizer found no races, on the software driver: NVIDIA's own threads crash it.
  Measured 2026-11-04 on the owner's 240 Hz display, Release build, Kazarov running beside it, walking in Matataki, seven runs: most 5 second stretches held 1,200 frames, mean 4.17 ms, worst about 4.3 ms, nothing held or missed, once settled after the load. Some had 5 to 16 refreshes missed, with a worst of about 14 ms, and recovered. Why isn't known: sharing the GPU with Kazarov is a guess. Today's renderer in the owner's logs: 233 to 236 frames a second, worst 13.6 ms, 4 to 6 missed a second. Different runs and scenes, so a strong sign rather than a controlled comparison.
  The tick length is measured from arrivals, so a game running behind its clock stays smooth: simulated from 30 to 70 ticks a second.
  Not done: variable refresh is simulated only, and `VK_EXT_present_timing` and a frame cap aren't built.

- 2026-11-04: step 4 slice 5c: worker pool. `src/workers` holds up to 6 threads beside the game's and the render thread, 8 in all, none on a machine with nothing to spare. When paced, matching a tick runs on one alongside the tick's first playing, and a tick of 512 mesh draws or more shares out their per-draw maths (`PrepareObjects`). Only the render thread records commands.
  With every draw forced onto workers, all 32 scenes are byte-identical, tick and between ticks. Frame time without a window, none against 4 workers: 0.55 to 0.38 ms at 1,000 draws, 1.6 to 1.08 ms at 4,000, about 4.5 to 2.9 ms at 12,000, and no better with 6, since what's left is recording commands. Today's scenes have about 330 draws and stay on one thread: forcing workers there gained nothing and made the slowest frames worse, so 512 sits between what was measured. Workers will matter when later steps add work, and recording commands in parallel is what comes next if it does. ThreadSanitizer found no races in the workers, on the software driver.

- 2026-11-04: takeover, first part. Updates and copies between ticks queue with the next tick when paced. `Renderer::Resize` and `SetLayout` rebuild what's sized from the window at a tick boundary, a minimised window skips showing, and letterboxing, Interface Size and anchored HUD pieces work. `capture.py --size --settings` compares both renderers at any shape: 32 of 32 at 99.98% or better within 8 at 1280x720, 1920x1080, 2560x1080 and 800x600, letterboxed, and with interface sizes of 0.6, 0.75 and 0.85.

- 2026-11-04: takeover, second part. `video.renderer` noktus, or `DC_RENDERER=noktus`, puts Noktus in the game's own window: Kazarov runs offscreen, since the game still reads depth and other results from it, and draws each tick once. Checked on the owner's display by capturing the real window: loading cards, the FPS counter, text, resizing, fullscreen and minimising all work, and steady play holds 1,200 frames in 5 seconds with a worst of about 4.3 ms, text on screen included. A failure shows a dialog and ends the game, since nothing else would be showing it.

- 2026-11-05: today's drawing removed. With `video.renderer` noktus nothing reaches Kazarov but textures, meshes and empty frames. V-Sync, Frame Limit and Anisotropic Filter reach Noktus and change as the game runs, and the lens flare's depth reads come from Noktus. The bars beside menus are gone: 2D left in the interface layer takes Kazarov's rule for its shape, and a gradient reaching the frame's edge keeps its width with its colour held past it. New scenes reach the full menu and each of its rows: "main_menu" only ever reached PAUSE, so none of this had been compared. 43 of 43 scenes at 99.97% or better within 8 at 1280x720, 1920x1080, 2560x1080 and 800x600, letterboxed, at interface sizes of 0.6, 0.75 and 0.85, and with 16x filtering, which changes up to a third of a scene's pixels. The 32 older scenes are byte-identical to the pinned pictures. Depth compared on every tick of every scene (`DC_NOKTUS_DEPTH_PROBE`): 16,920 reads, 12,621 on something, 32 differing, in the World Map and Georama, where the flare never runs. Noktus's answers come a tick before Kazarov's. On the owner's display with Noktus alone: 240 FPS with 0 missed, Off about 940 FPS, limits of 30, 60 and 120 held to within a fraction of a millisecond. V-Sync changed through the real Options screen in a running game. A level load takes the same with V-Sync On and Off. Thread sanitizer: no races.
- 2026-11-06: frames can go with the time they should be seen (`VK_EXT_present_timing`, `PresentSchedule` in `src/pacing.hpp`). With FIFO on a fixed refresh, each frame is aimed at a refresh and begun only as early as it has to be, so no frame waits to be shown, though getting an image still can. A display that isn't fixed, no clock Noktus can use, a report on another clock, or a report queue that can't be sized goes back to pacing as before for the session. A display that says nothing for 2 s after being sent frames, which a clock failing to read comes to, does until the next swapchain. `DC_NOKTUS_TARGET_TIMES=0` asks for the old way.

  Measured on this code, Matataki route, windowed at 1280x720, RTX 3070, 240 Hz, about 35 s a run. Late events in `missed`, whole run including the load: limit 60, 1, 0 and 1 in three runs, all in the first 5 s; limit 120, 3; limit 240, 4, all in the first 5 s; no limit, 4. Earlier, with a temporary build keeping the driver's reports but sending no times, gaps between frames shown slipped 3 times after the load in each of two runs at no limit, against 1 or 2 with times. The old path's "none missed at 240" was undercounted: frames that overlapped a long tick were never reported. `missed` counts runs of late frames and refreshes given up on: events, not frames.

  A frame's moment comes from when it's begun, so a rise in the lead freezes motion for about that long. Rises only follow a frame later than any lately. Matataki's load raised it by about 2 ms at most, back at 12.5 ms within 5 s, and frames over 20 ms late are left out (`kStoppedBy`). But 8 or more of those in a row do raise it, as does a run of frames just too slow, and it can then take about 20 to 25 s to come back (simulated). At a limit of 60 the lead holds at 12.5 ms, which is about 8 ms more than the old path's: **a cost in latency, for steadiness**.

  The owner confirmed it full-screen on the same machine the same day, 1920x1080 with a DualShock 4, V-Sync On, Smooth Motion on: "even smoother", with `missed` 0 in every stretch of Matataki play at 60 and 240 but one, and no refresh-late gaps at 240 (worst 4.32 ms). The repeating 20.8 ms `missed` pattern from before is gone.

  **To verify:** Windows, Wayland, a real variable refresh display, drivers other than NVIDIA 595.99.02 (Mesa's isn't out), and a driver that frees images later than the frame after them is shown, for which the cap on the lead is one too high: a simulation of 3 images at 240 Hz held 180 fps. On Windows, timing needs the device clock counting in nanoseconds: the performance counter isn't taken. The validation layer here is older than the extension, so `tools/validate.sh` runs with it off, and the NVIDIA driver won't start under the thread sanitizer, so the timed path has neither. Nothing tests the renderer's side of falling back, or a refresh changing mid-run.

- 2026-11-06: shadow volumes move with their object between ticks, characters', monsters' and map objects' alike. A volume is rebuilt each tick in camera space, one prism per triangle, so its vertices mean nothing from one tick to the next and can't be blended: `MeshDraw::rebuilt` keeps this tick's shape and turn, and only its place moves. Turning it as well would turn the light with it. A key's draws link only if both ticks have the same number, so where a key holds one volume, which is every character and monster, half of it can't move without the rest. Today's renderer leaves shadows at the tick, so scenes with moving shadows differ from it between ticks on purpose, as the owner asked (2026-11-06). The shadow's shape still steps at ticks. Measured in Matataki, tick against moment 0 of the next: running and turning, pixels off by more than 8 fell from 0.345% to 0.170%, and what's left is the shadow's shape and foot dust, which is new that tick; spinning on the spot is unchanged at 0.001%. All 44 scenes pass `between.py`, lowest 99.94, and all tick pictures are byte-identical. **To verify:** a low sun, jumps, monsters and map objects. Step 8 replaces these volumes.

- 2026-11-06: step 4 tidied. The message font and button glyphs moved from Kazarov to Chronicle (`port/src/text/ttffont`, `glyphs`, with Kazarov's MIT notice), so their textures go through the renderer's calls and Noktus gets new letters as they're made. That ended reading the 2048 by 2048 atlas back, which cost 2 ms and up to 17 ms on the game's thread in a menu, and the "2 skipped for a texture it lacks": nothing else ever used it, across all scenes and live runs, so it's gone from the mirror. The game declares the frame's size through `VulkanHost::frame_width` and `frame_height`, with no default, and most of the maths reads it from the screen's placement. Noktus answers a scene depth copy when it's drawing alone, though `PrepareLowHaze` still asks Kazarov first whether to try one, which has to move when Kazarov goes. Everything in `port/src` but `render`, `app`, `platform`, `main.cpp` and the tests names the renderer's types through `render/types.hpp`, and `check_boundary.sh` keeps it that way. All 44 tick pictures and 88 between-tick pictures are byte-identical to before. Field units already convert in one place, so that needed nothing. Kazarov's `glyphs.cpp` still provides stb_image for `png_image.cpp` and the copy, and is linked for that.

- 2026-11-06: step 5, slice 1: an output pass. Everything shown goes through `output.frag` in place of a copy, and reading a picture does too. All 44 tick and 88 between-tick pictures are byte-identical. The read path doesn't reach the window, so a temporary check copied real swapchain images back: all 31 comparisons on a B8G8R8A8 window matched their pictures with no pixel different, 12 of a new picture, with target times and without, and 19 of a repeated one, which only happens without. A window at another size filters, which nothing has compared.

- 2026-11-06: step 5, slices 2 and 3: a float scene, still in gamma, and dithering. What each changed, and what to verify, is in [STEP5_PLAN.md](STEP5_PLAN.md). The interface target can't go in as planned, and the plan says why.
- 2026-11-06: step 5 slice 6: HDR output, built and off by default. The window can be sent HDR10 or scRGB, with paper white and a peak, and falls back to what's offered. The colour maths is tested by reading the output back, and all 44 SDR tick pictures are byte-identical. **To verify:** the whole of it on the owner's Windows display: see [STEP5_PLAN.md](STEP5_PLAN.md).
- 2026-11-06: the old renderer is out of the game, on the owner's order, ahead of steps 6 to 12: see [REMOVAL_PLAN.md](REMOVAL_PLAN.md). Noktus draws everything, with a window or into a picture. All 44 tick pictures are byte-identical to the last ones made beside it, and comparisons use those frozen pictures from now on. Windows and Linux builds fill `release/<config>`.
- 2026-11-07: HDR, Paper White and Peak Brightness are on Chronicle's Display page on Windows, and `Play HDR.bat` and the brightness variables are gone. `DC_NOKTUS_HDR` stays as an override for scripted tests, and `DC_NOKTUS_HDR_FORCE=1` says the display is in HDR when the system can't tell. **To verify** on the owner's Windows display.
- 2026-11-07: `gpu_lock_` is let go for a frame's three waits. On the owner's Windows PC, with HDR10 and FIFO, it was held for 8.5 of every 8.55 ms, and with the mutex's unfairness a call from the game's thread could lose it for many frames in a row: a title load making hundreds of them went black for about 25 seconds. New textures are now cleared by the next frame, not on the queue. A test stands in for that driver with `before_present`, and the pacing report says how much of a frame was waiting. Confirmed on the owner's PC the same day: the title menu came up and play went on into Norune, and about 8.1 ms of each 8.4 ms frame was spent waiting, now with the lock let go. Which of the three waits takes that time isn't known. That PC runs G-Sync with the owner's frame cap under 120, which Noktus sees as a fixed 117 Hz, steady at 8.55 ms. In HDR10 the owner saw paper white and peak change at once from the Display page, and found it looked good. scRGB stutters there and HDR10 doesn't: **To verify** why.
- 2026-11-07: HDR calibration, built on the owner's go-ahead: `SetHdrPatches` draws up to two rectangles of the frame at nits of their own in the output pass, past the shoulder and the peak, in HDR only, and Chronicle's Calibrate HDR row uses them for a Peak Brightness step before a Paper White one: see [STEP5_PLAN.md](STEP5_PLAN.md). The output pass's constants grew to 64 bytes. `ShownOutput` says what the window is really sent, so calibrating can't start when HDR asked for fell back to SDR. All 44 scenes are identical. Confirmed on the owner's LG CX the same day: the square vanished at 780 nits, the peak Windows reports, and with paper white at 260 the first in-game day looked great.
- 2026-11-07: step 6, slice 1: passes reach Noktus, recorded beside each command and checked against Chronicle's count on every tick of the 44 scenes, offscreen, with no difference and identical pictures. The first opening of Options is first-use text on the game's thread, the button symbols' PNG above all: what was measured is in [STEP6_PLAN.md](STEP6_PLAN.md). Next: slice 2, and decoding the symbols and fonts before they're first needed.
- 2026-11-09: step 6, slice 7 part (a): with `VulkanHost::motion`, each frame writes where each pixel was in the frame shown before, and how little its history counts, as FSR and DLSS take them; cameras, rigid and immediate meshes so far. Off by default, and nothing drawn changes either way: see [STEP6_PLAN.md](STEP6_PLAN.md).
- 2026-11-09: step 6, slice 7 part (b) and sprites: posed meshes keep the frame before's positions in a buffer of their own, and sprites in the scene are carried to the frame before's camera, so both say where they were. `VulkanHost::motion_view` shows the motion in place of the picture, for checking by eye.
- 2026-11-16: step 6 closed by the owner: SMAA stays the default for now, and the presets (step 12) may pick the anti-aliasing by the hardware.
- 2026-11-16: the owner's decisions on steps 7, 8 and 10 (DECISIONS 13 to 16), and macOS left untested. Built the same day: halos as glows (step 7),
  shadows in dungeons and interiors with their painted maps lit and contact shadows (step 8), rivers and lakes as real water (step 10).
- 2026-11-15: step 7 signed off by the owner after their pass over the times of day ("Lighting looks good during the times of day so far").
- 2026-11-15: step 10, slice 4b: without planar reflections, the cube map is the area's own, drawn from the camera's place a face a frame. See [STEP10_PLAN.md](STEP10_PLAN.md).
- 2026-11-15: step 10, slice 4a: where water's reflections find nothing, a small cube map made each frame from the frame's own sky, in place of one sky colour. See [STEP10_PLAN.md](STEP10_PLAN.md).
- 2026-11-15: step 10, slice 3: planar reflections on water, on the owner's decision (DECISIONS), the scene drawn again from a camera mirrored in the water's plane; the towns' characters are now reflected too. Water's place on the screen is no longer bent across each triangle. See [STEP10_PLAN.md](STEP10_PLAN.md).
- 2026-11-15: step 10, slice 2 after the owner's first look (too flat, a mirror, too opaque, the game's ripple grid showing): small waves on the water's surface, the sky it reflects taken from the frame (the fog's colour had been four times too bright), and half again as clear: see [STEP10_PLAN.md](STEP10_PLAN.md).
- 2026-11-15: fires' heat in place of the game's shimmer, as a bridge until modern fire, on the owner's direction: see [HEAT.md](HEAT.md).
- 2026-11-15: render scale below 1 (to a quarter), scaled up with Catmull-Rom, and the interface at the window's own size at any scale but 1, on the owner's direction (menus at full resolution, as modern games): see [RENDER_SCALE.md](RENDER_SCALE.md).
- 2026-11-14: step 8, slices 1 and 2: the sun's shadow maps (`SetSun`, three cascades, casters posed before the shadows are drawn), and in Chronicle the towns' sun and moon casting real shadows in place of the game's and its shadow cards: see [STEP8_PLAN.md](STEP8_PLAN.md). Step 7's slices 5 and 6 finished the same day: warm fires, candles, interiors, faces, the opening's fires.
- 2026-11-14: the owner's decision: the whole audio engine moves into Noktus, written fresh, once step 7 is done (step A1): see [AUDIO_PLAN.md](AUDIO_PLAN.md). The same day, after their playtest, Chronicle's fires light Toan beneath a torch (brighter, reaching 80 units, flickering gently), and surround's bass channel is silent.
- 2026-11-13: step 7, slice 5 (5a and 5b): point lights, clustered forward (`AddPointLight`, `cluster.comp`), and in Chronicle the towns' and dungeons' fires and the Atlamillia's light given as point lights, the towns' fires no longer lighting only the player: see [STEP7_PLAN.md](STEP7_PLAN.md), slice 5.
- 2026-11-13: step 7, slice 4b: the scene's light per tick (`SetSceneLight`: outdoors, the ambient more from the sky than the ground), and in Chronicle the towns' light following the sun and moon, shadows fading through dusk and dawn: see [STEP7_PLAN.md](STEP7_PLAN.md), slice 4.
- 2026-11-13: the owner's direction: light as modern games light, its brightness correct (DECISIONS); slice 4a built: every lit mesh on the linear scene lit in linear light, each of the game's lights calibrated to its intensity: see [STEP7_PLAN.md](STEP7_PLAN.md), slice 4.
- 2026-11-13: step 7, slice 3: light worked out for each pixel of a lit mesh, and kept past the game's clamps on solid lit meshes with the linear scene, for the tone map to ease; how far light past the art goes is for the owner: see [STEP7_PLAN.md](STEP7_PLAN.md), slice 3.
- 2026-11-12: bloom, from light past white, and light of a surface's own, for the frames the game names self-lit and unfogged (night windows, lamps), after a survey of the game's glows: see [STEP7_PLAN.md](STEP7_PLAN.md), 2a, item 2.
- 2026-11-12: the linear scene is on by default in Chronicle, the owner's choice (`DC_NOKTUS_LINEAR=0` to compare); the depth of field weakened to the game's spreads and mixed a tenth weaker, and Chronicle's Soft Focus switches it: see [STEP7_PLAN.md](STEP7_PLAN.md), 2a.
- 2026-11-11: modern depth of field and heat haze in place of the game's layered copies, from the scene's depth with the game's settings (`ApplyFocus`), the first of the modern effects the owner asked for: see [STEP7_PLAN.md](STEP7_PLAN.md), 2a.
- 2026-11-11: shadows fade with the fog, as the owner reported they didn't. The shadow volumes' darkening reads the scene's depth (attached read-only) and darkens by its amount times how clear of fog the surface is, with the fog of the last fogged mesh on the screen (`shadow_fog.frag`); a fogged Darken or Subtractive draw (the game's shade meshes and shadow cards) has fog fade how much it darkens, rather than mix a colour the blend ignores. With linear off too. Until shadow maps (step 8). `tests/shadow_fog.cpp`; in the harness, 7 scenes change at distant shadows by a few pixels.
- 2026-11-11: step 7, slice 1: the scene in linear light behind `VulkanHost::linear`, blended in linear until the frame's finish, where it's tone-mapped with Khronos PBR Neutral and encoded in place, and the frame goes on as before: see [STEP7_PLAN.md](STEP7_PLAN.md). Off, all 54 scenes are as before.
- 2026-11-11: step 7, slice 0: ten scenes for times of day, a brazier-lit temple and a lightning flash (54 in all, each captured twice identically, added to `reference/noktus-text-once`), and `tools/harness/looks.py`, which puts two folders side by side with brightness by region and how far the darks moved, for judging light that changes on purpose: see [STEP7_PLAN.md](STEP7_PLAN.md).
- 2026-11-09: the harness's reference is now `reference/noktus-text-once`: Chronicle painting text's edges once moved the letters' soft shadows by up to 13 levels in ten menu scenes, nothing else, accepted by the owner.
- 2026-11-09: step 6, slice 8: TAA at the picture's own size with a light sharpen, before the interface goes on, switched live with `SetAntiAliasing` (Chronicle: Options, Display, Anti-Aliasing, off by default). Jitter goes on world draws only, as slice 7 placed it. The sky now writes its own motion, and pictures over the whole frame are shown as drawn.
- 2026-11-09: step 6, slice 8: SMAA 1x, the reference's (MIT, in `third_party/smaa`, credited), with edges predicated on depth so texture detail isn't blurred, leaving the 2D shown as drawn alone.
- 2026-11-09: step 6, slice 8: SMAA T2x, the reference's two jitters with each frame blended with the one before along motion, held inside the neighbourhood rather than weighted by velocity.
- 2026-11-09: step 6, slice 8: TAA and T2x hold steady (each frame rebuilt at the pixels' middles, solid see-through surfaces keep their history), and supersampling as a render scale above 1, filtered down to the window.
- 2026-11-08: step 6, slice 6: water, depth of field, haze and depth reads are graph nodes, named by Chronicle where the game takes them and kept as steps of the tick with what each reads and writes. Nothing drawn changes: all 44 scenes identical, and every tick's steps match Chronicle's: see [STEP6_PLAN.md](STEP6_PLAN.md).
- 2026-11-08: step 6, slice 5: after the solid world, decals and the world's own layers keep the game's order, then whatever blends among characters, moving parts, effects and fishing goes back to front, transparent surfaces and effects together, as the owner asked (toward modern pipelines). 38 scenes identical, six within a level: see [STEP6_PLAN.md](STEP6_PLAN.md). Accepted by the owner on 2026-11-08: those pictures are the harness's reference now, `reference/noktus-blended`.
- 2026-11-08: step 6, slice 4, second step: the world's opaque meshes are played nearest first, then its cutouts in the game's order (the owner's choice), and the interface's depth is cleared rather than copied while the scene's is still the frame's clear, which took a town's frame at 4K on the RTX 3070 from 6.4 to 2.5 ms of GPU time. 3 scenes identical, 38 within a level, Georama and Matataki's fog on single pixels, and Muska's thatch no longer showing the sky through its fringe: see [STEP6_PLAN.md](STEP6_PLAN.md). Accepted by the owner on 2026-11-08: those pictures were the harness's reference until slice 5 later that day, `reference/noktus-nearest`. The harness's build compiles Chronicle's pinned `tools/noktus`: see [the harness README](../tools/harness/README.md).
- 2026-11-08: a surface made while paced is cleared by the next frame, as a new texture is, and a twin in the frame being drawn, instead of each waiting for the queue to go idle. In Chronicle, each menu opening made several, and the game's thread waited 60 to 120 ms for them on the owner's RTX 3070, with the queue lock held, which holds presents up too: most of the stutter on opening the weapon menu, the map, Options and the main menu. A test makes 50 beside a present that blocks for 20 ms. Surfaces remade for a window's new size still wait, as before: that redraws everything anyway.
- 2026-11-08: GPU time by pass, in the pacing report: see [STEP6_PLAN.md](STEP6_PLAN.md). The worst frames measured first (7 to 15 ms against 2 to 3) came from the GPU clocking down in a private X server showing 15 frames a second; run flat out, the worst is within 40% of the median.
- 2026-11-07: step 6, slice 4, first step: the world's opaque and cutout meshes are played first, after the sky. 18 scenes identical, 24 within a level, `back_wof` within 8 levels on 26 pixels of leaf edges, and a roof's soft fringe in Muska changed as the cutout choice expected: see [STEP6_PLAN.md](STEP6_PLAN.md). Accepted by the owner on 2026-11-08: those pictures were the harness's reference until later that day, `reference/noktus-opaque-first`.
- 2026-11-07: step 6, slice 3, second part: the Menu pass's models draw into the interface's target against its own depth, so the scene's depth holds only the world. Three menu scenes differ by a level of rounding, the rest are identical: see [STEP6_PLAN.md](STEP6_PLAN.md).
- 2026-11-07: step 6, slice 3, first part: the interface's own target, laid over the screen in the game's order. 23 of the 44 scenes are identical and 21 within a level, by rounding, which the owner accepted: those pictures were the harness's reference until 2026-11-08, `reference/noktus-interface`.
- 2026-11-07: step 6, slice 2: every draw has a class, from the draw alone, counted by pass and rule, and a class view shows them by colour. Nothing drawn changes: all 44 scenes are identical. The owner chose cutouts for alpha-tested holes and a decal class for draws writing no depth: see [STEP6_PLAN.md](STEP6_PLAN.md).
- 2026-11-07: every pipeline is made when Noktus starts, as the owner asked: see slice 1 in [STEP6_PLAN.md](STEP6_PLAN.md). The pacing report counts any made while drawing, and none was, offscreen in all 44 scenes and windowed through the title and Options. All 44 pictures are identical and validation is clean. **To verify** on the owner's PCs: the startup cost, and that `late pipelines` stays 0 in play.
- 2026-11-07: to watch: each mesh is two `vkAllocateMemory` calls and each texture one, with no pooling. The busiest preset town peaks under 2,000, but NVIDIA's Windows driver is known to offer about 4,096 and fully built towns haven't been counted. **To verify** on the owner's PC.
- 2026-11-07: the old renderer is back as a test tool, on the owner's order: `DC_RENDERER=kazarov` draws with it, and with `DC_NOKTUS_MIRROR` Noktus draws alongside. Noktus stays the default, and starts nothing of Kazarov's renderer. `mirror.py`, `between.py` and `perf.py` are back. All 44 scenes pass on Noktus against the frozen pictures, and Noktus's pictures beside it match them too.
- 2026-11-25: step 13 begun, on the owner's go-ahead: the old renderer and its `DC_RENDERER` toggle left Chronicle's build, with the options and harness tools that only worked with it (`perf.py`, `mirror.py`, `between.py`, `capture.py --renderer`); 54 of 59 scenes byte-identical, the other five no longer repeat run to run. Android and the Switch were removed from Chronicle the same day. The same day, game code outside `render/` named `render::` types and `noktus_mirror` became `noktus_host`. Left: the owner's full playthrough ([REMOVAL_PLAN.md](REMOVAL_PLAN.md)).
- 2026-11-29: one repository: Chronicle's `noktus` branch merged in with its history, flattened into the root, without the PS2 matching decompilation ("One repository" in [DECISIONS.md](DECISIONS.md)). The top-level `CMakeLists.txt` builds the game with the renderer, the converter and the launcher; the `tools/noktus` pin, Chronicle's own release path and the PS2 lint and matching tooling are gone. The game's 760 tests pass in the SDK build.
- 2026-11-30: a random floor depends only on its seed (issue #5). The builder looked past the top of its grid for the back floor's
  entrance and read the last linked-room scan's labels there. Measured on the old builder: 119 of 600 builds (seeds 0 to 299, front and
  back floors) came out differently with the scan's leftovers in place than from zero. A cell outside the grid now reads as empty, as it
  did before the first scan; a stair is never placed outside the grid, and its candidate lists keep to the 60 their array holds (the most
  in 20,000 floors was 23). Measured against the old builder from a fresh start: 3,905 of 4,000 builds (seeds 0 to 1,999) are as before;
  the other 95 tried the entrance on the top row's first six columns, where the old builder read memory before the scan's labels. Moon Sea's decorative models treat cells above and below the grid
  as taken, which is what the game's reads of the floor's events and rooms there came to. The grid's build is `BuildFloorGrid`; its tests
  pin the floors of 300 seeds and check them with and without a scan's leftovers.

## Noticed

Problems found outside someone's claim, for the owner to sort.

- The memory card icons' glTF (`commenu/**/savetex.pak.assets/dkicon*.gltf`, 24 on the PAL disc) name a picture beside the textures'
  (`textures/commenu/dkicon.png` and the like) that no stage writes, so they show untextured in a viewer and export-model leaves them so.
  Older than export-model (found 2026-12-01); the game doesn't draw them.

- A blit onto the screen, or from it, matches the two sides' kinds (light or the display's encoding) before `LayInterface` or
  `LayInterfaceToRead`, which can finish the scene when the interface holds something, leaving the copy's kind matched to a screen that's
  since changed. Older than the flames' waiting (2026-11-23, the review's note), and not seen in a scene. **To verify.**

- **For the optimisation pass (the owner, 2026-11-17: held until then).** Norune with the whole town in view barely holds 120 fps on the RTX 3070
  at 1080p. Measured in a 1080p window, Release, looking back over the town from the Mayor's hill (`--town-place 27.8,47.4,240,3.14`): frames
  4.7 ms on average but the slowest 1% 12.5 ms; GPU 3.5 ms mean, 6.8 worst, of it the sun's three cascades 1.3 ms, ambient occlusion 0.3, the
  planar reflection 0.2; a tick's first playing 4.7 ms of the render thread's work, which with one frame ahead adds to the GPU's in series.
  Without the sun's shadows the slowest 1% is 9.0 ms. Work done before a frame's first draw (cascades, occlusion, reflection, probe) is timed
  under the first pass played (often Menu), so it wants spans of its own. Candidates, as modern engines do it: shadows cached (the far cascades
  redrawn once a tick or when what's in them moves, the near one every frame); two frames in flight with late input sampling (Reflex-like),
  the owner to compare against today's latency; retained, GPU-driven drawing in the long run.
- Chronicle still copies the whole screen into a water texture before water in the towns, the dungeons, the opening and the attract movie
  (`Step::Water`, `MGMoveImage` into `water` or `water_buff`). Noktus's water doesn't read it, but other surfaces of the game's might (Queens'
  textured water), so it's kept. A full-screen copy a frame: small, but to remove once nothing reads it.

- Paletted textures, nearly all of them on data extracted without baking, with a few placeholder and canvas textures on baked data too. The first draw of each pair stalls the game's thread while it's made. A scrolling texture or a palette that really changes every tick costs a full expansion per pair per tick, and a pair rewritten twice in one tick shows its last contents between ticks. Filtered ones use mips where today's renderer stays on the top level, so they're softer at a distance, as baked textures are, and an animated one shows a stale frame there, since only the top level is updated. A paletted texture drawn with its alpha switched off (TCC 0) ignores alpha here and uses the palette's today; they default to on, so it shows only if game code clears that. **To verify** whether either case reaches the screen.
- Every few seconds, windowed, handing a frame to the display holds the render thread 5 to 16 ms and a refresh is given up (traced in step 12, [STEP12_PLAN.md](STEP12_PLAN.md)). The second jump that followed is gone; the hold-up is the window system's. **To verify** full screen.
- No scene shows a texture animation: `dungeon_sun_moon` runs 1,206 copies within one texture, but it isn't in the shot, so dropping them changed no pixels. Only
  `tests/copies.cpp` covers this. Add a scene.
- Copies with flipped rectangles, or starting outside their image, aren't handled. Every `MGStretchMoveImage` caller passes positive sizes and `MGMoveImage` refuses others. The trace counts both, and
  `passes.py` fails on one.
- A copy at one scale that runs past an image's edge is cut here. Today's renderer does that for `CopyTexture` but squeezes a `BlitTexture`. Cutting is deliberate: nothing means to squeeze.
- Today's renderer forces alpha to 1 when drawing on a surface without alpha, and Noktus doesn't. No caller draws on one and then reads its alpha. **To verify** if one appears.
- Colours on an edge-carried quad stretch with it, where Kazarov stops them at the frame's edge. It matters only to a gradient reaching the frame's edge. **To verify** if one shows.
- Where display frames differ from today's on purpose. Today's renderer drops a copy to the screen in a display frame, which would flicker against the tick's picture, so Noktus keeps it. Surfaces sharing the scene's depth get a stand-in too, where today's draws over the tick's picture. Chronicle tags no 2D for motion, so `Interp2D` isn't carried: a draw that would need it stays where its tick put it.
- Today's renderer starts a display frame from the tick's picture when the tick draws before clearing. Noktus starts from a clear, as it does for the tick itself. No scene shows a difference. **To verify** if a tick that doesn't clear turns up.
- A plain texture's stand-in has one mip level where today's keeps them all. Only level 0 is ever copied, so it matters only to a mipmapped texture written from the frame. **To verify** if one shows.
- A 2D draw follows the camera between ticks if it tests depth, which is a guess from its shape. Going by `Layer2D::World` instead was tried, and took `dungeon_sun_moon` to 99.71%: effects such as the heat shimmer are declared `Ui` to match today. Use the layer once they're declared correctly.
- Things the game could declare and doesn't yet: views pair by order of first appearance, so a camera culled in one tick would swing another, and the 25 units a place of an instanced object may step is a game distance held in `src/motion.cpp`. Both match today's. A camera's identity in the interface would settle the first.
- Rewrites of a mesh during a tick are told apart by where they start. Ranges that overlap from different starts would be drawn wrongly between ticks. Chronicle only ever rewrites whole meshes.
- An `UpdateMesh` between ticks on a range with a blended pose is lost when the pose is put back. Today's renderer does the same, and nothing does this.
- `vkQueuePresentKHR` has no timeout. A driver that blocks there, or in acquiring an image or a frame's fence, holds up only the render thread, which lets `gpu_lock_` go for those three waits. `OneShot` can still wait for a present, on the queue, which leaves making a surface: few are made. A tight run of calls from the game's thread can also keep the render thread from the lock, freezing the picture for as long as it lasts: nothing a load does has been seen to last long. **To verify** on Wayland and Windows, along with a minimised window: a zero-size swapchain is on the takeover list.
- A frame limit below the refresh rate gives every refresh a frame, as with no limit, and only some are new: the rest show the last picture again, which is one small pass. Aiming a frame at a refresh some way off can't be done reliably: how early it has to be ready depends on the GPU, which sleeps between frames at low rates, and on whatever stands before the display. A limit that isn't a whole number of refreshes holds on average, taking turns. Displays found to show frames as they finish, and modes with no display timing, are spaced by the clock instead. A variable refresh display given a frame every refresh can look like a grid at its top rate, so it may stay on refresh counting, where a slow picture rounds down and the limit runs a little low. Real VRR is untested. A limit within 2% of a whole number of refreshes is taken as that number, since the measured refresh wobbles by about 1%. A window moved to a display of another rate is followed, unless frames are going unreported in a steady pattern at that moment: then the old refresh stands until reports come back, and the limit can be off for as long as that lasts.
- Frames between ticks no longer double the world. A sprite among the 3D scene showing a picture of the screen, taken again for that frame, was carried along with the camera a second time, leaving a faint copy beside the world wherever the camera moved. Today's renderer still does this, so four scenes differ from it between ticks by design: `between.py` holds them to their tick's sharpness instead.
- Unused buffers and images go half a millisecond's worth a frame, or faster once over 8192 are waiting. Freeing a town's meshes all at once held the driver, and so the game's thread, for 600 ms. Each mesh still has its own allocation, which makes leaving a town about 80 ms slower than today's renderer: a pool would fix both.
- Fast shows as On here: this driver offers no mailbox mode on X11, so the code for it has never run. Everything so far is on a 240 Hz display; a limit of 60 stands in for a 60 Hz one.
- With Noktus alone, Kazarov still holds its own copy of every texture and its full-size images, so video memory is spent twice. Its empty frames are cheap but not free.
- 32 depth reads of 16,920 differ between the renderers, in the World Map and Georama. Not looked into: the flare doesn't run there.
- A whole load's between-tick texture updates queue into one tick: memory and a hitch, not measured.
- Opening Options for the first time, from the title menu, lagged briefly (owner, 2026-11-07, on the 4090 PC). Measured in step 6's slice 1: about 6 ms of first-use text on the game's thread in Release, and pipelines made on the render thread. Pipelines are now made at start and the symbols decoded then too. **To verify** on the owner's PC that it's gone.
- At 640x720, narrower than 4:3, 5 scenes fall to 92 to 99%: filtering differs in a thin band of ground at the bottom. Not looked into: such a window is rare.
- Small things left in pacing, all self-correcting or only in reports: a frame placed by the fallback in `NextShow` can be a refresh out for one frame, stepping back from two frames ahead counts one false miss, and a window giving no images overcounts `held`.
- A game loop that catches up in bursts, with most gaps short and some long, would have the long ones left out of the tick length. Chronicle ticks more slowly when behind, so this doesn't arise.
- Frames that take two refreshes from the very first can't be told from a display half as fast, so the clock settles there and nothing queues ahead. The host should say the display's refresh rate when Noktus takes the window.
- Closing the Noktus test window quits the game, since Kazarov's window code takes any close as the game's. With `DC_NOKTUS_WINDOW` and `DC_NOKTUS_MIRROR` both set, the pictures written are whatever moment was last drawn.
- All of a paced frame's Vulkan work is under one lock, let go only for its three waits. Making a surface still waits for the GPU to go idle, so a load that makes them can cost refreshes; a new texture is cleared by the next frame instead. Updates and copies between ticks queue with the next tick, since doing them at once cost 60 missed refreshes a second and slowed the game to 57 ticks.
- A display frame works out each draw's transform, with no shortcut for a model's parts sharing one, and copies a surface's whole picture to its stand-in on first use. **Measure** at high frame rates in 5c.
- A tick left unended grows without a cap, since nothing is played until it ends: a load inside one holds all its texture updates. Pixels are given back after, but measure a real load before Noktus takes over.
- `tools/validate.sh` checks the layer loaded at least once, not once per test, and doesn't prove the synchronisation setting took. All the tests share one environment, and the removed barrier shows it working.
- `--jump edit:99` crashes Chronicle (segfault): the interior has no room to load. `--town-interior` avoids it.
- Chronicle's truncation report needs regenerating before any PR from `noktus`: the hooks moved lines in
  `editloop.cpp` and `movechara.cpp`.
- Frame pacing, reported by the owner 2026-11-03: interpolated frames are very unstable, and 60 fps is steadier but not as steady
  as PCSX2. Real-window logs point at pacing, not logic or GPU load: see "Frame pacing" in `MoonSea/MoonSea-notes.md`. For step 3
  slice 5. Causes inferred, **to verify**.
- Fixed on `noktus`: villagers, event NPCs and the player took no fog. A retail bug: `SetAttr(attr, 1, 4)` sets the fog value then
  applies only the clip bit; it should be `0x44`. Reference renewed to include it; `reference/testing-407e52ca` kept.
- Fake shadows take no fog either: step 8 replaces them.
- `cloth.cpp` turns fog off for cloth outright, so cloth on a distant character may now stand out. **To verify.**
- Title, attract and opening are one pass each so far, except depth of field, which now names its own pass. Their other inner stretches (trails, fog, water) need
  splitting before step 11.
- Town `DepthOfField` includes the port's far drawing (`EdDrawBeyondRetailReach`), so it covers characters and parts, not
  just blur. Split it when step 6 sorts materials into passes.
- Dungeon `Effects` includes lock-on cursors and other 3D sprites.
- The layer check only covers 2D that the scene set draws. Shops, the save screen and Options aren't in it, and a draw
  there could be in the wrong layer. **To verify** when step 4 needs them: add scenes.
- The check's copy of Kazarov's rule was written from reading `draw.cpp`, and not compared against its output.
- Confirmed bug in Chronicle: the dungeon's heat shimmer (`CFireOmni::DrawRaster`) is drawn as UI, so at an Interface Size
  other than 100% it lands away from its fire, as stray patches. Declared `Ui` to match today; World in the new renderer.
  Comparison in `MoonSea/disc-derived/shimmer/`. Report given to the owner for Adubbz, 2026-11-03.
- HUD status bars briefly count as reaching the frame's edge as they slide in. Marked as differing from the rule on
  purpose; they stay UI in the new renderer.
- `interior_i01h01_night` lights the characters more brightly than day. Possibly lamp light from the cfg; not checked.
- 2026-11-30: `MouseCapture.CapturesWhenFullscreenStartupGainsFocusLater` failed once in a full `ctest -j4` run in the SDK build and
  passed three times alone: likely timing under load. **To verify.**
- 2026-11-30: ARCHITECTURE.md's asset table says textures ship as BC7; the converter writes KTX2 RGBA8 with lossless zstd
  (`convert/ktx2.hpp`, the decision of 2026-11-08) and Noktus makes `R8G8B8A8_UNORM` textures (`src/vulkan/gpu.hpp`). Found by the
  model and renderer survey.
