#pragma once

// A voice as the PlayStation 2's sound processor (the SPU2) plays one: its envelope, its pitch counter and its four-point Gaussian interpolation,
// worked as the hardware works them, from the hardware's documentation (psx-spx, "SPU ADSR" and "4-Point Gaussian Interpolation"; CREDITS.md). It
// runs at the SPU2's clock, 48 kHz.

#include <array>
#include <cstdint>
#include <span>

namespace noktus::audio::spu {

inline constexpr int           kClock = 48000;      // the SPU2's, at which its counters run
inline constexpr std::uint16_t kMostPitch = 0x3FFF; // a pitch register's most: 0x1000 plays a sample at the clock's rate
inline constexpr int           kLoudest = 0x7FFF;   // an envelope's top

// The envelope (ADSR1, ADSR2, as the registers hold them): attack from silence to the top, decay to the sustain level, sustain until the key is
// let go, then release to silence.
class Envelope {
public:
    enum class Phase : std::uint8_t {
        Off,
        Attack,
        Decay,
        Sustain,
        Release
    };

    void Start(std::uint16_t adsr1, std::uint16_t adsr2);
    void Release();
    void Silence();
    // One tick of the clock.
    void Tick();

    int Level() const { return level_; }

    Phase Now() const { return phase_; }

private:
    void Enter(Phase phase);
    void Step(int shift, int field, bool fielded, bool exponential, bool decreasing);

    std::uint16_t adsr1_ = 0;
    std::uint16_t adsr2_ = 0;
    int           level_ = 0;
    int           counter_ = 0;
    Phase         phase_ = Phase::Off;
};

// The SPU2's interpolation table: 512 weights, each four (i, 0xFF - i, 0x100 + i, 0x1FF - i) summing to 0x7F7F to 0x7F81.
const std::array<std::int16_t, 512> &GaussTable();

// The four most recent samples, oldest first, weighted by the table at i (the pitch counter's bits 4 to 11), as the hardware sums them.
int Interpolate(const std::array<int, 4> &recent, int i);

// The same four through a Catmull-Rom curve between the middle two, at the counter's place between them (its low 12 bits): crisper at the top
// than the hardware's (Interpolation::Cubic), as long behind as its Gaussian is.
int InterpolateCubic(const std::array<int, 4> &recent, std::uint32_t counter);

} // namespace noktus::audio::spu
