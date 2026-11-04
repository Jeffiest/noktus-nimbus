# Status

Updated 2026-11-03.

## Now

Stage 1 step 3 is under way. Slice 1 is done. Slice 2 is part done: every draw's state goes through a Noktus material, and every mesh draw's data is proven to fit Noktus's interface. No renderer code exists yet.

## Next

Step 4 of [BUILD_ORDER.md](BUILD_ORDER.md): render graph, matching today. Starts when the owner says so.

## Claims

One line per agent at work. See "Before you start any work" in [AGENTS.md](../AGENTS.md).

| Area | Agent or tool | Since | Task |
|---|---|---|---|
| Step 3 game and GS | Claude | 2026-11-03 | Survey and slices on Chronicle's `noktus` branch |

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
  shader, and normals follow the transform. **To verify** at step 4. Still to do: 2D vertices, render targets and frame
  grabs, the files that use `gfx` directly.

## Noticed

Problems found outside someone's claim, for the owner to sort.

- `--jump edit:99` crashes Chronicle (segfault): the interior has no room to load. `--town-interior` avoids it.
- Chronicle's truncation report needs regenerating before any PR from `noktus`: the hooks moved lines in
  `editloop.cpp` and `movechara.cpp`.
- Frame pacing, reported by the owner 2026-11-03: interpolated frames are very unstable, and 60 fps is steadier but not as steady
  as PCSX2. For step 3 slice 5 and the optimisation pass. **To verify:** measured on a real window; the harness runs offscreen
  and can't see this.
- Fixed on `noktus`: villagers, event NPCs and the player took no fog. A retail bug: `SetAttr(attr, 1, 4)` sets the fog value then
  applies only the clip bit; it should be `0x44`. Reference renewed to include it; `reference/testing-407e52ca` kept.
- Fake shadows take no fog either: step 8 replaces them.
- `cloth.cpp` turns fog off for cloth outright, so cloth on a distant character may now stand out. **To verify.**
- Title, attract and opening are one pass each so far. Their inner stretches (trails, fog, water) need splitting before
  step 11.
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
