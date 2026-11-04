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

    virtual TextureId CreateTexture(const TextureDesc &desc) = 0;
    virtual void      UpdateTexture(TextureId texture, std::uint32_t level, const TexelRect &rect, std::span<const std::uint8_t> pixels) = 0;
    /** Copies texels between textures: eyes and mouths, scrolling water. */
    virtual void CopyTexture(TextureId from, const TexelRect &rect, TextureId to, std::uint32_t x, std::uint32_t y) = 0;
    virtual void DestroyTexture(TextureId texture) = 0;

    virtual MeshId CreateMesh(std::span<const Vertex3D> vertices, std::span<const std::uint32_t> indices) = 0;
    virtual void   UpdateMesh(MeshId mesh, std::uint32_t first, std::span<const Vertex3D> vertices) = 0;
    virtual void   DestroyMesh(MeshId mesh) = 0;

    virtual void BeginTick() = 0;
    virtual void EndTick() = 0;

    virtual void SetCamera(const Camera &camera) = 0;

    /** The surface of this name, made the first time it's asked for. */
    virtual SurfaceId Surface(const SurfaceDesc &desc) = 0;
    /** Everything drawn from now on goes to this surface, or to the screen for None. */
    virtual void DrawTo(SurfaceId surface) = 0;
    /** Copies the 4:3 frame drawn to the screen so far over the whole of a surface. */
    virtual void GrabScreen(SurfaceId surface) = 0;
    /** Copies the scene's depth under this part of the frame over the whole of the surface being drawn to, which has its own depth. */
    virtual void CopySceneDepth(const Rect &source) = 0;
    /** The texture a surface's picture can be drawn from. */
    virtual TextureId SurfaceTexture(SurfaceId surface) = 0;
    /** The texture holding the last tick's finished picture. */
    virtual TextureId LastFrame() = 0;
    /** Copies a rectangle between textures and surfaces, scaling, in order with what's drawn. None is the screen. */
    virtual void Blit(TextureId from, const TexelRect &from_rect, TextureId to, const TexelRect &to_rect, Filter filter) = 0;

    /** Everything drawn from now on belongs to this pass. */
    virtual void SetPass(Pass pass) = 0;

    /** Clears the surface being drawn to. */
    virtual void Clear(const Color &color, bool clear_color, float depth, bool clear_depth) = 0;
    /** Forgets what shadow volumes have marked, before drawing a new set. */
    virtual void ClearShadowVolumes() = 0;

    virtual void Draw(const MeshDraw &draw) = 0;
    virtual void Draw(const Draw2D &draw) = 0;
    /** A mesh that lives for this tick alone: cloth, water, anything rebuilt each tick. */
    virtual void Draw(std::span<const Vertex3D> vertices, std::span<const std::uint32_t> indices, const MeshDraw &draw) = 0;
};

} // namespace noktus
