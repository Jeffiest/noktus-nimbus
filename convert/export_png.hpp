#pragma once

// export-png: the files a modder works from, out of the data the converter made (docs/LAUNCHER_PLAN.md, slice 12). The data holds its
// pictures as KTX2, which few programs open; this writes each as a PNG of the very same texels, the texture documents pointing at those,
// beside the models' glTF, whose images then open. A datapack's PNG is read by the game as the KTX2 it stands in for.

#include <cstddef>
#include <filesystem>

#include "raw.hpp"

namespace noktus::convert {

struct ExportSummary {
    std::size_t pictures = 0;  /**< KTX2 written as PNG. */
    std::size_t documents = 0; /**< Texture documents, their levels named as PNG. */
    std::size_t copied = 0;    /**< The models' files and anything else under textures/, as they are. */
};

/**
 * Writes the export of `data`, a data folder or its data.zip, into `out`, which mustn't exist yet: built in `out`.part, then moved there
 * once whole. Every KTX2 under textures/ becomes a PNG of the same name, every texture document names those, and the other files under
 * textures/, the glTF bundles, their sidecars, models.json and motion_records.bin are copied. On `threads` threads (0: the machine's, up to 16); progress through
 * Report::progress, by the bytes read, where false stops it. A Failure says what went wrong, and leaves nothing behind.
 */
ExportSummary ExportPng(const std::filesystem::path &data, const std::filesystem::path &out, const Report &report, unsigned threads = 0);

} // namespace noktus::convert
