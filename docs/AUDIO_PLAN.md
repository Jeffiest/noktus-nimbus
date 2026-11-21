# Audio plan

Draft, 2026-11-14. Build order step A1, begun once step 7 is done (the owner's decision: [DECISIONS.md](DECISIONS.md), "Scope and stages"). Begun
2026-11-15 with slice 0, the survey: [AUDIO_SURVEY.md](AUDIO_SURVEY.md). Slices from 2 on wait until step 11 is done, then come before step 12
(the owner, 2026-11-16: the lighting is finished first).

## What moves

All of the game's audio, from the output device to the game's sounds and music. Today it all runs in Kazarov's engine inside Chronicle: the PS2
sound library's synthesiser and sequencer playing the disc's sample banks, its mixer, a reverb, music streams, and an output that mixes everything to
stereo and spreads it to 5.1 for surround. Chronicle's game code drives it through the retail sound calls (`Snd*`, `CSound`).

In Noktus it's written fresh, as the renderer was: Kazarov's code and PCSX2's are read to understand what the PS2 did, never copied. Kazarov's audio has
five authors, and Adubbz's permission covers only their own work, never sold, which MIT can't promise ([DECISIONS.md](DECISIONS.md), "Open questions").
Chronicle keeps only a bridge: its replacements of the retail sound calls call Noktus.

## Decisions carried over

From Chronicle's audio framework (`docs/AUDIO_FRAMEWORK.md` r2 on Chronicle's `audio-framework` branch, the owner's decisions of 2026-10-25), unless
the owner changes them:

- **The PS2 is the fidelity target.** The SPU2's effects and reverb are reproduced as closely as possible; changes only where they're improvements.
  Stereo must sound as it does now until fidelity is checked.
- **The synthesiser model stays:** sample banks and sequences played live, not pre-rendered, so reverb follows the scene.
- **Data:** banks as WAV samples with JSON, sequences as JSON, in the format ChronicleTwo uses, made by Noktus's own converter ([DECISIONS.md](DECISIONS.md),
  "Open questions": data rewritten). Banks shared within Dark Cloud's data; effect sequences per game.
- **Real 5.1 and 7.1,** placing each sound from where the game says it is (`SndGetVolPan`'s positions, the positional `SndSePlay`, footsteps, and the
  listener from `SndSetCamera`), not a stereo mix spread afterwards. The owner tests on a 7.1 receiver.
- **Music in surround is "all-channel stereo":** left on the whole left side, right on the whole right, no centre, with the rears decorrelated; a
  "front" choice too.
- **No sound in the bass channel (LFE)** (the owner, 2026-11-14): every channel carries its own bass, which a receiver's bass management sends to the
  subwoofer. Chronicle's output was changed to this the same day, after a torch's crackle shook the owner's floor.

## Home theatre

The owner, 2026-11-15: "Our audio engine should be able to deliver a cinematic/home theater experience if possible." What that asks of the design,
from slice 1 on:

- **Sound as objects, not a stereo mix.** Every voice is placed by a direction (and, positioned, a distance) and rendered onto the speakers there
  are, panning between the two nearest at their standard angles (ITU-R BS.775 for 5.1 and 7.1). The same scene renders to stereo, 5.1 and 7.1 from
  one mix, and later layouts are a renderer's work, not the game's: 7.1.4 with height speakers, and headphones (binaural), where the platform
  passes them on.
- **Beds where the game has no place:** music as "all-channel stereo" (decided), unplaced effects and the menus at the front, ambience spread around.
- **Discrete channels, uncompressed,** 48 kHz float to the device: over HDMI a receiver gets real 5.1 or 7.1 PCM, which every receiver decodes.
- **Bass left to the receiver:** the LFE channel stays silent (decided 2026-11-14); every speaker carries its own bass for the receiver's bass
  management.
- **Dynamic range a setting:** full, as a home theatre wants it, or narrowed for late nights and TV speakers.
- **Reverb in every channel:** the PS2's reverb (decided) feeds the surrounds as well as the front, so a room is heard around the listener.

What isn't possible through a plain device: Dolby Atmos or DTS:X bitstreams (licensed encoders), and height channels without a platform's spatial
audio (Windows Sonic or Dolby Atmos for Windows, macOS spatial audio). Those are later work, if wanted.

## Draft slices

Each ends with a comparison. Stereo against Kazarov's is exact enough to compare by ear and by waveform: Kazarov can already write what it plays to a
WAV, tick for tick (`AUDIO_WAV`), and Noktus's output gets the same.

0. **Survey** (done 2026-11-15, [AUDIO_SURVEY.md](AUDIO_SURVEY.md)). What the game asks of audio: every sound call and how often, the banks, sequences and streams by mode, which sounds have positions, the
   reverb settings per scene, and what Kazarov does that the PS2 didn't (and the reverse).
1. **Output and mixing.** The device in stereo, 5.1 and 7.1, a mixer with buses (effects, music, voices, ambience), volumes, and capture to WAV.
   Built object-based (see "Home theatre"): sounds placed by direction and rendered onto the layout's speakers, beds for music and the front,
   mono as a fold-down. A sound for this slice is plain samples, until slice 2's voices.
   **Built 2026-11-15:** `noktus_audio` (`include/noktus/audio.hpp`, `src/audio`). `AudioEngine` plays `Samples` on four buses with a master;
   placements Front (the game's pan law: the side panned to at full, the other falling to nothing), Around (music: all around, the surrounds 3 dB
   under through decorrelating all-passes, or front only) and Direction (constant power between the two nearest speakers at ITU angles; in stereo,
   panned by how far to a side). Gains move over a block of 256 frames, never at once. The bass channel stays silent. The SDL device changes layout
   live and pauses; without one, the caller renders (tests, captures timed by the game). `WavWriter` writes float WAVs with the speakers' mask.
   Up to 256 sounds at once; nothing is allocated on the audio thread, and samples let go of there are freed on the callers' side. Left for later:
   a sound's entry in the set `Playing` reads is freed on the audio thread when it ends, and a capture writes its file there. Tested by
   `noktus_audio_mix`.
2. **Voices.** Samples from the converted banks played as the SPU2 played them: pitch, ADSR envelopes, loops, volume and pan, with the voice limit the
   game expects.
   **Built 2026-11-19:**
   - **The SPU2's voice** (`src/audio/spu.hpp`), written from the hardware's documentation (psx-spx, CREDITS.md), not from Kazarov's or PCSX2's
     code: the envelope as the hardware steps it (its counter, the exponential rise that only slows past 0x6000, the fall by its share of the
     level, floored, the sustain level tested before decay steps, a rate of all ones never stepping), the 12-bit pitch counter (at most 0x3FFF),
     and the four-point Gaussian interpolation through the hardware's 512-entry table, in its integer arithmetic.
   - **In the engine** (`Play::spu`): a sound played as a voice, one channel, through its envelope at the SPU2's 48 kHz clock; `Release` lets it go
     into its release (any other sound stops), `SetPitch` moves it; loops from `Spu::loop_start`; one without a loop falls silent at its end. Pools
     of 24 voices (`Spu::pools`, `kPoolVoices`, the SPU2's two cores): a start takes the pool with more room, and a full one gives up its quietest
     voice let go of, else its oldest, at once, as a voice keyed on again is.
   - **The synth** (`include/noktus/synth.hpp`): a bank as plain data (`Bank`: programs, splits, sample sets, samples, waves), and keys played on
     it as the sound library's driver plays them: the splits whose keys hold the note, their sample sets and samples within the velocity, an
     effect's split named by its place where none holds the note (sounding at its samples' own pitch); gain from the velocity curve (straight or
     squared, Dark Cloud's two) and the program's, split's and sample's volumes; pan by the driver's law (the near side whole, the far falling to
     nothing 63 steps out); pitch from the note, transposes, detunes and the bend (the split's range, else the key's); the core from the sample's
     attribute (bits 4 and 5). No JSON in Noktus: Chronicle reads the published bank documents into a `Bank` (`sound::NoktusBankFromJson`,
     `LoadNoktusBank` in its `port/src/sound/published.cpp`, datapacks first as its banks are read today).
   - **Tests:** `noktus_audio_voices` (the table's sums, envelope steps worked by hand from the documentation, pitch, the cap, loops, release,
     pools, a bank's splits, velocities, curves, pan and effects). Chronicle's `NoktusVoicesRealData` plays every published bank's programs (up to
     three each, 362 keys) through Kazarov's mixer and Noktus's synth: correlation median 0.999 (354 at 0.9 or more), loudness 0.993 of
     Kazarov's at the median, pitch within 0.04% (the 12-bit register's rounding). Where they part it's by design: the Gaussian interpolation
     leaves a third to two thirds of the energy above 6 kHz that Kazarov's Catmull-Rom does (the PS2's softer top), which decorrelates bright,
     noisy samples (a fanfare's 2.4 kHz tone, splashes) while their loudness under 2 kHz agrees.
   - **For the owner, at the swap-over (slice 7):** voices will sound a little softer at the top than today's, as the PS2 did; "stereo as it
     does now until fidelity is checked" (decided) is met by everything but that. A switch to Kazarov-like cubic interpolation is a few lines
     if wanted.
   - **Not settled by the documentation:** whether decay tests the sustain level before stepping or after. Tested first here; emulators are said
     to step first, which sustains a step lower where a fast decay meets a sustain level of 0xF (two of Dark Cloud's samples, about 2.5 dB). To
     settle by ear against the PS2 at the fidelity check.
   - Voices are meant for an engine at the SPU2's 48 kHz (Chronicle's is): at another rate they're stepped at the SPU2's clock and held between,
     unfiltered.
   - Left for later slices: the voices' reverb sends (the attribute's bits 2 and 3, slice 5), the effect messages and channels (slices 3, 7).
3. **Sequences.** The sequencer for music and effect sequences, timed to the game's tick as the PS2's was.
   **Built 2026-11-21:**
   - **Timing:** on the audio thread, each event at its own frame (`Player`, stepped by the engine before each stretch of sound, the stretch cut
     where it's next due), as Kazarov's sequencer times them: the PS2's IOP sequencer ran on its own timer, not the game's frame, and its
     resolution isn't known (AUDIO_SURVEY.md, open question 1). Effects started by the game (the synth's keys) come in at the next stretch, at
     most 256 frames (5.3 ms) on.
   - **The engine:** `Player` and `VoiceControl` (voices played from the audio thread at once, allocating nothing); up to 16 players
     (`Attach`, `Detach`). Ended voices are let go of after each stretch, not each render, so a long render (a capture, a test) never fills the
     256 sounds with ended ones (found by the comparison below).
   - **The synth's rules shared:** `Resolve` and `Shape` (`noktus/synth.hpp`) choose a key's samples and shape its sound without allocating, for
     the synth and the sequencer alike.
   - **The sequencer** (`noktus/sequence.hpp`, `SequencePlayer`): a song (`Sequence`: channel messages, tempo, end) on a bank, as the driver kept
     its port: sixteen channels (program; volume 7 and expression 11 in 128ths, as on the bank's volumes; pan 10; sustain 64; bend and its
     range through registered parameter 0; 120, 121 and 123 as MIDI has them); a note again on its channel lets the last go first; Sony's NRPN loop
     markers (99 = 0 / 6 = n opens loop n, 99 = 1 / 6 = n / 38 = c closes it, c more times or for ever); play, stop (notes let go of), rewind
     (channels as new), a new song or bank (notes let go of), the port's volume and bus, and channel messages from outside the song. What it lets
     go of (a bank, a song) is freed on the callers' side.
   - **Tests:** `noktus_audio_sequence` (an event's frame at two tempos, note off, sustain, volume, expression, pan, the port's volume, program,
     bend and its range, endless and counted loops, stop and play on from where it stood, rewind, a new song, outside messages, 300 notes in one
     render). Chronicle reads the published sequence documents (`sound::NoktusSequenceFromJson`) and plays every music list (55 pieces, eight
     seconds each) through Kazarov's mixer and Noktus, Noktus's output clipped as Kazarov's is: loudness envelopes in 10 ms windows correlate at a
     median of 0.999 (least 0.985), loudness 0.994 of Kazarov's.
   - **For the owner, at the swap-over (slice 7): the output's ceiling.** 38 of the game's 62 pieces at full volume peak past full scale (up to 2.5
     times; in play the music's volume table and the options lower them). Kazarov clips there, as the PS2's output saturated; Noktus's output
     doesn't yet. Clip as the PS2 did, or a limiter that eases the peaks, is a choice to make before Noktus plays the game.
   - Left for later slices: reverb (5); Chronicle's ports, effect messages and the game's fades (7).
4. **Positional sound.** Each sound placed in 5.1 and 7.1 from its position and the listener, falling off with distance as the game's did. With it,
   Chronicle's callers that merge sources (the towns' four loops, the dungeons' nearest source, monsters sharing one sound) give each source its own
   place (the owner, 2026-11-15).
   **Built 2026-11-21 (Noktus's side):**
   - A listener (`AudioEngine::SetListener`: where, and which ways are ahead and right, however the world's axes are handed) and a positioned
     placement (`Placement::Kind::Positioned`: a place in the world, the game's own pan, a size). In 5.1 and 7.1 it's heard from its direction
     from the listener across the level (height doesn't count: the game's world is heard on the level, as its camera's flattened forward
     had it), worked out afresh each stretch, so it stays where it is as the camera turns and moves, as loud as its pan in front would be (a
     centred pan is both fronts whole, twice one speaker's power: placed, it's on one at the square root of two, so a sound isn't 3 dB quieter for
     being placed); within its size it eases to its pan in front by power, holding its level, where its direction would swing as it passes the
     listener. In stereo and mono it's panned by the game's own pan: stereo as it is
     now. Its fall with distance stays the game's, the caller's volume (`SndGetVolPan`'s curve, Chronicle's), so only its direction is new.
   - Keys can be positioned (`Key::position`, `Key::size`, `Synth::SetPosition`, which also takes the position away).
   - `tests/audio_position.cpp`: the speakers by direction in 7.1 and 5.1 (to the right, behind, ahead, above), level matched to the pan, the
     listener turning and walking past, nowhere to place it (no forward or right, a place that isn't a number), stereo and mono by the game's
     pan, the size's easing holding its level, a placed pair, a key placed, moved and its position taken away.
   - **Chronicle's callers move with the swap-over (slice 7):** the listener from `SndSetCamera`, positions from `SndGetVolPan`'s callers, the
     positional `SndSePlay` and footsteps, and the merged sources split (towns' four loops, the dungeons' nearest source, monsters sharing one
     instance). Until Noktus plays the game, splitting them would only change Kazarov's stereo mix, with no surround to hear them in.
5. **Reverb.** The SPU2's reverb modes per scene. The owner's rule (DECISIONS, 2026-11-15): Kazarov's approximation only if it's better than the
   PS2's, otherwise the PS2's reworked; the owner then chose the PS2's (DECISIONS). Kazarov's is a Freeverb-style comb and all-pass reverb fed a mono
   sum, shaped per mode; the SPU2 runs a fixed program per mode on its own work area, stereo in and out, at its own coarse rate, which gives the PS2
   its sound. The slice builds the SPU2's, written from what the hardware does, cleared when the game sets it as the SPU2's is; checked by ear
   against the PS2 or PCSX2 on the same scenes.
   **Built 2026-11-21:**
   - **The SPU2's reverb** (`src/audio/reverb.hpp`), written from the hardware's documentation (psx-spx's formula, its presets and its 39-tap
     resampling filter; CREDITS.md): the work area of 16-bit samples, its same-side and crossed reflections, four combs and two all-pass filters
     as the address goes round, at half the voices' clock (24 kHz), in the hardware's integer arithmetic, saturating; cleared whenever it's set,
     as the game asks. The presets are taken to be the PlayStation's (the same sample counts, run at the SPU2's 24 kHz rather than 22.05);
     Pipe is taken to be the documentation's "half echo"; Echo and Delay's delay and feedback, which Dark Cloud never sets, aren't applied.
   - **In the engine:** a reverb per pool (`AudioEngine::SetReverb`: mode and the return's volume, the game's EVOL, its depth shifted up eight
     bits); voices reach their pool's by their sample's bits (`Spu::mix`: dry left and right, reverb left and right, as the game's attributes
     carry them; a sample's default all four), left and right as the game pans them. The return is heard on the front pair and, in surround,
     around, through the music's decorrelators (decided: reverb in every channel).
   - **Tests:** `noktus_audio_reverb`: a click comes back after the combs' delay (40 ms in Studio C) and dies away to the floor the integer
     arithmetic leaves (two 16-bit steps, about 86 dB down), left reaches right, the return follows its volume, setting it again clears it, off
     returns nothing; in the engine, a voice's sends and dry bits, its tail after it ends, and the return around in 7.1 with none in the bass.
   - **For the owner, by ear:** with each music list's own reverb (its `.cfg`), the SPU2's is about 11 dB stronger than Kazarov's
     approximation (the reverb's part 0.42 of the dry music at the median, against 0.12; 53 pieces). Which is the PS2 can only be told by ear,
     against the PS2 or PCSX2: Chronicle's `NoktusSequenceRealData` writes each piece with its reverb through both when `DC_NOKTUS_COMPARE_OUT`
     names a folder (`*_kazarov_reverb.wav`, `*_noktus_reverb.wav`, kept on the owner's machine).
   - Not settled: whether core 0's output feeds core 1's input on the PS2, and the cores' master volumes (`MVOL` 0x3FFF): Kazarov sums the
     cores straight to the output, and so does Noktus, until the fidelity check.
6. **Streams.** The survey found none in the game: no streamed music, voices or movie sound; everything is the synthesiser. What's left is the custom
   soundtrack's recordings (`soundtrack.json`), played in place of a sequence.
   **Built 2026-11-21 (Noktus's side):**
   - `DecodeRecording`: a WAV, FLAC or Ogg Vorbis recording decoded whole from its bytes (told by their first bytes), one channel or two, more cut
     to the front pair, through dr_wav, dr_flac and stb_vorbis (`third_party/dr_libs`, `third_party/stb`: public domain or MIT, as their
     READMEs say; the same pinned versions Kazarov fetches, unchanged).
   - Sounds that aren't voices loop between marks (`Play::loop_start`, `Play::loop_end`) and start part way in (`Play::start`), for a recording
     that comes in once decoded, as far in as the game has got.
   - `tests/audio_recording.cpp`: WAVs made in the test decode (stereo, more channels cut to two), anything else and a cut WAV are refused; with
     `NOKTUS_TEST_RECORDINGS` naming a folder of one-second 440 Hz recordings (made once with ffmpeg: WAV, FLAC and Ogg, all decoded at 879
     crossings), each is checked; the loop between marks and the start part way in.
   - Chronicle's side at the swap-over: `soundtrack.json`'s overrides by sequence name, its gain with the sequence's volume, decoding off the
     game thread and the cache of recordings (Kazarov's: two, 64 MiB).
7. **Swap-over.** Chronicle's sound calls go to Noktus, compared with Kazarov's output scene by scene; then Kazarov's audio leaves the build.
   **The owner's answers (2026-11-21, DECISIONS):** a limiter on the output; the SPU2's Gaussian by default with the cubic as an option; the
   SPU2's reverb as built; Kazarov's audio behind `DC_AUDIO_ENGINE=kazarov` until the owner says, the settings carrying over.
   **Step 1, built 2026-11-21 (Noktus):**
   - Effects on a port (`SequencePlayer::EffectOn`, `EffectOff`, `EffectPortVolume`, `EffectPortPan`, `EffectVolume`, `EffectPan`,
     `EffectBend`): the sound library's hardware synth's, each an instance of channel 0's program by its id and number, the id a key or, where
     no split's keys hold it, a split by its place at its samples' own pitch; the port's effect volume and pan taken at key on; a key on at
     velocity 0 a key off; the channels' controllers (sustain, 120, 123) leave them be. `EffectPlace` (Noktus's own) places an instance in the
     world for surround, kept for its next key on.
   - `AudioHost::limiter`: a lookahead limiter on the output (2 ms ahead, a quarter second's release, its ceiling 0.98), off by default for
     tests; Chronicle turns it on.
   - `Interpolation` (`AudioEngine::SetInterpolation`): the SPU2's Gaussian, or a Catmull-Rom cubic through the same four samples, as long
     behind, keeping more of the top (at the Nyquist rate 0.50 of a half-scale input against the Gaussian's 0.20).
   - Tests: `noktus_audio_sequence` (effects), `noktus_audio_mix` (the limiter), `noktus_audio_voices` (the cubic).
   **Step 2, built 2026-11-21 (Chronicle):** the game plays through Noktus. `port/src/sound/backend.cpp`: a backend for each engine behind the
   same calls (`sound::Audio()`, `DC_AUDIO_ENGINE=kazarov` for Kazarov's); Noktus's has a sequence player a port (music on the music bus, the
   ambient loop's on ambience, the rest effects), the custom soundtrack's recording in a sequence's place (stereo all around, at its gain on the
   port's volume, looping between its marks), the effect messages decoded onto the players, a core's key off (`AudioEngine::ReleasePool`), the
   reverb at the game's EVOL, mono, surround (5.1; 7.1 from step 4 on), the master volume, the limiter on, and the WAV capture
   pumped on the game's ticks as Kazarov's was. Banks and sequences from the published documents, or the pack's own through Kazarov's readers.
   Compared in the game (`runs/swap-audio`, each through both engines): the title's envelope 0.987 and its loudness the same, Norune at noon 0.968,
   walking about Norune 0.977, Matataki 0.965 (8 % louder: its reverb); the opening 0.855 and a third louder with its heavy reverb (depths 50 to
   80), 0.960 with Noktus's reverb off: the SPU2's reverb, as decided. The custom soundtrack plays alike through both.
   **Step 3, built 2026-11-21 (Chronicle):** sounds heard from their places in surround. The listener is the game's camera (`SndSetCamera`),
   its look flattened on the level, its right the side `SndGetVolPan` pans to (`sound::ListenerFor`, tested against the game's pan from every
   side). `CSound::SE_Place` places an effect instance in the world through the effect queue, ahead of its key on; an instance keyed on without
   one in the same tick is keyed on in front by its pan, so one placed once isn't heard there when played plainly later. Placed: the positional
   `SndSePlay` (rush, fishing, the event scripts), footsteps, monsters' sounds and sequences, the event scripts' special sound, the dungeons'
   nearest fire, waterfall and noise (as retail picks them, each now heard from its place), the opening's positioned effects, and the towns'
   doors (retail plays them in the middle; stereo still does). A town's sound entered from several places (its torches, its river), one voice at
   their pans averaged in retail, is split in surround among its loudest three, each on its own voice from where it is, together as loud by power
   as retail's one (`sound::SplitAmong`); stereo keeps retail's one voice. A monster's sound stays the one instance it is in retail, each key on
   placed at the monster that plays it: splitting it would change how many play at once, not only where.
   - Noktus: a place kept for the next key on is the instance's under channel 0's program, as its notes are (`SequencePlayer::EffectPlace`).
   - Compared in the game (`runs/places`): stereo is the same to the sample as step 2's in Norune and Matataki; Norune at night walking and
     turning in 5.1 as loud as stereo within 2 %, the footsteps from the centre ahead, the town's sound split in two and swinging to the front
     left as the camera turns right.
   - A sequence player's waiting messages: 1,024 (`kMostMessages`), a busy tick's placed effects with room to spare, a line said once if
     they're ever dropped; Chronicle leaves out a program change that repeats the port's last in the tick, and takes a place away only from
     an instance that has one standing.
   **Step 4, built 2026-11-21 (Chronicle):** Audio > Interpolation (`audio.interpolation`, "ps2" or "cubic"), in the four languages, set live
   (`Backend::SetInterpolation`); cubic by default since the owner's choice the same day, the PS2's Gaussian a choice.
   - Audio > Sound offers 5.1 and 7.1 (`audio.sound` "5.1" or "7.1", the older "surround" read as 5.1), the owner's ask of 2026-11-21, in
     place of `DC_AUDIO_SPEAKERS`; Kazarov's mixer plays either as 5.1.
   **Step 5, built 2026-11-21 (Chronicle): Kazarov's audio leaves the build,** the owner having approved the audio by ear the same day. Its
   mixer, synth, output and audio tests aren't compiled, and `DC_AUDIO_ENGINE` is gone. What Chronicle still took from it is written fresh in
   Chronicle's `port/src/sound`: the pack's own HD, BD and SQ read straight into Noktus's banks and songs (`retail.cpp`), checked against every
   published pack (561 bank loads, every waveform's samples and loop, 217 sequence loads, event for event); the custom soundtrack's mapping and
   decoding on a worker (`soundtrack.cpp`); the trace. Stereo captures of Norune and Matataki are byte-identical to step 3's. **Slice 7 done,
   and with it A1.**

## Open questions

For the owner, from the survey:

- ~~Emitters the game merges~~ decided: Chronicle's callers change, each source placed where it is (slice 4).
- ~~The banks' files~~ decided: as they are, a WAV a sample, read from `data.zip`.

- Whether `DC_AUDIO` and Kazarov's audio settings carry over as they are, or Noktus's own settings replace them.
- How the comparison is judged where Noktus is meant to differ: positional surround, and anything taken as an improvement.
