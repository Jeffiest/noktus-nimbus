#pragma once

#include <cstdint>
#include <vector>

#include "tick.hpp"

namespace noktus {

/**
 * The order a tick's commands are played in. Within each stretch of drawing on the screen, the world's opaque and cutout meshes go first, in the order the game
 * gave them, so that what's drawn after them is tested against their depth rather than drawn over: the start of drawing by pass, not by the game's order.
 *
 * Nothing moves past a fence: the sky, which a cutout's soft edge has to blend with, a change of target, a clear, a grab or copy, an update to a texture or mesh,
 * a depth read, a shadow volume (characters stay after the shadows they mustn't be darkened by), anything covering the frame or ignoring depth (depth of field is
 * laid over what's drawn before it), a draw writing depth but no colour (a mask hides what's drawn after it), and the interface. What can move: meshes classed
 * opaque or cutout, on the screen, testing and writing depth, that aren't the interface's own.
 */
class OrderPlan {
public:
    /** The tick's command indices, in the order to play them. Good until the next call. */
    const std::vector<std::uint32_t> &Plan(const Tick &tick);

private:
    std::vector<std::uint32_t> order_;
    std::vector<std::uint32_t> moved_; // kept between calls, so that planning a frame makes nothing
    std::vector<std::uint32_t> rest_;
};

} // namespace noktus
