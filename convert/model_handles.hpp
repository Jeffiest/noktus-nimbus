#pragma once

// Route C, C8.2 (docs/MODEL_FRAMEWORK.md): once the model stage has converted the disc's model files, the setup replaces each whole one, a
// file or a pack's member (a scene, motion, weights or bind pose), with a handle naming it as models.json does. The game finds the converted
// documents by that name and never reads a model format; the containers keep their other members, which the game still reads (textures,
// configurations, cloth, sounds). A model found inside another file ("#offset:N") stays, as its file is read for the rest.
//
// A handle: "NKMODEL" and a zero, its version and its name's length as two words, the name, a zero, and zeros to a multiple of 16 bytes.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "bytes.hpp"
#include "raw.hpp"

namespace noktus::convert {

/** The handle's first bytes. */
inline constexpr unsigned char kModelHandleMagic[8] = {'N', 'K', 'M', 'O', 'D', 'E', 'L', 0};
/** Raised whenever a handle's layout changes. */
inline constexpr std::uint32_t kModelHandleVersion = 1;
/** The longest name a handle holds: models.json's sources are paths of a few parts. */
inline constexpr std::uint32_t kModelHandleLongestName = 1024;

/** The document at the data's root listing the files whose models became handles, as the game's check of data.hd2 reads it. */
inline constexpr const char *kModelHandlesName = "model_handles.json";

/** A handle naming `source`. */
Bytes ModelHandle(std::string_view source);

/**
 * The source a handle names, if `bytes` begin with one. Bytes that don't are read up to their first byte unlike the handle's first; bytes
 * that do, through the name and its end, as its length says (a handle is always whole where the game loads it).
 */
std::optional<std::string_view> ModelHandleName(const void *bytes);

struct ModelHandlesSummary {
    std::size_t   files = 0;     /**< Files changed this time. */
    std::size_t   handles = 0;   /**< Sources a handle now stands for, this time or before. */
    std::uint64_t saved = 0;     /**< Bytes the data is smaller by than the disc's files were, over every file listed. */
};

/**
 * Replaces the whole model files models.json indexes with handles, in place, and lists the files changed in model_handles.json with their
 * sizes, now and on the disc. Run once the model stage is done: it reads the models no more. Again, it changes nothing.
 */
ModelHandlesSummary ReplaceModelsWithHandles(const std::filesystem::path &data, const Report &report);

} // namespace noktus::convert
