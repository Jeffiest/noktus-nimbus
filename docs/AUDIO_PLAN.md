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
3. **Sequences.** The sequencer for music and effect sequences, timed to the game's tick as the PS2's was.
4. **Positional sound.** Each sound placed in 5.1 and 7.1 from its position and the listener, falling off with distance as the game's did. With it,
   Chronicle's callers that merge sources (the towns' four loops, the dungeons' nearest source, monsters sharing one sound) give each source its own
   place (the owner, 2026-11-15).
5. **Reverb.** The SPU2's reverb modes per scene. The owner's rule (DECISIONS, 2026-11-15): Kazarov's approximation only if it's better than the
   PS2's, otherwise the PS2's reworked; the owner then chose the PS2's (DECISIONS). Kazarov's is a Freeverb-style comb and all-pass reverb fed a mono
   sum, shaped per mode; the SPU2 runs a fixed program per mode on its own work area, stereo in and out, at its own coarse rate, which gives the PS2
   its sound. The slice builds the SPU2's, written from what the hardware does, cleared when the game sets it as the SPU2's is; checked by ear
   against the PS2 or PCSX2 on the same scenes.
6. **Streams.** The survey found none in the game: no streamed music, voices or movie sound; everything is the synthesiser. What's left is the custom
   soundtrack's recordings (`soundtrack.json`), played in place of a sequence.
7. **Swap-over.** Chronicle's sound calls go to Noktus, compared with Kazarov's output scene by scene; then Kazarov's audio leaves the build.

## Open questions

For the owner, from the survey:

- ~~Emitters the game merges~~ decided: Chronicle's callers change, each source placed where it is (slice 4).
- ~~The banks' files~~ decided: as they are, a WAV a sample, read from `data.zip`.

- Whether `DC_AUDIO` and Kazarov's audio settings carry over as they are, or Noktus's own settings replace them.
- How the comparison is judged where Noktus is meant to differ: positional surround, and anything taken as an improvement.
