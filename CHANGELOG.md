# Changelog

What changes for players, release by release. Nightlies list what's under Unreleased so far.

A change players will notice gets a line under Unreleased, in the group it fits (Added, Changed, Fixed), when it's committed. Before a
release, `tools/release/changelog.py release CHANGELOG.md <version> --date <YYYY-MM-DD>` turns Unreleased into that release's section
(docs/BUILDING.md, "Releases").

## Unreleased

### Added

- Surface Detail (Options, Quality, on by default): towns, interiors and dungeons catch the light with bumps and creases worked out from
  the game's own textures, and their crevices take less of the ambient light. It shows once the game data is set up again with this version.
  Mods can replace any surface's maps, at any detail.
- Ambient Occlusion (Options, Quality) now shades characters, monsters and townspeople from their own shape too: under a hat's brim,
  a scarf or a poncho, in folds and creases, where before only the world around them darkened them. It shows once the game data is set
  up again with this version.
- Mods can replace the game's models: export a model, change it in Blender (its shape, materials and pictures, a hat on a character's
  head) and put it in a mod at the same path. The game moves it with its own animations; a model it can't use is left out, with the
  reason in the log. It works once the game data is set up again with this version. Cloth (Toan's poncho and turban) can be reshaped
  and repainted too, keeping its grid of points, and still moves as cloth.
- Mods can replace the game's textures, at the game's size or with up to 8 times the detail. Options, Display, Pack Textures shows them
  at the game's size instead, for less GPU memory, from the next area you enter.
- For modders: the launcher's Mods page can export each model as a `.glb` file of its own for Blender (For mod makers, Export models),
  its textures inside, with a small file beside it of its actions' frames and what the game does with each frame. Converted models' materials say how the game draws
  them (cut-out, one-sided, self-lit and glowing parts), and their shape keys are one a pose rather than one a vertex.
- Mods can add weapons: each from a document naming a vanilla weapon of the same character as its base (its model, motions and
  icon for now), with its own name and description, stats, holes, elements, abilities (by name: drain, steal, critical...) and
  what it builds up from and into. It has its base's special behaviours (Steve's talk, the Lamb's Sword's last stand, a gun's
  firing...) unless it gives its own; these stay with the weapon, while abilities move to others through synthesis spheres. A save keeps a
  mod's weapon as its base for the game itself, and it comes back as itself when the mod is on; without the mod it plays as its base.
- Mods' weapons can have models of their own, made from the base weapon's exported model: in hand and in the weapon menu, with
  the hit line and swing trail following the new blade's length. Attachments can have their own model in chests.
- Mods' items, weapons and attachments can have icons of their own: a PNG or KTX2 picture in the mod, up to eight times the
  game's detail, in every menu and the dungeon's HUD.
- Mods can add attachments: each from a document naming a vanilla attachment as its base (its icon and kind for now), with its
  own name, stats, elements, monster bonuses, abilities, and a stat it rolls a bonus into as the stat attachments do. They come
  from dungeon chests, fishing prizes and quests, and a save keeps them as their base for the game itself.
- Quest documents can give attachments.
- Mods can add to the weapons' build-up chart without undoing each other: each mod adds, changes or removes single links (this weapon
  builds up into that one, needing these stats), so mods whose weapons build from or into the same weapon all keep theirs. A weapon may
  have any number of targets, and the build-up list scrolls past five. A link that would let a weapon build back into itself is left out,
  with the reason in the log.
- The launcher finds your Dark Cloud disc by itself: a disc in the drive, a disc image you've mounted, or an `.iso` in the game's folder.
  On a first start it sets the game up from it straight away.

### Changed

- Cloth is Enhanced by default: Toan's poncho and turban no longer pass through his arms and body. Your settings switch to it once with this
  version; choose Original again in Options, Display, Cloth and it stays.
- Faster drawing: the game's models now live in the graphics card's own memory, with or without resizable BAR (Smart Access Memory), up to
  a quarter less GPU time a frame.
- Models are drawn from their converted glTF, welded into fewer vertices, and characters are posed on the GPU: up to a sixth less GPU time
  a frame in towns and fights. Lighting on models is a touch smoother, from their normals made exact.
- Starting the game before it's set up opens the launcher, rather than asking first.
- The game data is set up again once after this update: the launcher asks for it on the next start. Converted models are now laid
  out as the game draws them, which modders' tools read as ordinary glTF, skinned meshes in their model's space. The game then reads
  its models only in their converted form, and the data takes about half a gigabyte less. A mod's models in the disc's own formats,
  replacing the game's or adding new ones, are no longer read (the log says so); mods bring models as glTF.

### Fixed

- On a Wayland desktop (SteamOS's Desktop Mode, for example), the Linux download's launcher opens through
  XWayland, where it works; on a scaled Wayland desktop it was drawn in a corner and couldn't be clicked. The Flatpak's still
  needs starting from a terminal there (docs/PLAYING.md).
- For modders: converted models open in Blender with their bones in the game's bind pose (they were placed wrongly, issue #6). Data set
  up before this keeps the old skins until the next data update sets it up again.
- In the Flatpak, the launcher's Play no longer ends the game it has just started as the launcher closes.

## 1.0.0-rc.3 (2026-11-29)

### Added

- The Journal has a Bestiary: each monster you've seen, with its HP, defence, ABS, gilda, what weapon stat it's weak to,
  the floors it lives on, how much each element and party member hurts it, and, once you've defeated one, what it can be
  robbed of and its rare drop.
- Mod makers can change which monsters each dungeon floor holds, front and back: `gameplay/enemies/floors.json`.
- Quest documents can set the game's flags, numbers and map flags, and have an NPC say one of their own lines.
- A weapons document that moves a weapon's holes or gives it more than three build-up targets has that weapon set back and reported,
  as saved attachments and the build-up screen depend on them.
- The Journal has a Fish page: each fish you've caught, with your largest and smallest, your best and total fishing
  points, where it bites and how often at each time of day, and the baits it likes best.
- The title screen shows the game's version under the copyright lines, and the game's log starts with it.
- The launcher offers to copy your saves from Chronicle, from where Chronicle keeps them or from a folder you choose.
- A game started from the launcher writes its log to `chronicle.log` in the save folder; the run before is kept as
  `chronicle.previous.log`. The Play page's button opens that folder.
- Mod makers can export the game's textures as PNG: Mods page, For mod makers.
- Every release comes with a Flatpak, `noktus-<version>-x86_64.flatpak`.
- A player guide, [docs/PLAYING.md](https://github.com/SirFancyBacon/noktus-nimbus/blob/main/docs/PLAYING.md): controls, options, HDR and logs.

### Changed

- The release is called Noktus Nimbus, and its Flatpak is now `io.github.sirfancybacon.noktus-nimbus`.
- The Quality of Life pack is on by default. Enhanced Fishing stays off.
- Volume at 100% is now 80% of the sound's full level, which was too loud.
- With V-Sync on, Frame Limit's default reads Refresh Rate, since frames wait for the display.
- About fifty fixes to the German, French, Spanish and Italian text, checked against the English and the disc's own words.
- The launcher won't set up an NTSC disc: only the PAL release is supported, as NTSC lacks some of the assets the game needs.

### Fixed

- The Genie's worshippers' claws flickered for a frame in the opening with Smooth Motion on.
- In towns, the modern shadows turned back into the game's own while paused, in the menu, as a door opened or as the time of day changed.
- In a wide window, the sides of the opening's Atla explanation and its pictures of the ruined village were black or showed stars past
  the picture.
- Cloth on a distant character didn't fade into the fog.
- The debug floor select crashed on a floor that brings out a character who hasn't joined yet, and that character's weapon warning beeped
  without stopping.
- The floor select showed no limit, or the wrong one, on nine floors that always call one character: Shipwreck 5 and 12, Moon Sea 4 and
  11, and the Gallery of Time's 300 to 356 Years Ago.

## 1.0.0-rc.1 (2026-11-29)

The first release candidate. Needs your own copy of Dark Cloud (PAL), as an ISO or the disc.
