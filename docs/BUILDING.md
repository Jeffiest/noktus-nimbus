# Building

For developers. Players install a release: see the [README](../README.md).

## Getting the source

The game, the renderer, the converter and the launcher are all in this repository. The game's code is in `port/` (its own copy of the
game, forked from Chronicle's matching decompilation, which stays in the Chronicle repository), the renderer in `src/`, the converter in
`convert/` and the launcher in `launcher/`. Kazarov is a submodule at `tools/kazarov`:

```bash
git clone --recurse-submodules https://github.com/SirFancyBacon/noktus-nimbus.git
cd noktus-nimbus
```

After a pull or a branch switch, bring Kazarov to the branch's pin:

```bash
git submodule update --init tools/kazarov
```

## Building the game

| System | Build | Guide |
|---|---|---|
| Linux | `./build.sh linux-x64-release` | [PC.md](PC.md) |
| Linux, as a Flatpak | `port/flatpak.sh`, which builds from the working tree and writes `noktus-nimbus.flatpak` | [FLATPAK.md](FLATPAK.md) |
| Windows | `build.bat windows-x64-release` | [WINDOWS.md](WINDOWS.md) |

Each build also makes the launcher, `noktus-launcher`, beside `darkcloud`. With CMake directly, the top-level `CMakeLists.txt` builds
everything; `-DNOKTUS_GAME=OFF` leaves the game out (below).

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

## Releases

The `Release` workflow (`.github/workflows/release.yml`) builds and publishes releases on this repository's Releases page.

- **What it builds:** this repository's `main` branch, or a branch or commit given when run by hand.
- **Each night:** a nightly, published as a pre-release, if the branch has changed since the last one. The oldest nightlies beyond 14 are
  deleted.
- **By hand** (Actions, Release, Run workflow):
  - with no version, a nightly now;
  - with a version (`1.0.0`, `1.0.0-rc.1`), a release of it, made as a **draft**.

  Check a draft's notes on the Releases page, then publish it. Its pre-release box decides who gets it: the launcher's Stable channel
  follows only releases not marked as pre-releases. Until the first full release, a release candidate (`1.0.0-rc.2`) is made as a full
  release, for Stable; after it, a version with `-rc.N` or another pre-release part is made a pre-release.
- **Notes:** from [CHANGELOG.md](../CHANGELOG.md), as the commit built has it. A nightly's list what's under Unreleased; a release's
  are its own section. Before running a release, give it that section and commit it:

      tools/release/changelog.py release CHANGELOG.md 1.0.0-rc.2 --date 2026-11-30

  Without its own section, a release's draft lists Unreleased. `changelog.py --test` runs its cases.
- **Which version:** `tools/release/plan.py` works out each version (`plan.py --test` runs its cases).

The Linux build runs in an Ubuntu 22.04 container (`tools/linux-release/`):

- **Toolchain:** clang 22 with libc++ linked in, and SDL3, glslang and the Vulkan headers built from source.
- **Where it runs:** Ubuntu 22.04 and later, Linux Mint 21 and later, and Debian 12 and later.
- **The check:** each release is checked to need glibc 2.35 at most and no C++ library from the system.
- **Locally:** `tools/linux-release/build.sh <version>` makes the same ZIP on any Linux machine with Podman or Docker.

The Windows build runs on GitHub's Windows runner with `tools/windows`.

## Building without the game

`-DNOKTUS_GAME=OFF` builds the renderer's libraries and their own tests (which need a GPU and a window), `noktus-convert` and
`noktus-launcher`, without the game. It needs Ninja, clang, the Vulkan headers and loader, `glslangValidator` and SDL3 3.4, and not Kazarov:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++ -DNOKTUS_GAME=OFF
cmake --build build
```

A build with the game leaves the renderer's own tests out unless `-DNOKTUS_TESTS=ON`. A build folder made before Chronicle joined
(2026-11-29) builds the game when it's configured again, with the compiler it has cached: pass `-DNOKTUS_GAME=OFF`, or start a new
folder.

The first configure downloads zstd 1.5.7, so it needs the network once.

`noktus-convert` sets up the game's data on the command line, stage by stage, as the launcher does. `noktus-convert export-png` writes the
textures back as PNG for modding, and `noktus-convert export-model` each model as a `.glb` for Blender (docs/MODEL_FRAMEWORK.md, "Exported
for modders"). Its usage line lists them all.

## Where to read next

- [STATUS.md](STATUS.md): where things stand.
- [DECISIONS.md](DECISIONS.md): what has been decided.
- [ARCHITECTURE.md](ARCHITECTURE.md): how it works.
- [BUILD_ORDER.md](BUILD_ORDER.md): Stage 1, step by step.
- [LAUNCHER_PLAN.md](LAUNCHER_PLAN.md): the launcher and the converter.
