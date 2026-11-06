#pragma once

#include <array>
#include <cstdint>

namespace noktus {

/** Colour in 0 to 1, or above 1 for light. Scene colours are linear; 2D colours are as displayed. */
struct Color {
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float a = 1.0f;
};

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

/** Column-major. */
using Mat4 = std::array<float, 16>;

/** A rectangle in the screen space 2D is laid out in: see VulkanHost::frame_width. */
struct Rect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
};

/** Identifies something the renderer holds. 0 is none. */
enum class TextureId : std::uint32_t { None = 0 };
enum class MeshId : std::uint32_t { None = 0 };
/** Something drawn into and then read. None is the screen. */
enum class SurfaceId : std::uint32_t { None = 0 };

/** Names an object across ticks, so its motion can be interpolated. 0 is an object that isn't tracked. */
enum class ObjectKey : std::uint64_t { None = 0 };

} // namespace noktus
