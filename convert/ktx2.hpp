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

} // namespace noktus::convert
