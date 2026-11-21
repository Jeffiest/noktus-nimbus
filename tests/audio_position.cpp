#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

#include "noktus/audio.hpp"
#include "noktus/synth.hpp"

// Positioned sound (AUDIO_PLAN.md slice 4): a sound placed in the world is heard from its direction from the listener in 5.1 and 7.1, worked out
// afresh as the listener turns; in stereo, by the game's own pan; near the listener, easing to that pan in front.
namespace {

using namespace noktus::audio;

int g_failures = 0;

void Check(const char *what, bool passed) {
    std::printf("%s %s\n", passed ? "ok    " : "FAILED", what);
    g_failures += passed ? 0 : 1;
}

bool Near(float a, float b, float within = 2e-3f) { return std::abs(a - b) <= within; }

std::shared_ptr<Samples> Ones() {
    auto samples = std::make_shared<Samples>();
    samples->data.assign(4800, 1.0f);
    return samples;
}

// Each channel's gain for a sound at a place, once it has settled (after a block, so a listener's turn has been taken in).
std::vector<float> Heard(Speakers speakers, const Placement &placement, const Listener &listener = {}) {
    auto engine = AudioEngine::Create({.sample_rate = 48000, .speakers = speakers, .device = false});
    engine->SetListener(listener);
    engine->Start(Ones(), {.placement = placement, .loop = true});
    const std::size_t  channels = Channels(speakers);
    std::vector<float> out(512 * channels);
    engine->Render(out);
    return {out.end() - static_cast<std::ptrdiff_t>(channels), out.end()};
}

Placement At(float x, float y, float z, float pan = 0.0f, float size = 0.0f) {
    return {
        .kind = Placement::Kind::Positioned, .pan = pan, .position = {x, y, z},
                .size = size
    };
}

void Directions() {
    // 7.1's channels: front left 0, right 1, centre 2, bass 3, back left 4, back right 5, side left 6, side right 7.
    const auto right = Heard(Speakers::Surround71, At(10, 0, 0));
    // A centred pan is both fronts whole: placed, it's as loud, sqrt(2) on one speaker.
    const float whole = std::sqrt(2.0f);
    Check("to the listener's right, on the right side speaker, as loud as centred in front", Near(right[7], whole) && Near(right[1], 0.0f) && Near(right[5], 0.0f));
    const auto behind = Heard(Speakers::Surround71, At(0, 0, -10));
    Check("behind, between the back pair, at constant power", Near(behind[4], 1.0f) && Near(behind[5], 1.0f));
    const auto ahead = Heard(Speakers::Surround71, At(0, 0, 10));
    Check("ahead, on the centre", Near(ahead[2], whole) && Near(ahead[0], 0.0f) && Near(ahead[1], 0.0f));
    const auto above = Heard(Speakers::Surround71, At(10, 50, 0));
    Check("above or below, from its direction across", Near(above[7], whole));
    // 5.1: to the right lies between the front right (30 degrees) and the right surround (110).
    const auto five = Heard(Speakers::Surround51, At(10, 0, 0));
    std::printf("5.1, to the right: front right %.3f, surround right %.3f\n", five[1], five[5]);
    Check("in 5.1, between the front right and the right surround", five[1] > 0.4f && five[5] > 0.4f && Near(five[1] * five[1] + five[5] * five[5], 2.0f));
    // Panned hard left in front (power 1): placed, one speaker whole.
    Check("as loud placed as its pan in front, whatever its pan", Near(Heard(Speakers::Surround71, At(10, 0, 0, -1.0f))[7], 1.0f));
    // Nowhere to be placed (no way ahead or to the right, a place that isn't a number): its pan in front.
    Listener blind;
    blind.forward = {0, 0, 0};
    blind.right = {0, 0, 0};
    const auto lost = Heard(Speakers::Surround71, At(10, 0, 0), blind);
    const auto nan = Heard(Speakers::Surround71, At(std::nanf(""), 0, 0));
    const auto far = Heard(Speakers::Surround71, At(INFINITY, 0, 0));
    Check("with no way to place it, heard by its pan in front", Near(lost[0], 1.0f) && Near(lost[1], 1.0f) && Near(nan[0], 1.0f) && Near(nan[1], 1.0f) &&
                                                                    Near(far[0], 1.0f) && Near(far[7], 0.0f));
    Check("and the bass channel stays silent", Near(right[3], 0.0f) && Near(five[3], 0.0f));
}

void Turning() {
    // Turned to face along x: what was to the right is ahead, without the sound being placed again.
    auto engine = AudioEngine::Create({.sample_rate = 48000, .speakers = Speakers::Surround71, .device = false});
    engine->Start(Ones(), {.placement = At(10, 0, 0), .loop = true});
    std::vector<float> out(512 * 8);
    engine->Render(out);
    const float before = out[out.size() - 8 + 7];
    Listener    facing_x;
    facing_x.forward = {1, 0, 0};
    facing_x.right = {0, 0, -1};
    engine->SetListener(facing_x);
    engine->Render(out);
    engine->Render(out);
    Check("as the listener turns to face it, it moves to the centre",
          Near(before, std::sqrt(2.0f)) && Near(out[out.size() - 8 + 2], std::sqrt(2.0f)) && Near(out[out.size() - 8 + 7], 0.0f));
    // And moved past it, behind.
    Listener past = facing_x;
    past.position = {20, 0, 0};
    engine->SetListener(past);
    engine->Render(out);
    engine->Render(out);
    Check("and walking past it, it's behind", Near(out[out.size() - 8 + 4], 1.0f) && Near(out[out.size() - 8 + 5], 1.0f));
}

void Stereo() {
    // In stereo the game's own pan, wherever it is: the near side whole, the far by the driver's law.
    const auto stereo = Heard(Speakers::Stereo, At(0, 0, -10, 0.5f));
    Check("in stereo, heard by the game's pan, not its place", Near(stereo[0], 0.5f) && Near(stereo[1], 1.0f));
    const auto mono = Heard(Speakers::Mono, At(10, 0, 0, 0.5f));
    Check("in mono, folded down from that", Near(mono[0], 0.75f));
}

void Size() {
    // At a quarter of its size from the listener, a quarter of its power from its direction, the rest from its pan in front (centred: both fronts
    // whole), holding its level.
    const auto near = Heard(Speakers::Surround71, At(1, 0, 0, 0.0f, 4.0f));
    std::printf("a quarter of its size away: front left %.3f, front right %.3f, side right %.3f\n", near[0], near[1], near[7]);
    float power = 0.0f;
    for (const float g : near) {
        power += g * g;
    }
    Check("near the listener, eased towards its pan in front by power, holding its level",
          Near(near[0], std::sqrt(0.75f)) && Near(near[1], std::sqrt(0.75f)) && Near(near[7], std::sqrt(0.25f) * std::sqrt(2.0f)) && Near(power, 2.0f));
    // Ahead and to the right, on the front right speaker the front pan also uses: still its level, at every share.
    bool held = true;
    for (const float distance : {1.0f, 2.0f, 3.0f}) {
        const auto angled = Heard(Speakers::Surround71, At(distance * 0.5f, 0, distance * std::sqrt(3.0f) * 0.5f, 0.0f, 4.0f));
        float      sum = 0.0f;
        for (const float g : angled) {
            sum += g * g;
        }
        held = held && Near(sum, 2.0f, 5e-3f);
    }
    Check("and where its direction shares a speaker with the front, its level holds", held);
    const auto at = Heard(Speakers::Surround71, At(0, 0, 0, -1.0f, 4.0f));
    Check("at the listener, its pan in front alone", Near(at[0], 1.0f) && Near(at[1], 0.0f) && Near(at[7], 0.0f));
}

void Pairs() {
    // A stereo pair placed: in surround heard as one, half of each side, from its place; in stereo balanced by its pan.
    auto pair = std::make_shared<Samples>();
    pair->channels = 2;
    pair->data.assign(4800 * 2, 1.0f);
    const auto heard = [&](Speakers speakers, const Placement &placement) {
        auto engine = AudioEngine::Create({.sample_rate = 48000, .speakers = speakers, .device = false});
        engine->Start(pair, {.placement = placement, .loop = true});
        const std::size_t  channels = Channels(speakers);
        std::vector<float> out(512 * channels);
        engine->Render(out);
        return std::vector<float>(out.end() - static_cast<std::ptrdiff_t>(channels), out.end());
    };
    const auto surround = heard(Speakers::Surround71, At(10, 0, 0));
    const auto stereo = heard(Speakers::Stereo, At(10, 0, 0, 0.5f));
    Check("a placed pair is heard as one from its place in surround", Near(surround[7], std::sqrt(2.0f)) && Near(surround[0], 0.0f));
    Check("and balanced by its pan in stereo", Near(stereo[0], 0.5f) && Near(stereo[1], 1.0f));
}

void Keys() {
    auto bank = std::make_shared<Bank>();
    bank->waves.push_back({.samples = Ones(), .loops = true});
    bank->samples.push_back({.wave = 0, .adsr1 = 0x000F, .adsr2 = 0x1FC0});
    bank->sample_sets.push_back({.samples = {0}});
    BankProgram program{.present = true};
    program.splits.push_back({.sample_set = 0});
    bank->programs.push_back(program);
    auto               engine = AudioEngine::Create({.sample_rate = 48000, .speakers = Speakers::Surround71, .device = false});
    Synth              synth(*engine);
    const KeyId        key = synth.KeyOn(bank, {
                                                   .velocity = 127, .position = Point{10, 0, 0}
    });
    std::vector<float> out(512 * 8);
    engine->Render(out);
    const bool right = out[out.size() - 8 + 7] > 0.4f && Near(out[out.size() - 8 + 6], 0.0f);
    synth.SetPosition(key, Point{-10, 0, 0});
    engine->Render(out);
    engine->Render(out);
    Check("a key with a position is heard from it, and moved, from its new place",
          right && out[out.size() - 8 + 6] > 0.4f && Near(out[out.size() - 8 + 7], 0.0f));
    synth.SetPosition(key, std::nullopt);
    engine->Render(out);
    engine->Render(out);
    Check("and its position taken away, in front by its pan", out[out.size() - 8 + 0] > 0.4f && Near(out[out.size() - 8 + 0], out[out.size() - 8 + 1]) &&
                                                                  Near(out[out.size() - 8 + 6], 0.0f));
}

} // namespace

int main() {
    Directions();
    Turning();
    Stereo();
    Size();
    Pairs();
    Keys();
    std::printf("%s\n", g_failures == 0 ? "all passed" : "FAILURES");
    return g_failures == 0 ? 0 : 1;
}
