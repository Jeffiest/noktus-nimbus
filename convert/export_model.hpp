#pragma once

// export-model: the models as a modder opens them in Blender, out of the data the converter made (docs/MODEL_FRAMEWORK.md, "Exported for
// modders"). A bundle holds every model of a character pack or a file together (a body and its shadow, a scene's parts), their textures
// beside them as the game's KTX2; this writes each model as a .glb of its own, its nodes, meshes, skins, clips and materials alone, its
// pictures in it as PNG, and beside it a small document of what the game knows of it that glTF can't say.

#include <cstddef>
#include <filesystem>

#include "raw.hpp"

namespace noktus::convert {

struct ModelExportSummary {
    std::size_t bundles = 0;  /**< glTF bundles read. */
    std::size_t models = 0;   /**< .glb written. */
    std::size_t pictures = 0; /**< Pictures put in them as PNG, counted once a model. */
    std::size_t missing = 0;  /**< Pictures a material names that the data hasn't: the material left untextured. */
};

/**
 * Writes the models of `data`, a data folder or its data.zip, into `out`, which mustn't exist yet: built in `out`.part, then moved there
 * once whole. Each bundle's scene becomes `<bundle>.glb` when it's the bundle's only one, `<bundle>/<scene>.glb` otherwise, with
 * `<same>.json` beside it. On `threads` threads (0: the machine's, up to 8); progress through Report::progress, by the bundles' bytes, where
 * false stops it. A Failure says what went wrong, and leaves nothing behind.
 */
ModelExportSummary ExportModels(const std::filesystem::path &data, const std::filesystem::path &out, const Report &report, unsigned threads = 0);

} // namespace noktus::convert
