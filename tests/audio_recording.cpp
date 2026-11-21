#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <numbers>
#include <vector>

#include "noktus/audio.hpp"

// Recordings (AUDIO_PLAN.md slice 6): the custom soundtrack's WAV, FLAC and Ogg Vorbis decoded whole, and played with a loop between its marks
// and from part way in.
namespace {

using namespace noktus::audio;

int g_failures = 0;

void Check(const char *what, bool passed) {
    std::printf("%s %s\n", passed ? "ok    " : "FAILED", what);
    g_failures += passed ? 0 : 1;
}

bool Near(float a, float b, float within = 1e-3f) { return std::abs(a - b) <= within; }

// A 16-bit PCM WAV of interleaved values.
std::vector<std::uint8_t> Wav(int rate, int channels, const std::vector<std::int16_t> &values) {
    std::vector<std::uint8_t> out;
    const auto                put = [&](std::uint32_t v, int bytes) {
        for (int i = 0; i < bytes; i++) {
            out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
        }
    };
    const auto tag = [&](const char *t) { out.insert(out.end(), t, t + 4); };
    tag("RIFF");
    put(36 + static_cast<std::uint32_t>(values.size() * 2), 4);
    tag("WAVE");
    tag("fmt ");
    put(16, 4);
    put(1, 2);
    put(static_cast<std::uint32_t>(channels), 2);
    put(static_cast<std::uint32_t>(rate), 4);
    put(static_cast<std::uint32_t>(rate * channels * 2), 4);
    put(static_cast<std::uint32_t>(channels * 2), 2);
    put(16, 2);
    tag("data");
    put(static_cast<std::uint32_t>(values.size() * 2), 4);
    for (const std::int16_t v : values) {
        put(static_cast<std::uint16_t>(v), 2);
    }
    return out;
}

void Decoding() {
    const auto stereo = DecodeRecording(Wav(44100, 2, {16384, -16384, 8192, 0}));
    Check("a stereo WAV decodes: its rate, channels and values", stereo != nullptr && stereo->rate == 44100 && stereo->channels == 2 && stereo->Frames() == 2 &&
                                                                     Near(stereo->data[0], 0.5f) && Near(stereo->data[1], -0.5f) && Near(stereo->data[2], 0.25f));
    const auto three = DecodeRecording(Wav(48000, 3, {1000, 2000, 3000, 4000, 5000, 6000}));
    Check("more than two channels are cut to the front pair", three != nullptr && three->channels == 2 && three->Frames() == 2 &&
                                                                  Near(three->data[2], 4000.0f / 32768.0f));
    std::string                     error;
    const std::vector<std::uint8_t> junk = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    Check("anything else is refused, and said why", DecodeRecording(junk, &error) == nullptr && !error.empty());
    error.clear();
    std::vector<std::uint8_t> cut = Wav(48000, 1, {1, 2, 3});
    cut.resize(30);
    Check("a WAV cut short is refused", DecodeRecording(cut, &error) == nullptr && !error.empty());

    // FLAC and Ogg Vorbis can't be made here: NOKTUS_TEST_RECORDINGS names a folder of recordings of a second of 440 Hz (made with any encoder),
    // each decoded and its pitch counted.
    if (const char *folder = std::getenv("NOKTUS_TEST_RECORDINGS")) {
        for (const auto &entry : std::filesystem::directory_iterator(folder)) {
            std::ifstream                   file(entry.path(), std::ios::binary);
            const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(file)), {});
            const auto                      samples = DecodeRecording(bytes, &error);
            int                             crossings = 0;
            if (samples != nullptr) {
                for (std::size_t f = 1; f < samples->Frames(); f++) {
                    const float a = samples->data[(f - 1) * static_cast<std::size_t>(samples->channels)];
                    const float b = samples->data[f * static_cast<std::size_t>(samples->channels)];
                    crossings += (a < 0.0f) != (b < 0.0f) ? 1 : 0;
                }
            }
            const double seconds = samples != nullptr ? static_cast<double>(samples->Frames()) / samples->rate : 0.0;
            std::printf("%s: %s, %.3f s, %d crossings\n", entry.path().filename().c_str(), samples != nullptr ? "decoded" : error.c_str(), seconds, crossings);
            Check("a recording of a second of 440 Hz decodes as that", samples != nullptr && std::abs(seconds - 1.0) < 0.06 && std::abs(crossings - 880) < 20);
            // One of three channels (left 440 Hz, centre silent, right 880 Hz, named "three"): its right kept as the right.
            if (samples != nullptr && entry.path().filename().string().find("three") != std::string::npos) {
                int right = 0;
                for (std::size_t f = 1; f < samples->Frames(); f++) {
                    right += (samples->data[(f - 1) * 2 + 1] < 0.0f) != (samples->data[f * 2 + 1] < 0.0f) ? 1 : 0;
                }
                std::printf("  its right: %d crossings\n", right);
                Check("three channels cut to their front pair, the right kept as the right", samples->channels == 2 && std::abs(right - 1760) < 40);
            }
        }
    }
}

std::unique_ptr<AudioEngine> Make() { return AudioEngine::Create({.sample_rate = 48000, .speakers = Speakers::Stereo, .device = false}); }

// Each frame's value its own place: frame f is f / 1000.
std::shared_ptr<Samples> Ramp(std::size_t frames) {
    auto samples = std::make_shared<Samples>();
    for (std::size_t f = 0; f < frames; f++) {
        samples->data.push_back(static_cast<float>(f) / 1000.0f);
    }
    return samples;
}

void Playing() {
    {
        // Looped between 500 and 800: after a long while, only what lies between is heard.
        auto               engine = Make();
        const SoundId      sound = engine->Start(Ramp(1000), {.loop = true, .loop_start = 500, .loop_end = 800});
        std::vector<float> out(48000 * 2);
        engine->Render(out);
        float least = 1e9f;
        float most = -1e9f;
        for (std::size_t n = 24000; n < 48000; n++) {
            least = std::min(least, out[n * 2]);
            most = std::max(most, out[n * 2]);
        }
        std::printf("looped between 500 and 800: heard %.3f to %.3f\n", least, most);
        Check("a recording loops between its marks", engine->Playing(sound) && least >= 0.499f && most < 0.801f);
    }
    {
        // From frame 900 of 1,000, it's heard for 100 frames.
        auto               engine = Make();
        const SoundId      sound = engine->Start(Ramp(1000), {.start = 900});
        std::vector<float> out(2 * 2);
        engine->Render(out);
        const float        first = out[0];
        std::vector<float> rest(98 * 2);
        engine->Render(rest);
        const bool still = engine->Playing(sound);
        engine->Render(rest);
        std::printf("started at 900: first heard %.3f\n", first);
        Check("started part way in, it plays from there", Near(first, 0.9f, 2e-3f) && still && !engine->Playing(sound));
    }
    {
        // Held, a recording is silent and keeps its place; let go, it carries on from there.
        auto               engine = Make();
        const SoundId      sound = engine->Start(Ramp(1000), {});
        std::vector<float> out(100 * 2);
        engine->Render(out);
        engine->Hold(sound, true);
        engine->Render(out);
        const bool silent = Near(out[50 * 2], 0.0f, 1e-6f);
        engine->Hold(sound, false);
        engine->Render(out);
        std::printf("held after 100 frames, then let go: first heard %.3f\n", out[0]);
        Check("held, a recording is silent and keeps its place; let go, it carries on", silent && Near(out[0], 0.1f, 2e-3f) && engine->Playing(sound));
    }
    {
        // Stopped while held, a recording ends without a sound.
        auto               engine = Make();
        const SoundId      sound = engine->Start(Ramp(1000), {});
        std::vector<float> out(100 * 2);
        engine->Render(out);
        engine->Hold(sound, true);
        engine->Render(out);
        engine->Stop(sound);
        engine->Render(out);
        float loudest = 0.0f;
        for (const float sample : out) {
            loudest = std::max(loudest, std::abs(sample));
        }
        std::printf("stopped while held: loudest after %.4f\n", loudest);
        Check("stopped while held, it ends silently", loudest == 0.0f && !engine->Playing(sound));
    }
    {
        // A region that's empty or backward loops from the start to its end.
        auto               engine = Make();
        const SoundId      sound = engine->Start(Ramp(1000), {.loop = true, .loop_start = 900, .loop_end = 300});
        std::vector<float> out(48000 * 2);
        engine->Render(out);
        float least = 1e9f;
        float most = -1e9f;
        for (std::size_t n = 24000; n < 48000; n++) {
            least = std::min(least, out[n * 2]);
            most = std::max(most, out[n * 2]);
        }
        Check("a backward loop region loops from the start to its end", engine->Playing(sound) && least < 0.01f && most > 0.29f && most < 0.301f);
    }
}

} // namespace

int main() {
    Decoding();
    Playing();
    std::printf("%s\n", g_failures == 0 ? "all passed" : "FAILURES");
    return g_failures == 0 ? 0 : 1;
}
