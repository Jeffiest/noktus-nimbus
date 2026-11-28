# Building

For developers. Players install a release: see the [README](../README.md).

## Where the game is built

Noktus Nimbus has no game of its own yet. The game is built from the `noktus` branch of
[SirFancyBacon/Chronicle](https://github.com/SirFancyBacon/Chronicle), which includes:

- this repository at `tools/noktus`, at the commit the branch pins;
- Kazarov at `tools/kazarov`.

Chronicle's `.gitmodules` names this repository by its SSH address, so cloning needs a GitHub account with an SSH key:

```bash
git clone --branch noktus --recurse-submodules git@github.com:SirFancyBacon/Chronicle.git
cd Chronicle
```

After a pull or a branch switch, bring both submodules to the branch's pins:

```bash
git submodule update --init tools/kazarov tools/noktus
```

## Building the game

Chronicle's README and `docs/` cover the toolchains and the build scripts:

| System | Build | Guide |
|---|---|---|
| Linux | `./build.sh linux-x64-release` | Chronicle's README |
| Linux, as a Flatpak | `port/flatpak.sh`, which builds from the working tree and writes `chronicle.flatpak` | `docs/FLATPAK.md` |
| Windows | `build.bat windows-x64-release` | `docs/WINDOWS.md` |

Each build also makes the launcher, `noktus-launcher`, beside `darkcloud`.

## Making a release folder

A release folder holds what a player unzips:

- the game and the launcher;
- their libraries (SDL3 on Linux);
- the translations, button symbols and the game's own assets;
- an empty `data/`.

It never holds anything from a disc. Make one from a build:

```bash
tools/release.sh <build folder> <release folder> [version]                                  # Linux
./tools/windows/release.ps1 -Build <build folder> -Folder <release folder> [-Version <version>]   # Windows
```

With a version, the folder gets `release.json`, the list of the release's own files. The launcher's updates go by that list. Without one,
the folder never updates.

- **Linux:** the game and the launcher look for SDL3 in their own folder (a run path of `$ORIGIN`), so either starts on its own.
- **The build's version:** set with `-DNOKTUS_RELEASE_VERSION=<version>` when configuring. It must match the version the folder is made
  with. A build without one is a developer's build, which never looks for updates.
- **Versions:** they follow [LAUNCHER_PLAN.md](LAUNCHER_PLAN.md), slice 11:
  - a stable release: `X.Y.Z`;
  - a beta or release candidate: `X.Y.Z-rc.N`;
  - a nightly built after the full release `X.Y.Z`: `X.Y.(Z+1)-nightly.YYYYMMDD`;
  - a nightly built after a pre-release tag `T`: `T.nightly.YYYYMMDD`.

## Building Noktus on its own

This repository also builds without the game: the renderer's libraries and tests, `noktus-convert` and `noktus-launcher`. It's a CMake
project with Ninja and clang, and needs the Vulkan headers and loader, `glslangValidator` and SDL3 3.4:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++
cmake --build build
```

The first configure downloads zstd 1.5.7, so it needs the network once.

`noktus-convert` sets up the game's data on the command line, stage by stage, as the launcher does. `noktus-convert export-png` writes the
textures back as PNG for modding. Its usage line lists both.

## Where to read next

- [STATUS.md](STATUS.md): where things stand.
- [DECISIONS.md](DECISIONS.md): what has been decided.
- [ARCHITECTURE.md](ARCHITECTURE.md): how it works.
- [BUILD_ORDER.md](BUILD_ORDER.md): Stage 1, step by step.
- [LAUNCHER_PLAN.md](LAUNCHER_PLAN.md): the launcher and the converter.
