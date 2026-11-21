#pragma once

// Where each layout's speakers stand, and the gains that place a sound on them.

#include <array>
#include <cstddef>

#include "noktus/audio.hpp"

namespace noktus::audio {

inline constexpr std::size_t kMostChannels = 8;
inline constexpr std::size_t kLfe = 3; // the bass channel, in the 5.1 and 7.1 orders: left silent for the receiver's bass management
// A side's share on the surrounds where sound is spread all around (music, reverb): 3 dB under the front, as home-theatre upmixes set them, so
// the front still leads.
inline constexpr float kSurroundShare = 0.70710678f;
using Gains = std::array<float, kMostChannels>;

// What each channel of a layout is, by place.
enum class Role : std::uint8_t {
    FrontLeft,
    FrontRight,
    Centre,
    Bass,
    BackLeft,
    BackRight,
    SideLeft,
    SideRight,
    Mono,
};
Role ChannelRole(Speakers speakers, std::size_t channel);

// A one-channel sound's gain on each channel, a positioned one heard by the listener. Mono layouts fold the stereo gains down.
Gains PlaceMono(Speakers speakers, const Placement &placement, const Listener &listener = {});

// A stereo pair's: its left's gains and its right's, onto the layout's channels, without the surround bed (AroundShare) that Around adds
// decorrelated.
struct PairGains {
    Gains left{};
    Gains right{};
};

PairGains PlacePair(Speakers speakers, const Placement &placement, MusicSpread spread, const Listener &listener = {});

// How much of an Around pair goes to the surrounds, each side, before decorrelation: 0 where it isn't spread there.
float AroundShare(Speakers speakers, const Placement &placement, MusicSpread spread);

} // namespace noktus::audio
