#include "placement.hpp"

#include <algorithm>
#include <cmath>
#include <ranges>

namespace noktus {
namespace {

std::int32_t Rounded(float value) { return static_cast<std::int32_t>(std::lround(value)); }

std::int32_t Pixel(float value, float scale, float offset, std::uint32_t size) {
    return std::clamp(Rounded(value * scale + offset), 0, static_cast<std::int32_t>(size));
}

float FrameScale(const FrameSize &frame, std::uint32_t window_width, std::uint32_t window_height) {
    return std::min(static_cast<float>(window_height) / frame.height, static_cast<float>(window_width) / frame.width);
}

// Every pixel a rectangle touches, kept inside the image.
PixelRect Touched(const Placement &image, const Rect &rect) {
    const auto low = [](float value, float scale, float offset, std::uint32_t size) { return std::clamp(static_cast<std::int32_t>(std::floor(value * scale + offset)), 0, static_cast<std::int32_t>(size)); };
    const auto high = [](float value, float scale, float offset, std::uint32_t size) { return std::clamp(static_cast<std::int32_t>(std::ceil(value * scale + offset)), 0, static_cast<std::int32_t>(size)); };
    return {low(rect.x, image.scale_x, image.offset_x, image.width), low(rect.y, image.scale_y, image.offset_y, image.height),
            high(rect.x + rect.w, image.scale_x, image.offset_x, image.width), high(rect.y + rect.h, image.scale_y, image.offset_y, image.height)};
}

// A whole multiple of the frame, at or past the window's scale where it can be: what's drawn on it is scaled down to the window
// rather than showing its steps.
float SurfaceScale(const FrameSize &frame, std::uint32_t window_height) { return std::max(1.0f, std::round(static_cast<float>(window_height) / frame.height)); }

std::uint32_t SurfacePixels(float logical, float scale) { return std::max(static_cast<std::uint32_t>(std::ceil(logical * scale)), 1u); }

// Whole pixels, so that the frame's edges don't fall between them.
float Margin(std::uint32_t window_size, float frame_size, float scale) { return std::floor((static_cast<float>(window_size) - frame_size * scale) * 0.5f); }

} // namespace

Placement ScreenPlacement(const FrameSize &frame, std::uint32_t window_width, std::uint32_t window_height, FrameFit fit) {
    const float scale = FrameScale(frame, window_width, window_height);
    Placement   placement;
    placement.width = window_width;
    placement.height = window_height;
    placement.logical_width = static_cast<std::uint32_t>(frame.width);
    placement.logical_height = static_cast<std::uint32_t>(frame.height);
    placement.scale_x = placement.scale_y = scale;
    placement.offset_x = Margin(window_width, frame.width, scale);
    placement.offset_y = Margin(window_height, frame.height, scale);
    placement.extends_x = placement.extends_y = fit == FrameFit::Fill;
    return placement;
}

Placement InterfacePlacement(const Placement &screen, float scale) {
    if (scale == 1.0f) {
        return screen;
    }
    Placement   placement = screen;
    const float frame_width = static_cast<float>(screen.logical_width);
    const float frame_height = static_cast<float>(screen.logical_height);
    const float centre_x = frame_width * 0.5f * screen.scale_x + screen.offset_x;
    const float centre_y = frame_height * 0.5f * screen.scale_y + screen.offset_y;
    placement.scale_x = screen.scale_x * scale;
    placement.scale_y = screen.scale_y * scale;
    placement.offset_x = std::round(centre_x - frame_width * 0.5f * placement.scale_x);
    placement.offset_y = std::round(centre_y - frame_height * 0.5f * placement.scale_y);
    return placement;
}

AnchorShift PlaceAnchor(const Placement &screen, const Placement &interface, const Anchor &anchor) {
    const float frame_width = static_cast<float>(screen.logical_width);
    const float frame_height = static_cast<float>(screen.logical_height);
    float left = 0.0f;
    float width = frame_width;
    float top = 0.0f;
    float height = frame_height;
    if (screen.extends_x) {
        left = -screen.offset_x / screen.scale_x;
        width = static_cast<float>(screen.width) / screen.scale_x;
    }
    if (screen.extends_y) {
        top = -screen.offset_y / screen.scale_y;
        height = static_cast<float>(screen.height) / screen.scale_y;
    }
    if (anchor.max_aspect > 0.0f) {
        const float widest = frame_height * anchor.max_aspect;
        if (width > widest) {
            left += (width - widest) * 0.5f;
            width = widest;
        }
    }
    AnchorShift shift;
    if (anchor.x < 0) {
        shift.x = left * screen.scale_x + screen.offset_x - interface.offset_x;
    } else if (anchor.x > 0) {
        shift.x = (left + width) * screen.scale_x + screen.offset_x - (frame_width * interface.scale_x + interface.offset_x);
    }
    if (anchor.y < 0) {
        shift.y = top * screen.scale_y + screen.offset_y - interface.offset_y;
    } else if (anchor.y > 0) {
        shift.y = (top + height) * screen.scale_y + screen.offset_y - (frame_height * interface.scale_y + interface.offset_y);
    }
    shift.x = std::round(shift.x);
    shift.y = std::round(shift.y);
    return shift;
}

Placement SurfacePlacement(const FrameSize &frame, const SurfaceDesc &desc, std::uint32_t window_width, std::uint32_t window_height, FrameFit fit) {
    if (desc.shares_scene_depth) {
        return ScreenPlacement(frame, window_width, window_height, fit);
    }
    const float scale = FrameScale(frame, window_width, window_height);
    Placement   placement;
    placement.logical_width = std::max(desc.width, 1u);
    placement.logical_height = std::max(desc.height, 1u);
    const float logical_width = static_cast<float>(placement.logical_width);
    const float logical_height = static_cast<float>(placement.logical_height);
    const bool follows = desc.follows_window && fit == FrameFit::Fill;
    placement.extends_x = follows;
    placement.extends_y = follows && logical_height >= frame.height;
    const float own_scale = SurfaceScale(frame, window_height);
    placement.width = placement.extends_x ? window_width : SurfacePixels(logical_width, own_scale);
    // A short image of the frame keeps the frame's rows.
    placement.height = placement.extends_y ? window_height : SurfacePixels(logical_height, placement.extends_x ? scale : own_scale);
    placement.scale_x = placement.extends_x ? scale * frame.width / logical_width : static_cast<float>(placement.width) / logical_width;
    placement.scale_y = placement.extends_y ? scale : static_cast<float>(placement.height) / logical_height;
    placement.offset_x = placement.extends_x ? Margin(window_width, frame.width, scale) : 0.0f;
    placement.offset_y = placement.extends_y ? Margin(window_height, frame.height, scale) : 0.0f;
    return placement;
}

bool IsRectangle(const std::array<Vertex2D, 4> &quad) {
    const auto [low_x, high_x] = std::ranges::minmax(quad | std::views::transform(&Vertex2D::x));
    const auto [low_y, high_y] = std::ranges::minmax(quad | std::views::transform(&Vertex2D::y));
    if (!(high_x > low_x) || !(high_y > low_y)) {
        return false;
    }
    std::uint32_t seen = 0;
    for (const Vertex2D &vertex : quad) {
        if ((vertex.x != low_x && vertex.x != high_x) || (vertex.y != low_y && vertex.y != high_y)) {
            return false;
        }
        seen |= 1u << ((vertex.x == high_x ? 1u : 0u) + (vertex.y == high_y ? 2u : 0u));
    }
    return seen == 0xFu;
}

void PlaceQuad(std::array<Vertex2D, 4> &quad, Layer2D layer, const Placement &target, const Placement *source) {
    if ((!target.extends_x && !target.extends_y) || (layer != Layer2D::Window && layer != Layer2D::Cover) || !IsRectangle(quad)) {
        return;
    }
    const auto [low_x, high_x] = std::ranges::minmax(quad | std::views::transform(&Vertex2D::x));
    const auto [low_y, high_y] = std::ranges::minmax(quad | std::views::transform(&Vertex2D::y));
    const std::array<Vertex2D, 4>   before = quad;
    std::array<const Vertex2D *, 4> corner = {}; // top left, top right, bottom left, bottom right
    for (const Vertex2D &vertex : before) {
        corner[(vertex.x == high_x ? 1u : 0u) + (vertex.y == high_y ? 2u : 0u)] = &vertex;
    }
    const float frame_w = static_cast<float>(target.logical_width);
    const float frame_h = static_cast<float>(target.logical_height);
    const float left = -target.offset_x / target.scale_x;
    const float right = left + static_cast<float>(target.width) / target.scale_x;
    const float top = -target.offset_y / target.scale_y;
    const float bottom = top + static_cast<float>(target.height) / target.scale_y;
    if (layer == Layer2D::Cover) {
        for (Vertex2D &vertex : quad) {
            if (target.extends_x) {
                vertex.x = left + (vertex.x - low_x) / (high_x - low_x) * (right - left);
            }
            if (target.extends_y) {
                vertex.y = top + (vertex.y - low_y) / (high_y - low_y) * (bottom - top);
            }
        }
        return;
    }
    const bool along_x = target.extends_x && (source == nullptr || source->extends_x);
    const bool along_y = target.extends_y && (source == nullptr || source->extends_y);
    for (Vertex2D &vertex : quad) {
        if (along_x && vertex.x == low_x && low_x <= 0.0f && high_x > 0.0f) {
            vertex.x = std::min(vertex.x, left);
        }
        if (along_x && vertex.x == high_x && high_x >= frame_w && low_x < frame_w) {
            vertex.x = std::max(vertex.x, right);
        }
        if (along_y && vertex.y == low_y && low_y <= 0.0f && high_y > 0.0f) {
            vertex.y = std::min(vertex.y, top);
        }
        if (along_y && vertex.y == high_y && high_y >= frame_h && low_y < frame_h) {
            vertex.y = std::max(vertex.y, bottom);
        }
        const float tx = (vertex.x - low_x) / (high_x - low_x);
        const float ty = (vertex.y - low_y) / (high_y - low_y);
        const auto  across = [&](float a, float b, float c, float d) { return (a * (1.0f - tx) + b * tx) * (1.0f - ty) + (c * (1.0f - tx) + d * tx) * ty; };
        vertex.u = across(corner[0]->u, corner[1]->u, corner[2]->u, corner[3]->u);
        vertex.v = across(corner[0]->v, corner[1]->v, corner[2]->v, corner[3]->v);
    }
}

PlacedQuads PlaceQuads(const std::array<Vertex2D, 4> &quad, Layer2D layer, const Placement &target, const Placement *source) {
    PlacedQuads placed;
    std::array<Vertex2D, 4> whole = quad;
    PlaceQuad(whole, layer, target, source);
    const auto same_look = [&](const Vertex2D &vertex) {
        const Vertex2D &first = quad[0];
        return vertex.color.r == first.color.r && vertex.color.g == first.color.g && vertex.color.b == first.color.b && vertex.color.a == first.color.a && vertex.fog == first.fog &&
               vertex.depth == first.depth;
    };
    if (layer != Layer2D::Window || !IsRectangle(quad) || std::ranges::all_of(quad, same_look)) {
        placed.quads[0] = whole;
        placed.count = 1;
        return placed;
    }
    const auto [low_x, high_x] = std::ranges::minmax(quad | std::views::transform(&Vertex2D::x));
    const auto [low_y, high_y] = std::ranges::minmax(quad | std::views::transform(&Vertex2D::y));
    const auto [out_left, out_right] = std::ranges::minmax(whole | std::views::transform(&Vertex2D::x));
    const auto [out_top, out_bottom] = std::ranges::minmax(whole | std::views::transform(&Vertex2D::y));
    std::array<const Vertex2D *, 4> corner = {}; // top left, top right, bottom left, bottom right
    for (const Vertex2D &vertex : quad) {
        corner[(vertex.x == high_x ? 1u : 0u) + (vertex.y == high_y ? 2u : 0u)] = &vertex;
    }
    const auto across = [&](float tx, float ty, auto field) {
        return (field(*corner[0]) * (1.0f - tx) + field(*corner[1]) * tx) * (1.0f - ty) + (field(*corner[2]) * (1.0f - tx) + field(*corner[3]) * tx) * ty;
    };
    const auto at = [&](float x, float y) {
        const float tx = (x - low_x) / (high_x - low_x);
        const float ty = (y - low_y) / (high_y - low_y);
        const float held_x = std::clamp(tx, 0.0f, 1.0f);
        const float held_y = std::clamp(ty, 0.0f, 1.0f);
        Vertex2D    vertex;
        vertex.x = x;
        vertex.y = y;
        vertex.u = across(tx, ty, [](const Vertex2D &v) { return v.u; });
        vertex.v = across(tx, ty, [](const Vertex2D &v) { return v.v; });
        vertex.depth = across(held_x, held_y, [](const Vertex2D &v) { return v.depth; });
        vertex.fog = across(held_x, held_y, [](const Vertex2D &v) { return v.fog; });
        vertex.color.r = across(held_x, held_y, [](const Vertex2D &v) { return v.color.r; });
        vertex.color.g = across(held_x, held_y, [](const Vertex2D &v) { return v.color.g; });
        vertex.color.b = across(held_x, held_y, [](const Vertex2D &v) { return v.color.b; });
        vertex.color.a = across(held_x, held_y, [](const Vertex2D &v) { return v.color.a; });
        return vertex;
    };
    const std::array<float, 4> columns = {out_left, low_x, high_x, out_right};
    const std::array<float, 4> rows = {out_top, low_y, high_y, out_bottom};
    for (std::size_t row = 0; row < 3; row++) {
        for (std::size_t column = 0; column < 3; column++) {
            if (columns[column] == columns[column + 1] || rows[row] == rows[row + 1]) {
                continue;
            }
            placed.quads[placed.count++] = row == 1 && column == 1 ? quad
                                                                   : std::array<Vertex2D, 4>{at(columns[column], rows[row]), at(columns[column + 1], rows[row]),
                                                                                             at(columns[column + 1], rows[row + 1]), at(columns[column], rows[row + 1])};
        }
    }
    return placed;
}

CopyPixels PlaceCopy(const Placement &from, const TexelRect &from_rect, const Placement &to, const TexelRect &to_rect) {
    const auto covers = [](std::uint32_t start, std::uint32_t length, std::uint32_t frame) { return start == 0 && length >= frame; };
    const bool along_x = from.extends_x && to.extends_x && covers(from_rect.x, from_rect.width, from.logical_width) && covers(to_rect.x, to_rect.width, to.logical_width);
    const bool along_y = from.extends_y && to.extends_y && covers(from_rect.y, from_rect.height, from.logical_height) && covers(to_rect.y, to_rect.height, to.logical_height);
    const auto place = [&](const Placement &image, const TexelRect &rect) {
        PixelRect pixels = PlaceRect(image, {static_cast<float>(rect.x), static_cast<float>(rect.y), static_cast<float>(rect.width), static_cast<float>(rect.height)});
        if (along_x) {
            pixels.left = 0;
            pixels.right = static_cast<std::int32_t>(image.width);
        }
        if (along_y) {
            pixels.top = 0;
            pixels.bottom = static_cast<std::int32_t>(image.height);
        }
        return pixels;
    };
    CopyPixels pixels = {place(from, from_rect), place(to, to_rect)};
    if (from_rect.width == to_rect.width && from_rect.height == to_rect.height && from.scale_x == to.scale_x && from.scale_y == to.scale_y) {
        const std::int32_t width = std::min(pixels.from.right - pixels.from.left, pixels.to.right - pixels.to.left);
        const std::int32_t height = std::min(pixels.from.bottom - pixels.from.top, pixels.to.bottom - pixels.to.top);
        pixels.from.right = pixels.from.left + width;
        pixels.from.bottom = pixels.from.top + height;
        pixels.to.right = pixels.to.left + width;
        pixels.to.bottom = pixels.to.top + height;
    }
    return pixels;
}

PixelRect PlaceClip(const Placement &target, const Rect &clip) {
    PixelRect  pixels = Touched(target, clip);
    const auto reaches_low = [](float low, float high, float edge) { return low <= edge && high > edge; };
    const auto reaches_high = [](float low, float high, float edge) { return high >= edge && low < edge; };
    const float right = clip.x + clip.w;
    const float bottom = clip.y + clip.h;
    if (target.extends_x && reaches_low(clip.x, right, 0.0f)) {
        pixels.left = 0;
    }
    if (target.extends_x && reaches_high(clip.x, right, static_cast<float>(target.logical_width))) {
        pixels.right = static_cast<std::int32_t>(target.width);
    }
    if (target.extends_y && reaches_low(clip.y, bottom, 0.0f)) {
        pixels.top = 0;
    }
    if (target.extends_y && reaches_high(clip.y, bottom, static_cast<float>(target.logical_height))) {
        pixels.bottom = static_cast<std::int32_t>(target.height);
    }
    return pixels;
}

PixelRect PlaceLines(const Placement &target, std::span<const Vertex2D> vertices) {
    PixelRect   area = {0, 0, static_cast<std::int32_t>(target.width), static_cast<std::int32_t>(target.height)};
    const float frame_w = static_cast<float>(target.logical_width);
    const float frame_h = static_cast<float>(target.logical_height);
    for (const Vertex2D &vertex : vertices) {
        if (vertex.x < 0.0f || vertex.x > frame_w || vertex.y < 0.0f || vertex.y > frame_h) {
            return area;
        }
    }
    const PixelRect frame = Touched(target, {0.0f, 0.0f, frame_w, frame_h});
    if (target.extends_x) {
        area.left = frame.left;
        area.right = frame.right;
    }
    if (target.extends_y) {
        area.top = frame.top;
        area.bottom = frame.bottom;
    }
    return area;
}

PixelRect PlaceRect(const Placement &image, const Rect &rect) {
    return {Pixel(rect.x, image.scale_x, image.offset_x, image.width), Pixel(rect.y, image.scale_y, image.offset_y, image.height),
            Pixel(rect.x + rect.w, image.scale_x, image.offset_x, image.width), Pixel(rect.y + rect.h, image.scale_y, image.offset_y, image.height)};
}

PixelRect TouchedPixels(const Placement &image, const Rect &rect) {
    const auto low = [](float at, float scale, float offset) { return std::max(0, static_cast<std::int32_t>(std::floor(at * scale + offset))); };
    const auto high = [](float at, float scale, float offset, std::uint32_t size) { return std::min(static_cast<std::int32_t>(size), static_cast<std::int32_t>(std::ceil(at * scale + offset))); };
    return {low(rect.x, image.scale_x, image.offset_x), low(rect.y, image.scale_y, image.offset_y), high(rect.x + rect.w, image.scale_x, image.offset_x, image.width),
            high(rect.y + rect.h, image.scale_y, image.offset_y, image.height)};
}

} // namespace noktus
