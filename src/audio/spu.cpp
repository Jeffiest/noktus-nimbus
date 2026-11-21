#include "audio/spu.hpp"

#include <algorithm>
#include <cmath>

namespace noktus::audio::spu {

void Envelope::Start(std::uint16_t adsr1, std::uint16_t adsr2) {
    adsr1_ = adsr1;
    adsr2_ = adsr2;
    level_ = 0;
    Enter(Phase::Attack);
}

void Envelope::Release() {
    if (phase_ != Phase::Off) {
        Enter(Phase::Release);
    }
}

void Envelope::Silence() {
    level_ = 0;
    phase_ = Phase::Off;
}

void Envelope::Enter(Phase phase) {
    phase_ = phase;
    counter_ = 0;
}

// A step of the level: by the step (from its two-bit field, +7 to +4 rising, -8 to -5 falling) shifted up where the shift is small, or as often
// as the counter rolls over where it's large. An exponential rise slows (a slower straight line, not a curve) past 0x6000; an exponential fall
// steps by its share of the level. Decay and release have no step field: theirs is -8.
void Envelope::Step(int shift, int field, bool fielded, bool exponential, bool decreasing) {
    int amount = (decreasing ? -8 + field : 7 - field) << std::max(0, 11 - shift);
    int increment = 0x8000 >> std::max(0, shift - 11);
    if (exponential && !decreasing && level_ > 0x6000) {
        if (shift < 10) {
            amount >>= 2;
        } else if (shift >= 11) {
            increment >>= 2;
        } else {
            amount >>= 1;
            increment >>= 1;
        }
    } else if (exponential && decreasing) {
        // Shifted, as the hardware's arithmetic is, so it floors: a slow fall still reaches silence rather than stopping a step short.
        amount = (amount * level_) >> 15;
    }
    // A rate with every bit set (0x7F, or a shift of 0x1F without a step field) never steps.
    const bool still = fielded ? ((shift << 2) | field) == 0x7F : shift == 0x1F;
    if (!still) {
        increment = std::max(increment, 1);
    }
    counter_ += increment;
    if ((counter_ & 0x8000) == 0) {
        return;
    }
    counter_ &= 0x7FFF;
    level_ = decreasing ? std::max(level_ + amount, 0) : std::clamp(level_ + amount, -0x8000, kLoudest);
}

void Envelope::Tick() {
    switch (phase_) {
        case Phase::Off:
            return;
        case Phase::Attack:
            // Bit 15 exponential, bits 10 to 14 the shift, 8 and 9 the step (+7 to +4).
            Step((adsr1_ >> 10) & 0x1F, (adsr1_ >> 8) & 3, true, (adsr1_ & 0x8000) != 0, false);
            if (level_ >= kLoudest) {
                Enter(Phase::Decay);
            }
            return;
        case Phase::Decay:
            // Bits 4 to 7 the shift, its step -8, always exponential; until under the sustain level, bits 0 to 3, (n + 1) * 0x800. Whether the
            // hardware tests before stepping or after isn't documented: tested first here, so a level of 0xF (above the top) sustains at once;
            // emulators are said to step first, which with a fast decay sustains a step lower (two of Dark Cloud's samples, by about 2.5 dB).
            // To settle by ear against the PS2 (AUDIO_PLAN.md, slice 2).
            if (level_ < ((adsr1_ & 0x0F) + 1) * 0x800) {
                Enter(Phase::Sustain);
                return;
            }
            Step((adsr1_ >> 4) & 0x0F, 0, false, true, true);
            return;
        case Phase::Sustain: {
            // Bit 15 exponential, 14 falling, bits 8 to 12 the shift, 6 and 7 the step (+7 to +4 rising, -8 to -5 falling); until let go.
            Step((adsr2_ >> 8) & 0x1F, (adsr2_ >> 6) & 3, true, (adsr2_ & 0x8000) != 0, (adsr2_ & 0x4000) != 0);
            return;
        }
        case Phase::Release:
            // Bit 5 exponential, bits 0 to 4 the shift, its step -8; to silence.
            Step(adsr2_ & 0x1F, 0, false, (adsr2_ & 0x20) != 0, true);
            if (level_ <= 0) {
                Silence();
            }
            return;
    }
}

const std::array<std::int16_t, 512> &GaussTable() {
    // clang-format off: eight to a row, as the documentation lists them
    static constexpr std::array<std::int16_t, 512> kTable = {
        -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1,
        0, 0, 0, 0, 0, 0, 0, 1,
        1, 1, 1, 2, 2, 2, 3, 3,
        3, 4, 4, 5, 5, 6, 7, 7,
        8, 9, 9, 10, 11, 12, 13, 14,
        15, 16, 17, 18, 19, 21, 22, 24,
        25, 27, 28, 30, 32, 33, 35, 37,
        39, 41, 44, 46, 48, 51, 53, 56,
        58, 61, 64, 67, 70, 73, 77, 80,
        84, 87, 91, 95, 99, 103, 107, 111,
        116, 120, 125, 130, 135, 140, 145, 150,
        156, 161, 167, 173, 179, 186, 192, 199,
        205, 212, 219, 227, 234, 242, 250, 257,
        266, 274, 283, 291, 300, 309, 319, 328,
        338, 348, 358, 369, 379, 390, 401, 412,
        424, 436, 448, 460, 473, 485, 498, 512,
        525, 539, 553, 567, 582, 597, 612, 627,
        643, 659, 675, 692, 708, 726, 743, 761,
        779, 797, 816, 835, 854, 874, 894, 914,
        935, 956, 977, 999, 1020, 1043, 1066, 1089,
        1112, 1136, 1160, 1184, 1209, 1234, 1260, 1286,
        1312, 1339, 1366, 1394, 1422, 1450, 1479, 1508,
        1537, 1567, 1598, 1628, 1660, 1691, 1723, 1756,
        1789, 1822, 1856, 1890, 1924, 1959, 1995, 2031,
        2067, 2104, 2141, 2179, 2217, 2256, 2295, 2334,
        2374, 2415, 2456, 2497, 2539, 2582, 2624, 2668,
        2712, 2756, 2801, 2846, 2892, 2938, 2985, 3032,
        3079, 3128, 3176, 3225, 3275, 3325, 3376, 3427,
        3479, 3531, 3584, 3637, 3691, 3745, 3799, 3855,
        3910, 3967, 4023, 4081, 4138, 4197, 4255, 4315,
        4374, 4435, 4495, 4557, 4619, 4681, 4744, 4807,
        4871, 4935, 5000, 5065, 5131, 5197, 5264, 5332,
        5399, 5468, 5536, 5606, 5676, 5746, 5817, 5888,
        5959, 6032, 6104, 6177, 6251, 6325, 6400, 6475,
        6550, 6626, 6702, 6779, 6856, 6934, 7012, 7091,
        7170, 7249, 7329, 7409, 7490, 7571, 7653, 7735,
        7817, 7900, 7983, 8066, 8150, 8234, 8319, 8404,
        8489, 8575, 8661, 8748, 8834, 8922, 9009, 9097,
        9185, 9273, 9362, 9451, 9541, 9630, 9720, 9811,
        9901, 9992, 10083, 10174, 10266, 10358, 10450, 10542,
        10635, 10727, 10820, 10913, 11007, 11100, 11194, 11288,
        11382, 11476, 11571, 11665, 11760, 11855, 11950, 12045,
        12140, 12236, 12331, 12427, 12522, 12618, 12714, 12809,
        12905, 13001, 13097, 13193, 13289, 13385, 13481, 13577,
        13673, 13769, 13865, 13961, 14056, 14152, 14248, 14343,
        14439, 14534, 14630, 14725, 14820, 14915, 15010, 15104,
        15199, 15293, 15387, 15481, 15575, 15669, 15762, 15855,
        15948, 16041, 16133, 16226, 16317, 16409, 16500, 16592,
        16682, 16773, 16863, 16953, 17042, 17131, 17220, 17308,
        17396, 17484, 17571, 17658, 17744, 17830, 17916, 18001,
        18086, 18170, 18254, 18337, 18420, 18502, 18584, 18665,
        18746, 18826, 18905, 18985, 19063, 19141, 19219, 19295,
        19372, 19447, 19522, 19597, 19671, 19744, 19816, 19888,
        19959, 20030, 20100, 20169, 20238, 20306, 20373, 20439,
        20505, 20570, 20634, 20698, 20760, 20822, 20884, 20944,
        21004, 21063, 21121, 21178, 21235, 21290, 21345, 21399,
        21452, 21505, 21556, 21607, 21657, 21706, 21754, 21801,
        21848, 21893, 21938, 21982, 22025, 22066, 22107, 22148,
        22187, 22225, 22262, 22299, 22334, 22369, 22402, 22435,
        22467, 22498, 22527, 22556, 22584, 22611, 22637, 22662,
        22686, 22709, 22731, 22752, 22772, 22791, 22809, 22826,
        22842, 22857, 22872, 22885, 22897, 22908, 22918, 22927,
        22935, 22942, 22948, 22953, 22957, 22960, 22962, 22963,
    };
    // clang-format on
    return kTable;
}

int Interpolate(const std::array<int, 4> &recent, int i) {
    const auto &g = GaussTable();
    i &= 0xFF;
    int out = (g[0x0FF - i] * recent[0]) >> 15;
    out += (g[0x1FF - i] * recent[1]) >> 15;
    out += (g[0x100 + i] * recent[2]) >> 15;
    out += (g[0x000 + i] * recent[3]) >> 15;
    return out;
}

int InterpolateCubic(const std::array<int, 4> &recent, std::uint32_t counter) {
    const float t = static_cast<float>(counter & 0xFFF) / 4096.0f;
    const float p0 = static_cast<float>(recent[0]);
    const float p1 = static_cast<float>(recent[1]);
    const float p2 = static_cast<float>(recent[2]);
    const float p3 = static_cast<float>(recent[3]);
    const float value = p1 + 0.5f * t * (p2 - p0 + t * (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3 + t * (3.0f * (p1 - p2) + p3 - p0)));
    return std::clamp(static_cast<int>(std::lround(value)), -0x8000, 0x7FFF);
}

} // namespace noktus::audio::spu
