#pragma once

// A model's motions as glTF clips.
//
// The game poses a frame by scaling after rotating, from keys it interpolates its own way; glTF rotates after scaling, linearly. A frame
// whose keys say the same either way keeps them (plain). One that differs only where glTF can't follow is baked again at every frame
// (rebaked); one whose pose shears keeps its scale and rotation on separate nodes (a helper, "<name>.rotation"). Vertex channels become
// morph targets, one for each moved vertex and axis.

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "gltf_builder.hpp"
#include "model_math.hpp"

namespace noktus::convert {

/** Morph targets for the vertices a model's motions move. */
void PrepareMorphs(GltfBuilder &gltf, const nlohmann::json &meshes, std::span<const MotionChannel> channels);
/** Decides for every frame the motions animate whether it's plain, rebaked, or needs a helper, and adds the helpers. */
void PrepareTransformNodes(GltfBuilder &gltf, const std::vector<std::span<const MotionChannel>> &motions);
/** One action's clip, key times from its start; none if it moves nothing. */
std::optional<std::size_t> AnimationClip(GltfBuilder &gltf, const std::string &name, std::span<const MotionChannel> channels, std::uint64_t start,
                                         std::uint64_t end, std::size_t node_offset, bool morphs);
/** Whether every transform and vertex channel drives one of a model's `frames`. */
bool CompatibleMotion(std::span<const MotionChannel> channels, std::size_t frames);

} // namespace noktus::convert
