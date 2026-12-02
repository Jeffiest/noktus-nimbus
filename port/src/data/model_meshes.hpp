#pragma once

/**
 * @file
 * The models' meshes as their glTF has them (docs/MODEL_FRAMEWORK.md, "Drawn as the game draws"), for the game to draw in place of
 * building them from the disc's MDTs: each MDT is found by its bytes in model_meshes.json, then its mesh read from its bundle, the bundle's
 * glTF parsed once (its animations left out) and only the mesh's own bytes read from the buffer. DC_GLTF_MODELS=0 builds them from the
 * MDTs, as before, for comparing.
 */

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace dc::data::model_meshes {

/** One primitive: consecutive strips of one material, as the game draws them. */
struct Run {
    std::optional<std::uint32_t> material;         /**< Which of the MDT's materials the game gives it, if any. */
    std::uint32_t                first_vertex = 0; /**< Its vertices, which no other run shares. */
    std::uint32_t                vertex_count = 0;
    std::vector<std::uint32_t>   indices;          /**< Its triangles, as the mesh's vertices. */
};

/** A drawn MDT as its glTF has it, its vertices in the MDT's own space. */
struct Mesh {
    std::vector<std::array<float, 3>>         positions;
    std::vector<std::array<float, 3>>         normals;  /**< Of unit length. */
    std::vector<std::array<float, 2>>         uvs;      /**< As the MDT has them, before the game scales them to its texture. */
    std::vector<std::array<float, 4>>         colours;  /**< Empty where the MDT has none. */
    std::vector<std::array<std::uint16_t, 4>> sources;  /**< Per vertex: the MDT's position, normal, texture coordinate and colour (0xFFFF none). */
    std::vector<Run>                          runs;
};

/** Whether the game draws its models from their glTF: unless DC_GLTF_MODELS=0. */
bool On();

/** Whether each model drawn from its MDT instead is said, with a running count (DC_GLTF_MODELS_CHECK=1). */
bool Checking();

/**
 * The mesh made from the MDT at `mdt` (its size word at 8 saying how far it runs), read from its glTF; null when the data has none for
 * these bytes, or its glTF can't be read.
 */
std::shared_ptr<const Mesh> Find(const void *mdt);

/** Forgets the index and every bundle read, for when the data changes. */
void Reset();

} // namespace dc::data::model_meshes
