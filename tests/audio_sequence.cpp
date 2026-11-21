#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

#include "noktus/audio.hpp"
#include "noktus/sequence.hpp"
#include "noktus/synth.hpp"

// Sequences (AUDIO_PLAN.md slice 3): Sony's SQ songs played on the audio thread, each event at its own frame: tempo, notes, the channels'
// controllers, the sustain pedal, the NRPN loop markers, and a port's play, stop, rewind and volume.
namespace {

using namespace noktus::audio;
using Ev = SequenceEvent;

int g_failures = 0;

void Check(const char *what, bool passed) {
    std::printf("%s %s\n", passed ? "ok    " : "FAILED", what);
    g_failures += passed ? 0 : 1;
}

bool Near(float a, float b, float within = 1e-3f) { return std::abs(a - b) <= within; }

constexpr std::uint16_t kInstantAdsr1 = 0x000F; // at once to the top, no decay
constexpr std::uint16_t kHoldAdsr2 = 0x1FC0;    // sustain held, release at once

std::shared_ptr<Samples> Constant(std::size_t frames, float value) {
    auto samples = std::make_shared<Samples>();
    samples->rate = 48000;
    samples->data.assign(frames, value);
    return samples;
}

// Program 0: every key, a steady half, looped (so a note sounds until let go of), its own note 60. Program 1: the same at a quarter. Program 2: a
// 4800-sample half that doesn't loop, for pitch. Program 3: a blip, 100 samples.
std::shared_ptr<Bank> TestBank() {
    auto bank = std::make_shared<Bank>();
    bank->waves.push_back({.samples = Constant(4800, 0.5f), .loops = true});
    bank->waves.push_back({.samples = Constant(4800, 0.25f), .loops = true});
    bank->waves.push_back({.samples = Constant(4800, 0.5f), .loops = false});
    bank->waves.push_back({.samples = Constant(100, 0.5f), .loops = false});
    for (int i = 0; i < 4; i++) {
        bank->samples.push_back({.wave = i, .base_note = 60, .adsr1 = kInstantAdsr1, .adsr2 = kHoldAdsr2});
        bank->sample_sets.push_back({.samples = {i}});
        BankProgram program{.present = true};
        program.splits.push_back({.key_low = 0, .key_high = 127, .sample_set = i});
        bank->programs.push_back(program);
    }
    return bank;
}

struct Rig {
    std::unique_ptr<AudioEngine>    engine = AudioEngine::Create({.sample_rate = 48000, .speakers = Speakers::Stereo, .device = false});
    std::shared_ptr<SequencePlayer> player = std::make_shared<SequencePlayer>();

    Rig(std::vector<Ev> events, int division = 480) {
        auto song = std::make_shared<Sequence>();
        song->division = division;
        song->events = std::move(events);
        player->SetBank(TestBank());
        player->SetSequence(song);
        player->Play();
        engine->Attach(player);
    }

    // The left side of the next frames.
    std::vector<float> Next(std::size_t frames) {
        std::vector<float> out(frames * 2);
        engine->Render(out);
        std::vector<float> left(frames);
        for (std::size_t i = 0; i < frames; i++) {
            left[i] = out[i * 2];
        }
        return left;
    }
};

Ev Channel(std::uint32_t delta, std::uint8_t status, std::uint8_t a, std::uint8_t b) { return {.delta = delta, .status = status, .data1 = a, .data2 = b}; }

Ev On(std::uint32_t delta, int note = 60, int velocity = 127, int channel = 0) {
    return Channel(delta, static_cast<std::uint8_t>(0x90 | channel), static_cast<std::uint8_t>(note), static_cast<std::uint8_t>(velocity));
}

Ev Off(std::uint32_t delta, int note = 60, int channel = 0) { return Channel(delta, static_cast<std::uint8_t>(0x80 | channel), static_cast<std::uint8_t>(note), 0); }

Ev Cc(std::uint32_t delta, int controller, int value, int channel = 0) {
    return Channel(delta, static_cast<std::uint8_t>(0xB0 | channel), static_cast<std::uint8_t>(controller), static_cast<std::uint8_t>(value));
}

Ev End(std::uint32_t delta = 0) { return {.delta = delta, .kind = Ev::Kind::End}; }

// The first frame heard (above a whisper), or -1.
long FirstHeard(const std::vector<float> &left, std::size_t from = 0) {
    for (std::size_t i = from; i < left.size(); i++) {
        if (std::abs(left[i]) > 1e-3f) {
            return static_cast<long>(i);
        }
    }
    return -1;
}

// Onsets: frames where it starts to sound after silence.
int Onsets(const std::vector<float> &left) {
    int  count = 0;
    bool sounding = false;
    for (const float v : left) {
        const bool now = std::abs(v) > 1e-3f;
        count += now && !sounding ? 1 : 0;
        sounding = now;
    }
    return count;
}

// A steady note's level heard at velocity, volume and expression 127 (each 127 of 128): 0x4000 through the table and the envelope's top.
float Whole() {
    const float share = 127.0f / 128.0f;
    return static_cast<float>((((0x4000 * 0x7F80) >> 15) * 0x7FFF) >> 15) / 32768.0f * share * share * share;
}

void Timing() {
    {
        // A beat is half a second at the default tempo: a note at tick 480 is heard 24,000 frames in (two frames late, through the table).
        Rig  rig({Cc(0, 7, 127), Cc(0, 11, 127), On(480), Off(480), End(10)});
        auto left = rig.Next(60000);
        std::printf("a note a beat in heard from frame %ld\n", FirstHeard(left));
        Check("a note a beat in, at the default tempo, is heard half a second in, to the frame", std::abs(FirstHeard(left) - 24000) <= 2);
        Check("and let go of a beat later, silent after its release", FirstHeard(left, 48010) == -1);
        Check("and at its end the song has stopped", !rig.player->Playing());
    }
    {
        // Twice the tempo (250,000 microseconds a beat): a beat is a quarter second.
        Rig  rig({
            {.delta = 0, .kind = Ev::Kind::Tempo, .tempo = 250000},
            On(480),
            End(480)
        });
        auto left = rig.Next(30000);
        Check("a tempo event changes the beat's length from there on", std::abs(FirstHeard(left) - 12000) <= 2);
        Check("ticks counted as played", rig.player->Ticks() == 960);
    }
}

void Channels() {
    {
        // Volume (7) and expression (11) multiply, each in 128ths: 64 halves; pan (10) hard right silences the left.
        Rig  rig({Cc(0, 7, 127), Cc(0, 11, 127), On(0), Cc(48, 7, 64), Cc(48, 11, 64), Cc(48, 10, 127), End(48)});
        auto left = rig.Next(4 * 4800 + 600);
        // 48 ticks is a twentieth of a second, 2,400 frames.
        const float full = left[1200];
        const float half = left[2400 + 1200];
        const float quarter = left[4800 + 1200];
        const float panned = left[7200 + 1200];
        std::printf("full %.5f, volume 64 %.5f, and expression 64 %.5f, panned right %.5f\n", full, half, quarter, panned);
        Check("a channel at full volume and expression plays its note whole", Near(full, Whole(), 2e-3f));
        Check("volume 64 of 128 halves it", Near(half / full, 64.0f / 127.0f, 2e-3f));
        Check("and expression 64 halves it again", Near(quarter / full, 64.0f / 127.0f * 64.0f / 127.0f, 2e-3f));
        Check("pan 127 silences the left", Near(panned, 0.0f, 1e-5f));
    }
    {
        // The port's volume over everything.
        Rig rig({Cc(0, 7, 127), Cc(0, 11, 127), On(0), End(4800)});
        rig.Next(1200);
        rig.player->SetVolume(0.5f);
        auto left = rig.Next(2400);
        Check("the port's volume over every note", Near(left[2000] / Whole(), 0.5f, 2e-3f));
    }
    {
        // A program change: program 1 plays at a quarter.
        Rig  rig({Cc(0, 7, 127), Cc(0, 11, 127), Channel(0, 0xC1, 1, 0), Cc(0, 7, 127, 1), Cc(0, 11, 127, 1), On(0, 60, 127, 1), End(480)});
        auto left = rig.Next(1200);
        Check("a program change picks the bank's program for the channel", Near(left[1000], Whole() / 2.0f, 2e-3f));
    }
    {
        // The sustain pedal holds a note let go of until it's lifted.
        Rig  rig({Cc(0, 7, 127), Cc(0, 11, 127), Cc(0, 64, 127), On(0), Off(48), Cc(48, 64, 0), End(48)});
        auto left = rig.Next(7200);
        Check("let go of under the sustain pedal, a note sounds on", std::abs(left[2400 + 1200]) > 0.1f);
        Check("until the pedal's lifted", std::abs(left[4800 + 600]) < 1e-5f);
    }
    {
        // A bend: program 2's non-looping 4,800 samples, bent fully down by the channel's range set to 12 (registered parameter 0): an octave down,
        // 9,600 frames.
        Rig  rig({Cc(0, 7, 127), Cc(0, 11, 127), Channel(0, 0xC0, 2, 0), Cc(0, 101, 0), Cc(0, 100, 0), Cc(0, 6, 12), Channel(0, 0xE0, 0, 0), On(0), End(9600)});
        auto left = rig.Next(12000);
        long last = -1;
        for (std::size_t i = 0; i < left.size(); i++) {
            if (std::abs(left[i]) > 1e-3f) {
                last = static_cast<long>(i);
            }
        }
        std::printf("bent an octave down, heard until frame %ld\n", last);
        Check("a bend at the range data entry sets plays an octave down", last > 9500 && last < 9700);
    }
}

void Loops() {
    {
        // An endless loop around a note a tenth of a second long, every fifth of a second: on and on.
        Rig       rig({Cc(0, 7, 127), Cc(0, 11, 127), Cc(0, 99, 0), Cc(0, 6, 0), On(0), Off(96), Cc(96, 99, 1), Cc(0, 6, 0), Cc(0, 38, 0), End(0)});
        const int heard = Onsets(rig.Next(48000 * 2));
        std::printf("an endless loop: %d notes in two seconds\n", heard);
        Check("an endless loop goes round for ever", heard == 10 && rig.player->Playing());
    }
    {
        // Counted: 38 = 2 goes back twice more, three times in all, then on to the end.
        Rig       rig({Cc(0, 7, 127), Cc(0, 11, 127), Cc(0, 99, 0), Cc(0, 6, 3), On(0), Off(96), Cc(96, 99, 1), Cc(0, 6, 3), Cc(0, 38, 2), On(0), Off(96), End(0)});
        const int heard = Onsets(rig.Next(48000 * 2));
        std::printf("a loop counted twice more: %d notes\n", heard);
        Check("a counted loop goes back that many more times, then on", heard == 4 && !rig.player->Playing());
    }
}

void Many() {
    // More notes than the engine holds sounds at once (256), one after another, all within one long render: each ended voice makes room for the
    // next as it goes, not only when the render's done.
    std::vector<Ev> events = {Cc(0, 7, 127), Cc(0, 11, 127), Channel(0, 0xC0, 3, 0)};
    for (int i = 0; i < 300; i++) {
        events.push_back(On(i == 0 ? 0 : 48));
    }
    events.push_back(End(48));
    Rig       rig(events);
    const int heard = Onsets(rig.Next(48 * 5 * 301 * 10));
    std::printf("300 blips in one render: %d heard\n", heard);
    Check("ended voices make room as one long render goes", heard == 300);
}

void Effects() {
    // Effects on a port: the bank's program 0 is a steady half looped, keyed by note (its split holds every key).
    {
        Rig rig({End(48000 * 4)});
        rig.player->Message(0xC0, 0, 0); // the effects' program
        rig.player->EffectPortVolume(127);
        rig.player->EffectOn(60, 1, 127);
        auto        on = rig.Next(1200);
        const float whole = static_cast<float>((((0x4000 * 0x7F80) >> 15) * 0x7FFF) >> 15) / 32768.0f * 127.0f / 128.0f * 127.0f / 128.0f;
        std::printf("an effect keyed on: %.5f (whole %.5f)\n", on[1000], whole);
        Check("an effect keyed on sounds at its velocity and the port's effect volume", Near(on[1000], whole, 2e-3f));
        rig.player->EffectVolume(60, 1, 64);
        auto quieter = rig.Next(1200);
        Check("its own volume moves it", Near(quieter[1000] / on[1000], 64.0f / 127.0f, 2e-3f));
        rig.player->EffectVolume(60, 2, 0); // another number: not this one
        auto same = rig.Next(1200);
        Check("an instance is its id and its number", Near(same[1000], quieter[1000], 1e-4f));
        rig.player->EffectPan(60, 1, 127);
        auto panned = rig.Next(1200);
        Check("and its own pan", Near(panned[1000], 0.0f, 1e-5f));
        rig.player->EffectOff(60, 1);
        auto off = rig.Next(1200);
        Check("keyed off, it falls silent", FirstHeard(off, 100) == -1);
    }
    {
        // A new song, or a rewind, lets its song's notes go; an effect sounds on (stopping lets it go too).
        Rig rig({Cc(0, 7, 127), Cc(0, 11, 127), On(0, 40), End(48000 * 4)});
        rig.player->EffectOn(60, 1, 127);
        rig.Next(1200);
        auto next = std::make_shared<Sequence>();
        next->events = {End(48000)};
        rig.player->SetSequence(next);
        auto after_song = rig.Next(1200);
        rig.player->Rewind();
        auto        after_rewind = rig.Next(1200);
        const float whole = static_cast<float>((((0x4000 * 0x7F80) >> 15) * 0x7FFF) >> 15) / 32768.0f * 127.0f / 128.0f * 127.0f / 128.0f;
        Check("a new song or a rewind lets its notes go, and an effect sounds on", Near(after_song[1000], whole, 2e-3f) && Near(after_rewind[1000], whole, 2e-3f));
        rig.player->Stop();
        auto stopped = rig.Next(1200);
        Check("stopped, the effect is let go of too", FirstHeard(stopped, 100) == -1);
    }
    {
        // The port's effect volume applies to instances keyed on after it; a velocity of 0 is a key off.
        Rig rig({End(48000 * 4)});
        rig.player->EffectPortVolume(64);
        rig.player->EffectOn(60, 1, 127);
        auto half = rig.Next(1200);
        rig.player->EffectOn(60, 1, 0);
        auto        off = rig.Next(1200);
        const float whole = static_cast<float>((((0x4000 * 0x7F80) >> 15) * 0x7FFF) >> 15) / 32768.0f * 127.0f / 128.0f * 127.0f / 128.0f;
        Check("the port's effect volume is taken at key on", Near(half[1000] / whole, 64.0f / 127.0f, 2e-3f));
        Check("and a key on at velocity 0 lets it go", FirstHeard(off, 100) == -1);
    }
    {
        // An effect's id past every split's keys names a split by its place (program 2's split 0 holds every key, so ask program 3's: one split, keys
        // 0 to 127, so its index 0 is reachable only by a key it holds; here a bank of its own).
        auto bank = std::make_shared<Bank>();
        bank->waves.push_back({.samples = Constant(4800, 0.5f), .loops = true});
        bank->samples.push_back({.wave = 0, .base_note = 72, .adsr1 = kInstantAdsr1, .adsr2 = kHoldAdsr2});
        bank->sample_sets.push_back({.samples = {0}});
        BankProgram program{.present = true};
        program.splits.push_back({.key_low = 120, .key_high = 120, .sample_set = 0});
        bank->programs.push_back(program);
        Rig rig({End(48000 * 4)});
        rig.player->SetBank(bank);
        rig.player->EffectOn(0, 1, 127); // no split holds key 0: split 0, at its sample's own pitch
        auto heard = rig.Next(1200);
        Check("an effect's id names a split by its place where no split's keys hold it", std::abs(heard[1000]) > 0.1f);
    }
    {
        // Placed (Noktus's own): kept for the instance's next key on, heard from there in surround.
        auto engine = AudioEngine::Create({.sample_rate = 48000, .speakers = Speakers::Surround71, .device = false});
        auto player = std::make_shared<SequencePlayer>();
        player->SetBank(TestBank());
        engine->Attach(player);
        player->EffectPlace(60, 1, Point{10, 0, 0});
        player->EffectOn(60, 1, 127);
        std::vector<float> out(1200 * 8);
        engine->Render(out);
        Check("an effect placed before its key on is heard from its place", std::abs(out[1000 * 8 + 7]) > 0.1f && std::abs(out[1000 * 8 + 6]) < 1e-5f);
    }
    {
        // A place is the instance's under the program it was given under: another program's same id and number isn't placed by it.
        auto engine = AudioEngine::Create({.sample_rate = 48000, .speakers = Speakers::Surround71, .device = false});
        auto player = std::make_shared<SequencePlayer>();
        player->SetBank(TestBank());
        engine->Attach(player);
        player->Message(0xC0, 1, 0);
        player->EffectPlace(60, 1, Point{10, 0, 0});
        player->Message(0xC0, 0, 0);
        player->EffectOn(60, 1, 127);
        std::vector<float> out(1200 * 8);
        engine->Render(out);
        Check("a place given under another program doesn't place it", std::abs(out[1000 * 8]) > 0.1f && std::abs(out[1000 * 8 + 7]) < 1e-5f);
    }
}

void Port() {
    {
        Rig rig({Cc(0, 7, 127), Cc(0, 11, 127), On(0), Off(480), On(480), End(480)});
        rig.Next(1200);
        rig.player->Stop();
        auto stopped = rig.Next(48000);
        Check("stopped, its notes are let go of and it waits", FirstHeard(stopped, 100) == -1 && !rig.player->Playing());
        rig.player->Play();
        auto resumed = rig.Next(48000);
        // It stood 1,200 frames in: the note off is due 22,800 frames on, the next note 24,000 after that.
        Check("played again, it carries on from where it stood", FirstHeard(resumed, 0) >= 22800 + 24000 - 2 && FirstHeard(resumed, 0) <= 22800 + 24000 + 2);
        const std::uint64_t before = rig.player->Ticks();
        rig.player->Rewind();
        auto rewound = rig.Next(2400);
        std::printf("ticks before rewinding %llu, after %llu\n", static_cast<unsigned long long>(before), static_cast<unsigned long long>(rig.player->Ticks()));
        Check("rewound, it's at its start, playing its first note", before >= 960 && rig.player->Ticks() == 0 && FirstHeard(rewound) >= 0 && FirstHeard(rewound) <= 2);
    }
    {
        // A new song while one plays: the old one's notes let go of, the new one stopped at its start until played.
        Rig rig({Cc(0, 7, 127), Cc(0, 11, 127), On(0), End(48000)});
        rig.Next(1200);
        auto next = std::make_shared<Sequence>();
        next->events = {Cc(0, 7, 127), Cc(0, 11, 127), On(480), End(480)};
        rig.player->SetSequence(next);
        auto quiet = rig.Next(4800);
        Check("a new song lets the old one's notes go and waits", FirstHeard(quiet, 100) == -1 && !rig.player->Playing());
        rig.player->Play();
        auto played = rig.Next(30000);
        Check("and played, it starts at its start", std::abs(FirstHeard(played) - 24000) <= 2);
    }
    {
        // A channel message from outside the song, played as the song's are.
        Rig rig({End(48000)});
        rig.player->Message(0xB0, 7, 127);
        rig.player->Message(0xB0, 11, 127);
        rig.player->Message(0x90, 60, 127);
        auto left = rig.Next(1200);
        Check("a message from outside plays on the channel", Near(left[1000], Whole(), 2e-3f));
    }
}

} // namespace

int main() {
    Timing();
    Channels();
    Loops();
    Many();
    Effects();
    Port();
    std::printf("%s\n", g_failures == 0 ? "all passed" : "FAILURES");
    return g_failures == 0 ? 0 : 1;
}
