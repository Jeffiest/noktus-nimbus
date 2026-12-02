#pragma once

/**
 * @file
 * Models from datapacks, drawn (Chronicle roadmap/PACK_MODELS.md, phase 5): a model whose pack replaces it draws the pack's meshes in its
 * frames' places. A mesh on a node named as a frame with a mesh of its own draws as that frame does, shown and hidden with it; every other
 * mesh draws with the model's first mesh frame, skinned to the frames it names (a rigid one carried wholly by the frame nearest above it).
 * Skins are posed from the frames the game's motions move: each joint the drawing frame's world inverted, times the joint frame's world,
 * Noktus applying the pack's inverse binds. The game's own frames, motions, collision and shadow models stay as they are.
 */

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

#include "data/pack_models.hpp"

namespace dc::game {

class CFrameVu1;

namespace pack_model_draw {

/**
 * Gives a model's frames its pack's model to draw in their place, if a pack holds one: `identity` worked out from the MDS before the
 * frames were made, `names` the MDS's own frame names, `blocks` each frame's built blocks (none for a frame without a mesh, or skipped).
 */
void Attach(const data::pack_models::Identity &identity, CFrameVu1 *frames, std::span<const std::string> names,
            std::span<const std::vector<const void *>> blocks);

} // namespace pack_model_draw

} // namespace dc::game
