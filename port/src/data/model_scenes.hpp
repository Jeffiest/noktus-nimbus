#pragma once

/**
 * @file
 * Route C's scenes (Chronicle roadmap/ROUTE_C_M4.md, C2): a model's frames as its converted document holds them, for LoadMDSFile to build
 * the game's frames from instead of the disc's scene file. A scene is found by the loaded bytes' name (model_index); data converted before
 * the documents kept frames' names and bounds has none, and the game reads the disc's file as before.
 */

#include <array>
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
};

struct Scene {
    std::string        alias;
    std::vector<Frame> frames;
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
