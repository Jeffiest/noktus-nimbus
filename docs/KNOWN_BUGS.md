# Known bugs

Bugs reported or found and not yet fixed, with what is known about each, for whoever picks one up. Players' short list is
docs/PLAYING.md, "Known issues". A bug leaves this file when it is fixed (the changelog then says so).

## The launcher on a Wayland desktop with display scaling (reported 2026-12-05)

**Report.** A player on a Steam Machine (SteamOS, Desktop Mode), on the Linux download (the version most likely 1.0.0-rc.3): the launcher's
window opens, but its contents fill only part of it, and no button can be clicked. Only a photo of the screen so far; not
reproduced here. **The player confirmed (2026-12-05) that starting the launcher with `SDL_VIDEO_DRIVER=x11
./noktus-launcher` fixes it.** So the fault lies in running on Wayland (SDL's Wayland backend, or how the launcher sizes
and scales its window there), not in the launcher's drawing or input handling as such: X11 changes the window, its surface,
its scaling and its input path all at once.

**What is known** (from the code and SDL's documentation).

- The Linux ZIP carries SDL 3.4.18, built with the Wayland development packages installed, so its Wayland backend is
  compiled in (`tools/linux-release/Containerfile`). The launcher sets no video-driver hint, so which backend SDL picks is
  SDL's choice on the player's desktop.
- SDL3's README-highdpi: on Wayland, as on macOS, window coordinates are logical and the extra detail comes from
  `SDL_WINDOW_HIGH_PIXEL_DENSITY` (`SDL_GetWindowSizeInPixels`, `SDL_GetWindowPixelDensity`); on X11 and Windows they are
  pixels, with the scale given as a content scale. An app should size its interface by the window's display scale, read
  once the window exists, and follow `SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED`. The documentation doesn't say what the
  display's content scale is on Wayland, nor whether a window's scale is known before it is shown.
- The launcher (`launcher/main.cpp`, `Run`) reads `SDL_GetDisplayContentScale` of the primary display (at least 1) before
  it makes its window, makes the window 900 x 640 times that scale with `SDL_WINDOW_HIGH_PIXEL_DENSITY`, and scales its
  look by the same number (font sizes and `ImGuiStyle::ScaleAllSizes`, `launcher/look.cpp`).
- Drawing is Dear ImGui 1.91.9b with its SDL3 and SDL_Renderer backends: the framebuffer scale is
  `SDL_GetWindowSizeInPixels` over `SDL_GetWindowSize`, read each frame, and the renderer backend applies it itself
  while SDL's own render scale is 1.

**From outside sources** (to verify on the player's machine).

- A preview of SteamOS 3.8 runs Desktop Mode on KDE Plasma 6 with Wayland by default
  ([GamingOnLinux, 2026-03](https://gamingonlinux.com/2026/03/steamos-3-8-0-preview-brings-initial-steam-machine-support-and-improvements-for-many-handhelds)).
- A Steam Machine on a TV is likely to have a scaled desktop; the player's scale isn't known.

**Suspected.**

- The photo (the drawing in the top-left part, the rest of the window clear) fits ImGui drawing at a framebuffer scale of
  1 into a surface whose pixel density is above 1: `SDL_GetWindowSizeInPixels` reporting the logical size, say, or the
  surface rescaled after ImGui read the sizes. The pointer, in logical coordinates, would then not meet the buttons where
  they appear, which would explain why none can be clicked.
- The launcher's own scaling by the content scale before the window exists is against SDL's advice for Wayland, but on
  its own it would make the interface too large and cropped, not drawn in a corner: worth correcting, not shown to be
  this bug.
- Less likely now: a Steam Input pointer problem, which would have to be specific to Wayland's pointer path, since the same
  pointer clicks through XWayland.

**Not checked.** None of this has run on Wayland: the development machine's desktop is X11 with no Wayland compositor.

**Next.**

1. Reproduce in a nested compositor (Weston) at 150% and 200%: the launcher's own picture (`NOKTUS_LAUNCHER_SHOT`, the
   renderer's pixels as ImGui drew them) together with a log line of what SDL reports each frame (window size and size
   in pixels, pixel density, the window's display scale, the display's content scale, ImGui's display size and
   framebuffer scale), before and after the window is shown; the picture alone can't show where the pointer lands.
2. Size by SDL's recommended way: make the window, then scale the look by the window's display scale over its pixel
   density (the scale in window coordinates: 1 where the compositor scales, the desktop's on X11 and Windows), keep the
   window within the display's usable bounds, and follow `SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED`.
3. Check on X11 and Windows that nothing changes there.

**Done for now (2026-12-05):** on a Wayland desktop with an X server, the launcher asks SDL for X11 first
(`SDL_HINT_VIDEO_DRIVER` "x11,wayland" in `Run`, the player's own `SDL_VIDEO_DRIVER` winning), and its log says which it
was drawn through. Checked on X11 with `WAYLAND_DISPLAY` set, not yet on a Wayland desktop (the player's confirmation is
of the same SDL setting given by hand). The Flatpak on Wayland gets no X11 access (`--socket=fallback-x11`), so no `DISPLAY`:
there it still runs on Wayland and needs the command below (the owner keeps fallback-x11, 2026-12-05). The real fix (the
steps above) would let it run on Wayland again.

**Workaround:** run the launcher through XWayland. The Linux download: `SDL_VIDEO_DRIVER=x11 ./noktus-launcher` (confirmed
by the player). The Flatpak, which on Wayland gets no X11 socket by itself (`--socket=fallback-x11`): `flatpak run
--socket=x11 --env=SDL_VIDEO_DRIVER=x11 --command=noktus-launcher io.github.sirfancybacon.noktus-nimbus` (not yet
confirmed). Where the desktop scales X11 apps itself, the launcher is expected to look soft rather than sharp.

The game's own window is not reported; it opens full screen at the display's size and was not looked at here.
