#pragma once

#include <functional>

#include "tick.hpp"

namespace noktus {

/**
 * Fills a step's reads and writes from its commands, as they'd be played from what it began drawing to: the screen's colour and depth, and every texture or surface.
 * A surface drawn to without depth of its own uses the screen's (`shares_screen_depth`), so depth tested or written there is the screen's. Pure logic.
 */
void DeclareUses(const Tick &tick, Tick::StepRecord &step, const std::function<bool(TextureId)> &shares_screen_depth);

} // namespace noktus
