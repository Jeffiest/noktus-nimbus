#pragma once

#include <array>
#include <cstdint>
#include <span>

#include "noktus/scene.hpp"

namespace noktus {

/** The space a game lays its 2D out in. */
struct FrameSize {
    float width = 0.0f;
    float height = 0.0f;
};

/** Where a game's coordinates for an image land on its pixels. Plain textures keep the defaults. */
struct Placement {
    std::uint32_t width = 0; /**< In pixels. */
    std::uint32_t height = 0;
    std::uint32_t logical_width = 0; /**< The size the game gives it. */
    std::uint32_t logical_height = 0;
    float         scale_x = 1.0f;
    float         scale_y = 1.0f;
    float         offset_x = 0.0f;
    float         offset_y = 0.0f;
    bool          extends_x = false; /**< Shows past its logical frame along this axis, as the window does. */
    bool          extends_y = false;
};

struct PixelRect {
    std::int32_t left = 0;
    std::int32_t top = 0;
    std::int32_t right = 0;
    std::int32_t bottom = 0;
};

struct CopyPixels {
    PixelRect from;
    PixelRect to;
};

/** The screen in a window this size: the frame, centred, with the sides past it when it fills the window. */
Placement ScreenPlacement(const FrameSize &frame, std::uint32_t window_width, std::uint32_t window_height, FrameFit fit = FrameFit::Fill);

/** A surface in a window this size. Whatever its logical width, one that follows the window lays it over the frame and keeps the sides. */
Placement SurfacePlacement(const FrameSize &frame, const SurfaceDesc &desc, std::uint32_t window_width, std::uint32_t window_height, FrameFit fit = FrameFit::Fill);

/** The screen as interface draws see it, scaled about the frame's centre. */
Placement InterfacePlacement(const Placement &screen, float scale);

/** How far an anchored draw moves in pixels, from its place on the interface to the same place by the edge of what the screen shows. */
struct AnchorShift {
    float x = 0.0f;
    float y = 0.0f;
};
AnchorShift PlaceAnchor(const Placement &screen, const Placement &interface, const Anchor &anchor);

/** Whether four corners, in order around, make an axis-aligned rectangle with some size to it. */
bool IsRectangle(const std::array<Vertex2D, 4> &quad);

/**
 * What a layer does to a rectangle of the frame. Window carries edges on the target's logical frame out to its pixels, and what the
 * rectangle samples carries on with them, so an image of the frame shows its own sides. Cover stretches. source is null when untextured.
 * Anything but an axis-aligned rectangle is left alone.
 */
void PlaceQuad(std::array<Vertex2D, 4> &quad, Layer2D layer, const Placement &target, const Placement *source);

/** Up to a rectangle with something past each of its sides and corners. */
struct PlacedQuads {
    std::array<std::array<Vertex2D, 4>, 9> quads;
    std::size_t                            count = 0;

    std::span<const std::array<Vertex2D, 4>> Placed() const { return std::span(quads).first(count); }
};

/**
 * PlaceQuad, for drawing. Stretching a rectangle whose corners differ would stretch its gradient too, so one carried out to the target's edges stays as it was, and what's past it
 * is added around it, with its colour held at the edge and what it samples carrying on.
 */
PlacedQuads PlaceQuads(const std::array<Vertex2D, 4> &quad, Layer2D layer, const Placement &target, const Placement *source);

/**
 * Where a copy lands on both images. A copy edge to edge takes what both images keep past their frames too. A copy that doesn't scale
 * is cut by whichever image's edge comes first, rather than squeezed.
 */
CopyPixels PlaceCopy(const Placement &from, const TexelRect &from_rect, const Placement &to, const TexelRect &to_rect);

/** The pixels a clip touches on its target. A clip that reaches the frame's edge reaches the target's. */
PixelRect PlaceClip(const Placement &target, const Rect &clip);

/** The pixels lines may touch: a line on the frame's edge lies on a pixel boundary, so lines wholly inside the frame stay on its pixels. */
PixelRect PlaceLines(const Placement &target, std::span<const Vertex2D> vertices);

/** The pixels a rectangle's corners land nearest to on an image, kept inside it. */
PixelRect PlaceRect(const Placement &image, const Rect &rect);

/** Every pixel a rectangle touches on an image, even in part, kept inside it. */
PixelRect TouchedPixels(const Placement &image, const Rect &rect);

} // namespace noktus
