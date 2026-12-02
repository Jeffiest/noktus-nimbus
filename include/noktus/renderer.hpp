#pragma once

#include <optional>
#include <span>

#include "noktus/scene.hpp"

namespace noktus {

/**
 * What a game talks to. A tick describes a scene; the renderer decides how to draw it, and in what order within each pass.
 * Calls between BeginTick and EndTick keep their order; nothing reaches the screen until EndTick. Updates and copies between ticks come after the tick before and before the tick after.
 */
class Renderer {
public:
    static constexpr std::uint32_t kDepthReads = 16; /**< Slots for ReadDepth. */

    virtual ~Renderer() = default;

    virtual TextureId CreateTexture(const TextureDesc &desc) = 0;
    virtual void      UpdateTexture(TextureId texture, std::uint32_t level, const TexelRect &rect, std::span<const std::uint8_t> pixels) = 0;
    virtual void DestroyTexture(TextureId texture) = 0;

    virtual MeshId CreateMesh(std::span<const Vertex3D> vertices, std::span<const std::uint32_t> indices) = 0;
    virtual void   UpdateMesh(MeshId mesh, std::uint32_t first, std::span<const Vertex3D> vertices) = 0;
    virtual void   DestroyMesh(MeshId mesh) = 0;

    /**
     * A mesh its joints move, posed on the GPU: its vertices at rest, each one's weights, each joint's inverse bind (from the mesh's space to the
     * joint's at rest) and each joint's parent among them, -1 for none, a parent coming before its children. Between ticks a joint turns about its
     * parent, so a limb's joints stay together; with no parents given, each turns on its own. Drawn as any mesh is; until it's posed, at rest. None
     * if the weights don't match the vertices or name a joint it hasn't, or the parents don't match the joints or come after them.
     */
    virtual MeshId CreateSkinnedMesh(std::span<const Vertex3D> vertices, std::span<const std::uint32_t> indices, std::span<const SkinWeights> weights,
                                     std::span<const Mat4> inverse_binds, std::span<const std::int32_t> parents = {}) = 0;
    /**
     * Poses a skinned mesh: each joint's matrix, from the joint's space to the mesh's, in the order of its inverse binds; and with morph targets
     * (MorphMesh), up to kMostMorphWeights of them weighed (a target named twice, or none, ignores the pose), added to its rest before its joints
     * move it. As UpdateMesh, it takes its place among the
     * tick's draws, so a mesh drawn twice can be posed twice; between ticks the joints, not the vertices, move from the last pose to this one, each
     * about its parent, and the targets' weights blend. Ignored with the wrong number of joints, a target it hasn't or too many weights, or for a
     * mesh made without a skin.
     */
    virtual void PoseMesh(MeshId mesh, std::span<const Mat4> joints, std::span<const MorphWeight> morphs = {}) = 0;
    /**
     * Gives a skinned mesh morph targets, once, before it's first posed: `targets` sets of an offset a vertex, target by target, each added to its
     * rest positions as much as a pose weighs it (normals stay as they are). Ignored for a mesh made without a skin, one that has targets already,
     * or offsets that aren't a set a vertex for each target.
     */
    virtual void MorphMesh(MeshId mesh, std::span<const Vec3> offsets, std::uint32_t targets) = 0;

    /** Starts a tick, or carries on with one that was never ended. */
    virtual void BeginTick() = 0;
    virtual void EndTick() = 0;

    /** The window's size in pixels from the next tick to end. Surfaces are made again at the new size, with what's in them scaled across. No size at all, or more than the GPU can make, changes nothing. */
    virtual void Resize(std::uint32_t width, std::uint32_t height) = 0;
    /** How the frame sits in the window, from the next tick to end. */
    virtual void SetLayout(const FrameLayout &layout) = 0;

    /** The tick being described doesn't follow from the one before: nothing moves into it. */
    virtual void CutMotion() = 0;
    /** As CutMotion, for its camera alone: its objects still move. */
    virtual void CutCameraMotion() = 0;
    /**
     * Draws the last tick as things stood a part of the way from the tick before: 0 is the tick before, 1 the last tick. Its updates and copies aren't made again,
     * so the textures and surfaces later ticks read keep what the last tick left in them. Does nothing during a tick, or before the first has ended.
     * Motion needs the last tick to have followed on: see CutMotion.
     */
    virtual void DrawBetweenTicks(float moment) = 0;

    virtual void SetCamera(const Camera &camera) = 0;

    /** The light the scene shares from here on, for the mesh draws that follow: see SceneLight. */
    virtual void SetSceneLight(const SceneLight &light) = 0;

    /** Adds a point light to this tick, in the scene of the camera now set: see PointLight. A frame lights the 256 whose reach comes nearest the camera;
     *  past 4096 in a tick, the rest are left out. */
    virtual void AddPointLight(const PointLight &light) = 0;

    /** Adds a contact shadow to this tick, in the scene of the camera now set: see ContactShadow. A frame draws the 16 nearest the camera. */
    virtual void AddContactShadow(const ContactShadow &shadow) = 0;

    /** Adds a glow to this tick, in the scene of the camera now set: see Glow. Past 1024 in a tick, the rest are left out. */
    virtual void AddGlow(const Glow &glow) = 0;
    /** Adds a fire's flame to this tick, drawn where it's given, in the scene of the camera now set: see Fire. Past 256 in a tick, the rest are left
        out. */
    virtual void AddFire(const Fire &fire) = 0;

    /** Gives this tick's sun, in the scene of the camera now set, which is then the scene point lights light too: see Sun. The last given wins. */
    virtual void SetSun(const Sun &sun) = 0;

    /** Makes a surface. DestroyTexture of its SurfaceTexture ends it. */
    virtual SurfaceId Surface(const SurfaceDesc &desc) = 0;
    /** Everything drawn from now on goes to this surface, or to the screen for None. During a tick, throws std::invalid_argument for anything else; between ticks, does nothing. */
    virtual void DrawTo(SurfaceId surface) = 0;
    /** Copies the frame drawn to the screen so far over the whole of a surface. */
    virtual void GrabScreen(SurfaceId surface) = 0;
    /** Copies the scene's depth under this part of the frame over the whole of the surface being drawn to. False if no tick is open, it has no depth of its own, or the GPU can't. */
    virtual bool CopySceneDepth(const Rect &source) = 0;
    /** The texture a surface's picture can be drawn from. */
    virtual TextureId SurfaceTexture(SurfaceId surface) = 0;
    /** The texture holding the last tick's finished picture, for reading. Between ticks, it's the picture the last tick saw as this. */
    virtual TextureId LastFrame() = 0;
    /** Copies a rectangle between textures and surfaces, scaling, even within one, in order with what's drawn. None is the screen, which only holds a picture during a tick. */
    virtual void Blit(TextureId from, const TexelRect &from_rect, TextureId to, const TexelRect &to_rect, Filter filter) = 0;

    /** Everything drawn from now on belongs to this pass. */
    virtual void SetPass(Pass pass) = 0;
    /** What's drawn from now until EndStep is this step, during a tick. Steps don't hold one another: beginning one ends any open, and a tick's end ends it. */
    virtual void BeginStep(Step step) = 0;
    virtual void EndStep() = 0;

    /** Clears the surface being drawn to, or this part of it. */
    virtual void Clear(const Color &color, bool clear_color, float depth, bool clear_depth, const std::optional<Rect> &area = std::nullopt) = 0;
    /** Forgets what shadow volumes have marked, before drawing a new set. */
    virtual void ClearShadowVolumes() = 0;
    /** Lays depth of field and heat haze on the screen as drawn so far: see Focus. */
    virtual void ApplyFocus(const Focus &focus) = 0;
    /** Bends what's been drawn on the screen so far behind each source's rising air, in the scene of the camera now set: see HeatSource. Nearer than a
        source, nothing is bent. */
    virtual void ApplyHeat(std::span<const HeatSource> sources) = 0;
    /** Ends the frame's linear light here, as the interface's coming does: what's drawn on the screen after it is blended on the finished picture, as
        effects tuned to blending in the display's encoding expect. Nothing without the linear scene, or once it has ended. */
    virtual void EndLinearLight() = 0;

    virtual void Draw(const MeshDraw &draw) = 0;
    virtual void Draw(const Draw2D &draw) = 0;
    /** A mesh that lives for this tick alone: cloth, water, anything rebuilt each tick. */
    virtual void Draw(std::span<const Vertex3D> vertices, std::span<const std::uint32_t> indices, const MeshDraw &draw) = 0;

    /**
     * Asks how far away the scene is under this part of the frame, as the tick being described stands now: the farthest depth there, 1 near and 0 far. Drawn on a thread of its own, a tick
     * can't answer before it ends, so the answer comes some ticks later, into this slot, below kDepthReads.
     */
    virtual void ReadDepth(std::uint32_t slot, const Rect &area) = 0;
    /** The latest answer in a slot, if one has come. */
    virtual std::optional<float> DepthResult(std::uint32_t slot) const = 0;

    /** Draws lost so far because a tick asked for more than the renderer holds. */
    virtual std::uint64_t DroppedDraws() const = 0;
};

} // namespace noktus
