#pragma once

// PNG, for the files a modder works from (export_png.hpp): the game reads PNG in a datapack as it reads its own KTX2.

#include <cstdint>
#include <span>

#include "bytes.hpp"

namespace noktus::convert {

/** A PNG of `width` by `height` RGBA8 texels, rows top first, which decodes to those very texels. */
Bytes Png(std::uint32_t width, std::uint32_t height, std::span<const unsigned char> rgba);

} // namespace noktus::convert
