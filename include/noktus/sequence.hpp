#pragma once

// Sequences played as the PlayStation 2's sound library played them (docs/AUDIO_PLAN.md, slice 3): Sony's SQ songs, a MIDI-like stream of channel
// messages at 480 ticks a beat, their loops marked by NRPN controllers, played on a bank's instruments (noktus/synth.hpp). The sequencer runs on
// the audio thread, each event at its own frame (a Player).

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

#include "noktus/audio.hpp"
#include "noktus/synth.hpp"

namespace noktus::audio {

/** One event of a song. */
struct SequenceEvent {
    enum class Kind : std::uint8_t {
        Channel, /**< A channel message: status, data1, data2. A note on at velocity 0 is a note off. */
        Tempo,   /**< Microseconds a beat from here on. */
        End,     /**< The song ends. */
    };
    std::uint32_t delta = 0; /**< Ticks after the event before it. */
    Kind          kind = Kind::Channel;
    std::uint8_t  status = 0;
    std::uint8_t  data1 = 0;
    std::uint8_t  data2 = 0;
    std::uint32_t tempo = 0;
};

/** A song: its events in order, and its ticks a beat. */
struct Sequence {
    int                        division = 480;
    std::vector<SequenceEvent> events;
};

/** Plays a song on a bank, its sixteen channels as the driver keeps them: program, volume (controller 7), pan (10), expression (11), sustain (64),
 *  bend and its range (the registered parameter 0 through data entry); controllers 120, 121 and 123 as MIDI has them. Loops are Sony's NRPN
 *  markers: NRPN 0 (controller 99 = 0) with a data entry (6) of n opens loop n just after the data entry; NRPN 1 with a data entry of n and a data
 *  entry LSB (38) of c closes it, going back c more times, or for ever for 0. Attached to an engine (AudioEngine::Attach), it plays on the audio
 *  thread; its calls may come from any thread and take effect at the engine's next stretch of sound. */
class SequencePlayer final : public Player {
public:
    SequencePlayer() = default;

    /** Its notes let go of, and the bank they came from forgotten. */
    void SetBank(std::shared_ptr<const Bank> bank);
    /** Stopped at its start, its notes let go of. */
    void SetSequence(std::shared_ptr<const Sequence> sequence);
    /** From where it stands. */
    void Play();
    /** Where it stands, its notes let go of. */
    void Stop();
    /** Back to the start, its notes let go of and its channels as new, playing or not as it was. */
    void Rewind();
    /** Over every note, 0 to 1 a step (the driver's port volume). */
    void SetVolume(float volume);
    /** The bus its notes from now on play on; those sounding stay where they are. */
    void SetBus(Bus bus);
    /** A channel message from outside the song, as the song's are played. Up to 256 wait for the next stretch; more are dropped. */
    void Message(std::uint8_t status, std::uint8_t data1, std::uint8_t data2);

    /** Whether the song is playing: false stopped, or at its end. */
    bool Playing() const { return playing_.load(); }

    /** The ticks played since the start, loops counted. */
    std::uint64_t Ticks() const { return ticks_.load(); }

    std::size_t Step(VoiceControl &voices, std::size_t elapsed, std::size_t most) override;

private:
    static constexpr std::size_t kChannels = 16;
    static constexpr std::size_t kMostNotes = 128;
    static constexpr std::size_t kLoops = 8;
    static constexpr std::size_t kMostMessages = 256;
    static constexpr int         kNone = -1;

    struct Channel {
        int  program = 0;
        int  volume = 100;
        int  expression = 127;
        int  pan = 64;
        int  bend = 8192;
        int  bend_range = 2; // semitones
        bool sustain = false;
        int  parameter = 0x3FFF; // the registered parameter data entry sets; none
    };

    struct Note {
        bool                              used = false;
        int                               channel = 0;
        int                               note = 0;
        bool                              released = false;
        bool                              held = false; // let go of under the sustain pedal
        std::uint64_t                     started = 0;
        std::array<KeyLayer, kMostLayers> layers;
        std::array<SoundId, kMostLayers>  sounds{};
        std::size_t                       count = 0;
    };

    struct Loop {
        int         id = kNone;
        int         remaining = kNone;
        std::size_t resume = 0;
    };

    struct Asked {
        bool                                                   bank = false;
        std::shared_ptr<const Bank>                            new_bank;
        bool                                                   sequence = false;
        std::shared_ptr<const Sequence>                        new_sequence;
        bool                                                   play = false;
        bool                                                   stop = false;
        bool                                                   rewind = false;
        float                                                  volume = 1.0f;
        Bus                                                    bus = Bus::Music;
        std::array<std::array<std::uint8_t, 3>, kMostMessages> messages{};
        std::size_t                                            message_count = 0;
    };

    void Take(VoiceControl &voices);
    void Retire(std::shared_ptr<const Bank> &&bank, std::shared_ptr<const Sequence> &&sequence);
    void FreeRetired();
    void ReleaseAll(VoiceControl &voices);
    void ForgetAll(VoiceControl &voices);
    void Fetch(int rate);
    void Dispatch(VoiceControl &voices, const SequenceEvent &event);
    void ChannelMessage(VoiceControl &voices, std::uint8_t status, std::uint8_t data1, std::uint8_t data2);
    void Controller(VoiceControl &voices, int channel, int controller, int value);
    void LoopMarker(int controller, int value);
    void NoteOn(VoiceControl &voices, int channel, int note, int velocity);
    void NoteOff(VoiceControl &voices, int channel, int note);
    void Release(VoiceControl &voices, Note &note);
    void Update(VoiceControl &voices, int channel);
    Key  KeyFor(int channel, int note, int velocity) const;

    // Asked from any thread.
    std::mutex                      asked_mutex_;
    Asked                           asked_;
    std::shared_ptr<const Bank>     retired_bank_;
    std::shared_ptr<const Sequence> retired_sequence_;
    std::atomic<bool>               playing_{false};
    std::atomic<std::uint64_t>      ticks_{0};

    // The audio thread's own.
    std::shared_ptr<const Bank>     bank_;
    std::shared_ptr<const Sequence> sequence_;
    std::array<Channel, kChannels>  channels_{};
    std::array<Note, kMostNotes>    notes_{};
    std::array<Loop, kLoops>        loops_{};
    std::size_t                     at_ = 0;    // the next event
    double                          due_ = 0.0; // frames until it
    bool                            fetched_ = false;
    bool                            running_ = false;
    std::uint32_t                   tempo_ = 500000;
    int                             parameter_ = kNone; // the NRPN the loop markers name
    int                             entry_ = kNone;     // its data entry
    float                           volume_ = 1.0f;
    Bus                             bus_ = Bus::Music;
    std::uint64_t                   started_ = 0;
    std::uint64_t                   ticked_ = 0;
};

} // namespace noktus::audio
