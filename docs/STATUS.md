# Status

Updated 2026-11-03.

## Now

Stage 1 step 0 is finished, waiting for the owner to review and commit. No renderer code exists yet.

## Next

Step 1 of [BUILD_ORDER.md](BUILD_ORDER.md): name today's passes. Starts when the owner says so.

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

## Noticed

Problems found outside someone's claim, for the owner to sort.

- `--jump edit:99` crashes Chronicle (segfault): the interior has no room to load. `--town-interior` avoids it.
- Chronicle's truncation report needs regenerating before any PR from `noktus`: the hooks moved lines in
  `editloop.cpp` and `movechara.cpp`.
- `interior_i01h01_night` lights the characters more brightly than day. Possibly lamp light from the cfg; not checked.
