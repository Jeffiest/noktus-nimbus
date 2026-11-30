# Flatpak

The Linux release of the PC port (`docs/PC.md`) is a Flatpak,
`io.github.sirfancybacon.noktus-nimbus`. It holds `darkcloud` and Noktus's launcher, `noktus-launcher`, on the
freedesktop 26.08 runtime, whose SDL3 and Vulkan loader it uses. No game data is in it: the launcher sets it up from
your own PAL disc.

## Installing the bundle

CI (`.github/workflows/pc.yml`) uploads `noktus-nimbus.flatpak` with every
build. The runtime comes from Flathub:

```sh
flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
flatpak install --user noktus-nimbus.flatpak
flatpak run io.github.sirfancybacon.noktus-nimbus
```

It also appears in the desktop's application list as Noktus Nimbus.

## The first start

The game is set up once from the player's own disc by the launcher, which the
Flatpak lists as **Noktus Nimbus Launcher** beside the game. Started with no game
data, or data an older version set up, the game opens the launcher and exits
with status 3 when the launcher closes. The sandbox ends with the process it
started, so the game waits for the launcher, and the launcher's **Play** hides
the launcher and waits for the game, rather than either closing first.

The launcher looks for the disc in the drives the desktop mounts under
`/run/media` and `/media`: an inserted disc, or an image opened with the
desktop's disk image mounter. It reads them through the Flatpak's read-only
permission for those two places. Found on a first start, the setup starts from
it at once. Otherwise, in the launcher's Setup page, **Disc image...** takes a `.iso` of the disc (the
PAL release: an NTSC disc is refused, as NTSC lacks assets the game needs) and
**Disc folder...** a folder holding `DATA.DAT` and `DATA.HD2`. Inside the
Flatpak these are the desktop's file-chooser portal, so the launcher reads the
chosen file without any permission to your files. **Set up** copies the disc's
files, converts the textures, models and sound, and packs it all into `data.zip`
(**Pack into one file**, on by default); about two minutes on a fast desktop.
The data is about 5 GB, and packing needs as much again while it runs. Stopped
part way, the next setup carries on from the stages it finished. **Play** then
starts the game.

### From a shell

The launcher does the same without a window. It needs read access to the folder
holding the image, granted for that one command:

```sh
flatpak run --filesystem="$HOME/Games:ro" --command=noktus-launcher io.github.sirfancybacon.noktus-nimbus \
    --setup "$HOME/Games/Dark Cloud (PAL).iso"
```

`--folder` after the image leaves the data a folder rather than packing it.

## Where things live

Inside the sandbox `XDG_DATA_HOME` is `~/.var/app/io.github.sirfancybacon.noktus-nimbus/data`,
so:

| | |
|---|---|
| game data | `~/.var/app/io.github.sirfancybacon.noktus-nimbus/data/chronicle/data.zip` (or `data/`, unpacked) |
| saves, `config.json` | `~/.var/app/io.github.sirfancybacon.noktus-nimbus/data/chronicle/save` |

`config.json` is described in `docs/PC.md`. `flatpak uninstall --delete-data
io.github.sirfancybacon.noktus-nimbus` removes both. The usual options still apply:
`flatpak run io.github.sirfancybacon.noktus-nimbus --width 1920 --height 1080`.

## Controls

Keyboard, mouse and gamepads as in `docs/PC.md`, "Keyboard and mouse".

## Permissions

| finish-arg | why |
|---|---|
| `--socket=wayland` | the window, on Wayland |
| `--socket=fallback-x11` | the window on an X11 session; ignored when Wayland is there |
| `--share=ipc` | X11 shared memory, without which fallback-x11 is slow or broken |
| `--device=dri` | the GPU, for Vulkan |
| `--socket=pulseaudio` | sound, through PipeWire's or PulseAudio's PulseAudio socket |
| `--device=all` | gamepads: `/dev/input`, and `/dev/hidraw*` for those SDL reads through HIDAPI `--device=input` covers only `/dev/input` |

There is no network and no filesystem access. The disc reaches the game
through the file-chooser portal, which every Flatpak may call without a
`--talk-name`.

## Building

```sh
port/flatpak.sh
```

builds `noktus-nimbus.flatpak` in the repository root from the working tree, with
a copy in `release/flatpak/`, installing the runtime, the SDK and the llvm22 extension from Flathub when
they are missing. `INSTALL=1` also installs the bundle for this user;
`CLEAN=1` discards flatpak-builder's cache first. By hand, leaving out that copy, the same is:

```sh
flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
flatpak install --user flathub org.freedesktop.Platform//26.08 org.freedesktop.Sdk//26.08 \
    org.freedesktop.Sdk.Extension.llvm22//26.08
flatpak-builder --repo=repo build-dir port/flatpak/io.github.sirfancybacon.noktus-nimbus.yml
flatpak build-bundle repo noktus-nimbus.flatpak io.github.sirfancybacon.noktus-nimbus
```

(`flatpak-builder --install-deps-from=flathub ...` installs the three for
you.) Run from the repository root; `build-dir/`, `repo/`, `.flatpak-builder/`
and `noktus-nimbus.flatpak` are ignored by git. `flatpak-builder --user --install
build-dir port/flatpak/io.github.sirfancybacon.noktus-nimbus.yml` installs the build
directly instead of through a bundle.

The manifest (`port/flatpak/io.github.sirfancybacon.noktus-nimbus.yml`) builds only the
port; SDL3 and the Vulkan headers come from the SDK, and nlohmann/json's header
from its release archive, for the build alone:

- **The game**, with the renderer and launcher, Release, with clang 22 from the
  `org.freedesktop.Sdk.Extension.llvm22` extension (the SDK's own compiler is
  GCC, and the port is built with clang everywhere). Shaders are compiled with
  the SDK's glslang, which targets `vulkan1.4`. The SDK's default compiler flags are
  replaced: they add `_GLIBCXX_ASSERTIONS`, `-Werror=format-security` and
  `-g`, none of which the game is built with elsewhere.

The app module's source is the working tree (`type: dir`); CI swaps it for a
`git` source at the commit under test. The working tree includes
`tools/kazarov` as it is checked out, so after pulling, `git submodule update
--init tools/kazarov` first, or the build mixes the new code with the old
Kazarov. Vulkan validation layers are not shipped. The bundle carries no Vulkan
driver of its own: the runtime's Mesa (`org.freedesktop.Platform.GL.default`)
or the host's NVIDIA driver extension provides it.

### Dependencies

The build sandbox has no network, so everything Kazarov's CMake would
download for the port is one of the app module's sources instead, at the hash
Kazarov declares, which flatpak-builder fetches and checks before the sandbox
starts:

- each single file `_kz_port_vendor` takes (`dr_wav.h`, `stb_truetype.h`...),
  in `audio_decoders/` or `stb_truetype/`, the `KZ_PORT_VENDOR_DIRS` of
  `port/CMakeLists.txt`;
- each library a `FetchContent_Declare` names in the Kazarov module Chronicle
  includes (`cmake/KazarovPort.cmake`) or a module it includes (simdjson and
  fastgltf, for `KazarovGltf.cmake`), and in the repository's own
  `cmake/ChronicleFormats.cmake` (zstd), as an archive in
  `flatpak-deps/<name>`, which `port/CMakeLists.txt` hands FetchContent as
  `FETCHCONTENT_SOURCE_DIR_<NAME>`. nlohmann/json, declared with
  `FIND_PACKAGE_ARGS`, is a module of its own and is found installed.

Noktus's launcher and converter, built with the game, use the game's zstd and
the SDK's SDL3, and carry the rest in `third_party/`: they download nothing.

The module configures with `FETCHCONTENT_FULLY_DISCONNECTED`, so a library the
manifest leaves out stops the configure at once, naming it, instead of after
the download's retries. A Kazarov pin that adds a download or changes a hash
needs the manifest to follow: `python3 scripts/port/flatpak_sources.py`
compares the two, prints the entry to add for anything missing, and fails the
Linux CI job until they agree.
