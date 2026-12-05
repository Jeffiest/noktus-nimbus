#pragma once

/**
 * @file
 * Route C's records (Chronicle roadmap/ROUTE_C_M4.md, C3): what the game's logic reads of a model's mesh by the MDT's own numbering, as the
 * converter published it beside the glTF (raw words in buffer views the mesh's document entry names): each stream's entries as far as a
 * strip reads them, the material records, the strips. The game builds a model's host data (game/model_data.hpp) from them instead of the
 * disc's MDT.
 */

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "data/model_scenes.hpp"

namespace dc::data::mesh_records {

struct Records {
    std::array<std::uint32_t, 5>              counts{}; /**< As the MDT's header says: vertices, normals, colours, texture coordinates, materials. */
    std::vector<std::array<std::uint32_t, 4>> positions;
    std::vector<std::array<std::uint32_t, 4>> normals;
    std::vector<std::array<std::uint32_t, 4>> uvs;      /**< Empty where the MDT indexes its positions in their place (has_uvs false). */
    std::vector<std::array<std::uint32_t, 4>> colours;  /**< Empty where it has none (has_colours false). */
    std::vector<std::uint32_t>                materials; /**< 24 words a material, as MDT_MATERIAL lays it out. */
    std::vector<std::uint32_t>                strips;    /**< Each strip: its kind, its corners, its material (or ~0), then its corners' words. */
    std::uint32_t                             strip_count = 0;
    bool                                      has_uvs = false;
    bool                                      has_colours = false;
    std::string                               key; /**< As model_meshes finds the glTF mesh: the MDT's bytes' key. */
    /** A collision mesh's (C4): positions (vertex_count of them), its triangles' records and its attribute records (has_info). */
    bool                                      collision = false;
    std::uint32_t                             vertex_count = 0;
    std::vector<std::array<std::uint32_t, 5>> polygons;
    std::vector<std::array<std::uint32_t, 4>> info;
    bool                                      has_info = false;
};

/** The records of `scene`'s mesh `mesh`, read from its bundle's buffer; null where the data has none or they can't be read whole. */
std::shared_ptr<const Records> Read(const model_scenes::Scene &scene, std::uint32_t mesh);

/** The records a collision loader reads of `scene`'s mesh `mesh`: its collision records, beside a drawn mesh's or its own. */
std::shared_ptr<const Records> ReadCollision(const model_scenes::Scene &scene, std::uint32_t mesh);

/** Forgets the bundles' views read, for a test that changes the data. */
void Reset();

} // namespace dc::data::mesh_records
