#pragma once

// export-model: the models as a modder opens them in Blender, out of the data the converter made (docs/MODEL_FRAMEWORK.md, "Exported for
// modders"). A bundle holds every model of a character pack or a file together (a body and its shadow, a scene's parts), their textures
// beside them as the game's KTX2; this writes each model as a .glb of its own, its nodes, meshes, skins, clips and materials alone, its
// pictures in it as PNG, and beside it a small document of what the game knows of it that glTF can't say.

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "raw.hpp"

namespace noktus::convert {

struct ModelExportSummary {
    std::size_t bundles = 0;  /**< glTF bundles read. */
    std::size_t models = 0;   /**< .glb written. */
    std::size_t pictures = 0; /**< Pictures put in them as PNG, counted once a model. */
    std::size_t missing = 0;  /**< Pictures a material names that the data hasn't: the material left untextured. */
};

/**
 * The game's name for the texture a bundle's picture of this name is (`extras.game_texture` in an exported model, by which a pack model
 * binds the game's texture, its animation and any texture pack over it); none for a frame of an animation or a palette variant.
 */
std::optional<std::string> GameTexture(std::string_view image);

/**
 * Where export-model writes each scene of a bundle (`<bundle>.gltf` and its scenes' names, in order), without ".glb": the bundle's stem for
 * its only scene, else a file in a folder of its stem named after the scene. A pack's model for a scene lies at that path.
 */
std::vector<std::string> ExportPaths(std::string_view bundle, const std::vector<std::string> &scenes);

/**
 * Writes the models of `data`, a data folder or its data.zip, into `out`, which mustn't exist yet: built in `out`.part, then moved there
 * once whole. Each bundle's scene becomes `<bundle>.glb` when it's the bundle's only one, `<bundle>/<scene>.glb` otherwise, with
 * `<same>.json` beside it. On `threads` threads (0: the machine's, up to 8); progress through Report::progress, by the bundles' bytes, where
 * false stops it. A Failure says what went wrong, and leaves nothing behind.
 */
ModelExportSummary ExportModels(const std::filesystem::path &data, const std::filesystem::path &out, const Report &report, unsigned threads = 0);

} // namespace noktus::convert
