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
