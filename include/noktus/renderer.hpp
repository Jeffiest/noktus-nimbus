#pragma once

#include <span>

#include "noktus/scene.hpp"

namespace noktus {

/**
 * What a game talks to. A tick describes a scene; the renderer decides how to draw it, and in what order within each pass.
 * Calls between BeginTick and EndTick record; nothing reaches the screen until EndTick.
 */
class Renderer {
public:
    virtual ~Renderer() = default;

    virtual void BeginTick() = 0;
    virtual void EndTick() = 0;

    virtual void SetCamera(const Camera &camera) = 0;

    /** The surface of this name, made the first time it's asked for. */
    virtual SurfaceId Surface(const SurfaceDesc &desc) = 0;
    /** Everything drawn from now on goes to this surface, or to the screen for None. */
    virtual void DrawTo(SurfaceId surface) = 0;
    /** Copies what's been drawn to the screen so far into a surface. */
    virtual void GrabScreen(SurfaceId surface) = 0;

    /** Everything drawn from now on belongs to this pass. */
    virtual void SetPass(Pass pass) = 0;

    virtual void Draw(const MeshDraw &draw) = 0;
    virtual void Draw(const Draw2D &draw) = 0;
    /** A mesh that lives for this tick alone: cloth, water, anything rebuilt each tick. */
    virtual void Draw(std::span<const Vertex3D> vertices, std::span<const std::uint32_t> indices, const MeshDraw &draw) = 0;
};

} // namespace noktus
