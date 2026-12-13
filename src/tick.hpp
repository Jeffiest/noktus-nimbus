#pragma once

#include <cstdint>
#include <optional>
#include <utility>
#include <span>
#include <variant>
#include <vector>

#include "noktus/scene.hpp"
#include "classes.hpp"
#include "noktus/vulkan_renderer.hpp"

namespace noktus {

/**
 * What the game drew and changed in a tick, in order. Plain data with no GPU state. Its updates and copies happen once, when it's first played; drawing it again
 * between ticks skips them, as the renderer's DrawBetweenTicks says.
 */
struct Tick {
    struct DrawTo {
        TextureId target = TextureId::None;
    };
    struct Clear {
        Color               color;
        bool                clear_color = false;
        float               depth = 0.0f;
        bool                clear_depth = false;
        std::optional<Rect> area;
        bool                interface_depth = false; /**< Its depth part clears the interface's own depth, in a pass of the interface. */
    };
    struct ClearShadowVolumes {
        bool interface_depth = false; /**< The stencil to clear is the interface's own, in a pass of the interface. */
    };
    struct Mesh {
        std::uint32_t index = 0; /**< Into meshes. */
    };
    struct Flat {
        std::uint32_t index = 0; /**< Into flats. */
    };
    struct UpdateMesh {
        std::uint32_t index = 0; /**< Into mesh_updates. */
    };
    struct UpdateTexture {
        TextureId     texture = TextureId::None;
        std::uint32_t level = 0;
        TexelRect     rect;
        std::size_t   first_byte = 0; /**< Into pixels. */
    };
    struct Blit {
        TextureId from = TextureId::None;
        TexelRect from_rect;
        TextureId to = TextureId::None;
        TexelRect to_rect;
        Filter    filter = Filter::Linear;
    };
    struct GrabScreen {
        TextureId surface = TextureId::None;
    };
    struct CopySceneDepth {
        Rect source;
    };
    struct ReadDepth {
        std::uint32_t slot = 0;
        Rect          area;
    };
    struct ApplyFocus {
        Focus focus;
    };
    struct ApplyHeat {
        std::uint32_t first = 0;    /**< Into heats. */
        std::uint32_t count = 0;
        std::uint32_t view = 0;     /**< Into views. */
        Mat4          projection{}; /**< Eye to clip. */
    };
    /** Glows, where they were given: each hidden by the scene's depth as it stands here. */
    struct DrawGlows {
        std::uint32_t first = 0; /**< Into glows. */
        std::uint32_t count = 0;
    };
    /** Fires' flames, where they were given: added to the scene as light, each hidden by the scene's depth as it stands here. */
    struct DrawFires {
        std::uint32_t first = 0; /**< Into fires. */
        std::uint32_t count = 0;
    };
    struct EndLinear {};
    using Command = std::variant<DrawTo, Clear, ClearShadowVolumes, Mesh, Flat, UpdateMesh, UpdateTexture, Blit, GrabScreen, CopySceneDepth, ReadDepth, ApplyFocus, ApplyHeat,
                                 DrawGlows, DrawFires, EndLinear>;

    /** What a step touches. Textures are kept sorted, once each. */
    struct StepUse {
        bool                   screen = false;
        bool                   screen_depth = false;
        std::vector<TextureId> textures;
        bool                   operator==(const StepUse &) const = default;
    };
    /** A step over commands first up to end, with what its commands read and write (src/steps). */
    struct StepRecord {
        Step          step = Step::Count;
        std::uint32_t first = 0;
        std::uint32_t end = 0;
        TextureId     target = TextureId::None; /**< What was being drawn to as it began. */
        StepUse       reads;
        StepUse       writes;
    };

    /** New vertices for a mesh, or with joints, a skinned mesh posed: its vertices made on the GPU from them. */
    struct MeshUpdateRecord {
        MeshId        mesh = MeshId::None;
        std::uint32_t first = 0;
        std::uint32_t first_vertex = 0; /**< Into vertices. */
        std::uint32_t vertex_count = 0;
        std::uint32_t first_joint = 0;  /**< Into joints. */
        std::uint32_t joint_count = 0;  /**< 0 for vertices given. */
        std::uint32_t first_morph = 0;  /**< Into morphs: the morph targets the pose weighs. */
        std::uint32_t morph_count = 0;

        bool Posed() const { return joint_count != 0; }
    };

    /** A mesh draw, and where to find what's particular to it. */
    struct MeshRecord {
        MeshDraw      draw;
        bool          grass = false; /**< The ground grass's own draw (Renderer's AddGrass): drawn on the screen alone. */
        SceneLight    scene_light;       /**< The scene's light when it was drawn. */
        Classed       classed;           /**< What kind of surface it is, from the draw alone. */
        bool          interface_target = false; /**< 3D of the interface, drawn into its own target against its own depth. */
        bool          interface_depth = false;  /**< In a pass of the interface, but drawn on the screen: it still tests against the interface's depth. */
        std::uint32_t view = 0;          /**< Into views. */
        Mat4          projection{};      /**< Eye to clip. */
        float         nearness = 0.0f;   /**< How near the eye its mesh's box comes (Nearness). */
        float         depth_key = 0.0f;  /**< Where its box's centre lands in depth, 1 near and 0 far (CentreDepth): blended draws go back to front by it. */
        bool          immediate = false; /**< Its vertices and indices live in this tick. */
        std::uint32_t first_vertex = 0;
        std::uint32_t vertex_count = 0;
        std::uint32_t first_index = 0;
        std::uint32_t index_count = 0;
        Vec3          water_low{1.0f, 1.0f, 1.0f};     /**< Water drawn from what's behind it: its mesh's box, for its plane (planar reflections). */
        Vec3          water_high{-1.0f, -1.0f, -1.0f}; /**< Low past high: none. */
        float         water_near = 0.0f;               /**< And where its box's centre lands in depth, 1 near and 0 far: the nearest water is reflected. */
        Vec3          plant_low{1.0f, 1.0f, 1.0f};     /**< A plant's (foliage, a volume, a thin strand): its mesh's box, so a plant off the screen goes undrawn */
        Vec3          plant_high{-1.0f, -1.0f, -1.0f}; /**< there (OutsideView). Low past high: not a plant, always drawn. */
    };

    /** A 2D draw, its vertices held in flat_vertices. */
    struct FlatRecord {
        Primitive2D   primitive = Primitive2D::Quads;
        Material      material;
        Layer2D       layer = Layer2D::Ui;
        Anchor        anchor;
        bool          follows_interface_size = false;
        bool          over_the_window = false;
        Classed       classed;           /**< What kind of surface it is, from the draw alone. */
        bool          interface_target = false; /**< Drawn into the interface's own target, which is laid over the screen before anything else touches it. */
        bool          interface_depth = false;  /**< In a pass of the interface, but drawn on the screen: it still tests against the interface's depth. */
        bool          of_screen = false;        /**< Drawn from a picture of the screen: the world's, whatever its class. */
        std::int32_t  scene = -1; /**< Into scenes, for a draw standing among the 3D scene. */
        float         depth_key = 0.0f; /**< Its vertices' mean depth, 1 near and 0 far: blended draws go back to front by it. */
        std::uint32_t first_vertex = 0;
        std::uint32_t vertex_count = 0;
    };

    /** A point light, with the camera whose scene it lights. */
    struct PointLightRecord {
        PointLight    light;
        std::uint32_t view = 0;     /**< Into views. */
        Mat4          projection{}; /**< Eye to clip. */
    };
    /** A contact shadow, with the camera whose scene it falls in. */
    struct ContactRecord {
        ContactShadow shadow;
        std::uint32_t view = 0;     /**< Into views. */
        Mat4          projection{}; /**< Eye to clip. */
    };
    /** A glow, with the camera whose scene it's seen in. */
    struct GlowRecord {
        Glow          glow;
        std::uint32_t view = 0;     /**< Into views. */
        Mat4          projection{}; /**< Eye to clip. */
    };
    /** A fire, with the camera whose scene it's seen in. */
    struct FireRecord {
        Fire          fire;
        std::uint32_t view = 0;     /**< Into views. */
        Mat4          projection{}; /**< Eye to clip. */
    };
    /** The camera the meshes around a sprite were drawn with, which carries it along when the camera moves between ticks. */
    struct SpriteScene {
        std::uint32_t view = 0;
        Mat4          projection{};
    };

    static constexpr std::size_t kKeptPixelBytes = 32u << 20; // a load can need far more, once

    std::vector<Command>       commands;
    std::vector<StepRecord>    steps; /**< In order, never overlapping. */
    /** The pass each command was given in, beside commands. None for updates and copies given between ticks, which are no pass's and come before the tick's own drawing. */
    std::vector<std::optional<Pass>> passes;
    std::vector<Mat4>          views; /**< Each camera position once, in the order first seen: a tick's views pair with the last tick's in that order. */
    std::vector<MeshRecord>    meshes;
    std::vector<MeshUpdateRecord> mesh_updates;
    std::vector<FlatRecord>    flats;
    std::vector<SpriteScene>   scenes;
    std::vector<PointLightRecord> point_lights;
    std::vector<HeatSource>       heats;
    std::vector<GlowRecord>       glows;
    std::vector<FireRecord>       fires;
    std::vector<ContactRecord>    contacts;
    /** The sun, with the camera whose scene it lights. */
    struct SunRecord {
        Sun           sun;
        std::uint32_t view = 0;     /**< Into views. */
        Mat4          projection{}; /**< Eye to clip. */
    };
    std::optional<SunRecord> sun;
    Wind                     wind; /**< The scene's (Renderer::SetWind): still if none was given. */
    double                   wind_time = 0.0; /**< The gusts' time at this tick, in seconds: the ticks the game has described, so the grass and what asks Renderer::Gust take the same gusts. */
    bool                     wind_held = false; /**< The gusts' clock stands still this tick (Wind::held): not moved between ticks either. */
    std::optional<Vec3>      player; /**< Where the player stands (Renderer::SetPlayer). */
    std::optional<float>     grass_ceiling; /**< Over it, nothing is the grass's ground (Renderer::SetGrassCeiling). */
    std::vector<Push>        pushes; /**< What presses the grass aside (Renderer::AddPush). */
    std::vector<Vertex3D>      vertices;
    std::vector<Mat4>          joints; /**< Skinned meshes' poses, each joint's matrix. */
    std::vector<MorphWeight>   morphs; /**< And the morph targets they weigh. */
    std::vector<std::uint32_t> indices;
    std::vector<Vertex2D>      flat_vertices;
    std::vector<std::uint8_t>  pixels;
    /** The window as it should be before this tick is played. */
    struct Reshape {
        std::uint32_t width = 0;  // the picture's, the window's times the render scale
        std::uint32_t height = 0;
        FrameFit      fit = FrameFit::Fill;
        std::uint32_t window_width = 0; // what it's shown at, and read back at
        std::uint32_t window_height = 0;
    };
    FrameLayout                layout;
    std::optional<Reshape>     reshape;
    std::vector<TextureId>     retire_textures; /**< No tick after this one uses these, so they go once it's played. */
    std::vector<MeshId>        retire_meshes;
    bool                       forget_places = false; /**< Forget which objects are drawn in several places, before linking this tick. */
    bool                       cut = false;        /**< Doesn't follow from the tick before: nothing moves into it. */
    bool                       camera_cut = false; /**< Its camera doesn't, though its objects do. */
    std::uint64_t              serial = 0;         /**< Which tick it is, counted as each is first played: a frame tells by it what the frame before played. */

    /** Empties it, keeping the memory for the next tick, unless a load made its pixels far larger than a tick needs. */
    void Reset() {
        commands.clear();
        steps.clear();
        passes.clear();
        views.clear();
        meshes.clear();
        mesh_updates.clear();
        flats.clear();
        scenes.clear();
        point_lights.clear();
        heats.clear();
        glows.clear();
        fires.clear();
        contacts.clear();
        sun.reset();
        wind = {};
        player.reset();
        pushes.clear();
        vertices.clear();
        joints.clear();
        morphs.clear();
        indices.clear();
        flat_vertices.clear();
        pixels.clear();
        reshape.reset();
        retire_textures.clear();
        retire_meshes.clear();
        forget_places = false;
        cut = false;
        camera_cut = false;
        if (pixels.capacity() > 2 * kKeptPixelBytes) { // a vector can overshoot what it holds by double
            pixels.shrink_to_fit();
        }
    }

    void Record(Command command, std::optional<Pass> pass) {
        commands.push_back(std::move(command));
        passes.push_back(pass);
    }

    /** A camera position's place in views, added if it's new. */
    std::uint32_t ViewIndex(const Mat4 &view) {
        for (std::size_t i = views.size(); i-- > 0;) {
            if (views[i] == view) {
                return static_cast<std::uint32_t>(i);
            }
        }
        views.push_back(view);
        return static_cast<std::uint32_t>(views.size() - 1);
    }

    std::span<const Vertex3D> Vertices(std::uint32_t first, std::uint32_t count) const { return std::span(vertices).subspan(first, count); }
    std::span<const Mat4>     Joints(const MeshUpdateRecord &update) const { return std::span(joints).subspan(update.first_joint, update.joint_count); }
    std::span<const MorphWeight> Morphs(const MeshUpdateRecord &update) const { return std::span(morphs).subspan(update.first_morph, update.morph_count); }
    std::span<const std::uint32_t> Indices(const MeshRecord &record) const { return std::span(indices).subspan(record.first_index, record.index_count); }
    std::span<const Vertex2D> FlatVertices(const FlatRecord &record) const { return std::span(flat_vertices).subspan(record.first_vertex, record.vertex_count); }
};

/**
 * A tick's draws and blits as runs in one pass each, in order, into stretches. What was given between ticks isn't counted, nor the ground grass's
 * draws, which the renderer adds of itself rather than being given.
 */
inline void PassStretches(const Tick &tick, std::vector<PassStretch> &stretches) {
    stretches.clear();
    const auto own = [&](const Tick::Command &command) {
        const Tick::Mesh *mesh = std::get_if<Tick::Mesh>(&command);
        return mesh != nullptr && mesh->index < tick.meshes.size() && tick.meshes[mesh->index].grass;
    };
    for (std::size_t i = 0; i < tick.commands.size(); i++) {
        const bool draw = (std::holds_alternative<Tick::Mesh>(tick.commands[i]) && !own(tick.commands[i])) ||
                          std::holds_alternative<Tick::Flat>(tick.commands[i]);
        const bool copy = std::holds_alternative<Tick::Blit>(tick.commands[i]);
        if ((!draw && !copy) || !tick.passes[i]) {
            continue;
        }
        if (stretches.empty() || stretches.back().pass != *tick.passes[i]) {
            stretches.push_back({.pass = *tick.passes[i]});
        }
        stretches.back().draws += draw ? 1 : 0;
        stretches.back().copies += copy ? 1 : 0;
    }
}

} // namespace noktus
