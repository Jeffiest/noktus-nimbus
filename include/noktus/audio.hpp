#pragma once

// Noktus's audio: sounds as objects, each placed by where it's heard, rendered onto the speakers there are (docs/AUDIO_PLAN.md, "Home theatre").

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <span>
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

/** Where a sound is heard. */
struct Placement {
    enum class Kind : std::uint8_t {
        Front,     /**< On the front pair, panned as a stereo mix pans it: the side it's panned to at full, the other side less, to nothing at the edge. */
        Around,    /**< A stereo pair spread as the music is (MusicSpread). A one-channel sound is heard in front, centred. */
        Direction, /**< From a direction around the listener, between the two speakers nearest it; in stereo, panned as Front by how far to a side. */
    };
    Kind  kind = Kind::Front;
    float pan = 0.0f;     /**< Front: -1 left, 0 centre, 1 right. */
    float azimuth = 0.0f; /**< Direction: radians from straight ahead, positive to the right, either way round to pi behind. */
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

/** How a sound is started. */
struct Play {
    Bus       bus = Bus::Effects;
    Placement placement;
    float     volume = 1.0f; /**< A linear gain. */
    float     pitch = 1.0f;  /**< Played this much faster (and higher); never slower than a 1024th. */
    bool      loop = false;  /**< From the end back to the start, until stopped. */
};

struct AudioHost {
    int         sample_rate = 48000;
    Speakers    speakers = Speakers::Stereo;
    MusicSpread music_spread = MusicSpread::AllAround;
    bool        device = true; /**< Plays on the system's default output. Without one (tests, captures timed by the caller), Render gives the frames. */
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
    virtual void    SetVolume(SoundId sound, float volume) = 0;
    virtual void    Place(SoundId sound, const Placement &placement) = 0;
    /** Whether it's still heard: false once it has played out, been stopped, or was never started. */
    virtual bool    Playing(SoundId sound) const = 0;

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
