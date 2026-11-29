# Noktus Nimbus

A modern renderer for the Chronicle port of Dark Cloud, replacing every PS2-style rendering system: physically based
lighting, real shadows, HDR, and better water, while keeping the game's look and the artists' intent.

Noktus Nimbus comes from the Chronicle project and is built on its contributors' work: see [CREDITS.md](CREDITS.md). It is not for sale, and never will be.

## What it is

[Chronicle](https://github.com/TheMoonPeople/Chronicle) is a decompilation of Dark Cloud (PS2), rebuilt as a native PC game: the game's own
code, running without an emulator. Noktus Nimbus draws that game with a renderer of its own, in place of the PS2's way of drawing.
This repository holds all of it: the game's code as Chronicle's port carries it (`port/`), the renderer, the converter that sets the
game up from your disc, and the launcher. [docs/BUILDING.md](docs/BUILDING.md) says how to build it.

The first stage keeps the picture as the game's artists made it. Only how it's drawn and how it moves are new:

- any window size and aspect ratio, and a render resolution of its own;
- smooth motion at any refresh rate, between the game's own ticks;
- HDR on HDR displays, with a calibration screen;
- sun shadows in towns, dungeons and interiors, and ambient occlusion;
- lights that glow from their own shape, and rivers and lakes drawn as water;
- graphics presets, the first chosen for your graphics card when the game first starts.

A later stage adds what the PS2 couldn't do. It comes after 1.0.

It comes with a launcher, which:

- sets the game up from your disc;
- turns mods on and off;
- keeps the game up to date;
- starts the game.

**No game data comes with it.** You need your own copy of Dark Cloud. The launcher makes everything the game needs from it, on your own
computer.

## What you need

- **Your own Dark Cloud disc** (PS2, the PAL release: the launcher won't set up an NTSC disc), as a disc image (`.iso`) or a folder of
  its files.
- **Windows 10 or later, or Linux**, on a 64-bit x86 computer. macOS isn't supported.
- **A graphics card with Vulkan 1.3.** A GeForce GTX 1060 or its equal plays it well.
- **About 11 GB of free space** while the game is set up, and about 5.5 GB once it's done.

## Installing

1. Download the newest release from this repository's
   [Releases page](https://github.com/SirFancyBacon/noktus-nimbus/releases): the file ending `windows-x64.zip` or `linux-x64.zip`.
   - Releases marked **Pre-release** are nightly builds and test versions: newer, but less tested.
2. Unzip it into a folder of its own, somewhere you can write to: not Program Files. Everything the game keeps stays in that folder.
3. Start the launcher: `noktus-launcher.exe` on Windows, `noktus-launcher` on Linux.
4. In the launcher, choose your disc with **Disc image...** or **Disc folder...**, then press **Set up**. Setting up takes a few minutes.
5. Press **Play**.

After that, play from the launcher, or start the game directly with `Play.bat` (Windows) or `./play.sh` (Linux).

### Linux: the Flatpak

Each release also has a Flatpak, the file ending `x86_64.flatpak`. Install it with:

```bash
flatpak install --user noktus-<version>-x86_64.flatpak
```

Then start **Noktus Nimbus Launcher** from your applications menu. To update, install the next release's `.flatpak` the same way.

### Coming from Chronicle?

The launcher finds the saves of a Chronicle installed the usual way and offers to copy them. For a copy of Chronicle in a folder of its
own, use **Copy saves from Chronicle...** on the Play page and choose that folder. Chronicle's own saves are left as they are.

Controls, options, HDR, logs and known issues: [docs/PLAYING.md](docs/PLAYING.md).

## Where things are

Everything lives in the game's own folder:

| What | Where |
|---|---|
| The game's data, made from your disc | `data.zip` |
| Saves, settings and the game's log | `save/` |
| Mods | `datapacks/` |

Updates never touch these.

## Updates

- **When:** the launcher looks for a new version each time it opens. You can turn that off on its **Updates** page.
- **Installing:** a new version downloads and installs only when you press the button. Each download is checked against the SHA-256 that
  GitHub gives for it.
- **Your files:** updates leave your data, saves and mods alone.
- **The Flatpak** doesn't update itself: install the next release's `.flatpak`.
- **Channels:** choose **Stable releases** or **Nightly builds** on the Updates page. A nightly build follows Nightly until you choose,
  any other build follows Stable, and neither ever goes back to an older version.

## Mods

- **Included:** two packs come with the game:
  - **Quality of Life**, on by default: healing water restores the whole party, Repair Powder goes in a quick slot, and more;
  - **Enhanced Fishing**, off by default: Dark Cloud 2's fishing.
- **Installing:** put a mod's folder in `datapacks/`. The launcher's **Mods folder** button opens it.
- **Managing:** the launcher's **Mods** page turns each pack on or off and sets their order.

## Licence

Noktus Nimbus's own code is under the MIT licence ([LICENSE](LICENSE)). The third-party code it uses, and its terms, are listed in
[CREDITS.md](CREDITS.md). Dark Cloud belongs to Level-5 and Sony Interactive Entertainment. This project isn't connected with either, and
needs your own copy of the game.
