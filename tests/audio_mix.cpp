#include <SDL3/SDL.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <numbers>
#include <vector>

#include "noktus/audio.hpp"

// Audio's output and mixing (AUDIO_PLAN.md slice 1): sounds placed on the speakers by where they're heard, in stereo, 5.1 and 7.1, buses and volumes
// that move without clicks, the bass channel left silent, capture to WAV, and the device opened and changed live.
namespace {

using namespace noktus::audio;

int g_failures = 0;

void Check(const char *what, bool passed) {
    std::printf("%s %s\n", passed ? "ok    " : "FAILED", what);
    g_failures += passed ? 0 : 1;
}

bool Near(float a, float b, float within = 1e-3f) { return std::abs(a - b) <= within; }

std::unique_ptr<AudioEngine> Make(Speakers speakers, MusicSpread spread = MusicSpread::AllAround) {
    return AudioEngine::Create({.sample_rate = 48000, .speakers = speakers, .music_spread = spread, .device = false});
}

std::shared_ptr<Samples> Constant(int channels, std::size_t frames, float left, float right = 0.0f, int rate = 48000) {
    auto samples = std::make_shared<Samples>();
    samples->rate = rate;
    samples->channels = channels;
    for (std::size_t i = 0; i < frames; i++) {
        samples->data.push_back(left);
        if (channels == 2) {
            samples->data.push_back(right);
        }
    }
    return samples;
}

// The engine's next frames.
std::vector<float> Next(AudioEngine &engine, std::size_t frames) {
    std::vector<float> out(frames * Channels(engine.GetSpeakers()));
    engine.Render(out);
    return out;
}

// One sound held steady, its first frame as heard on each channel.
std::vector<float> Heard(Speakers speakers, const Placement &placement) {
    auto engine = Make(speakers);
    engine->Start(Constant(1, 4800, 0.5f), {.placement = placement, .loop = true});
    const std::vector<float> out = Next(*engine, 16);
    return {out.begin(), out.begin() + static_cast<std::ptrdiff_t>(Channels(speakers))};
}

float Radians(float degrees) { return degrees * std::numbers::pi_v<float> / 180.0f; }

} // namespace

// The limiter: a loud tone held just under full scale, a quiet one let through as it was, two milliseconds later.
void Limiting() {
    const auto tone = [](float amplitude) {
        auto samples = std::make_shared<Samples>();
        for (int i = 0; i < 48000; i++) {
            samples->data.push_back(amplitude * std::sin(2.0f * std::numbers::pi_v<float> * 440.0f * static_cast<float>(i) / 48000.0f));
        }
        return samples;
    };
    {
        auto engine = AudioEngine::Create({.sample_rate = 48000, .speakers = Speakers::Stereo, .device = false, .limiter = true});
        engine->Start(tone(2.0f), {});
        std::vector<float> out(24000 * 2);
        engine->Render(out);
        float most = 0.0f;
        for (std::size_t n = 4800; n < 24000; n++) {
            most = std::max(most, std::abs(out[n * 2]));
        }
        std::printf("a tone twice full scale, limited: peaks %.4f\n", most);
        Check("the limiter holds a loud tone's peaks under full scale, near its ceiling", most <= 0.981f && most > 0.95f);
    }
    {
        // Silence, then at once eight times full scale: under the ceiling from its first frame.
        auto samples = std::make_shared<Samples>();
        samples->data.assign(4800, 0.0f);
        for (int i = 0; i < 4800; i++) {
            samples->data.push_back(8.0f * std::sin(2.0f * std::numbers::pi_v<float> * 440.0f * static_cast<float>(i) / 48000.0f + 1.5707963f));
        }
        auto engine = AudioEngine::Create({.sample_rate = 48000, .speakers = Speakers::Stereo, .device = false, .limiter = true});
        engine->Start(samples, {});
        std::vector<float> out(9600 * 2);
        engine->Render(out);
        float most = 0.0f;
        for (std::size_t n = 0; n < 9600; n++) {
            most = std::max(most, std::abs(out[n * 2]));
        }
        std::printf("silence, then eight times full scale at once: peaks %.4f\n", most);
        Check("a sudden peak far past full scale is held under the ceiling from its first frame", most <= 0.9801f);
    }
    {
        auto engine = AudioEngine::Create({.sample_rate = 48000, .speakers = Speakers::Stereo, .device = false, .limiter = true});
        engine->Start(tone(0.5f), {});
        std::vector<float> out(4800 * 2);
        engine->Render(out);
        // Two milliseconds late (96 frames), untouched.
        bool same = true;
        for (std::size_t n = 200; n < 4800; n++) {
            const float expected = 0.5f * std::sin(2.0f * std::numbers::pi_v<float> * 440.0f * static_cast<float>(n - 96) / 48000.0f);
            same = same && Near(out[n * 2], expected, 1e-3f);
        }
        Check("a quiet tone passes as it was, two milliseconds later", same);
    }
}

int main() {
    Limiting();
    // In front, as the game pans: the side it's panned to at full, the other less, to nothing at the edge.
    {
        const std::vector<float> left = Heard(Speakers::Stereo, {.kind = Placement::Kind::Front, .pan = -1.0f});
        const std::vector<float> half = Heard(Speakers::Stereo, {.kind = Placement::Kind::Front, .pan = 0.5f});
        const std::vector<float> centre = Heard(Speakers::Stereo, {});
        std::printf("front: left %.3f %.3f, half right %.3f %.3f, centre %.3f %.3f\n", left[0], left[1], half[0], half[1], centre[0], centre[1]);
        Check("panned in front as the game pans", Near(left[0], 0.5f) && Near(left[1], 0.0f) && Near(half[0], 0.25f) && Near(half[1], 0.5f) &&
                                                      Near(centre[0], 0.5f) && Near(centre[1], 0.5f));
        const std::vector<float> wide = Heard(Speakers::Surround71, {.kind = Placement::Kind::Front, .pan = -1.0f});
        Check("in front on surround speakers, the front pair alone", Near(wide[0], 0.5f) && wide[2] == 0.0f && wide[4] == 0.0f && wide[6] == 0.0f);
        const std::vector<float> mono = Heard(Speakers::Mono, {.kind = Placement::Kind::Front, .pan = -1.0f});
        Check("mono folds the pair down", mono.size() == 1 && Near(mono[0], 0.25f));
    }

    // From a direction on 7.1: straight ahead the centre alone, to the right the right side speaker, behind between the backs, between two speakers
    // shared at constant power; the bass channel never.
    {
        const std::vector<float> ahead = Heard(Speakers::Surround71, {.kind = Placement::Kind::Direction, .azimuth = 0.0f});
        const std::vector<float> right = Heard(Speakers::Surround71, {.kind = Placement::Kind::Direction, .azimuth = Radians(90.0f)});
        const std::vector<float> behind = Heard(Speakers::Surround71, {.kind = Placement::Kind::Direction, .azimuth = Radians(180.0f)});
        const std::vector<float> between = Heard(Speakers::Surround71, {.kind = Placement::Kind::Direction, .azimuth = Radians(60.0f)});
        std::printf("7.1 directions: ahead centre %.3f, right side %.3f, behind backs %.3f %.3f, at 60 front right %.3f side right %.3f\n", ahead[2], right[7],
                    behind[4], behind[5], between[1], between[7]);
        const float half_power = 0.5f * std::sqrt(0.5f);
        Check("ahead, the centre alone", Near(ahead[2], 0.5f) && Near(ahead[0], 0.0f) && Near(ahead[1], 0.0f));
        Check("to the right, the right side speaker", Near(right[7], 0.5f) && Near(right[1], 0.0f) && Near(right[5], 0.0f));
        Check("behind, between the backs", Near(behind[4], half_power) && Near(behind[5], half_power));
        Check("between two speakers at constant power", Near(between[1], half_power) && Near(between[7], half_power));
        float bass = 0.0f;
        for (const std::vector<float> &heard : {ahead, right, behind, between}) {
            bass = std::max(bass, std::abs(heard[3]));
        }
        Check("nothing on the bass channel", bass == 0.0f);
        const std::vector<float> back51 = Heard(Speakers::Surround51, {.kind = Placement::Kind::Direction, .azimuth = Radians(110.0f)});
        Check("5.1's surround at 110 degrees", Near(back51[5], 0.5f) && Near(back51[1], 0.0f));
        const std::vector<float> stereo = Heard(Speakers::Stereo, {.kind = Placement::Kind::Direction, .azimuth = Radians(90.0f)});
        Check("in stereo, a direction to the right is panned right", Near(stereo[0], 0.0f) && Near(stereo[1], 0.5f));
    }

    // Music all around: its left on the left speakers, its right on the right, none in the centre, the surrounds 3 dB under and decorrelated;
    // front-only when asked.
    {
        for (const MusicSpread spread : {MusicSpread::AllAround, MusicSpread::Front}) {
            auto engine = Make(Speakers::Surround71, spread);
            engine->Start(Constant(2, 48000, 1.0f, 0.0f), {.bus = Bus::Music, .placement = {.kind = Placement::Kind::Around}, .loop = true});
            const std::vector<float> out = Next(*engine, 9600);
            const float             *last = out.data() + out.size() - 8;
            std::printf("music %s: front %.3f %.3f centre %.3f, backs %.3f %.3f, sides %.3f %.3f\n", spread == MusicSpread::AllAround ? "all around" : "front", last[0],
                        last[1], last[2], last[4], last[5], last[6], last[7]);
            if (spread == MusicSpread::AllAround) {
                Check("music's left all along the left, under at the surrounds", Near(last[0], 1.0f) && Near(last[4], std::sqrt(0.5f), 0.01f) &&
                                                                                 Near(last[6], std::sqrt(0.5f), 0.01f));
                Check("and nothing of it on the right or in the centre", Near(last[1], 0.0f) && Near(last[5], 0.0f) && Near(last[7], 0.0f) && last[2] == 0.0f);
                // Decorrelated: a click on the left reaches the back and the side at different times.
                auto click = Make(Speakers::Surround71);
                auto pulse = std::make_shared<Samples>(Samples{.rate = 48000, .channels = 2, .data = {1.0f, 0.0f}});
                click->Start(pulse, {.bus = Bus::Music, .placement = {.kind = Placement::Kind::Around}});
                const std::vector<float> heard = Next(*click, 2400);
                std::size_t back_peak = 0, side_peak = 0;
                for (std::size_t n = 1; n < 2400; n++) {
                    back_peak = std::abs(heard[n * 8 + 4]) > std::abs(heard[back_peak * 8 + 4]) ? n : back_peak;
                    side_peak = std::abs(heard[n * 8 + 6]) > std::abs(heard[side_peak * 8 + 6]) ? n : side_peak;
                }
                std::printf("a click's loudest moment: back at frame %zu, side at %zu\n", back_peak, side_peak);
                Check("the surrounds decorrelated", back_peak != side_peak);
            } else {
                Check("music in front only when asked", Near(last[0], 1.0f) && last[4] == 0.0f && last[6] == 0.0f);
            }
        }
    }

    // Buses and the master multiply; a change of volume moves over a block, never in one step.
    {
        auto engine = Make(Speakers::Stereo);
        engine->SetBusVolume(Bus::Music, 0.5f);
        engine->SetMasterVolume(0.5f);
        const SoundId sound = engine->Start(Constant(1, 48000, 1.0f), {.bus = Bus::Music, .loop = true});
        const std::vector<float> steady = Next(*engine, 256);
        Check("a bus's volume and the master multiply", Near(steady[0], 0.25f));
        engine->SetVolume(sound, 0.0f);
        const std::vector<float> fading = Next(*engine, 256);
        bool  smooth = true;
        float last = steady.back();
        for (std::size_t n = 0; n < 256; n++) {
            smooth = smooth && fading[n * 2] <= last + 1e-6f && last - fading[n * 2] < 0.01f;
            last = fading[n * 2];
        }
        Check("a volume change moves over a block, without a step", smooth && Near(last, 0.0f));
    }

    // Pitch, rate, loops and stopping.
    {
        auto          engine = Make(Speakers::Stereo);
        const SoundId fast = engine->Start(Constant(1, 100, 1.0f), {.pitch = 2.0f});
        const SoundId slow_rate = engine->Start(Constant(1, 100, 1.0f, 0.0f, 24000), {});
        const SoundId looped = engine->Start(Constant(1, 100, 1.0f), {.loop = true});
        Check("playing once started", engine->Playing(fast) && engine->Playing(looped));
        const std::vector<float> out = Next(*engine, 512);
        // Three sounds of 1 at the left: three until the fast one ends at 50 frames, two until the half-rate one ends at 200, then the loop alone.
        std::printf("pitch and rate: at 40 %.2f, at 100 %.2f, at 300 %.2f\n", out[40 * 2], out[100 * 2], out[300 * 2]);
        Check("twice the pitch, half as long; half the rate, twice as long", Near(out[40 * 2], 3.0f) && Near(out[100 * 2], 2.0f) && Near(out[300 * 2], 1.0f));
        Check("over once played out, a loop carrying on", !engine->Playing(fast) && !engine->Playing(slow_rate) && engine->Playing(looped));
        engine->Stop(looped);
        Check("not playing once stopped", !engine->Playing(looped));
        const std::vector<float> after = Next(*engine, 512);
        Check("stopped, it fades within a block and is gone", Near(after[255 * 2], 0.0f) && after[300 * 2] == 0.0f);
        // A pitch of nothing still moves on, so a sound that isn't looped ends.
        const SoundId held = engine->Start(Constant(1, 4, 1.0f), {.pitch = 0.0f});
        Next(*engine, 48000);
        Check("a pitch of nothing still ends", !engine->Playing(held));
        // Past the most heard at once, a start is never heard.
        std::vector<SoundId> many;
        for (int i = 0; i < 257; i++) {
            many.push_back(engine->Start(Constant(1, 48000, 0.001f), {}));
        }
        Next(*engine, 16);
        Check("past the most heard at once, a start is refused", engine->Playing(many[255]) && !engine->Playing(many[256]));
        Check("a sound that can't play isn't started", engine->Start(nullptr, {}) == SoundId::None &&
                                                           engine->Start(std::make_shared<Samples>(), {}) == SoundId::None);
    }

    // Paused, nothing moves on.
    {
        auto engine = Make(Speakers::Stereo);
        engine->Start(Constant(1, 100, 1.0f), {});
        engine->Pause(true);
        const std::vector<float> paused = Next(*engine, 200);
        engine->Pause(false);
        const std::vector<float> resumed = Next(*engine, 200);
        Check("paused, silent and held where it was", paused[0] == 0.0f && paused[398] == 0.0f && Near(resumed[0], 1.0f) && Near(resumed[98 * 2], 1.0f));
    }

    // The speakers change live, and a capture is a WAV of what was rendered, in the layout's channels.
    {
        auto engine = Make(Speakers::Stereo);
        engine->Start(Constant(1, 48000, 0.5f), {.placement = {.kind = Placement::Kind::Direction, .azimuth = 0.0f}, .loop = true});
        engine->SetSpeakers(Speakers::Surround51);
        const std::filesystem::path path = std::filesystem::temp_directory_path() / "noktus_audio_capture.wav";
        Check("a capture starts", engine->StartCapture(path));
        const std::vector<float> out = Next(*engine, 480);
        engine->StopCapture();
        Check("the speakers change live", out.size() == 480 * 6 && Near(out[2], 0.5f));
        std::FILE         *file = std::fopen(path.string().c_str(), "rb");
        std::vector<char>  bytes(68 + 480 * 6 * 4 + 1);
        const std::size_t  read = file != nullptr ? std::fread(bytes.data(), 1, bytes.size(), file) : 0;
        if (file != nullptr) {
            std::fclose(file);
        }
        std::uint16_t channels = 0;
        std::uint32_t mask = 0, data = 0;
        float         first_centre = 0.0f;
        std::memcpy(&channels, bytes.data() + 22, 2);
        std::memcpy(&mask, bytes.data() + 40, 4);
        std::memcpy(&data, bytes.data() + 64, 4);
        std::memcpy(&first_centre, bytes.data() + 68 + 2 * 4, 4);
        std::printf("capture: %zu bytes, %u channels, mask %#x, data %u bytes, first centre %.3f\n", read, channels, mask, data, first_centre);
        Check("the capture holds what was rendered, 5.1", read == 68 + 480 * 6 * 4 && channels == 6 && mask == 0x3F && data == 480 * 6 * 4 &&
                                                              Near(first_centre, 0.5f));
        std::filesystem::remove(path);
    }

    // The device: opened through SDL (its dummy driver here, so nothing is heard), changed to 7.1 and paused while it runs.
    {
        SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
        auto engine = AudioEngine::Create({.speakers = Speakers::Stereo});
        Check("the device opens", engine->HasDevice());
        engine->Start(Constant(1, 48000, 0.5f), {.loop = true});
        SDL_Delay(50);
        engine->SetSpeakers(Speakers::Surround71);
        SDL_Delay(50);
        engine->Pause(true);
        engine->Pause(false);
        SDL_Delay(20);
        Check("live on the device in 7.1", engine->GetSpeakers() == Speakers::Surround71);
        engine.reset();
        SDL_Quit();
    }

    std::printf("%s\n", g_failures == 0 ? "all passed" : "FAILURES");
    return g_failures == 0 ? 0 : 1;
}
