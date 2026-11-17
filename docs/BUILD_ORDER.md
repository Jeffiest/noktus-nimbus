# Stage 1 build order

Draft, 2026-11-03. Steps 0 to 13. Sizes are relative (S, M, L, XL), not time estimates. Inventory numbers refer to
"Renderer inventory" in `MoonSea/MoonSea-notes.md`.

**How it stays safe:**

- The game keeps running after every step, and each step gets a comparison before the next starts.
- Steps 1 to 3 change structure only, so they must be **pixel identical** to Chronicle.
- Step 4 must be **very close**. Steps 5 on change the look on purpose, so they use the side-by-side **looks correct**
  check, on the Low preset.
- Game logic doesn't change: tick timing, fishing, collision, `in_water` and everything else stay exact.
- The old renderer stops running ahead of steps 6 to 12, by the owner's decision of 2026-11-06, and stays behind `DC_RENDERER=kazarov` for testing, by their decision of 2026-11-07: see [REMOVAL_PLAN.md](REMOVAL_PLAN.md). Comparisons are against frozen pictures, or against it live.

## Foundations: nothing visible changes

**0. Home and comparison harness (M).**
Extend the UI parity harness from
menus to 3D, with a fixed scene set captured on a real GPU: town by day and night, dungeon, back floor, interior,
fishing, a cutscene, title, opening, menus, Georama editing.
Done when: one command captures every scene and reports differences. Captures stay on this machine.

**1. Name today's passes (S).**
Tag each stretch of today's frame with a pass name, for each mode: town, dungeon, interior, title, opening, menus.
Produces the real map of the frame (inventory 8).
Done when: every draw belongs to a named pass, and output is pixel identical.

**2. Tag 2D (M).**
Every 2D draw declares its layer, so the new renderer never has to guess (19): each pass has a usual layer, and exceptions
say so. Kazarov's guessing stays until step 13, since Kazarov isn't changed; a trace checks each declaration against it.
Done when: no draw in the scene set disagrees with its declared layer, and output is pixel identical.

**3. Separate the game from the GS (XL, the biggest step).**
The game's drawing goes through one adapter onto Noktus's own interface, still driving today's renderer. The game's calls
keep their PS2 terms, as arguments to its own drawing functions; nothing past the adapter sees them. In slices, each proven
pixel identical:

1. Noktus's scene and material interface, with no PS2 types.
2. The adapter: the game's drawing functions and the files that use `gfx` directly go through it. Materials are built
   from the game's state at each draw, and from frame-name codes and blend settings (5).
3. Opacity separated from ambient alpha; text blink as a draw-time colour. Both turned out to be so already.
4. Textures by name in place of TBP0/CBP keys (11); weapon icons copied by colour. Mostly so already; the interface gained textures
   and meshes.
5. Moved to step 4: today's display lists are inside Kazarov, so a retained scene here would be a copy to throw away.
6. The raw palette check tool, to settle the patch copies (see "Textures and palettes" in `MoonSea/MoonSea-notes.md`).

Done when: only the adapter talks to the renderer, nothing past it uses GS terms, and output is pixel identical.

## New renderer: same look

**4. Render graph, matching today (L).**
Start by listing what is written fresh, what is reused from Kazarov and what stays behind, for the owner to review.
New backend beside the old one: render graph, forward passes, today's gamma-space targets and per-vertex lighting. This
proves the architecture before anything changes on purpose.
Also here, from step 3: a retained scene with previous and current transforms in place of display list replays (21), modern frame
pacing to the display (see "Frame pacing" in `MoonSea/MoonSea-notes.md`), and field units (20) converted at the boundary. Their
conversion already sits in one place (`MGPortLogicalX`, `MGPortLogicalY` and friends in `gs_state.cpp`).
Done when: all scenes are very close to Chronicle, on Windows and Linux (macOS left untested, the owner's decision of 2026-11-16).

**5. Float output and HDR (M).**
RGBA16F scene still holding today's gamma values, SDR and HDR output transforms, dithering. Display settings and a calibration screen. The settings framework starts here, so each later feature adds its
own row. Side-by-side pictures of a linear scene, for the owner, ahead of step 7. Plan: [STEP5_PLAN.md](STEP5_PLAN.md).
Done when: SDR is the accepted reference, and the user has checked HDR on the Windows display. HDR looks like SDR until
real light gives it highlights: what's checked here is the path, paper white and the blacks.

## Real light

**6. Materials and passes (L).**
Real opaque, transparent and effect passes, replacing submission order. glTF PBR materials without maps yet: `__C` as
emissive, `__APP` additive, alpha rules, texture animation with copy destinations kept uncompressed.
The interface and HUD move to their own target, composited at paper white, and never touch the scene's depth.
Each pass writes motion vectors as it draws, from the previous and current places already matched between ticks, with
what has no earlier place (new effects, rebuilt draws, transparent surfaces) settled pass by pass. Anti-aliasing follows
on those vectors, before the interface goes on: which kind is an open question in `docs/DECISIONS.md`.
Done when: every material has a class, the hand-decided ones are listed, scenes look correct, and edges are smooth
without softening the game's textures.

**7. Linear and real lighting (L).**
The scene goes linear with a neutral tone map, and a first pass over the game's blends follows at once, so nothing stays
wrong until step 11. Then per-pixel lights from cfg presets, sun arc with moon fade, event script lights, thunder, ambient floor (GI tier 1), real
part lamps and fires, interiors as baked lightmaps, minimum brightness on faces.
Plan: [STEP7_PLAN.md](STEP7_PLAN.md).
Done when: each time of day looks correct in every scene, and dark maps stay dark.

**8. Shadows (M).**
Shadow maps, with `SHADOW_MODEL` meshes as possible proxies. Dungeon parts cast. Sun limit tuned by eye. `kage__*` and
`_k` removed, with a per-map check for lost contact shading.
Plan: [STEP8_PLAN.md](STEP8_PLAN.md).
Done when: shadows look right at every time of day, and no room has gone too dark.

**9. Ambient occlusion (M).**
GI tier 2, in Stage 1 by the owner's decision of 2026-11-15; tiers 3 and 4 (probes, bounce) moved to Stage 2. Plan:
[STEP9_PLAN.md](STEP9_PLAN.md).
Done when: corners and contact points darken where the ambient lights them, direct light untouched, at a cost the laptop takes.

**10. Water (M).**
One water pass reading the opaque scene, replacing the frame grabs. Depth colour, real reflections. Town, dungeon, title
and attract surfaces, rivers.
Done when: water looks better everywhere, and fishing and `in_water` behave exactly as before.

## Finish

**11. Effects and post (L).**
The final re-tuning of every 3D effect for linear colour, on top of step 7's first pass. Depth of field with a character rule, heat haze from depth, shimmer, lens
flare (async depth), title trails and fog, frame feedback per tick (14 to 18).
Done when: every effect passes side by side.

## Audio

**A1. The audio engine (XL).**
All of the game's audio in Noktus, written fresh (the owner's decision of 2026-11-14). Begun after step 9 (slices 0 and 1 built); the rest waits
until step 11 is done, so the lighting is finished first (the owner, 2026-11-16), and comes before step 12. Plan: [AUDIO_PLAN.md](AUDIO_PLAN.md).
Done when: every sound and piece of music plays as the PS2's did, in stereo, 5.1 and 7.1, and Kazarov's audio has left the build.

## Finish, continued

**12. Presets (M).**
Low, Medium, High and Ultra filled in from real measurements, every setting exposed, translations in all four languages.
To try: the first start picking a preset, and the anti-aliasing with it, from the hardware it finds (the owner, 2026-11-16).
Done when: every preset looks correct, and Ultra reaches the engine's limits.

**13. Remove the old renderer (M).**
Kazarov's renderer stops running early, and its code leaves the build here: see [REMOVAL_PLAN.md](REMOVAL_PLAN.md). What's left for this step is deleting GS-shaped rendering: `draw.frag`'s GS logic, TEXA, the texture registry's VRAM identity. The adapter stays for as long
as Chronicle's game code is the game, since its calls still use PS2 terms. Full playthrough check.
Done when: no PS2 rendering remains, and Stage 1 is finished.

## Risks to watch

- **Step 3 touches most of the game's drawing code,** so it makes merging from upstream Chronicle harder.
- **`noktus` sits on `testing`,** which holds work not yet in master, so steps 1 and 2 can't go upstream as they stand.
  They would need redoing on master, or waiting until `testing`'s work has merged. `testing` also moves, so it gets
  merged into `noktus` from time to time.
- **Mac runs through MoltenVK:** test on it at step 4, not at the end. The user can't test Mac HDR.
- **Step 6's material classing** may produce many hand decisions.
- **Step 4 is throwaway-looking work,** but it is what proves the architecture before look changes begin. Skipping it
  would mean debugging structure and appearance at once.
