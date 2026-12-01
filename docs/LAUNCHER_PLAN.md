# The launcher and the converter

The owner's go-ahead, 2026-11-25: "Start up the launcher, it should replace the Kazarov functionality that is used." The plan itself is the
owner's from 2026-11-08 (Chronicle's `roadmap/LAUNCHER.md`, and "Data decided" in [DECISIONS.md](DECISIONS.md)): one program beside the game
that sets it up, manages its mods, updates it and starts it, calling a converter of Noktus's own in place of `dcdata`. It's needed before 1.0.

## What it replaces

Surveyed 2026-11-25. Getting the game's data from the player's disc runs on Kazarov and on Chronicle's `dcdata` today:

| Stage | Today | Size |
|---|---|---|
| Reading the disc: ISO 9660, `DATA.HD2`'s index, `DATA.DAT` | `dcdata` (Chronicle C++) | small |
| Raw files at their folded paths, `data.hd2`, `normalized/` fixes, `languages.json` | `dcdata`, on Kazarov's Rust job runner | medium |
| Textures: one schema-3 JSON document per source, pictures baked to KTX2 (RGBA8 sRGB, zstd 19) | Kazarov's `textures.rs`, then `dcdata` | about 3,500 lines of Rust |
| Models: glTF bundles, `.game.json` sidecars, `models.json` | Kazarov's `models.rs`, `dcdata` merging | about 9,800 lines of Rust |
| Gameplay documents from the seed beside the game | Kazarov's `configs.rs` | small |
| Sound: banks as WAV and `bank.json`, sequences, each pack's `.sound.json`, volume tables | `dcdata` driving Kazarov's `audio.rs` | about 3,000 lines of Rust |
| `data.zip` (stored, ZIP64) | `dcdata pack`, by hand | small |
| The game's first-run screen: copies the disc, then starts `dcdata extract` with no progress | Chronicle's `platform/firstrun.cpp` | medium |

With them go the build pieces that exist only for them: the Rust toolchain, Corrosion, cxxbridge, FFmpeg and the cargo sources in Chronicle's
Flatpak, CI and Windows scripts.

Not this plan: the game's own use of Kazarov at run time (window, input, clock, paths, files, `vfs`, arenas, the overlay, the `sce` stubs). That's
the host layer, replaced after 1.0 by the plan in DECISIONS.

## Rules it follows

- **New code, in this repository.** Written from what the disc's formats are, which `dcdata`, Kazarov and Chronicle's readers show: read for
  understanding, never copied. No Chronicle code comes here.
- **The same output first.** The converter's first job is to make what the game reads today, file for file, so the game needs no change and
  every stage can be proven: its output is compared with `dcdata`'s on the same disc. Then that layout is written down as Noktus's own data
  format, versioned, and changes go through it.
- **Disc content stays the player's.** Comparisons run under `MoonSea/disc-derived/`, never in this repository.
- **One conversion, two front ends.** `noktus-convert` on the command line, and the launcher's window, both reporting the same progress.

## The launcher

SDL3 and Dear ImGui (MIT, vendored in `third_party/imgui`, drawn with SDL's own renderer, so it needs no Vulkan), the owner's choices.

- **Setup:** finds the game's data where the game looks for it, says whether it's there and current, picks a disc image or a drive, and converts
  with a progress bar through every stage, saying plainly what went wrong. It can convert again after an update.
- **Play:** starts the game beside it. **Folders:** opens the data, save and mod folders.
- **Mods:** turns datapacks on and off and orders them (`datapacks.json`), showing each pack's name, version and author (`modpack.json`).
- **Updates** from GitHub's releases, each download checked against its checksum: last, as it needs releases to exist. Not on Linux's Flatpak.
- In the Flatpak, two desktop entries: the launcher and the game.
- **The game's places, written again.** `launcher/places.cpp` finds the data, saves and datapacks by the game's rules (Chronicle's
  `app/identity.cpp` and the paths it configures), as new code that behaves the same. A change to the game's rules has to be made there too.
- **Closing the window stops a setup** without asking: what was copied off the disc stays, and the next setup carries on from it.
- **Setting up again** builds the new data beside the old, moves the old aside, the new in, and deletes the old only then; if the new can't
  go in, the old goes back. A `data.zip` beside the data's place stops a setup, since the game would read it before any folder.

## Slices

1. **The launcher's window** (built 2026-11-25). `noktus_launcher`: finds the data the way the game does, shows its state, plays the game, opens the folders,
   and lists and switches the datapacks. Setup runs today's `dcdata extract` as a separate program, so the launcher is useful from the start.
2. **The disc and the raw files.** `noktus-convert` reads the image and writes the raw tree, `data.hd2`, `normalized/` and `languages.json`,
   in parallel with real progress. Proven identical to `dcdata extract-raw`'s. The launcher calls it, and `dcdata` only for what's left.
   **Built 2026-11-25:** `noktus_convert` (`convert/`), with `noktus-convert raw` its command line. On the owner's PAL disc its tree is
   byte-identical to `dcdata extract-raw`'s (5,436 files, 3.4 s), and a whole setup through the launcher, the rest still `dcdata`'s, to
   `dcdata extract`'s (42,692 files). The NTSC fixes and the PAL prototype's floor plates are untested for want of those discs; since
   2026-11-29 an NTSC disc is refused before anything is copied (`kNtscSupported`), as only PAL is supported.
3. **Gameplay documents and sound.** Identical documents and WAVs.
   **Built 2026-11-28:** `noktus-convert gameplay` copies the game's own documents from `assets/gameplay` beside it (Chronicle ships
   `port/gameplay` there), and `noktus-convert sound` publishes the banks as WAV and `bank.json`, the sequences and the packs' lists. A whole
   setup through the launcher, only the textures and models still `dcdata`'s, against `dcdata extract`'s: 42,692 files in both, 42,234
   byte-identical, and 458 JSON documents equal in value. JSON is written by a different library, so its spacing and key order differ;
   the gameplay documents are copied as Chronicle keeps them, readable, where Kazarov's seed held them compacted.
4. **Textures.** Identical documents, and KTX2 that decodes to identical pixels.
   **Built 2026-11-28:** `noktus-convert textures` (`convert/textures`, `pictures`, `texture_names`, `ktx2`, `sha256`): it plans every name in a
   first pass and decodes each picture straight to its KTX2 in a second, with no staging folder; 46 s on 32 threads, where dcdata took 68.
   Against dcdata's on the owner's disc, every document is byte-identical, and every KTX2 too but for its header's writer, which names
   noktus-convert. zstd is Chronicle's 1.5.7 (`chronicle_zstd`) in Chronicle's build, and fetched at the same version for Noktus's own,
   whose first configure needs the network once. Until the models are Noktus's, the launcher runs `dcdata bake-models`, which merges only
   the models: Kazarov converts the textures with them and they're dropped, with the 24 memory card icon PNGs its model pass made, which
   only those models' glTF name and the game never reads.
5. **Models.** Identical `models.json` and sidecars, glTF the game rebuilds every source from byte for byte (Chronicle's
   `ModelGltf.EveryPublishedSourceRebuildsByteForByte`).
   **Built 2026-11-28:** `noktus-convert models` (`convert/models`, `model_*`, `gltf_builder`, `memory_card_icon`) publishes every model,
   its sidecars and `models.json`, naming materials by the texture stage's plan; 40 s on 16 threads, where `dcdata bake-models` took 104.
   The motions' English names come from Kazarov's table, copied under its MIT licence (`third_party/kazarov`) and built into the converter.
   Against dcdata's on the owner's disc: 18,040 model files in both; every `.gltf.bin` and `models.json` byte-identical; every glTF and
   `.game.json` equal in value but for the glTF's generator, which names noktus-convert, and 285 character bundles given other packs'
   motions, whose numbers are exactly f32 where Kazarov's are a last f64 digit off from reading them back. Chronicle's
   `EveryPublishedSourceRebuildsByteForByte` and `EveryMotionKeepsItsPosesInEveryAction` pass on it. The launcher no longer needs dcdata:
   a whole setup takes 90 s. The Windows Shift-JIS path is untested.
6. **Packing** `data.zip`, and a written data version the game checks, so stale data says so instead of failing.
   **Built 2026-11-28:** `noktus-convert pack` (`convert/archive`) writes the stored, deterministic ZIP the game reads, byte-identical to
   `dcdata pack`'s (the owner's 5.2 GB archive, and synthetic ZIP64 ones by offset and by count), in about 15 s where dcdata took 22. Every
   setup ends by writing `data_version.json` (`convert/data_version`: `kDataVersion`, 1 for this layout, dcdata's, which writes none), then,
   with "Pack into one file" (on by default; `--setup <disc> --folder` for none), packs the data beside its folder and puts `data.zip` in
   place of whatever data was there, folder or archive. A whole packed setup takes 104 s and needs as much room again while it packs. The
   launcher reads the version from either, and says when the data came from an older tool. A linked data folder stays a folder: the game
   looks for data.zip beside the link. The setup's resume marks now sit beside the unfinished folder, not in it, and a replacement stopped
   part way is put right at the next start. The game's own check of the version is slice 7's. Untested on Windows, where packing's writes
   ahead of the archive's end may cost NTFS a second write of the gaps.
7. **The game's side** (Chronicle): with no data, or stale data, the game says the launcher sets it up and opens it; the first-run screen goes.
   **Built 2026-11-28:** `convert::ReadDataVersion` reads the data's version from `data.zip` or the folder, for the launcher and the
   game alike; data without the document is dcdata's, layout 1 (`kUnmarkedDataVersion`), so it plays until the layout moves past it.
   Chronicle's `RequireCurrentData` (`port/src/platform/data_needed.cpp`) stops the game with status 3 when the data is missing or older:
   one line on stderr names the launcher's command, and with a window a system message box offers to open the launcher beside it (the
   game's own interface draws from the data it hasn't got). Its first-run screen and its extraction are gone. The launcher opens on Setup,
   with Play off, for data older than it reads. The message box is unseen on a real desktop here: the owner's to check.
   **Changed 2026-11-29 (the owner):** the game opens the launcher without asking, the message box only saying when the launcher is
   missing or won't start. While the game isn't set up, the launcher looks for the disc on a thread of its own (`launcher/disc_finder.cpp`
   over `convert::FindDiscs`): beside the game and one folder in, and in inserted or mounted discs (drive letters of the CD kind on
   Windows; `/run/media` and `/media` elsewhere), not the player's home folders. Only a disc `CheckSupported` takes counts. One found
   fills the disc in, and on a first start sets up from it at once; several are offered to choose from.
8. **Kazarov's build pieces leave Chronicle:** `dcdata`, Rust, Corrosion, FFmpeg, cargo sources. The Flatpak gets its two entries.
   **Built 2026-11-28:** Chronicle's build no longer adds `tools/dcdata`, which brought in Kazarov's Rust crate (Corrosion, cxx,
   cxxbridge), FFmpeg and the gameplay seed; the game, its tests and the launcher used none of them, and the disc's movies never played
   through FFmpeg. Only dcdata's header-only format code stays, which the game reads its data with. The Flatpak manifest lost its ffmpeg,
   rust and cxxbridge modules and cargo sources (the bundle is 5.2 MB), the release scripts, Windows scripts and CI ship
   `noktus-launcher` in dcdata's place, and the `run` flows set the data up with `noktus-launcher --setup <disc> --folder`. A fresh build
   with no Rust on the path passes every test. Lost with dcdata, to come back in `noktus-convert`: `export-png`, the KTX2-to-PNG export
   for modders (decided 2026-11-08). `noktus-convert` itself is built in the Linux and macOS trees but not packaged.
9. **Updates.** Decided by the owner, 2026-11-28: from this repository's GitHub releases (SirFancyBacon/noktus-nimbus); the launcher
   checks once each time it opens, with a setting to turn that off, shows what's new, and installs only when the player says so, each
   download checked against the SHA-256 GitHub gives for it. Not in the Flatpak, which Flatpak updates. A build without a release version
   (a developer's) doesn't check.
   **Built 2026-11-28:** `launcher/update` (the Updates page and `--check-update`, `--update`), `launcher/http` (WinHTTP on Windows,
   libcurl opened at run time elsewhere, so the launcher starts without it) and `launcher/unzip` (an inflater of its own). It reads the
   repository's last 30 releases, drafts aside, and offers the newest on the player's channel (slice 11) with this system's
   file: a ZIP whose name ends `windows-x64.zip` or `linux-x64.zip`, holding the release folder's files at its top. Downloaded beside the
   launcher, checked against GitHub's SHA-256, it swaps the release's files in one by one, each old one moved aside and put back if
   anything fails. A release says which files are its own in `release.json` (`noktus-launcher --write-release-manifest <folder> <version>
   <top>...`, which Chronicle's release scripts run with the items they copied): only files it or the old one lists are ever replaced or
   removed, a file of the player's where a release would put one stops the install, and a folder without the list, such as one a release
   was unzipped into beside other files, isn't updated at all. The player's data, data.zip, saves and datapacks are never in one. The
   launcher then starts again, and an install stopped part way is put back at the next start. A build's version is `-DNOKTUS_RELEASE_VERSION`; without one it doesn't look. Tested against a stand-in for GitHub (72 cases with slice 11:
   a full install, channels, pre-releases and drafts, wrong checksums, cut downloads, unsafe names, a swap that fails, an install killed part way)
   and once against GitHub itself. Not yet usable: the repository is private, and GitHub answers 404 to anyone else, which the launcher
   reports as "none are published yet, or the repository isn't public"; nothing builds the release ZIPs or sets the version yet; WinHTTP
   hasn't run.
10. **The look** (the owner, 2026-11-28: "our current one is pretty ugly"; "night sky" chosen): a header with "Dark Cloud" in the
   project's own title font over a deep blue-violet sky with a pale moon, body text in a real typeface, warm gold for the main buttons,
   and a first-run wizard that walks a player with no data through choosing the disc and setting up. The disc's own art can't be used:
   it stays on the player's machine.
   **Built 2026-11-28:** `launcher/look` sets the theme (night blues, gold for each page's main button), draws the header's sky, stars
   and crescent moon, and loads Source Sans 3 (`third_party/source-sans`, OFL, built in). The game's name is in Chronicle's title font
   when Chronicle ships it beside the game (`assets/fonts`), and in Source Sans otherwise: that font's capitals are fitted to the disc's
   painted lettering, so it stays out of this repository. A start with no data shows only the wizard's three steps (your disc, setting
   up, play); `NOKTUS_LAUNCHER_WIZARD=1` or `0` forces it for the window's test pictures.
   2026-11-29 (the owner): the release is named Noktus Nimbus, so the header says that, and the window is Noktus Nimbus Launcher.
11. **Channels** (the owner, 2026-11-28: "a stable, and nightly branch for the launcher"). **Built 2026-11-28:** the Updates page has
   Stable releases or Nightly builds, saved in `launcher.json` as `update_channel`. Stable follows the releases GitHub doesn't mark as
   pre-releases; Nightly follows those and the pre-releases. Whoever publishes a release decides which players get it with GitHub's
   pre-release box: a release candidate meant for everyone goes out as a full release, a beta or a nightly as a pre-release. Until a
   player picks, a nightly build (its version names `nightly`) follows Nightly and any other build Stable. Neither channel ever offers an
   older version than the one running, which might not read what the newer one wrote: a nightly player who picks Stable keeps the
   nightly until a stable release is newer, and the page says so. GitHub lists the newest releases first, so where the 30 it gives are
   all nightlies, Stable asks for `releases/latest` (the newest full release) on its own. The console takes
   `--check-update` or `--update` with `--channel stable|nightly`, else the build's own.
   **The versions the release pipeline is to give** (planned, not built), so that semantic versioning's order is the order they were
   made: a stable release `X.Y.Z`; a release candidate or beta `X.Y.Z-rc.N`; a nightly built after tag `T` is `X.Y.(Z+1)-nightly.YYYYMMDD`
   when `T` is the full release `X.Y.Z`, and `T.nightly.YYYYMMDD` when `T` is a pre-release (`1.0.0-rc.1.nightly.20261201`), so each
   sorts after the tag it was built after and before the next. One nightly a day at most, from `main`, only on days it changed; the
   oldest nightlies are deleted beyond the last 14, so the list stays short.

12. **export-png** (decided 2026-11-08, lost with dcdata at slice 8). **Built 2026-11-28:** `noktus-convert export-png <data folder or
   data.zip> <new folder>` writes every KTX2 under `textures/` as a PNG of the same texels (stb_image_write), every texture document with
   its levels named as those PNGs, and copies the rest of `textures/`, the models' glTF bundles, their sidecars and `models.json`, so a
   model's images open. It reads a data.zip in place (`StoredArchive`, the archive's listing, read on every thread at once), checks each
   level a document names is a picture the data has, refuses names that would land outside its folder or collide, and builds in
   `<folder>.part`, moved into place once whole. On the owner's disc it matched dcdata's export byte for byte, all 33,742 files, from the
   folder and from data.zip, in about 7 to 10 s. Since releases ship the launcher and not `noktus-convert`, the launcher's Mods page
   runs it ("For mod makers", Export textures), and export-model beside it (Export models, 2026-12-01: each model a `.glb` for Blender,
   docs/MODEL_FRAMEWORK.md, "Exported for modders"), each into a new folder of its own in the one picked. The owner (2026-12-01) means to
   move both into a modding toolkit later.

Each slice is reviewed, and each converter slice is proven against `dcdata`'s output on the owner's disc before the launcher relies on it.
