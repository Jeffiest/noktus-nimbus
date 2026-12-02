#pragma once

// Ambient occlusion baked per vertex from an animated model's own shape (docs/MODEL_FRAMEWORK.md, "Occlusion from the shape"): a face
// under its hat's brim, folds, armpits, where a sleeve meets a glove. The screen-space occlusion leaves a character out of its own
// occlusion (only the world darkens it), so this is all there is of it. The world isn't baked this way: its long triangles carry a
// corner's darkness across a whole wall (tried and dropped, 2026-12-02).
//
// Every sum is taken in a fixed order in single precision, with fixed ray directions and no trigonometry, so a disc bakes to the same
// bytes on every machine (convert/model_math.hpp).

#include <array>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "gltf_builder.hpp"

namespace noktus::convert {

/** Triangles to cast rays against: positions, and three indices of them a triangle. */
struct Occluders {
    std::vector<std::array<float, 3>> positions;
    std::vector<std::uint32_t>        indices;
};

/**
 * How much of the sky each point sees: 1 open, 0 closed in. 32 rays over the hemisphere about its normal (cosine-weighted), a hit at
 * distance t within `reach` closing (1 - t / reach) squared of a ray's share: what's near counts, a room's far wall barely.
 */
std::vector<float> VertexOcclusion(const Occluders &occluders, std::span<const std::array<float, 3>> points,
                                   std::span<const std::array<float, 3>> normals, float reach);

/** Characters, monsters, townspeople and the shop's: the models whose own shape is baked (Jeffie's measurements, issue 9: their art has
 *  almost none of it painted in, and their triangles are small beside the reach, so per vertex holds it). */
bool AnimatedModel(std::string_view path);

/** How far a model's occlusion rays reach, as a share of its size (its largest side at rest): Toan's about three units (Toan stands 19). */
inline constexpr float kOcclusionShare = 0.15f;

/**
 * Bakes an animated model's occlusion from its own shape into its glTF, scene by scene (a character's shadow model is a scene of its own
 * and stays apart): every drawn primitive (not a collision mesh) placed at rest, a skinned one carried by its joints from its bind, casts
 * rays against them all; vertices at one place are baked once, facing as their normals do together. Each gains `_OCCLUSION` (an unsigned
 * byte a vertex, normalized; 255 open) in a buffer of its own. Returns how many vertices it baked.
 */
std::size_t BakeVertexOcclusion(GltfDocument &gltf, float share = kOcclusionShare);

} // namespace noktus::convert
