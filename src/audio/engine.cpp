#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <mutex>
#include <unordered_set>
#include <variant>

#include "audio/device.hpp"
#include "audio/reverb.hpp"
#include "audio/speakers.hpp"
#include "audio/spu.hpp"
#include "noktus/audio.hpp"

namespace noktus::audio {

namespace {

// The output's peaks eased (AudioHost::limiter): a gain looking this far ahead, easing down to a peak before it's heard and back up after.
class Limiter {
public:
    // Room made for the most channels there are, so a change of speakers on the audio thread allocates nothing.
    void Make(int rate) {
        look_ = std::max<std::size_t>(static_cast<std::size_t>(rate) / 500, 1); // 2 ms
        delay_.reserve(look_ * kMostChannels);
        peaks_.reserve(look_);
        rate_ = rate;
    }

    void Reset(std::size_t channels) {
        channels_ = std::min(channels, kMostChannels);
        const int rate = rate_;
        delay_.assign(look_ * channels_, 0.0f);
        peaks_.assign(look_, 0.0f);
        at_ = 0;
        gain_ = 1.0f;
        attack_ = 1.0f - std::exp(-5.0f / static_cast<float>(look_));           // within the lookahead
        release_ = 1.0f - std::exp(-1.0f / (0.25f * static_cast<float>(rate))); // a quarter second
    }

    void Process(std::span<float> frames) {
        const std::size_t count = channels_ > 0 ? frames.size() / channels_ : 0;
        for (std::size_t n = 0; n < count; n++) {
            float *frame = frames.data() + n * channels_;
            float  peak = 0.0f;
            for (std::size_t c = 0; c < channels_; c++) {
                peak = std::max(peak, std::abs(frame[c]));
            }
            // The frame leaving now, the oldest in the window, and the one arriving.
            const float leaving = peaks_[at_];
            peaks_[at_] = std::isfinite(peak) ? peak : 0.0f;
            const float loudest = std::max(*std::ranges::max_element(peaks_), leaving);
            const float target = loudest > kCeiling ? kCeiling / loudest : 1.0f;
            gain_ += (target - gain_) * (target < gain_ ? attack_ : release_);
            // The easing comes within a hair of its target in time; the frame leaving is held under the ceiling exactly.
            const float gain = leaving > kCeiling ? std::min(gain_, kCeiling / leaving) : gain_;
            for (std::size_t c = 0; c < channels_; c++) {
                float      &held = delay_[at_ * channels_ + c];
                const float out = held;
                held = std::isfinite(frame[c]) ? frame[c] : 0.0f;
                frame[c] = std::clamp(out * gain, -1.0f, 1.0f);
            }
            at_ = at_ + 1 == look_ ? 0 : at_ + 1;
        }
    }

private:
    static constexpr float kCeiling = 0.98f;
    std::size_t            channels_ = 0;
    std::size_t            look_ = 1;
    std::vector<float>     delay_;
    std::vector<float>     peaks_;
    std::size_t            at_ = 0;
    float                  gain_ = 1.0f;
    float                  attack_ = 1.0f;
    float                  release_ = 0.0f;
    int                    rate_ = 48000;
};

// Players stepped at once, at most (Attach).
constexpr std::size_t kMostPlayers = 16;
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

// A sound played as the SPU2 plays a voice (Play::spu): its envelope, its pitch counter's place in the samples, and the four it last read.
struct SpuState {
    spu::Envelope      envelope;
    std::uint32_t      counter = 0; // within the sample read last, 0x1000 a sample
    std::size_t        at = 0;      // the sample read last
    std::array<int, 4> recent{};    // oldest first
    double             ticks = 0.0; // the SPU2's clock owed, where the engine's rate isn't its own
    int                value = 0;   // what it gave last
    int                pool = -1;
    std::uint64_t      started = 0; // which start, for the oldest in a pool
};

struct Voice {
    std::uint64_t                  id = 0;
    std::shared_ptr<const Samples> samples;
    Play                           play;
    double                         position = 0.0;
    std::optional<SpuState>        spu;
    PairGains                      gains;          // as heard at the end of the last block
    float                          share = 0.0f;   // and the surround bed's
    bool                           placed = false; // gains set yet: a new voice starts where it's asked, not ramped up from silence
    bool                           stopping = false;
    bool                           ended = false;
    bool                           held = false; // silent where it stands (Hold)
};

struct StartCommand {
    std::uint64_t                  id;
    std::shared_ptr<const Samples> samples;
    Play                           play;
};
struct StopCommand {
    std::uint64_t id;
};

struct ReleaseCommand {
    std::uint64_t id;
};

struct HoldCommand {
    std::uint64_t id;
    bool          held;
};

struct PoolCommand {
    std::size_t pool;
};
struct PitchCommand {
    std::uint64_t id;
    float         pitch;
};
struct VolumeCommand {
    std::uint64_t id;
    float         volume;
};
struct PlaceCommand {
    std::uint64_t id;
    Placement     placement;
};

struct AttachCommand {
    std::shared_ptr<Player> player;
};

struct DetachCommand {
    Player *player;
};

struct ReverbCommand {
    std::size_t pool;
    ReverbMode  mode;
    float       volume;
};

struct InterpolationCommand {
    Interpolation interpolation;
};
struct ListenerCommand {
    Listener listener;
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

using Command = std::variant<StartCommand, StopCommand, ReleaseCommand, PitchCommand, VolumeCommand, PoolCommand, HoldCommand, AttachCommand, DetachCommand, ListenerCommand, ReverbCommand, InterpolationCommand, PlaceCommand, BusCommand, MasterCommand, SpreadCommand>;

class Engine final : public AudioEngine {
public:
    explicit Engine(const AudioHost &host) : rate_(std::max(host.sample_rate, 8000)), speakers_(host.speakers), spread_(host.music_spread) {
        bus_volumes_.fill(1.0f);
        decorrelator_.Size(rate_);
        limiting_ = host.limiter;
        limiter_.Make(rate_);
        limiter_.Reset(Channels(host.speakers));
        voices_.reserve(kMostSounds);
        pending_.reserve(kCommandRoom);
        taken_.reserve(kCommandRoom);
        retired_.reserve(kMostSounds * 2);
        players_.reserve(kMostPlayers);
        for (auto &send : sends_) {
            send.reserve(kBlockFrames * 2);
        }
        wet_.reserve(kBlockFrames * 2);
        stepped_.reserve(kMostPlayers);
        let_go_.reserve(kMostPlayers * 2);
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
        if (play.spu && (samples->channels != 1 || (play.loop && play.spu->loop_start >= samples->Frames()))) {
            return SoundId::None; // a voice is one channel, and loops within itself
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

    void Release(SoundId sound) override {
        FreeRetired();
        Send(ReleaseCommand{static_cast<std::uint64_t>(sound)});
    }

    void SetPitch(SoundId sound, float pitch) override {
        FreeRetired();
        Send(PitchCommand{static_cast<std::uint64_t>(sound), pitch});
    }

    void SetVolume(SoundId sound, float volume) override {
        FreeRetired();
        Send(VolumeCommand{static_cast<std::uint64_t>(sound), volume});
    }

    void Place(SoundId sound, const Placement &placement) override {
        FreeRetired();
        Send(PlaceCommand{static_cast<std::uint64_t>(sound), placement});
    }

    bool Playing(SoundId sound) const override {
        std::lock_guard live(live_mutex_);
        return live_.contains(static_cast<std::uint64_t>(sound));
    }

    void Attach(std::shared_ptr<Player> player) override {
        FreeRetired();
        if (player != nullptr) {
            Send(AttachCommand{std::move(player)});
        }
    }

    void Detach(const std::shared_ptr<Player> &player) override { Send(DetachCommand{player.get()}); }

    void SetListener(const Listener &listener) override { Send(ListenerCommand{listener}); }

    void ReleasePool(std::size_t pool) override { Send(PoolCommand{pool}); }

    void Hold(SoundId sound, bool held) override { Send(HoldCommand{static_cast<std::uint64_t>(sound), held}); }

    void SetInterpolation(Interpolation interpolation) override { Send(InterpolationCommand{interpolation}); }

    void SetReverb(std::size_t pool, ReverbMode mode, float volume) override {
        if (pool < kPools) {
            Send(ReverbCommand{pool, mode, volume});
        }
    }

    void SetBusVolume(Bus bus, float volume) override {
        FreeRetired();
        Send(BusCommand{bus, volume});
    }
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
        FreeRetired(); // here the callers' own thread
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
        std::vector<std::shared_ptr<Player>>        players;
        {
            std::lock_guard retired(retired_mutex_);
            for (auto &player : let_go_) {
                players.push_back(std::move(player));
            }
            let_go_.clear();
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

    // On the audio thread: a player let go of goes back to the callers' side to be freed, as samples do.
    void LetGo(std::shared_ptr<Player> &&player) {
        std::lock_guard retired(retired_mutex_);
        if (let_go_.size() < let_go_.capacity()) {
            let_go_.push_back(std::move(player));
        }
    }

    // For players on the audio thread (VoiceControl): straight onto the voices, at once.
    SoundId StartVoice(const std::shared_ptr<const Samples> &samples, const Play &play) {
        if (samples == nullptr || samples->channels < 1 || samples->channels > 2 || samples->Frames() == 0 || samples->rate <= 0 ||
            (play.spu && (samples->channels != 1 || (play.loop && play.spu->loop_start >= samples->Frames()))) || voices_.size() >= kMostSounds) {
            return SoundId::None;
        }
        if (play.spu && play.spu->pools != 0) {
            TakeRoom(*play.spu);
        }
        const std::uint64_t id = next_id_.fetch_add(1) + 1;
        Voice              &voice = voices_.emplace_back(Voice{.id = id, .samples = samples, .play = play});
        voice.position = static_cast<double>(voice.play.start);
        if (voice.play.spu) {
            StartSpu(voice);
        }
        return static_cast<SoundId>(id);
    }

    void StopVoice(SoundId sound) {
        if (Voice *voice = Find(static_cast<std::uint64_t>(sound))) {
            voice->stopping = true;
        }
    }

    void ReleaseVoice(SoundId sound) {
        if (Voice *voice = Find(static_cast<std::uint64_t>(sound))) {
            if (voice->spu) {
                voice->spu->envelope.Release();
            } else {
                voice->stopping = true;
            }
        }
    }

    void VolumeOf(SoundId sound, float volume) {
        if (Voice *voice = Find(static_cast<std::uint64_t>(sound))) {
            voice->play.volume = volume;
        }
    }

    void PlaceVoice(SoundId sound, const Placement &placement) {
        if (Voice *voice = Find(static_cast<std::uint64_t>(sound))) {
            voice->play.placement = placement;
        }
    }

    void PitchOf(SoundId sound, float pitch) {
        if (Voice *voice = Find(static_cast<std::uint64_t>(sound))) {
            voice->play.pitch = pitch;
        }
    }

    bool Sounding(SoundId sound) const {
        const auto found = std::ranges::find(voices_, static_cast<std::uint64_t>(sound), &Voice::id);
        return found != voices_.end() && !found->ended && !found->stopping;
    }

    // What players are given: the engine's voices, on the audio thread.
    class RenderVoices final : public VoiceControl {
    public:
        explicit RenderVoices(Engine &engine) : engine_(engine) {}

        SoundId Start(const std::shared_ptr<const Samples> &samples, const Play &play) override { return engine_.StartVoice(samples, play); }

        void Stop(SoundId sound) override { engine_.StopVoice(sound); }

        void Release(SoundId sound) override { engine_.ReleaseVoice(sound); }

        void SetVolume(SoundId sound, float volume) override { engine_.VolumeOf(sound, volume); }

        void Place(SoundId sound, const Placement &placement) override { engine_.PlaceVoice(sound, placement); }

        void SetPitch(SoundId sound, float pitch) override { engine_.PitchOf(sound, pitch); }

        bool Playing(SoundId sound) const override { return engine_.Sounding(sound); }

        int Rate() const override { return engine_.rate_; }

    private:
        Engine &engine_;
    };

    // The players stepped, the stretch cut where one is next due.
    std::size_t StepPlayers(std::size_t count) {
        for (std::size_t i = 0; i < players_.size(); i++) {
            const std::size_t elapsed = stepped_[i] ? elapsed_ : 0;
            stepped_[i] = true;
            count = std::clamp<std::size_t>(players_[i]->Step(render_voices_, elapsed, count), 1, count);
        }
        elapsed_ = 0;
        return count;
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
                    // Room in its pool made only where there's room among all sounds: a start that can't be heard gives up nothing.
                    if (step.play.spu && step.play.spu->pools != 0 && voices_.size() < kMostSounds) {
                        TakeRoom(*step.play.spu);
                    }
                    if (voices_.size() < kMostSounds) {
                        Voice &voice = voices_.emplace_back(Voice{.id = step.id, .samples = std::move(step.samples), .play = step.play});
                        voice.position = static_cast<double>(voice.play.start);
                        if (voice.play.spu) {
                            StartSpu(voice);
                        }
                    } else {
                        std::lock_guard live(live_mutex_);
                        live_.erase(step.id); // no room: never heard
                        Retire(std::move(step.samples));
                    }
                } else if constexpr (std::is_same_v<Step, StopCommand>) {
                    if (Voice *voice = Find(step.id)) {
                        voice->stopping = true;
                    }
                } else if constexpr (std::is_same_v<Step, ReleaseCommand>) {
                    if (Voice *voice = Find(step.id)) {
                        if (voice->spu) {
                            voice->spu->envelope.Release();
                        } else {
                            voice->stopping = true;
                        }
                    }
                } else if constexpr (std::is_same_v<Step, PitchCommand>) {
                    if (Voice *voice = Find(step.id)) {
                        voice->play.pitch = step.pitch;
                    }
                } else if constexpr (std::is_same_v<Step, VolumeCommand>) {
                    if (Voice *voice = Find(step.id)) {
                        voice->play.volume = step.volume;
                    }
                } else if constexpr (std::is_same_v<Step, PlaceCommand>) {
                    if (Voice *voice = Find(step.id)) {
                        voice->play.placement = step.placement;
                    }
                } else if constexpr (std::is_same_v<Step, AttachCommand>) {
                    if (players_.size() < kMostPlayers && std::ranges::find(players_, step.player) == players_.end()) {
                        players_.push_back(std::move(step.player));
                        stepped_.push_back(false);
                    } else {
                        LetGo(std::move(step.player));
                    }
                } else if constexpr (std::is_same_v<Step, DetachCommand>) {
                    for (std::size_t i = 0; i < players_.size(); i++) {
                        if (players_[i].get() == step.player) {
                            LetGo(std::move(players_[i]));
                            players_.erase(players_.begin() + static_cast<std::ptrdiff_t>(i));
                            stepped_.erase(stepped_.begin() + static_cast<std::ptrdiff_t>(i));
                            break;
                        }
                    }
                } else if constexpr (std::is_same_v<Step, ReverbCommand>) {
                    reverbs_[step.pool].Set(step.mode, step.volume);
                } else if constexpr (std::is_same_v<Step, InterpolationCommand>) {
                    interpolation_ = step.interpolation;
                } else if constexpr (std::is_same_v<Step, HoldCommand>) {
                    if (Voice *voice = Find(step.id)) {
                        voice->held = step.held;
                    }
                } else if constexpr (std::is_same_v<Step, PoolCommand>) {
                    for (Voice &voice : voices_) {
                        if (voice.spu && voice.spu->pool == static_cast<int>(step.pool)) {
                            voice.spu->envelope.Release();
                        }
                    }
                } else if constexpr (std::is_same_v<Step, ListenerCommand>) {
                    listener_ = step.listener;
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

    // A voice's start, as the SPU2's key on: its envelope from silence, its first sample read, the pool with the most room taken.
    void StartSpu(Voice &voice) {
        const Spu &asked = *voice.play.spu;
        SpuState  &state = voice.spu.emplace();
        state.envelope.Start(asked.adsr1, asked.adsr2);
        state.recent = {0, 0, 0, SpuSample(*voice.samples, 0)};
        state.started = ++starts_;
        state.pool = PoolFor(asked.pools);
    }

    // The pool of those asked with the most room, the first of them where they're level.
    int PoolFor(std::uint8_t pools) const {
        int         best = -1;
        std::size_t best_used = 0;
        for (int pool = 0; pool < static_cast<int>(kPools); pool++) {
            if ((pools & (1u << pool)) == 0) {
                continue;
            }
            const std::size_t used = static_cast<std::size_t>(std::ranges::count_if(voices_, [&](const Voice &v) { return v.spu && !v.ended && v.spu->pool == pool; }));
            if (best < 0 || used < best_used) {
                best = pool;
                best_used = used;
            }
        }
        return best;
    }

    // Before a voice starts in a full pool: the pool's quietest voice let go of, else its oldest, is given up at once, as the SPU2's voice is when
    // keyed on again.
    void TakeRoom(const Spu &asked) {
        const int pool = PoolFor(asked.pools);
        if (pool < 0) {
            return;
        }
        Voice      *victim = nullptr;
        std::size_t used = 0;
        for (Voice &voice : voices_) {
            if (!voice.spu || voice.ended || voice.spu->pool != pool) {
                continue;
            }
            used++;
            const bool released = voice.spu->envelope.Now() == spu::Envelope::Phase::Release;
            if (victim == nullptr) {
                victim = &voice;
                continue;
            }
            const bool victim_released = victim->spu->envelope.Now() == spu::Envelope::Phase::Release;
            if (released != victim_released) {
                victim = released ? &voice : victim;
            } else if (released ? voice.spu->envelope.Level() < victim->spu->envelope.Level() : voice.spu->started < victim->spu->started) {
                victim = &voice;
            }
        }
        if (used >= kPoolVoices && victim != nullptr) {
            victim->ended = true;
            victim->spu->envelope.Silence();
        }
    }

    // A sample as the hardware holds it: 16 bits, from the float.
    static int SpuSample(const Samples &samples, std::size_t at) {
        return static_cast<int>(std::lround(std::clamp(samples.data[at] * 32768.0f, -32768.0f, 32767.0f)));
    }

    // The voice's next value at the SPU2's clock: read through the table where the counter stands, through its envelope; then a tick of the
    // envelope, and the counter on by the pitch register, reading the next samples as it passes them, back to the loop's start at the end, or
    // silent there without a loop.
    void TickSpu(Voice &voice, std::uint32_t pitch) {
        SpuState      &state = *voice.spu;
        const Samples &samples = *voice.samples;
        const int      interpolated = interpolation_ == Interpolation::Cubic ? spu::InterpolateCubic(state.recent, state.counter)
                                                                             : spu::Interpolate(state.recent, static_cast<int>(state.counter >> 4));
        state.value = (interpolated * state.envelope.Level()) >> 15;
        state.envelope.Tick();
        state.counter += pitch;
        while (state.counter >= 0x1000) {
            state.counter -= 0x1000;
            state.at++;
            if (state.at >= samples.Frames()) {
                if (!voice.play.loop) {
                    state.envelope.Silence(); // its last block had no loop: the voice falls silent
                    return;
                }
                state.at = voice.play.spu->loop_start;
            }
            state.recent = {state.recent[1], state.recent[2], state.recent[3], SpuSample(samples, state.at)};
        }
    }

    // The pitch register for a voice: its pitch times its samples' rate over the SPU2's clock, 0x1000 at the clock's rate, at most 0x3FFF.
    static std::uint32_t SpuPitch(const Voice &voice) {
        const double pitch = std::isfinite(voice.play.pitch) ? std::max(voice.play.pitch, kLeastPitch) : 1.0f;
        const double reg = pitch * static_cast<double>(voice.samples->rate) / static_cast<double>(spu::kClock) * 4096.0;
        return static_cast<std::uint32_t>(std::lround(std::clamp(reg, 1.0, static_cast<double>(spu::kMostPitch)))); // held before it's rounded
    }

    // Ended voices let go of after each stretch, so their room is free for the next even within one long render.
    void ClearEnded() {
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
            limiter_.Reset(channels);
            for (Voice &voice : voices_) {
                voice.placed = false; // placed again on the new speakers at once
            }
        }
        if (paused_.load()) {
            return;
        }
        const std::size_t frames = out.size() / channels;
        for (std::size_t first = 0; first < frames;) {
            const std::size_t count = StepPlayers(std::min(kBlockFrames, frames - first));
            MixBlock(out.subspan(first * channels, count * channels), speakers, channels, count);
            ClearEnded();
            elapsed_ += count;
            first += count;
        }
        if (limiting_) {
            limiter_.Process(out.first(frames * channels));
        }
        // A capture is a tool, not play: its file is written here, on the audio thread, which a slow disk could hold up.
        std::lock_guard capture(capture_mutex_);
        capture_.Write(out.first(frames * channels));
    }

    void MixBlock(std::span<float> out, Speakers speakers, std::size_t channels, std::size_t count) {
        bed_.assign(count * 2, 0.0f);
        for (std::size_t pool = 0; pool < kPools; pool++) {
            if (reverbs_[pool].On()) {
                sends_[pool].assign(count * 2, 0.0f);
            }
        }
        for (Voice &voice : voices_) {
            if (voice.ended) {
                continue;
            }
            if (voice.held) {
                // Held: silent where it stands, its place kept. Stopped while held it ends at once, not fading from where it was held.
                voice.ended = voice.stopping;
                continue;
            }
            const float level = voice.stopping ? 0.0f : master_ * bus_volumes_[std::min(static_cast<std::size_t>(voice.play.bus), kBuses - 1)] * Level(voice.play.volume);
            const Samples &samples = *voice.samples;
            const bool     pair = samples.channels == 2;
            PairGains      target;
            if (pair) {
                target = PlacePair(speakers, voice.play.placement, spread_, listener_);
            } else {
                target.left = PlaceMono(speakers, voice.play.placement, listener_);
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
            // Looped, from its loop's end back to its loop's start (by default, the whole of it).
            const std::size_t end = voice.play.loop && voice.play.loop_end > 0 ? std::min(voice.play.loop_end, length) : length;
            // An empty or backward region loops from the start to its end.
            const std::size_t back = voice.play.loop && voice.play.loop_start < end ? voice.play.loop_start : 0;
            const auto        sample = [&](std::size_t frame, std::size_t channel) {
                if (frame >= end) {
                    if (!voice.play.loop) {
                        return 0.0f;
                    }
                    frame = back + (frame - back) % (end - back);
                }
                return samples.data[frame * static_cast<std::size_t>(samples.channels) + channel];
            };
            if (voice.spu) {
                // At the SPU2's clock: a tick a frame at 48 kHz, as voices are meant to be played (Play::spu). At another rate, as many as are owed,
                // its last value held between: unfiltered, a stand-in, not a resampling.
                const std::uint32_t pitch = SpuPitch(voice);
                const double        per_frame = static_cast<double>(spu::kClock) / static_cast<double>(rate_);
                // Its sends to its pool's reverb, left and right as the game pans it, at its level; its dry mix unless it has none.
                const std::uint8_t   mix = voice.play.spu->mix;
                const int            pool = voice.spu->pool;
                const bool           sends = (mix & 0x0C) != 0 && pool >= 0 && reverbs_[static_cast<std::size_t>(pool)].On();
                const bool           dry = (mix & 0x03) != 0;
                std::array<float, 2> send{};
                if (sends) {
                    const Gains sides = PlaceMono(Speakers::Stereo, voice.play.placement, listener_);
                    send = {(mix & 0x04) != 0 ? sides[0] * level : 0.0f, (mix & 0x08) != 0 ? sides[1] * level : 0.0f};
                }
                for (std::size_t n = 0; n < count; n++) {
                    voice.spu->ticks += per_frame;
                    while (voice.spu->ticks >= 1.0 && voice.spu->envelope.Now() != spu::Envelope::Phase::Off) {
                        voice.spu->ticks -= 1.0;
                        TickSpu(voice, pitch);
                    }
                    if (voice.spu->envelope.Now() == spu::Envelope::Phase::Off) {
                        voice.ended = true;
                        break;
                    }
                    const float value = static_cast<float>(voice.spu->value) * (1.0f / 32768.0f);
                    if (sends) {
                        std::vector<float> &to = sends_[static_cast<std::size_t>(pool)];
                        to[n * 2] += value * send[0];
                        to[n * 2 + 1] += value * send[1];
                    }
                    if (!dry) {
                        continue;
                    }
                    const float t = static_cast<float>(n + 1) / static_cast<float>(count);
                    float      *frame = out.data() + n * channels;
                    for (std::size_t c = 0; c < channels; c++) {
                        frame[c] += value * (voice.gains.left[c] + (target.left[c] - voice.gains.left[c]) * t);
                    }
                }
                voice.gains = target;
                voice.share = share;
                if (voice.stopping) {
                    voice.ended = true; // faded out over this block
                }
                continue;
            }
            for (std::size_t n = 0; n < count; n++) {
                if (voice.position >= static_cast<double>(end)) {
                    if (!voice.play.loop) {
                        voice.ended = true;
                        break;
                    }
                    voice.position = static_cast<double>(back) + std::fmod(voice.position - static_cast<double>(back), static_cast<double>(end - back));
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
        // Each pool's reverb: its return on the front pair (folded down in mono) and, in surround, on the bed, heard around.
        const bool surround = speakers == Speakers::Surround51 || speakers == Speakers::Surround71;
        for (std::size_t pool = 0; pool < kPools; pool++) {
            if (!reverbs_[pool].On()) {
                continue;
            }
            wet_.assign(count * 2, 0.0f);
            reverbs_[pool].Process(sends_[pool], wet_);
            for (std::size_t n = 0; n < count; n++) {
                float *frame = out.data() + n * channels;
                if (speakers == Speakers::Mono) {
                    frame[0] += 0.5f * (wet_[n * 2] + wet_[n * 2 + 1]);
                    continue;
                }
                frame[0] += wet_[n * 2];
                frame[1] += wet_[n * 2 + 1];
                if (surround) {
                    bed_[n * 2] += wet_[n * 2] * kSurroundShare;
                    bed_[n * 2 + 1] += wet_[n * 2 + 1] * kSurroundShare;
                }
            }
        }
        // Music spread all around, and the reverbs' returns: their sides on the surrounds, each through its own decorrelator.
        if (surround) {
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
    std::array<spu::Reverb, kPools>        reverbs_;    // each pool's, on the rendering side
    std::array<std::vector<float>, kPools> sends_;      // what each pool's voices send it in a block
    std::vector<float>                     wet_;        // a reverb's return in a block
    Interpolation                          interpolation_ = Interpolation::Gaussian; // on the rendering side
    bool                                   limiting_ = false;
    Limiter                                limiter_;
    Listener                          listener_;   // on the rendering side
    std::uint64_t                     starts_ = 0; // voices started on the SPU2's model, on the rendering side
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
    // Players, on the rendering side: whether each has been stepped yet, and the frames rendered since they last were.
    std::vector<std::shared_ptr<Player>> players_;
    std::vector<bool>                    stepped_;
    std::size_t                          elapsed_ = 0;
    RenderVoices                         render_voices_{*this};
    std::vector<std::shared_ptr<Player>> let_go_; // guarded by retired_mutex_
};

} // namespace

std::unique_ptr<AudioEngine> AudioEngine::Create(const AudioHost &host) { return std::make_unique<Engine>(host); }

} // namespace noktus::audio
