#pragma once

// Sequences played as the PlayStation 2's sound library played them (docs/AUDIO_PLAN.md, slice 3): Sony's SQ songs, a MIDI-like stream of channel
// messages at 480 ticks a beat, their loops marked by NRPN controllers, played on a bank's instruments (noktus/synth.hpp). The sequencer runs on
// the audio thread, each event at its own frame (a Player).

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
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
    /** Stopped at its start, its song's notes let go of (effects sound on). */
    void SetSequence(std::shared_ptr<const Sequence> sequence);
    /** From where it stands. */
    void Play();
    /** Where it stands, its notes and effects let go of. */
    void Stop();
    /** Back to the start, its song's notes let go of (effects sound on) and its channels as new, playing or not as it was. */
    void Rewind();
    /** Over every note, 0 to 1 a step (the driver's port volume). */
    void SetVolume(float volume);
    /** The bus its notes from now on play on; those sounding stay where they are. */
    void SetBus(Bus bus);
    /** A channel message from outside the song, as the song's are played. Up to 256 of these and the effects' below wait for the next stretch;
     *  more are dropped. */
    void Message(std::uint8_t status, std::uint8_t data1, std::uint8_t data2);

    // Effects, as the sound library's hardware synth plays them on a port: each an instance of channel 0's program (a program change on it, Message
    // 0xC0, picks the effects' bank program) by its id and number. The id is a key of the program's splits, or, where no split's keys hold it, a
    // split by its place sounding at its samples' own pitch.
    /** The volume (0 to 127) effects keyed on from now on start at. */
    void EffectPortVolume(int volume);
    /** And their pan (0 to 127, 64 centre). */
    void EffectPortPan(int pan);
    /** An instance keyed on (velocity 1 to 127), the same one before it let go of first; velocity 0 lets it go. */
    void EffectOn(int id, int number, int velocity);
    void EffectOff(int id, int number);
    /** A sounding instance's volume (0 to 127), pan (0 to 127) and bend (0 to 16383, 8192 none; its split's range, else two semitones). */
    void EffectVolume(int id, int number, int volume);
    void EffectPan(int id, int number, int pan);
    void EffectBend(int id, int number, int bend);
    /** Where an instance (under channel 0's program, as the others) sounds in the world (Key::position, Key::size); none, in front by its pan.
     *  Kept for the instance keyed on next too. */
    void EffectPlace(int id, int number, const std::optional<Point> &position, float size = 0.0f);

    /** Whether the song is playing: false stopped, or at its end. */
    bool Playing() const { return playing_.load(); }

    /** The ticks played since the start, loops counted. */
    std::uint64_t Ticks() const { return ticks_.load(); }

    std::size_t Step(VoiceControl &voices, std::size_t elapsed, std::size_t most) override;

private:
    static constexpr std::size_t kChannels = 16;
    static constexpr std::size_t kMostNotes = 128;
    static constexpr std::size_t kLoops = 8;
    // A tick's messages wait here for the audio thread: a busy one's effects (each placed, given a volume and a pan) with room to spare.
    static constexpr std::size_t kMostMessages = 1024;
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
        bool                              effect = false; // an effect's instance: channel 0's program, its id (note) and number
        int                               program = 0;
        int                               number = 0;
        int                               effect_volume = 127;
        int                               effect_pan = 64;
        int                               effect_bend = 8192;
        std::optional<Point>              position;
        float                             size = 0.0f;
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

    // A message from outside the song, waiting for the audio thread.
    struct Queued {
        enum class Kind : std::uint8_t {
            Channel,
            PortVolume,
            PortPan,
            On,
            Off,
            Volume,
            Pan,
            Bend,
            Place
        };
        Kind                 kind = Kind::Channel;
        std::uint8_t         status = 0;
        std::uint8_t         data1 = 0;
        std::uint8_t         data2 = 0;
        int                  id = 0;
        int                  number = 0;
        int                  value = 0;
        std::optional<Point> position;
        float                size = 0.0f;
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
        std::array<Queued, kMostMessages>                      messages{};
        std::size_t                                            message_count = 0;
    };

    void Take(VoiceControl &voices);
    void Retire(std::shared_ptr<const Bank> &&bank, std::shared_ptr<const Sequence> &&sequence);
    void FreeRetired();
    void  ReleaseAll(VoiceControl &voices, bool song_only = false);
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
    Key   KeyFor(const Note &note, int velocity) const;
    void  Queue(const Queued &message);
    void  Effect(VoiceControl &voices, const Queued &message);
    Note *TakePlace(VoiceControl &voices);

    // Asked from any thread.
    std::mutex                      asked_mutex_;
    Asked                           asked_;
    std::shared_ptr<const Bank>     retired_bank_;
    std::shared_ptr<const Sequence> retired_sequence_;
    std::atomic<bool>               playing_{false};
    bool                            given_ = false; // a song's been given (SetSequence), on the callers' side
    bool                            dropped_ = false; // messages have been dropped for want of room, said once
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
    int                             effect_volume_ = 127;
    int                             effect_pan_ = 64;

    // Where each instance last placed, kept for its next key on: by id and number.
    struct Placed {
        bool                 used = false;
        int                  program = 0; // channel 0's, as the instances are told apart
        int                  id = 0;
        int                  number = 0;
        std::optional<Point> position;
        float                size = 0.0f;
    };

    std::array<Placed, kMostNotes>  placed_{};
    Bus                             bus_ = Bus::Music;
    std::uint64_t                   started_ = 0;
    std::uint64_t                   ticked_ = 0;
};

} // namespace noktus::audio
