#pragma once

/**
 * @file
 * Route C's scenes (Chronicle roadmap/ROUTE_C_M4.md, C2): a model's frames as its converted document holds them, for LoadMDSFile to build
 * the game's frames from instead of the disc's scene file. A scene is found by the loaded bytes' name (model_index); data converted before
 * the documents kept frames' names and bounds has none, and the game reads the disc's file as before.
 */

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace dc::data::model_scenes {

/** One of a scene's frames: its name as its record holds it (codes after "__" included), its parent, its matrix as the record lays it out,
 * and its mesh's box, where it has a mesh. */
struct Frame {
    std::string                                              name;
    int                                                      parent = -1;
    std::array<float, 16>                                    matrix{};
    std::optional<std::array<std::array<float, 3>, 2>>       bounds; /**< min, then max */
    std::optional<std::uint32_t>                             mesh;   /**< Which of the scene's meshes is its MDT. */
};

/** Where a mesh's records (C3: the arrays the game reads by the MDT's own numbering) lie in its bundle: buffer views of the glTF. */
struct RecordViews {
    std::array<std::uint32_t, 5>                counts{}; /**< As the MDT's header says: vertices, normals, colours, texture coordinates, materials. */
    std::optional<std::uint32_t>                positions;
    std::optional<std::uint32_t>                normals;
    std::optional<std::uint32_t>                uvs;      /**< None where the MDT indexes its positions in their place. */
    std::optional<std::uint32_t>                colours;  /**< None where it has none. */
    std::optional<std::uint32_t>                materials;
    std::optional<std::uint32_t>                strips;
    std::uint32_t                               strip_count = 0;
    std::string                                 key;      /**< The MDT's bytes' key, by which model_meshes.json finds its glTF mesh. */
    /** A collision mesh's (C4) instead of the rest: its triangles' records, its attribute records (none where it has no table). */
    bool                                        collision = false;
    std::optional<std::uint32_t>                polygons;
    std::optional<std::uint32_t>                info;
    std::uint32_t                               vertex_count = 0;
    std::uint32_t                               polygon_count = 0;
};

struct Scene {
    std::string                               alias;
    std::string                               bundle; /**< The glTF its records' views are of. */
    std::vector<Frame>                        frames;
    std::vector<std::optional<RecordViews>>   meshes; /**< By the frames' `mesh`; none where the data kept no records. */
    std::vector<std::optional<RecordViews>>   collision_meshes; /**< A drawn mesh's as a collision loader reads it, where it reads so too. */
};

/** Whether the game builds frames from documents where it can: unless DC_ROUTE_C=0. */
bool On();

/** The scene the loaded scene file at `mds` was converted into, if the data's documents hold its frames whole and as a scene file could:
 * names shorter than 32 bytes, each parent a frame before (or none, negative). */
std::shared_ptr<const Scene> Find(const void *mds);

/** The same by a source's name, as models.json has it. */
std::shared_ptr<const Scene> FindByName(std::string_view alias);

/** Forgets what was read, for a test that changes the data. */
void Reset();

} // namespace dc::data::model_scenes
