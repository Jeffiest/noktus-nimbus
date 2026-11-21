#pragma once

// Noktus's audio: sounds as objects, each placed by where it's heard, rendered onto the speakers there are (docs/AUDIO_PLAN.md, "Home theatre").

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace noktus::audio {

/** The speakers sound is rendered for. Channels in the order devices and WAV files take them: front left, front right, centre, bass (LFE), back
 *  left, back right, then side left and side right for 7.1. */
enum class Speakers : std::uint8_t {
    Mono,
    Stereo,
    Surround51,
    Surround71,
};

/** How many channels a layout has. */
std::size_t Channels(Speakers speakers);

/** Groups of sounds with a volume each: what the game's options and a mix set apart. */
enum class Bus : std::uint8_t {
    Music,
    Effects,
    Voices,
    Ambience,
};
inline constexpr std::size_t kBuses = 4;

/** How music, a stereo pair, is laid on surround speakers. */
enum class MusicSpread : std::uint8_t {
    AllAround, /**< Its left on every left speaker, its right on every right one, none in the centre, the surrounds a little lower and decorrelated. */
    Front,     /**< Its left and right on the front pair alone, as in stereo. */
};

/** A point in the world, in its own units. */
using Point = std::array<float, 3>;

/** Where a sound is heard. */
struct Placement {
    enum class Kind : std::uint8_t {
        Front,      /**< On the front pair, panned as a stereo mix pans it: the side it's panned to at full, the other side less, to nothing at the edge. */
        Around,     /**< A stereo pair spread as the music is (MusicSpread). A one-channel sound is heard in front, centred. */
        Direction,  /**< From a direction around the listener, between the two speakers nearest it; in stereo, panned as Front by how far to a side. */
        Positioned, /**< From a place in the world: in surround, from its direction from the listener (Listener) as it now stands, worked out afresh
                         as the listener turns, as loud as its pan in front would be; within its size, easing to that pan in front (by power), so one
                         right at the listener doesn't swing about. In stereo and mono, panned by pan as Front, as the game panned it. */
    };
    Kind  kind = Kind::Front;
    float pan = 0.0f;     /**< Front and Positioned: -1 left, 0 centre, 1 right. */
    float azimuth = 0.0f; /**< Direction: radians from straight ahead, positive to the right, either way round to pi behind. */
    Point position{};     /**< Positioned: where it is. */
    float size = 0.0f;    /**< Positioned: how near the listener it's heard as its pan in front rather than from its direction, in the world's units. */
};

/** Who hears: where, and which ways are ahead and to the right (unit vectors, in the world's units and axes, however they're handed). Sounds above
 *  or below are heard on the level, from their direction across. */
struct Listener {
    Point position{};
    Point forward{0.0f, 0.0f, 1.0f};
    Point right{1.0f, 0.0f, 0.0f};
};

/** Samples to play: one channel or two (left, right) interleaved, at their own rate. */
struct Samples {
    int                rate = 48000;
    int                channels = 1;
    std::vector<float> data;
    std::size_t        Frames() const { return channels > 0 ? data.size() / static_cast<std::size_t>(channels) : 0; }
};

/** A sound started: its handle. 0 is none. */
enum class SoundId : std::uint64_t { None = 0 };

/** Groups of voices with room for this many each, as the PlayStation 2's sound processor had two cores of 24 voices: a start in a full one takes
 *  the voice of one already there (Spu::pools). */
inline constexpr std::size_t kPools = 8;
inline constexpr std::size_t kPoolVoices = 24;

/** How voices read between their samples. */
enum class Interpolation : std::uint8_t {
    Gaussian, /**< The SPU2's own four-point Gaussian, its softer top. */
    Cubic,    /**< A four-point Catmull-Rom: crisper at the top than the SPU2's. */
};

/** The SPU2's reverb modes, as its sound library names them, in their order (SD_REV_MODE_*). */
enum class ReverbMode : std::uint8_t {
    Off,
    Room,
    StudioSmall,  /**< Studio A. */
    StudioMedium, /**< Studio B. */
    StudioLarge,  /**< Studio C. */
    Hall,
    Space,
    Echo,
    Delay,
    Pipe, /**< Taken to be the hardware documentation's "half echo". */
};

/** A sound played as the PlayStation 2's sound processor (the SPU2) plays a voice: through its envelope, its pitch counter (at most 0x3FFF, about four
 *  times its 48 kHz clock) and its four-point Gaussian interpolation, worked as the hardware works them. Its samples are one channel, 16-bit
 *  values as floats (a value times 32768 is the hardware's). Meant for an engine at the SPU2's own 48 kHz (AudioHost::sample_rate): at another,
 *  a voice is stepped at its clock and held between, unfiltered. */
struct Spu {
    std::uint16_t adsr1 = 0x00FF; /**< ADSR1 as the register holds it: attack (bit 15 exponential, 10 to 14 shift, 8 and 9 step), decay shift (4 to 7), sustain level (0 to 3). */
    std::uint16_t adsr2 = 0x0000; /**< ADSR2: sustain (15 exponential, 14 falling, 8 to 12 shift, 6 and 7 step), release (5 exponential, 0 to 4 shift). */
    std::size_t   loop_start = 0; /**< With Play::loop, where the end goes back to. */
    std::uint8_t  mix = 0x0F;     /**< Where it goes, as a sample's attribute says: bit 0 the dry mix's left, 1 its right (either, the dry mix), 2 its
                                       pool's reverb's left, 3 its right (SetReverb). */
    std::uint8_t  pools = 0;      /**< The pools it may take a voice in, a bit each, the one with the most room taken; 0, none. A full one gives up the
                                       quietest voice let go of, else its oldest. */
};

/** How a sound is started. */
struct Play {
    Bus                bus = Bus::Effects;
    Placement          placement;
    float              volume = 1.0f; /**< A linear gain. */
    float              pitch = 1.0f;  /**< Played this much faster (and higher); never slower than a 1024th. */
    bool               loop = false;  /**< From the end back to the start (or Spu::loop_start, or loop_start), until stopped. */
    std::size_t        start = 0;     /**< Not a voice: the frame it starts from (a recording joining part way in). */
    std::size_t        loop_start = 0; /**< Not a voice: with loop, where its end goes back to; at or past loop_end, from the start. */
    std::size_t        loop_end = 0;   /**< Not a voice: with loop, where it goes back from; 0, its end. */
    std::optional<Spu> spu;           /**< Played as the SPU2 plays a voice. Its envelope ends it: Release lets it go. */
};

/** Voices played from the audio thread, by a Player as it steps: each call takes effect at once, from the frame the player is at. Nothing here
 *  allocates or waits. Its sounds aren't the callers' (AudioEngine::Playing doesn't know them). */
class VoiceControl {
public:
    virtual SoundId Start(const std::shared_ptr<const Samples> &samples, const Play &play) = 0;
    virtual void    Stop(SoundId sound) = 0;
    virtual void    Release(SoundId sound) = 0;
    virtual void    SetVolume(SoundId sound, float volume) = 0;
    virtual void    Place(SoundId sound, const Placement &placement) = 0;
    virtual void    SetPitch(SoundId sound, float pitch) = 0;
    virtual bool    Playing(SoundId sound) const = 0;
    /** Frames a second. */
    virtual int Rate() const = 0;

protected:
    ~VoiceControl() = default;
};

/** Something the engine steps on the audio thread as it renders, frame-exact: a sequencer, say. What it does must neither allocate nor wait long
 *  (a lock held for moments by its own callers at most). */
class Player {
public:
    virtual ~Player() = default;
    /** Called before each stretch of sound, elapsed frames after the last call (0 the first time): plays what's due by now, and says in how many
     *  frames it's next due, at most `most` (the stretch is cut there, so it's called again then). */
    virtual std::size_t Step(VoiceControl &voices, std::size_t elapsed, std::size_t most) = 0;
};

struct AudioHost {
    int         sample_rate = 48000;
    Speakers    speakers = Speakers::Stereo;
    MusicSpread music_spread = MusicSpread::AllAround;
    bool        device = true; /**< Plays on the system's default output. Without one (tests, captures timed by the caller), Render gives the frames. */
    bool        limiter = false; /**< Eases the output's peaks (a lookahead limiter, 2 ms ahead, its ceiling just under full scale) rather than letting
                                      them past full scale to be clipped; delays everything 2 ms. */
};

/** The audio engine. Its calls may come from any thread; with a device, sound is rendered on the device's own. */
class AudioEngine {
public:
    /** With host.device, opens the default output: if that fails, the engine works on without one (HasDevice says so), so the caller can carry on silent. */
    static std::unique_ptr<AudioEngine> Create(const AudioHost &host);
    virtual ~AudioEngine() = default;

    virtual bool HasDevice() const = 0;

    /** None if it can't play; a start beyond the most heard at once (256) is never heard, and Playing says so after the next render. */
    virtual SoundId Start(std::shared_ptr<const Samples> samples, const Play &play) = 0;
    virtual void    Stop(SoundId sound) = 0;
    /** Lets it go: one played as the SPU2's (Play::spu) goes into its envelope's release and ends when that's silent; any other stops. */
    virtual void    Release(SoundId sound) = 0;
    /** Holds it where it is, silent, until let go again (false): a recording paused, to carry on from the same place. */
    virtual void Hold(SoundId sound, bool held) = 0;
    /** Lets go of every voice in a pool (Spu::pools), as Release does each, the SPU2's key off of a whole core. */
    virtual void ReleasePool(std::size_t pool) = 0;
    /** Its pitch from now on, as Play::pitch. */
    virtual void    SetPitch(SoundId sound, float pitch) = 0;
    virtual void    SetVolume(SoundId sound, float volume) = 0;
    virtual void    Place(SoundId sound, const Placement &placement) = 0;
    /** Whether it's still heard: false once it has played out, been stopped, or was never started. */
    virtual bool    Playing(SoundId sound) const = 0;

    /** A pool's reverb (Spu::pools, the SPU2's cores), as the game sets a core's: its mode, its work area cleared, and its return's volume (the
     *  EVOL register's share, -1 to 1). Voices in the pool reach it by their sends (Spu::mix). Its return is heard on the front pair and, in
     *  surround, around (decorrelated, as music spread all around is), so a room is heard about the listener. */
    virtual void SetReverb(std::size_t pool, ReverbMode mode, float volume) = 0;

    /** How voices read between their samples from now on. */
    virtual void SetInterpolation(Interpolation interpolation) = 0;

    /** Who hears positioned sounds (Placement::Kind::Positioned) from now on. */
    virtual void SetListener(const Listener &listener) = 0;

    /** Steps a player as sound is rendered, from the next render on (up to 16 at once), until detached. */
    virtual void Attach(std::shared_ptr<Player> player) = 0;
    /** Its sounds carry on as they are; it's let go of on the callers' side. */
    virtual void Detach(const std::shared_ptr<Player> &player) = 0;

    virtual void     SetBusVolume(Bus bus, float volume) = 0;
    virtual void     SetMasterVolume(float volume) = 0;
    /** Live: the device carries on in the new layout. */
    virtual void     SetSpeakers(Speakers speakers) = 0;
    virtual Speakers GetSpeakers() const = 0;
    virtual void     SetMusicSpread(MusicSpread spread) = 0;
    /** The device stops asking for sound, and nothing moves on, until resumed. */
    virtual void     Pause(bool paused) = 0;

    /** Without a device: the next frames, out.size() / Channels(GetSpeakers()) of them, interleaved. */
    virtual void Render(std::span<float> out) = 0;

    /** Writes everything rendered from now on to a WAV file, in the speakers' layout, until StopCapture or the speakers change. False if the file
     *  can't be made. */
    virtual bool StartCapture(const std::filesystem::path &path) = 0;
    virtual void StopCapture() = 0;
};

/** A recording decoded whole from its file's bytes (WAV, FLAC or Ogg Vorbis, told by their first bytes): one channel or two, more cut to the
 *  front pair. Null, and why in error, if it can't be. Its calls may come from any thread. */
std::shared_ptr<Samples> DecodeRecording(std::span<const std::uint8_t> bytes, std::string *error = nullptr);

/** A WAV file of 32-bit float samples, written as it goes and finished when closed: what captures write, and tests read back. */
class WavWriter {
public:
    WavWriter() = default;
    WavWriter(const WavWriter &) = delete;
    WavWriter &operator=(const WavWriter &) = delete;
    ~WavWriter();
    bool Open(const std::filesystem::path &path, int rate, Speakers speakers);
    void Write(std::span<const float> frames);
    void Close();
    bool IsOpen() const { return file_ != nullptr; }

private:
    std::FILE    *file_ = nullptr;
    std::uint64_t bytes_ = 0;
    int           rate_ = 0;
    Speakers      speakers_ = Speakers::Stereo;
};

} // namespace noktus::audio
