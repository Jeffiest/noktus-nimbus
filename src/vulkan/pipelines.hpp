#pragma once

#include <vulkan/vulkan.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <filesystem>
#include <span>
#include <cstdint>
#include <map>
#include <tuple>

#include "noktus/material.hpp"
#include "noktus/vulkan_renderer.hpp"

namespace noktus {

constexpr VkDeviceSize kObjectStride = 768;

// Beside the scene when motion is asked for (VulkanHost::motion): where each pixel was in the frame shown before less where it is, in fractions of the
// image, and how little its history counts.
constexpr VkFormat kMotionFormat = VK_FORMAT_R16G16_SFLOAT;
constexpr VkFormat kReactiveFormat = VK_FORMAT_R8_UNORM;

/** What a draw does to motion and reactive. None draws where there are none: surfaces, the interface's target, or without motion. */
/** Foliage's depth pre-pass (renderer's Play): its depth alone, alpha tested, then its colour tested against it before it's lit. */
enum class Prepass : std::uint8_t {
    None,
    Depth,  /**< draw2d.frag's DEPTH_ONLY: the alpha test alone. */
    Colour, /**< draw2d.frag's EARLY: tested against the depth before it's lit. */
};

enum class MotionRole : std::uint8_t {
    None,
    Writes,   /**< Replaces both: the surface seen there now. */
    Keeps,    /**< Touches neither, leaving the surface under it. */
    Reactive, /**< Raises reactive to what it covers, leaving motion. */
};

// What 2D's shaders take: position in clip space, uv normalised.
struct GpuVertex {
    float x, y, z, u, v, r, g, b, a, fog;
};

struct GpuVertex3D {
    float px, py, pz, nx, ny, nz, u, v, r, g, b, a, occlusion;
};

// Matches skin.comp's Constants: its vertices, and the morph targets the pose weighs (MorphMesh): which, how much, how many.
struct SkinConstants {
    std::uint32_t vertex_count = 0;
    std::uint32_t morph_count = 0;
    std::uint32_t padding[2] = {};
    std::uint32_t morph_targets[4] = {};
    float         morph_weights[4] = {};
};

// Matches skin.comp's Influence: eight joints, two to a word, and their weights.
struct GpuInfluence {
    std::uint32_t joints[4] = {};
    float         first[4] = {};
    float         second[4] = {};
};

// Matches skin.comp's Joint: the joint's pose times its inverse bind, and the inverse transpose of its turn, by columns.
struct GpuJoint {
    float skin[16];
    float normal[3][4];
};

// Matches mesh.vert's Object.
struct ObjectConstants {
    float         mvp[16];
    float         normal_axes[3][4];
    float         light_direction[4][4];
    float         light_color[4][4];
    float         ambient[4];
    float         tint[4];
    float         ambient_tint[4];
    float         fog[4];
    float         world_u[4];
    float         world_v[4];
    float         pixel[2];
    std::uint32_t flags;
    std::uint32_t light_count;
    float         previous_mvp[16]; // the frame shown before's object to clip
    float         hemisphere[4];    // SceneLight: up, then the ground's share of the ambient
    float         linear_ambient[4];   // the ambient in linear light (the mesh fragment shader's LinearLight), worked out once per draw
    float         linear_light[4][4];  // each light's intensity in linear light, likewise
    float         detail[4];           // with kObjectDetail: the normal map's strength, then how many times it repeats over the uvs
    float         sway_now[4];         // with kObjectSway: how far its top goes now, in the object; the height it sways from
    float         sway_before[4];      // the frame before's; how tall it is above that
    float         sway_more[4];        // the wind's time now and the frame before, seconds; its flutter now and the frame before, in the object
    float         surface[4];          // with kObjectSpecular: its highlights' strength, its roughness; then its lift (MeshDraw::lift)
};
static_assert(sizeof(ObjectConstants) <= kObjectStride);

constexpr std::uint32_t kObjectLit = 1;
constexpr std::uint32_t kObjectVertexColors = 2;
constexpr std::uint32_t kObjectFogged = 4;
constexpr std::uint32_t kObjectTextured = 8;
constexpr std::uint32_t kObjectScreenUv = 16;
constexpr std::uint32_t kObjectWorldUv = 32;
constexpr std::uint32_t kObjectSway = 524288;            // swayed by the wind (MeshDraw::sway, mesh.vert's Swayed)
constexpr std::uint32_t kObjectSpecular = 2097152;        // lit, in the scene: each light's highlight off it (MeshDraw::specular)
constexpr std::uint32_t kObjectRoughnessMap = 4194304;    // and its occlusion map's green is its roughness (MeshDraw::roughness_map)
constexpr std::uint32_t kObjectSwayLeaves = 8388608;      // swayed, its leaves strips each moving of themselves (MeshDraw::Sway::leaves)
constexpr std::uint32_t kObjectSwayStrands = 16777216;    // swayed, a strand's leaves each moving along its normal (MeshDraw::Sway::strand_cells)
constexpr std::uint32_t kObjectEdgeNoise = 33554432;      // a ground's band over its neighbour's, its line wandering (MeshDraw::edge_noise)
constexpr std::uint32_t kObjectEdgeNoiseLow = 67108864;   // and it's the side that reaches further where the noise is low
constexpr std::uint32_t kObjectVolume = 1048576;         // lit as foliage, a volume of leaves (MeshDraw::volume): more of the occlusion
constexpr std::uint32_t kObjectPathDepth = 262144;       // and its place in the eye's space is known (mesh.vert's v_eye): seen with depth
constexpr std::uint32_t kObjectPath = 131072;            // a path's ground (MeshDraw::path_map, binding 12): seen with depth, its edge soft
constexpr std::uint32_t kObjectFoliage = 65536;          // lit, a plant's leaves (MeshDraw::foliage): light wraps round and through them
constexpr std::uint32_t kObjectVertexOcclusion = 32768; // lit, its vertices' baked occlusion (MeshDraw::vertex_occlusion) taking its ambient down
constexpr std::uint32_t kObjectDetailOcclusion = 16384; // lit, with an occlusion map (MeshDraw::detail_occlusion, binding 10) taking its ambient down
constexpr std::uint32_t kObjectDetail = 8192;   // lit, with a normal map (MeshDraw::detail_normal, binding 9) tilting its normal at each pixel
constexpr std::uint32_t kObjectWaterPattern = 4096; // water (kObjectWater) with a pattern of its own (MeshDraw::water_pattern): its uvs are the pattern's
constexpr std::uint32_t kObjectContact = 2048;   // lit, in the scene, and not a character's: the contact shadows darken it
constexpr std::uint32_t kObjectOccluded = 1024;  // lit, of the camera the frame's ambient occlusion was made from (RenderOcclusion)
constexpr std::uint32_t kObjectInScene = 64;      // in the scene the point lights and the sun light (lights.glsl): its eye position is worked out, and the sun's shadow falls on it
constexpr std::uint32_t kObjectPointLights = 128; // and the point lights of its cluster add
constexpr std::uint32_t kObjectClipped = 512;     // drawn into water's reflection: what's below the water's plane isn't drawn. The plane, in the object's own
                                                  // space, is previous_mvp's first column: drawn into a surface, it has no motion to need it
constexpr std::uint32_t kObjectWater = 256;       // unlit water drawn from what's behind it: normal_axes and world_u.yzw place it in the world in metres, world_u.x is the time in seconds, world_v the frame on the target

// Point lights (lights.glsl), clustered: the view split into a grid of tiles across and slices in depth, each cell holding the lights that reach into it.
constexpr std::uint32_t kMostContacts = 16;            // contact shadows a frame draws: the nearest the camera (every lit pixel tests each)
constexpr std::uint32_t kMostPointLights = 256;       // that a frame lights: the nearest the camera
constexpr std::uint32_t kMostGivenPointLights = 4096; // that a tick takes
constexpr std::size_t   kMostGivenContacts = 1024;    // contact shadows a tick takes
constexpr std::size_t   kMostHeats = 256;            // heat sources a tick takes
constexpr std::size_t   kMostGlows = 1024;           // glows a tick takes
constexpr std::size_t   kMostFires = 256;            // fires a tick takes
constexpr std::uint32_t kClusterTilesX = 16;
constexpr std::uint32_t kClusterTilesY = 9;
constexpr std::uint32_t kClusterSlices = 24;
constexpr std::uint32_t kClusterCount = kClusterTilesX * kClusterTilesY * kClusterSlices;
constexpr std::uint32_t kClusterStride = 32; // a cell's count, then up to 31 lights
// The point lights' buffer begins with this, then each light as two vec4 (its eye position and range, its colour and size squared), then the cells.
struct PointLightHeader {
    float         projection[16];         // the scene's eye to clip
    float         inverse_projection[16]; // its clip to eye
    float         view[16];               // its world to eye, as this frame stands: what turns a normal into the eye's space
    float         shadow[3][16];          // the sun's, a cascade each (kMostCascades): eye to each cascade's clip (x and y -1 to 1, depth 0 to 1 along the light)
    float         shadow_far[4];          // where each cascade ends, in eye distance (clip w); the last, where shadows end
    float         shadow_texel[4];        // each cascade's texel, in world units
    float         near;                   // where the first slice begins, in eye distance (clip w)
    float         slice_scale;            // slices per unit of log(distance / near)
    std::uint32_t count;                  // lights
    std::uint32_t shadows;                // 1 when the sun casts shadows this frame
    std::uint32_t contacts;               // contact shadows, at kContactsOffset
    std::uint32_t world_casts;            // 1 when the world's own surfaces cast into the sun's shadows (Sun::world_casts)
    std::uint32_t unused[2];
    float         up[4];                  // the world's up in the eye's space, for the contact shadows
};
static_assert(sizeof(PointLightHeader) % 16 == 0, "lights.glsl's lights follow it on a vec4's boundary");
// The sun's shadow map: each cascade this many texels across.
constexpr std::uint32_t kShadowSize = 2048; // unless the host asks for another (VulkanHost::shadow_map_size)
constexpr std::uint32_t kLeastShadowSize = 512;
constexpr std::uint32_t kMostShadowSize = 4096;  // every Vulkan GPU makes images this large
// A shadow caster's constants (shadow.vert, shadow.frag).
struct ShadowConstants {
    float         clip[16];
    float         alpha_reference;
    std::uint32_t flags;
    float         missing_alpha; // the alpha that stands in where the texture's doesn't count, as on the screen
    float         opacity;       // the draw's own
    float         cut[4];        // with clip distances (shadow.vert's CUT): in the object, the plane above which nothing casts; zero, none
    float         sway[4];       // with kShadowSway: how far its top goes, in the object; the height it sways from
    float         sway_shape[4]; // how tall it is above that; its flutter; the wind's time, seconds
};
static_assert(sizeof(ShadowConstants) <= 128); // the push constants every GPU has
constexpr std::uint32_t kShadowCutout = 1;         // casts only where its alpha passes
constexpr std::uint32_t kShadowVertexAlpha = 2;    // its vertices' alpha counts
constexpr std::uint32_t kShadowNoTextureAlpha = 4; // its texture's alpha doesn't: missing_alpha stands in
constexpr std::uint32_t kShadowBlackIsClear = 8;   // and black texels are clear
constexpr std::uint32_t kShadowCharacter = 16;     // ambient occlusion's depth: a character, marked in its mask
constexpr std::uint32_t kShadowKeepCoverage = 32;  // a cutout keeps its coverage at a distance, as on the screen (kKeepCoverage)
constexpr std::uint32_t kShadowSway = 64;          // swayed by the wind, as on the screen (kObjectSway)
constexpr std::uint32_t kShadowSwayLeaves = 128;   // its leaves each moving of themselves, as on the screen (kObjectSwayLeaves)
constexpr std::uint32_t kShadowSwayStrands = 256;  // a strand's leaves each moving along its normal, as on the screen (kObjectSwayStrands)

// The ground grass grows from, drawn from above (ground_map.vert, ground_map.frag): its colour, and the grass's height in alpha.
constexpr VkFormat kGroundFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
struct GroundMapConstants {
    float         clip[16];
    float         tint[4];
    float         scale[4]; // the map's half width, the heights its depth spans, the grass's height here in metres, a cutout's alpha reference
    std::uint32_t flags[4];
};
constexpr std::uint32_t kGroundCutout = 1;
constexpr std::uint32_t kGroundVertexColors = 2;
constexpr std::uint32_t kGroundNoTextureAlpha = 4;
constexpr std::uint32_t kGroundBlackIsClear = 8;
constexpr std::uint32_t kGroundPath = 32; // a path (MeshDraw::path_map, binding 2): its dirt where it covers at least half (path.glsl)
constexpr std::uint32_t kGroundPeel = 16; // a layer beneath another: only what lies tint[3] (of the depth's span) below the layer above
// Ground grass's blades from one level of that map (grass.comp's Level, std140): a uniform buffer, kGrassLevelBytes apart.
struct GrassLevel {
    float         view_clip[16];
    float         eye[4];
    float         map[4];     // the level's middle, x and z; its half width; a texel's width
    float         heights[4]; // its top, the heights its depth spans; the world's units in a metre; how far the grass stays whole
    float         range[4];   // blades from this distance, to this; sinking from this; blades a texel within the whole distance
    float         wind[4];    // the way it blows, x and z; how hard now, and the frame before
    float         times[4];   // seconds now, and the frame before; the shelter map's top and span
    float         shelter[4]; // its middle, x and z; its half width; 1 where there's one
    std::uint32_t counts[4];  // at most; a texel at most; 1 thin blades, 0 cards
    float         player[4] = {}; // where the player stands; 1 where there's one
    float         zones[4] = {};  // within this of the player (or the camera) all there; handed over to cards across this; a pixel's angle
    float         gusts[4] = {};  // their strength (a standard deviation of the mean wind); metres a second they're carried; the field's size, metres
    float         trail[4] = {};  // where the grass is pressed (trail.comp), this tick's: its middle, x and z; its half width; 1 where there's one
    float         trail_before[4] = {}; // and the tick before's, for where the grass stood the frame before
};
constexpr VkDeviceSize kGrassLevelBytes = 512; // a multiple of minUniformBufferOffsetAlignment, which is at most 256
static_assert(sizeof(GrassLevel) <= kGrassLevelBytes && sizeof(GroundMapConstants) <= 128);
// Where the grass is pressed aside (trail.comp): the head of its storage buffer, the pushes after it, two vec4s each.
struct TrailHead {
    float         place[4];
    float         moved[4];
    float         ground[4];
    float         heights[4];
    std::uint32_t counts[4];
};
constexpr VkDeviceSize kPointLightsOffset = sizeof(PointLightHeader);
constexpr VkDeviceSize kClustersOffset = kPointLightsOffset + kMostPointLights * 2 * 16;
constexpr VkDeviceSize kContactsOffset = kClustersOffset + kClusterCount * kClusterStride * 4;
constexpr VkDeviceSize kPointLightBytes = kContactsOffset + kMostContacts * 2 * 16;
static_assert(sizeof(PointLightHeader) % 16 == 0);

struct SurfaceConstants {
    float         fog_color[4];
    float         missing_alpha;
    float         alpha_reference;
    std::uint32_t flags;
    std::uint32_t alpha_test;
    float         class_color[4]; // with VulkanHost::class_view, the colour of the draw's class, alpha 1; otherwise all 0
    float         reactive;       // with motion, how little the history counts: written so, or times what's covered (kCover...)
    std::uint32_t motion_flags;
    float         emissive[3]; // Material::emissive, on the linear scene's screen until its finish
    float         water_clarity; // water drawn from what's behind it: VulkanHost::water_clarity, 0 for none
    std::uint32_t water_flags;   // kWaterPlanar, kWaterReflectionLinear
};

constexpr std::uint32_t kWaterPlanar = 1;           // this water's reflection is the planar one drawn this frame (binding 5)
constexpr std::uint32_t kWaterReflectionLinear = 2; // which holds linear light
constexpr std::uint32_t kWaterEnvironment = 4;      // the generic environment (binding 6) is made this frame

// What sky_cube.comp is pushed, laid out as its block is.
struct SkyCubeConstants {
    float         fog[4];
    float         frame[4];
    float         up[4];
    std::uint32_t flags; // kCopyLinear
    std::uint32_t faces;      // which faces to make, a bit each
    std::uint32_t probe_face; // the one the probe drew this frame, laid over the sky; 6 for none
};
constexpr std::uint32_t kCopyLinear = 1;

constexpr std::uint32_t kStill = 1;              // motion: none, whatever the vertices say
constexpr std::uint32_t kCoverAlpha = 2;         // reactive: the draw's alpha, times SurfaceConstants::reactive
constexpr std::uint32_t kCoverColour = 4;        // reactive: its brightest channel, times reactive (what adds, by a fixed amount)
constexpr std::uint32_t kCoverColourByAlpha = 8; // reactive: its brightest channel times its alpha, times reactive (what adds by its alpha)
constexpr std::uint32_t kCoverScreen = 16;       // reactive: its brightest channel or how much it darkens (1 - alpha), whichever's more, times reactive

// Where TAA's jitter goes among the push constants, after what fragment shaders take, for the vertex shaders of pipelines that write motion.
constexpr std::uint32_t kJitterOffset = 80;
static_assert(sizeof(SurfaceConstants) <= kJitterOffset);

// The full-frame passes after the scene (TAA's resolve and sharpen, SMAA's three): the images each reads, at bindings from 0, and the constants each is pushed.
constexpr std::uint32_t kFullFrameImages = 5;
constexpr std::uint32_t kFullFrameConstantBytes = 128; // the least every device takes

// SMAA's images between its passes.
constexpr VkFormat kSmaaEdgesFormat = VK_FORMAT_R8G8_UNORM;
constexpr VkFormat kSmaaWeightsFormat = VK_FORMAT_R8G8B8A8_UNORM;

// What SMAA's passes are pushed, as smaa_settings.glsl lays it out.
struct SmaaConstants {
    float metrics[4]; // 1 / width, 1 / height, width, height
    float use_depth;  // 0: no depth to read, so edges by colour alone
};
static_assert(sizeof(SmaaConstants) <= kFullFrameConstantBytes);

struct ResolveConstants {
    float restart;   // 1: no history to follow
    float use_depth; // 0: no depth to read, so each pixel's own motion
    float jitter[2]; // where this frame drew what belongs at a pixel, from it, in fractions of the picture
};
static_assert(sizeof(ResolveConstants) <= kFullFrameConstantBytes);

struct SharpenConstants {
    float strength;
};
static_assert(sizeof(SharpenConstants) <= kFullFrameConstantBytes);

// What heat.frag is pushed, for one source.
struct HeatConstants {
    float unproject_w[4]; // the scene projection's inverse, its last row: (ndc x, ndc y, depth, 1) to 1 / w
    float column[4];      // the rising air in the screen's 0 to 1: its foot's middle across and down, its half width, its height (signed: up the screen is less)
    float more[4];        // nearer than this eye distance nothing is bent; the most bend, a share of the half width; time in seconds; the source's own phase
};
static_assert(sizeof(HeatConstants) <= kFullFrameConstantBytes);

// What glow.frag is pushed, for one glow.
struct GlowConstants {
    float unproject_w[4]; // the scene projection's inverse, its last row: (ndc x, ndc y, depth, 1) to 1 / w
    float place[4];       // its middle in the screen's 0 to 1, across and down; its radius there, across and down
    float color[4];       // its light at its middle, in linear light; the eye distance (clip w) of its front
};
static_assert(sizeof(GlowConstants) <= kFullFrameConstantBytes);

// What fire.frag is pushed, for one fire.
struct FireConstants {
    float unproject_w[4]; // the scene projection's inverse, its last row: (ndc x, ndc y, depth, 1) to 1 / w
    float place[4];       // its foot in the screen's 0 to 1, across and down; its half width there; its height there
    float light[4];       // its light at its heart, in linear light; the eye distance (clip w) of its foot
    float more[4];        // time in seconds; its own phase; how much of it the fog leaves; its light's share here (1 on the screen, its glow into bloom's)
    float shape[4];       // how calm it burns (Fire::calm); its hue (Fire::hue), all 0 for fire's own colours
    float body[4];        // how far its body stands in front of its foot, in the world's units (half its width); Fire::seen_through; the share of
                          // that at its foot (Fire::cupped), all of it from halfway up; 0
};
static_assert(sizeof(FireConstants) <= kFullFrameConstantBytes);

// The share of its half width a flame burning in a cup (Fire::cupped) stands in front of its foot there: the near side of a sconce's bowl, about
// two fifths of the flame's half width in front of its foot at the rim, hides what burns below it (measured at Norune's gate, 2026-12-12; its cave's pillar tops too).
constexpr float kCupFoot = 0.2f;

// What the output pass is pushed, laid out as output.frag's block is. Patches are in the output's pixels: left, top, right, bottom.
struct OutputConstants {
    float step;
    float solid;
    float encoding;
    float paper_white;
    float peak;
    float patch_count;
    float patch_nits[2];
    float patch_rects[2][4];
    float footprint[2]; // texels of the picture an output pixel covers, each way: above 1, it's filtered down (a render scale above 1)
    float upscale_sharpen = 0.0f; // scaled up (a render scale below 1): how much is given back of what the scaling softens
    float layered = 0.0f;         // above 0, the interface's target (binding 3) is laid over the picture first
};
static_assert(sizeof(OutputConstants) == 80);
static_assert(sizeof(OutputConstants) <= kJitterOffset);
static_assert(kMostHdrPatches == 2, "OutputConstants and output.frag hold two patches");

// What the shadows' darkening by fog is pushed, laid out as shadow_fog.frag's block is.
// What ambient occlusion's passes are pushed, laid out as occlusion.frag's and occlusion_blur.frag's blocks are.
struct OcclusionConstants {
    float unproject[16];   // the scene's projection's inverse
    float pixel[2];        // one texel of the depth, in 0 to 1
    float radius;          // in the eye's units
    float strength;
    float pixels_per_unit; // texels a unit across covers, at an eye distance of 1
    float most_pixels;
};
static_assert(sizeof(OcclusionConstants) <= kFullFrameConstantBytes);

struct OcclusionBlurConstants {
    float tolerance;
};

struct ShadowFogConstants {
    float unproject_w[4];
    float fog[4];
    float pixel[2];
    float darkness;
};
static_assert(sizeof(ShadowFogConstants) <= kFullFrameConstantBytes);

// What the focus passes are pushed, laid out as focus.glsl's block is.
struct FocusConstants {
    float unproject_w[4];
    float bands[4];
    float extra[4];
};
static_assert(sizeof(FocusConstants) <= kFullFrameConstantBytes);

// What the bloom passes are pushed, laid out as bloom.glsl's block is.
struct BloomConstants {
    float threshold;
    float knee;
    float strength;
    float first;
};
static_assert(sizeof(BloomConstants) <= kFullFrameConstantBytes);

// What the finish is pushed, laid out as finish.comp's block is.
struct FinishConstants {
    std::uint32_t size[2];
    std::uint32_t tone_map; // 1 for SDR
    float         toe;      // Khronos PBR Neutral's offset for darks
    std::uint32_t undo;     // 1: back from the display's encoding to linear light
    std::uint32_t from_encoded; // decoded first, in the same pass
    float         bloom;        // bloom's largest level added at this strength before the tone map; 0 for none
    std::uint32_t frame[4];     // the frame in pixels, left, top, right, bottom: bloom only within it
};

constexpr std::uint32_t kTextured = 1;
constexpr std::uint32_t kNoTextureAlpha = 2;
constexpr std::uint32_t kBlackIsClear = 4;
constexpr std::uint32_t kFog = 8;
constexpr std::uint32_t kSolidAlpha = 16;
constexpr std::uint32_t kTexelLinear = 32; // the texture holds linear light
constexpr std::uint32_t kLinearOut = 64;   // drawn onto linear light
constexpr std::uint32_t kLinearLight = 256; // a lit mesh on the linear scene's screen: lit in linear light (the mesh fragment shader)
constexpr std::uint32_t kUnclipped = 512;   // and solid: its light kept past white
constexpr std::uint32_t kOccluded = 1024;   // and the frame's ambient occlusion is made for where it's drawn (binding 7)
constexpr std::uint32_t kFogFadesAlpha = 128; // a fogged darkening: fog fades its alpha, as its colour doesn't count
constexpr std::uint32_t kFogInLight = 2048;   // what covers, with linear light and fog in light asked for: its fog mixed in light (draw2d.frag, FogInLight)
constexpr std::uint32_t kKeepCoverage = 4096; // a cutout mesh: its alpha raised by its mip's level, so its leaves keep their coverage at a distance

/**
 * The pipelines and samplers materials need. Every material's pipeline is made when this starts, on threads of its own, so that drawing never waits for one;
 * the output pass's are made for each format as it's prepared. A pipeline cache kept in a file, when there is one, makes that quicker the next time.
 */
class Pipelines {
public:
    /** cache_file may be empty, for none. A file made by another GPU or driver is left unused and replaced. With motion, the screen's pipelines are made too. */
    Pipelines(VkDevice device, VkPhysicalDevice physical, std::filesystem::path cache_file, bool motion = false);
    ~Pipelines();
    Pipelines(const Pipelines &) = delete;
    Pipelines &operator=(const Pipelines &) = delete;

    /**
     * Depth, culling and the stencil come from the material with each draw: see SetDrawState. In the interface's target (interface) alpha adds up as
     * coverage, so that the target can be laid over the scene; only the blends InterfaceHolds says can go there.
     */
    VkPipeline                    For(const Material &material, bool lines, bool mesh, bool interface = false, MotionRole motion = MotionRole::None, bool refracts = false,
                                      bool pulled = false, bool projects = false, Prepass prepass = Prepass::None);
    /** Whether a blend can be drawn into the interface's target and give, laid over the scene, what drawing onto the scene gives. */
    static bool                   InterfaceHolds(Blend blend);
    /** Lays the interface's target over the scene, leaving the scene's alpha; with motion, raising reactive where it covers. */
    VkPipeline                    Composite(bool motion = false) const { return motion ? composite_motion_ : composite_; }
    VkPipeline                    MotionView() const { return motion_view_; } // with motion: draws it over the screen, see motion_view.frag
    /** With motion: TAA's resolve into the next history, and its sharpen from there onto the screen. Both take FullFrameLayout. */
    VkPipeline                    TaaResolve() const { return taa_resolve_; }
    VkPipeline                    TaaSharpen() const { return taa_sharpen_; }
    VkPipeline                    FsrKeep() const { return fsr_keep_; } /**< FSR's result over the screen, keeping 2D drawn on it. */
    /** With motion: SMAA's edges, weights and blending, also taking FullFrameLayout. */
    VkPipeline                    SmaaEdges() const { return smaa_edges_; }
    VkPipeline                    SmaaWeights() const { return smaa_weights_; }
    VkPipeline SmaaBlend() const { return smaa_blend_; }
    VkPipelineLayout              FullFrameLayout() const { return full_frame_layout_; }
    /** The finish: the screen, in linear light, tone-mapped and encoded in place. Takes FinishLayout, with the screen as a storage image at binding 0. */
    VkPipeline                    Finish() const { return finish_; }
    VkPipeline                    Shadow() const { return shadow_; }
    VkPipelineLayout              ShadowLayout() const { return shadow_layout_; }
    /** Ambient occlusion's depth first: the shadow's shaders and ShadowLayout, into a depth of kShadowFormat, reversed (nearer is more) as the screen's,
     *  with a mask of kSceneFormat beside it, 1 where a character (kShadowCharacter) is drawn. */
    VkPipeline                    OcclusionDepth() const { return occlusion_depth_; }
    /** Ambient occlusion from that depth and mask (occlusion.frag, bindings 0 and 1), then its blur (occlusion_blur.frag, binding 0): FullFrameLayout. */
    VkPipeline                    Occlusion() const { return occlusion_; }
    VkPipeline                    OcclusionBlur() const { return occlusion_blur_; }
    VkSampler                     ShadowSampler() const { return shadow_sampler_; }
    VkPipeline                    Cluster() const { return cluster_; }
    VkPipelineLayout              ClusterLayout() const { return cluster_layout_; }
    /** Skinning (skin.comp): a skinned mesh's vertices at rest, its influences, its joints' palette and the vertices it writes, storage buffers at
     *  bindings 0 to 3; the vertex count a push constant. */
    VkPipeline                    Skin() const { return skin_; }
    VkPipelineLayout              SkinLayout() const { return skin_layout_; }
    VkPipeline                    SkyCube() const { return sky_cube_; }
    VkPipeline                    Mips() const { return mips_; }
    /** The ground grass grows from, from above (GroundMapConstants): the albedo at binding 0, the layer above's depth at 1 (kGroundPeel), into
     *  kGroundFormat and a depth of kShadowFormat. */
    VkPipeline                    GroundMap() const { return ground_map_; }
    VkPipelineLayout              GroundMapLayout() const { return ground_map_layout_; }
    /** Grass's blades (grass.comp): a level of the ground map's colour and depth at bindings 0 and 1, the blades' vertices, their places the frame
     *  before and the indirect draw at 2 to 4, the shelter map at 5, the level's GrassLevel at 6. */
    VkPipeline                    Grass() const { return grass_; }
    /** Where the grass is pressed (trail.comp): the tick before's at binding 0, this tick's as a storage image at 1, the ground map's depth at 2,
     *  TrailHead and the pushes at 3. */
    VkPipeline                    Trail() const { return trail_; }
    VkPipelineLayout              TrailLayout() const { return trail_layout_; }
    VkPipelineLayout              GrassLayout() const { return grass_layout_; }
    VkPipelineLayout              MipsLayout() const { return mips_layout_; }
    VkPipelineLayout              SkyCubeLayout() const { return sky_cube_layout_; }
    VkPipelineLayout              FinishLayout() const { return finish_layout_; }
    /** The shadows' darkening, faded by the fog where it falls (shadow_fog.frag): FullFrameLayout, the scene's depth at binding 0, drawn with the screen alone attached and its depth and stencil read-only. */
    VkPipeline                    ShadowFog() const { return shadow_fog_; }
    /** The scene's depth carried to a depth of another size (depth_copy.frag): FullFrameLayout, the scene's depth at binding 0, drawn with a depth and stencil alone attached. */
    VkPipeline                    DepthCopy() const { return depth_copy_; }
    /** A fire's heat bending what's behind it (heat.frag): FullFrameLayout, a copy of the screen at binding 0 and the scene's depth at 1, HeatConstants. */
    VkPipeline                    Heat() const { return heat_; }
    /** Depth of field (focus_down, focus_blur, focus_lay) and heat haze, all taking FullFrameLayout and FocusConstants: see ApplyFocus in renderer.cpp. */
    VkPipeline                    FocusDown() const { return focus_down_; }
    VkPipeline                    FocusBlur() const { return focus_blur_; }
    VkPipeline                    FocusLay() const { return focus_lay_; }
    VkPipeline                    Haze() const { return haze_; }
    /** Bloom: the pyramid's levels down (bloom_down) and each added to the one above, the last to the screen (bloom_up), taking FullFrameLayout and BloomConstants: see Bloom in renderer.cpp. */
    VkPipeline                    BloomDown() const { return bloom_down_; }
    VkPipeline                    BloomUp() const { return bloom_up_; }
    /** A glow's heart added to bloom's first level (glow.frag): FullFrameLayout, the scene's depth at binding 0, GlowConstants. */
    VkPipeline                    Glow() const { return glow_; }
    VkPipeline                    Fire() const { return fire_; }
    /** Sets what a material says of depth, culling and the stencil, after binding its pipeline. */
    static void                   SetDrawState(VkCommandBuffer commands, const Material &material);
    /** Draws a finished picture over the whole of an image of this format. */
    VkPipeline                    Output(VkFormat format);
    /** Makes Output's pipeline for a format ahead of its use. */
    void                          PrepareOutput(VkFormat format);
    /** Pipelines that had to be made while drawing, since this started. There should be none. */
    std::uint64_t                 MadeLate() const { return made_late_.load(); }
    /** Samples above 1 filter at an angle, for a material that's filtered at all. */
    VkSampler                     SamplerFor(const Material &material, int anisotropy = 0, float mip_bias = 0.0f);
    VkPipelineLayout              Layout() const { return pipeline_layout_; }
    bool                          Motion() const { return motion_; } // the screen's pipelines writing motion were made
    PFN_vkCmdPushDescriptorSetKHR PushDescriptors() const { return push_descriptors_; }
    VkPipelineCache               Cache() const { return cache_; }

private:
    // blend, writes colour, lines, mesh, the interface's target, motion, refracts, pulled (ground grass's blades built from records: mesh.vert's PULLED),
    // projects (a path's ground laid onto the ground under it: draw2d.frag's PROJECT, the scene's depth read), foliage's depth pre-pass
    using PipelineKey = std::tuple<Blend, bool, bool, bool, bool, MotionRole, bool, bool, bool, Prepass>;
    static constexpr unsigned kMostMakers = 8;
    using SamplerKey = std::tuple<Filter, Wrap, Wrap, int, int>; // and the mip bias, in eighths

    VkShaderModule Module(const std::uint32_t *code, std::size_t bytes) const;
    VkPipeline     MakeMaterial(const PipelineKey &key) const;
    VkPipeline     MakeOutput(VkFormat format) const;
    VkPipeline     MakeComposite(bool motion) const;
    VkPipeline     MakeFullFrame(VkShaderModule fragment, VkPipelineLayout layout, bool blended, VkFormat format, bool adds = false) const;
    VkPipeline     MakeShadowFog() const;
    VkPipeline     MakeDepthCopy() const;
    void           MakeShadowPipeline(VkPhysicalDevice physical);
    void           MakeAhead();
    bool           Ours(std::span<const char> data) const;
    void           OpenCache(VkPhysicalDevice physical);
    void           SaveCache();

    VkDevice                          device_ = VK_NULL_HANDLE;
    std::filesystem::path             cache_file_;
    VkPipelineCache                   cache_ = VK_NULL_HANDLE;
    std::size_t                       saved_pipelines_ = 0; // how many there were when the cache was last written
    std::size_t                       loaded_bytes_ = 0;
    VkPhysicalDeviceProperties        properties_ = {};
    std::atomic<std::uint64_t>        made_late_ = 0;
    VkShaderModule                    vertex_module_ = VK_NULL_HANDLE;
    VkShaderModule                    mesh_module_ = VK_NULL_HANDLE;
    VkShaderModule                    fragment_module_ = VK_NULL_HANDLE;
    VkShaderModule                    mesh_fragment_module_ = VK_NULL_HANDLE; // draw2d.frag lighting each pixel of a lit mesh
    VkShaderModule                    mesh_fragment_depth_module_ = VK_NULL_HANDLE; // and foliage's depth pre-pass (DEPTH_ONLY)
    VkShaderModule                    mesh_fragment_early_module_ = VK_NULL_HANDLE; // and its colour after it (EARLY)
    VkShaderModule                    mesh_fragment_early_motion_module_ = VK_NULL_HANDLE;
    VkShaderModule                    output_vertex_module_ = VK_NULL_HANDLE;
    VkShaderModule                    output_fragment_module_ = VK_NULL_HANDLE;
    VkShaderModule                    interface_module_ = VK_NULL_HANDLE;
    VkShaderModule                    vertex_motion_module_ = VK_NULL_HANDLE; // the same, writing motion
    VkShaderModule                    mesh_motion_module_ = VK_NULL_HANDLE;
    VkShaderModule                    mesh_pulled_module_ = VK_NULL_HANDLE;
    VkShaderModule                    mesh_pulled_motion_module_ = VK_NULL_HANDLE;
    VkShaderModule                    fragment_motion_module_ = VK_NULL_HANDLE;
    VkShaderModule                    mesh_fragment_motion_module_ = VK_NULL_HANDLE;
    VkShaderModule                    mesh_fragment_project_module_ = VK_NULL_HANDLE; // a path's: draw2d.frag laying it onto the ground (MeshDraw::path_map)
    VkShaderModule                    mesh_fragment_refract_module_ = VK_NULL_HANDLE; // water's: draw2d.frag drawing from what's behind it (MeshDraw::refracts)
    VkShaderModule                    interface_motion_module_ = VK_NULL_HANDLE;
    VkShaderModule                    motion_view_module_ = VK_NULL_HANDLE;
    VkShaderModule                    taa_resolve_module_ = VK_NULL_HANDLE;
    VkShaderModule                    taa_sharpen_module_ = VK_NULL_HANDLE;
    VkShaderModule                    fsr_keep_module_ = VK_NULL_HANDLE;
    VkShaderModule                    smaa_edges_module_ = VK_NULL_HANDLE;
    VkShaderModule                    smaa_weights_module_ = VK_NULL_HANDLE;
    VkShaderModule smaa_blend_module_ = VK_NULL_HANDLE;
    bool                              motion_ = false;
    VkPipeline                        composite_ = VK_NULL_HANDLE;
    VkPipeline                        composite_motion_ = VK_NULL_HANDLE;
    VkPipeline                        motion_view_ = VK_NULL_HANDLE;
    VkPipeline                        taa_resolve_ = VK_NULL_HANDLE;
    VkPipeline                        taa_sharpen_ = VK_NULL_HANDLE;
    VkPipeline                        fsr_keep_ = VK_NULL_HANDLE;
    VkPipeline                        smaa_edges_ = VK_NULL_HANDLE;
    VkPipeline                        smaa_weights_ = VK_NULL_HANDLE;
    VkPipeline smaa_blend_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout             full_frame_set_layout_ = VK_NULL_HANDLE;
    VkShaderModule                    finish_module_ = VK_NULL_HANDLE;
    VkShaderModule                    shadow_fog_module_ = VK_NULL_HANDLE;
    VkShaderModule                    depth_copy_module_ = VK_NULL_HANDLE;
    VkShaderModule                    heat_module_ = VK_NULL_HANDLE;
    std::array<VkShaderModule, 4>     focus_modules_ = {};
    VkPipeline                        focus_down_ = VK_NULL_HANDLE;
    VkPipeline                        focus_blur_ = VK_NULL_HANDLE;
    VkPipeline                        focus_lay_ = VK_NULL_HANDLE;
    VkPipeline                        haze_ = VK_NULL_HANDLE;
    std::array<VkShaderModule, 2>     bloom_modules_ = {};
    VkPipeline                        bloom_down_ = VK_NULL_HANDLE;
    VkPipeline                        bloom_up_ = VK_NULL_HANDLE;
    VkShaderModule                    glow_module_ = VK_NULL_HANDLE;
    VkPipeline                        glow_ = VK_NULL_HANDLE;
    VkShaderModule                    fire_module_ = VK_NULL_HANDLE;
    VkPipeline                        fire_ = VK_NULL_HANDLE;
    VkPipeline                        shadow_fog_ = VK_NULL_HANDLE;
    VkPipeline                        depth_copy_ = VK_NULL_HANDLE;
    VkPipeline                        heat_ = VK_NULL_HANDLE;
    VkPipeline                        finish_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout             shadow_set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout                  shadow_layout_ = VK_NULL_HANDLE;
    VkShaderModule                    shadow_vertex_module_ = VK_NULL_HANDLE;
    VkShaderModule                    shadow_fragment_module_ = VK_NULL_HANDLE;
    VkPipeline                        shadow_ = VK_NULL_HANDLE;
    VkPipeline                        occlusion_depth_ = VK_NULL_HANDLE;
    std::array<VkShaderModule, 2>     occlusion_modules_ = {};
    VkShaderModule                    occlusion_mask_module_ = VK_NULL_HANDLE;
    VkPipeline                        occlusion_ = VK_NULL_HANDLE;
    VkPipeline                        occlusion_blur_ = VK_NULL_HANDLE;
    VkSampler                         shadow_sampler_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout             cluster_set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout                  cluster_layout_ = VK_NULL_HANDLE;
    VkShaderModule                    cluster_module_ = VK_NULL_HANDLE;
    VkPipeline                        cluster_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout             skin_set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout                  skin_layout_ = VK_NULL_HANDLE;
    VkShaderModule                    skin_module_ = VK_NULL_HANDLE;
    VkPipeline                        skin_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout             sky_cube_set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout                  sky_cube_layout_ = VK_NULL_HANDLE;
    VkShaderModule                    sky_cube_module_ = VK_NULL_HANDLE;
    VkPipeline                        sky_cube_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout             mips_set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout                  mips_layout_ = VK_NULL_HANDLE;
    VkShaderModule                    mips_module_ = VK_NULL_HANDLE;
    VkPipeline                        mips_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout             ground_map_set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout                  ground_map_layout_ = VK_NULL_HANDLE;
    VkShaderModule                    ground_map_vertex_module_ = VK_NULL_HANDLE;
    VkShaderModule                    ground_map_fragment_module_ = VK_NULL_HANDLE;
    VkPipeline                        ground_map_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout             grass_set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout                  grass_layout_ = VK_NULL_HANDLE;
    VkShaderModule                    grass_module_ = VK_NULL_HANDLE;
    VkPipeline                        grass_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout             trail_set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout                  trail_layout_ = VK_NULL_HANDLE;
    VkShaderModule                    trail_module_ = VK_NULL_HANDLE;
    VkPipeline                        trail_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout             finish_set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout                  finish_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout                  full_frame_layout_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout             set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout                  pipeline_layout_ = VK_NULL_HANDLE;
    PFN_vkCmdPushDescriptorSetKHR     push_descriptors_ = nullptr;
    std::map<PipelineKey, VkPipeline> pipelines_;
    std::map<VkFormat, VkPipeline>    output_pipelines_;
    std::map<SamplerKey, VkSampler>   samplers_;
};

} // namespace noktus
