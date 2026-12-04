#pragma once

/**
 * @file
 * A model's mesh as the game's logic reads it (Chronicle roadmap/ROUTE_C_M4.md, C3): its positions, normals, texture coordinates and
 * colours by the MDT's own numbering, its material records and its strips. Kept models hold it where they held a copy of their MDT, and
 * every reader that took the MDT's offsets (motions, skinning, the remake, morphs, shadows, cloth, the Georama grid, the skies) takes it
 * instead. It is made from the converted records (data/mesh_records.hpp), or from the MDT where route C is off or the data has none.
 *
 * Plain data, placed in one block (the arena keeps it, which runs no destructors).
 */

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "mdt.hpp"

namespace dc::data::mesh_records {
struct Records;
}

namespace dc::game {

struct ModelData {
    int vertex_num;   /**< As the MDT's header: positions, */
    int normal_num;   /**< normals, */
    int colour_count; /**< colours, */
    int uv_num;       /**< texture coordinates, */
    int material_num; /**< materials. */

    sceVu0FVECTOR *vertex;      /**< As far as any strip reads them: never fewer than the header's count. */
    int            vertex_held;
    sceVu0FVECTOR *normal;
    int            normal_held;
    sceVu0FVECTOR *uv;          /**< The positions, where the MDT indexes them in their place. */
    int            uv_held;
    sceVu0FVECTOR *colour;      /**< None where the MDT has none. */
    int            colour_held;
    MDT_MATERIAL  *materials;   /**< material_num of them. */
    u_int         *strips;      /**< Each: kind, corners, material (or -1), then the corners' words; a shadow model's shapes (MDT_SSHAPE). */
    int            strip_count;
    int            strip_words; /**< All the strips' words. */
    int            corner_words; /**< A corner's: position, normal, texture coordinate, and colour where there are colours. */
    char           mesh_key[48]; /**< The MDT's key, by which model_meshes finds its glTF mesh; empty where none. */
};

/** Where a model's data comes from: each part as words, laid out as ModelData lays them out. */
struct ModelSource {
    int                             counts[5]; /**< vertex_num, normal_num, colour_count, uv_num, material_num */
    std::span<const std::uint32_t>  vertex;    /**< Four words an entry. */
    std::span<const std::uint32_t>  normal;
    std::span<const std::uint32_t>  uv;        /**< Empty and !has_uvs where the positions stand in. */
    std::span<const std::uint32_t>  colour;
    std::span<const std::uint32_t>  materials; /**< 24 words each. */
    std::span<const std::uint32_t>  strips;
    int                             strip_count;
    bool                            has_uvs;
    bool                            has_colours;
    std::string                     key;
};

/** An MDT's parts, as the game reads them (the strips from the mesh section's fifth word, each stream as far as a strip reads it); none
 * where the strips run past the MDT's size. */
std::optional<ModelSource> ModelSourceOfMDT(const u_int *mdt);

/** Converted records' parts. */
ModelSource ModelSourceOfRecords(const data::mesh_records::Records &records);

/** The bytes ModelData and its parts take, a multiple of 16. */
std::size_t ModelDataBytes(const ModelSource &source);

/** ModelData placed in `memory` (ModelDataBytes of it, 16-byte aligned), its parts copied in. */
ModelData *PlaceModelData(void *memory, const ModelSource &source);

/** Where two models' data differ (DC_ROUTE_C_CHECK): the first part that does, or nothing. */
std::string ModelDataDiffers(const ModelData &a, const ModelData &b);

/** A collision mesh as the game's queries read it (C4): its positions, its triangles' records and its attribute records. */
struct CollisionData {
    int            vertex_num;
    sceVu0FVECTOR *vertex;
    int            poly_num;
    MDT_CPOLY     *polys;
    int            info_held;
    u_long128     *info;     /**< None where the MDT has no attribute table. */
};

struct CollisionSource {
    int                            vertex_num;
    std::span<const std::uint32_t> vertex;   /**< Four words each. */
    std::span<const std::uint32_t> polys;    /**< Five words each. */
    std::span<const std::uint32_t> info;     /**< Four words each. */
    bool                           has_info;
};

/** A collision MDT's parts, as CreateCollisionMDT reads them; none where they run past its size. A triangle naming a position the mesh
 * doesn't hold is left out where the data is placed, the rest kept. */
std::optional<CollisionSource> CollisionSourceOfMDT(const u_int *mdt);

/** Converted records' parts. */
CollisionSource CollisionSourceOfRecords(const data::mesh_records::Records &records);

std::size_t CollisionDataBytes(const CollisionSource &source);
CollisionData *PlaceCollisionData(void *memory, const CollisionSource &source);
std::string CollisionDataDiffers(const CollisionData &a, const CollisionData &b);

} // namespace dc::game
