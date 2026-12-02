#pragma once

// KTX2, Khronos's container for GPU textures, as the game reads its baked pictures: one level of RGBA8 in sRGB (VkFormat 43), packed with
// Zstandard at level 19, which loses nothing and costs the game a sixth of what decoding a PNG did. Laid out as Chronicle's dcdata has always
// written them, so that with the same zstd (1.5.7) the bytes match but for the writer's name.

#include <cstdint>
#include <span>

#include "bytes.hpp"

namespace noktus::convert {

/** A KTX2 file of `width` by `height` RGBA8 texels in sRGB, rows top first. */
Bytes Ktx2(std::uint32_t width, std::uint32_t height, std::span<const unsigned char> rgba);

/**
 * A KTX2 file of one level of `width` by `height` texels compressed in blocks of four by four (rows of blocks top first, linear):
 * BC4 (one channel, 8 bytes a block) or BC5 (two, 16). Packed with Zstandard at `zstd_level`.
 */
Bytes Ktx2Blocks(std::uint32_t width, std::uint32_t height, std::span<const unsigned char> blocks, bool bc5, int zstd_level);

/** A picture of RGBA8 texels, rows top first. */
struct Rgba8 {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    Bytes         rgba;
};

/**
 * A KTX2 file as Ktx2 or Ktx2Blocks writes it, unpacked: one level of RGBA8 (sRGB or not), packed with Zstandard or stored; BC4 as grey, BC5
 * as a normal map, its blue worked out from red and green. A Failure says why where it
 * isn't one, or where it claims a picture larger than 16384 texels a side.
 */
Rgba8 ReadKtx2(std::span<const unsigned char> file);

} // namespace noktus::convert
