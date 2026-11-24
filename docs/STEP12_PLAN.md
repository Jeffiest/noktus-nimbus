# Step 12: presets, with the optimisation pass

Step 12 in [BUILD_ORDER.md](BUILD_ORDER.md): Low, Medium, High and Ultra filled in from real measurements, every setting exposed, translations
in all four languages, and the first start picking a preset from the hardware. Begun 2026-11-21, the owner folding the optimisation pass into it
("Fold it into and begin step 12"), so the presets' numbers are measured on the engine as it will stay.

The rules it works to are settled: every setting tunable, Ultra the engine's limit ([DECISIONS.md](DECISIONS.md)); Low the floor, looking the same
as or better than Chronicle with Kazarov and ideally running better; steady frames with no hitches at every preset; smooth 1080p on the owner's
laptop GPU (the T1200); HDR and brightness display settings apart from the presets ([ARCHITECTURE.md](ARCHITECTURE.md), "Graphics settings").

## Slices

0. **Measure.** The work done before the scene's first draw (the sun's cascades, ambient occlusion's depth and its occlusion, the planar
   reflection, the area's probe) gets GPU spans of its own, where today it's counted under whichever pass plays first. A performance scene set:
   the harness's scenes, Norune's whole town from the Mayor's hill, a dungeon with its map casting, Queens at night, at 1080p on the RTX 3070,
   Release. The baseline goes in [PERFORMANCE.md](PERFORMANCE.md), beside Kazarov's.
1. **Optimise,** from the list held for this pass ([STATUS.md](STATUS.md), "Noticed", the owner, 2026-11-17):
   - **Shadows cached:** the far cascades redrawn only when the sun or something in them moves, the near one every frame, as modern engines do.
   - **Frames pipelined:** the render thread's tick work and the GPU's in series today (one frame ahead); two frames in flight with input taken
     as late as it can be, if the owner finds the latency no worse.
   - **Smaller:** the full-screen water copy Chronicle still makes where nothing reads it, the slip about 1.1 s after each load, and the files
     Windows scans one by one on a load (counted, then cut).
   - Done when Norune's whole town holds steady frames at 1080p on the 3070 (no slowest 1% far above the mean) and the laptop's Low runs smooth.
2. **Every setting a setting.** What's a constant or a `DC_NOKTUS_*` switch today becomes a `config.json` key with its Options row, in the four
   languages, set live where it can be: shadows (map size, cascades, distance), ambient occlusion, reflections (there now), water, bloom and
   glows, depth of field (Soft Focus now), how many real lights, render resolution, anisotropy and anti-aliasing (there now). The switches stay
   for testing.
3. **Presets.** One row, Video > Quality: Low, Medium, High, Ultra, and Custom where a setting has been changed by hand. Picking one sets them
   all.
4. **The numbers,** from slice 0's measurements and slice 2's settings: Low against Chronicle with Kazarov (`DC_RENDERER=kazarov`) for look and
   PERFORMANCE.md's budget, Ultra the engine's limit, each step up a visible improvement.
5. **The first start picks** a preset and the anti-aliasing from the GPU it finds (the owner, 2026-11-16), saved once, changed by hand after.
6. **The owner's check** on each machine: the laptop's T1200, the 3070 and the 4090 on the TV.

## Decided

The owner's answers of 2026-11-21, each the recommendation:

1. **Every setting gets a row,** on a page of its own (Video > Quality), beside the Quality row; Custom where one's been changed by hand.
2. **Low keeps real shadows,** a small map reaching near, if the laptop holds them (the game's own don't follow the sun's arc).
3. **The first start picks from a table** of GPUs by name and memory (integrated, laptop, mid, high), then times the first load and steps down
   once if it's slow.
4. **Two frames in flight are built behind a switch,** input taken as late as it can be, and kept only if the owner finds them no worse to play.
   Found already there on both paced paths (2026-11-22, under "Measured" below), so there's no switch to build.
5. **The Quality page takes the picture's costly rows** from Display, which keeps the window and the output, and the sun's shadows are one
   row, Low to Ultra, setting the map's size and its reach together (2026-11-22). The page's rows are under "Slice 2's page" below.
6. **The presets leave the picture's size alone** (render resolution, supersampling) and the game's own Soft Focus; **anisotropic filtering
   defaults to 16x**, which High uses, where it was off (2026-11-23).
7. **The first start's table goes by the GPU's kind, then its memory** (Ultra picked where there's room for it), **and only a new install picks**:
   one with settings of its own keeps them (2026-11-23).

## Built

- **Slice 0, 2026-11-21:** `GpuTimes` gains the work before the scene's first pass (`mean_shadows`, `mean_occlusion`, `mean_reflection`,
  `mean_probe`), the frame's start still counted in its first pass; Chronicle prints them in its `noktus gpu` line. `build/shift/perf_set.sh`
  runs the scene set. The baseline is in [PERFORMANCE.md](PERFORMANCE.md), "Noktus before step 12's optimisation": the sun's shadows the largest
  part where a town is seen whole (1.1 ms of 4.5 on the hill, of 3.9 in Muska), ambient occlusion 0.2 to 0.5 ms everywhere (the title's
  too), and a tick's recording, 3.6 ms on the render thread, the slowest frames.
- **Slice 1a, 2026-11-21: the far cascades kept between a tick's frames.** A tick's first playing draws all three and keeps their clips; the
  frames drawn between ticks (a moment of the same tick, the same sun) draw only the near one and take the far ones from the eye as it is now.
  `SunReaches` looks in the next cascade out where a point lies past its own's edge (a kept one, the camera turned since). Measured on the hill,
  windowed, the two builds run in turn twice: the sun's shadows 0.93 to 0.55 ms, the GPU's frame 4.75 to 4.31 ms, frames 6.7 to 5.9 ms on
  average, the slowest 1% 10.6 to 9.6 ms; the ground and water, which read the map, unchanged (`runs/step12-ab`). `tests/light.cpp` checks a kept
  cascade shadows as the tick's did; the measurement is what shows it's kept. A far shadow can lag its caster by up to a tick, and a fast turn
  can leave a far edge unshadowed until the next tick: the owner (2026-11-21) keeps it only if that isn't noticeable, else it's a fidelity
  downgrade. `VulkanHost::keep_far_cascades`, Chronicle's `DC_NOKTUS_SHADOW_CACHE=0` to compare; at 60 Hz every frame is a tick's and nothing
  differs. The owner saw nothing amiss at 240 Hz (2026-11-21), so it stays on.
- **Slice 1b, measured 2026-11-21: where a tick's 3 ms goes.** Timed phase by phase on the hill (windowed, 240 Hz): of the render thread's
  3.05 ms on a tick's first playing, 1.6 ms is waiting for the GPU to free a frame (its fence), and the work is 1.4: the scene's commands 0.67,
  the work before the scene 0.49, preparing objects 0.11, the rest under 0.1 each. So the slowest frames are the GPU's. A tick's first playing
  is a whole frame drawn and never shown (Chronicle's canonical image: what the game reads back, its depth and the copies of the screen its
  feedback effects use next tick), and at 240 Hz that's about a quarter of the GPU's frames. **Next:** that frame draws only what's read from
  it: nothing on the screen where nothing reads the screen this tick, depth alone where only depth is read, while what's drawn into the game's
  own surfaces is drawn as now. Chronicle's water copy, which nothing of Noktus's reads, goes first, since in towns it reads the screen every tick.
  - **Counted** (windowed, 300 ticks each, the hill, Matataki, Queens at night, Wise Owl Forest, the title): in the towns and the dungeon every
    tick's only reading of the screen is a copy nothing in the tick samples (the water's), and none reads depth; the title's every tick reads
    a copy (its trails). So in play the first playing needn't touch the screen at all.
  - **The design (slice 1c):** paced, a tick whose screen copies are all unread (no draw, blit or picture of the screen in it samples their
    target) and which reads no depth plays its first time lean: its mesh and texture updates, what it draws into the game's own surfaces and
    the blits between them, and nothing on the screen (no shadows, occlusion, reflection, probe, scene or finishing). The in-between frames draw
    the screen as now; the far cascades are kept from the first of them. **What it must not lose:** the finished picture the next tick's
    feedback effects read (`last_frame_`), which a lean tick doesn't make: where the tick before played lean, a tick that reads it first takes
    the last frame shown (a refresh older at most) in its place, so an effect starting never sees a stale picture. The owner allows Chronicle's
    own rendering code to change for it, gameplay untouched (2026-11-21).
  - **Built 2026-11-21** (`PlaysLean`, `RunsLean`, `PlayLeanTicksScreen`; `VulkanHost::lean_ticks`, Chronicle's `DC_NOKTUS_LEAN_TICKS=0` to compare).
    Lean, a tick's first playing runs its updates, what's drawn into surfaces and the blits between them, and the sun's shadow map (kept for the
    frames between ticks), and nothing on the screen. It isn't lean where it reads depth, samples its own copies of the screen or the last
    picture, draws refracting water where it'd fall back on the last picture, or draws into a surface sharing the scene's depth. What a lean tick
    skipped is made when wanted: the next tick, sampling it or not copying into the same places again, has the lean tick's screen played first
    (only its screen); a picture read back after one, the same. The review's first round found the reflection's state left from the last frame,
    a picture read after a lean playing undrawn, older skipped copies forgotten, and two hidden readers; all fixed, the second round clean.
    `tests/paced.cpp`'s feedback through ticks (the last picture moved along tick by tick) covers the replay. Measured on the hill, windowed,
    against `DC_NOKTUS_LEAN_TICKS=0` in turn: frames shown 803 to 1,064 in 5 s, 6.2 to 4.7 ms on average, the slowest 1% 9.7 to 9.3 ms, a
    tick's work on the render thread 4.3 to 3.3 ms; pictures in Norune, the Wise Owl Forest and the title the same but for the FPS counter.
  - **Then slice 1d, no hidden frame at all** (the owner, 2026-11-21: "yes and then continue", after asking whether this is the modern way):
    modern engines draw only frames that are shown, and answer what the game reads back from them. The game's depth reads answered from the
    last frame shown, a frame late, and its feedback effects (the title's trails) always reading the last frame shown in place of the tick's
    exact picture; each checked against the game before the tick's own first playing goes.
  - **First, the lean playing sent with the frame shown after it** (built 2026-11-22): a lean playing no longer has a GPU frame of its own,
    whose fence the shown frame after it waited on (the GPU finishing the frame shown before, the render thread idle meanwhile). Its frame is
    left open and the next playing goes on in it, one frame sent for both; the lean playing's object constants and point lights are kept apart
    (`Frame::lean_objects`, `lean_point_lights`), since the shown playing writes its own before the GPU reads them. It's sent alone where the
    next playing is another lean one or has pixels to stage, or where the lean playing took more than a quarter of the frame's room for
    vertices (the playing after places the tick's immediates again); and before a picture is read back, the window reshaped, a picture shown
    again, anything recorded outside a frame, or the renderer stops (`CloseOpenFrame`). Measured on the hill, windowed, against the build
    before in turn three times: the slowest 1% 9.4 to 6.4 ms, frames and the average much the same (1,064 in 5 s, 4.7 ms), no draws dropped;
    in Queens at night the slowest 1% 6.4 and 8.3 ms over two spans, 4.3 ms on average (`runs/step12-merge`). Pictures of nine scenes (the title, Norune, Queens at
    night, Matataki's spray, the Wise Owl Forest, the town menu, the item menu, a sword swing, a house) the same but for the FPS counter and
    Queens' flames, which differ as much between two runs of one build.
  - **Then no hidden frame at all** (built 2026-11-22). Counted in play (windowed, `runs/step12-count2`), every tick of the towns, dungeons,
    effects, menus and the Georama already played lean, but for one where a menu opens. What still drew a whole frame never shown: a tick reading
    depth (the towns' lens flare, every tick the sun is in view, all but every tick with Chronicle's `DC_NOKTUS_DEPTH_PROBE=1`), the title (its fog
    drawn from a copy of the screen into a surface, drawn back the next tick), and the opening and the attract demo (the last picture, read
    every tick). Now all play lean, and what they skipped the frames shown make:
    - **Depth reads** are answered by the first frame shown of the tick, a frame later than its own first playing would, the lean playing
      usually sent with it, so the answer comes as soon as before. Retail used it a tick late already.
    - **Copies of the screen**, and what's drawn into a surface from them (or from such a surface), are the screen's: the lean playing leaves
      them, the frames shown make them in their stand-ins, and where the next tick wants one (reads it, or won't make it again), it's taken from
      the last frame shown of the tick before.
    - **The last picture:** a lean tick reading it sets it aside at its end, as a finish does, and its frames shown keep theirs in its place.
    - Where no frame shown made what's wanted (none was drawn before the next tick), or it's a plain texture (whose stand-in, a surface, may
      hold light its encoding can't), the tick's screen is played first, as before.
    - The review found a copy into such a surface from elsewhere (a texture clearing it) dropped by the frames shown, which took it as made by
      the tick: fixed, and checked in `tests/paced.cpp`; and a depth read answered twice where the screen was played after a frame shown had.

    So feedback effects build on the last frame shown of each tick, not the tick's exact picture: the title's, the opening's and the attract
    demo's pictures differ from before only by a few hundred faint pixels (at most a sparkle's), Queens no more than two runs of one build.
    Measured on the hill with a depth read every tick (windowed, against the build before in turn three times, `runs/step12-part2/perf`): frames
    shown in 5 s about 850 to 1,100, 5.9 to 4.5 ms on average, the slowest 1% from 9.1–11.0 ms to 6.1–6.6 ms, refreshes missed from about 300 to
    under 10, a tick's work on the render thread 4.2 to 3.1 ms: as the hill without depth reads. `tests/paced.cpp` checks feedback through a
    copy of the screen, a surface drawn from it and the last picture, ticks in a row and with frames shown between; `tests/scene_depth.cpp` a
    depth read answered paced.
- **Measured 2026-11-22, and left as they are:**
  - **Chronicle's water copy.** With a tick's first playing lean, the copy is made only on the frames between ticks. A build that also left it
    out there, where nothing in the tick samples it, measured no different on the hill (windowed, the two builds in turn three times): the
    GPU's frame 3.40 against 3.39 ms, the slowest 1% 7.5 against 7.5 ms. A 1080p copy is a few hundredths of a millisecond on the 3070, so the
    19 lines weren't kept.
  - **Two frames in flight.** Both paced paths already have them. With the display told when to show each frame (VSync, present timing),
    a frame's drawing begins its lead before it's seen (12.5 ms on the hill at 240 Hz, three refreshes), so the render thread works on the next
    frame while the GPU draws the last. Without present timing, the pacer queues a second frame once refreshes are missed: the hill at 240 Hz
    ran "2 ahead" throughout. Both drew about 1,060 frames in 5 s, with about 150 refreshes missed, and the GPU's frame is 3.4 ms of the
    refresh's 4.17. So the hill at 240 Hz is held by the GPU, and the presets are what answer it.
- **The slip after a load, 2026-11-22.** Traced (windowed, VSync with present timing, 240 Hz, the house and Matataki): it isn't only after a
  load. Every few seconds, handing a frame to the display (`vkQueuePresentKHR`) holds the render thread 5 to 16 ms. That's the window system,
  and the frame begun after it gives up its refresh, as it should. Then the frame begun next gave up one too: the late frame had raised the
  lead (how long before it's seen a frame begins), and the next was measured against the raised lead though it had been begun under the old
  one and was on time by it. So one hold-up cost two jumps. Now a raised lead reaches frames as they catch up to it (`PresentSchedule`'s held lead),
  and only a frame behind the lead it was held to gives up. Over six runs, refreshes given up went from 21 to 2 (`runs/step12-slip`, before the review's change below), and
  `tests/pacing.cpp` checks that the frame after a raise keeps its refresh. A frame begun with less than the lead doesn't raise it again (what
  it lacks, the lead has already risen by). What it trades: where two slow frames come close together, the one between them, begun with the
  old lead, can be late too, which the old way's giving up would have spared (the review's model: an isolated slow frame 1 jump against 2,
  slow frames three apart 3 against 2). The hold-ups traced were isolated. The hold-ups themselves vary a lot from run to run, so a second
  change, leaving one of the window's four images free at the longest lead, measured better in one round and worse in the next, and wasn't
  kept. Not yet seen full screen, where the window system's part differs.
- **Slice 2, 2026-11-22: every setting a row.** Chronicle's Options gain a Quality page after Display (desktop only), with the rows in the
  table below. Noktus gains five setters (`SetShadowMapSize`, `SetAmbientOcclusion`, `SetBloom`, `SetWaterClarity`, `SetPointLights`) and
  `VulkanHost::shadow_map_size` and `point_lights` for the start. Each setter only stores a value, and a frame takes all five when it begins
  fresh (not one going on from a lean playing), so no frame mixes two sets. A new map size waits for the GPU, drops the map and the kept far
  cascades, and the map is made again at its next use. Shadows' four steps (the map 1024, 2048, 2048, 4096; the reach ×0.5, ×0.75, ×1, ×1.5,
  High being today's) are placeholders for slice 4's measurements. Tests: `tests/light.cpp` (the map at 512 and 4096, and resized while
  running, casting the same shadow; the light limit keeping those nearest the camera, set at start and while running; occlusion switched
  while running), `tests/bloom.cpp` and `tests/water.cpp` (each switched while running, as from the start), and Chronicle's config and
  Options tests. The `DC_NOKTUS_*` switches still win over the rows.
- **Slice 3, 2026-11-23: the Quality row.** First on Chronicle's Quality page: Low, Medium, High or Ultra, each setting the anti-aliasing,
  anisotropic filter, shadows, ambient occlusion, lights, reflections, water and glow together (`ConfigApplyQualityPreset`). The row shows the
  preset whose settings all match (`ConfigQualityPreset`), or Custom once one is changed by hand, a fifth choice only then, so stepping through
  the presets passes it by. No key of its own in `config.json`. High is the defaults, so anisotropic filtering now defaults to 16x (saved
  settings keep theirs, and read Custom until a preset is picked). The presets' values are placeholders for slice 4: High the defaults, Ultra
  High with Ultra shadows, Medium and Low a step and two down (Low: 4x filtering, Low shadows, no occlusion, 32 lights, screen reflections,
  the game's water, no glow).
- **Slice 4, 2026-11-23: the presets' numbers**, measured on the RTX 3070 at 1080p ([PERFORMANCE.md](PERFORMANCE.md), "Step 12's presets"). What
  costs: ambient occlusion and anti-aliasing about 0.45 ms each, glow 0.1 to 0.3, real water 0.2 to 0.37 where there's water, the sun's map
  by its size (a 1024 one 0.1 to 0.4 less than 2048, a 4096 one 0.4 to 0.5 more); planar reflections about 0.1, the lights and anisotropic
  filtering next to nothing. The reach of the shadows costs next to nothing, so the Shadows steps keep theirs (1024 at half the reach, 2048 at
  three quarters, 2048 whole, 4096 at one and a half): the larger map sharper, the longer reach blurring it. So:
  - **Low:** no anti-aliasing, 8x filtering, Low shadows, no occlusion, 64 lights, screen reflections, the game's water, no glow: about
    half of High's GPU time (47 to 56%).
  - **Medium:** SMAA, 16x, Medium shadows, no occlusion, 128 lights, screen reflections, real water, glow: about 87%.
  - **High:** the defaults. **Ultra:** High with Ultra shadows, 7 to 10% more.

  Measuring found the game's water (the Water row's Original) drawn wrong: the rivers and lakes stayed real water's surface with its clarity at
  0, so clear, their own teal lost (the river below the Mayor's hill all but gone). They're real water now only where the row says Real, and as
  the game drew them otherwise, as Kazarov does. Also seen: a thin dark line along a ledge's edge in the sun's shadow, plain with a 4096 map at
  the whole reach, faint at High and Ultra. Low isn't near Kazarov's GPU time (0.1 to 0.4 ms): what it keeps, the scene lit and finished, is
  several times that; how it runs on the laptop is slice 6's check.
- **Slice 5, 2026-11-23: the first start's pick.** Noktus says what GPU it drew on (`RendererGpu`: its name, its kind as Vulkan says, its own
  memory). Chronicle, on a first start (no `config.json`) with a window, picks the Quality preset for it at the first tick's end
  (`options/quality_pick`): Low for an integrated or software GPU and any with 4 GB or less, Medium for a laptop's with more, a desktop's by
  memory (Medium under 7 GB, High under 11, Ultra from 11), an RTX or a Radeon RX 6000 or later at least High (a laptop's by its name: Laptop,
  Mobile, Max-Q, or a model ending in M or S). Then play checks it: of the
  first six five-second stretches with the sun's shadows wanted (a town, a dungeon, a house), Options closed, one over 12.5 ms a frame on the
  GPU steps the preset down, once, saved (`video.quality_settled`); a preset or a row chosen by hand meanwhile ends it as it is. The 3070 picked High and settled at 1.7 ms a frame (720p, windowed,
  `runs/step12-slice5`). The step down is checked by tests, not yet seen on a slow GPU: that's the laptop's, in slice 6.
- **The finishing at a large window, 2026-11-23**, from the owner's laptop log (the T1200, a 3840x2400 window, the world drawn at 45%): the
  frame's finishing took 3.4 to 4.2 ms everywhere, the boot logos too, more than most scenes. Timed apart on the 3070 at that size (offscreen,
  `runs/finish4k`): the scaling into the window's target 0.54 ms, SMAA 0.17, the interface laid 0.07, the last picture kept 0.12; the scene's
  own finish 0.21. What's at the window's size is what costs: 9.2 million pixels a pass. So:
  - **One draw out** (`VulkanHost::output_in_one`, Chronicle's `DC_NOKTUS_OUTPUT_IN_ONE=0` to compare): a frame shown between ticks, drawn
    smaller than the window, which nothing has split and whose picture nothing keeps, goes to the window in one draw: the scene scaled up, the
    interface's own target laid over it and the display's encoding together, where the window's target was written whole, laid over and read
    whole again. A picture read back goes the same way. On the 3070 at 1080p, the world at 486 lines and V-Sync off: the window's part 0.27 to
    0.18 ms, frames 3,200 to 3,340 in 25 s (`runs/finish-one-imm`); with V-Sync on, the draw waits for the window's image inside its span, so
    timed it seems no cheaper, and isn't slower.
  - **The upscale in eight reads, not fourteen:** Catmull-Rom from five filtered reads (its corners left out and the rest weighted up), the
    sharpen's bounds and reference from three gathers. At 3840x2400 on the 3070, 0.60 to 0.48 ms; the pictures differ by 5 levels at most,
    0.07 on average (`runs/finish4k-taps`).

  `tests/anti_aliasing.cpp` checks one draw against the window's target drawn first, with SMAA and TAA, with and without an interface, laid
  in the interface's target or drawn on the window's: within a level. What it saves on the laptop is for its log to say.

  The laptop's log (2026-11-23) showed the finish at 1.6–1.7 ms on the title and in Norune but 3.4–4.2 in the opening. (The title never went
  in one: it splits in the middle of its frames, so its scaling up is counted in its Title pass, not its finish.) Traced on the 3070: the opening and the title read the last picture every tick, and a frame shown of such a tick had to keep its
  picture, so it went the old way. Now the one draw keeps it apart, at the scene's size, as it's read: the scene copied, the interface laid over
  it filtered down (`KeepPictureInOne`), where the window's picture was finished and brought back down. A little sharper than before, as it's
  no longer scaled up and down again. `tests/paced.cpp` moves the last picture along at 0.5 with frames shown between ticks, among the world
  and in the interface: each case fails without its half of the keep. Traced again on the 3070 with the laptop's settings (window 1868x1028,
  the largest the display allows): every frame of the opening now goes in one, and its frames' GPU time falls by about 0.1 ms there, the
  window's passes gone (`runs/onetrace3`). Within the finish: anti-aliasing 0.1–0.2 ms, the keep 0.03–0.1, the one draw 0.1–0.18. The next
  laptop log (2026-11-23, 19) still showed 3.4–4.1 ms, most likely built on the pin before; its window has five times the pixels, so the one
  draw's scaling up is most of what's left there. **To verify:** the opening's finish on the laptop with this pin; the title still splits in
  the middle of its frames, which this doesn't change.
- **Where a missed frame was held up, 2026-11-23.** The laptop's logs show stretches of about 50 frames a second with the GPU's time flat,
  nothing in our frame to explain them. The pacing report now says, for each missed frame whose timing is known (`PaceReport::late_sent`,
  `late_window`, `late_done`, `late_in_time`, `least_spare`; Chronicle prints them after "missed"): handed to the display late though not for
  waiting (the game or the render thread), late for the GPU (waiting for it before beginning, or its work, chained through every frame sent to it,
  shown or not, ending after the refresh), late for the window's image, or in time, so held up after it was handed over. Without target times,
  work ending within a millisecond of the refresh counts as late. Checked on the 3070 at 240 Hz without target times: a GPU-bound town (4.4 ms
  frames) all GPU late; the opening at 0.45 mostly sent late while the machine was busy. **To verify:** what the laptop's idle stretches say.
- **The opening's flames, 2026-11-23**, from the owner's laptop log: the opening (the ceremony around the pot, the genie) took the GPU 12 to
  15.6 ms on the T1200, frames there two refreshes long. Traced by command on the 3070 at the laptop's settings (`runs/opening-kind`): of the
  opening's 4 to 6.7 ms, nearly all was the screen converted between light and the game's encoding, 18 to 25 times each way a frame: every
  flame (`DrawFires`, two dozen a frame among the torches) took the screen back to light, and every game effect after it back to the
  encoding. Now a flame given while the screen holds the encoding waits, and the flames waiting are drawn together when it next holds light, or
  before the scene's finish: the screen converted once each way. The opening's drawing 1.0 to 1.9 ms in those stretches, frames 2.2 to 3.1 ms
  (`runs/opening-flames`); the torches look as they did. A flame now goes on after the game's effects that followed it, which, light adding
  to light, barely shows; what stands in front still hides it. `tests/fire.cpp` checks a flame among the game's effects against one alone.

## Slice 2's page (proposed 2026-11-22, the owner agreeing to both: the rows moved, one Shadows row)

A **Quality** page in Options, after Display. Display keeps the window and the output (Window Mode, Resolution, V-Sync, Frame Limit, Aspect
Ratio, Interface Size, Smooth Motion, the FPS rows, Cloth, HDR). Quality takes what the picture costs, the rows that are on Display today
moving with it:

| Row | Choices | Default | What it sets | Live |
|---|---|---|---|---|
| Quality (slice 3) | Low, Medium, High, Ultra, Custom | from the first start | all below | yes |
| Render Resolution (moved) | 25 to 100% | 100% | `SetRenderScale` | yes, there now |
| Anti-Aliasing (moved) | Off, SMAA, TAA | SMAA | `SetAntiAliasing` | yes, there now |
| Supersampling (moved) | Off, 2x, 4x | Off | Chronicle's | there now |
| Anisotropic Filter (moved) | Off to 16x | 16x | `SetAnisotropy` | yes, there now |
| Shadows | Low, Medium, High, Ultra | High | the sun's map 1024, 2048, 2048, 4096; its reach (`Sun::distance`) near to far | new: the map and its views made again |
| Ambient Occlusion | Off, On | On | `ambient_occlusion` | new |
| Lights | 32, 64, 128, 256 | 256 | the nearest point lights a frame lights (`kMostPointLights` the most) | new |
| Reflections (moved) | Screen, Planar | Planar | `SetPlanarReflections` | yes, there now |
| Water | Original, Real | Real | `water_clarity` 0 or 60, and Chronicle's `g_real_water` | new, both sides |
| Glow | Off, On | On | `bloom` 0 or 1, and Chronicle's `g_bloom` (flames and lamps glow through it) | new, both sides |
| Soft Focus (moved) | On, Off | On | the game's own | there now |

Each new one: a `config.json` key under `video.` (`shadow_quality`, `ambient_occlusion`, `lights`, `water`, `glow`), its row's label, help and
choices in the four languages (`options.<key>.*`), a Noktus setter beside `SetPlanarReflections` with its test, and the `DC_NOKTUS_*` switch
kept for testing (it wins over the setting, as now). The owner-tuned looks (occlusion's strength and radius, the tone map's toe, fog in light)
stay constants: they're how the game should look, not what it costs.
