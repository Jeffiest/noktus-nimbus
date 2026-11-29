#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <unordered_set>
#include <vector>

#include "tick.hpp"

namespace noktus {

// How one tick follows from the one before, and what drawing between them takes. Pure logic.

Mat4 Multiply(const Mat4 &a, const Mat4 &b);

/** The inverse of a matrix, or false if it has none. */
bool Invert(const Mat4 &matrix, Mat4 *out);

/** A matrix a way from a to b, with rotation and scale taken apart so a turn stays a turn. False, and b, if they can't be taken apart or one is mirrored. */
bool Interpolate(const Mat4 &a, const Mat4 &b, float moment, Mat4 *out);

/** A matrix with b's rotation and scale, standing a way from a's place to b's. */
Mat4 InterpolatePlace(const Mat4 &a, const Mat4 &b, float moment);

/** As Interpolate, for world-to-eye matrices: a camera moves as it stands in the world, not as the world seen from it. */
bool InterpolateView(const Mat4 &a, const Mat4 &b, float moment, Mat4 *out);

/** Vertices a way from a to b: positions and normals move, and the rest is b's. */
void BlendVertices(std::span<const Vertex3D> a, std::span<const Vertex3D> b, float moment, std::vector<Vertex3D> *out);

/** Where a frame's logical space lies in clip space. */
struct ClipMapping {
    float scale_x = 1.0f;
    float scale_y = 1.0f;
    float offset_x = 0.0f;
    float offset_y = 0.0f;
};

/**
 * Moves a sprite standing in the scene from one camera's view to another's, through carry, which takes clip space to clip space. False, leaving it as it
 * was, if a corner falls behind that camera.
 */
bool CarrySprite(std::span<Vertex2D> vertices, const ClipMapping &mapping, const Mat4 &carry);

/** What a tick's records continue from the tick before. -1 is nothing. */
struct TickLink {
    std::vector<std::int32_t> meshes; /**< Per mesh record, the record it continues. */
    std::vector<std::uint8_t> blend;  /**< Per mesh record, whether its own vertices move too. */
    std::vector<std::int32_t> views;  /**< Per view, the view it continues. */
    std::vector<std::int32_t> poses;  /**< Per mesh update, the update it moves on from. */
    std::vector<std::int32_t> lights; /**< Per point light, the light it continues: the one with its key, if only one has it in each tick. */
    std::vector<std::int32_t> contacts; /**< Per contact shadow, likewise. */
};

/** How a tick's mesh updates overlap, whatever came before it. */
struct TickRewrites {
    std::vector<std::uint8_t> repeated; /**< Per mesh update, whether the tick rewrites this range more than once. */
    std::vector<std::uint8_t> last;     /**< Per mesh update, whether it's the last to write its range. */
};

TickRewrites FindRewrites(const Tick &tick);

/** Links ticks, remembering between them which objects are drawn in several places at once. */
class MotionTracker {
public:
    /** Forgets everything, at a break in what's shown. */
    void Cut() {
        instanced_.clear();
        headings_ = {};
    }

    TickLink Link(const Tick &before, const Tick &now);

private:
    /** How each mesh record of one tick moved into it from the tick before, where it was linked. */
    struct Headings {
        std::uint64_t                    serial = 0;
        bool                             known = false;
        std::vector<std::optional<Vec3>> moved;
    };

    std::unordered_set<std::uint64_t> instanced_;
    std::array<Headings, 2>           headings_; // the last two ticks linked into
};

} // namespace noktus
