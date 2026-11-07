# Removing the old renderer

Brought forward from step 13 by the owner, 2026-11-06: nothing of Kazarov's renderer is to run by default, ahead of steps 6 to 12. It needs no look to change: what Noktus draws today is what stays.

Measured before starting: the game and Kazarov's platform code link 75 of its functions, across 23 of Chronicle's source files. Most of the rest of `gfx` is the 11,000 lines of drawing they reach.

## What's done

Noktus draws the game by default, and Kazarov's renderer doesn't start. `port/src/render/gfx_host.cpp` answers what game code still asks of a renderer, from Kazarov's layout rules with its MIT notice. `video.renderer` and `video.render_thread` are gone, and saved files holding them are read without complaint. All 44 tick pictures are byte-identical to `MoonSea/disc-derived/mirror/hdr-sdr3`.

The owner asked on 2026-11-07 to keep the old renderer behind a toggle for testing, so its code is still built. `DC_RENDERER=kazarov` has it draw, and `DC_NOKTUS_MIRROR` then has Noktus draw alongside. It's in the environment only, because older builds saved `video.renderer` as `kazarov`. Its sources are built with `port/src/render/kazarov_names.hpp` forced in, so that `gfx_host.cpp` can answer to the real names and pass calls on, and `tools/kazarov` needs no change. Its presentation is apart in `app/kazarov_presentation.cpp`, and `--perf-log`, `--display-per-tick` and `DC_PRESENT_STATS` work with it.

Kazarov's renderer tests still aren't built, and neither are the Chronicle tests that read display lists: animated poses across buffers, strip order, cloth blending, and the render thread. **To verify** in play: scene pictures cover what they draw, and the toggle can now show which renderer differs. `tests/gfx_fixture.hpp` draws through Noktus, and `gfx_host_test.cpp` covers the layout rules.

## Order of work

What's left is tidying, and none of it runs by default:

1. **Its code.** At step 13 the toggle goes: `kazarov_names.hpp`, `kazarov_presentation.cpp`, the `KazarovDraws` branches and the Kazarov sources in `port/CMakeLists.txt`.
2. **Its types.** What the game still names from `gfx/gfx.hpp` moves to `render/types.hpp`, and the header goes. Kazarov's platform overlay still draws through it, which is why `gfx_host.cpp` keeps `Draw2D`.
3. **Names.** `noktus_mirror` is no longer only a mirror.

## What this gives up

Nothing for comparing: `MoonSea/disc-derived/mirror/hdr-sdr3` is the frozen reference, and the old renderer can still be run beside Noktus to tell which of the two a bug is in.

**To decide:** Android and Switch drew with Kazarov's renderer, and Noktus has never run on either. On this branch they'd draw with Noktus too, as `DC_RENDERER` has no default per platform: Switch can set it in its arguments, and Android has no way to. Nobody has built them since Noktus took over, so whether they build is unknown, and what their docs say of the pipeline cache and of render scale doesn't hold under Noktus. Their code stays in the tree until the owner says otherwise.
