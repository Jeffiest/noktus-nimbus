#include "ktx2.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <string_view>

#include <zstd.h>

namespace noktus::convert {

namespace {

constexpr std::array<unsigned char, 12> kIdentifier = {0xAB, 'K', 'T', 'X', ' ', '2', '0', 0xBB, '\r', '\n', 0x1A, '\n'};
constexpr std::uint32_t                 kSrgbRgba8 = 43;  // VK_FORMAT_R8G8B8A8_SRGB
constexpr std::uint32_t                 kRgba8 = 37;      // VK_FORMAT_R8G8B8A8_UNORM, the same bytes
constexpr std::uint32_t                 kLargestSide = 16384;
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

struct FreeUnpacker {
    void operator()(ZSTD_DCtx *context) const { ZSTD_freeDCtx(context); }
};

// A BC4 block's sixteen values: its two ends and the steps between them, three bits a texel.
std::array<int, 16> Bc4Values(const unsigned char *block) {
    std::array<int, 8> steps = {block[0], block[1]};
    if (steps[0] > steps[1]) {
        for (int i = 1; i < 7; i++) {
            steps[i + 1] = ((7 - i) * steps[0] + i * steps[1] + 3) / 7;
        }
    } else {
        for (int i = 1; i < 5; i++) {
            steps[i + 1] = ((5 - i) * steps[0] + i * steps[1] + 2) / 5;
        }
        steps[6] = 0;
        steps[7] = 255;
    }
    std::uint64_t picks = 0;
    for (int i = 0; i < 6; i++) {
        picks |= std::uint64_t(block[2 + i]) << (8 * i);
    }
    std::array<int, 16> out{};
    for (int i = 0; i < 16; i++) {
        out[i] = steps[(picks >> (3 * i)) & 7];
    }
    return out;
}

// Blocks as RGBA, as a modder opens them: BC4 grey; BC5 a normal map, its blue worked out from red and green as the game does.
Bytes UnpackBlocks(std::uint32_t width, std::uint32_t height, std::span<const unsigned char> blocks, bool bc5) {
    Bytes               rgba(std::size_t(width) * height * 4);
    const std::uint32_t across = (width + 3) / 4;
    const std::size_t   block_bytes = bc5 ? 16 : 8;
    for (std::uint32_t by = 0; by < (height + 3) / 4; by++) {
        for (std::uint32_t bx = 0; bx < across; bx++) {
            const unsigned char      *block = blocks.data() + (std::size_t(by) * across + bx) * block_bytes;
            const std::array<int, 16> red = Bc4Values(block);
            const std::array<int, 16> green = bc5 ? Bc4Values(block + 8) : red;
            for (std::uint32_t i = 0; i < 16; i++) {
                const std::uint32_t x = bx * 4 + i % 4;
                const std::uint32_t y = by * 4 + i / 4;
                if (x >= width || y >= height) {
                    continue;
                }
                unsigned char *texel = &rgba[(std::size_t(y) * width + x) * 4];
                if (bc5) {
                    const float nx = red[i] / 127.5f - 1.0f;
                    const float ny = green[i] / 127.5f - 1.0f;
                    const float nz = std::sqrt(std::max(1.0f - nx * nx - ny * ny, 0.0f));
                    texel[0] = static_cast<unsigned char>(red[i]);
                    texel[1] = static_cast<unsigned char>(green[i]);
                    texel[2] = static_cast<unsigned char>(std::lround((nz + 1.0f) * 127.5f));
                } else {
                    texel[0] = texel[1] = texel[2] = static_cast<unsigned char>(red[i]);
                }
                texel[3] = 255;
            }
        }
    }
    return rgba;
}

std::uint64_t Long(std::span<const unsigned char> bytes, std::size_t at) {
    return Word(bytes, at) | std::uint64_t(Word(bytes, at + 4)) << 32;
}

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

Bytes Ktx2Blocks(std::uint32_t width, std::uint32_t height, std::span<const unsigned char> blocks, bool bc5, int zstd_level) {
    const std::size_t block_bytes = bc5 ? 16 : 8;
    const std::size_t expected = std::size_t((width + 3) / 4) * ((height + 3) / 4) * block_bytes;
    if (width == 0 || height == 0 || blocks.size() != expected) {
        Fail("a compressed KTX2 of {} by {} can't hold {} bytes of blocks", width, height, blocks.size());
    }
    thread_local std::unique_ptr<ZSTD_CCtx, FreeContext> context(ZSTD_createCCtx());
    if (context == nullptr) {
        Fail("zstd couldn't make a context to pack pictures with: out of memory");
    }
    Bytes             packed(ZSTD_compressBound(blocks.size()));
    const std::size_t packed_size = ZSTD_compressCCtx(context.get(), packed.data(), packed.size(), blocks.data(), blocks.size(), zstd_level);
    if (ZSTD_isError(packed_size) != 0) {
        Fail("zstd couldn't pack a picture: {}", ZSTD_getErrorName(packed_size));
    }
    // The format's descriptor: one basic block of BC4 or BC5 (colour models 131, 132), BT.709, linear, a four by four block of 8 or 16 bytes,
    // and a sample for each channel: red, then green at bit 64.
    const std::uint32_t samples = bc5 ? 2 : 1;
    const std::uint32_t descriptor_bytes = 4 + 24 + 16 * samples;
    constexpr std::size_t descriptor_at = 48 + 32 + 24;
    const std::size_t   keys_at = descriptor_at + descriptor_bytes;
    constexpr std::string_view kKey = "KTXwriter";
    const std::size_t          pair = kKey.size() + 1 + kWriter.size() + 1;
    const std::size_t          keys = 4 + pair + (4 - pair % 4) % 4;
    const std::size_t          level_at = keys_at + keys;

    Bytes out(kIdentifier.begin(), kIdentifier.end());
    out.reserve(level_at + packed_size);
    Put32(out, bc5 ? 141 : 139); // VK_FORMAT_BC5_UNORM_BLOCK, VK_FORMAT_BC4_UNORM_BLOCK
    Put32(out, 1);
    Put32(out, width);
    Put32(out, height);
    Put32(out, 0);
    Put32(out, 0);
    Put32(out, 1);
    Put32(out, 1);
    Put32(out, kZstandard);
    Put32(out, static_cast<std::uint32_t>(descriptor_at));
    Put32(out, descriptor_bytes);
    Put32(out, static_cast<std::uint32_t>(keys_at));
    Put32(out, static_cast<std::uint32_t>(keys));
    Put64(out, 0);
    Put64(out, 0);
    Put64(out, level_at);
    Put64(out, packed_size);
    Put64(out, blocks.size());
    Put32(out, descriptor_bytes);
    Put32(out, 0);
    Put32(out, 2 | (descriptor_bytes - 4) << 16);
    Put32(out, (bc5 ? 132u : 131u) | 1u << 8 | 1u << 16); // BC5 or BC4, BT.709, linear, straight alpha
    Put32(out, 3 | 3 << 8);                                  // a block of four by four texels
    Put32(out, static_cast<std::uint32_t>(block_bytes));    // its bytes in the first plane
    Put32(out, 0);
    for (std::uint32_t i = 0; i < samples; i++) {
        Put32(out, (i * 64) | 63 << 16 | i << 24); // where its bits start, 64 of them, and which channel
        Put32(out, 0);
        Put32(out, 0);
        Put32(out, 0xFFFFFFFF);
    }
    Put32(out, static_cast<std::uint32_t>(pair));
    out.insert(out.end(), kKey.begin(), kKey.end());
    out.push_back(0);
    out.insert(out.end(), kWriter.begin(), kWriter.end());
    out.push_back(0);
    out.resize(level_at, 0);
    out.insert(out.end(), packed.begin(), packed.begin() + static_cast<std::ptrdiff_t>(packed_size));
    return out;
}

Rgba8 ReadKtx2(std::span<const unsigned char> file) {
    constexpr std::size_t kLevelAt = 80; // the identifier, header and index, then the first level's entry
    if (file.size() < kLevelAt + 24 || !std::equal(kIdentifier.begin(), kIdentifier.end(), file.begin())) {
        Fail("not a KTX2 file");
    }
    const std::uint32_t format = Word(file, 12);
    const std::uint32_t scheme = Word(file, 44);
    Rgba8               picture;
    picture.width = Word(file, 20);
    picture.height = Word(file, 24);
    const bool bc4 = format == 139; // VK_FORMAT_BC4_UNORM_BLOCK
    const bool bc5 = format == 141; // VK_FORMAT_BC5_UNORM_BLOCK
    if ((format != kSrgbRgba8 && format != kRgba8 && !bc4 && !bc5) || Word(file, 16) != 1) {
        Fail("a KTX2 of format {}, where only RGBA8, BC4 and BC5 are read", format);
    }
    // One 2D picture: no depth, no array or one layer, one face, one level (0 asks a reader to make them, which is one here too).
    if (Word(file, 28) != 0 || Word(file, 32) > 1 || Word(file, 36) != 1 || Word(file, 40) > 1) {
        Fail("a KTX2 of more than one picture");
    }
    if (picture.width == 0 || picture.height == 0 || picture.width > kLargestSide || picture.height > kLargestSide) {
        Fail("a KTX2 of {} by {} texels", picture.width, picture.height);
    }
    // Its level's bytes: four a texel, or 8 (BC4) or 16 (BC5) a block of four by four.
    const std::uint64_t texels = bc4 || bc5 ? std::uint64_t((picture.width + 3) / 4) * ((picture.height + 3) / 4) * (bc5 ? 16 : 8)
                                            : std::uint64_t(picture.width) * picture.height * 4;
    const std::uint64_t at = Long(file, kLevelAt);
    const std::uint64_t length = Long(file, kLevelAt + 8);
    const std::uint64_t unpacked = Long(file, kLevelAt + 16);
    if (at > file.size() || length > file.size() - at) {
        Fail("a KTX2 whose level lies outside it");
    }
    if (unpacked != texels) {
        Fail("a KTX2 of {} by {} texels whose level holds {} bytes", picture.width, picture.height, unpacked);
    }
    const std::span<const unsigned char> level = file.subspan(static_cast<std::size_t>(at), static_cast<std::size_t>(length));
    // Each check before the picture's memory is taken: a header alone can claim a gigabyte.
    if (scheme == 0) {
        if (length != texels) {
            Fail("a KTX2 whose stored level is {} bytes, not {}", length, texels);
        }
        picture.rgba.assign(level.begin(), level.end());
    } else if (scheme == kZstandard) {
        thread_local std::unique_ptr<ZSTD_DCtx, FreeUnpacker> context(ZSTD_createDCtx());
        if (context == nullptr) {
            Fail("zstd couldn't make a context to unpack pictures with: out of memory");
        }
        // The frame says its size, as Ktx2 writes it; one that doesn't, or claims another, is refused before anything's unpacked.
        const unsigned long long claimed = ZSTD_getFrameContentSize(level.data(), level.size());
        if (claimed == ZSTD_CONTENTSIZE_ERROR || claimed == ZSTD_CONTENTSIZE_UNKNOWN || claimed != texels) {
            Fail("a KTX2 whose packed level doesn't say it's the picture's size");
        }
        // Unpacked in steps, the picture's memory growing with what comes out: the frame's size is only a claim. One byte more than the
        // picture is room for, so that a level unpacking to more is caught.
        const std::size_t room = static_cast<std::size_t>(texels) + 1;
        ZSTD_DCtx_reset(context.get(), ZSTD_reset_session_only);
        ZSTD_inBuffer in{level.data(), level.size(), 0};
        std::size_t   made = 0;
        for (;;) {
            if (made == picture.rgba.size()) {
                if (made == room) {
                    Fail("a KTX2 whose level unpacks to more than {} bytes", texels);
                }
                picture.rgba.resize(std::min(room, std::max<std::size_t>(made * 2, std::size_t{1} << 20)));
            }
            ZSTD_outBuffer   out{picture.rgba.data(), picture.rgba.size(), made};
            const std::size_t left = ZSTD_decompressStream(context.get(), &out, &in);
            if (ZSTD_isError(left) != 0) {
                Fail("a KTX2 whose level won't unpack: {}", ZSTD_getErrorName(left));
            }
            made = out.pos;
            if (left == 0) {
                break;
            }
            if (in.pos == in.size && out.pos < out.size) {
                Fail("a KTX2 whose level is cut short");
            }
        }
        if (made != texels || in.pos != in.size) {
            Fail("a KTX2 whose level unpacks to {} bytes, not {}", made, texels);
        }
        picture.rgba.resize(made);
    } else {
        Fail("a KTX2 packed with scheme {}, where only Zstandard is read", scheme);
    }
    if (bc4 || bc5) {
        picture.rgba = UnpackBlocks(picture.width, picture.height, picture.rgba, bc5);
    }
    return picture;
}

} // namespace noktus::convert
