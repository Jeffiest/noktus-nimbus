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
  differs. If it shows, the presets draw every cascade every frame from High up.
