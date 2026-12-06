# Standard motions

Every motion the game plays, as a standard glTF 2.0 animation the game can play word for word: a proposal for the owner, with its
first slice built behind a switch that is off by default.

Today the game's logic plays its motions from `motion_records.bin`, the disc's words copied out (MODEL_FRAMEWORK.md section 5, C5,
"interim"), and the model documents carry each motion again as glTF clips cut per action and as `retail_channels` in the
`.game.json`. Section 11 of MODEL_FRAMEWORK.md leaves the size open ("Each could instead live once, for Dark Cloud's motions apply by
frame index"). This plan makes each motion live once, as a standard file, and lets the game play that file, so the copies can go.

Nothing here is meant to change what the game does: with the switch on, the game builds the same key lists, word for word, from the new
files (section 4 has what was measured, and how).

## 1. What a motion is

A motion file (`.mot`) is a list of channels, each its frame (the model's frame it moves), a target, a type and a key count, and
then every channel's keys, eight words each (`Mot_Key`: the frame number, three words the game copies but doesn't play, and a
four-float value). `CreateAnimeDataEX` copies them into lists, and `MotionProc` plays them:

| Type | What | How it's played |
|---|---|---|
| 0 | rotation | `QuatSlerp` between the keys either side, the value as (w, -x, -y, -z) |
| 1, 2 | scale, translation | linear |
| 12 | a vertex's position (target - 1 the vertex) | linear |
| 20 | skin weights (in `.wgt` files; three `.mot` files on the PAL disc have such channels too) | not played: key.frame the vertex, value[0] / 100 the weight |
| 30 to 33 | a camera's position, target, roll, field of view | linear |
| 40, 41 | a material's alpha, colour | linear |
| 50, 51 | visibility | stepped |
| 200 | nothing | skipped |

The three words after the frame aren't played; only `morph_draw`'s fingerprint (`port/src/game/visualvu1.cpp`) reads them, so they
are kept exactly too.

## 2. The file

The converter writes each motion once, as `motions/<FNV-1a of its words>-<how many words>.glb`, so a motion the disc holds in several
files is one file. Each motion's entry in `models.json` names it (`"motion"`). `convert/standard_motion.cpp` writes it;
`port/src/data/standard_motions.cpp` reads it.

- **Rotation, scale and translation** are glTF animation channels, on nodes named `frame_<n>` (the motion's frame numbers: a model's
  frames are what it moves). A key's time is its frame / 30 seconds as a float, its interpolation `LINEAR`. Rotations are in glTF's
  order, (x, y, z, w) = (-v1, -v2, -v3, v0), as the model stage already writes them (`StandardRotation`), by flipping sign bits, so
  nothing is rounded. Scale and translation are the value's first three floats; a fourth that isn't zero is kept in `fourths`.
- **A channel is glTF's only where glTF holds it exactly and soundly:** its frames rising, each coming back from its time
  (`llround(float(frame / 30) * 30)`), its values finite, its rotations unit length within 5e-5 (glTF requires unit quaternions; the
  game doesn't normalise, so they aren't normalised here either; the PAL disc's are unit within 7e-7), its frame under 4,096 (a node is
  written for every frame up to the highest; the disc's motions move frames up to 299), and no earlier channel of the motion the same
  frame's same kind (glTF allows one channel a node and path; none on the disc). Any other channel keeps the game's words.
- **Everything else keeps the game's words**, in buffer views named by the document's `extras.dark_cloud_motion` (version 1):
  - `rows`: every channel's four words, in order (a channel without keys is only a row: glTF has no channel without keys);
  - `other`: `[row, frames view, values view]` for each channel that isn't glTF's (cameras, materials, visibility, vertices, weights,
    and any transform channel glTF can't hold exactly);
  - `key_words`: every key's three words after its frame, if any isn't zero;
  - `fourths`: the fourth word of every glTF scale and translation key, if any isn't zero.

The words views have no accessors: an accessor would have to call them floats, and a game's words aren't all numbers (a NaN among
them would be rewritten by any tool that reads them as floats).

A standard tool sees a node per frame and an animation moving them, interpolated as the game interpolates them: `QuatSlerp` takes the
shorter way round as glTF's slerp does (it turns the second key over where the two are more than half a turn apart), and scale and
translation are linear. The game reads the whole file back to the records it played
before, and refuses a file it can't place whole (a view past its buffer, a channel on another frame than its row's, counts that don't
agree, a key count no buffer could hold): its records are played then, and the log says which file and why.

The converter removes a file of its own naming (`motions/<16 hex digits>-<count>.glb`) that no motion names any more, and nothing else
in the folder. The PAL disc has no folder of that name. Two different motions whose words hash alike stop the conversion rather than
share a file.

## 3. Playing it

`CreateAnimeDataEX` takes a motion's lists from `MotionRecordsOf`:

- `DC_GLTF_MOTIONS=1`: from its glTF, where its entry names one and it reads whole; from its records otherwise.
- `DC_GLTF_MOTIONS_CHECK=1`: every motion loaded is read both ways and compared, channel by channel and key by key; the first
  difference of each motion is said, and the counts at exit ("standard motions check: N loads the same as their records, ...").
  The records are what's played, unless `DC_GLTF_MOTIONS=1` too.

Weights and bind poses stay records (section 5, slice 3). A motion without channels has no file; the game plays its records.

A motion's file is trusted as `motion_records.bin` is: the reader refuses a file it can't place whole, but the frames and targets its
rows name are the game's to index with (`AnimeDataInit`, `MotionProc`), unchecked against the model, as for the records today. A
datapack's own motion would need them bounded first (slice 2).

## 4. Measured

PAL disc, 2026-12-05, commit a7a0de9c with this change, set up by the launcher (`noktus-launcher --setup <disc>`):

- **Every motion, word for word.** All 2,467 `.mot` sources with records (`models.json`'s 1,967 animations and 500 motion channels) name one of
  1,698 files, and each file read by the game's reader is its sources' records in `motion_records.bin`, every channel and key
  (`StandardMotions.EveryMotionInTheDataIsItsRecords`, with `DC_MODEL_DATA` naming a folder holding the data's `models.json`,
  `motion_records.bin` and `motions/`; 10 seconds for all of them). A decoder written apart from the game's, in Python from this
  document alone, agrees.
- **Standard.** fastgltf (the loader the game reads models with) loads every file whole and finds nothing wrong with it against the
  specification (`fastgltf::validate`).
- **What's glTF's.** 54,187 channels are glTF animation channels: every rotation, scale and translation channel on the disc. 17,215
  keep the game's words: 11,709 vertices', 4,891 materials' alphas, 562 cameras' and 53 visibility channels. 57 files keep key words,
  48 fourths.
- **Size.** The files take 166.8 MB (24.4 MB of JSON, 142.4 MB of binary), against 363.0 MB for `motion_records.bin`, which holds
  each source's copy; the data grew by 167 MB, as nothing is removed in slice 1.
- **Nothing reads the copies slice 2 would remove.** `retail_channels` (390 MB of the `.game.json` documents) is written by both
  converters (`convert/models.cpp`, Kazarov's `models.rs`) and read by neither, nor by the game; the game's glTF readers pass animations
  over (`data/model_meshes.cpp`, `data/pack_models.cpp`), so the per-action clips (203 MB of the bundles' buffers) are read only by
  `export-model` (a code search, 2026-12-05).

- **The tour.** All 1,385 shots, records against `DC_GLTF_MOTIONS=1` (seed 1234, 2026-12-06): 1,384 pictures identical. The
  one other, `d5_f006` walking at frame 1,144 (31% of the picture), is that shot's own: it changes by 30 to 52% between runs in five
  earlier tours of changes that don't touch motions, one of them a build against itself with only `DC_ROUTE_C_CHECK=1` added.
- **The check, everywhere.** Every stop of the tour run again with `DC_GLTF_MOTIONS_CHECK=1` (and `DC_GLTF_MOTIONS=1`): every run
  printed its count, and 26,241 motion loads read the same both ways, none different, none without a glTF read; no file was refused.

- **Slice 2, counted** (2026-12-05, the same data). The motions' records take 321.8 MB of `motion_records.bin` (weights and bind poses
  41.3 MB); `retail_channels` 389.8 MB of 1,069 `.game.json` documents; the bundles' per-action clips 202.6 MB of buffer views only
  their accessors use, and about 150.7 MB of JSON (the animations and those accessors, written compactly). Data made from the same
  setup without the first two (the motions' entries without `records`, the weights' and bind poses' moved up; every `.game.json`
  without `retail_channels`) is a 3.85 GB `data.zip` against 4.57 GB, 711 MB less; with the clips too it would be about 1.06 GB less,
  some 0.9 GB under today's data without the motions' files. On it, a build whose `MotionRecordsOf` plays a motion's glTF where its
  entry has no records ran the whole tour (1,385 shots, seed 1234, 2026-12-06) against today's build on today's data: every picture
  identical.

## 5. Slices

1. **The files, beside the records** (built). The converter writes `motions/*.glb` and names them in `models.json`; the game plays
   them behind `DC_GLTF_MOTIONS=1`, compares them behind `DC_GLTF_MOTIONS_CHECK=1`. Nothing is removed.
2. **The copies leave** (proposed, for the owner). With the files the game's own: `motion_records.bin` keeps weights and bind poses
   only; the `.game.json`'s `retail_channels` and the bundles' per-action clips give way to the motions' files, and `export-model`
   cuts an action's clip from its motion when it exports (the frames are the action's, from the configuration). The size this takes
   off is in section 4.
3. **Weights and bind poses** (proposed, with the model work). They belong to the skins: glTF's own joints, weights and inverse bind
   matrices, read back as the game's words in the same way.
4. **On by default** after the owner's look, and the records' reader removed with the switch.

## 6. To verify

- **glTF validity.** fastgltf's validation passes on every file (section 4); the Khronos validator hasn't been run on them.
- **Tools.** Whether Blender imports a motion's `.glb` usefully on its own (nodes without meshes) hasn't been tried; slice 2's
  `export-model` puts a motion on its model, which is what a modder opens.
- **Load time.** Each load parses its file's JSON where the records were a single read: all 1,698 read in 10 seconds with fastgltf's
  check besides, so a few milliseconds a load at most; not timed apart in the tour.
- **Slice 2 in full.** The clips' removal by the converter, and `export-model`'s clips cut from the motions (the tour on data without
  the other two copies is in section 4).
- **Datapacks.** A pack's own `.mot` (not the bytes converted) is read by name as today (`model_index::ByName` says so); a pack
  replacing a motion by its glTF is slice 2's.
