#pragma once

#include "ui/node/scene_document.hpp"

/**
 * The HUD layer (docs/UI_FRAMEWORK.md, "Scenes from packs"): the scenes packs mark as HUD, drawn over play in a town or a dungeon while
 * their where and when say, each kept to the window's edge its place is nearest. They take no input.
 */
namespace dc::ui::node {

/** Moves the HUD scenes on a tick and draws those that show here, over the game's own HUD. */
void DrawHud(HudPlace place);

} // namespace dc::ui::node
