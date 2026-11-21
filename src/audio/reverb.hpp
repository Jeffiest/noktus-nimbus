#pragma once

// The SPU2's reverb, as its hardware works it (psx-spx, "SPU Reverb Formula", "Reverb Buffer Resampling", "Reverb Examples"; CREDITS.md): a
// work area of 16-bit samples the reflections, combs and all-pass filters read and write as its address goes round, at half the voices' clock
// (24 kHz), its input and output resampled by the hardware's 39-tap filter.

#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include "noktus/audio.hpp"

namespace noktus::audio::spu {

class Reverb {
public:
    Reverb();

    // As the game sets a core's: its mode's registers, its work area cleared, and its output volume (EVOL, a 16-bit register's share, -1 to 1).
    void Set(ReverbMode mode, float volume);

    bool On() const { return mode_ != ReverbMode::Off; }

    // Adds what it returns for frames of input (stereo, interleaved, at the voices' clock, a value of 1 a full-scale sample) into out (the same).
    void Process(std::span<const float> in, std::span<float> out);

    // One step at half the clock, input in and output out as 16-bit values, as Process takes it between its filters (for tests).
    void Step(int in_left, int in_right, int &out_left, int &out_right);

private:
    struct Registers {
        std::uint16_t dAPF1, dAPF2, vIIR, vCOMB1, vCOMB2, vCOMB3, vCOMB4, vWALL;
        std::uint16_t vAPF1, vAPF2, mLSAME, mRSAME, mLCOMB1, mRCOMB1, mLCOMB2, mRCOMB2;
        std::uint16_t dLSAME, dRSAME, mLDIFF, mRDIFF, mLCOMB3, mRCOMB3, mLCOMB4, mRCOMB4;
        std::uint16_t dLDIFF, dRDIFF, mLAPF1, mRAPF1, mLAPF2, mRAPF2, vLIN, vRIN;
    };

    std::int16_t &At(int offset);

    ReverbMode                         mode_ = ReverbMode::Off;
    Registers                          r_{};
    int                                volume_ = 0; // EVOL
    std::vector<std::int16_t>          area_;       // the work area, room for the largest mode's
    std::size_t                        size_ = 1;   // the current mode's, in samples
    std::size_t                        address_ = 0;
    std::array<std::array<int, 39>, 2> input_{};     // the last 39 input samples a side, at the full clock, newest last
    std::array<std::array<int, 39>, 2> output_{};    // the last 39 output samples a side, at the full clock, every other one 0
    bool                               odd_ = false; // a reverb step on every other frame
};

} // namespace noktus::audio::spu
