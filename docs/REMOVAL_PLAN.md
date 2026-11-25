# Removing the old renderer

Brought forward from step 13 by the owner, 2026-11-06: nothing of Kazarov's renderer is to run by default, ahead of steps 6 to 12. It needs no look to change: what Noktus draws today is what stays.

Measured before starting: the game and Kazarov's platform code link 75 of its functions, across 23 of Chronicle's source files. Most of the rest of `gfx` is the 11,000 lines of drawing they reach.

## What's done

Noktus draws the game by default, and Kazarov's renderer doesn't start. `port/src/render/gfx_host.cpp` answers what game code still asks of a renderer, from Kazarov's layout rules with its MIT notice. `video.renderer` and `video.render_thread` are gone, and saved files holding them are read without complaint. All 44 tick pictures are byte-identical to `MoonSea/disc-derived/mirror/hdr-sdr3`.

The owner asked on 2026-11-07 to keep the old renderer behind a toggle for testing, and on 2026-11-25 said to go on with step 13.

**Step 13, 2026-11-25:** the toggle and the old renderer left the build. `DC_RENDERER`, `app/kazarov_presentation.cpp`, `render/kazarov_names.hpp`
and the `KazarovDraws` branches are gone, and Kazarov's renderer sources and shaders are filtered out of `dc_host` in `port/CMakeLists.txt`
(only `gfx/tim2.cpp`, its TIM2 decoder, stays). So are what only worked with it: `--perf-log`, `--display-per-tick`, `DC_PRESENT_STATS`,
`DC_RENDER_THREAD`, its pipeline cache, and the harness's `perf.py`, `mirror.py`, `between.py` and `capture.py --renderer`. Every scene was
captured before and after on the same machine: 54 of 59 byte-identical, and the other five (`e02_night`, `georama`, `queens_night`,
`temple_s40`, `thunder_s40`) differ as much between two runs of the same build. The default never ran the old renderer, so it gave back no video memory: there was no second
copy of the textures to free. Android and the Switch, which drew with it, were removed from Chronicle the same day, on the owner's order.

**Tidying, the same day:** game code outside `port/src/render` names `render::` types (`render/types.hpp`) where it named `gfx`'s; what's left
naming `gfx` directly is the host's own setup in `main.cpp` and `platform/firstrun.cpp`, and the adapter. `gfx/gfx.hpp` itself stays while
Kazarov's platform code (the window, the overlay's text) is linked, since it calls through it, and `gfx_host.cpp` answers those calls.
`noktus_mirror` is `noktus_host` now, its `Mirror*` calls `Noktus*`; `DC_NOKTUS_MIRROR` and the `noktus mirror:` line keep their names, which
the harness reads.

## Order of work

What's left is **the full playthrough** (the owner): no PS2 rendering left anywhere. Then step 13 and Stage 1 are finished.

The adapter stays for as long as Chronicle's game code is the game: TEXA, the texture registry's VRAM keys and the GS state it reads are
how the game's calls arrive, and nothing past the adapter sees them.

## What this gives up

Running the old renderer beside Noktus to tell which of the two a bug is in. `MoonSea/disc-derived/mirror/hdr-sdr3` stays the frozen reference
of its pictures, and builds from before step 13 can still be run.

**Decided 2026-11-25:** Android and the Switch, which drew with the old renderer and never ran Noktus, were removed from Chronicle. If either comes back, it is built on Noktus.
