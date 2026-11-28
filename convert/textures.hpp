#pragma once

// The texture stage: every picture in the raw files baked for the game, as a document for each source and a KTX2 for each picture level,
// under textures/.
//
// A source is a file of pictures, or one found inside another: a pack's member (a .chr's, a .pak's), or a picture bank or TIM2 file at some
// byte of a file that is neither. Its document (schema 3) lists its entries: each picture's levels, the palettes a bank's scripts swap
// into it (its variants), how it animates and wraps, and for an IM3 bank, the groups its pictures load into. The documents and pictures
// are named as the data always has had them (texture_names.hpp), since the game and datapacks name them so.
//
// Two passes over the files: the first reads what they hold and plans every name, the second decodes each picture again and writes it.
// Holding every picture between the two would cost hundreds of megabytes.

#include <cstddef>
#include <filesystem>

#include "raw.hpp"

namespace noktus::convert {

/**
 * Bakes the pictures in the raw files in `data` into `data`/textures/, on `threads` threads (0: all the machine's, up to 64). Reports progress
 * through Report::progress, where false stops it. Returns how many documents it wrote; a Failure says what went wrong.
 */
std::size_t PublishTextures(const std::filesystem::path &data, const Report &report, unsigned threads = 0);

} // namespace noktus::convert
