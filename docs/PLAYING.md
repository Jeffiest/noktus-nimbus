# Playing

Installing is covered in the [README](../README.md).

## Controls

A controller's buttons work as the PlayStation 2 controller's, by position: Cross is the bottom face button (A on an Xbox controller),
Circle the right one, Square the left one and Triangle the top one.

| Action | Controller | Keyboard and mouse |
|---|---|---|
| Walk | Left stick | W A S D |
| Camera | Right stick | Mouse, or I J K L |
| Attack, talk, open, confirm | Cross | Left click, Space |
| Lock on, back | Circle | Right click |
| Use the active item | Square | E |
| Menu | Triangle | Tab, Escape |
| Guard (while locked on) | R1 | F, X |
| Next target (while locked on) | L1 | Z |
| Camera behind the character | L2 | Q |
| First-person view | R2 | R |
| Switch character | Select | C, Backspace |
| Pause | Start | Enter |
| Pick the active item | D-pad left and right | Left and right arrows |
| Show the frame rate | | F3 |

To change them: Options, Bindings page.

## Options

Open the menu (Triangle, or Tab) during play and choose Options. L1 and R1 turn the pages.

- **Quality** sets the graphics: Low, Medium, High or Ultra. The first start picks one for your graphics card, and steps it down once if
  a town or dungeon then runs slowly.
- **V-Sync** is best left On. With it on, Frame Limit's default, Refresh Rate, matches your display.
- **Volume** at 100% is already below the sound's full level.

## HDR (Windows)

1. Turn HDR on in Windows: Settings, System, Display, Use HDR.
2. In the game: Options, Display page, HDR. Choose HDR10 or scRGB.
3. Choose Calibrate HDR and follow the two steps: Peak Brightness first, then Paper White.

HDR isn't available on Linux yet.

## Logs

When something goes wrong, the log helps. Attach it to a report.

| Started from | Log |
|---|---|
| The launcher | `chronicle.log` in the save folder (the run before is `chronicle.previous.log`) |
| `Play.bat` (Windows) | `chronicle.log` in the game's folder |
| `play.sh` (Linux) | The terminal it was started from |

The launcher's Play page has a button that opens the save folder.

## Known issues

- With V-Sync Off, the picture tears, and camera movement can look uneven unless the frame limit matches the display's refresh rate.
- Sun shadows can show a thin dark line along some ledges.
- In a dungeon, the floor select shows the area's title card behind it for a few seconds.
- In a window, the system can hold a frame for a moment every few seconds. If you notice it, try full screen.
- The launcher doesn't update the game in the Flatpak. Flatpak updates it.
- On a scaled Wayland desktop (SteamOS's Desktop Mode on a TV, say), the Flatpak's launcher may be only partly drawn and its
  buttons may not respond (the Linux download's launcher avoids it by itself from the version after 1.0.0-rc.3; on rc.3, start
  it with `SDL_VIDEO_DRIVER=x11 ./noktus-launcher`). For the Flatpak, starting it from a terminal may help:
  `flatpak run --socket=x11 --env=SDL_VIDEO_DRIVER=x11 --command=noktus-launcher io.github.sirfancybacon.noktus-nimbus`.
- macOS isn't supported.
