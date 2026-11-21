# Performance baseline

Chronicle with Kazarov before Noktus changes anything: the budget Low has to beat. Measured 2026-11-03 on the owner's RTX 3070,
driver 595.99.02, Release build of `noktus` at `e75b2097`, 1920x1080, offscreen, by `tools/harness/perf.py`, two runs. Times are mean ms per
tick: `game` is the tick's work, `render` the CPU side of drawing it, `gpu` the GPU's time. A 60 fps tick has 16.67 ms.

Offscreen has no presenting, no display frames between ticks and no real-time pacing, so this measures the cost of a tick, not the frame rate a player sees.
Run-to-run spread: GPU median 0.4%, game median 1.6%.

| Scene | game | render | gpu |
|---|---|---|---|
| attract | 0.60 | 0.15 | 0.21 |
| back_wof | 0.42 | 0.18 | 0.09 |
| cutscene_dbc | 0.37 | 0.23 | 0.53 |
| dungeon_gallery | 0.57 | 0.22 | 0.23 |
| dungeon_moon_sea | 0.70 | 0.26 | 0.13 |
| dungeon_shaft | 0.43 | 0.16 | 0.16 |
| dungeon_shipwreck | 0.58 | 0.22 | 0.28 |
| dungeon_sun_moon | 0.61 | 0.26 | 0.25 |
| dungeon_wof | 0.58 | 0.22 | 0.15 |
| e02_day | 0.50 | 0.26 | 0.34 |
| e02_evening | 0.49 | 0.25 | 0.33 |
| e02_morning | 0.49 | 0.27 | 0.34 |
| e02_night | 0.53 | 0.28 | 0.33 |
| fishing_sign | 0.46 | 0.26 | 0.34 |
| georama | 0.21 | 0.15 | 0.15 |
| interior_i02h01 | 0.21 | 0.08 | 0.10 |
| main_menu | 0.46 | 0.26 | 0.35 |
| norune_day | 0.42 | 0.17 | 0.30 |
| norune_evening | 0.42 | 0.17 | 0.30 |
| norune_night | 0.42 | 0.18 | 0.31 |
| opening | 0.34 | 0.21 | 0.23 |
| title | 0.36 | 0.17 | 0.26 |
| town_map4 | 0.32 | 0.12 | 0.22 |
| town_matataki | 0.25 | 0.16 | 0.35 |
| town_muska | 0.57 | 0.29 | 0.40 |
| town_queens | 0.63 | 0.32 | 0.41 |

No data, since the log printed too little for them: floor_select, bait_board, interior_i01h01_day, interior_i01h01_evening, interior_i01h01_night.

## Noktus before step 12's optimisation

The same machine, 2026-11-21, Release at Chronicle `28ae9680` with Noktus's step 12 spans, 1920x1080, offscreen, by `build/shift/perf_set.sh`
(`perf.py`, one scene at a time), SMAA, defaults otherwise. GPU milliseconds a frame (each one a tick's first playing, offscreen): the whole, and
the work before the scene's first pass. Kazarov's GPU time above was 0.1 to 0.4 ms; Noktus's whole is the real light, shadows, water,
occlusion and post it adds.

| Scene | whole | worst | shadows | occlusion | reflection |
|---|---|---|---|---|---|
| title | 1.96 | 2.53 | 0 | 0.34 | 0 |
| attract | 1.84 | 2.59 | 0 | 0.34 | 0 |
| norune_day | 2.39 | 2.97 | 0.15 | 0.34 | 0.13 |
| norune_night | 2.48 | 3.15 | 0.14 | 0.32 | 0.14 |
| norune_hill (the whole town from the Mayor's hill) | 4.49 | 5.26 | 1.16 | 0.32 | 0.18 |
| matataki | 2.80 | 3.38 | 0.36 | 0.30 | 0 |
| queens_night | 3.94 | 4.60 | 0.73 | 0.52 | 0.20 |
| muska | 3.94 | 5.96 | 1.11 | 0.48 | 0.44 |
| interior (i01h01) | 2.14 | 2.71 | 0.08 | 0.42 | 0 |
| dungeon_dbc (the boss floor, its map casting) | 1.54 | 2.63 | 0.10 | 0.22 | 0 |
| dungeon_wof | 2.69 | 3.28 | 0.67 | 0.26 | 0 |
| dungeon_shipwreck | 2.41 | 3.13 | 0.43 | 0.31 | 0 |

Windowed (`perf_win.py`, immediate, 1080p), the hill: frames 2.7 to 4.7 ms on average, the slowest 1% 8.2 ms. The slowest are a tick's first
playing, 3.6 ms of the render thread's work (recording the tick) before its GPU work, the two in series with one frame ahead.
