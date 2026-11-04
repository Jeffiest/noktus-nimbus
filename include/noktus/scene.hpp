#pragma once

#include <span>

#include "noktus/material.hpp"

namespace noktus {

/** The stages of a frame, in the words of what's drawn. */
enum class Pass : std::uint8_t {
    Sky,
    Ground,
    Fishing,
    Water,
    DepthOfField,
    Characters,
    Shadows,
    MovingParts,
    Effects,
    LensFlare,
    Overlay,
    Menu,
    Fade,
    Title,
    Opening,
    Attract,
    Screen,
    Count,
};

/** Where a 2D draw belongs on screen. The renderer never works this out from a draw's shape. */
enum class Layer2D : std::uint8_t {
    World,  /**< Among the 3D scene, and placed by it. */
    Ui,     /**< Interface: follows the interface size, and stays where it's put. */
    Window, /**< Reaches the window's edges, past the 4:3 frame. */
    Cover,  /**< A full-frame picture, stretched to fill the window. */
};

/** How the window's edges pull an interface draw towards them, on wide windows: -1 left or top, 1 right or bottom. */
struct Anchor {
    int x = 0;
    int y = 0;
};

inline constexpr int kMaxDirectionalLights = 4;

struct DirectionalLight {
    Vec3  direction; /**< The way the light travels. */
    Color color;
};

struct Fog {
    Color color;
    float near_distance = 0.0f;
    float far_distance = 0.0f;
};

/** The light a scene is in for a tick. Ambient is the floor nothing falls below. */
struct Lighting {
    Color                                               ambient;
    std::array<DirectionalLight, kMaxDirectionalLights> lights;
    int                                                 light_count = 0;
    Fog                                                 fog;
};

struct Camera {
    Mat4 view{};
    Mat4 projection{};
};

struct Vertex3D {
    Vec3  position;
    Vec3  normal;
    float u = 0.0f;
    float v = 0.0f;
    Color color;
};

struct Vertex2D {
    float x = 0.0f;
    float y = 0.0f;
    float u = 0.0f;
    float v = 0.0f;
    Color color;
};

/** One object drawn this tick. */
struct MeshDraw {
    MeshId          mesh = MeshId::None;
    ObjectKey       key = ObjectKey::None;
    Mat4            transform{};
    Material        material;
    float           opacity = 1.0f; /**< Fades the object whole. Not a kind of light. */
    std::uint32_t   first_index = 0;
    std::uint32_t   index_count = 0;
};

enum class Primitive2D : std::uint8_t { Triangles, TriangleStrip, TriangleFan, Quads, Lines, LineStrip };

/** One 2D draw this tick. */
struct Draw2D {
    Primitive2D               primitive = Primitive2D::Quads;
    std::span<const Vertex2D> vertices;
    Material                  material;
    Layer2D                   layer = Layer2D::Ui;
    Anchor                    anchor;
};

} // namespace noktus
