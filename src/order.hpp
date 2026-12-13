#pragma once

#include <cstdint>
#include <limits>
#include <span>
#include <vector>

#include "tick.hpp"

namespace noktus {

/** The box a mesh's points fill. Empty until one is added. */
struct Bounds {
    Vec3 low{std::numeric_limits<float>::infinity(), std::numeric_limits<float>::infinity(), std::numeric_limits<float>::infinity()};
    Vec3 high{-std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity()};

    bool Empty() const { return low.x > high.x; }
    void Add(const Vec3 &point);
    void Merge(const Bounds &other);
};

Bounds BoundsOf(std::span<const Vertex3D> vertices);

/**
 * How near the eye a box comes, placed in eye space by eye_from_object: the distance from the eye to the box its corners make there, 0 when the eye is inside it.
 * Infinite for an empty box. What the world's opaque surfaces are played nearest first by.
 */
float Nearness(const Mat4 &eye_from_object, const Bounds &bounds);

/**
 * Where a box's centre lands in depth, placed by clip_from_object: 1 at the eye, 0 far away, as the screen's depth and a sprite's own. A centre at or behind the eye
 * gives 1, and anything that can't be worked out 0. What blended draws are played back to front by.
 */
float CentreDepth(const Mat4 &clip_from_object, const Bounds &bounds);

/**
 * Whether a box, grown by margin each way (in the object's units), lies wholly outside the view clip_from_object projects into: its corners all past one
 * side of the clip volume (left, right, below or above), or all at or behind the eye. Its far end isn't tested: the world's far reach is the game's. False
 * for an empty box, or one that can't be worked out. What a plant off the screen is left undrawn on the screen by.
 */
bool OutsideView(const Mat4 &clip_from_object, const Bounds &bounds, float margin);

/**
 * The order a tick's commands are played in. Within each stretch of drawing on the screen, the world's opaque meshes go first, nearest first, then its cutouts in
 * the order the game gave them, so that what's drawn after them is tested against their depth rather than drawn over, and each cutout's soft edge blends with the
 * solid world behind it: the start of drawing by pass, not by the game's order. Equally near opaque meshes keep the game's order. Then decals and the world's own
 * layers (ground, sky and water laid one over another, and the title's, opening's and attract's pictures) in the game's order, then whatever blends among the
 * characters, moving parts, effects and fishing, back to front by where its centre lands in depth, transparent surfaces and effects alike. A step (Tick::steps) is
 * played as given, a fence throughout.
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
    std::vector<std::uint32_t> blended_;
};

} // namespace noktus
