#pragma once

// What the texture stage names, without writing any picture: the model stage binds its materials to these documents, as the data has
// always had them, so the two can't disagree about a name. Kept apart from textures.hpp, which the converter's front ends include without
// the JSON library.

#include <filesystem>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "raw.hpp"

namespace noktus::convert {

/** One texture source's document, as PublishTextures writes it. */
struct TextureDocument {
    std::string    source;   /**< The source's key: its path in the data and inside its containers. */
    std::string    path;     /**< Where the document is published, from the data's root (textures/...). */
    nlohmann::json document; /**< Its levels name their KTX2 files, relative to the document. */
};

/**
 * Every texture source's document in the raw files in `data`, in the order the texture stage plans them, reading only what names need.
 * Reports the reading through Report::progress, its bytes from 0 to its own total; false stops it, which is a Failure.
 */
std::vector<TextureDocument> PlanTextureDocuments(const std::filesystem::path &data, const Report &report, unsigned threads = 0);

} // namespace noktus::convert
