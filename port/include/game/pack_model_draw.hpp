#pragma once

/**
 * @file
 * Models from datapacks, drawn (Chronicle roadmap/PACK_MODELS.md, phase 5): a model whose pack replaces it draws the pack's meshes in its
 * frames' places. A mesh on a node named as a frame with a mesh of its own draws as that frame does, shown and hidden with it; every other
 * mesh draws with the model's first mesh frame, skinned to the frames it names (a rigid one carried wholly by the frame nearest above it).
 * Skins are posed from the frames the game's motions move: each joint the drawing frame's world inverted, times the joint frame's world,
 * Noktus applying the pack's inverse binds. The game's own frames, motions, collision and shadow models stay as they are.
 */

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "data/pack_models.hpp"

namespace dc::render {
struct Draw3DReplacement;
} // namespace dc::render

namespace dc::game {

class CFrameVu1;

namespace pack_model_draw {

/**
 * Gives a model's frames its pack's model to draw in their place, if a pack holds one: `identity` worked out from the MDS before the
 * frames were made, `names` the MDS's own frame names, `blocks` each frame's built blocks (none for a frame without a mesh, or skipped).
 */
void Attach(const data::pack_models::Identity &identity, CFrameVu1 *frames, std::span<const std::string> names,
            std::span<const std::vector<const void *>> blocks);

/**
 * A pack's meshes on a frame something else draws in its place (cloth, M3 part 3), as a frame's visual's block finds them: the pack's
 * drawing of the frame (`drawing`, which keeps the rest alive and draws the meshes given the frame's world matrix), and where they're one
 * mesh of one primitive, unskinned (`lone`), its vertices in the frame's space and its picture. None where the frame has no pack mesh.
 */
struct FrameMesh {
    std::string                                       file;
    std::string                                       frame;
    bool                                              lone = false;
    bool                                              picture = false; /**< Its material has a picture (which may have failed to load). */
    std::span<const std::array<float, 3>>             positions;
    std::span<const std::array<float, 2>>             uvs;
    std::span<const std::uint32_t>                    indices;
    std::optional<std::string>                        game_texture; /**< The game's texture of that name, as export-model keeps it. */
    unsigned                                          own_texture = 0; /**< Else the pack's own picture, a texture key; 0 for none. */
    std::array<float, 4>                              colour{1.0f, 1.0f, 1.0f, 1.0f};
    std::shared_ptr<const render::Draw3DReplacement> drawing;
};
std::optional<FrameMesh> LoneMesh(const void *block);

} // namespace pack_model_draw

} // namespace dc::game
