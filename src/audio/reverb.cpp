#include "audio/reverb.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace noktus::audio::spu {

namespace {

// The registers each mode sets (psx-spx's examples, as the PlayStation's sound library sets them, taken to be the PS2's too: the same sample
// counts, at the SPU2's 24 kHz rather than 22.05), and the work area it needs, in bytes.
struct Preset {
    std::size_t                   bytes;
    std::array<std::uint16_t, 32> registers;
};

constexpr std::array<Preset, 10> kPresets = {
    {
     // Room: 9920 bytes
        {9920, {0x007D, 0x005B, 0x6D80, 0x54B8, 0xBED0, 0x0000, 0x0000, 0xBA80, 0x5800, 0x5300, 0x04D6, 0x0333, 0x03F0, 0x0227, 0x0374, 0x01EF, 0x0334, 0x01B5, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x01B4, 0x0136, 0x00B8, 0x005C, 0x8000, 0x8000}},
     // Studio Small: 8000 bytes
        {8000, {0x0033, 0x0025, 0x70F0, 0x4FA8, 0xBCE0, 0x4410, 0xC0F0, 0x9C00, 0x5280, 0x4EC0, 0x03E4, 0x031B, 0x03A4, 0x02AF, 0x0372, 0x0266, 0x031C, 0x025D, 0x025C, 0x018E, 0x022F, 0x0135, 0x01D2, 0x00B7, 0x018F, 0x00B5, 0x00B4, 0x0080, 0x004C, 0x0026, 0x8000, 0x8000}},
     // Studio Medium: 18496 bytes
        {18496, {0x00B1, 0x007F, 0x70F0, 0x4FA8, 0xBCE0, 0x4510, 0xBEF0, 0xB4C0, 0x5280, 0x4EC0, 0x0904, 0x076B, 0x0824, 0x065F, 0x07A2, 0x0616, 0x076C, 0x05ED, 0x05EC, 0x042E, 0x050F, 0x0305, 0x0462, 0x02B7, 0x042F, 0x0265, 0x0264, 0x01B2, 0x0100, 0x0080, 0x8000, 0x8000}},
     // Studio Large: 28640 bytes
        {28640, {0x00E3, 0x00A9, 0x6F60, 0x4FA8, 0xBCE0, 0x4510, 0xBEF0, 0xA680, 0x5680, 0x52C0, 0x0DFB, 0x0B58, 0x0D09, 0x0A3C, 0x0BD9, 0x0973, 0x0B59, 0x08DA, 0x08D9, 0x05E9, 0x07EC, 0x04B0, 0x06EF, 0x03D2, 0x05EA, 0x031D, 0x031C, 0x0238, 0x0154, 0x00AA, 0x8000, 0x8000}},
     // Hall: 44512 bytes
        {44512, {0x01A5, 0x0139, 0x6000, 0x5000, 0x4C00, 0xB800, 0xBC00, 0xC000, 0x6000, 0x5C00, 0x15BA, 0x11BB, 0x14C2, 0x10BD, 0x11BC, 0x0DC1, 0x11C0, 0x0DC3, 0x0DC0, 0x09C1, 0x0BC4, 0x07C1, 0x0A00, 0x06CD, 0x09C2, 0x05C1, 0x05C0, 0x041A, 0x0274, 0x013A, 0x8000, 0x8000}},
     // Half Echo: 15360 bytes
        {15360, {0x0017, 0x0013, 0x70F0, 0x4FA8, 0xBCE0, 0x4510, 0xBEF0, 0x8500, 0x5F80, 0x54C0, 0x0371, 0x02AF, 0x02E5, 0x01DF, 0x02B0, 0x01D7, 0x0358, 0x026A, 0x01D6, 0x011E, 0x012D, 0x00B1, 0x011F, 0x0059, 0x01A0, 0x00E3, 0x0058, 0x0040, 0x0028, 0x0014, 0x8000, 0x8000}},
     // Space Echo: 63168 bytes
        {63168, {0x033D, 0x0231, 0x7E00, 0x5000, 0xB400, 0xB000, 0x4C00, 0xB000, 0x6000, 0x5400, 0x1ED6, 0x1A31, 0x1D14, 0x183B, 0x1BC2, 0x16B2, 0x1A32, 0x15EF, 0x15EE, 0x1055, 0x1334, 0x0F2D, 0x11F6, 0x0C5D, 0x1056, 0x0AE1, 0x0AE0, 0x07A2, 0x0464, 0x0232, 0x8000, 0x8000}},
     // Chaos Echo: 98368 bytes
        {98368, {0x0001, 0x0001, 0x7FFF, 0x7FFF, 0x0000, 0x0000, 0x0000, 0x8100, 0x0000, 0x0000, 0x1FFF, 0x0FFF, 0x1005, 0x0005, 0x0000, 0x0000, 0x1005, 0x0005, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x1004, 0x1002, 0x0004, 0x0002, 0x8000, 0x8000}},
     // Delay: 98368 bytes
        {98368, {0x0001, 0x0001, 0x7FFF, 0x7FFF, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x1FFF, 0x0FFF, 0x1005, 0x0005, 0x0000, 0x0000, 0x1005, 0x0005, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x1004, 0x1002, 0x0004, 0x0002, 0x8000, 0x8000}},
     // Reverb off: 16 bytes
        {16, {0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0001, 0x0001, 0x0001, 0x0001, 0x0001, 0x0001, 0x0000, 0x0000, 0x0001, 0x0001, 0x0001, 0x0001, 0x0001, 0x0001, 0x0000, 0x0000, 0x0001, 0x0001, 0x0001, 0x0001, 0x0000, 0x0000}},
     }
};

// What each mode is set from, in the order of ReverbMode.
constexpr std::array<std::size_t, 10> kPresetOf = {9, 0, 1, 2, 3, 4, 6, 7, 8, 5};

// The resampling filter's 39 taps, halving the rate going in and doubling it coming out.
constexpr std::array<int, 39> kFir = {-1, 0, 2, 0, -10, 0, 35, 0, -103, 0, 266, 0, -616, 0, 1332, 0, -2960, 0, 10246, 16384,
                                      10246, 0, -2960, 0, 1332, 0, -616, 0, 266, 0, -103, 0, 35, 0, -10, 0, 2, 0, -1};

constexpr std::size_t kLargestArea = 98368 / 2;

int Saturate(int value) { return std::clamp(value, -0x8000, 0x7FFF); }

// In 64 bits: a sum of reflections can reach past 100,000 before it's scaled, too much to multiply by a 16-bit volume in 32.
int Scale(int value, std::uint16_t volume) { return static_cast<int>((static_cast<long long>(value) * static_cast<std::int16_t>(volume)) >> 15); }

int Filter(const std::array<int, 39> &history) {
    long long sum = 0;
    for (std::size_t i = 0; i < kFir.size(); i++) {
        sum += static_cast<long long>(kFir[i]) * history[i];
    }
    return static_cast<int>(sum >> 15);
}

void Push(std::array<int, 39> &history, int value) {
    std::copy(history.begin() + 1, history.end(), history.begin());
    history.back() = value;
}

} // namespace

Reverb::Reverb() : area_(kLargestArea, 0) {}

void Reverb::Set(ReverbMode mode, float volume) {
    mode_ = mode;
    const Preset &preset = kPresets[kPresetOf[std::min(static_cast<std::size_t>(mode), kPresetOf.size() - 1)]];
    static_assert(sizeof(Registers) == sizeof(preset.registers));
    std::memcpy(&r_, preset.registers.data(), sizeof(r_));
    size_ = std::max<std::size_t>(preset.bytes / 2, 1);
    // Cleared each time it's set, as the game asks (SD_REV_MODE_CLEAR_WA).
    std::fill(area_.begin(), area_.end(), 0);
    address_ = 0;
    input_ = {};
    output_ = {};
    odd_ = false;
    volume_ = std::isfinite(volume) ? std::clamp(static_cast<int>(volume * 32768.0f), -0x8000, 0x7FFF) : 0;
}

// An address relative to the current one, in 16-bit samples, wrapped within the work area.
std::int16_t &Reverb::At(int offset) {
    const auto size = static_cast<long long>(size_);
    long long  at = (static_cast<long long>(address_) + offset) % size;
    if (at < 0) {
        at += size;
    }
    return area_[static_cast<std::size_t>(at)];
}

void Reverb::Step(int in_left, int in_right, int &out_left, int &out_right) {
    // The registers' addresses count 8-byte units: four samples. "-1" below is the hardware's "-2" bytes, the sample before.
    const auto a = [](std::uint16_t reg) { return static_cast<int>(reg) * 4; };
    const int  lin = Scale(in_left, r_.vLIN);
    const int  rin = Scale(in_right, r_.vRIN);
    // Same side reflection, left to left and right to right.
    const int lsame = At(a(r_.mLSAME) - 1);
    const int rsame = At(a(r_.mRSAME) - 1);
    At(a(r_.mLSAME)) = static_cast<std::int16_t>(Saturate(Scale(lin + Scale(At(a(r_.dLSAME)), r_.vWALL) - lsame, r_.vIIR) + lsame));
    At(a(r_.mRSAME)) = static_cast<std::int16_t>(Saturate(Scale(rin + Scale(At(a(r_.dRSAME)), r_.vWALL) - rsame, r_.vIIR) + rsame));
    // Different side reflection, right to left and left to right.
    const int ldiff = At(a(r_.mLDIFF) - 1);
    const int rdiff = At(a(r_.mRDIFF) - 1);
    At(a(r_.mLDIFF)) = static_cast<std::int16_t>(Saturate(Scale(lin + Scale(At(a(r_.dRDIFF)), r_.vWALL) - ldiff, r_.vIIR) + ldiff));
    At(a(r_.mRDIFF)) = static_cast<std::int16_t>(Saturate(Scale(rin + Scale(At(a(r_.dLDIFF)), r_.vWALL) - rdiff, r_.vIIR) + rdiff));
    // Early echo: the four combs.
    int left = Scale(At(a(r_.mLCOMB1)), r_.vCOMB1) + Scale(At(a(r_.mLCOMB2)), r_.vCOMB2) + Scale(At(a(r_.mLCOMB3)), r_.vCOMB3) + Scale(At(a(r_.mLCOMB4)), r_.vCOMB4);
    int right = Scale(At(a(r_.mRCOMB1)), r_.vCOMB1) + Scale(At(a(r_.mRCOMB2)), r_.vCOMB2) + Scale(At(a(r_.mRCOMB3)), r_.vCOMB3) + Scale(At(a(r_.mRCOMB4)), r_.vCOMB4);
    // Late reverb: the two all-pass filters.
    const auto all_pass = [&](int value, std::uint16_t m, std::uint16_t d, std::uint16_t v) {
        const int back = At(a(m) - a(d));
        value = Saturate(value - Scale(back, v));
        At(a(m)) = static_cast<std::int16_t>(value);
        return Saturate(Scale(value, v) + back);
    };
    left = all_pass(left, r_.mLAPF1, r_.dAPF1, r_.vAPF1);
    right = all_pass(right, r_.mRAPF1, r_.dAPF1, r_.vAPF1);
    left = all_pass(left, r_.mLAPF2, r_.dAPF2, r_.vAPF2);
    right = all_pass(right, r_.mRAPF2, r_.dAPF2, r_.vAPF2);
    out_left = Saturate(left);
    out_right = Saturate(right);
    address_ = (address_ + 1) % size_;
}

void Reverb::Process(std::span<const float> in, std::span<float> out) {
    if (mode_ == ReverbMode::Off) {
        return;
    }
    const std::size_t frames = std::min(in.size(), out.size()) / 2;
    for (std::size_t n = 0; n < frames; n++) {
        for (std::size_t side = 0; side < 2; side++) {
            Push(input_[side], Saturate(static_cast<int>(std::lround(in[n * 2 + side] * 32768.0f))));
        }
        // Every other frame, a step at half the clock from the filtered input; between, nothing new comes out.
        int made[2] = {0, 0};
        if (odd_) {
            Step(Filter(input_[0]), Filter(input_[1]), made[0], made[1]);
        }
        odd_ = !odd_;
        for (std::size_t side = 0; side < 2; side++) {
            Push(output_[side], made[side]);
            // Every other sample of the doubled stream is new, so it's filtered back to the full clock at twice the taps' share.
            const int value = Saturate(Filter(output_[side]) * 2);
            out[n * 2 + side] += static_cast<float>(Scale(value, static_cast<std::uint16_t>(volume_))) / 32768.0f;
        }
    }
}

} // namespace noktus::audio::spu
