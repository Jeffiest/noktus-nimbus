#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <mutex>
#include <unordered_set>
#include <variant>

#include "audio/device.hpp"
#include "audio/speakers.hpp"
#include "noktus/audio.hpp"

namespace noktus::audio {

namespace {

// Gains move to where they're asked over a block, never at once, so a change of volume or place doesn't click; a block is this long at most.
constexpr std::size_t kBlockFrames = 256;
// Sounds heard at once, at most: room for them all is made at the start, so the audio thread never allocates; a start past it is refused.
constexpr std::size_t kMostSounds = 256;
// Commands waiting for the next render, room made for as many.
constexpr std::size_t kCommandRoom = 1024;
// The slowest a sound plays: never stood still, so one that isn't looped always ends.
constexpr float kLeastPitch = 1.0f / 1024.0f;

float Level(float volume) { return std::isfinite(volume) ? std::max(volume, 0.0f) : 0.0f; }

// An all-pass filter (Schroeder's): every frequency through at its own level, its phase turned, so two surrounds fed the same signal through
// different ones don't sound as one image between them, nor comb with the front.
class AllPass {
public:
    void Size(std::size_t delay) {
        line_.assign(std::max<std::size_t>(delay, 1), 0.0f);
        at_ = 0;
    }
    void Clear() {
        std::ranges::fill(line_, 0.0f);
        at_ = 0;
    }
    float Run(float in) {
        const float delayed = line_[at_];
        const float out = delayed - kGain * in;
        line_[at_] = in + kGain * out;
        at_ = at_ + 1 == line_.size() ? 0 : at_ + 1;
        return out;
    }

private:
    static constexpr float kGain = 0.5f;
    std::vector<float>     line_ = {0.0f};
    std::size_t            at_ = 0;
};

// Three all-passes a surround, of delays (in frames at 48 kHz, primes, 2 to 11 milliseconds) no two surrounds share.
class Decorrelator {
public:
    void Size(int rate) {
        static constexpr std::array<std::array<std::size_t, 3>, 4> kDelays = {{{113, 337, 509}, {127, 359, 541}, {149, 293, 467}, {163, 311, 487}}};
        for (std::size_t surround = 0; surround < 4; surround++) {
            for (std::size_t stage = 0; stage < 3; stage++) {
                stages_[surround][stage].Size(kDelays[surround][stage] * static_cast<std::size_t>(std::max(rate, 1)) / 48000);
            }
        }
    }
    void Clear() {
        for (auto &surround : stages_) {
            for (AllPass &stage : surround) {
                stage.Clear();
            }
        }
    }
    // The back left, back right, side left and side right in turn.
    float Run(std::size_t surround, float in) {
        for (AllPass &stage : stages_[surround]) {
            in = stage.Run(in);
        }
        return in;
    }

private:
    std::array<std::array<AllPass, 3>, 4> stages_;
};

struct Voice {
    std::uint64_t                  id = 0;
    std::shared_ptr<const Samples> samples;
    Play                           play;
    double                         position = 0.0;
    PairGains                      gains;          // as heard at the end of the last block
    float                          share = 0.0f;   // and the surround bed's
    bool                           placed = false; // gains set yet: a new voice starts where it's asked, not ramped up from silence
    bool                           stopping = false;
    bool                           ended = false;
};

struct StartCommand {
    std::uint64_t                  id;
    std::shared_ptr<const Samples> samples;
    Play                           play;
};
struct StopCommand {
    std::uint64_t id;
};
struct VolumeCommand {
    std::uint64_t id;
    float         volume;
};
struct PlaceCommand {
    std::uint64_t id;
    Placement     placement;
};
struct BusCommand {
    Bus   bus;
    float volume;
};
struct MasterCommand {
    float volume;
};
struct SpreadCommand {
    MusicSpread spread;
};
using Command = std::variant<StartCommand, StopCommand, VolumeCommand, PlaceCommand, BusCommand, MasterCommand, SpreadCommand>;

class Engine final : public AudioEngine {
public:
    explicit Engine(const AudioHost &host) : rate_(std::max(host.sample_rate, 8000)), speakers_(host.speakers), spread_(host.music_spread) {
        bus_volumes_.fill(1.0f);
        decorrelator_.Size(rate_);
        voices_.reserve(kMostSounds);
        pending_.reserve(kCommandRoom);
        taken_.reserve(kCommandRoom);
        retired_.reserve(kMostSounds * 2);
        bed_.reserve(kBlockFrames * 2);
        if (host.device) {
            has_device_ = device_.Open(rate_, Channels(host.speakers), [this](std::span<float> frames, std::size_t) { Mix(frames); });
        }
    }

    ~Engine() override {
        device_.Close(); // nothing renders past here
        std::lock_guard capture(capture_mutex_);
        capture_.Close();
    }

    bool HasDevice() const override { return has_device_; }

    SoundId Start(std::shared_ptr<const Samples> samples, const Play &play) override {
        if (samples == nullptr || samples->channels < 1 || samples->channels > 2 || samples->Frames() == 0 || samples->rate <= 0) {
            return SoundId::None;
        }
        FreeRetired();
        const std::uint64_t id = next_id_.fetch_add(1) + 1;
        {
            std::lock_guard live(live_mutex_);
            live_.insert(id);
        }
        Send(StartCommand{id, std::move(samples), play});
        return static_cast<SoundId>(id);
    }

    void Stop(SoundId sound) override {
        FreeRetired();
        const auto id = static_cast<std::uint64_t>(sound);
        {
            std::lock_guard live(live_mutex_);
            live_.erase(id);
        }
        Send(StopCommand{id});
    }

    void SetVolume(SoundId sound, float volume) override { Send(VolumeCommand{static_cast<std::uint64_t>(sound), volume}); }
    void Place(SoundId sound, const Placement &placement) override { Send(PlaceCommand{static_cast<std::uint64_t>(sound), placement}); }

    bool Playing(SoundId sound) const override {
        std::lock_guard live(live_mutex_);
        return live_.contains(static_cast<std::uint64_t>(sound));
    }

    void SetBusVolume(Bus bus, float volume) override { Send(BusCommand{bus, volume}); }
    void SetMasterVolume(float volume) override { Send(MasterCommand{volume}); }
    void SetMusicSpread(MusicSpread spread) override { Send(SpreadCommand{spread}); }

    void SetSpeakers(Speakers speakers) override {
        device_.SetChannels(Channels(speakers), [&] {
            speakers_.store(speakers);
            std::lock_guard capture(capture_mutex_);
            capture_.Close(); // its file holds the old layout
        });
    }
    Speakers GetSpeakers() const override { return speakers_.load(); }

    void Pause(bool paused) override {
        paused_.store(paused);
        device_.Pause(paused);
    }

    void Render(std::span<float> out) override {
        if (has_device_) {
            std::ranges::fill(out, 0.0f); // the device's thread renders
            return;
        }
        Mix(out);
    }

    bool StartCapture(const std::filesystem::path &path) override {
        std::lock_guard capture(capture_mutex_);
        return capture_.Open(path, rate_, speakers_.load());
    }
    void StopCapture() override {
        std::lock_guard capture(capture_mutex_);
        capture_.Close();
    }

private:
    // What the audio thread let go of is freed here, on the callers' side: a sound's samples may be megabytes.
    void FreeRetired() {
        std::vector<std::shared_ptr<const Samples>> freed;
        {
            std::lock_guard retired(retired_mutex_);
            if (retired_.empty()) {
                return;
            }
            freed.reserve(retired_.size());
            for (auto &samples : retired_) {
                freed.push_back(std::move(samples));
            }
            retired_.clear(); // keeps its room
        }
    }

    // On the audio thread: passed back to the callers' side to be freed, unless that's full (nobody starting or stopping anything for a long while).
    void Retire(std::shared_ptr<const Samples> &&samples) {
        std::lock_guard retired(retired_mutex_);
        if (retired_.size() < retired_.capacity()) {
            retired_.push_back(std::move(samples));
        }
    }

    void Send(Command &&command) {
        std::lock_guard pending(pending_mutex_);
        pending_.push_back(std::move(command));
    }

    Voice *Find(std::uint64_t id) {
        const auto found = std::ranges::find(voices_, id, &Voice::id);
        return found == voices_.end() ? nullptr : &*found;
    }

    void Apply(Command &command) {
        std::visit(
            [&](auto &step) {
                using Step = std::decay_t<decltype(step)>;
                if constexpr (std::is_same_v<Step, StartCommand>) {
                    if (voices_.size() < kMostSounds) {
                        voices_.push_back({.id = step.id, .samples = std::move(step.samples), .play = step.play});
                    } else {
                        std::lock_guard live(live_mutex_);
                        live_.erase(step.id); // no room: never heard
                        Retire(std::move(step.samples));
                    }
                } else if constexpr (std::is_same_v<Step, StopCommand>) {
                    if (Voice *voice = Find(step.id)) {
                        voice->stopping = true;
                    }
                } else if constexpr (std::is_same_v<Step, VolumeCommand>) {
                    if (Voice *voice = Find(step.id)) {
                        voice->play.volume = step.volume;
                    }
                } else if constexpr (std::is_same_v<Step, PlaceCommand>) {
                    if (Voice *voice = Find(step.id)) {
                        voice->play.placement = step.placement;
                    }
                } else if constexpr (std::is_same_v<Step, BusCommand>) {
                    bus_volumes_[std::min(static_cast<std::size_t>(step.bus), kBuses - 1)] = Level(step.volume);
                } else if constexpr (std::is_same_v<Step, MasterCommand>) {
                    master_ = Level(step.volume);
                } else if constexpr (std::is_same_v<Step, SpreadCommand>) {
                    spread_ = step.spread;
                }
            },
            command);
    }

    // On the device's thread, or the caller's without a device.
    void Mix(std::span<float> out) {
        std::ranges::fill(out, 0.0f);
        {
            std::lock_guard pending(pending_mutex_);
            taken_.swap(pending_);
        }
        for (Command &command : taken_) {
            Apply(command);
        }
        taken_.clear();
        const Speakers    speakers = speakers_.load();
        const std::size_t channels = Channels(speakers);
        if (speakers != mixed_speakers_) {
            mixed_speakers_ = speakers;
            decorrelator_.Clear();
            for (Voice &voice : voices_) {
                voice.placed = false; // placed again on the new speakers at once
            }
        }
        if (paused_.load()) {
            return;
        }
        const std::size_t frames = out.size() / channels;
        for (std::size_t first = 0; first < frames; first += kBlockFrames) {
            const std::size_t count = std::min(kBlockFrames, frames - first);
            MixBlock(out.subspan(first * channels, count * channels), speakers, channels, count);
        }
        bool ended = false;
        for (const Voice &voice : voices_) {
            ended = ended || voice.ended;
        }
        if (ended) {
            {
                std::lock_guard live(live_mutex_);
                for (const Voice &voice : voices_) {
                    if (voice.ended) {
                        live_.erase(voice.id);
                    }
                }
            }
            for (Voice &voice : voices_) {
                if (voice.ended) {
                    Retire(std::move(voice.samples));
                }
            }
            std::erase_if(voices_, [](const Voice &voice) { return voice.ended; });
        }
        // A capture is a tool, not play: its file is written here, on the audio thread, which a slow disk could hold up.
        std::lock_guard capture(capture_mutex_);
        capture_.Write(out.first(frames * channels));
    }

    void MixBlock(std::span<float> out, Speakers speakers, std::size_t channels, std::size_t count) {
        bed_.assign(count * 2, 0.0f);
        for (Voice &voice : voices_) {
            if (voice.ended) {
                continue;
            }
            const float level = voice.stopping ? 0.0f : master_ * bus_volumes_[std::min(static_cast<std::size_t>(voice.play.bus), kBuses - 1)] * Level(voice.play.volume);
            const Samples &samples = *voice.samples;
            const bool     pair = samples.channels == 2;
            PairGains      target;
            if (pair) {
                target = PlacePair(speakers, voice.play.placement, spread_);
            } else {
                target.left = PlaceMono(speakers, voice.play.placement);
            }
            for (std::size_t c = 0; c < kMostChannels; c++) {
                target.left[c] *= level;
                target.right[c] *= level;
            }
            const float share = pair ? AroundShare(speakers, voice.play.placement, spread_) * level : 0.0f;
            if (!voice.placed) {
                voice.gains = target;
                voice.share = share;
                voice.placed = true;
            }
            const double      step = static_cast<double>(samples.rate) / static_cast<double>(rate_) * (std::isfinite(voice.play.pitch) ? std::max(voice.play.pitch, kLeastPitch) : 1.0f);
            const std::size_t length = samples.Frames();
            const auto        sample = [&](std::size_t frame, std::size_t channel) {
                if (frame >= length) {
                    if (!voice.play.loop) {
                        return 0.0f;
                    }
                    frame %= length;
                }
                return samples.data[frame * static_cast<std::size_t>(samples.channels) + channel];
            };
            for (std::size_t n = 0; n < count; n++) {
                if (voice.position >= static_cast<double>(length)) {
                    if (!voice.play.loop) {
                        voice.ended = true;
                        break;
                    }
                    voice.position = std::fmod(voice.position, static_cast<double>(length));
                }
                const auto  at = static_cast<std::size_t>(voice.position);
                const auto  along = static_cast<float>(voice.position - static_cast<double>(at));
                const float t = static_cast<float>(n + 1) / static_cast<float>(count);
                float      *frame = out.data() + n * channels;
                const float left = sample(at, 0) + (sample(at + 1, 0) - sample(at, 0)) * along;
                if (pair) {
                    const float right = sample(at, 1) + (sample(at + 1, 1) - sample(at, 1)) * along;
                    for (std::size_t c = 0; c < channels; c++) {
                        frame[c] += left * (voice.gains.left[c] + (target.left[c] - voice.gains.left[c]) * t) +
                                    right * (voice.gains.right[c] + (target.right[c] - voice.gains.right[c]) * t);
                    }
                    const float bed = voice.share + (share - voice.share) * t;
                    bed_[n * 2] += left * bed;
                    bed_[n * 2 + 1] += right * bed;
                } else {
                    for (std::size_t c = 0; c < channels; c++) {
                        frame[c] += left * (voice.gains.left[c] + (target.left[c] - voice.gains.left[c]) * t);
                    }
                }
                voice.position += step;
            }
            voice.gains = target;
            voice.share = share;
            if (voice.stopping) {
                voice.ended = true; // faded out over this block
            }
        }
        // Music spread all around: its sides on the surrounds, each through its own decorrelator.
        if (speakers == Speakers::Surround51 || speakers == Speakers::Surround71) {
            for (std::size_t n = 0; n < count; n++) {
                float *frame = out.data() + n * channels;
                frame[4] += decorrelator_.Run(0, bed_[n * 2]);
                frame[5] += decorrelator_.Run(1, bed_[n * 2 + 1]);
                if (speakers == Speakers::Surround71) {
                    frame[6] += decorrelator_.Run(2, bed_[n * 2]);
                    frame[7] += decorrelator_.Run(3, bed_[n * 2 + 1]);
                }
                frame[kLfe] = 0.0f; // bass is the receiver's to manage
            }
        }
    }

    const int                    rate_;
    std::atomic<Speakers>        speakers_;
    std::atomic<bool>            paused_{false};
    std::atomic<std::uint64_t>   next_id_{0};
    bool                         has_device_ = false;
    Device                       device_;
    std::mutex                   pending_mutex_;
    std::vector<Command>         pending_;
    mutable std::mutex           live_mutex_;
    std::unordered_set<std::uint64_t> live_;
    std::mutex                   capture_mutex_;
    WavWriter                    capture_;
    // The rendering side's own, touched only while mixing.
    std::vector<Command>         taken_;
    std::vector<Voice>           voices_;
    std::array<float, kBuses>    bus_volumes_{};
    float                        master_ = 1.0f;
    MusicSpread                  spread_;
    Speakers                     mixed_speakers_ = Speakers::Stereo;
    Decorrelator                 decorrelator_;
    std::vector<float>           bed_;
    std::mutex                   retired_mutex_;
    std::vector<std::shared_ptr<const Samples>> retired_;
};

} // namespace

std::unique_ptr<AudioEngine> AudioEngine::Create(const AudioHost &host) { return std::make_unique<Engine>(host); }

} // namespace noktus::audio
