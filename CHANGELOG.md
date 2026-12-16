# Changelog

What changes for players, release by release. Nightlies list what's under Unreleased so far.

A change players will notice gets a line under Unreleased, in the group it fits (Added, Changed, Fixed), when it's committed. Before a
release, `tools/release/changelog.py release CHANGELOG.md <version> --date <YYYY-MM-DD>` turns Unreleased into that release's section
(docs/BUILDING.md, "Releases").

## Unreleased

### Added

- Mods: a quest can show a pack's own UI scene in a conversation (a notice board, a menu), drawn in the game's own look, chosen with
  the pad or the mouse; its buttons and lists can move quests on, set flags, play sounds and open other scenes, and a UI theme of the
  pack's own can restyle its scenes. A pack's scene can also sit over play in towns and dungeons as part of the HUD (a quest tracker,
  a counter), showing live values such as a quest's progress, the money or an item's count, or be a page of the Journal of its
  own. A scene can show the pack's own pictures (PNG or KTX2). docs/UI_FRAMEWORK.md, "Scenes from packs".
- The Georama menu's Journal takes the mouse, as the battle menu's does: click a category, a topic or a page, turn the Bestiary's and
  the Fish page's pages with their arrows, and go back with the right button. The mouse wheel moves through the Journal's categories.

### Changed

- Rivers and lakes no longer show the old water texture's tiles and seams on their surface: they keep its colour, with the new water's own
  waves and reflections. Waterfalls keep it as before.
- The load and save screens' single-digit file numbers sit centred in their tab, rather than leaving a gap after "FILE".
- The Generated Vegetation pack is now High Detail Meshes, as it will hold more than plants, and Options, Display, Vegetation is now
  High Detail Meshes, On or Off. Your choices carry over.
- Mods: a pack list naming `generated_vegetation` reads as naming `high_detail_meshes`, in its place.
- High Detail Meshes in Wise Owl Forest is lighter on the GPU: the canopy overhead, the ivy on the trunks and the moss garlands are built
  from fewer, larger painted leaf clusters, and leaves are lit once where they overlap rather than once a leaf, for about half the frame's
  GPU time there (looking the same). The ivy's leaves sit a little flatter on the bark than before.
- High Detail Meshes reaches the title screen's demo, which showed the game's flat plants: Wise Owl Forest's ferns, canopy and vines,
  and the tree house's ferns and canopy, are the new ones there too, and so are the forest's last floor's. The tree house's canopy and
  ferns keep its own colours, greyer overhead and a brighter green below.
- High Detail Meshes: Matataki's trees have whole crowns of real leaves, shaped as the game's, and ferns at their feet, and the single
  trees it drew as flat pictures (seen from Georama) are whole trees with trunks.
- High Detail Meshes: the Treant's grove has the new plants, green while it lives and withered, dry and brown before.
- High Detail Meshes: Matataki's rope handrails are real ropes, sagging between their posts, rather than flat pictures.
- High Detail Meshes: the iron chains hanging at the Dark Genie's castle, in the story and in the title screen's demo, are chains of
  real links rather than flat pictures.
- High Detail Meshes: Norune's fences round its houses are split-rail fences of rough round logs, lashed with rope at their posts,
  rather than flat boards, and so are the fences it drew as flat pictures, along the windmill's hill and round the mayor's grounds.
- High Detail Meshes: Norune's and Matataki's tree trunks are round, Matataki's branches too, rather than a few flat sides, in a bark of
  our own with deep winding furrows, laid at its real size, the branches inside their crowns in the same bark (Matataki's distant single
  trees' trunks too), and moss climbing their feet as the originals' do, a carpet of cushions with the bark showing through.
- High Detail Meshes: Norune's and Matataki's trees' leaves (the tree house's distant trees too) are a little brighter, and Wise Owl Forest's
  hanging moss a little darker, nearer the original's.
- High Detail Meshes: Wise Owl Forest's great trees have bark painted anew at four times the detail, deep-fissured, with its bands and
  strips of moss where the original's are, and the planks, log ends and bark beside it too.
- High Detail Meshes: moss grows over the tops of Matataki's signs, their boards and lettering as the original's.
- High Detail Meshes: Queens' and Muska Lacka's palm trunks are round, rather than a few flat sides, in a photographed palm's bark, ringed
  where their old leaves were; their harbour and desert scenes' too.
- High Detail Meshes reaches Muska Lacka's desert scene's palms.
- High Detail Meshes: the palms' crowns are broad drooping umbrellas as the originals are, rather than small thin stars.
- Ground grass grows in the story's grassy places outside the towns too: round the tree house, in the Treant's grove, on the hillside road,
  in the temple's courtyard and by Muska Lacka's desert oasis.
- High Detail Meshes: lichen grows over the painted growth at the feet of the Demon Shaft's walls and pillars.
- High Detail Meshes: plants out of view aren't drawn (their shadows still fall), about a tenth less GPU time in Wise Owl Forest.
- High Detail Meshes: the yellow moss over Matataki's eaves and down its walls is a carpet of moss, not round leafy bushes sitting on the
  roofs.
- High Detail Meshes: ivy leaves (Wise Owl Forest's trunks, Matataki's eaves) all grow from their vines, none with its stalk in the air.
- High Detail Meshes: Matataki's ivy and creepers hang from its eaves, fences, houses and wells as strands of real leaves rather than flat
  cards.
- High Detail Meshes: Matataki's tufts of yellow grass on its roofs, rocks and ledges are real tufts of blades rather than flat cards.
- High Detail Meshes reaches the opening's Norune, Queens' harbour scenes, Muska Lacka's desert scene (its agaves) and the ending's hillside
  road, which still showed the game's flat plants.
- High Detail Meshes reaches Wise Owl Forest's story scenes and its boss's clearing, which still showed the forest's flat plants.
- High Detail Meshes: Wise Owl Forest's great trees' trunks and branches are smoothly rounded rather than a few flat sides, in a bark of
  our own laid at its real size, with the original's moss as a layer of its own round their feet and along their branches.
- High Detail Meshes: Wise Owl Forest's rock piles are made of finer, rugged boulders that keep the original's faces, in a newly painted
  mossy stone, each where the game's rock was; the boss floor's and its clearing's piles too.
- For modders: a pack's `copies.json` has one file of the pack also stand at other paths (the same picture in other areas' folders), so a
  pack holds a replaced picture once.

### Fixed

- With the mouse on the save and load lists, the save under the pointer is the one chosen, wherever the list has scrolled, rather than one
  further down the list.
- Mods: a quest document's page followed by `"back"` now shows, over the page it goes back to; it was dropped as the conversation went
  back.
- High Detail Meshes: Muska Lacka's palms that stand close together are each a palm on its own trunk, rather than two or three taken as
  one wide crown.
- The question whether to throw away an item dropped with the mouse is in your language, in a window wide enough for it.
- The title's flying light no longer leaves a last spark of random brightness behind it.
- An event's colour over the picture in a dungeon reaches the bottom of the screen, rather than leaving a strip there untinted.
- High Detail Meshes: Wise Owl Forest's ivy no longer sinks into the trunks it climbs.
- The lamps on Gaffer's wagons in Norune no longer show their flames through the canvas when seen from behind.
- Towns no longer pop parts of themselves in as you walk and turn: the whole town is always drawn, Matataki's far side and Queens'
  other districts included.
- Seen from below, the flames in Norune's sconces and on the pillars at its cave's entrance no longer show through the front of what
  holds them.
- The Generated Vegetation pack, now High Detail Meshes, is turned on for players who had saved their packs in the launcher's Mods
  page, once, as it is for everyone else: the setting for it did nothing without it. If you turned it off there in rc.5, it comes
  back on: turn it off again in the Mods page, or set Options, Display, High Detail Meshes to Off. Without the pack, that row now
  says Pack Off. A pack the game newly ships turned on is now turned on the same way, below your own packs, and one you then turn off
  in the Mods page stays off.
- Windows: the game started from the launcher opens in front, taking the keyboard and controllers, rather than behind until clicked.
- Opening the menu with too many weapons, after leaving it last on the active items, no longer starts with the cursor off their slots: it
  starts on the weapons' board.

## 1.0.0-rc.5 (2026-12-09)

### Added

- A Generated Vegetation pack: Norune's trees get crowns of real leaves on branches grown from the trees' own trunks, its shrubs cones
  of real leaves, Matataki's bushes and hedges domes of real leaves, Queens' and Muska Lacka's palms crowns of feathered fronds on
  their trunks, Muska Lacka's spiky plants rosettes of stiff blades, and Wise Owl Forest's grass tufts, ferns, broad-leaved plants,
  bushes, moss garlands, vines, ivy and the canopy overhead real leaves too, in place of the game's flat cutouts, lit as leaves
  (shading each other deep in a crown, glowing with the sun behind them through their thin blades but not their stalks and twigs,
  catching the light's highlights), swaying in the wind's gusts with the grass, their large leaves leaf by leaf, the forest's vines,
  moss, ivy and canopy each leaf of itself, their stems still, and casting their shadows. On by default (if you've chosen packs in the
  launcher's Mods page before, turn it on there); Options, Display, Vegetation switches back to the game's own plants.
- The launcher's Mods page says what's wrong with the packs switched on, as you switch and order them: a pack that needs
  one that isn't on, or can't run with one that is, isn't loaded, and one that should come after another, or was made for
  a later version of the game, is pointed out. The game does and says the same as it starts.
- The launcher's Mods page shows what the game found in the packs the last time it started: what couldn't be used, packs
  it didn't load, and where two packs change the same thing (the later one wins).
- Mods can change animations: export a character, change its actions in Blender (a walk, an idle, a swing) and put the file in a mod
  as for models; the game plays the changed actions and keeps the rest as they were. Only bones' turns, moves and scales for now.
- Mods can change every character's attacks: which frames of an action hit, the reach of each hit, its damage and knockback, when
  Xiao's, Ruby's and Goro's shots leave, and the sounds, weapon trails, lunges, camera shakes and weapon wear its timing brings, in a
  document of each action's events (docs/COMBAT_ACTIONS.md), and each character's body as a target (how tall, how wide). The game's own
  plays exactly as before.
- Mods can change monsters' attacks and where they can be hit: each sphere's place, size, frames, damage and kind, their guard frames,
  and how much of each character's damage they take, species by species; `darkcloud --export-monster-combat` writes the game's own to
  start from.
- Mods can give characters' and monsters' attacks, and monsters' bodies, capsules as well as spheres: a hit along a blade or a limb,
  between two of its model's points.
- Real grass on the towns' fields: thin blades round you, a field of it out to the horizon, swaying in gusts that sweep across it and
  parting where you, the villagers and monsters walk and where a sword swings through it (none in Georama for now), a soft sheen where
  the light catches it. Dirt, paths and stone stay bare. Display: Grass and
  Grass Distance, set by the Quality presets (off on Low). Mods can set how tall it grows in each town (docs/GRASS.md).
- Roads placed in Georama lie on the ground with the grass on, as a layer of earth: no longer a flat piece hovering over it, they follow
  the ground's rises and dips, their banks have a shadowed foot and a lit lip, their ruts and stones lie lower, and their ragged cut
  edges fade into the grass ground; the grass thins and leans over every verge. Set the data up again in the launcher to get it.
- Enhanced cloth blows in each place's own wind: the towns' as before, Queens and Muska Lacka windier and Matataki calmer, a
  light, steady breeze in Wise Owl Forest, where cloth hung still; none on the moon. Under a roof, or in the lee of a house, a
  wall or a cliff, it barely stirs. Original cloth is as it was. Mods can set each place's wind (docs/WIND.md).
- Mods: a pack model's material can be marked foliage (`"extras": {"foliage": true}`), lit as a plant's leaves: the sky's and the sun's
  light wrap round them and come through from behind, and they don't shade themselves black.
- Dead Zone Size (Options, Input): how far a stick tilts before your character moves or the camera turns.
- Locked on, Toan, Goro and Ungaga lean up or down toward a monster standing higher or lower, and their swings follow it.
- FSR (Display, Anti-Aliasing): AMD's FSR 3.1 anti-aliasing over frames, on any recent graphics card, as smooth and steady as TAA and
  much sharper (faces, eyes, textures, grass), for about a millisecond more a frame.

### Changed

- Wise Owl Forest's ground: where its grass meets the dirt of its paths, the two meet along a ragged line instead of a straight one
  along the floor's tiles.
- Options, Display: Cloth is now Physics (it covers how cloth moves in the wind too), and Vegetation's choices are Original and Enhanced.
- For modders: in a mod model's leaf material (`extras.foliage`), the blue of its occlusion-roughness-metal picture is now the leaf's
  thickness, how little light passes through it (0 thin, 1 none), in place of its metal, which leaves were never drawn with.
- Enhanced cloth sways in the same gusts as the grass: a gust sweeping across a field lifts the laundry and the cloaks it passes as it
  bends the grass, and a lull stills them together, in place of the gusts flickering on their own.
- Textures seen from afar shimmer less: the game's textures get mip levels, kept up as they animate. Leaves, grass and fences keep
  their shape at a distance instead of thinning away, in their shadows too.
- Toan's sword hits along its blade, from the hilt to the tip, where it hit only at the tip before: a swing hits monsters the
  blade passes through close in, and still reaches as far as it did.
- The sticks' dead zone is smaller by default (15% of the stick's travel, where the game's own was about 29%): your character starts
  walking and the camera turns with a lighter touch. Dead Zone Size in Options, Input sets it.
- Mods: a gameplay document's warnings now name the pack file they came from, Georama's and the fishing tables' unread fields are
  reported too, and a document made for a later version of the game says so.
- Mods: a patch can add to and take from a dungeon's monster lists, box lists and clown offers instead of replacing them, so packs
  that add to the same list all keep theirs; box lists can be changed floor by floor (docs/DOCUMENTS.md).
- Mods: documents name dungeons and towns by ID (`vanilla:shipwreck`, `vanilla:norune`) and item table rows by item ID
  (`vanilla:repair_powder`), as they name items and monsters; numbers and bare names still read.
- Mods: where two packs change the same thing, the game says so, the later still winning: a file both hold, an item's field
  their patches set otherwise, a list one replaces after the other changed it, a build-up link. It's all written to
  `mod_report.json` in the save folder as the game starts (docs/DOCUMENTS.md, "What is reported").
- Mods: JSON Schemas for every document a pack can hold, and a validator for what a schema can't check, in
  `tools/datapacks` (by Jeffiest): an editor completes and checks a pack's files as they're typed.
- Mods: a pack's `modpack.json` (version 2) gives its ID, the mod API and game versions it was made for, its dependencies
  (with version ranges, optional or incompatible) and the packs it loads after (docs/DOCUMENTS.md, "Packs"); version 1
  still reads.
- The game's data is about 1 GB smaller: each animation is kept once, as a standard glTF file (thanks to Jeffiest), and the
  animations of exported models are made from it as you export them. After updating, the launcher sets the game up from your disc
  again, once.

### Fixed

- Small shadows (the forest's ivy's) no longer pop in as you come near: the sun's sharper near shadows fade in over a stretch.
- Generated plants standing in for the game's billboards (the forest's grass tufts) no longer turn to face the camera as you walk round
  them; and the forest's vines, moss and ivy no longer darken the rock behind them in blocky smudges (ambient occlusion took the thin
  vines for walls).
- In Wise Owl Forest the trees' trunks cast their whole shadows, a little shorter, rather than shadows cut off square partway up; the
  canopy still leaves the floor its sun.
- In the dungeons, plants' shadows no longer show on the faces of ledges they stand behind, as stripes running down into the floor (Wise
  Owl Forest's vines, the game's own and the Generated Vegetation pack's).
- Grass no longer shines pale in the colour of the sky under a low sun (Matataki's misty dusk): its sheen keeps the blades' colour and
  barely rises at a glancing look. It also stands twice as far round you before thinning out, so it no longer pops in close where it's
  sparse.
- Surface Detail's relief is no longer drawn inside out: stones, boards and plaster now stand out where their pictures are bright and sink
  where dark, catching the light on the sunny side, as do the bumps of mods' models' normal maps.
- The grass and plants no longer blow in the wind while the game is paused or in its menus; they go on from where they stopped.
- Mods: a model's normal map is drawn as strong as its maker set it (glTF's scale), no longer at half strength.
- Mods: a dungeon's map pieces replaced by a pack's models draw as the game's own: they kept losing Wise Owl Forest's ground transitions
  and borders, which showed as seams.
- Ambient Occlusion no longer leaves black specks and blotches on the ground where grass and leaves dip into it (Wise Owl Forest's
  ledges): see-through cutouts (plants, and fences and grates) no longer count as walls to it.

## 1.0.0-rc.4 (2026-12-06)

### Added

- Surface Detail (Options, Quality, on by default): towns, interiors and dungeons catch the light with bumps and creases worked out
  from the game's own textures, and their crevices take less of the ambient light. Mods can replace any surface's maps, at any
  detail.
- Ambient Occlusion (Options, Quality) now shades characters, monsters and townspeople from their own shape too: under a hat's brim,
  a scarf or a poncho, in folds and creases, where before only the world around them darkened them.
- The launcher finds your Dark Cloud disc by itself: a disc in the drive, a disc image you've mounted, or an `.iso` in the game's
  folder. On a first start it sets the game up from it straight away.
- Mods can replace the game's textures, at the game's size or with up to 8 times the detail. Options, Display, Pack Textures shows them
  at the game's size instead, for less GPU memory, from the next area you enter.
- Mods can replace the game's models: export a model, change it in Blender (its shape, materials and pictures, a hat on a character's
  head) and put it in a mod at the same path. The game moves it with its own animations; a model it can't use is left out, with the
  reason in the log. Cloth (Toan's poncho and turban) can be reshaped and repainted too, keeping its grid of points, and still moves
  as cloth.
- Mods can add weapons: each from a document naming a vanilla weapon of the same character as its base (its motions, and its model
  and icon unless it has its own), with its own name and description, stats, holes, elements, abilities (by name: drain, steal,
  critical...) and what it builds up from and into. It has its base's special behaviours (Steve's talk, the Lamb's Sword's last
  stand, a gun's firing...) unless it gives its own; these stay with the weapon, while abilities move to others through synthesis
  spheres. A save keeps a mod's weapon as its base for the game itself, and it comes back as itself when the mod is on; without the
  mod it plays as its base.
- Mods can add attachments: each from a document naming a vanilla attachment as its base (its kind, and its icon unless it has its
  own), with its own name, stats, elements, monster bonuses, abilities, and a stat it rolls a bonus into as the stat attachments do.
  They come from dungeon chests, fishing prizes and quests, and a save keeps them as their base for the game itself.
- Mods can add to the weapons' build-up chart without undoing each other: each mod adds, changes or removes single links (this weapon
  builds up into that one, needing these stats), so mods whose weapons build from or into the same weapon all keep theirs. A weapon
  may have any number of targets, and the build-up list scrolls past five. A link that would let a weapon build back into itself is
  left out, with the reason in the log.
- Mods' items, weapons and attachments can have icons of their own: a PNG or KTX2 picture in the mod, up to eight times the
  game's detail, in every menu and the dungeon's HUD.
- Mods' weapons can have models of their own, made from the base weapon's exported model: in hand and in the weapon menu, with
  the hit line and swing trail following the new blade's length. Attachments can have their own model in chests.
- For modders: the launcher's Mods page can export each model as a `.glb` file of its own for Blender (For mod makers, Export
  models), its textures inside, with a small file beside it of its actions' frames and what the game does with each frame. Converted
  models' materials say how the game draws them (cut-out, one-sided, self-lit and glowing parts), and their shape keys are one a pose
  rather than one a vertex.

### Changed

- The game data is set up again once after this update: the game needs it, and the launcher sets it up on the next start. Converted
  models are now laid out as the game draws them, which modders' tools read as ordinary glTF, skinned meshes in their model's space.
  The game then reads its models only in their converted form, and the data takes about half a gigabyte less. A mod's models in the
  disc's own formats, replacing the game's or adding new ones, are no longer read (the log says so); mods bring models as glTF.
- Cloth is Enhanced by default: Toan's poncho and turban no longer pass through his arms and body. Your settings switch to it once
  with this version; choose Original again in Options, Display, Cloth and it stays.
- Faster drawing: the game's models now live in the graphics card's own memory, with or without resizable BAR (Smart Access Memory),
  up to a quarter less GPU time a frame.
- Models are drawn from their converted glTF, welded into fewer vertices, and characters are posed on the GPU: up to a sixth less GPU
  time a frame in towns and fights. Lighting on models is a touch smoother, from their normals made exact.
- Starting the game before it's set up opens the launcher, rather than asking first.

### Fixed

- On a Wayland desktop (SteamOS's Desktop Mode, for example), the Linux download's launcher opens through
  XWayland, where it works; on a scaled Wayland desktop it was drawn in a corner and couldn't be clicked. The Flatpak's still
  needs starting from a terminal there (docs/PLAYING.md).
- In the Flatpak, the launcher's Play no longer ends the game it has just started as the launcher closes.
- For modders: converted models open in Blender with their bones in the game's bind pose (they were placed wrongly, issue #6).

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
