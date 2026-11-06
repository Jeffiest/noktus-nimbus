# Step 5 plan

Float output and HDR: see "5" in [BUILD_ORDER.md](BUILD_ORDER.md), and "Colour" and "HDR" in [ARCHITECTURE.md](ARCHITECTURE.md). Started 2026-11-06.

## Linear comes later

Every blend in the game was made for gamma-space colour, and nothing can be tuned for linear until the passes and lights it sits on exist. So the scene stays in gamma through this step, in float, and goes linear with real lighting in step 7: see [DECISIONS.md](DECISIONS.md). Slices run from what changes nothing towards what changes the picture.

## Order of work

Each slice ends with the 44 scenes compared, and says what it changed on purpose.

1. **An output pass.** Built. A shader between the picture and the window, in place of a copy. Reading a picture goes through it too, so tests and comparisons see what a window of the target's size gets in 8 bits, with or without one. All 44 tick and 88 between-tick scene pictures are byte-identical, which proves the read. The window's own path was compared with its picture once, byte for byte, with a temporary check (see STATUS). A window at another size filters, and an sRGB window would encode on top: **To verify** if `PickFormat` ever falls back to one.
2. **Dithering,** in that pass. Changes output by at most a step of the last bit, on purpose.
3. **A float scene, still in gamma.** RGBA16F targets holding today's values. Blends stop rounding to 8 bits and may stop clipping: where retail's look depends on either, that's found here, with nothing else moving.
4. **The interface in its own target,** composited in the output pass, once what draws in which layer and order is proven not to change the picture.
5. **Linear, measured.** Side-by-side pictures of the scene in linear with a neutral tone map against gamma, for the owner, so step 7 holds fewer surprises. Nothing ships linear.
6. **HDR output on Windows.** HDR10 or scRGB, peak brightness, paper white, gamma 2.2 matching. Only the owner's Windows display can judge it, and it looks like SDR until real light brings highlights.
7. **Settings.** The settings framework, the display rows and the calibration screen, in all four languages.
