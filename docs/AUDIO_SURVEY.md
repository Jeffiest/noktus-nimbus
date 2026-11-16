# Dark Cloud audio survey (AUDIO_PLAN.md slice 0)

Read-only survey, 2026-11-15, Chronicle branch `noktus` (797f7496), Kazarov as pinned in `tools/kazarov`.
Paths are relative to `/mnt/Home/GitHub/Chronicle` unless they start with `noktus-nimbus/`.
Call counts are grep counts of `Name(` (outside the defining file, tests excluded) and can include a stray local
declaration; they are given as "port (retail)" where the two differ. Data counts were taken on the user's
extracted PAL data (`~/.var/app/org.themoonpeople.Chronicle/data/chronicle/data`, read only): counts and settings
only, no content.

The short version: Dark Cloud has **no audio streams at all**. Every sound is the SPU2 synth playing sample banks:
music and ambience as SQ sequences, effects and character voices as "hardware-synth" effect key-ons. The game reaches
the IOP only through `CSound` (`ps2/src/sound.cpp`, 106 `sceSd*`/`sceMSIn*`/`ezMidi*` references, the only unit that
does). Kazarov's `audio::Mixer` stands in for the IOP's driver stack (EZMIDI + MODMIDI + MODHSYN + LIBSD), and
Chronicle's `port/src/game/sound.cpp` replaces `CSound` on it.

---

## 1. Every retail sound call

### 1.1 The layers

| Layer | Where | What it is |
|---|---|---|
| `Snd*` (about 70 functions) | `ps2/src/snd.cpp`, port copy `port/src/game/snd.cpp:1702-2900` | Dark Cloud's own sound manager: set loading, BGM state machine and fades, effect tables, positions, effect "sequences" (timed SEs), ambient, voices, special sets. Pure game logic over `CSound`. |
| `CSound` (33 members incl. overloads, one global `CSnd`) | `ps2/include/sound.hpp:126-454`, retail `ps2/src/sound.cpp`, port `port/src/game/sound.cpp` | Sony-driver client: bank/sequence transfer to SPU/IOP RAM, `ezMidi` RPC commands per MIDI port, effect messages through `sceMSIn` (MIDI stream input), reverb through `sceSdRemote`. |
| IOP modules | on the disc (`MODULES/EZMIDI.IRX`, `MODMIDI.IRX`, `MODHSYN.IRX`, `LIBSD.IRX`, per `docs/PC.md:1090-1092`) | 16 MIDI ports, SQ sequencer, hardware synth over the SPU2's 48 voices, reverb. |

Retail `CSound` evidence: `SetReverb` writes `sceSdEffectAttr` mode | `SD_REV_MODE_CLEAR_WA`, EVOL = `depth << 8`, MVOL
0x3FFF, effect work-area end `0x1FFFFF - (core << 17)` (`ps2/src/sound.cpp:74-89`, `set_spu` 97-124); `SE_Play` puts a
program change and three HS messages (F9 volume, F9 pan, FD 10 key-on with program/voice/velocity) into a per-port
MSIN buffer (`ps2/src/sound.cpp:579-629`); `Step` advances nine fades and copies the six 0x200-byte MSIN buffers to the
IOP once per frame (`ps2/src/sound.cpp:814-976`); `Stop`/`SetVol`/`SetStereoMode` are `ezMidi(0x20+port)`,
`ezMidi(0xB0+port, vol)`, `ezMidi(0xC0, mode)` (`ps2/src/sound.cpp:978-989`).

### 1.2 `Snd*` functions and how often the game calls them

Counts outside `snd.cpp`, port (retail):

| Group | Functions and call sites |
|---|---|
| System | `SndInit` 1 (port only, `port/src/app/gameloop.cpp:1113`), `SndInitialize` 5 (1), `SndExit` 5 (3), `SndStep` 13, `SndSetReadBuffer` 3, `SndSyncBG` 2, `SndInitSeTable` 1, `SndSetCamera` 6 |
| Music (port 0) | `SndBgmPlay` 13 (12), `SndBgmStop` 12, `SndBgmLoad` 9 (8), `SndBgmFadeOut` 8, `SndBgmInit` 7 (6), `SndSetBgmVol` 6, `SndGetBgmVol` 5, `SndBgmLoadBG` 4, `SndSetBgmVolf` 3, `SndGetBgmNo` 3, `SndBgmRePlay` 3, `SndBgmFadeOutStop` 3, `SndBgmFadeIn` 3, `SndBgmSyncBG` 2, `SndBgmDisable` 2, one each of `SndBgmPause`, `SndBgmCheck`, `SndCheckFade`, `SndGetDefaultBgmVol`, `SndGetBgmDisableFlag` |
| Effects | `SndSePlay` 190 (189), `SndSeStop` 11, `SndSetSeVolf` 10, `SndStopAllSe` 9, `SndSetSePanf` 8, `SndSetSeVol` 5, `SndSoundLoad` 5, `SndSoundLoadBG` 1, `SndGetNowSetNo` 1; `SndGetVolf`/`SndGetPanf` internal |
| Positioned | `SndGetVolPan` 12, positional `SndSePlay` 8 (9), `SndPlayFootSound` 6 (4) — see 1.6 |
| Effect sequences | `SndSeSeqPlayStop` 7, `SndSeSeqAllStop` 1 (2); `SndSeSeqInit`/`SndSeSeqStep` internal |
| Ambient (port 1) | `SndAmbientPlay` 5, `SndAmbientStop` 5, `SndAmbientSetVolf` 4, `SndAmbientSetVol` 1 (2) |
| Voices (port 11) | `SndVoiceLoad` 3, `SndVoiceLoadBG` 2, `SndVoiceSyncBG` 1 |
| Special sets (port 12) | `SndSPSePlay` 9, `SndSPSeLoadBG` 7, `SndSPSeSyncBG` 7, `SndSPSeLoad` 3, one each of `SndSPSeStop`, `SndSetSPSeVolf`, `SndSetSPSePanf` |

Wrappers that multiply these: `ComMenuSePlay` (`port/src/game/menu_draw.cpp:507`, `SndSePlay(sound, -1, 0)`) has
**393 calls in the port (332 retail)**, the extra 61 from the port's UI framework and mouse code
(`port/src/ui/framework/dialogs.cpp:209-431`, `port/src/ui/menu_mouse.cpp`, `port/src/ui/name_mouse.cpp`); `EdSePlay`
6 (`port/src/game/editloop3.cpp:2807`); `EdPlaySoundSrc` (town sources, below); `TiPlayVolSE`
(`port/src/game/title/tisound.cpp:11`); `OpPlayVolPanSE`/`OpSetVolPanSE` (`port/src/game/title/opening.cpp:986-1010`).
Event scripts reach sound through ~26 opcodes in `port/src/game/editloop3.cpp:7770-7990` (`_LOAD_SOUND_SET`,
`_LOAD_VOICE_SET`, `_LOAD_BGM`, `_PLAY_BGM`, `_BGM_FADE_IN/OUT`, `_PLAY_AMB_BGM`, `_PLAY_SE` with optional position
7889-7919, `_SET_SPECIAL_SE_VOL` with position 7956-7978, `_LOAD_SND_SYNC`, ...).

### 1.3 Direct `CSnd` calls outside `snd.cpp`

All in the title, opening and two settings sites (`port/src/game/title/{titleloop,opening,op_a,op_b,op_c,op_d,tisound}.cpp`,
`game/main.cpp`, `game/memcard.cpp`, `options/menu_option.cpp`): `SetVol` 54, `SetReverb` 18, `SQ_Play` 10, `Fade` 10,
`LoadSoundFileFromPack` 9, `Stop` 8, `StopVoice` 5, `Step` 5, `SE_Play` 5, `SE_Stop` 4, `GetSeNo` 4, `GetSeInfTbl` 4,
`SetStereoMode` 3, `SQ_RePlay` 2, `GetMidiState` 2, `SE_SetVol` 1, `SE_SetPan` 1, `LoadSqInf` 1, `LoadSeInf` 1. The
opening runs its own fades on SE ports (`Fade` routes, `port/src/game/sound.cpp:74-84`). Anything that replaces `CSound`
must keep these working or the title/opening units change too.

### 1.4 How an effect is addressed

- `SndSePlay(se_no, vol, voice)` looks up a 6-byte row `SND_SE_INFO {s8 bank, s8 prog, s8 unk, s8 port, s16 vol_no}`
  (`ps2/include/snd.hpp:722-731`) through `GetSeInfo` (`port/src/game/snd.cpp:2272-2300`): numbers 100-299 come from the
  basic table the set's `.cfg TABLE` picks (`geo` = towns, `dun` = dungeons, 199 rows each), 300-399 from the chapter table
  `cap_se_info[se_table_type]` (46 tables), 400-499 from the current voice set's table (7 tables), everything else from the
  fixed `se_info[2801]`. Special sets have their own `special_se_info[65]` (`GetSPInfo`, 2777). The tables are compiled
  into the game (`port/src/game/snd.cpp:48-1677`), not disc files.
- The row's `bank` is sent as a **program change** (`0xC0 | bank<<8`) and its `prog` as the FD key-on's id
  (`port/src/game/sound.cpp:614-622`); Kazarov resolves the id as a key into that program's splits, else as a split index
  (`tools/kazarov/src/cpp/audio/mixer.cpp:497-527`). `vol_no` indexes `setbl` (`CSound::GetSeNo`, resolved at boot by
  `SndInitSeTable`, `port/src/game/snd.cpp:1967-1996`) for the default volume.
- The `voice` argument is an **instance number**, not a hardware voice: a voice is identified by (port, program, id,
  number); a new key-on with the same tuple releases the old one, and `SE_SetVol`/`SE_SetPan`/`SE_Stop` act on every voice
  with that tuple (`mixer.cpp:312-328, 500-503`).
- Port per row (`port`, default 14). `SndSePlay` with `vol < 0` uses the table volume, otherwise an explicit 0-127
  (`port/src/game/snd.cpp:2412-2431`).

Ports, slots and banks (`port/src/game/sound.cpp:98-114, 191-275, 455-482`; `ps2/include/sound.hpp:9-19`):

| MIDI port | Use | Bank slot (member's 6th letter) | Sequences | Attribute |
|---|---|---|---|---|
| 0 BGM | music | a | slot a (`bgmN`) | 0x3020 |
| 1 AMBIENT | ambient loops (sequences) | e (freed with c) | slot e | 0x3060 |
| 2 UNK_2 | no caller | i | slot i | 0x3050 |
| 10 UNK_A | effects; also any invalid port | g (freed with i) | | 0x3040 |
| 11 UNK_B | character voices | s | | 0x3090 |
| 12 SE_SPECIAL | special sets (menus, battle, fishing) | q | | 0x3090 |
| 13 UNK_D | effects | m | | 0x3080 |
| 14 SE_DEFAULT | default effect port | i | | 0x3040 |
| 15 SE_TITLE | effects (title, sets) | c | | 0x3070 |

The attribute is stored by `Mixer::SetAttribute` but **never read** by Kazarov's mixer (`mixer.cpp:201-215` only).
Samples pin themselves to an SPU core by bits 4-5 of their attribute: on the disc, slot-a (music) samples are core 0 and
every effect/ambient/voice slot is core 1 (sample count per slot from the published banks: slot a 1,363 core 0; slots c/e/g/i/m/q/s 1,463 core 1,
11 "either" in g and i, 2 core 0 in e). So music has core 0's 24 voices and its reverb, everything else shares core 1's 24.

### 1.5 Timing on the game side

`SndStep` (13 call sites, once per game tick in each loop: `port/src/game/editloop.cpp:634`, `dun/gameloop.cpp:1984`,
`eastking.cpp:330`, `title/rushmovi.cpp:276-294`, ...) runs the BGM fade (`SndBgmFadeInOut`), the effect sequences
(`SndSeSeqStep`: start on step 0, stop after `length` ticks) and `CSnd.Step` (port fades and the effect-message flush,
`port/src/game/sound.cpp:682-708`). So fades, timed SEs and all effect key-ons are quantised to game ticks;
`SndBgmFadeOutStop` blocks 10 ticks on `sceGsSyncV` (`port/src/game/snd.cpp:2160-2172`). Music sequences run on the
audio clock (section 5).

### 1.6 Positions and the listener

- **Listener:** `SndSetCamera(CCamera*)` / `SndSetCamera(pos, dir)` copy the camera's position and direction
  (`port/src/game/snd.cpp:2020-2028`). Callers: `dun/gameloop.cpp:2214`, `editloop.cpp:1472`, `edit.cpp:1459`,
  `edit_in.cpp:519`, `title/opening.cpp:791`, `title/rushmovi.cpp:579`. Only position and a forward vector are kept; no up
  vector.
- **`SndGetVolPan(vol, pan, pos, near, far)`** (`port/src/game/snd.cpp:2538-2577`, retail `ps2/src/snd.cpp:1142`):
  volume linear from 1 at `near` to 0 at `far`; forward flattened to XZ; `side = -dot(normalize(pos-cam), right)`;
  `pan = 0.7 * sign * side^4`; `vol *= (0.7 + 0.3|pan|) * 1.4` (can exceed 1; `SndGetVolf` clamps to 127). Front/back is
  computed and discarded. 12 external callers:
  - towns, `edit.cpp:1532, 1556`: per-part map sound sources and rivers are **merged** into at most 4 looping effects
    (`sound_src[4]`, up to 16 contributions each); `EdPlaySoundSrc` (`edit.cpp:1305-1360`) sums the volumes and takes a
    volume-weighted mean pan, then `SndSetSeVolf`/`SndSetSePanf`.
  - dungeons, `dungeonmap.cpp:553, 982, 1087, 1288, 1304`: torches' crackle, drips, hiss, town noise from **the nearest**
    source only; the loops were started at volume 0 on entry (`dun/gameloop.cpp:1712-1730`).
  - monsters, `monstorunit.cpp:747, 759`: monster SEs are keyed on at table volume then set to vol/pan in the same tick;
    the timed ones use instance `current_monster * 2`, the others instance 0, so **two monsters with the same sound share
    one instance** and its pan.
  - opening, `title/opening.cpp:990, 1006` (direct `CSnd.SE_Play`/`SE_SetPan`); event script `_SET_SPECIAL_SE_VOL`
    (`editloop3.cpp:7974`, special set).
- **Positional `SndSePlay(se, pos, near, far)`** (`snd.cpp:2452-2466`, defaults near 20, far 500): 8 sites in the port —
  `title/rushmovi.cpp:700, 732, 756`, `editloop3.cpp:7907` (`_PLAY_SE`), fishing `fishing/angler.cpp:220, 224, 260`,
  `ebattle.cpp:2169` (retail had 9, five fishing ones in `ps2/src/ebattle.cpp:2356-2747`).
- **`SndPlayFootSound(kind, foot, pos)`** (`snd.cpp:2527-2536`): se `500 + 4*kind + (foot>0)`, near 50, far 300.
  6 sites: `character.cpp:533, 552`, `ebattle.cpp:1373, 2203, 2207`, `dun/movechara.cpp:2171`.
- Pans that are not positions: `SndSePlay(se, vol, pan, voice)` is file-local to `snd.cpp`; `EdSePlay(sound, pan)` passes
  a volume, not a pan (`editloop3.cpp:2807-2813`); `TiPlayVolSE` plays centred.

Implication for real 5.1/7.1: positions reach the bridge in only three functions plus `SndGetVolPan`, but in three of
the five caller families the game has already reduced several emitters to one (town merge, dungeon nearest, shared
monster instance). A per-emitter surround needs either those callers changed (game code, Chronicle) or Noktus emitters
keyed by the effect instance tuple with the position last set for it.

---

## 2. Where the calls land today

### 2.1 Chronicle's bridge

There is no `port/include/stubs`; the sound headers are the port's game copies `port/include/game/snd.hpp`,
`sound.hpp`, `sound_effect.h` (named SE ids), `title/tisound.hpp`.

| File | Role |
|---|---|
| `port/src/game/snd.cpp` | Retail `Snd*` logic kept as is, plus `ReadSoundInfo` reading published `.cfg` settings first (1805-1832). |
| `port/src/game/sound.cpp` | `CSound` on `audio::DefaultMixer()`: slot loaders that keep retail's SPU address bookkeeping and freeing rules (191-275), `LoadSoundFileFromPack` walking a load list and taking published banks/sequences (377-485), tables (522-573), `Init` starts the output if needed (575-599), effect messages queued and flushed in `Step` (614-708), `SetStereoMode` reads `config.json` not the save (722-726), `LoadHdBd_*`/`LoadSeq_*` stubs returning -1 (728-772). |
| `port/src/game/gameutil.cpp:50-100` | `ezMidi`/`ezMidiInit`/`ezTransToIOP` answered on the mixer for anything that still sends them (no caller found besides retail paths `CSound` no longer takes). |
| `port/src/sound/published.{hpp,cpp}` | Finds a pack's `*.sound.json` list, loads bank/sequence JSON through Kazarov (`Bank::CreateFromJsonCandidates`, `SqFile::CreateFromJson`, 124-134), datapacks first. |
| `port/src/platform/audio_output.{hpp,cpp}` | Chronicle's copy of Kazarov's SDL3 output with a silent LFE; Kazarov's `platform/audio.cpp` is filtered out of `dc_host` (`port/CMakeLists.txt:62-64`). |
| `port/src/main.cpp` | `SoundtrackEnsure` (735), master gain + surround + `AudioOutputStart(DefaultMixer().Rate(), RenderAudio)` (804-806), live config changes (517-518), `AudioOutputStop` (860), `DC_BGM_TEST` (356-377). |
| `port/src/options/rows.cpp:914-921`, `platform/config.cpp:328-386, 730-752, 889-891` | Audio options and keys. |

### 2.2 Kazarov's audio surface Chronicle uses (what Noktus must offer, or the bridge must absorb)

Engine (`tools/kazarov/include/audio/mixer.hpp`):

- `audio::DefaultMixer()` singleton, `Rate()`, `Render(float*, frames)` (interleaved stereo float).
- Per port (16): `BindBank(port, bank)`, `SetSequence`, `SetStream` (soundtrack), `Rewind(port, song)`, `Play`, `Stop`
  (stop + release voices), `IsPlaying` (ezMidi only), `SetVolume`/`Volume` (0-256), `SetAttribute`.
- `ShortMessage(port, packed)` (program change for effects), `HsMessage(port, bytes)` (F9 volume/pan, FD 10 key on/off,
  FD 00 volume, FD 01 pan, FD 02 pitch).
- `KeyOffCore(core)` (`StopVoice`), `SetReverb(core, mode, depth)`, `SetStereo(bool)` (mono option),
  `SetMasterGain(float)`, `kPorts`.
- Unused by Chronicle: `BindBank(port, bank_no, …)` (CC0 bank select, 128 banks), `SetPendingStream`,
  `SetReverbEnabled`, `SetCoreVolume`, `Add/RemoveStreamChannel`, `ActiveVoices`, `Reset`.

Data: `audio::Bank::Create(hd, bd)` (raw fallback), `Bank::CreateFromJsonCandidates` (published), `Bank::Header()`
(trace only); `audio::SqFile::Create(sq)`, `SqFile::CreateFromJson`, `Songs()`. Tests also use `HdBank`, `HdProgram`,
`HdSplit`, `HdSample`, `Layer`, `SqReader`, `SqEventKind`, `DecodeVag`, `kVag*` flags, `kChunk*`
(`port/src/tests/sound_publish_test.cpp`, `retail_audio_test.cpp`).

Extras: `audio::SoundtrackFor(name)`, `SoundtrackEnsure()`; `audio::Trace`/`TraceEnabled`; `audio::WavWriter`.

Platform: `AudioOutputStart/Stop/Running/Pause`, `AudioSetSurround` (declared in
`tools/kazarov/include/platform/audio.hpp`, implemented by Chronicle); `AudioOutputPause` is called by Kazarov's window
on mobile background events (`tools/kazarov/src/cpp/platform/window.cpp:61-79`); headless sets SDL's dummy audio driver
(`window.cpp:136`); `ClockTickCount/ClockTickRate/ClockAddPumpHook` (WAV capture); `SettingsEnv`; `SettingsGet().soundtrack`.

Converter (extraction, not runtime): `kazarov::audio_publish_bank`, `audio_publish_sequence` from Rust
`tools/kazarov/src/rust/audio.rs:252-262`, called by `tools/dcdata/main.cpp:363-370` (`PublishSound`, 412).

---

## 3. The data

### 3.1 Formats

- **HD/BD banks** (Sony `SCEIHead`/`Prog`/`Sset`/`Smpl`/`Vagi`): programs, splits (key range, bend range, transpose,
  detune in 1/128 semitone, volume, pan), sample sets (velocity range and one of six velocity curves), samples (VAG,
  base note, detune, pan, volume, ADSR1/ADSR2, SPU attribute), VAG offsets and rates
  (`tools/kazarov/include/audio/hdbank.hpp`, `docs/PC.md:1103-1116`). BD = VAG ADPCM (`vag.hpp`).
- **SQ sequences**: SMF-like, division 480, Sony note-off with note only, NRPN 0/1 loop markers; every disc sequence has
  one endless loop (`docs/PC.md:1094-1102`, `tools/kazarov/include/audio/sequencer.hpp:20-26`).
- **Published** (by `dcdata`, ChronicleTwo's `docs/PORT_AUDIO_FORMAT.md` format): `bank.json` (`kind: bank`,
  `schema_version`) + `samples/N.wav` (16-bit mono), sequence JSON, `*.sound.json` (`kind: sound_pack`) per pack, and
  `sqtbl.json`/`setbl.json` (`docs/AUDIO_FRAMEWORK.md`).

### 3.2 Counts (PAL, published data)

| | |
|---|---|
| `.snd` packs | 218: `sound/bgm` 57, `sound/set` 62, `sound/special` 62, `sound/voice` 7, `sound/sound_set` 29, `opdat/dungeon/o1bbgm.snd` 1 |
| `.pak` packs carrying sound | 13: `titledat/title{,_eu,_f,_g,_i,_s}.pak`, `opdat/{norn,norn2(majin,norn2b),norn4(seirei,seirei2),dungeon}` |
| Load lists | 231; with a `.cfg`: bgm 54 of 57, set 62 of 62, sound_set 29; none for special, voice, paks |
| Distinct banks | 230 `bank.json`, 2,800 samples, about 96.6 M frames (about 193 MB as 16-bit WAV, ~47 min) |
| Sample rates | 18,430 to 44,100 Hz; 1,234 at ~22.05 kHz, 1,566 at ~44.1 kHz (many odd rates like 44,068: tuning baked into the rate) |
| Sequences | 94 distinct members; `sqtbl` 94 rows (cap 400); `setbl` 2,976 rows (cap 3,000) |
| Bank loads by slot | a 69, c 93, e 83, g 50, i 103, m 104, q 52, s 7; sequence loads a 81, e 136 |
| Unreferenced | `sound/sound_set/*.snd` and loose `sound/battle/{d01,d02,public}` HD/BD/SQ: no code names them (`GetSetFileNames` only builds `sound/{bgm,set,voice,special}/…`, `port/src/game/snd.cpp:1784-1789`) |

No `.pss`/`.sfd`/`.vb`/`.str` exist in the data and retail has no streaming code (no `sceSdBlockTrans`, no `sceMpeg`):
**there is no streamed music, no streamed voice, and no FMV sound**. The "rush movie" and the opening are real-time
scenes playing sequences and effects. The only stream in Chronicle is the custom soundtrack.

### 3.3 Loading per mode

Every set load reads the whole `.snd` into a buffer (`LoadFile2` or `LoadFileBG` + `*SyncBG`), then
`CSnd.LoadSoundFileFromPack("<set>.txt")` loads each listed member into its slot (published documents preferred) and
`ReadSoundInfo` applies the `.cfg` (`port/src/game/snd.cpp:2037-2050, 2323-2341, 2722-2729, 2799-2806`). Banks are
decoded to PCM and the WAVs read synchronously on the game thread inside that call (2,800 sample files in all, one
file open each; relevant to the Windows antivirus hitches).

| Mode | Loads |
|---|---|
| Boot | `CSnd.LoadSeInf("sound/tbl/setbl.txt")`, `LoadSqInf("sound/tbl/sqtbl.txt")` (`port/src/game/main.cpp:224-225`), `SndInitSeTable`; `SndInit` → `CSnd.Init(0,0,0,0)`: both reverbs off (`snd.cpp:1914-1920`). |
| Title | reverb core 0 = 4/5, core 1 off; `title.txt` from `titledat/title*.pak` (`title/titleloop.cpp:200-202`); 4/40 later (501). |
| Opening | `opdat` paks, lists `o01a`…`o04c`, reverb set directly per scene (`title/op_a.cpp:153-155, 1058`, `op_b.cpp:539-541`, `op_c.cpp:387-389, 785-787`, `op_d.cpp:249, 363-365, 493-495, 728-739`). |
| Town | `SndBgmLoad(map bgm)` + `SndSoundLoad(map SOUND_SET)` from the map script (`editloop.cpp:1025-1058`, tag `editmapscript.cpp:348, 1684`), BGM volume by time of day (`EdSetBgmVol`), ambient `edit.cpp:1211`, map sound sources `EdInitSoundSrc`/`EdPlaySoundSrc`. |
| Dungeon | `SndBgmLoad(map+100)`, `SndSoundLoad(map+100)`, per-dungeon ambient SE loops at volume 0, `SndAmbientPlay(0)` (`dun/gameloop.cpp:1706-1730`), `SndVoiceLoad(0)` (3765). |
| Events / cutscenes | script opcodes (`editloop3.cpp:7778-7935`): background loads of sound, voice, BGM and special sets, then `_LOAD_SND_SYNC` → `SndSyncBG`. |
| Battle / menus | special sets: `btitem.cpp:279, 520, 705, 1128` (sets 2, 1, 8), `ebattle.cpp:574` (fanfare), `weaponlevelup.cpp:228`, `btsysscript.cpp:832, 873` (0x1B), `fishing.cpp:141` (0x2F); voices `btitem.cpp:136` (current character), `menu_misc.cpp:1137` (character change). |
| Attract demo | `rushmovi.cpp:217-223`: `SndSoundLoad(309)`, `SndAmbientPlay(0)`, `SndVoiceLoad(0)`, `SndBgmLoad(25)`. |
| East King | BGM swapped in the background (`eastking.cpp:235, 278`). |

Retail SPU RAM layout the bridge still mirrors (`port/src/game/sound.cpp:586`): slot a at 0x5010, c/e at 0x7D010, g/i/m
at 0x16E900 (growing down), q 0x18AE20, s 0x1B6D40; reverb work areas at the top. Its replacement rules are behaviour,
not memory: loading c frees e and stops ports 1/15; loading i frees g and stops ports 2/14 (`sound.cpp:203-262`).

### 3.4 Reverb per scene (`.cfg` `REVERBE <mode>, <depth>` and `TABLE <basic>, <chapter>`)

`LoadSoundInfo` reads two tags (`port/src/game/snd.cpp:1679-1712`). A BGM list's `REVERBE` goes to **core 0**, a set
list's to **core 1** (`snd.cpp:2045-2048, 2335-2339`); a list without `.cfg` leaves the previous reverb in place.
Modes are SCE `SD_REV_MODE_*` (0 off, 1 room, 2 studio A, 3 studio B, 4 studio C, 5 hall, 6 space, 7 echo, 8 delay, 9 pipe).

| Lists | Settings found |
|---|---|
| BGM (54 with `.cfg`) | studio C (4) at depth 0-80, mostly 40 (12) and 50 (11); studio B (3) at 20 and 30 once each |
| Sets (62) | studio A (2) depth 3 (14 lists, all with basic table 0, the towns' `geo`); studio C (4) at depths 3-40 (dungeons and chapters, `TABLE 0` or `1`) |
| `sound_set` (unreferenced) | 2/3, 4/40, 4/50 |
| Title/opening (direct) | core 0: 4/5, 4/30, 4/40, 4/50, 4/80, 3/20; core 1: 0/0, 2/5, 4/5, 4/60 |

Modes 1 and 5-9 are never used by Dark Cloud. `TABLE`'s first number picks `geo`/`dun` (0/1), the second the chapter
table (0-65 in use).

---

## 4. Kazarov beyond the PS2, and the PS2 beyond Kazarov

### 4.1 What Kazarov (and Chronicle's copy) adds

- **Surround upmix** of the finished stereo to 5.1: fronts ×0.85, centre = mid ×0.7, rears = side delayed 12 ms and
  low-passed at 7 kHz, opposite polarity; Kazarov's LFE = 120 Hz low-pass of mid
  (`tools/kazarov/src/cpp/platform/audio.cpp:28-66`), Chronicle's LFE silent (`port/src/platform/audio_output.hpp:15-53`).
- **Resampling to the device**: the mixer renders at 48 kHz; SDL3's `SDL_AudioStream` converts to whatever the device
  runs (no rate is negotiated). Voices are resampled with 4-point Catmull-Rom (`synth.cpp:172-178`); soundtrack
  recordings linearly (`mixer.cpp:617-652`).
- **WAV capture** `<prefix>_AUDIO_WAV`: no device; mixer pulled on the game thread from a clock pump hook, N ticks →
  N/tick_rate seconds, 16-bit stereo (`audio_output.cpp:106-144`).
- **Custom soundtrack**: WAV/FLAC/Ogg decoded on a worker, at most 2 recordings / 64 MiB cached, replaces a sequence by
  name with loop points and gain (`tools/kazarov/include/audio/soundtrack.hpp`, `track_cache.hpp`, `pcm.hpp`).
- **Published data** read from JSON/WAV with datapack override; raw HD/BD/SQ fallback.
- **Gain glide**: one-pole ~5 ms smoothing of each voice's left/right gain (`synth.cpp:154-182`).
- **Master gain** (config volume), mono as (L+R)/2 (`mixer.cpp:694-698`), **hard clip** to ±1 (699-701).
- **Trace** `<prefix>_AUDIO_TRACE` of every driver call, channel message, key-on.
- **No memory limits**: banks fully decoded to 16-bit PCM in RAM; effect messages unbounded per tick
  (`std::vector`, `sound.cpp:66`) where retail's MSIN buffers hold 0x1F8 bytes per port per frame
  (`ps2/include/sound.hpp:118-124`).
- Generic extras Chronicle doesn't use: 128-bank CC0 selection, `StreamChannel` PCM channels, pending-stream adoption.

### 4.2 What the PS2 did that Kazarov doesn't

- **Reverb**: Kazarov is a Freeverb-style comb/all-pass approximation, mono-summed input, shapes per mode
  (`tools/kazarov/src/cpp/audio/reverb.cpp:14-108`); the SPU2 runs per-mode register programs on its work area
  (`SD_REV_MODE_CLEAR_WA` clears it on each `SetReverb`, `ps2/src/sound.cpp:79`; Kazarov only rebuilds on a mode change).
  Only studio A/B/C matter for Dark Cloud (3.4).
- **Core 0 into core 1**, core 1's master volume over everything (MVOL 0x3FFF written per core,
  `ps2/src/sound.cpp:86-87`); Kazarov sums both cores straight to the output (`mixer.cpp:684-689`).
- **Gaussian interpolation** of the SPU2 (Kazarov: Catmull-Rom); no gain glide on hardware.
- Synth features the IOP applies and Kazarov skips (Chronicle's `audio-framework` branch, `docs/AUDIO_FRAMEWORK.md`
  section 2): envelope key follow, LFOs, velocity crossfades, per-key pan follow.
- **Sequencer tick**: Kazarov dispatches events sample-accurately on the audio clock (`sequencer.cpp:38-71`,
  `mixer.cpp:674-678`); the IOP sequencer ran on its own timer tick (resolution not established, see open questions).
- **Effect timing**: retail key-ons reach the IOP once per frame through MSIN and are processed on the IOP's tick; the
  port applies the whole tick's queue at `Step` on the game thread, so key-ons land on the next render block.
- Hardware mono (`ezMidi(0xC0, 0)`), volume register sweeps, output saturation behaviour, voice allocation as the driver
  does it (Kazarov: free, else quietest released, else oldest, per core: `synth.cpp:75-93`).
- Port attributes (0x3020…0x3090) passed to the driver: stored, unused (1.4).

---

## 5. Voices, rates, tick timing, output thread

- **Voices**: 48 = 2 cores × 24 (`tools/kazarov/include/audio/synth.hpp:11-15`); per key-on up to 8 layers
  (`mixer.hpp:139`). Music on core 0, all effects/ambient/voices on core 1 (1.4), so the game expects 24 voices for each.
- **Rates**: mixer and SPU envelope/pitch reference 48 kHz (`kSpuRate`); pitch capped at 0x3FFF/4096 (`synth.hpp:12`);
  envelope ticks at 48 kHz whatever the output rate (`synth.cpp:148-166`); samples 18.4-44.1 kHz (3.2).
- **Sequencer**: SQ deltas × tempo / division converted to output samples (`sequencer.cpp:41`); `Render` cuts its
  256-frame blocks at the next due event (`mixer.cpp:658-679`), so events are sample-accurate. Tempo default 500000 µs,
  division 480.
- **Game tick**: `game.tick_rate` default 60 (`tools/kazarov/include/platform/settings.hpp:50`, `docs/PC.md:157`);
  fades, timed SEs and effect messages advance per tick (1.5).
- **Output thread**: SDL3 `SDL_OpenAudioDeviceStream` float32, 2 or 6 channels at 48 kHz, callback `Feed` on SDL's audio
  thread pulls `Mixer::Render` in 1,024-frame chunks (`audio_output.cpp:89-104, 148-176`); no buffer-size hint, so latency is
  SDL's default. Surround switches live by changing the stream's source format under its lock (178-195). `Mixer` has one
  mutex taken by every game-thread call and held for each whole `Render` (`mixer.cpp:655`), so a game call can wait up
  to a chunk. Headless uses SDL's dummy driver; `DC_AUDIO_WAV` pulls on the game thread instead.

---

## 6. Settings and environment

| Setting | Effect |
|---|---|
| `audio.master_volume` 0-1 | `Mixer::SetMasterGain` (`port/src/main.cpp:517, 804`; `config.cpp:737-742`) |
| `audio.sound` `mono`/`stereo`/`surround` | mono → `Mixer::SetStereo(false)` via `CSound::SetStereoMode`, which ignores the save's own stereo flag (`sound.cpp:722-726`, callers `memcard.cpp:2823-2825`, `options/menu_option.cpp:144`); surround → `AudioSetSurround(true)` (`config.cpp:328-386, 749-752`); older `audio.surround` bool still read (734-735) |
| `audio.soundtrack` `ps2`/`custom` | `SettingsGet().soundtrack` gates `SoundtrackFor` (`config.cpp:730-731`, `soundtrack.cpp:78`) |
| `soundtrack/soundtrack.json` | v1 `overrides` keyed by sequence file name (`e01a_a.sq`) → `file`, `gain`, `loop`, `loop_start`, `loop_end` (`docs/SOUNDTRACK.md`); created if missing (`main.cpp:735`) |
| Options screen, Audio page | Volume, Sound, Soundtrack (`port/src/options/rows.cpp:914-921`) |
| `DC_AUDIO=off` | no device (`audio_output.cpp:160-162`) |
| `DC_AUDIO_WAV=<path>` | tick-locked capture, no device (157-159) |
| `DC_AUDIO_TRACE=1` | trace (`tools/kazarov/src/cpp/audio/trace.cpp:13`) |
| `DC_BGM_TEST=set[:track]` | after 150 frames, stop all ports and play a BGM set (`port/src/main.cpp:356-377`) |
| `--headless` | SDL dummy audio driver (`window.cpp:136`) |

The prefix comes from `SettingsSetEnvPrefix("DC")` (`port/src/app/identity.cpp:34`).

---

## Game-specific vs general (for a fresh MIT engine)

**General, belongs in Noktus:** output device (stereo/5.1/7.1, live layout change, pause), mixer with buses and master
volume, WAV capture tick-locked to a caller-supplied clock, sample voices (pitch with the SPU2's 0x3FFF cap, ADSR as the
SPU2 runs it, loops, per-core voice pools and stealing, interpolation), SPU2-style reverb per core and core routing,
an SQ-semantics sequencer (Sony note-off, NRPN loops), the hardware-synth effect message semantics (F9/FD: instance =
port/program/id/number), positional emitters and a listener, PCM stream playback for user recordings, loaders for the
published bank/sequence JSON. ChronicleTwo's data uses the same Sony formats and the same Kazarov mixer
(`docs/AUDIO_FRAMEWORK.md` on `audio-framework`, section 2), so this layer is shared.

**Game-specific, stays in Chronicle's bridge:** the `Snd*` manager and its compiled-in effect tables, `SND_SE_INFO`
numbering, `SndGetVolPan`'s distance/pan curve (also the stereo reference for emitters), set file naming, load lists
and slot letters with their freeing rules, port numbers and the fade route table, `.cfg`/`sqtbl`/`setbl` reading, the
`MIDI_STATE` the title/opening read back, the soundtrack's name keys, the options rows and config keys, and any change
to the callers that merge emitters (town, dungeon, monsters). The extractor's walking of Dark Cloud's packs is
Chronicle's (`tools/dcdata`); the bank/sequence conversion itself is general.

---

## Stale or inconsistent docs noticed

- `docs/PC.md:1124-1127` says WAV capture writes N/50 s and the title at 48 kHz; capture follows `ClockTickRate()`
  (default 60).
- `docs/PC.md:41, 1128` name `AudioRealData` / `audio_real_title_*` tests and `DC_AUDIO_TEST_WAV`; none exist in the tree.
- `tools/kazarov/include/audio/soundtrack.hpp:16-19` documents keys as sequence JSON paths (ChronicleTwo's); Chronicle
  passes the 9-character sequence name (`port/src/game/sound.cpp:332`), as `docs/SOUNDTRACK.md` says.
- `docs/PC.md:876-878` still describes the output as Kazarov's `platform/audio`; Chronicle builds its own copy.

---

## Open questions

1. **IOP sequencer tick**: at what timer resolution MODMIDI dispatched SQ events, and MODHSYN applied effect messages.
   Matters for "timed to the game's tick as the PS2's was" (slice 3). Readable only from the IRX modules; they are not in
   the extracted data (no `*.irx` found).
2. **Core routing**: whether EZMIDI sets core 0's output into core 1's reverb input (the SPU2 mix registers), and the
   exact per-core MVOL/EVOL scaling, as the framework doc already asks.
3. **MSIN buffer overflow**: what `sceMSIn_PutMsg`/`PutHsMsg` do when a port's 0x1F8-byte buffer is full in one frame
   (dropped key-ons would be retail behaviour worth matching or deliberately not).
4. **Pan law and velocity curves**: Kazarov says its linear "near side full, far side to silence at 63" law and its six
   curves were checked against MODHSYN (`docs/PC.md:1111-1116`); no independent evidence in the tree.
5. **Voice stealing** as the driver does it, and whether effects ever exceed core 1's 24 voices in practice (no
   measurement found; `Mixer::ActiveVoices` exists for it).
6. **Emitters that the game merges** (town sources, dungeon nearest-source, shared monster instances): change those
   callers in Chronicle for true per-emitter surround, or accept the merged position? Owner decision.
7. **Port attributes** 0x3020…0x3090: what the driver did with them (unused today).
8. **`sound/sound_set` and `sound/battle`**: confirmed unreferenced by code; is publishing `sound_set` still wanted?
9. **Mono**: hardware mono vs Kazarov's average, and whether the retail save's stereo flag should matter at all.
10. **Converter**: Noktus's own converter replaces `audio_publish_bank/sequence`; is the published format
    (`schema_version` 1, 2,800 WAV files) kept, or do banks become single files to cut file opens on Windows?
