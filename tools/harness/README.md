# Comparison harness

Captures a fixed set of scenes from a Chronicle build and compares them with a reference, pixel by pixel. It's how each
step in [BUILD_ORDER.md](../../docs/BUILD_ORDER.md) proves it changed nothing, or shows what it changed.

## Use

Build Chronicle's `darkcloud` into `port/build/sdk-test`, then:

    tools/harness/run.sh <label>

That captures all scenes to `MoonSea/disc-derived/runs/<label>/`, compares them with the reference, writes amplified
difference images to `diffs/`, and exits with status 1 if any scene differs.

- One scene: `sdk.sh` with `capture.py --only NAME`.
- A contact sheet: `python3 sheet.py <folder>`.
- New reference, when a step changes the look on purpose and the owner has accepted it: capture to
  `MoonSea/disc-derived/reference/<name>/` and pass that name to `run.sh`.
- Captures follow Chronicle's defaults. The linear scene has been on since 2026-11-12, and `run.sh` compares with `linear-default`, taken then;
  `linear-off`, taken by the same build with `DC_NOKTUS_LINEAR=0`, is for runs with it off.

## Rules

- **Captures are disc-derived.** They stay in `MoonSea/disc-derived/`, never in this repo.
- **Scenes run on a real GPU, or the capture fails.** `capture.py` reads the device from the game's log and refuses
  software rendering.
- **The owner's saves and settings are never touched.** Scenes use a frozen copy of the saves from 2026-11-03 in
  `disc-derived/fixture/`, so playing the game can't change a capture, plus the fixed `config.json` here. Each scene gets
  its own throwaway copy, and game data is mounted read-only.
- **Any difference is real.** Captures repeat exactly: two runs of the same build were identical in the 31 scenes tried
  (2026-11-03, RTX 3070, driver 595.99.02). If that stops holding, find out why before trusting a result. Since then five scenes stopped repeating:
  `e02_night`, `georama`, `queens_night`, `temple_s40` and `thunder_s40` differ between two runs of one build (found 2026-11-25), so compare
  those by eye or by capturing each build twice.
- A different GPU or driver may change pixels, so keep reference and candidate on the same machine and driver.

## Looks correct

Where light changes on purpose (step 7 on), exact comparison can't pass, so:

    python3 tools/harness/looks.py <reference folder> <candidate folder>

writes each scene as reference, candidate and a change panel (red brighter, blue darker, from 4 levels) to `<candidate>/looks/`, and `looks.md`: overall
brightness, the region of a 4 by 4 grid whose brightness moved most and the one whose colour did, how much is near black, and how far the reference's
near-black pixels moved on average, then each scene's whole grid. A scene whose darks moved 4 levels or more is marked **darks lifted** or **darks
crushed**, or **more near black** or **less near black** where that share moves 5 points. It says where to look; the owner judges. Run on the host: the SDK has no numpy.

## Passes

Every capture also writes a pass trace beside each picture (`DC_PASS_TRACE`). Then:

    python3 tools/harness/passes.py <folder>     # fails on unnamed or uncounted draws
    python3 tools/harness/classes.py <folder>    # totals the class Noktus gave each draw, by class, rule and pass
    python3 tools/harness/framemap.py <folder> docs/FRAME_MAP.md

Draws are counted in Chronicle's `render::` wrappers and checked each tick against what Noktus says it was given, so a
draw that skips the wrappers shows up as a mismatch. New draw code must use the wrappers.

Each 2D draw's declared layer is checked against Kazarov's rule too. To find a disagreeing caller, define `DC_PASS_STACKS`
at the top of `port/src/render/passes.cpp` for that build: the trace's `kinds` then holds call stacks, as offsets for
`llvm-symbolizer`. "Outside" is drawing done before
any tick starts, outside any tick.

## Tour

Before a playthrough, `tour.py` visits what the debug hooks reach and says what went wrong where, so a playthrough is left to judge how the game
looks and feels. Its stops:

- every floor of the first six dungeons, through the debug floor select, and the back side of each floor that has one;
- the Demon Shaft every 20 floors;
- every town at four times of day, every interior and every town sub map;
- every scene in `scenes.json`.

Each stop's log is searched for crashes, assertions, files the game couldn't open, script calls it doesn't know and Vulkan errors. The renderer's
line is checked for draws it skipped, dropped or couldn't take, and the pass trace (above) for draws outside the count. On the host, `report` adds
pictures that came out black, writes `tour.md` with the findings by kind and by stop, and writes a contact sheet per group to `sheets/`.

    sdk.sh "python3 tools/harness/tour.py run --build <Chronicle>/port/build/sdk-release --out <MoonSea>/disc-derived/runs/<label>"
    python3 tools/harness/tour.py report <MoonSea>/disc-derived/runs/<label>

`--only REGEX` runs the stops whose names match, and updates an earlier run's `tour.json`. The black pictures are found by `report`, so they're in
`tour.md` alone. A sub map or interior reached without its story's state
can stop where play never would, so a finding there is to be judged, not taken as a bug.

## Which Noktus is compared

`port/build/sdk-test` compiles Chronicle's pinned `tools/noktus`, not this checkout. To compare work not yet pinned, copy it into `tools/noktus` or move the pin first, then check the build has it (`nm -C darkcloud | grep` a new name): otherwise the old Noktus is compared with itself, which happened on 2026-11-08.

## References

The default reference, `reference/linear-default`, holds the pictures Noktus made when the linear scene became Chronicle's default (2026-11-12), with the weakened depth of field and Soft Focus as its switch; `reference/linear-off` holds that build's with `DC_NOKTUS_LINEAR=0`. `reference/noktus-text-once` holds those from after Chronicle painted text's edges once (d58b3a55), which moved the letters' soft shadows by up to 13 levels in ten menu scenes and changed nothing else, accepted by the owner on 2026-11-09: before shadows faded with the fog, the modern depth of field and haze, and the `mayor_morning` scene. `reference/noktus-blended` holds those from step 6, slice 5, when what blends outside the world's own layers went back to front. `reference/noktus-nearest` holds those from slice 4's nearest first, and `reference/noktus-opaque-first` those from before it, opaque first in the game's order. `reference/noktus-interface` holds those from slice 3, when the interface got a target of its own. `reference/noktus-frozen` holds the last pictures Noktus made with the old renderer beside it. The old renderer left Chronicle's build at step 13 (2026-11-25), and with it `perf.py`, `mirror.py`, `between.py` and `capture.py --renderer`,
which measured it and compared Noktus with it.

## Scenes

The scene `main_menu` only reaches the PAUSE screen; the menu itself is `town_menu` and the `menu_*` scenes, one for each of its rows. A scene proves nothing about a screen it doesn't reach, so look at a new one before trusting its number.

`scenes.json` lists 55 at 1280x720: town at each time of day, interiors at each time of day, all seven dungeons, a back floor, an in-engine cutscene,
Georama mode, menus, floor select, title, attract and opening. Added for step 7 on 2026-11-11: Norune and its interior in the morning, Muska and
Queens at morning, evening and night (Queens takes until about frame 1,000 to settle into a time, its canal lamps lit at night), and sub map 40's
temple, lit by four braziers, calm (`temple_s40`) and in a lightning flash (`thunder_s40`, frame 256). Each was captured twice, identically, the flash
included. Map 40 is one of the three with lightning (24, 40 and 50, `EdThunderEffect`). Added the same day, `mayor_morning`: Norune's Mayor's house
(`e01h06`, the windmill up the stairs) from its approach in the 7 o'clock fog, through `--town-place`, where the shade on its stairs stayed dark
through the fog until shadows faded with it (the owner's report). They use Chronicle's test hooks (`docs/PC.md`, "Test hooks"), including
`--town-clock`, `--town-place`, `--town-interior` and `--dungeon-ura`, added on `noktus`.

## Gaps

- **Combat, spells and particles:** no scene yet. Needed by step 11.
- **Water:** only a waterfall at the fishing spot; no rippling surface or fishing in progress. Needed by step 10.
- **Fonts:** the `sdk-test` build lacks the embedded Title font, so caption text isn't the shipped font. Comparisons are
  valid, since both sides share it.
- **Aspect ratio:** 16:9 only.
- **Display frames:** captures are the tick's canonical image, so interpolation isn't covered. Needed by step 3.

`DC_TEXTURES_RAW=1` makes Chronicle decode the raw textures even on baked data, the path data extracted without baking takes, where most paletted textures reach Noktus. Comparing a capture made with it against one made without is the test of that path. It skips datapack overrides, so it's for testing only.
