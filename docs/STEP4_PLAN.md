# Step 4 plan

Agreed by the owner, 2026-11-03. Line counts are from Kazarov's pin `5909b524`.

Step 4 builds the first real renderer: a render graph, a retained scene and modern frame pacing, matching today's look. Real
lighting, HDR and water come in later steps.

## What happens to Kazarov's renderer

| Kazarov file | Lines | What it does | Plan |
|---|---|---|---|
| `renderer.cpp` | 2,027 | Vulkan start-up, device choice, swapchain, frame loop | **Reuse** device and swapchain parts, write the frame loop fresh |
| `memory.cpp` | 473 | GPU memory | **Reuse** |
| `requirements.cpp` | 157 | Checks what a GPU supports | **Reuse** |
| `readback.cpp` | 294 | Reads images back, for screenshots and tests | **Reuse** |
| `thread.cpp` | 245 | Render thread | **Reuse** what fits; pacing changes it |
| `resources.cpp` | 1,041 | Textures, meshes, render targets | **Reuse** in part; palettes and PS2 alpha stay behind |
| `draw.cpp` | 2,511 | Draws, with GS state and the 2D rules | **Write fresh** |
| `pipelines.cpp` | 1,211 | Pipelines for GS blend modes | **Write fresh** from Noktus's materials |
| `displaylist.cpp` | 2,157 | Recording and interpolated replay | **Write fresh** as the retained scene |
| shaders | | GS blending, fog, TEXA | **Write fresh** |
| `tim2.cpp` | 355 | Reads PS2 textures | **Leave behind** |
| `vulkan_android.cpp` | 96 | Android | **Leave behind** |

Why reuse any of it: device choice, swapchains, memory and the MoltenVK workarounds hold no PS2 thinking, and they're the kind of code
where bugs only show on someone else's GPU. A search of those files finds no GS terms. They come across under Kazarov's MIT licence,
with its notice kept.

## A gap the plan had missed

Three parts of Kazarov's `platform` call `gfx` directly: `overlay.cpp` (the FPS counter, 16 uses), `ttffont.cpp` (the text font's atlas, 14)
and `glyphs.cpp` (button symbols, 11). `window.cpp` has 4 uses. Kazarov can't be changed, and two renderers can't share a device, so
these have to move to the new renderer.

**Recommendation:** write Noktus versions of those three, and draw them through Noktus's interface. They're small. `window.cpp` needs a
closer look.

`port/src/app`, `main.cpp` and `port/src/platform` also call `gfx` for start-up and presenting, and they move over in the first slice.

## Order of work

Each slice ends with a comparison on the Low bar: very close to Chronicle, in all 32 scenes. The old renderer stays selectable until step 13.

1. **A window.** Noktus builds as a library, starts Vulkan, opens a window and clears it, chosen with a switch in Chronicle.
2. **2D.** Menus, text, the overlay, fonts and glyphs.
3. **Meshes.** Materials, today's per-vertex lighting and fog.
4. **Surfaces.** Frame grabs, depth of field, water as it is today, stencil shadows, passes in today's order.
5. **Retained scene and pacing.** Objects tracked between ticks, frames paced to the display, motion sampled for when a frame is shown.
   This is where the stutter should go.
6. **Clean-up.** Field units converted at the boundary, `gfx` types out of game code where the adapter allows.

Slice 5 could come earlier, right after meshes, if the stutter matters more than finishing effects first.

## Slice 5 in steps

Worked out 2026-11-04. Each step is proven before the next starts.

- **5a. Keep the tick.** Noktus records a tick as plain data (`src/tick.hpp`) and plays it at `EndTick`, in place of recording Vulkan commands as the game calls. Nothing changes on screen: all 32 scenes stay as they are.
- **5b. Display frames.** Objects are matched between the last two ticks, so a tick can be drawn at any moment between them, with moved transforms, the camera, and vertices for what blends. Proven against today's renderer at the same moment, not by eye: `capture.py --mirror --moment 0.5`, then `between.py`.
- **5c. Pacing.** A render thread, a clock that follows the display, and motion sampled for when a frame will be shown. Needs a real window: a second window beside the game comes first, so the owner can judge it before the takeover list below is finished.
  Display timing comes from the best a driver has: `VK_EXT_present_timing`, then `VK_KHR_present_wait`, then the frames' own timing. Frames wait before they're drawn, never after presenting, and how much latency to trade for steadiness is a setting.
  The clock assumes no fixed interval between frames, so an unlocked frame rate and variable refresh displays work the same way as a fixed one.
  Worker threads share out matching ticks, alongside the tick's playing, and per-draw maths on large ticks, which measurably helps from about 1,000 draws. Recording commands in parallel isn't built: nothing needs it yet.

## Needed before Noktus owns the window

Found by review, 2026-11-04. The mirror draws offscreen at a fixed size, so none of it shows yet, and all of it must exist before `video.renderer` can pick Noktus.

- **Resizing.** The target and surfaces keep their start-up size while the swapchain follows the window, and a minimised window gives an empty extent.
- **Letterbox.** With `config.aspect` other than Auto, today's renderer clips to the frame and frame targets stop following the window. Noktus always extends.
- **Interface Size.** Nothing scales `Ui` draws yet.
- **Anchored HUD draws.** Today's renderer clamps them to their shifted frame, so a piece hidden past the frame's edge could show in Noktus. **To verify.**
- **`render_scale`.** A configured value isn't read: surfaces use the whole multiple of the frame it defaults to.
- **The frame's size.** 640 by 480 is fixed in `src/placement.hpp`. The game should declare it.
- **`CopySceneDepth` refusing.** It returns false, but the game asks today's renderer whether a copy can happen.

## Decided

The owner's answers, 2026-11-03, are in [DECISIONS.md](DECISIONS.md): reuse the plumbing with credit, `video.renderer` for now, optimised Vulkan only, our own render graph, and pacing wherever the code fits best.
