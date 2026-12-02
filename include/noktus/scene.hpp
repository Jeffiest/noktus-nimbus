#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

#include "noktus/material.hpp"

namespace noktus {

/** The stages of a frame, in the words of what's drawn. */
enum class Pass : std::uint8_t {
    TextureAnimation,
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

/**
 * A step a frame takes partway through that reads what's been drawn so far: a node of the frame's graph. The renderer learns what each reads and writes from what
 * it does, so a later version can replace one (water reading the scene instead of grabbing it) without the others moving.
 */
enum class Step : std::uint8_t {
    Water,        /**< The frame copied for water to show, and water drawn from it. */
    DepthOfField, /**< The frame blurred and laid back beyond a depth. */
    Haze,         /**< Depth of field's wobbling kind, the towns' heat haze. */
    DepthReads,   /**< The frame's depth read at points, as the lens flare does. */
    Count,
};

/** Where a 2D draw belongs on screen. The renderer never works this out from a draw's shape. */
enum class Layer2D : std::uint8_t {
    World,  /**< Among the 3D scene, and placed by it. */
    Ui,     /**< Interface: follows the interface size, and stays where it's put. */
    Window, /**< Reaches the window's edges, past the frame. */
    Cover,  /**< A full-frame picture, stretched to fill the window. */
};

/** How the window's edges pull an interface draw towards them, on wide windows: -1 left or top, 1 right or bottom. */
struct Anchor {
    int   x = 0;
    int   y = 0;
    float max_aspect = 0.0f;  /**< Above 0, the edges are those of a centred area no wider than this, so a layout made for that width stays together. */
    bool  moves_clip = false; /**< Its clip moves with it. */
};

/** How the frame sits in the window. */
enum class FrameFit : std::uint8_t {
    Fill,      /**< The frame keeps its place, and the scene and what covers the frame fill the window. */
    Letterbox, /**< Everything stays in the frame. */
};

struct FrameLayout {
    FrameFit fit = FrameFit::Fill;
    float    interface_scale = 1.0f; /**< Interface draws, scaled about the frame's centre. */
};

inline constexpr int kMaxDirectionalLights = 4;

struct DirectionalLight {
    Vec3  direction; /**< The way the light travels. */
    Color color;
    bool  shadowed = false; /**< It's the sun's or moon's light (see Sun): what casts a shadow takes it away from what lies behind. */
};

/**
 * The light that casts shadows in a tick, the sun's or the moon's, given in the camera whose scene it lights (as point lights are). A lit mesh of that
 * scene loses each of its lights marked shadowed where a mesh that casts a shadow stands between it and the sun, softly, out to the shadow distance;
 * its ambient and other lights stay. Without a sun, nothing is shadowed.
 */
struct Sun {
    Vec3  direction;         /**< The way its light travels. */
    float distance = 0.0f;   /**< How far from the eye shadows reach (as fog's distances are, a point's w once projected); 0 or less is none. */
    bool  world_casts = true; /**< Whether the world's own surfaces cast in it (MeshDraw::casts_shadow), as outdoors, and not only what stands and moves
                                   in it, as in a room whose furniture casts nothing: where they don't, ambient occlusion takes its light as any other's. */
};

/** Fog's strength at a depth: offset + scale / depth, held between minimum and maximum. 1 is clear, 0 all fog. */
struct Fog {
    Color color;
    float offset = 1.0f;
    float scale = 0.0f;
    float minimum = 0.0f;
    float maximum = 1.0f;
};

/**
 * Light the whole scene shares in a tick, beside each draw's own (Lighting): which way is up, so that a draw's ambient comes more from the sky above than
 * from the ground below, as light outdoors does, and each light is as bright on the ground as the draw's light says (with linear light).
 */
struct SceneLight {
    Vec3  up = {0.0f, 0.0f, 0.0f}; /**< Up in the world. None, and the ambient falls alike from every side. */
    float ground = 1.0f;           /**< The ambient from below, as a share of that from above: 1 alike, less for ground darker than the sky. A surface facing up or
                                        sideways gets the draw's ambient whatever the share; one facing down less, to this share. */
};

/**
 * A small light with a place in the world, as a fire or a lamp is: it lights lit meshes near it in linear light, falling off as light does, with the square of
 * the distance, to nothing at its range. It lights the scene the camera stood in when it was given, and moves between ticks as meshes do, by its key.
 */
struct PointLight {
    ObjectKey key = ObjectKey::None; /**< Who this is from tick to tick: one light keeps one key. None, and it's drawn where this tick put it. */
    Vec3      position;              /**< In the world. */
    Color     color;                 /**< Its intensity in linear light, as the light it gives a surface facing it squarely one unit away. */
    float     range = 0.0f;          /**< Past this distance it gives nothing, its light easing to nothing on the way there. */
    float     size = 1.0f;           /**< The light's own size: nearer than this, it gives no more than here, as a flame or a bulb isn't a point. */
};

/** The bright heart of a flame or a lamp, seen: light past white where it burns, which bloom spreads into the glow around it. What stands in front of
 *  it hides it. Drawn only with linear light and bloom (VulkanHost::linear, bloom), as the light it gives is a PointLight's. */
struct Glow {
    Vec3  position; /**< In the world: its middle. */
    Color color;    /**< In linear light, at its middle, falling away as glare does to nothing at its edge; past 1 it blooms. */
    float size = 1.0f; /**< Its radius, in the world's units. */
    float seen_through = 0.0f; /**< How far in front of its middle, towards the eye, what stands there still doesn't hide it: a lamp's own glass and
                                    housing, the flame's own body. Never less than its size. */
};

/** A fire's flame, drawn by the renderer from where it burns and how big it is (step 11, the owner's decision of 2026-11-18), in place of the game's
 *  sprites: a tongue of light, its heart past white for bloom, generated, with none of the game's art. Its light on what's around, its glow and its
 *  heat are given apart (AddPointLight, AddGlow, ApplyHeat). Drawn only on the linear scene (VulkanHost::linear). */
struct Fire {
    ObjectKey key = ObjectKey::None; /**< Who it is from tick to tick: its flicker is its own. None, and it flickers as any other. */
    Vec3      position;              /**< In the world: its flame's foot. */
    float     height = 1.0f;         /**< How tall its flame stands, in the world's units, straight up the screen. */
    float     width = 0.5f;          /**< How wide its flame is at its widest, likewise. */
    Color     light;                 /**< In linear light: what its heart gives, the flame's own colours times this. */
    float     fog = 1.0f;            /**< How much of it the fog leaves: 1 all, 0 none. */
    float     seen_through = 0.0f;   /**< How far in front of its foot, towards the eye, what stands there still doesn't hide it: its own torch's cup. */
    float     glow = 0.0f;           /**< How much of its light it gives off round about, from its own shape as it flickers, for bloom to spread (with
                                          VulkanHost::bloom): the flame itself glowing, as a lamp's or torch's does, rather than a glow beside it. 0, only
                                          what's past white blooms. */
    float     calm = 0.0f;           /**< How calmly it burns: 0 a torch's or brazier's, torn into tongues and swaying; 1 a candle's, a steady teardrop,
                                          hottest low in its heart, flickering a little. */
    Color     hue = {0.0f, 0.0f, 0.0f, 0.0f}; /**< A fire of another colour than fire's (a magic one): in linear light, its brightest channel 1, the colour
                                          it burns where it thins, white at its hottest. Nothing (all 0), fire's own: dark red through orange to white-yellow. */
};

/** A soft darkening on the ground where something stands, which holds it to the ground whatever the light (a contact shadow, as games keep beside
 *  real shadows where those aren't drawn): what's lit near it gets less of the ambient and the scene's lights, the most right under it, as from a
 *  squat ellipsoid standing there, and none on characters (Pass::Characters), nor where the sun's shadow map reaches, what stands there casting its
 *  real shadow (it fades in over the shadows' last tenth, past their distance). Drawn only on the linear scene (VulkanHost::linear), in the scene the point lights light. */
struct ContactShadow {
    ObjectKey key = ObjectKey::None; /**< Who this is from tick to tick, so it moves between ticks with what stands there. None, and it's drawn where this
                                          tick put it. */
    Vec3      position;              /**< In the world: where it stands on the ground, the middle of its feet. */
    Vec3      up = {0.0f, 1.0f, 0.0f}; /**< The world's up. */
    float     radius = 1.0f;         /**< How far round it reaches, along the ground; it reaches seven tenths as far up and down. */
    float     strength = 0.5f;       /**< The share of the light it takes right under it, 0 to 1. */
};

/** Hot air rising over something burning, which bends what's seen through it. */
struct HeatSource {
    Vec3  position;        /**< In the world: where the heat rises from, the foot of the flame. */
    float radius = 1.0f;   /**< How far the rising air reaches each side. */
    float height = 1.0f;   /**< How far up it rises before it's still. */
    float strength = 1.0f; /**< How much it bends what's behind: 1 is a torch's. */
};

/** The light something is in. Ambient is the floor nothing falls below. */
struct Lighting {
    Color                                               ambient;
    std::array<DirectionalLight, kMaxDirectionalLights> lights;
    int                                                 light_count = 0;
    Fog                                                 fog;
};

/**
 * Depth of field and heat haze, laid on what's been drawn on the screen so far: drawn before the characters, they stay sharp and still. Distances are the eye's,
 * as fog's are (a point's w once projected).
 */
struct Focus {
    float near = 0.0f;        /**< Beyond this, a first blur begins... */
    float near_band = 0.0f;   /**< ...reaching near_blur this much further on. */
    float near_blur = 0.0f;   /**< 0 to 1: how much of the first blur is mixed in. */
    float near_spread = 0.0f; /**< How far the first blur spreads, a Gaussian's deviation as a share of the frame's height. 0, or less, is the
                                   least there is: the picture at half size. */
    float far = 0.0f;         /**< Beyond this, a second, wider blur is laid over the first... */
    float far_band = 0.0f;    /**< ...reaching far_blur this much further on. */
    float far_blur = 0.0f;    /**< 0 to 1: how much of the second blur is mixed in, over what the first left. */
    float far_spread = 0.0f;  /**< As near_spread, for the second blur: at least near_spread. */
    float haze = 0.0f;        /**< Heat haze: the most it bends what's behind it, as a share of the frame's height. 0 is none. */
    float haze_start = 0.0f;  /**< Nearer than this, no haze... */
    float haze_end = 0.0f;    /**< ...and all of it from here on. */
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
    float occlusion = 1.0f; /**< How much of the sky it sees from its surroundings, baked (1 open): drawn with MeshDraw::vertex_occlusion. */
};

/**
 * Which joints move a skinned mesh's vertex, and by how much: up to eight, a weight of 0 standing for none. Weights below 1 in all leave the rest
 * at the vertex's place at rest, as an unweighted vertex stays.
 */
struct SkinWeights {
    std::array<std::uint16_t, 8> joints{};
    std::array<float, 8>         weights{};
};

/** One of a mesh's morph targets and how much of it a pose takes (Renderer::MorphMesh, PoseMesh). */
struct MorphWeight {
    std::uint32_t target = 0;
    float         weight = 0.0f;
};

/** How many morph targets a pose can weigh at once: a pose between two keys (a frame between ticks blends two poses, four at most). */
inline constexpr std::size_t kMostMorphWeights = 2;

struct Vertex2D {
    float x = 0.0f;
    float y = 0.0f;
    float depth = 0.0f; /**< 1 near, 0 far, for 2D placed among the scene. */
    float u = 0.0f;
    float v = 0.0f;
    float fog = 1.0f; /**< 1 clear, 0 all fog. */
    Color color;
};

/** Where a mesh's texture coordinates come from. */
enum class UvSource : std::uint8_t {
    Mesh,   /**< Its vertices. */
    Screen, /**< Where each point lands on screen. */
    World,  /**< Its world position, across map cells: see MeshDraw::world_u and world_v. */
};

/** One object drawn this tick. Lights can differ from object to object, so each draw carries the light it's in. */
struct MeshDraw {
    MeshId        mesh = MeshId::None;
    ObjectKey     key = ObjectKey::None;  /**< Who this is from tick to tick. Several draws can share one: an object's parts, or one model placed many times. */
    bool          still = false;          /**< Between ticks, stays where this tick put it. */
    float         jump_distance = std::numeric_limits<float>::infinity(); /**< Moving further than this in a tick is a jump, shown at once. */
    bool          vertices_move = false;  /**< Its vertices are the same points from tick to tick, so they move between ticks too. */
    bool          rebuilt = false;        /**< Its vertices are made anew each tick, and aren't the same points from one to the next. Between ticks it keeps this tick's shape and turn, and only moves with its object. */
    Mat4          transform{};  /**< Object to world. */
    Mat4          local{};      /**< Applied before transform: fixed adjustments to the object. */
    Mat4          projection{}; /**< Applied after transform: flattens an object onto a plane, as a cast shadow. */
    Material      material;
    Lighting      lighting;
    Color         ambient_tint;           /**< What the ambient light is multiplied by, apart from Material::tint. */
    float         opacity = 1.0f;         /**< Fades the object whole. Not a kind of light. */
    bool          vertex_colors = false;  /**< Whether its vertices' colours count. */
    bool          point_lit = true;       /**< Whether point lights reach it, when it's lit: off for surfaces whose light is painted in, so they aren't lit twice. */
    bool          casts_shadow = false;   /**< Whether it casts a shadow from the sun (see Sun), when it's solid or a cutout in the sun's scene. */
    Vec3          cast_up{};              /**< With casts_shadow: where it isn't zero (a unit direction in the world), only its parts up to cast_height along
                                               it cast, so a room's ceilings and overhangs don't shade its floor while what stands under them does. */
    float         cast_height = 0.0f;
    bool          shadow_only = false;    /**< Drawn into the sun's shadows alone (with casts_shadow), and nowhere else: not on the screen, in a reflection or
                                               in ambient occlusion. For what stands out of view whose shadow falls into it. */
    UvSource      uv_source = UvSource::Mesh;
    bool          refracts = false;       /**< Water: drawn from what's behind it on the screen, a copy of the screen as drawn so far, sampled where each point lands shifted by its uv
                                               (as UvSource::Screen), and never from anything nearer than itself. Its own texture isn't used. */
    TextureId     water_pattern = TextureId::None; /**< With refracts, unlit: real water whose surface carries this texture at its vertices' uvs (UvSource::Mesh), as
                                                        a river's scrolling texture: laid over the water at a share, its brightness's slope bending what's seen
                                                        through it, so it still flows. Where water can't be drawn from the screen, the texture as it is. */
    /**
     * Lit: a normal map tilting the surface's normal at each pixel (tangent space, green towards +v, down the picture, as DirectX's), at its uvs times
     * detail_tiles, tilted by detail_strength (0 flat, 1 as the map says). None: the surface's own normal. A surface-detail prototype
     * (roadmap: the owner's side-by-side), which a material's own normal map replaces once one is chosen.
     */
    TextureId            detail_normal = TextureId::None;
    /** Lit: a map of how much of the ambient light reaches each texel (red, 1 all of it), at the same uvs: creases and the gaps between boards. */
    TextureId            detail_occlusion = TextureId::None;
    float                detail_strength = 1.0f;
    float                detail_tiles = 1.0f;
    /** Lit: its vertices' occlusion (Vertex3D::occlusion) takes its ambient down, with VulkanHost::ambient_occlusion on. */
    bool                 vertex_occlusion = false;
    std::array<float, 4> world_u{};
    std::array<float, 4> world_v{};
    std::uint32_t first_index = 0;
    std::uint32_t index_count = 0;
};

enum class Primitive2D : std::uint8_t { Triangles, TriangleStrip, TriangleFan, Quads, Lines, LineStrip };

/**
 * How a texture's pixels come: RGBA, 8 bits a channel; or compressed in blocks of four by four, BC4 one channel in 8 bytes a block, BC5 two
 * channels in 16 (a normal map's x and y). A compressed texture's updates start on a block and are whole blocks, but where a level's edge
 * ends one; its blocks come in rows, top first. On a GPU without BC formats they're unpacked to RGBA as they come (BC4 into red, BC5 into
 * red and green, the rest 0 and opaque).
 */
enum class TextureFormat : std::uint8_t { Rgba8, Bc4, Bc5 };

/** A texture. Its name is how recipes find it, so it stays the same from run to run. Pixels are RGBA, 8 bits a channel, but as `format` says. */
struct TextureDesc {
    const char   *name = "";
    std::uint32_t width = 0; /**< In pixels: the size UpdateTexture's rectangles and pixels are given in. */
    std::uint32_t height = 0;
    std::uint32_t levels = 1; /**< Mip levels. */
    bool          has_alpha = true;
    /**
     * The size draws and copies address it at, in texels, when it has more pixels than that: a picture redrawn at twice the detail takes the
     * same u and v and copy rectangles as the one it replaces. 0 for its own width or height.
     */
    std::uint32_t logical_width = 0;
    std::uint32_t logical_height = 0;
    TextureFormat format = TextureFormat::Rgba8;
};

/** A rectangle of texels. */
struct TexelRect {
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

/** A surface: depth of field, water and frame copies draw into these. */
struct SurfaceDesc {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    bool          has_alpha = true;
    bool          shares_scene_depth = false; /**< Draws here test against the scene's depth. */
    bool          follows_window = false;     /**< Shows past the frame on a wide window, as the screen does. */
};

/** One 2D draw this tick. */
struct Draw2D {
    Primitive2D               primitive = Primitive2D::Quads;
    std::span<const Vertex2D> vertices;
    Material                  material;
    Layer2D                   layer = Layer2D::Ui;
    Anchor                    anchor;
    bool                      follows_interface_size = false; /**< Scales with FrameLayout::interface_scale, on the screen. */
    bool                      over_the_window = false;        /**< Not part of the game's picture, so a letterbox doesn't hold it in: an FPS counter in the window's corner. */
};

} // namespace noktus
