# Status

Updated 2026-11-03.

## Now

Stage 1 step 1 is finished. No renderer code exists yet.

## Next

Step 2 of [BUILD_ORDER.md](BUILD_ORDER.md): tag 2D. Starts when the owner says so.

## Claims

One line per agent at work. See "Before you start any work" in [AGENTS.md](../AGENTS.md).

| Area | Agent or tool | Since | Task |
|---|---|---|---|
| none | | | |

## Done so far

- 2026-11-03: research: renderer inventory, lighting, shadow and water survey, palette survey, first material map test.
- 2026-11-03: project docs and agent rules written.
- 2026-11-03: step 0: comparison harness in `tools/harness`, 31 scenes, reference in
  `MoonSea/disc-derived/reference/testing-407e52ca`. Repeat runs are identical. Gaps are listed in its README.

- 2026-11-03: step 1: every draw belongs to a named pass, in `port/src/render/passes.hpp` on Chronicle's `noktus`. Proven
  on 31 scenes: no unnamed or uncounted draws, all pixel identical. The measured frames are in
  [FRAME_MAP.md](FRAME_MAP.md).

## Noticed

Problems found outside someone's claim, for the owner to sort.

- `--jump edit:99` crashes Chronicle (segfault): the interior has no room to load. `--town-interior` avoids it.
- Chronicle's truncation report needs regenerating before any PR from `noktus`: the hooks moved lines in
  `editloop.cpp` and `movechara.cpp`.
- Title, attract and opening are one pass each so far. Their inner stretches (trails, fog, water) need splitting before
  step 11.
- Town `DepthOfField` includes the port's far drawing (`EdDrawBeyondRetailReach`), so it covers characters and parts, not
  just blur. Split it when step 6 sorts materials into passes.
- Dungeon `Effects` includes lock-on cursors and other 3D sprites.
- `interior_i01h01_night` lights the characters more brightly than day. Possibly lamp light from the cfg; not checked.
