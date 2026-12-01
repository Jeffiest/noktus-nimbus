#pragma once

// A model's motions as glTF clips.
//
// The game poses a frame by scaling after rotating, from keys it interpolates its own way; glTF rotates after scaling, linearly. A frame
// whose keys say the same either way keeps them (plain). One that differs only where glTF can't follow is baked again at every frame
// (rebaked); one whose pose shears keeps its scale and rotation on separate nodes (a helper, "<name>.rotation"). Vertex channels become
// morph targets, one for each pose their keys give (a frame's vertices at its first channel's keys, as the game moves them), a clip
// blending between the poses around each moment.

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "gltf_builder.hpp"
#include "model_math.hpp"

namespace noktus::convert {

/** A model's own motion, by the name its poses are known by. */
struct MorphMotion {
    std::string                    name;
    std::span<const MotionChannel> channels;
};
/** Morph targets for the poses a model's motions give its meshes' vertices; a clip of one of these motions blends between them. */
void PrepareMorphs(GltfBuilder &gltf, const nlohmann::json &meshes, std::span<const MorphMotion> motions);
/** Decides for every frame the motions animate whether it's plain, rebaked, or needs a helper, and adds the helpers. */
void PrepareTransformNodes(GltfBuilder &gltf, const std::vector<std::span<const MotionChannel>> &motions);
/** One action's clip, key times from its start; none if it moves nothing. */
std::optional<std::size_t> AnimationClip(GltfBuilder &gltf, const std::string &name, std::span<const MotionChannel> channels, std::uint64_t start,
                                         std::uint64_t end, std::size_t node_offset, bool morphs);
/** Whether every transform and vertex channel drives one of a model's `frames`. */
bool CompatibleMotion(std::span<const MotionChannel> channels, std::size_t frames);

} // namespace noktus::convert
