#pragma once

// The model stage: every model in the raw files published as glTF for the game, beside the originals, which the game rebuilds from it.
//
// A bundle is `<name>.gltf`, its buffers in `<name>.gltf.bin`, and a sidecar `<name>.game.json` holding what glTF has no place for: the
// game's own header and material words, the stream values glTF changes, motion keys a clip can't give back, a character's configurations
// with their actions named in English. A character pack (.chr) makes one bundle of all its models, motions, weights and bind poses; any
// other model, and every scene found inside another file, one of its own. A motion of no character of its own is published into the
// characters whose skeleton it drives, as the game's scripts load them.
//
// models.json at the data's root indexes every source a bundle rebuilds: its bundle, what it became there, and the CRC-32 and size of the
// disc's bytes, which the game checks before splicing a rebuilt source in (Chronicle's data/model_gltf.cpp).
//
// The bundles are those Chronicle's dcdata has published since Kazarov's model converter, for Dark Cloud; the stage only reads Dark Cloud's
// data. The texture stage must have run: materials name its pictures.

#include <cstddef>
#include <filesystem>

#include "raw.hpp"

namespace noktus::convert {

/**
 * Publishes the models in the raw files in `data` into `data`, on `threads` threads (0: the machine's, up to 16). `motion_names`, if given,
 * is a table of the game's motion names in English (a JSON object) to name the clips by in place of the built-in one, Kazarov's. Reports progress through Report::progress, where
 * false stops it. Returns how many files it published (glTF, buffers and sidecars); a Failure says what went wrong.
 */
std::size_t PublishModels(const std::filesystem::path &data, const Report &report, unsigned threads = 0,
                          const std::filesystem::path &motion_names = {});

} // namespace noktus::convert
