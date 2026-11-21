#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <vector>

#include "audio/reverb.hpp"
#include "noktus/audio.hpp"

// Reverb (AUDIO_PLAN.md slice 5): the SPU2's, as its hardware works it, per pool: an impulse comes back after the combs' delays and dies away,
// left reaches right, the return follows its volume, setting it again clears it; in the engine, voices reach it by their sends, its tail outlives
// them, and in surround it's heard around.
namespace {

using namespace noktus::audio;

int g_failures = 0;

void Check(const char *what, bool passed) {
    std::printf("%s %s\n", passed ? "ok    " : "FAILED", what);
    g_failures += passed ? 0 : 1;
}

// The return for frames of input: a click on the left at the start, then silence.
std::vector<float> Response(ReverbMode mode, float volume, std::size_t frames, bool both = true) {
    spu::Reverb reverb;
    reverb.Set(mode, volume);
    std::vector<float> in(frames * 2, 0.0f);
    in[0] = 0.5f;
    if (both) {
        in[1] = 0.5f;
    }
    std::vector<float> out(frames * 2, 0.0f);
    reverb.Process(in, out);
    return out;
}

double Energy(const std::vector<float> &out, std::size_t from, std::size_t to, int side) {
    double sum = 0.0;
    for (std::size_t n = from; n < to && n * 2 + 1 < out.size(); n++) {
        sum += static_cast<double>(out[n * 2 + side]) * out[n * 2 + side];
    }
    return sum;
}

void Unit() {
    const std::size_t frames = 48000 * 4;
    const auto        large = Response(ReverbMode::StudioLarge, 1.0f, frames);
    // The first frame anything comes back.
    std::size_t first = 0;
    while (first < frames && std::abs(large[first * 2]) < 1e-6f) {
        first++;
    }
    const double early = Energy(large, 0, 4800, 0);
    const double second = Energy(large, 48000, 96000, 0);
    const double last = Energy(large, 3 * 48000, 4 * 48000, 0);
    std::printf("studio large: first heard at frame %zu (%.1f ms); energy first 0.1 s %.3g, second second %.3g, fourth %.3g\n", first, first / 48.0, early,
                second, last);
    Check("a click comes back after the combs' delay, not at once", first > 48 && first < 48000);
    // Down to the floor its integer arithmetic leaves (a step or two of 16-bit, as the hardware's rounding leaves it), from loud.
    const double early_rms = std::sqrt(early / 4800.0);
    const double last_rms = std::sqrt(last / 48000.0);
    std::printf("rms: first 0.1 s %.2g, fourth second %.2g (%.1f 16-bit steps)\n", early_rms, last_rms, last_rms * 32768.0);
    Check("and dies away, to within a few 16-bit steps of silence", early_rms > 1e-3 && last_rms < 4.0 / 32768.0);
    bool finite = true;
    for (const float v : large) {
        finite = finite && std::isfinite(v) && std::abs(v) <= 1.0f;
    }
    Check("never past full scale, nor not a number", finite);

    const auto left_only = Response(ReverbMode::StudioMedium, 1.0f, 48000, false);
    Check("a click on the left alone reaches the right (the reflections cross)", Energy(left_only, 0, 48000, 1) > 0.0);

    const auto   half = Response(ReverbMode::StudioLarge, 0.5f, 48000);
    const double ratio = std::sqrt(Energy(half, 0, 48000, 0) / Energy(large, 0, 48000, 0));
    std::printf("at half its volume, %.3f of the return\n", ratio);
    Check("the return follows its volume", std::abs(ratio - 0.5) < 0.01);

    spu::Reverb reverb;
    reverb.Set(ReverbMode::Hall, 1.0f);
    std::vector<float> in(4800 * 2, 0.0f);
    in[0] = in[1] = 0.5f;
    std::vector<float> out(4800 * 2, 0.0f);
    reverb.Process(in, out);
    reverb.Set(ReverbMode::Hall, 1.0f); // set again: its work area cleared
    std::vector<float> quiet(4800 * 2, 0.0f);
    std::vector<float> after(48000 * 2, 0.0f);
    std::vector<float> silence(48000 * 2, 0.0f);
    reverb.Process(silence, after);
    Check("set again, what it held is cleared", Energy(after, 0, 48000, 0) == 0.0 && Energy(out, 0, 4800, 0) >= 0.0);

    // Pinned against an independent transcription of the documentation's formula (in Python, line by line in its order): Studio Large's steps
    // for a click of 16,384 on both sides, 3,000 of them, hashed (FNV-1a, each output's 16 bits, left then right).
    {
        spu::Reverb golden;
        golden.Set(ReverbMode::StudioLarge, 1.0f);
        std::uint64_t hash = 1469598103934665603ull;
        int           first = -1;
        int           first_left = 0;
        int           first_right = 0;
        for (int step = 0; step < 3000; step++) {
            int left = 0;
            int right = 0;
            golden.Step(step == 0 ? 16384 : 0, step == 0 ? 16384 : 0, left, right);
            for (const int v : {left, right}) {
                hash = (hash ^ static_cast<std::uint64_t>(v & 0xFFFF)) * 1099511628211ull;
            }
            if (first < 0 && (left != 0 || right != 0)) {
                first = step;
                first_left = left;
                first_right = right;
            }
        }
        std::printf("golden: first out at step %d (%d, %d), hash %016llx\n", first, first_left, first_right, static_cast<unsigned long long>(hash));
        Check("its steps match the documentation's formula, transcribed apart, step for step",
              first == 948 && first_left == -3362 && first_right == 0 && hash == 0x3829e2f4c8925b77ull);
    }
    // Full scale, alternating, into the loudest feedback (Chaos Echo): saturated, never past full scale, never not a number.
    {
        spu::Reverb loud;
        loud.Set(ReverbMode::Echo, 1.0f);
        std::vector<float> in(48000 * 2);
        for (std::size_t n = 0; n < 48000; n++) {
            in[n * 2] = in[n * 2 + 1] = n % 2 == 0 ? 1.0f : -1.0f;
        }
        std::vector<float> out(48000 * 2, 0.0f);
        loud.Process(in, out);
        bool held = true;
        for (const float v : out) {
            held = held && std::isfinite(v) && std::abs(v) <= 1.0f;
        }
        Check("fed full scale into the loudest feedback, it saturates and holds", held);
    }

    const auto off = Response(ReverbMode::Off, 1.0f, 4800);
    Check("off, nothing returns", Energy(off, 0, 4800, 0) == 0.0);
}

std::shared_ptr<Samples> Blip() {
    auto samples = std::make_shared<Samples>();
    samples->data.assign(480, 0.5f);
    return samples;
}

// A short voice in pool 0 (its reverb Studio C at full), as heard: the frames after it's over.
std::vector<float> Played(std::uint8_t mix, Speakers speakers, std::size_t frames) {
    auto engine = AudioEngine::Create({.sample_rate = 48000, .speakers = speakers, .device = false});
    engine->SetReverb(0, ReverbMode::StudioLarge, 1.0f);
    Play play;
    play.spu = Spu{.adsr1 = 0x000F, .adsr2 = 0x1FC0, .mix = mix, .pools = 1};
    engine->Start(Blip(), play);
    std::vector<float> out(frames * Channels(speakers));
    engine->Render(out);
    return out;
}

void Engine() {
    const std::size_t frames = 48000;
    const auto        tail = [&](const std::vector<float> &out, std::size_t channels, std::size_t channel) {
        double sum = 0.0;
        for (std::size_t n = 2400; n < frames; n++) {
            sum += static_cast<double>(out[n * channels + channel]) * out[n * channels + channel];
        }
        return sum;
    };
    const auto sent = Played(0x0F, Speakers::Stereo, frames);
    const auto unsent = Played(0x03, Speakers::Stereo, frames);
    std::printf("after the voice: tail %.3g sent, %.3g not\n", tail(sent, 2, 0), tail(unsent, 2, 0));
    Check("a voice that sends to its pool's reverb leaves a tail after it ends", tail(sent, 2, 0) > 1e-4);
    Check("one that doesn't, none", tail(unsent, 2, 0) == 0.0);
    const auto wet_only = Played(0x0C, Speakers::Stereo, frames);
    double     dry = 0.0;
    for (std::size_t n = 0; n < 40; n++) {
        dry += std::abs(wet_only[n * 2]);
    }
    Check("with no dry bits, it's heard only through the reverb", dry == 0.0 && tail(wet_only, 2, 0) > 1e-4);
    const auto around = Played(0x0F, Speakers::Surround71, frames);
    Check("in 7.1 the reverb is heard around: on the surrounds, and none in the bass", tail(around, 8, 4) > 1e-5 && tail(around, 8, 7) > 1e-5 &&
                                                                                           tail(around, 8, 3) == 0.0);
    Check("and on the front pair", tail(around, 8, 0) > 1e-4);
    const auto mono = Played(0x0F, Speakers::Mono, frames);
    Check("in mono, folded down", tail(mono, 1, 0) > 1e-5);
}

} // namespace

int main() {
    Unit();
    Engine();
    std::printf("%s\n", g_failures == 0 ? "all passed" : "FAILURES");
    return g_failures == 0 ? 0 : 1;
}
