#pragma once

// Instruments played as the PlayStation 2's sound library played them (docs/AUDIO_PLAN.md, slice 2): a bank of programs, each splitting the keys
// among sets of samples by velocity, played on voices as the SPU2 plays them (noktus/audio.hpp, Play::spu). What a game's driver asks of a key on
// (its program, note and velocity, the channel's volume, pan and bend) becomes a voice for each sample that answers it.

#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

#include "noktus/audio.hpp"

namespace noktus::audio {

/** Fine tuning's steps: 128 to a semitone. */
inline constexpr int kFinePerSemitone = 128;

/** A sample's waveform. */
struct BankWave {
    std::shared_ptr<const Samples> samples; /**< One channel, at its own rate (the SPU2's tuning is often in the rate). */
    std::size_t                    loop_start = 0;
    bool                           loops = false;
};

/** A sample: a waveform with the note it sounds at its own rate, and the voice's settings. */
struct BankSample {
    int           wave = -1;
    int           base_note = 60;
    int           detune = 0;   /**< In 128ths of a semitone. */
    int           volume = 128; /**< 128 is whole. */
    int           pan = 64;     /**< 0 left, 64 centre, 127 right. */
    std::uint16_t adsr1 = 0x00FF;
    std::uint16_t adsr2 = 0x0000;
    std::uint8_t  spu_attribute = 0x0F; /**< Bits 0 to 3 where it goes (Spu::mix: dry left and right, reverb left and right); bit 4 its voice on core
                                             0, bit 5 on core 1, neither or both whichever has more room. */
    int           velocity_low = 0;
    int           velocity_high = 127;
};

/** A set of samples that sound together for velocities within its range, through a velocity curve. */
struct BankSampleSet {
    std::vector<int> samples;
    int              velocity_low = 0;
    int              velocity_high = 127;
    int              velocity_curve = 0; /**< 0 straight, 2 squared (Dark Cloud's two); the others are taken as straight. */
};

/** A program's keys from key_low to key_high, played on a sample set. */
struct BankSplit {
    int key_low = 0;
    int key_high = 127;
    int sample_set = -1; /**< A bank without sample sets names a sample here. */
    int transpose = 0;
    int detune = 0;
    int volume = 128;
    int pan = 64;
    int bend_low = 0;  /**< How far a full bend down goes, in 128ths of a semitone; both 0, the key's own range (Key::bend_range). */
    int bend_high = 0; /**< And up. */
};

struct BankProgram {
    bool                   present = false;
    int                    transpose = 0;
    int                    detune = 0;
    int                    volume = 128;
    int                    pan = 64;
    std::vector<BankSplit> splits;
};

/** A bank, as Sony's HD and BD files hold one, its waveforms decoded. */
struct Bank {
    std::vector<BankProgram>   programs;
    std::vector<BankSampleSet> sample_sets;
    std::vector<BankSample>    samples;
    std::vector<BankWave>      waves;
};

/** A key pressed: its handle. 0 is none. */
enum class KeyId : std::uint64_t { None = 0 };

/** A key on. */
struct Key {
    Bus  bus = Bus::Effects;
    int  program = 0;
    int  note = 60;
    int  velocity = 127;
    bool split_by_index = false;             /**< An effect's way: where no split's keys hold the note, the note names a split by its place, which sounds at its
                                                  samples' own pitch. */
    float volume = 1.0f;                     /**< On top of the bank's: a channel's volume and expression, an effect's own, 0 to 1 a step. */
    int   pan = 64;                          /**< On top of the bank's, 64 adding nothing. */
    int   bend = 8192;                       /**< 0 to 16383, 8192 none. */
    int   bend_range = 2 * kFinePerSemitone; /**< A full bend's reach where the split has none, in 128ths of a semitone. */
    /** Where in the world it sounds, heard from there in surround (Placement::Kind::Positioned); its pan, as the driver pans it, is how stereo
     *  hears it. None, in front by its pan. */
    std::optional<Point> position;
    /** With a position: how near the listener it's heard in front by its pan (Placement::size). */
    float size = 0.0f;
};

/** A velocity through a sample set's curve, 1 to 127 (or 0 to 127, straight). */
int VelocityCurve(int curve, int velocity);

/** A sample that answers a key, as the driver chose it: what's played, and what's needed to move it as the key changes. */
struct KeyLayer {
    const BankWave *wave = nullptr;
    Spu             spu;
    float           gain = 0.0f;     /**< The bank's volumes and the velocity's. */
    int             pan = 0;         /**< The bank's pans, from the centre. */
    double          semitones = 0.0; /**< From the sample's own pitch, unbent. */
    int             bend_low = 0;
    int             bend_high = 0;
};

inline constexpr std::size_t kMostLayers = 8;

/** The samples of a bank that answer a key, at most kMostLayers, as the driver chooses them: the splits whose keys hold the note (or, an effect's,
 *  the split its note names), their sample sets and samples within its velocity. Allocates nothing. */
std::size_t Resolve(const Bank &bank, const Key &key, std::span<KeyLayer, kMostLayers> out);

/** How a layer sounds for a key as the key now stands: its volume, its pan by the driver's law (the near side whole, the far falling to nothing 63
 *  steps out), its pitch with the bend, its loop and voice. Allocates nothing. */
Play Shape(const Key &key, const KeyLayer &layer);

/** Plays keys on an engine's voices. Its calls may come from any thread. */
class Synth {
public:
    explicit Synth(AudioEngine &engine) : engine_(engine) {}

    /** None if nothing in the bank answers it. */
    KeyId KeyOn(std::shared_ptr<const Bank> bank, const Key &key);
    /** Lets it go: its voices into their release. */
    void KeyOff(KeyId key);
    /** Silences it at once. */
    void Stop(KeyId key);
    void SetVolume(KeyId key, float volume);
    void SetPan(KeyId key, int pan);
    void SetBend(KeyId key, int bend);
    /** Where it sounds from now on (Key::position): none, in front by its pan. */
    void SetPosition(KeyId key, const std::optional<Point> &position);
    /** Whether any of its voices is still heard. */
    bool Sounding(KeyId key);

private:
    struct Held {
        std::shared_ptr<const Bank>       bank;
        Key                               key;
        std::array<KeyLayer, kMostLayers> layers;
        std::array<SoundId, kMostLayers>  sounds{};
        std::size_t                       count = 0;
    };

    void Apply(Held &held);

    AudioEngine                            &engine_;
    std::mutex                              mutex_;
    std::unordered_map<std::uint64_t, Held> held_;
    std::uint64_t                           next_ = 0;
    std::uint64_t                           keyed_ = 0;
};

} // namespace noktus::audio
