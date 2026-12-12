# Model framework (r3)

A plan for moving Dark Cloud's models, characters and animations to glTF 2.0, converted at
extraction and loaded natively, as ChronicleTwo does for Dark Cloud 2: models become ordinary glTF
files that tools such as Blender open, animations become named actions, and a datapack can replace
a model with its own glTF. Cloth keeps its own section (section 8), with an optional Enhanced mode
that keeps it out of the body.

What isn't particular to Dark Cloud goes into Kazarov, as for audio (docs/AUDIO_FRAMEWORK.md): the
converter and the motion name table. Chronicle keeps what only it has: its character configuration
commands, its glTF loader, its cloth and the hooks from its retail loaders. The glTF
loader is Chronicle's own for now (section 5); it can be unified with ChronicleTwo's once both games
are ready.

The four phases are built; section 12 says where each stands and what is left for later.
Sections 2 and 3 describe what existed and what was measured before.

---

## 1. Goals

- **Open models.** Every model on the disc, characters, weapons, items, scenes and georama parts
  alike, published as glTF 2.0, with its meshes, materials, textures, skeleton, skin weights and morphs, and its motions as
  named actions in English.
- **The game unchanged.** The converted data plays exactly as the retail files do: the same poses
  at the same frame numbers, the same attachment points, hit windows and events. Retail code keeps
  addressing motions by frame number, as it does today.
- **Moddable.** A datapack can replace any model with its own glTF, made in a standard tool.
- **Shared.** The converter and the general glTF loading live in Kazarov and serve both games.
- **Cloth that can be better.** Dark Cloud's cloth data converts as it is, and an optional mode keeps
  the cloth out of the arms and legs (section 8).

---

## 2. Today

**Formats.** Dark Cloud and Dark Cloud 2 share Level-5's engine formats:

| Format | Holds | Dark Cloud loader |
|---|---|---|
| MDS | a scene: one record per object (name, parent, local matrix, offset of its MDT) | `LoadMDSFile` (`dataset.cpp`) |
| MDT | a mesh inside an MDS: positions, normals, colours, UVs, strips with per-corner indices, materials | `CVisualVu1::CreateVUdataFromMDT` (`port/src/game/visualvu1.cpp`) |
| MOT | keyframe channels: rotation, scale, translation, vertex morphs, camera, material, visibility | `CreateAnimeDataEX` (`gameutil.cpp`) |
| WGT | skin weights in the same channel format: per mesh frame, bone and vertex, a percentage | `CreateAnimeDataEX` |
| BBP | bind-pose matrices, one per frame | `CreateAnimeDataEX` |
| CHR | a pack of the above with a character `.cfg` and textures | `CCharacter::LoadPackData*`, `ReadInfo` (`chararead.cpp`) |
| CLO | cloth parameters (section 8) | `InitCloth` (`clothread.cpp`) |

The record layouts match what Kazarov's converter parses field for field: MDS objects (name at 8,
MDT at 40, parent at 44, matrix at 48), the MDT header's count and offset pairs, 96-byte materials,
and the 32-byte MOT and WGT channel and key records with the same type numbers. One difference is
known: Dark Cloud's material texture name runs 44 bytes where Dark Cloud 2 reads 32 and then flags.

**The port today** uses the retail files in place. `LoadMDSFile` is not replaced; meshes are built
for Kazarov's renderer from the MDT (`visualvu1.cpp`), skinning runs on the CPU (`MotionProc2`,
`port/src/game/gameutil.cpp`), and the display list interpolates frame matrices and rewritten vertices
between ticks. Kazarov's GPU skinning path (prog0 palettes) is Dark Cloud 2's and unused here.

**What reads models.** About 92 calls of `LoadMDSFile` (half in the title and opening), about 113
of `LoadPackData*`, 14 of `LoadCollisionFile`, and 4 of `CMotionModel::LoadPack`. Game logic finds
frames by name (`SearchFrame`, about 150 calls: `weapon`, `r_foot`, `dcol0`...), attaches weapons
(`SetReference`), and compares a character's motion time with absolute frame numbers: a hit window
is `time >= 674 && time <= 677` (`charakey.cpp`). So frame numbers are part of the game's logic.

**Kazarov's converter** (`tools/kazarov/src/rust/models.rs`, 8,475 lines; `actions.rs`, 503)
publishes Dark Cloud 2's models as glTF: nodes from MDS objects, meshes with skin joints and weights,
inverse binds from BBP, morph targets from vertex channels, PBR materials with the converted
textures, animations sampled at 30 frames per second, and a `.game.json` sidecar holding only the
game semantics glTF can't express. Actions are named through `assets/motion_names.json` (2,870
entries). Its parsers carry no version checks; the Dark Cloud 2 specific parts are the player-unit
tables, external motion placement from DC2's scripts, DC2's disc layout and the motion table. The C++
bridge exposes no model function yet.

**ChronicleTwo's runtime** (`port/src/platform/model_assets.cpp`, about 3,700 lines) reads the glTF
with fastgltf and fills the retail structures directly (frames, mesh visuals, motion lists), through
about a dozen replaced loaders. Animations are evaluated natively from the glTF samplers, each action
given a range of game frames. Its general parts (document and datapack reading, accessors, skins,
sampling) are a few hundred lines written against Dark Cloud 2's structures.

---

## 3. Measured

On the PAL disc's extracted data:

| | Count | Size |
|---|---|---|
| Character packs (`.chr`) | 1,116 | 495 MB |
| Models (`.mds`), loose and in packs | 412 and 5,113 | 6 and 148 MB |
| Motions (`.mot`), in packs | 2,455 | 307 MB |
| Skin weights (`.wgt`) and bind poses (`.bbp`) | 1,360 and 1,424 | 36 and 4 MB |
| Cloth (`.clo`) | 104 in packs, 7 loose | small |
| Character `.cfg` files | 1,265, with 9,573 `KEY` lines | |

**Kazarov's converter, unchanged, on Dark Cloud's packs.** Its own `retail_pack_smoke` test converts
Toan's pack (`chara/c01d.chr`) and a monster's (`chara/f01a.chr`) and passes its validation: Toan's
462 nodes, 26 meshes and 210 primitives, the monster's skeleton and skin. Three things don't come
across yet, all from Dark Cloud's character `.cfg`:

- **Actions.** A Dark Cloud motion file is one timeline cut into actions by `KEY start, end, speed`
  lines, named only in a trailing comment: `KEY 10, 20, 0.05 //立ち 0` (standing). The converter
  doesn't read that syntax, so each file becomes one animation. 9,419 of the 9,573 keys carry a
  name, 2,391 distinct; Dark Cloud 2's table already translates 237 of them, covering 36% of keys.
- **Toan's skin.** `MOTION 0, "c01dbas.mot", "c01dbas.bbp", "c01dbas.wgt"` names the three files
  together; Toan converts without a skin, likely because this form isn't read.
- **Dark Cloud's own commands:** `TEX_ANIME` (Toan's blinking eyes), `MATERIAL_ANIME`,
  `VERTEX_ANIME`, `BODY_SIZE`, `ALLOC_MDT`, `ALLOC_DBUFF`, `FOOT`, `EVENT`, `CLOTH`.

---

## 4. Extraction

The launcher's setup converts the models with Noktus's converter (`noktus-convert models`, its
`convert/models.hpp`), which publishes the same bundles, sidecars and `models.json` that `dcdata`
published through Kazarov's converter, proven against them on the PAL disc. This section describes
that first conversion, which the converter follows. `dcdata` converted the models through Kazarov's
converter, the one Dark Cloud 2 uses, with a **game profile** saying how Dark Cloud's data differs:

- **Kazarov** (`models_convert_dc1`) converted the textures and then every model, motion, weight
  and bind pose into one tree, so each glTF pointed at the PNGs beside it. `dcdata` then packed the
  textures as KTX2 for the game (`docs/PC.md`). The profile carries:
  - **the game's configuration reader.** Chronicle handed Kazarov a reader that turned a `.cfg` or
    `.clo` into typed commands; Kazarov doesn't know Dark Cloud's syntax.
  - **absolute frames.** Actions and `KEY` commands keep their source frames.
  - **fixed strip streams.** Every Dark Cloud strip corner indexes a position, normal and texture
    coordinate, plus a colour when the mesh has colours, as `CVisualVu1::CreateVUdataFromMDT`
    reads them; Dark Cloud 2's prim-word flags don't apply.
  - **source records.** Sidecars kept what rebuilding each source file byte for byte needed (its
    header and reserved words, local matrices, whole material records, the words no reader looks
    at), and `data/models.json` indexes every source by its retail name. Since layout 2 they keep only
    what the game's logic and tools need (see "Drawn as the game draws" below).
- **Chronicle** (`tools/dcdata/character_profile.hpp`) reads `.cfg` and `.clo` word for word as
  `ReadInfo`, `CTextureAnime::LoadCFGFile` and `InitCloth` do. A `KEY`'s name is the comment on its
  line, without the index after it (`KEY 10, 20, 0.05 //立ち 0`), and becomes Dark Cloud 2's
  form, `KEY "立ち", 10, 20, 0.05`. A comment that is only the index leaves the key unnamed; it
  takes its motion's name.

Dark Cloud's data needed a few things the converter now handles for any game:

- **Skins.** A bind pose's matrices are local matrices, chained from a skinned mesh's parent through
  the frames its weight channels list, as `MotionProc2` chains them; the pose's other matrices aren't
  read and may be empty (corrected 2026-11-30, issue #6: until then the pose was taken as world
  matrices, which Kazarov's converter still does). How the skin is published is in "Drawn as the
  game draws" below.
- **Collision meshes.** An MDT counting no texture coordinates holds collision triangles
  (`MDT_COLLISION`: vertex indices, an attribute index and a reserved word), as every such MDT on
  the disc does. It becomes a triangle mesh, its attribute records kept in the sidecar.
- **Indices past a stream's count.** Some strips and skins index a vertex past its stream's count
  that the mesh still holds; the converter reads it from the mesh's own bytes, as the game does.
- **Unused key lanes** whose bits aren't numbers keep their words.
- **Animated memory card icons**: the other shapes become morph targets.

**Drawn as the game draws** (layout 2, 2026-11-30). Each drawn MDT becomes primitives the game's own
draw would make (`CVisualVu1::CreateVUdataFromMDT`), so a renderer can draw the glTF as it is:

- **Triangles.** A strip's corners are joined as the game joins them, a strip list's odd triangles
  turned; a strip naming no material (-1) takes the one before it. Consecutive strips of one material
  make one indexed primitive, keeping the game's drawing order, its corners welded where they take
  the same entries of every stream; triangles of no area, a strip's joins, are left out. On the PAL
  disc 8.6 million corners become 4.7 million vertices and 4.4 million triangles.
- **What each vertex was made from.** A custom attribute, `_SOURCE`, gives each vertex the stream
  entries it took (position, normal, texture coordinate, colour; 65535 for none), so the game can still
  move the vertices it rewrites (morphs, cloth, the CPU's skinning). The mesh's
  `extras.game_materials` names which of its materials the game gives each primitive (null for none),
  and `extras.game_mdt` which MDT it was made from, by which the game finds it (section 5).
- **Skins.** A skinned mesh's vertices are in its model's space, its holder's world times its own
  local matrix, as glTF wants them. Each bone's inverse bind is the game's rigid inverse of its
  chained bind times the inverse of the holder's world, and the holder is a joint of its own taking
  what a vertex's weights leave below 1, which the game leaves where the mesh's local matrix put it.
  Posed at random, every skin lands where `MotionProc2` puts it (section 10), but where glTF can't
  say what the game does: a local matrix that isn't rigid, which `MotionProc2` skins askew; weights
  past 1, which would need one below 0; a weight below 0; or a motion moving the mesh's own frame,
  which `MotionProc2` skins from as it was made. Such a mesh's sidecar entry says `skin_differs` and
  why, so the game draws it from its own pass; its glTF skin is the standard one. On the PAL disc
  four meshes are marked: three not rigid, one with three vertices weighted past 1.
- **Materials** say how the game draws each frame's model, from the codes after `__` in the frame's
  name (`SetFrameAttr`), for tools and packs; the game still draws its own models with its own states.
  Everything blends (`BLEND`), but where the frame names an alpha test (`A` and a reference in
  hexadecimal, such as `A7F`) its texels are cut at that reference (`MASK`, the cut-off the reference
  doubled over 255, as the data's texels are). One-sided where the game culls (`S`), glTF's
  counter-clockwise side the one kept, as the title's sky dome shows; self-lit (`C`, without `T`)
  unlit (`KHR_materials_unlit`); a light (self-lit and unfogged, not a sky) glowing with its own
  picture. `extras.game_codes` keeps the codes as the name has them, for what glTF can't say: an added
  (`APP`) or taken-away (`ANN`) blend, no depth written (`Z`), billboards. On the PAL disc 104,320
  materials blend, 6,749 are cut, 11,889 unlit, 857 lights and 13,593 one-sided.
- **Morphs.** `MotionProc` finds the key and how far towards the next from a frame's first vertex
  channel, and moves every vertex of the frame by the keys of those numbers in its own channel. So each
  key of the first channel gives a pose, the vertices at their keys of that number; each pose is one
  morph target, the same pose once, named for the motion and frame it first comes at
  (`extras.targetNames`, as Blender names shape keys), and a clip's weights blend the two poses around
  each moment, as the game does. The model stage reports vertex channels keyed at other frames than
  their frame's first (moved by its keys all the same), and frames whose vertex channels come in two
  runs or with a channel of another kind among them, which the game would read otherwise: none on the
  PAL disc, where 306 meshes have
  11,460 targets, the most 489 (one a moved vertex and axis until 2026-12-01: up to 1,200). A morph
  moves a skinned vertex along the mesh's axes turned into the model's.
- **Sidecars** keep what the game's logic and tools need: frames, materials, collision, motions'
  keys, weights, bind poses, configurations. The records' headers, padding and spare words, the
  disc's streams and the stream overrides went with the byte-for-byte rebuild.

| Disc | Published |
|---|---|
| a character pack, `chara/c01d.chr` | `chara/c01d.gltf` (+ `.gltf.bin`) and `c01d.game.json`, the sidecar, which also holds its configuration as typed commands |
| a loose model, `dun/item/main_data/<name>.mds` | `<name>.gltf` and a minimal `.game.json` |
| a cloth file | its typed commands in the character's sidecar (section 8) |
| textures a model uses | named in the glTF as PNGs; the data holds them as KTX2, so those PNGs aren't there |
| the clips its motions make | not in the data: `<bundle>.clips.json` says how export-model makes each from its motion (section 4, "Exported for modders") |

**Exported for modders** (2026-12-01). The launcher's Mods page (For mod makers, Export models), or
`noktus-convert export-model <data folder or data.zip> <new folder>`, writes each model as a `.glb` of
its own: a bundle's only scene as `<bundle>.glb`, each of
several as `<bundle>/<scene>.glb` (`chara/c01d/c01d.glb`, the body; `chara/c01d/c01s.glb`, its shadow),
so a body and its shadow model don't meet in Blender. Each holds its scene's nodes, meshes, skins,
materials and clips alone, its pictures in it as PNG (the very texels of the data's KTX2), a clip
placed for that scene (`walk@c01s`) named as its motion's. The clips aren't in the data (since layout 5): the model stage makes each
as before, settling its nodes, and writes in their place, in `<bundle>.clips.json` (kind `model_clips`), each clip's name, motion,
frames and node offset in the bundle's order, and what the stage made them with (shear helpers, frames baked again and their authored
matrices, helpers whose scale resets, morph poses), each builder's clips a group; export-model reads each motion's standard glTF and
makes them again, a builder a group, so they're the clips the data held, word for word. A motion file that's missing or can't be read
stops the export, saying which, as a bundle's missing buffer does. Beside it, `<same>.json` (kind
`model_export`) says what glTF can't: the model's source, its shadow model or the model it shadows,
each clip's motion and the frames it takes there, and each frame's roles (`mesh`, `collision`,
`joint`, `cloth`, `cloth_bound`). The frames stand at rest as the game's model files place them; a
skin whose bind pose differs (735 of 1,002 on the PAL disc, such as monsters bound in another pose)
shows posed accordingly, as the game would pose it there, and Blender's importer takes the bind pose
for the bones' rest from the inverse binds (its Guess Original Bind Pose, on by default). Placing the
frames at the bind pose instead would change every clip's frames it doesn't key. On the PAL disc 7,410
models from 6,099 bundles, 2.6 GB, in 82 s (8 threads, at most 1.5 GB of memory); 2026-12-06, the clips made from the motions, 21 s on the
desktop, every file the same as when the data held the clips (17 s), at most 1.2 GB of memory as then.

**Actions keep their frames.** Each `KEY` becomes one named glTF action, and the sidecar records its
original start and end frame. The runtime places each action back at those frames, so retail code
that asks for frame 674 still gets what the motion file holds at 674. Unlike ChronicleTwo, which
gives actions fresh frame ranges, Dark Cloud's absolute hit windows and event frames depend on this.

**Names.** An action's English name comes from Kazarov's shared table by its Japanese comment name
(`立ち` → `idle`). Dark Cloud adds 2,293 names to that table (5,163 now), translated for what the
motion is for in the game rather than word for word (`釣り上げられ中` is `being_reeled_in`). A
motion-slot number before a name becomes a suffix (`0立ち` → `idle_0`). An unnamed key takes its
motion's name (`c01dbas`, `c01dbas_v2`...).

**Checks** run on the real disc (section 10): every mesh's triangles are the game's, and every skin
poses as the game's does.

**Measured** on the PAL disc: all 5,166 files holding models convert, in about four and a half
minutes; 11,782 sources are indexed (6,737 models, 1,953 character motions, 1,409 bind poses, 1,342
weights). Kazarov places a motion pack's motions into every model they fit, as for Dark Cloud 2;
322 fit none and keep their retail keys.

---

## 5. Loading

The game's own loaders (`LoadMDSFile`, `LoadCollisionFile`, `CreateAnimeDataEX`, cloth, vertex
animation) stay as they are, and so do their 200-odd callers. Since 2026-11-30 they read the disc's own model files, which the data
keeps (docs/DECISIONS.md, "Models are drawn as standard glTF"; the git-ignored roadmap/MODERN_MODELS.md, phase 4): the glTF is
becoming what's drawn, free to take a modern layout, and the game's logic is to move to documents converted ahead after that.

**Route C, the loaders reading documents** (decided 2026-12-02; Chronicle's roadmap/ROUTE_C_M4.md): the loaders are to build the game's
own structures from the converted documents, the code that plays with them unchanged, slice by slice, each checked identical to the disc's
path before that path goes, until the disc's model files leave the data. Done (C8.2, 2026-12-05): the game reads every model, motion,
weights and bind pose from its documents by name and no model format at all; what the slices below say of reading the file instead, of
`DC_ROUTE_C=0` and of comparing with the file under `DC_ROUTE_C_CHECK=1` is how each was checked before the disc's paths went. The slices:

- **C1, names** (`port/src/data/model_index.hpp`): the bytes a loader is given are known by the name the converter gave their source,
  from where the data layer read them (`DataReadSourceRange`): the file, each pack member (`#entry:N` where a name repeats in its pack),
  `#offset:N` for a model found inside a file or member. That name finds the source in `models.json` (its bundle, what it is there and
  which, its bytes' CRC-32), and a configuration finds its character's document's profile of the file's stem. `DC_ROUTE_C_CHECK=1` has
  `LoadMDSFile`, `LoadCollisionFile`, `CreateAnimeDataEX`, `ReadInfo` and `InitCloth` each resolve what they're given and say what
  doesn't, with a count at exit. `ModelIndex.EverySourceIsNamedAsTheGameLoadsIt` loads every source `models.json` indexes as the game
  does: on the PAL disc all 12,129 are named as indexed with the bytes converted, and all 1,407 configurations in characters' packs are
  profiles (2026-12-02). Two spellings still differ from the converter's, on no disc: a name repeated after an empty member of that
  name (the converter lets an empty member claim no name) and a name holding `%` or byte 127 (escaped differently); such a source would
  fail the check by its name.
- **C2, frames** (`port/src/data/model_scenes.hpp`): the converter keeps each scene frame's name as its record holds it and gives the
  box the game makes from its mesh's vertices (`bounds`, `min` and `max`, from the first vertex widened by every one, as `CreateBBox`);
  `LoadMDSFile` takes the frames' names, matrices, parents and boxes from the scene's document wherever the data's documents hold them
  and they fit the file's records (as many, a mesh where the file has one), the meshes still from the file until C3. A bundle's
  document is read once a data generation, on demand (simdjson), passing over its animations: the largest character's 14 MB document
  takes about 10 ms at release optimisation, where parsing it whole took 230. A document holding what a scene file couldn't (a name of
  32 bytes or more, a parent that isn't an earlier frame) is refused, as it may come from a datapack, and the file read; a malformed
  document is refused whole, even where scenes before the fault were read. `DC_ROUTE_C=0` reads the file as before; with
  `DC_ROUTE_C_CHECK=1` every frame is compared with the file's, bit for bit, and a difference is said and the file read instead. On the
  PAL disc, reconverted: all 6,723 scenes' frames are their files', bit for bit, and none refused
  (`ModelIndex.EverySourceIsNamedAsTheGameLoadsIt`, 2026-12-03). Data converted before has no names or boxes there, and the game reads
  the files.
- **C3, meshes, and C4, collision** (`port/include/game/model_data.hpp`, `port/src/data/mesh_records.hpp`): what the game's logic reads
  of a mesh by the MDT's own numbering, which the glTF's welded vertices can't give back, is published beside it as **records**: buffer
  views of the bundle's buffer that no accessor uses, named from the document's mesh entry (`records`). A drawn or shadow mesh's:
  `counts` (the header's vertices, normals, colours, texture coordinates, materials), `positions`, `normals`, `uvs` (null where the MDT
  indexes its positions in their place) and `colours` (null where it has none), four words an entry and each as far as any strip reads
  it (past the header's count where the disc relies on the bytes after), `materials` (MDT_MATERIAL's 24 words each), `strips` (each a
  kind, a corner count and a material or -1, then 3 or 4 words a corner: position, normal, texture coordinate, colour; a shadow model's
  shapes are strips of three words a corner, its vertex, a spare and its edge flag), `strip_count`, and `key`, the MDT's bytes' key by
  which `model_meshes.json` finds its glTF mesh. A collision mesh's: `vertex_count`, `polygon_count`, `positions`, `polygons` (five
  words each: three positions, the attribute record or -1, a spare) and `info` (the attribute records' four words each, null where the
  MDT has no table). They are the disc's words: interim, until each reader is replaced by a system of its own (section 9), as the game's
  in-memory shapes are after 1.0.
  The game holds a kept model's as `ModelData`, and a collision mesh's as `CollisionData`: plain data in the arena where the MDT's copy
  was, made from the records where the scene's document has them, else from the MDT. Every reader moved to them: the motion keys,
  `MotionProc2`'s skinning and its base vertices, the remake, morphs on the GPU and the CPU, the skin's set-up and its check, the shadow
  model's volume at load, remake and every clipped draw, the shadow's edge flags (set on its host data now, no longer in the file's
  bytes), cloth's grid and Enhanced cloth's body, the Georama grid, the skies' colours in towns and the attract movie, and every
  collision query. A drawn mesh finds its glTF mesh by the key the data carries. What retail did past an array (a sky of fewer than 32
  colours, a grid of fewer vertices than its cells, a cloth strip naming no material, which read the bytes before the table) now stays
  within it: only what's held is written, and the strip keeps the material before it. `mesh_records` refuses records a reader couldn't
  index unchecked (a corner past a stream, a material past the count, a view of another buffer or of part entries), and the MDT is read.
  A collision triangle naming a position the mesh doesn't hold is left out, the rest kept, where retail read whatever lay there. Every
  document and record is read only for the very bytes it was converted from, as many and of the same CRC-32 as `models.json` says (once
  a source a data generation), so a datapack's own file for a source is the game's to read. With `DC_ROUTE_C_CHECK=1` both are made and
  compared. On the PAL disc, reconverted (2026-12-03): all 45,775 meshes' records (4,874 of them collision meshes) are their MDTs' as
  the game reads them, bit for bit, none missing; the host data takes 258.6 MB where the MDTs' copies took 262.4 MB, no model more than
  96 bytes over its copy. The tour's 393 stops ran clean both ways, every load resolved, the pictures the disc's but where a stop's play
  depends on how long its loads take (d5_f008_back).
  A drawn mesh that a collision loader also reads carries collision records beside its own (`collision_records`), which
  `LoadCollisionFile` takes first. The converter knows which from the game's own loaders: the scenes' part tables (each part's collision
  and camera models), the floors' configurations (`PT_COLS`, `PT_CAM`, `DRANS_COLS`), each floor pack's `ibox_a.mds` and `iboxs_a.mds`,
  the event configurations' `CRD` and `ADD_CRD`, and the floors' `atrcol.mds`. On the PAL disc that is one drawn mesh (s31's obj7); a
  tour logging every collision load (`DC_ROUTE_C_CHECK=1`) found all 59,927 from records, none from a file (2026-12-05).
- **C5, motions** (`port/src/data/motion_records.hpp`, `port/src/data/standard_motions.hpp`): each motion's, weights' and bind pose's
  words as `CreateAnimeDataEX` copies them, read from their standard glTF in `motions/` (STANDARD_MOTIONS.md: a motion's since data
  layout 4, weights' and bind poses' since layout 6; before, one store at the data's root, `motion_records.bin`). Each `models.json`
  entry names its file (`motion`, or `pose` for a bind pose; `empty` for one with nothing in it, which has no file). A channel is its
  frame, target, type and key count; the keys follow every channel's, eight words each (Mot_Key), in order; a bind pose is its matrices'
  words. The game builds its key lists and bind matrices from them as from the file (the same allocations in the same order). On the PAL
  disc all 5,232 sources read back as their files' words, none missing.
- **C6, configurations** (`port/src/data/profiles.hpp`): a character's configuration (`ReadInfo`, and texture animation, which reads
  the character's copy of it) and a cloth (`InitCloth`) are read from their profiles, the documents modders edit, rendered back into the
  script's own syntax for the game's own parser, so every quirk of that parser stays the game's (a comment blanked in place, a word
  its type rejects leaving the buffer as the line before left it, a short line taking the next line's words). Numbers are written as
  the shortest text that reads back the same, strings quoted, a file the profile refers to by its name in the configuration's pack, or
  the game's own text the converter kept beside the reference (`game`) where that still names it or nothing else can; an argument the
  game rejected as a word it rejects too; KEY's name, which the game only ever saw in a comment, left out. The converter keeps KEY's
  frames as the game reads them (an end before the start too: only the action's span is clamped). Every configuration and cloth
  outside a character (the plain packs `rmdat`, `opdat`, `title_eu` and `commenu`, and the floors' `dun/*.cfg`, which `ReadInfo` never
  reads) is published as a document of its own beside it, named with its extension (`01c08c.cfg.profile.json`). Each profile and cloth
  is marked with the syntax its commands were written for (`syntax`, `kProfileSyntax` in `convert/data_version.hpp`), and data an older
  converter made is read as text. A profile is read only for the very bytes it was converted from. One that can't be written for the
  parsers to read back isn't rendered, said once on stderr, and the configuration's own text is read: a string that isn't ASCII (the
  game reads Shift-JIS; on the PAL disc only the cloth template `dun/cloth/default.clo`) or that holds a space, comma or quote, which
  end a word, or a comment's start (`//`, `/*`), which the parser blanks even inside quotes. A negative int is written as the text
  would have it, which most of the parsers reject, as they would the text. The arena keeps at least the space the disc's text took for the character's copy, so what's allocated after lies where it did unless
  the rendered text is the longer (an edited profile). With `DC_ROUTE_C_CHECK=1` both
  texts are parsed and compared command by command (each command, its arguments' status and buffers, through `ReadInfo`'s, the texture
  animation's and the cloth's parsers), and the disc's text is read where they differ. On the PAL disc, reconverted (2026-12-05):
  all 2,006 configurations' and cloths' profiles read as their text through every parser that reads them.
- **C8.1, the loaders from the documents.** With a scene's document, `LoadMDSFile` and `LoadCollisionFile` walk its frames (how many, which
  hold a mesh); the file's header is read only by the document's check and where the data has no document. A pack's model is known by the
  scene's name (above, section 6).
- **C8.2, handles** (`convert/model_handles.hpp`, data layout 3). The setup's last step replaces each whole model file the model stage
  converted, a file or a pack's member (scenes, motions, weights, bind poses), with a handle: "NKMODEL", its version, and the source's
  name as `models.json` has it. Containers keep their other members, which the game still reads (textures, configurations, cloth,
  sounds), and a model found inside another file (`#offset:N`, 1,200 on the PAL disc) stays, its file read for the rest.
  `model_handles.json` lists each file changed with its size and the disc's, so the game's check of `data.hd2` takes the new size. The
  changed files are written beside their originals and moved over them only once the list, itself written whole, names them all, so a
  setup stopped part way never leaves a handle the list misses; the room for them is checked first. The model stage refuses data with the list, and any handle it meets; the
  raw stage, copying the disc's files again, removes the list and the files it names, which are copied whole (a handle may be the size
  of what it replaced). On the PAL disc 10,755 sources in
  1,856 files become handles, the data 525.9 MB smaller, in about 5 seconds. The game finds every model, motion, weights and bind pose
  by its name (a handle names itself; otherwise the data layer names the bytes, as since C1) and reads only the converted documents: the
  disc's paths (an MDT made into host data, collision from the MDT, key lists from the file, the header's walk), their comparisons, and
  `DC_ROUTE_C=0` are gone. Bytes under a model's name that are neither its handle nor the file converted (a datapack's own PS2 model file)
  are said once and the converted model read all the same: packs replace models with glTF (section 6). A model with no document (a datapack's
  own PS2 model under a new name, or a setup not finished) loads as one empty frame, and a motion, weights or bind pose without records
  as empty lists (weights without their bind pose left out), as the loaders' callers use what they're given unchecked. The frame is
  marked by its name (`IsEmptyModel`), and motions leave it alone, as their lists index a model's frames it doesn't have. The log says to
  set the game up again. A configuration's or cloth's profile keeps its CRC gate,
  so a datapack's edited text still plays, and `DC_ROUTE_C_CHECK=1` still compares profiles with their text and counts every load
  resolved by name. `ModelSourceOfMDT` and `CollisionSourceOfMDT` stay for the disc-wide test, which compares the converter's records
  with the disc's MDTs on data set up without handles (`noktus-convert models` alone).
- **C8.3, measured** (PAL disc, 2026-12-05). A fresh setup from the disc image by the launcher (`noktus-launcher --setup <disc>
  --folder`, `DC_DATA` naming a test folder) takes 567 seconds, its six stages all done. The data holds 69,030 files in 4.39 GB, against
  the image's 1.90 GB: model documents 1.77 GB, the disc's files the game still reads 1.19 GB, textures 0.74 GB, the motions' records
  (`motion_records.bin`) 0.36 GB, sound 0.30 GB, the other documents 0.02 GB; handles took 525.9 MB off. Packed (`noktus-convert pack`,
  8 seconds) it is a 4.40 GB `data.zip`. The tour ran its 393 stops without a finding on the folder and again on the archive alone, each
  finding all 108,610 model loads by name, none unresolved, and its pictures were the handled data's of C8.2 but for the stops that vary
  from run to run. Scripted plays on the archive (a minute of the opening, a fight and a walk on the first floor, a walk in a town, the
  title) ended normally, their logs without a model left unconverted or unread.

Until then `port/src/data/model_gltf.cpp` rebuilt a model's records from its bundle, byte for byte, and the game read those in
place of the disc's; layout 2 (section 4, "Drawn as the game draws") removed it. As it did:

- **Models, weights and bind poses** came back byte for byte: the glTF holds the geometry and the
  sidecar the rest.
- **Motions** came back from their glTF actions: each action's clip gives the transform keys inside
  it at their source frames. The sidecar keeps what a clip can't give back: the keys outside every
  action and on each action's first and last frame, the channels glTF has no place for (morphs,
  camera, material, visibility), and the rotation and scale keys of frames the converter rebaked
  from the pose.

**Drawn from the glTF** (2026-12-01; `DC_GLTF_MODELS=0` builds them from the MDTs as before, for comparing). The
game's logic still reads the MDT, and `CVisualVu1::CreateVUdataFromMDT` builds the model's visual from
its glTF mesh instead of the MDT's strips (`port/src/data/model_meshes.cpp`):

- **Found by its bytes.** The converter writes `model_meshes.json` at the data's root: each drawn MDT's
  `MeshKey` (its bytes, as far as its header reaches, hashed, and how many) to a bundle, a mesh and the
  node holding it, one bundle for MDTs several hold, preferring one whose vertices stay in their own
  space; a mesh whose colours glTF had to clamp (none on the PAL disc) isn't listed. The game names the
  MDT in memory the same way, however it was loaded: a pack member, a scene inside a file, a copy. An
  MDT changed in memory before it's built would no longer match, and is built from itself. Layout 2's
  data always has the index: no build was released between layout 2 (e7408cc2) and the index
  (8e705f84), the nightlies of 2026-11-30 and 2026-12-02 falling either side. Data without it would be
  built from its MDTs, as before.
- **Read cheaply.** A bundle's glTF is parsed once (fastgltf, its animations left out), only the table of
  its meshes kept; a mesh's own bytes are then read straight from the buffer (`DataReadReadRange`, from
  the archive without reading the rest of the entry). In the debug build Toan's bundle, 8.5 MB of glTF,
  and his 26 meshes read in 0.27 s, and every drawn mesh on the PAL disc in 12.8 s, 2,367 bundles parsed
  once each.
- **Drawn as before.** A run of a material is a strip of the visual, with the game's own material and
  texture; a skinned mesh's vertices come back into the MDT's space by its node's world at rest. The
  game rewrites positions and colours through each vertex's `_SOURCE`, and its skinning, on the CPU or
  posed on the GPU, takes each vertex's weights by its MDT position, as before. A model whose glTF
  doesn't fit the MDT in memory (its colours or materials don't match), or whose bytes the index
  doesn't have, is built from the MDT.
- **Checked.** `ModelGltf.TheGameReadsEveryDrawnMesh` finds every drawn MDT on the disc and reads its
  mesh as the game does: the game's triangles in its order, each run's material, each vertex where its
  MDT entries put it (within 5×10⁻⁶ after a skinned mesh's round trip), its colour as the MDT has it.
  The visual built from it is checked by pictures (2026-12-01): the harness's 59 scenes captured both
  ways differ only where the disc's normals aren't of unit length (by at most 5 of 255, in a few
  hundred pixels; with the disc's normals the repeating scenes were identical, docs/DECISIONS.md), and
  the tour's 393 stops ran clean, every model drawn from its glTF.
- **Measured** (2026-12-01, release build, 1080p offscreen and unpaced on the RTX 3070, where the GPU
  sets the pace): a frame's cost as before, drawn from the glTF, and with GPU skinning too. Norune 2.15,
  2.10, 2.14 ms; Matataki 2.62, 2.46, 2.69; Queens 3.59, 3.15, 3.27; the Wise Owl Forest's monsters
  2.30, 1.99, 2.06; a fight 2.54, 2.11, 2.20; the attract movie 1.71, 1.57, 1.63. The welded triangles
  take up to 17% off; GPU skinning's compute pass costs about 0.1 ms back on the GPU, and saves posing
  every vertex on the CPU each tick, which an unpaced run doesn't show.

**Chronicle's own loader.** The glTF is read with fastgltf, which Kazarov already builds, by a loader
in Chronicle's `port/src`. ChronicleTwo's loader does the same
for Dark Cloud 2's; the general parts of the two (documents and their datapack candidates,
accessors, skins, the animation samplers) can move into Kazarov as one layer later, once both games
are ready for it.

**Materials drive the drawing** (2026-12-01; `DC_MODEL_MATERIALS=0` goes back to the registers the
frames set, for comparing). A model built from its glTF is drawn as its surfaces' looks say (`data::model_meshes::Look`), not
from the GS registers its frame's attributes set: blend (alpha, added, taken away, or none), the alpha
test and its reference, depth write and test, culling, and its lighting (self-lit, boosted, a light).
- **Whose look.** A pack's model (phase 5) is drawn as its glTF material says, in standard glTF's terms:
  OPAQUE neither cut nor blended, MASK cut at its cut-off and otherwise solid, BLEND blended,
  `doubleSided`, `KHR_materials_unlit`, emission. The game's own model is drawn as the drawing frame's
  name's codes say (`NamedFrameAttr`, read as `SetFrameAttr` reads them): the game finds a mesh by its
  bytes, and one mesh can be drawn by frames named otherwise (Muska's `obj*__s` share theirs with frames
  that don't cull), so the material the converter wrote from one of them can't speak for the others.
- **What stays the frame's.** An attribute the game's code changed since the name set it (a sky layer's
  depth write turned off, an alpha test set for a shadow's far stand-in, culling set by a loader) is the
  frame's own, over the look; fog, fade opacity, lights, colour, clipping and the shadow passes are the
  draw's, as before. With `DC_MODEL_MATERIALS=0` the materials aren't read at all.
- **Checked.** `DC_MODEL_MATERIALS_CHECK=1` builds every model draw's state both ways and says each frame
  where they differ: none in the harness's 59 scenes (2026-12-01), after two corrections it found (the
  shared meshes above, and a name's last `A` with nothing after it clearing the alpha test's reference, as
  the Queens waterfall `taki1__a01a` has it). The harness's 55 repeating scenes are pixel-identical with
  it, and the tour's 393 stops ran clean with the check on.

**Skinning** runs on the CPU (`MotionProc2`), and since 2026-12-01 (`DC_GPU_SKINNING=0` turns it off, for comparing) a
skinned model is drawn posed on the GPU instead (docs/DECISIONS.md, "Models are drawn as standard glTF"). The mesh is the one
built from the model's records, as before; only where it's skinned moves. `port/src/game/skin_draw.cpp` learns each model's skin
from `MotionProc2`'s first pass over it (each frame its chain goes through, from the mesh's parent, as a joint with its parent
among them, its bind pose and its weights) and keeps each later pass's bones. When the model is first rebuilt for drawing, its
mesh is made skinned in Noktus (`CreateSkinnedMesh`, docs/ARCHITECTURE.md "Interface") from its vertices as built and the
indices a kept model keeps for it; from then on each rebuild hands Noktus a palette instead of its vertices. The palette is the
game's own step: each joint is rigid-inverse(the mesh's local matrix) x its bone, each inverse bind rigid-inverse(its bind) x
the local matrix, the rigid inverse being `sceVu0InversMatrix`'s, which transposes the turn rather than inverting it, as
`MotionProc2` does. What a vertex's weights leave below 1 stays where `MotionProc2` leaves it: at rest, or where the mesh's local
matrix has scale or shear, at rigid-inverse(local) x local x its place, given a joint of its own; a vertex no key names, not even one on
the mesh's parent or one of no weight, is never touched, and stays at rest. A joint keyed twice for a vertex
has its weights added. A model with a corner past eight joints (one in the tour of 2026-11-30, the world map menu's, 60 joints, every
corner past eight) can't be posed on the GPU, and is posed on the CPU with the GPU's arithmetic instead (C3.3, 2026-12-05): the same
palette, from where `MotionProc2` rests its vertices, every joint a corner names (none dropped past eight), its normals turned by the
palette's inverse transpose and made unit length, as skin.comp turns them (`skin_draw::Palette`, `PoseVertex`).
`skin_draw_test.cpp` checks the palette against `SkinVertex`'s steps; `DC_GPU_SKINNING_CHECK=1` skins each pose on the CPU from
the palette and weights Noktus is given and compares it with `MotionProc2`'s vertices: on Toan, Norune's people and the Wise Owl
Forest's monsters, within 0.000006, their weights summing 0.5 to 1, none needing a joint for what's left (2026-11-30). A model rebuilt for drawing before its first pass
was whole is posed on the CPU the same way, and one whose passes later change keeps `MotionProc2`'s rewrite (positions only, its normals
as built), its vertices sent as before; the check says which, and how far a model posed on the CPU lies from `MotionProc2`'s (the world map menu's within 0.000004, its picture within one level of before, in the
tour of 2026-12-05). Vertex keys
(`MOTION_KEY_VERTEX`) on a skinned model aren't shown when it's posed on the GPU, where a key moves a vertex no bone carries;
the check would show it; a skin posed on the CPU loses them the same way. Normals are skinned too, so moving limbs are lit as they turn, where
`MotionProc2`'s skinning left them lit as at rest; the pictures otherwise match. The CPU's skinning still runs, for cloth's body fit and the
shadow models; it goes once those read the GPU's poses or are retired.

---

## 6. Datapacks

**A pack's model replaces the game's** (phase 5, 2026-12-02; the owner's choices in docs/DECISIONS.md, "Models from datapacks"). Export a model
(section 4, "Exported for modders"), change it in Blender, and put it in a datapack at the very path it was exported to, `.glb` or
`.gltf` with its files beside it: `chara/c01d/c01d.glb` replaces Toan. The game's frames, motions, collision, attachment points, cloth and
shadow models stay the game's; the pack's model is drawn on them.

- **Which model.** The game knows a model as it loads it by its name (route C, C8.1: the source the scene's document was found by):
  `models.json` gives each model's `model_key` (the MDS's bytes as far as its frames and
  meshes reach, hashed) and `export`, where export-model writes it (`data/pack_models.hpp`). A model whose bytes are another's exactly (a
  character's copy in a dungeon's pack) is replaced by a pack's model at any of their paths. On the PAL disc all 6,723 scenes are known by
  name as by their bytes (`ModelIndex.EverySourceIsNamedAsTheGameLoadsIt`). Nothing is read unless a
  pack holds a `.glb` or `.gltf`. A custom weapon's or attachment's own model (docs/ITEM_FRAMEWORK.md, "Custom models") is
  found another way: while the game loads its base's model for it, a scope (`ItemModel`) names the pack's file, which then
  stands in for that load alone. A read model is kept by its file and the frames it was read against, as one file may sit
  on different models.
- **Checks.** Read once, the pack's model must be glTF the game can read, triangles only; every joint named as one of the model's frames
  (its name before `__`, ASCII case aside, the converter's shear helper `<frame>.rotation` standing for its frame; a `func_` object,
  which the game never places, is no frame; a new bone makes the model fall back, in 1.0); at most 8 joints a vertex; pictures PNG, at
  most 4096 a side; at most a million vertices. A `.gltf`'s buffers and pictures come from its own pack. Failing any, the game draws its own model and the log says the file and why.
- **Drawing** (`game/pack_model_draw.hpp`). A mesh on a node named as a frame with a mesh of its own draws as that frame does, shown and
  hidden with it; a skinned one is posed from the frames its joints are, each joint the drawing frame's world inverted times the joint
  frame's world, Noktus applying the pack's inverse binds. Every other mesh (a hat on the head's joint, a body on a node of its own) draws
  with the model's first mesh frame, skinned, a rigid one carried wholly by the frame nearest above its node.
- **Finished as the game's own.** A pack's model is finished as the game finishes every visual it builds (`game/visual_finish.hpp`):
  textures spanned edge to edge where their coordinates stop a texel short, Matataki's ground in world coordinates, and over a rigid mesh
  Wise Owl Forest's ground transitions and borders, the strips the game lays over its ground. A map piece put back unchanged in a pack
  draws exactly as the game's (no pixel changed at a Wise Owl Forest ledge and on floor 8; before, its transitions were lost and the
  borders' places showed as seams).
- **Materials and pictures.** Each primitive is drawn as its material says (M1's looks; a material keeping export-model's
  `extras.game_codes` as the game's frame codes say); its base colour factor tints it. A material with `"extras": {"foliage": true}` is lit
  as a plant's leaves (`render/foliage.hpp`; Noktus's `MeshDraw::foliage`): the sky's light and the scene's lights (the sun among them) wrap
  round it and pass through it from behind, glowing where the eye looks through it into a light (the sun behind a crown's sunlit rim, the
  more the straighter), and the screen's ambient occlusion that closes it in counts a third, so solid leaves don't shade a plant black;
  fires' and lamps' light, contact shadows and its texture's own occlusion map fall on it as on any surface (`DC_FOLIAGE=0` lights it as any
  surface). Solid leaves still darken what's around them in that occlusion: measured at a Wise Owl Forest ledge with its plants made leaves,
  no specks came back. On the screen, foliage's solid cut-outs one after another in a pass are drawn depth first: their depth alone,
  alpha tested by a fragment shader that lights nothing (draw2d.frag's `DEPTH_ONLY`), then each one's colour tested `EQUAL` against it
  before it's lit (`EARLY`: early fragment tests) and writing no depth, by the same vertex shader, constants and jitter (`invariant
  gl_Position`), so a pixel under many leaves is lit once rather than once a leaf; the picture is the same to the pixel. Soft-edged
  cut-outs, whose edges blend, and the reflection's and the environment's draws are drawn as they come. On Wise Owl Forest's floor 1 at
  1080p on an RTX 3070 the frame went from 4.08 to 2.82 ms (the ground pass 2.33 to 1.10). `DC_NOKTUS_PREPASS=0` draws them as they come. A material whose metallic-roughness picture is its occlusion picture (glTF's usual packing of occlusion, roughness
  and metal in one) catches the scene's directional lights' highlights (not lamps' and fires') (Noktus's `MeshDraw::specular`: GGX, as
  glTF's model lights a non-metal; its metal isn't drawn), at its roughness factor times the picture's green, where the light reaches it,
  with the Surface Detail option on, as its other maps are; a roughness picture of its own isn't read. In a foliage material that picture's
  blue is the leaf's thickness rather than its metal (plants never are; the generated plants say `metallicFactor` 0, so Blender and other
  glTF tools don't show them as metal where they're thick), read with the Surface Detail option on as the picture's green is
  (off, every leaf is lit as thin): 0 thin, light passing through it from behind and glowing through
  it as a leaf's does, 1 letting none through (a stalk, a twig), between them as much less as it says; a picture with no blue (0) lights
  every leaf as thin. Its normal map tilts the surface as
  far as its glTF scale says (1 if left out), where the maps worked out from the game's own textures tilt it half as far. A picture keeping
  export-model's `extras.game_texture` is the game's texture of that name, with its animation (blinking eyes) and any texture pack over it;
  any other picture is the pack's own pixels, repeating beyond 0 to 1 as glTF's default sampler does. `KHR_texture_transform` isn't read.
- **Cloth frames** (`cloth1` to `cloth3`, Toan's turban and poncho) are drawn by the cloth system: a pack's mesh on one is the cloth's
  shape where it's a grid of the cloth's size (section 8, "Packs' cloth"), and otherwise drawn on the frame beside the game's cloth.
- **Animations.** The file's clips change the game's motions, action by action (STANDARD_MOTIONS.md section 6): an action put back
  unchanged changes nothing.
- **Not yet.** A frame is still culled by the game's model's bounds, and lit as its own first surface says. New bones and actions come
  later.
- **Measured** on the PAL disc: Toan exported and put back unchanged draws as without the pack to the eye, the largest difference a few
  levels at the edges of his hat and poncho; with a hat on his head's joint, his cap moved and his body's colour tinted, each shows as
  changed. `DC_PACK_MODELS_TRACE=1` lists which frames draw which of a pack's meshes.

### Shape keys on the GPU

Where a motion moves a model's vertices one by one (`MOTION_KEY_VERTEX`: the dungeons' animated objects, fishing Toan's line, a few fish
and monsters; on the PAL disc 330 meshes, none skinned), the game no longer rewrites them on the CPU and sends the mesh again
(`game/morph_draw.hpp`, M2). `MotionProc` notes the frame's key, next key and how far between; the visual's remake makes its mesh a skinned
one with one joint at rest, gives it a morph target for each key of the motion the first time it meets it (each corner's offset from where it
rests, from the keys in memory; the mesh made again with every target so far), and poses it with the key and the next weighed 1 - t and t,
as `MotionProc` blends them. Noktus (`Renderer::MorphMesh`, `PoseMesh`'s morph weights) adds the weighed targets to the rest in skin.comp
before the joints move it, and blends the weights between ticks, as it does joints. Normals stay as built, as the CPU's morphs leave them.
A visual it can't morph (not kept, skinned, posed by the GPU or not, a shadow model's, channels keyed otherwise than the first, or motions moving different
vertices, which the CPU leaves where the last motion put them) is moved on the CPU as before, from then on. It rides on GPU skinning's
meshes: with `DC_GPU_SKINNING=0` every morph is on the CPU. On by
default; `DC_GPU_MORPHS=0` moves them all on the CPU, for comparing; `DC_GPU_MORPHS_CHECK=1` says each visual morphed on the GPU or the CPU.
Checked on the PAL disc: the dungeon and cutscene scenes, and the first four floors of every dungeon (48 tour stops, 8 with a morphing
visual), identical to the CPU's, picture for picture. A visual moved on the CPU is moved by the same blend (the key and the next weighed
1 - t and t), so the CPU's morphs are already the GPU's arithmetic.

### Occlusion from the shape

Characters, monsters, townspeople and the shop's (`chara/`, a town's `chara/`, `dun/mainchara/`, `dun/monstor/`, `commenu/shopchara/`)
carry ambient occlusion baked from their own shape, per vertex: a face under its hat's brim, a neck under a scarf, armpits, folds
(`convert/vertex_occlusion.hpp`, the owner's choice of 2026-12-02 after Jeffie's measurements in issue 9). The screen-space occlusion
leaves a character out of its own occlusion, so this is all there is of it. Per vertex suits them: their triangles are small beside the
reach (1-3% of their surface on longer ones, where the world's is 97-99%, which is why the world isn't baked this way), their own uvs
overlap and mirror too much to hold a map, and their art has almost none of it painted in.

The model stage bakes each scene apart (a character's shadow model is a scene of its own), every drawn primitive placed at rest, a skinned
one carried from its bind by its joints as linear blend skinning poses it. Vertices at one place facing one side, split among the strips with normals
of their own, are baked once, facing as their normals do together (a card's two sides apart), so the game's faceting doesn't show in it (the native counterpart of what
ReShade's Launchpad does to the screen's normals). From each, 32 cosine-weighted rays reach 15% of the model's size (Toan's about three
units); a hit at t closes (1 - t / reach) squared of its ray's share. The result is `_OCCLUSION`, an unsigned byte a vertex. The game
reads it with the mesh (`data::model_meshes::Mesh::occlusion`), keeps it through GPU skinning and a pack's model (which keeps it as
export-model writes it), and Noktus takes the ambient down by it (`Vertex3D::occlusion`, `MeshDraw::vertex_occlusion`), with Options,
Quality, Ambient Occlusion: in linear light the darker of it and the screen's, as the screen's darkens; in the game's own lighting, the
ambient (characters had no occlusion in either before). On the PAL disc 910 models, 1.15
million vertices, about 2 s more of the model stage. Baked in the rest pose: what a pose brings together (an arm against the body) is the
screen's to darken.

---

## 7. What lives where

| Kazarov (shared) | Chronicle |
|---|---|
| MDS/MDT/MOT/WGT/BBP/CHR to glTF; textures linked | the pack layout and which files are models |
| the character configuration as typed commands, from a game's table | Dark Cloud's command table and `.cfg` reading |
| the motion name table | Dark Cloud's names added to it |
| | `CCloth`'s step, original and enhanced (section 8), and the Options row |

---

## 8. Cloth

**What it is.** A `.clo` file sets up one piece of cloth: `SIZE` (a grid of up to 16 by 16 points),
`FRAME` (the object it hangs from), `GRAVITY`, `WINDEFFECT`, `FOLLOW` (how much of the body's
movement it copies, per axis), `K` (the stiffness of the springs pulling each point to its rest
shape), `BOUND` (a box on a named object it can't pass, with friction), `NORMAL` and `POLYDIV`. The
grid itself is a mesh of the model. `CCloth` steps it once per tick: each point springs towards its
rest place on its frame, keeps its rest distances to its neighbours, falls under gravity, takes the
wind, and is pushed out of the boxes and off the floor. Toan's turban and poncho are three of them.

**Converted.** The grid travels in the glTF as a mesh. Its parameters are published as typed
commands in the character's sidecar, as Dark Cloud 2's cloth commands are; the game still reads the
`.clo` itself, as the PS2 does.

**Packs' cloth** (M3 part 3). A datapack model's mesh on a cloth's frame, one mesh of one primitive, is the cloth's rest shape, texture
coordinates and picture if it's a grid of the cloth's points (`cloth_pack::MatchGrid`): welded by place and texture coordinate, as many
points as the `.clo`'s `SIZE`, two triangles to each square of neighbours. The points' order, each square's diagonal and the shape don't
matter, so a grid moved, stretched or re-exported from Blender still fits; of the ways it lies on the grid (turned, mirrored) the one
nearest the game's rest shape is taken. The material's picture (the game's texture export-model names, or the pack's own) and base
colour factor draw the cloth; the triangles stay the cloth's own, the simulation moves the new shape as the game's, and Enhanced fits it
to the body as it settles. Any other mesh there (a seam splitting a point, a hole, another grid size, more than one mesh or primitive, a
skinned one) leaves the cloth the game's and is drawn on the frame, with the reason in the log. A pack without a mesh on the frame leaves
the game's cloth: a pack can't take a cloth away. A pack's own picture that fails to load leaves the cloth untextured, as phase 5 draws
such a mesh; the pack's vertex colours aren't used, the cloth lit as the game's.

**Original.** The PS2's simulation, as the port runs it now: the cloth looks and moves exactly as it
does on the PS2.

**Enhanced,** the PS2's step with the body added. After the step pushes the cloth out of the authored
boxes, it pushes it out of a capsule along each joint of the arms and legs (a chain of two joints,
`jntN_1` to `jntN_2` to `effN`), a fifth of the joint's length thick, the same way, so the push carries
into the speeds as a box's does. Two rules keep it from doing harm:

- A vertex comes no nearer a limb than it rested when the cloth settled on the body (first step, or
  after a cut): cloth authored lying against an arm isn't pushed off it, and an arm raised through
  where the cloth rests still pushes it. In the attract movie, Toan's arms raised over the snake overlap
  the poncho's shoulders by at most 0.34, against 0.74 in Original.
- A limb pressing a vertex towards the torso (a one-joint chain whose end the other chains branch from:
  the pelvis, the spine up to the shoulders) stops it at the torso's surface, or where it rests if that
  is nearer. Squeezed between an arm and the chest, the cloth stays on the chest and the arm overlaps
  it. The push is `cloth_body::PushOutOfBody` (`port/include/game/cloth.hpp`), tested on its own.

Enhanced cloth also takes the place's wind (docs/WIND.md): the game's own in a town, tuned for the town by `gameplay/visuals/wind.json`, a
breeze of that document's in a dungeon where the game blows none, and less of either under a roof or in a wall's lee. Original takes the
game's wind as the game gives it.

The torso's surface is the body's own mesh. When the cloth settles, the skinned meshes the character
draws (Toan's `skin`; a cloth's frame is not drawn, so the poncho's starting mesh is left out) are read
as they stand, each vertex given to the bone whose capsule surface it lies nearest (the head, hands and
feet among them, so a hand at his side doesn't widen him), and the torso's faces are measured from the
spine outwards in 12 directions at 6 heights, in the spine joint's frame so the shape turns with him.
The steps then only look the shape up. A round torso would be right for Toan's chest but stand 0.3 to
0.7 out behind his back, holding the poncho's back panel off him; fitted, the back hangs as the PS2's
does and never goes into his back. A torso the mesh says too little about (fewer than 8 vertices, or
faces in under half the directions: Toan's pelvis, whose vertices the legs take) stays round, 0.4 of
its length thick.

The torso also keeps the cloth off the chest: out to its surface, or for cloth authored resting inside
it (Toan's collar, up to 0.8 deep in his chest mesh) no deeper than it rests. The PS2's step carries
the cloth along with a share of the body's movement (`FOLLOW`) but none of its turning, so a quick
about-turn swings the chest through the poncho; with the torso keeping it off, the poncho keeps all of
the PS2's swing and goes round the chest instead of through it. What still shows in the attract movie,
the poncho inside Toan's chest and shoulders while he rides Dran, is the PS2's own: the collar follows
its rest place into the chest as his skinned chest and raised shoulders swell past their standing
shape, and Original clips the same.

Everything else is the PS2's, so the cloth looks and moves as it always has, except that the body no
longer passes through it. Dark Cloud's cloth is tuned to the PS2's soft, four-pass springs, which let
the poncho stretch a quarter or more round the authored boxes, so a stiffer solver such as XPBD doesn't
suit it: held to its lengths, the poncho rides up off the body; softened enough to hang right, it
stretches and jitters.

Both keep the vertices, speeds and normals in `CCloth`, so drawing is unchanged and the two can be
switched at any time. The cloth draws from a mesh of its own (M3): the grid welded, a vertex a point, the triangles as the PS2's strips, made
once its grid is known; each draw hands Noktus the points' places and normals when they've moved, and Noktus blends them between ticks. The Options screen's Display page has the Physics row (Original, Enhanced; Cloth before 2026-12-09, renamed as it covers the wind too);
Enhanced is the default (the owner, 2026-12-02). Every earlier build saved "original" on its first start, so a setting saved before turns
to Enhanced once, saved with the marker `video.cloth_enhanced_once`; Original chosen after that stays.

---

## 9. Phases

All four phases land in one pull request: nothing switches to glTF until everything does, so no
model, cloth included, ever draws without the behaviour it has today. The phases are the order the
work is done in and the gates it passes; each gate's tests (section 10) pass before the next phase
starts.

1. **Extraction.** Kazarov's model bridge and its configuration hook; Dark Cloud's command table and
   actions with their frames; the names added to the shared table; every model published as glTF,
   checked against the retail loaders on the disc.
2. **Characters from glTF.** The character, motion and model loaders build from the published glTF;
   every pose at every key frame equals retail's.
3. **The rest.** Static scenes, items, weapons, the title and opening, collision models and georama
   parts.
4. **Cloth.** The cloth documents; the original step from them; the enhanced mode and its Options
   row.

Later, measured, and separately: GPU skinning, glTF replacements that add actions or bones, and
unifying the glTF loader with ChronicleTwo's.

---

## 10. Tests

- The converter: Dark Cloud's `KEY` lines become named actions with their frames; the three-file
  `MOTION` form gives a skin; `TEX_ANIME` and `CLOTH` reach the sidecar; fixtures made in code.
- Drawn as the game draws, on the disc (`DC_MODEL_DATA`, data the converter has made from it):
  `ModelGltf.EveryMeshDrawsTheGamesTriangles` reads every drawn MDT as `CreateVUdataFromMDT` does and
  finds its triangles, materials, positions, normals, texture coordinates and colours in the glTF, in
  its order (40,901 meshes on the PAL disc, positions exact, 2026-11-30).
  `ModelGltf.EverySkinPosesAsTheGameDoes` turns and moves every frame at random, skins each mesh as
  `MotionProc2` does from the disc's frames and vertices and the published weights and bind pose, and
  poses the glTF as a viewer does, from its own nodes, joints, inverse binds and weights:
  all 1,002 skins land within 5×10⁻⁵ of the game, but the four marked `skin_differs`.
- Materials and morphs, on fixtures made in code (`ConvertModels`): frame-name codes read as
  `SetFrameAttr` reads them; a mesh's poses become one target each, and a clip's weights put every
  vertex where `MotionProc` does, a channel keyed at other frames too, at each key and between.
- Exported for modders, on the disc: `ExportModel.EveryModelLoadsWhole` exports every model and reads
  each `.glb` with fastgltf, which validates it; its pictures are in it, and its document names only
  clips it has (7,410 models, 2026-12-01).
- Until layout 2, the bundles were checked by rebuilding: every model, weight and bind pose equalled
  the disc's bytes, and every motion's channels matched the disc's within 10⁻³ at every frame of every
  action.
- The configuration reader: names from comments, missing commas, index-only comments, texture
  animations in order, cloth across lines, the game's argument checks.
- Loading: a character from glTF draws the same pose as from its pack at a set of frames; hit-window
  frames land on the same poses; `SearchFrame` finds every attachment point.
- Datapacks: a replacement glTF wins; a malformed one, or one missing an action, falls back.
- Cloth: the original step from the document matches today's `CCloth` step for step; the enhanced
  one keeps the cloth out of the arms and legs and otherwise moves as the original does.

---

## 11. Decided, and still open

Decided (r2):

- **Motion names** are translated into English for what the motion or model is for, and reviewed.
- **The glTF loader is Chronicle's own;** it is unified with ChronicleTwo's later.
- **Every model** uses the new format, georama parts and collision models included.
- **One pull request** for phases 1 to 4, which serve as test gates.

Decided (r3):

- **Kazarov takes a game profile;** the configuration syntax stays in Chronicle.
- **The game's loaders stay;** Chronicle rebuilt their records from the bundles until 2026-11-30, when they went back to reading
  the disc's own files (section 5), the loaders to be rewritten for documents converted ahead after that.

Open:

- **Size.** Converted models take 1.9 GB before packing, against 650 MB on the disc, mostly from
  motion packs placed into every model they fit (as for Dark Cloud 2). Each could instead live once,
  for Dark Cloud's motions apply by frame index. STANDARD_MOTIONS.md does it: each motion once, as a standard glTF the game plays word
  for word (data layout 4, 2026-12-06), and export-model makes the clips from them rather than the data holding them (layout 5).
- **Stripping by default.** The setup keeps the disc's files beside the glTF for now; Noktus's
  converter has no stripping step.

---

## 12. Status

- **Phase 1, extraction:** done. `dcdata extract` converted the models with the textures; the
  launcher's setup now does it with Noktus's converter (`noktus-convert models <data>`).
- **Phase 2, loading:** on the PAL disc, every model, weight and bind pose rebuilds byte for byte,
  and every one of the 2,450 motions keeps its poses in every action (largest difference 9×10⁻⁶),
  never with more keys than the disc's. The loader rebuilt every source as its file was read, until 2026-11-30 (section 5).
  `dcdata bake-assets <raw> <data>` published the models into a data folder. Tested in play
  in Norune and the attract movie. Since layout 2 the game reads the disc's own model files, and the
  glTF is drawn as the game draws (section 4).
- **Phase 3, the rest:** every model source on the disc is indexed (11,949: scenes, georama `.scn`
  slots, dungeon `.mpd` parts, the opening's `.sne`, title and menu packs, collision models, items,
  weapons, cutscene motion sets). `dcdata strip-models <data>` emptied the converted sources in
  place, and stripped data read back as the disc's while the game rebuilt its records.
- **Phase 4, cloth:** Enhanced (the PS2's step plus the body) and its Options row. Tests: on a
  skeleton, Enhanced keeps the cloth out of a leg the Original passes through; an arm pushes cloth out
  of it, presses it only as far as the chest and never deeper than it rests, and leaves cloth that
  rests against it alone; the chest keeps cloth off itself, and cloth authored inside it no deeper than
  it rests; the torso fits a body's mesh, deep chest and shallow back, without a hand at its side
  widening it. In headless runs of Toan running, turning and stopping in Norune, Enhanced moves
  as the Original does (same tick-to-tick motion, neck stretch and hem) while the limbs push the
  poncho hundreds of times; through quick about-turns and running in circles the poncho swings as on
  the PS2 but round his chest rather than through it.
- **Later:** datapack models (section 6), the game reading cloth from its typed commands, GPU
  skinning, and unifying the loader with ChronicleTwo's.

**Safeguards** (while the game rebuilt its records, until 2026-11-30). Each source's size and CRC-32 are in `models.json`. The
loader wrote a rebuilt source only over the bytes it was converted from, or the zeros stripping left of them, so a pack a
mod changed kept what it had. A rebuilt model, weight or bind pose had to match its CRC, or the file
kept what it read. A motion keeps the disc's key frames in every channel: the game reads every
vertex channel of a frame at the first one's key, and blends towards keys by frame. The channels'
order matters for the same reason: a vertex animation read against the wrong first channel writes past
its mesh. So the sidecar
lists every channel of a motion in its order, with its header words (the same three in every channel
of a file: tool leftovers), and keeps with their words the keys a clip can't give back bit for bit
(glTF's unit rotations change the last bit of a disc rotation that wasn't quite one); every motion
rebuilds as the disc has it, and one that doesn't goes into a pack only if it matches the disc's CRC.
A test checked every motion in every pack. Stripped data
(`models.stripped`, from the old `dcdata strip-models`, which the launcher never ran) refused to run when a source couldn't be
rebuilt; it holds no layout version, so the game counts it as layout 1, and refuses it as old since layout 2.
