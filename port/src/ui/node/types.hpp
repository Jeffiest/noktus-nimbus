#pragma once

#include <algorithm>
#include <cstdint>

/**
 * The UI's control tree (docs/UI_FRAMEWORK.md, "Controls"): its plain types. Coordinates are the game's 640x480 logical space, as the rest of
 * the framework's are; nothing here knows the game, the PS2 or the renderer.
 */
namespace dc::ui::node {

/** A point or a size in logical pixels. */
struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;

    constexpr bool operator==(const Vec2 &) const = default;
};

/** A rectangle in logical pixels: its top left corner and its size. */
struct Rect2 {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;

    constexpr bool operator==(const Rect2 &) const = default;

    constexpr float Right() const { return x + w; }
    constexpr float Bottom() const { return y + h; }
    constexpr Vec2  Centre() const { return {x + w * 0.5f, y + h * 0.5f}; }

    /** Whether a point lies within it, its right and bottom edges excluded. */
    constexpr bool Contains(Vec2 p) const { return p.x >= x && p.y >= y && p.x < x + w && p.y < y + h; }

    /** Its overlap with another; empty (no width or no height) where they don't meet. */
    constexpr Rect2 Intersect(const Rect2 &other) const {
        const float left = std::max(x, other.x);
        const float top = std::max(y, other.y);
        const float right = std::min(Right(), other.Right());
        const float bottom = std::min(Bottom(), other.Bottom());
        return {left, top, std::max(0.0f, right - left), std::max(0.0f, bottom - top)};
    }
};

/** A colour, each channel 0 to 1 in the picture's own encoding (as the art is painted), alpha 1 opaque. */
struct Color {
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float a = 1.0f;

    constexpr bool operator==(const Color &) const = default;

    /** This colour multiplied by another, channel by channel: a control's modulate through its parents'. */
    constexpr Color operator*(const Color &other) const { return {r * other.r, g * other.g, b * other.b, a * other.a}; }

    /** From 8-bit channels. */
    static constexpr Color Bytes(std::uint8_t red, std::uint8_t green, std::uint8_t blue, std::uint8_t alpha = 255) {
        return {red / 255.0f, green / 255.0f, blue / 255.0f, alpha / 255.0f};
    }
};

/** A tile of a grid's (TileMap): the cell it stands in, which of its picture's it is, and its colour. */
struct MapTile {
    int   column = 0;
    int   row = 0;
    int   frame = 0;
    Color color{};

    constexpr bool operator==(const MapTile &) const = default;
};

/** Space kept on each side: a style box's content margins, a margin container's margins. */
struct Margins {
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;

    constexpr bool operator==(const Margins &) const = default;
};

/**
 * How a container sizes a child along one axis (Godot's size flags): fill its slot or keep its minimum size placed at the slot's start,
 * centre or end; and whether it takes a share of the container's spare room (expand, by its stretch ratio).
 */
enum SizeFlags : std::uint8_t {
    kSizeShrinkBegin = 0,
    kSizeFill = 1 << 0,
    kSizeExpand = 1 << 1,
    kSizeShrinkCenter = 1 << 2,
    kSizeShrinkEnd = 1 << 3,
};

/**
 * Whether the mouse stops at a control (it takes the event), passes through it to its parent too, or ignores it altogether. A wheel step a
 * control doesn't use goes on past Stop to its parents.
 */
enum class MouseFilter : std::uint8_t {
    Stop,
    Pass,
    Ignore,
};

/** Whether a control can hold focus: never, from the mouse alone, or from the mouse and the pad's moves. */
enum class FocusMode : std::uint8_t {
    None,
    Click,
    All,
};

/** Where a box container puts its children along its axis when they don't fill it. */
enum class BoxAlignment : std::uint8_t {
    Begin,
    Center,
    End,
};

} // namespace dc::ui::node
