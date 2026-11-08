# Step 6 plan

**Agreed by the owner, 2026-11-07.**

Step 6 in [BUILD_ORDER.md](BUILD_ORDER.md): real opaque, transparent and effect passes in place of the game's draw order, a class for every material, the interface on its own target, motion vectors from each pass, and anti-aliasing on them. The scene stays in gamma until step 7, and shadow volumes stay until step 8.

## Where it starts

Measured, unless it says otherwise:

- **Passes are named but not used.** Since step 1, Chronicle names a pass for every draw (`port/src/render/passes.hpp`, 67 places), but Noktus's `SetPass` does nothing: a tick plays in the order the game drew it.
- **2D says where it belongs** (step 2: `Layer2D`), so the interface can be told from 2D among the scene without guessing from shapes.
- **Materials say how a surface looks, but not what kind it is.** Across the 31 scenes surveyed on 2026-11-03, 2,546,532 draws used 113 states: 239,767 opaque, 2,038,636 alpha blended (most of them with an alpha test as well), 194,432 additive, 39,489 darkening, and the rest fixed-add, screen and alpha-only. See "Draw states the game uses" in `MoonSea/MoonSea-notes.md`.
- **The order does real work.** [FRAME_MAP.md](FRAME_MAP.md) shows it: in a town, depth of field is drawn before the characters, which keeps them sharp, and shadow volumes go down between the world and the characters, so characters aren't darkened by them. Water grabs the screen mid-frame. These stay as they are in this step: steps 8, 10 and 11 replace them. Here they become nodes with declared inputs, in their place.
- **The interface isn't last.** Of the 44 scenes, 4 draw 3D after interface draws (menu item and weapon models among them), 5 grab the screen after them, and 43 draw other 2D after them (step 5, slice 4).

## Order of work

From what changes nothing towards what changes the picture. Every slice ends with all 44 scenes compared against the frozen pictures, at ticks and between them. A difference is either explained and accepted by the owner, or fixed: none passes quietly.

1. **Passes reach Noktus.** Built. Chronicle tells Noktus each pass as it's named, each command keeps the pass it was given in (`Tick::passes`), and `TickPasses` reports a tick's runs of draws and blits by pass. Chronicle's pass trace checks them against its own count every tick, and `tools/harness/passes.py` fails on any difference: all 17,478 ticks of the 44 scenes match, in pass, draws and copies, and all 44 pictures are identical. The harness runs offscreen, where nothing is paced; when paced, copies between ticks go in the next tick as no pass's, which a test in `tests/paced.cpp` covers. Noktus has a `TextureAnimation` pass now, which Chronicle already named.
   The first opening of Options, measured on the RTX 3070 in a Debug build at 1080p: one tick of 76 ms, almost all of it the first drawing of its text. The shortcuts line took 37 ms, since the button symbols' atlas is decoded from PNG on the game's thread the first time it's drawn, then made a texture; the help window took 14 ms, the rows 6 and the tabs 3. Loading `option.pac` took 0.1 ms and its textures and messages 9 ms, and the one new pipeline was already cached by the driver. A second opening had no slow tick. In a Release build the same first drawing took about 6 ms: the shortcuts 3.6 (1.5 of it decoding the symbols and 0.65 making their texture), the help window 0.9, the rows 0.8 and the tabs 0.4. That fits in a tick, so the lag the owner saw was more likely pipelines made on the render thread as Options first drew, which the next part removes. Chronicle now decodes every style of symbols and makes their textures at start (`glyphs::Preload`), about 3 ms a style in Release and 30 ms for all nine: on Auto the device isn't known until input is first read. That first texture is also what starts Noktus, so the preload comes after the tick rate is set. Uncached, the game's first pipelines took 5 to 15 ms each on NVIDIA.
   **Pipelines made ahead,** added by the owner on 2026-11-07. Depth testing, depth writing, culling and the stencil are set with each draw (core in Vulkan 1.3), so a pipeline is only blend, colour writes, lines and mesh: 64 of them, all made when Noktus starts, on up to 8 threads, along with the output pass's for every format a window can be given that the GPU can draw to, which includes each a picture is read in. On the RTX 3070 that took about 30 ms with no cache at all, and 25 with the driver's. A pipeline cache is kept in a file the host names (`VulkanHost::pipeline_cache`; Chronicle's is beside `config.json`), used only if its header names this GPU and driver, written beside and moved over, and only when it holds something new. Lavapipe gave 20 bytes with no header, seen once, so there nothing is written. A file damaged past its header goes to the driver as it is: no checksum of our own. Each draw now sets nine pieces of state, changed or not, a CPU cost not yet measured. `PaceReport::late_pipelines` counts any pipeline made while drawing, and Chronicle prints it in its pacing line. Every pass this step adds makes its pipelines the same way.
2. **A class for every material.** Each draw is classed from its material alone: opaque, cutout (alpha-tested and writing depth), transparent, additive and other effects, shadow volume, or interface. A table lists every material seen in the 44 scenes with its class and the rule that gave it. Those no rule can settle go to the owner by name. Nothing drawn changes.
3. **The interface on its own target.** Interface draws go to a target of their own, composited over the scene at the end, at paper white in HDR, and the scene's depth then holds the 3D world alone. The measured exceptions are designed one by one: menu models get a 3D pass inside the interface, with depth of their own, and each of the 5 grabs is looked at to see whether it needs the interface in its picture. SDR should stay identical; any scene that changes is listed.
4. **Opaque first.** The world's opaque and cutout surfaces are drawn first, nearest first, so less is drawn twice. Sky follows, then shadow volumes, then characters, keeping what the game's order does today. Each scene is compared, and differences from equal depths or draws that ignore depth are listed.
5. **Transparent and effects.** Transparent surfaces are sorted back to front by object, and effects come after them. Where the game's order differs from back to front, the picture can change: each change is shown to the owner.
6. **The game's mid-frame steps as nodes.** Water's grabs, depth of field, haze and the lens flare's depth reads become graph nodes that declare what they read and write, in today's places.
7. **Motion vectors.** Each pass writes how far each pixel moved since the last frame, from the previous and current places Noktus already matches between ticks. What has no earlier place (new effects, rebuilt draws, transparent surfaces) is marked, pass by pass. Checked by moving a frame along its vectors and comparing it with the next. Vectors, depth and the camera's jitter follow the conventions FSR and DLSS take, so either can be added later without redoing this.
8. **Anti-aliasing.** Our own TAA, on the motion vectors, before the interface goes on, so the game's 2D stays sharp. Judged on edges and on how soft the game's textures get.

## Speed

The owner's goal, in [DECISIONS.md](DECISIONS.md): a low-latency, smoothly paced pipeline, and 1080p on the owner's laptop GPU without the improved rendering. Each slice measures GPU time per pass here, with timestamps, on the 44 scenes, and none may make a frame slower without saying why. Passes add no frames of latency: anti-aliasing reads the frame before, never waits for the next. The laptop itself is measured by the owner at the slices that change the most (3, 4 and 8). Code quality and features come first.

## For the owner

1. **Which anti-aliasing.** Decided 2026-11-07: our own TAA, and only TAA for now. FSR is planned at the least, likely DLSS and DLAA too: see [DECISIONS.md](DECISIONS.md).
2. **This plan.** Agreed by the owner, 2026-11-07, with the speed goal above.

## Not in this step

Linear colour and real light (step 7), shadow maps (8), water's own pass (10), and depth of field's character rule, haze from depth and the other effects (11). The Low preset's numbers wait for step 12.
