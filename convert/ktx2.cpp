#include "ktx2.hpp"

#include <array>
#include <memory>
#include <string_view>

#include <zstd.h>

namespace noktus::convert {

namespace {

constexpr std::array<unsigned char, 12> kIdentifier = {0xAB, 'K', 'T', 'X', ' ', '2', '0', 0xBB, '\r', '\n', 0x1A, '\n'};
constexpr std::uint32_t                 kSrgbRgba8 = 43;  // VK_FORMAT_R8G8B8A8_SRGB
constexpr std::uint32_t                 kZstandard = 2;   // the supercompression scheme
constexpr int                           kLevel = 19;      // slow to write once, as quick to read as any other
constexpr std::string_view              kWriter = "noktus-convert";

// Where things lie: the identifier and header (48 bytes), the index (32), one level's entry (24), then the format's descriptor, the
// key/value data and the level itself.
constexpr std::size_t kDescriptorAt = 48 + 32 + 24;
constexpr std::uint32_t kDescriptorBytes = 92;
constexpr std::size_t kKeysAt = kDescriptorAt + kDescriptorBytes;

void Put32(Bytes &out, std::uint32_t value) {
    for (int i = 0; i < 4; i++) {
        out.push_back(static_cast<unsigned char>(value >> (8 * i)));
    }
}

void Put64(Bytes &out, std::uint64_t value) {
    Put32(out, static_cast<std::uint32_t>(value));
    Put32(out, static_cast<std::uint32_t>(value >> 32));
}

// The Khronos Data Format descriptor of R8G8B8A8_SRGB: one basic block, colour model RGBSDA, BT.709 primaries, the sRGB transfer, a texel
// of four bytes, then each channel's sample, alpha marked linear as sRGB formats keep it.
void PutDescriptor(Bytes &out) {
    constexpr std::uint32_t kBlockBytes = kDescriptorBytes - 4; // past the descriptor's own total
    Put32(out, kDescriptorBytes);
    Put32(out, 0);                     // Khronos's, the basic descriptor
    Put32(out, 2 | kBlockBytes << 16); // version 1.3, and the block's size
    Put32(out, 1 | 1 << 8 | 2 << 16);  // RGBSDA, BT.709, sRGB, straight alpha
    Put32(out, 0);                     // a block of one texel
    Put32(out, 4);                     // four bytes in the first plane
    Put32(out, 0);
    constexpr std::array<std::uint32_t, 4> kChannels = {0, 1, 2, 15 | 0x10}; // red, green, blue, then alpha, linear
    for (std::uint32_t i = 0; i < kChannels.size(); i++) {
        Put32(out, (i * 8) | 7 << 16 | kChannels[i] << 24); // where its bits start, eight of them, and which channel
        Put32(out, 0);
        Put32(out, 0);   // the lowest value
        Put32(out, 255); // and the highest
    }
}

struct FreeContext {
    void operator()(ZSTD_CCtx *context) const { ZSTD_freeCCtx(context); }
};

} // namespace

Bytes Ktx2(std::uint32_t width, std::uint32_t height, std::span<const unsigned char> rgba) {
    const std::size_t texels = std::size_t(width) * height * 4;
    if (width == 0 || height == 0 || rgba.size() != texels) {
        Fail("a KTX2 of {} by {} can't hold {} bytes of texels", width, height, rgba.size());
    }
    // One context a thread, kept: making one for each picture costs more than packing a small one.
    thread_local std::unique_ptr<ZSTD_CCtx, FreeContext> context(ZSTD_createCCtx());
    if (context == nullptr) {
        Fail("zstd couldn't make a context to pack pictures with: out of memory");
    }
    Bytes                                                 packed(ZSTD_compressBound(texels));
    const std::size_t packed_size = ZSTD_compressCCtx(context.get(), packed.data(), packed.size(), rgba.data(), rgba.size(), kLevel);
    if (ZSTD_isError(packed_size) != 0) {
        Fail("zstd couldn't pack a picture: {}", ZSTD_getErrorName(packed_size));
    }

    // One key: KTXwriter, naming what wrote the file, its length first and padded to four bytes.
    constexpr std::string_view kKey = "KTXwriter";
    const std::size_t          pair = kKey.size() + 1 + kWriter.size() + 1;
    const std::size_t          keys = 4 + pair + (4 - pair % 4) % 4;
    const std::size_t          level_at = kKeysAt + keys; // a supercompressed level needs no alignment

    Bytes out(kIdentifier.begin(), kIdentifier.end());
    out.reserve(level_at + packed_size);
    Put32(out, kSrgbRgba8);
    Put32(out, 1); // the size of its type, a byte
    Put32(out, width);
    Put32(out, height);
    Put32(out, 0); // depth: a 2D picture
    Put32(out, 0); // layers: not an array
    Put32(out, 1); // faces
    Put32(out, 1); // levels
    Put32(out, kZstandard);
    Put32(out, static_cast<std::uint32_t>(kDescriptorAt));
    Put32(out, static_cast<std::uint32_t>(kDescriptorBytes));
    Put32(out, static_cast<std::uint32_t>(kKeysAt));
    Put32(out, static_cast<std::uint32_t>(keys));
    Put64(out, 0); // no global data for the supercompression
    Put64(out, 0);
    Put64(out, level_at);
    Put64(out, packed_size);
    Put64(out, texels);
    PutDescriptor(out);
    Put32(out, static_cast<std::uint32_t>(pair));
    out.insert(out.end(), kKey.begin(), kKey.end());
    out.push_back(0);
    out.insert(out.end(), kWriter.begin(), kWriter.end());
    out.push_back(0);
    out.resize(level_at, 0);
    out.insert(out.end(), packed.begin(), packed.begin() + static_cast<std::ptrdiff_t>(packed_size));
    return out;
}

} // namespace noktus::convert
