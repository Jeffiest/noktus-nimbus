#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

#include "audio/spu.hpp"
#include "noktus/audio.hpp"
#include "noktus/synth.hpp"

// Voices (AUDIO_PLAN.md slice 2): the SPU2's envelope, pitch counter and Gaussian interpolation worked as the hardware works them, the voices' pools
// of 24 and what a full one gives up, and a bank's keys played through the driver's rules (splits, sample sets, velocity, pitch, pan).
namespace {

using namespace noktus::audio;

int g_failures = 0;

void Check(const char *what, bool passed) {
    std::printf("%s %s\n", passed ? "ok    " : "FAILED", what);
    g_failures += passed ? 0 : 1;
}

bool Near(float a, float b, float within = 1e-3f) { return std::abs(a - b) <= within; }

// Attack at once (shift 0, +7), no decay (sustain level 0xF, above the top), sustain held (a rate of all ones), release at once (linear, shift 0).
constexpr std::uint16_t kInstantAdsr1 = 0x000F;
constexpr std::uint16_t kHoldAdsr2 = 0x1FC0;

std::unique_ptr<AudioEngine> Make() { return AudioEngine::Create({.sample_rate = 48000, .speakers = Speakers::Stereo, .device = false}); }

std::shared_ptr<Samples> Constant(std::size_t frames, float value, int rate = 48000) {
    auto samples = std::make_shared<Samples>();
    samples->rate = rate;
    samples->data.assign(frames, value);
    return samples;
}

std::vector<float> Next(AudioEngine &engine, std::size_t frames) {
    std::vector<float> out(frames * 2);
    engine.Render(out);
    return out;
}

Play Voice(std::uint8_t pools = 0, std::uint16_t adsr1 = kInstantAdsr1, std::uint16_t adsr2 = kHoldAdsr2) {
    Play play;
    play.spu = Spu{.adsr1 = adsr1, .adsr2 = adsr2, .pools = pools};
    return play;
}

// How many frames a voice is heard for, rendered a frame at a time, up to a limit.
std::size_t HeardFor(const std::shared_ptr<Samples> &samples, Play play, std::size_t limit = 100000) {
    auto          engine = Make();
    const SoundId sound = engine->Start(samples, play);
    std::size_t   frames = 0;
    while (frames < limit) {
        Next(*engine, 1);
        if (!engine->Playing(sound)) {
            break;
        }
        frames++;
    }
    return frames;
}

void Envelopes() {
    const auto &g = spu::GaussTable();
    bool        summed = true;
    for (int i = 0; i < 256; i++) {
        const int sum = g[i] + g[0xFF - i] + g[0x100 + i] + g[0x1FF - i];
        summed = summed && sum >= 0x7F7F && sum <= 0x7F81;
    }
    Check("the interpolation table's weights each sum to 0x7F7F..0x7F81, as the hardware's", summed);
    // Each of the four samples through its own weight: the newest by g[i], the next by g[0x100 + i], the next by g[0x1FF - i], the oldest by
    // g[0xFF - i]; at the counter's start the older pair carry it.
    bool weighted = true;
    for (const int i : {0, 64, 128, 255}) {
        weighted = weighted && spu::Interpolate({0, 0, 0, 32767}, i) == (g[i] * 32767 >> 15) && spu::Interpolate({0, 0, 32767, 0}, i) == (g[0x100 + i] * 32767 >> 15) &&
                   spu::Interpolate({0, 32767, 0, 0}, i) == (g[0x1FF - i] * 32767 >> 15) && spu::Interpolate({32767, 0, 0, 0}, i) == (g[0xFF - i] * 32767 >> 15);
    }
    Check("each sample of the four weighted by its own part of the table, by the counter's place", weighted);

    spu::Envelope envelope;
    // Linear attack, shift 0 and +7: 7 << 11 a tick, to the top in three.
    envelope.Start(0x000F, kHoldAdsr2);
    envelope.Tick();
    const int first = envelope.Level();
    envelope.Tick();
    envelope.Tick();
    Check("a fast linear attack steps 0x3800 a tick and tops out on its third", first == 0x3800 && envelope.Level() == 0x7FFF);
    // Slow: shift 13, +7 every fourth tick.
    envelope.Start(0x3400 | 0x000F, kHoldAdsr2);
    for (int i = 0; i < 3; i++) {
        envelope.Tick();
    }
    const int before = envelope.Level();
    envelope.Tick();
    Check("a slow attack (shift 13) steps +7 every fourth tick", before == 0 && envelope.Level() == 7);
    // Exponential: past 0x6000 a quarter of the step, so a fourth tick to the top.
    envelope.Start(0x8000 | 0x000F, kHoldAdsr2);
    int ticks = 0;
    while (envelope.Now() == spu::Envelope::Phase::Attack && ticks < 100) {
        envelope.Tick();
        ticks++;
    }
    Check("an exponential attack slows past 0x6000 (four ticks where linear takes three)", ticks == 4);
    // Decay (exponential, shift 0) from the top to a sustain level of 0x4000: one step of -16384 * level / 0x8000, floored.
    envelope.Start(0x0007, kHoldAdsr2);
    for (int i = 0; i < 3; i++) {
        envelope.Tick();
    }
    envelope.Tick();
    const bool decaying = envelope.Now() == spu::Envelope::Phase::Decay;
    envelope.Tick();
    Check("decay falls by its share of the level until under the sustain level, (n + 1) * 0x800",
          decaying && envelope.Level() == 0x3FFF && envelope.Now() == spu::Envelope::Phase::Sustain);
    // A held sustain doesn't move; linear release at shift 0 falls 16384 a tick to silence.
    for (int i = 0; i < 1000; i++) {
        envelope.Tick();
    }
    const int held = envelope.Level();
    envelope.Release();
    envelope.Tick();
    Check("a sustain of all ones holds; a fast linear release (0x4000 a tick) takes it to silence in one",
          held == 0x3FFF && envelope.Level() == 0 && envelope.Now() == spu::Envelope::Phase::Off);
    // A falling sustain (linear, shift 0, -8 << 11 a tick) from the top: half, then nothing, held at nothing.
    envelope.Start(0x000F, 0x4000);
    for (int i = 0; i < 3; i++) {
        envelope.Tick();
    }
    envelope.Tick(); // into sustain, from the top
    envelope.Tick();
    const int fallen = envelope.Level();
    envelope.Tick();
    envelope.Tick();
    Check("a falling sustain falls by its step, to nothing and no further", fallen == 0x7FFF - 0x4000 && envelope.Level() == 0 &&
                                                                               envelope.Now() == spu::Envelope::Phase::Sustain);
    // A slow exponential release still reaches silence (its share floors).
    envelope.Start(0x000F, kHoldAdsr2 | 0x0020 | 0x0010);
    for (int i = 0; i < 3; i++) {
        envelope.Tick();
    }
    envelope.Release();
    ticks = 0;
    while (envelope.Now() != spu::Envelope::Phase::Off && ticks < 10000000) {
        envelope.Tick();
        ticks++;
    }
    Check("a slow exponential release reaches silence", envelope.Now() == spu::Envelope::Phase::Off);
    // A rate of all ones never steps.
    envelope.Start(0x7F00 | 0x000F, kHoldAdsr2);
    for (int i = 0; i < 100000; i++) {
        envelope.Tick();
    }
    Check("an attack rate of all ones never rises", envelope.Level() == 0);
}

// A voice at the Nyquist rate (alternating samples) after a while: how much of it each interpolation lets through.
float Alternating(Interpolation interpolation) {
    auto samples = std::make_shared<Samples>();
    samples->rate = 24000; // half a sample a frame: between samples, where they differ most
    for (int i = 0; i < 4800; i++) {
        samples->data.push_back(i % 2 == 0 ? 0.5f : -0.5f);
    }
    auto engine = AudioEngine::Create({.sample_rate = 48000, .speakers = Speakers::Stereo, .device = false});
    engine->SetInterpolation(interpolation);
    Play play = Voice();
    play.loop = true;
    engine->Start(samples, play);
    std::vector<float> out(2400 * 2);
    engine->Render(out);
    float most = 0.0f;
    for (std::size_t n = 1200; n < 2400; n++) {
        most = std::max(most, std::abs(out[n * 2]));
    }
    return most;
}

void Voices() {
    {
        const float gaussian = Alternating(Interpolation::Gaussian);
        const float cubic = Alternating(Interpolation::Cubic);
        std::printf("the top through each: Gaussian %.4f, cubic %.4f\n", gaussian, cubic);
        Check("the cubic interpolation keeps more of the top than the hardware's Gaussian", cubic > gaussian * 1.5f);
    }
    // A steady half at 48 kHz: 0x4000 through the table (0x7F80 of 0x8000) and the envelope's top.
    {
        auto                     engine = Make();
        const SoundId            sound = engine->Start(Constant(4800, 0.5f), Voice());
        const std::vector<float> out = Next(*engine, 64);
        const float              expected = static_cast<float>((((0x4000 * 0x7F80) >> 15) * 0x7FFF) >> 15) / 32768.0f;
        std::printf("a steady half heard as %.5f (expected about %.5f)\n", out[60 * 2], expected);
        Check("a voice is heard through its table and envelope", Near(out[60 * 2], expected, 2e-4f) && Near(out[60 * 2 + 1], expected, 2e-4f));
        Check("and is playing", engine->Playing(sound));
    }
    // The pitch counter: 0x1000 a frame at 48 kHz, half that at 24 kHz, at most 0x3FFF.
    const std::size_t at_rate = HeardFor(Constant(100, 0.5f), Voice());
    const std::size_t half_rate = HeardFor(Constant(100, 0.5f, 24000), Voice());
    Play              fast = Voice();
    fast.pitch = 100.0f;
    const std::size_t capped = HeardFor(Constant(400, 0.5f), fast);
    std::printf("a 100-sample voice heard for %zu frames at its rate, %zu at 24 kHz; 400 samples at the fastest %zu\n", at_rate, half_rate, capped);
    Check("at 48 kHz a sample a frame", at_rate >= 99 && at_rate <= 101);
    Check("a 24 kHz sample at its own pitch half a sample a frame", half_rate >= 199 && half_rate <= 201);
    Check("the pitch is held to 0x3FFF, about four samples a frame", capped >= 99 && capped <= 101);
    // Loops: on from the loop's start, the part before it never heard again.
    {
        auto samples = Constant(200, 1.0f);
        std::fill(samples->data.begin() + 100, samples->data.end(), 0.25f);
        Play play = Voice();
        play.loop = true;
        play.spu->loop_start = 100;
        auto          engine = Make();
        const SoundId sound = engine->Start(samples, play);
        Next(*engine, 5000);
        const std::vector<float> out = Next(*engine, 16);
        Check("a looped voice plays on past its end", engine->Playing(sound));
        Check("from its loop's start", Near(out[8 * 2], 0.25f * 0x7F80 / 0x8000, 2e-3f));
        engine->Release(sound);
        Next(*engine, 16);
        Check("let go, it falls silent through its release and ends", !engine->Playing(sound));
    }
    {
        auto          engine = Make();
        const SoundId sound = engine->Start(Constant(48000, 0.5f), {});
        engine->Release(sound);
        Next(*engine, 512);
        Check("a sound that isn't a voice stops when let go", !engine->Playing(sound));
    }
    // Pools: 24 voices; a 25th gives up the oldest, or the quietest let go of.
    {
        auto                 engine = Make();
        std::vector<SoundId> sounds;
        for (int i = 0; i < 24; i++) {
            Play play = Voice(1);
            play.loop = true;
            sounds.push_back(engine->Start(Constant(100, 0.1f), play));
            Next(*engine, 4);
        }
        Play play = Voice(1);
        play.loop = true;
        const SoundId more = engine->Start(Constant(100, 0.1f), play);
        Next(*engine, 4);
        Check("a full pool gives up its oldest voice for a new one", !engine->Playing(sounds[0]) && engine->Playing(sounds[1]) && engine->Playing(more));
        // Let go of one slowly (linear release, shift 20): it goes first, though younger.
        engine->Release(sounds[5]);
        Next(*engine, 4);
        const SoundId again = engine->Start(Constant(100, 0.1f), play);
        Next(*engine, 4);
        Check("one let go of goes before the oldest", !engine->Playing(sounds[5]) && engine->Playing(sounds[1]) && engine->Playing(again));
    }
    {
        // Two let go of: the one fallen further (a faster release) goes first.
        auto                 engine = Make();
        std::vector<SoundId> sounds;
        for (int i = 0; i < 24; i++) {
            Play play = Voice(1, kInstantAdsr1, i == 3 ? 0x1FC0 | 16 : 0x1FC0 | 20); // release shift 16, else 20 (32 times slower)
            play.loop = true;
            sounds.push_back(engine->Start(Constant(100, 0.1f), play));
        }
        Next(*engine, 4);
        engine->Release(sounds[3]);
        engine->Release(sounds[10]);
        Next(*engine, 4800);
        Play play = Voice(1);
        play.loop = true;
        engine->Start(Constant(100, 0.1f), play);
        Next(*engine, 4);
        Check("of those let go of, the quietest goes first", !engine->Playing(sounds[3]) && engine->Playing(sounds[10]) && engine->Playing(sounds[0]));
    }
    {
        // A pool let go of whole: its voices into their release, another pool's sounding on.
        auto engine = Make();
        Play first = Voice(1);
        first.loop = true;
        Play second = Voice(2);
        second.loop = true;
        const SoundId in_first = engine->Start(Constant(100, 0.1f), first);
        const SoundId in_second = engine->Start(Constant(100, 0.1f), second);
        Next(*engine, 4);
        engine->ReleasePool(0);
        Next(*engine, 4);
        Check("a pool let go of: its voices end, another's sound on", !engine->Playing(in_first) && engine->Playing(in_second));
    }
    {
        auto                 engine = Make();
        int                  heard = 0;
        std::vector<SoundId> sounds;
        for (int i = 0; i < 30; i++) {
            Play play = Voice(3);
            play.loop = true;
            sounds.push_back(engine->Start(Constant(100, 0.1f), play));
        }
        Next(*engine, 4);
        for (const SoundId sound : sounds) {
            heard += engine->Playing(sound) ? 1 : 0;
        }
        Check("a voice free to take either of two pools takes the one with more room", heard == 30);
    }
}

std::shared_ptr<Bank> TestBank() {
    auto bank = std::make_shared<Bank>();
    bank->waves.push_back({.samples = Constant(4800, 0.5f), .loop_start = 0, .loops = false});
    bank->waves.push_back({.samples = Constant(4800, 0.5f), .loop_start = 0, .loops = true});
    bank->samples.push_back({.wave = 0, .base_note = 60, .adsr1 = kInstantAdsr1, .adsr2 = kHoldAdsr2});
    bank->samples.push_back({.wave = 0, .base_note = 72, .adsr1 = kInstantAdsr1, .adsr2 = kHoldAdsr2, .velocity_low = 64});
    bank->samples.push_back({.wave = 1, .base_note = 60, .pan = 127, .adsr1 = kInstantAdsr1, .adsr2 = kHoldAdsr2});
    bank->sample_sets.push_back({.samples = {0}});
    bank->sample_sets.push_back({.samples = {1}});
    bank->sample_sets.push_back({.samples = {2}, .velocity_curve = 2});
    BankProgram program{.present = true};
    program.splits.push_back({.key_low = 0, .key_high = 59, .sample_set = 0});
    program.splits.push_back({.key_low = 60, .key_high = 127, .sample_set = 1});
    bank->programs.push_back(program);
    BankProgram effects{.present = true};
    effects.splits.push_back({.key_low = 0, .key_high = 0, .sample_set = 0});
    effects.splits.push_back({.key_low = 200, .key_high = 200, .sample_set = 2});
    bank->programs.push_back(effects);
    return bank;
}

void Keys() {
    const auto bank = TestBank();
    {
        auto        engine = Make();
        Synth       synth(*engine);
        const KeyId soft = synth.KeyOn(bank, {.note = 60, .velocity = 30});
        Check("a key no sample answers at its velocity sounds nothing", soft == KeyId::None);
        const KeyId              key = synth.KeyOn(bank, {.note = 60, .velocity = 127});
        const std::vector<float> out = Next(*engine, 64);
        const float              whole = static_cast<float>((((0x4000 * 0x7F80) >> 15) * 0x7FFF) >> 15) / 32768.0f;
        std::printf("note 60 at velocity 127 heard as %.5f\n", out[60 * 2]);
        Check("a key sounds its split's sample, at the velocity's share (127 of 128)", Near(out[60 * 2], whole * 127.0f / 128.0f, 2e-3f));
        // Its sample sounds at note 72: note 60 is an octave down, half speed, so 4800 samples last 9600 frames.
        Next(*engine, 9400);
        const bool still = synth.Sounding(key);
        Next(*engine, 400);
        Check("an octave below its sample's note, it plays at half speed", still && !synth.Sounding(key));
    }
    {
        auto                     engine = Make();
        Synth                    synth(*engine);
        const KeyId              key = synth.KeyOn(bank, {.program = 1, .note = 1, .velocity = 64, .split_by_index = true});
        const std::vector<float> out = Next(*engine, 64);
        const float              whole = static_cast<float>((((0x4000 * 0x7F80) >> 15) * 0x7FFF) >> 15) / 32768.0f;
        std::printf("an effect by its split's place: left %.5f, right %.5f\n", out[60 * 2], out[60 * 2 + 1]);
        Check("an effect's note names a split by its place where no split's keys hold it", key != KeyId::None);
        Check("a sample panned hard right is silent on the left", Near(out[60 * 2], 0.0f, 1e-5f));
        Check("and through a squared curve, velocity 64 a quarter or so (32 of 128)", Near(out[60 * 2 + 1], whole * 32.0f / 128.0f, 2e-3f));
        synth.KeyOff(key);
        Next(*engine, 64);
        Check("let go, a key falls silent through its release", !synth.Sounding(key));
    }
    {
        // Bent fully down by the key's own range (two semitones), note 60 plays at half speed times 2^(-2/12): 4800 samples last 10,777 frames.
        auto        engine = Make();
        Synth       synth(*engine);
        const KeyId key = synth.KeyOn(bank, {.note = 60, .velocity = 127, .bend = 0});
        Next(*engine, 10600);
        const bool still = synth.Sounding(key);
        Next(*engine, 400);
        Check("bent a whole step down, a key plays that much slower", still && !synth.Sounding(key));
        // Bent back from the start, it lasts as unbent.
        const KeyId again = synth.KeyOn(bank, {.note = 60, .velocity = 127, .bend = 0});
        synth.SetBend(again, 8192);
        Next(*engine, 9400);
        const bool unbent = synth.Sounding(again);
        Next(*engine, 400);
        Check("and bent back, at its own pitch again", unbent && !synth.Sounding(again));
    }
    {
        // Panned 32 steps right of centre: the right whole, the left at 31 of 63.
        auto        engine = Make();
        Synth       synth(*engine);
        synth.KeyOn(bank, {.note = 40, .velocity = 127, .pan = 96});
        const std::vector<float> out = Next(*engine, 64);
        std::printf("panned 32 right: left %.5f, right %.5f\n", out[60 * 2], out[60 * 2 + 1]);
        Check("panned partway, the far side falls by the driver's law", Near(out[60 * 2] / out[60 * 2 + 1], 31.0f / 63.0f, 1e-3f));
    }
}

} // namespace

int main() {
    Envelopes();
    Voices();
    Keys();
    std::printf("%s\n", g_failures == 0 ? "all passed" : "FAILURES");
    return g_failures == 0 ? 0 : 1;
}
