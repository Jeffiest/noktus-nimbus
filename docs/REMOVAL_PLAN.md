# Removing the old renderer

Brought forward from step 13 by the owner, 2026-11-06: nothing of Kazarov's renderer is to run, ahead of steps 6 to 12. It needs no look to change: what Noktus draws today is what stays.

Measured before starting: the game and Kazarov's platform code link 75 of its functions, across 23 of Chronicle's source files. Most of the rest of `gfx` is the 11,000 lines of drawing they reach.

## What's done

Kazarov's renderer is out of Chronicle's build. `port/src/render/gfx_host.cpp` answers what game code still asks of a renderer, from Kazarov's layout rules with its MIT notice, and Noktus does all the drawing, with a window or into a picture. There's no setting: `video.renderer`, `video.render_thread` and `DC_RENDERER` are gone, and saved files holding the first two are read without complaint. All 44 tick pictures are byte-identical to `MoonSea/disc-derived/mirror/hdr-sdr3`. `app/presentation.cpp` shrank to the FPS counter and reading pictures back, and `--perf-log`, `--display-per-tick`, `DC_PRESENT_STATS` and `tools/harness/perf.py` went with what they measured. Kazarov's renderer tests went too, and with them the Chronicle tests that read display lists: animated poses across buffers, strip order, cloth blending, and the render thread. **To verify** in play: nothing now tests those by reading lists, though the scene pictures cover what they draw. The rest of Chronicle's suite passes on llvmpipe, with `tests/gfx_fixture.hpp` drawing through Noktus, and `gfx_host_test.cpp` covers the layout rules.

## Order of work

What's left is tidying, since nothing of it runs:

1. **Its types.** What the game still names from `gfx/gfx.hpp` moves to `render/types.hpp`, and the header goes. Kazarov's platform overlay still draws through it, which is why `gfx_host.cpp` keeps `Draw2D`.
2. **Names.** `noktus_mirror` is no longer a mirror.

## What this gives up

The harness has no live renderer to compare with now: `MoonSea/disc-derived/mirror/hdr-sdr3` is the frozen reference. Today's renderer can't be turned back on to tell which of the two a bug is in.

**To decide:** Android and Switch draw with Kazarov's renderer, and Noktus has never run on either. Chronicle's `noktus` branch no longer builds for them. Their code stays in the tree until the owner says otherwise.
