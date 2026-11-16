#include "audio/speakers.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace noktus::audio {

namespace {

// The surrounds of music spread all around, under the front: 3 dB, as home-theatre upmixes set them, so the front still leads.
constexpr float kAroundShare = 0.70710678f;

// The game's own stereo pan law: the side panned to at full, the other side falling to nothing at the edge.
std::array<float, 2> FrontPan(float pan) {
    const float p = std::isfinite(pan) ? std::clamp(pan, -1.0f, 1.0f) : 0.0f;
    return {p <= 0.0f ? 1.0f : 1.0f - p, p >= 0.0f ? 1.0f : 1.0f + p};
}

// Each placeable speaker's angle in degrees from straight ahead, positive to the right (ITU-R BS.775: the front pair at 30, 5.1's surrounds at 110,
// 7.1's sides at 90 and backs at 150). The bass channel has none.
struct Placed {
    std::size_t channel;
    float       degrees;
};
std::size_t Ring(Speakers speakers, std::array<Placed, kMostChannels> *ring) {
    std::size_t count = 0;
    const auto  add = [&](std::size_t channel, float degrees) { (*ring)[count++] = {channel, degrees}; };
    switch (speakers) {
    case Speakers::Surround51:
        add(0, -30.0f), add(1, 30.0f), add(2, 0.0f), add(4, -110.0f), add(5, 110.0f);
        break;
    case Speakers::Surround71:
        add(0, -30.0f), add(1, 30.0f), add(2, 0.0f), add(4, -150.0f), add(5, 150.0f), add(6, -90.0f), add(7, 90.0f);
        break;
    default:
        add(0, -30.0f), add(1, 30.0f);
        break;
    }
    std::sort(ring->begin(), ring->begin() + static_cast<std::ptrdiff_t>(count), [](const Placed &a, const Placed &b) { return a.degrees < b.degrees; });
    return count;
}

// Between the two speakers either side of the direction, at constant power.
Gains Around(Speakers speakers, float azimuth) {
    std::array<Placed, kMostChannels> ring{};
    const std::size_t                 count = Ring(speakers, &ring);
    float degrees = std::isfinite(azimuth) ? std::remainder(azimuth, 2.0f * std::numbers::pi_v<float>) * (180.0f / std::numbers::pi_v<float>) : 0.0f;
    Gains gains{};
    for (std::size_t i = 0; i < count; i++) {
        const Placed &from = ring[i];
        const Placed &to = ring[(i + 1) % count];
        const float   span = i + 1 < count ? to.degrees - from.degrees : to.degrees + 360.0f - from.degrees; // the last pair wraps behind
        float         along = degrees - from.degrees;
        if (along < 0.0f) {
            along += 360.0f;
        }
        if (along <= span) {
            const float t = span > 0.0f ? along / span : 0.0f;
            gains[from.channel] += std::cos(t * std::numbers::pi_v<float> * 0.5f);
            gains[to.channel] += std::sin(t * std::numbers::pi_v<float> * 0.5f);
            return gains;
        }
    }
    return gains;
}

Gains FoldToMono(const Gains &stereo) {
    Gains mono{};
    mono[0] = 0.5f * (stereo[0] + stereo[1]);
    return mono;
}

} // namespace

std::size_t Channels(Speakers speakers) {
    switch (speakers) {
    case Speakers::Mono:
        return 1;
    case Speakers::Stereo:
        return 2;
    case Speakers::Surround51:
        return 6;
    case Speakers::Surround71:
        return 8;
    }
    return 2;
}

Role ChannelRole(Speakers speakers, std::size_t channel) {
    if (speakers == Speakers::Mono) {
        return Role::Mono;
    }
    static constexpr std::array<Role, kMostChannels> kOrder = {Role::FrontLeft, Role::FrontRight, Role::Centre,   Role::Bass,
                                                               Role::BackLeft,  Role::BackRight,  Role::SideLeft, Role::SideRight};
    return kOrder[std::min(channel, kMostChannels - 1)];
}

Gains PlaceMono(Speakers speakers, const Placement &placement) {
    Gains gains{};
    if (placement.kind == Placement::Kind::Direction && (speakers == Speakers::Surround51 || speakers == Speakers::Surround71)) {
        return Around(speakers, placement.azimuth);
    }
    // In front: panned as the game pans, or by how far to a side the direction lies; centred, both sides full.
    const float pan = placement.kind == Placement::Kind::Front ? placement.pan
                      : placement.kind == Placement::Kind::Direction && std::isfinite(placement.azimuth) ? std::sin(placement.azimuth)
                                                                                                            : 0.0f;
    const std::array<float, 2> sides = FrontPan(pan);
    gains[0] = sides[0];
    gains[1] = sides[1];
    return speakers == Speakers::Mono ? FoldToMono(gains) : gains;
}

PairGains PlacePair(Speakers speakers, const Placement &placement, MusicSpread spread) {
    PairGains pair;
    if (placement.kind == Placement::Kind::Direction) {
        // A pair from one direction is heard as one: half of each side, there.
        const Gains one = PlaceMono(speakers, placement);
        for (std::size_t c = 0; c < kMostChannels; c++) {
            pair.left[c] = pair.right[c] = 0.5f * one[c];
        }
        return pair;
    }
    // Balanced as the game balances a stereo pair, each side held to its own speaker.
    const std::array<float, 2> sides = FrontPan(placement.kind == Placement::Kind::Front ? placement.pan : 0.0f);
    if (speakers == Speakers::Mono) {
        pair.left[0] = 0.5f * sides[0];
        pair.right[0] = 0.5f * sides[1];
        return pair;
    }
    pair.left[0] = sides[0];
    pair.right[1] = sides[1];
    (void)spread;
    return pair;
}

float AroundShare(Speakers speakers, const Placement &placement, MusicSpread spread) {
    const bool surround = speakers == Speakers::Surround51 || speakers == Speakers::Surround71;
    return surround && placement.kind == Placement::Kind::Around && spread == MusicSpread::AllAround ? kAroundShare : 0.0f;
}

} // namespace noktus::audio
