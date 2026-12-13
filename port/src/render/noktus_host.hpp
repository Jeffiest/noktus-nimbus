#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "gfx/gfx.hpp"
#include "render/types.hpp"

struct SDL_Window;

namespace dc::render {

enum class Pass : std::uint8_t;
enum class Step : std::uint8_t;
struct PortSurfaceMaps;

// DC_NOKTUS_MIRROR=<path>: writes the last picture to path at exit.
// DC_NOKTUS_HDR=hdr10, scrgb or off overrides the HDR setting for a run, for scripted tests. DC_NOKTUS_HDR_FORCE=1 says the display is in HDR when the system says it isn't.
// DC_NOKTUS_MOMENT=<0 to 1>: also writes the last tick as drawn that far from the tick before, beside it as <name>.between.png.
// DC_NOKTUS_PAINT_WINDOW=1 paints the window magenta in place of the picture, and DC_NOKTUS_TARGET_TIMES=0 paces frames by watching them arrive.
// DC_NOKTUS_CUSHION=<ticks> sets how far behind the newest tick it stands, and DC_NOKTUS_INTERPOLATE=0 shows each tick as it ended. How the frames went is printed at exit.
// DC_NOKTUS_DEPTH_PROBE=1 asks for the depth at the middle of the frame every tick, to exercise depth reads whatever the scene does.
// DC_NOKTUS_CLASS_VIEW=1 draws each draw in its class's colour (noktus::DrawClass), for checking classes by eye.
// DC_NOKTUS_MOTION=1 writes motion and reactive beside the scene (noktus::ReadMotion). With DC_NOKTUS_MOTION_OUT=<prefix> too, at exit the last tick drawn halfway
// and at its end (<prefix>.first.png, .second.png) and the second's motion and reactive (.motion.f32, .reactive.f32, .motion.json), for the harness's motion check.
// Unpaced (offscreen) runs only: paced, frames drawn to be read don't count as frames shown, so the second's motion isn't from the first. With
// supersampling off: the motion is at the picture's size and the pictures at the window's.
// DC_NOKTUS_MOTION_VIEW=1 shows the motion in place of the picture, screenshots included: direction as hue, length as brightness, reactive in magenta.
// DC_NOKTUS_ANTI_ALIASING=off, smaa or taa overrides the anti-aliasing setting for a run, for scripted tests.
// DC_NOKTUS_WATER_CLARITY=<units> sets how deep water must be to tint what's behind once more (0 for water as the game drew it), for comparing.
// DC_NOKTUS_RENDER_SCALE=<0.25 to 1> overrides the Render Resolution setting for a run, for scripted tests.
// DC_NOKTUS_WORKERS=<n> sets the threads sharing the work, and DC_NOKTUS_PARALLEL_FROM=<draws> how many mesh draws a tick needs before they're shared.

/** What's sent to a display in HDR. */
enum class NoktusHdr : std::uint8_t {
    Off,
    Hdr10,
    ScRgb,
};

/** How edges are smoothed, at the picture's own size. */
enum class NoktusAntiAliasing : std::uint8_t {
    Off,
    Smaa,
    Taa,
    Fsr,  /**< AMD's FSR 3.1, where NoktusFsrAvailable: TAA elsewhere. */
};

/** What the Options screen says about drawing. */
struct NoktusSettings {
    bool             interpolate = true;
    gfx::PresentMode present_mode = gfx::PresentMode::Fifo;
    double           max_fps = 0.0;
    int              anisotropy = 0;
    NoktusAntiAliasing anti_aliasing = NoktusAntiAliasing::Off;
    int              supersampling = 1; // samples a pixel: 1, 2 or 4
    float            render_scale = 1.0f; // the world's size by the window's each way, a quarter to 1, scaled up to fill it; the interface stays at the window's
    int              render_height = 0;   // a height the world is drawn at in place of render_scale, held to the window's; 0 for none
    NoktusHdr        hdr = NoktusHdr::Off;
    float            paper_white = 0.0f; // nits; 0 takes what the system says
    float            peak = 0.0f;        // nits; 0 takes what the system says
    bool             force_hdr = false;  // DC_NOKTUS_HDR_FORCE: the display is in HDR, whatever the system says
    bool               planar_reflections = true; // water's reflections planar, or screen-space
    int                shadow_quality = 2;        // the sun's shadows, 0 to 3, Low to Ultra: the map's size and how far they reach
    bool               ambient_occlusion = true;
    int                point_lights = 256;        // the most a frame lights, the nearest
    bool               real_water = true;         // water as real water, or as the game drew it
    bool               glow = true;               // bloom, and the glows of flames and lamps with it
    bool               grass = true;              // ground grass on the towns' grass
    int                vegetation_distance = 1;   // 0 near, 1 medium, 2 far
};

/** What goes to the window, once the settings have met what the system says. */
struct HdrOutput {
    NoktusHdr mode = NoktusHdr::Off;
    float     paper_white = 203.0f;
    float     peak = 1000.0f;
    bool      operator==(const HdrOutput &) const = default;
};

/** A rectangle of the frame shown at nits of its own in HDR, past the peak, for setting HDR by eye. */
struct NoktusHdrPatch {
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    float nits = 0.0f;
};

/**
 * Works out HDR's output. The system's white is in scRGB's terms, where 1 is 80 nits, and its headroom is how far past that white the display goes.
 * A display not in HDR stays SDR whatever's saved, as it would be sent far too bright a picture, unless force_hdr says it's known to be in HDR, for when the system can't tell.
 */
HdrOutput ChooseHdr(const NoktusSettings &settings, bool display_hdr, float white, float headroom);

/**
 * The picture's size by the window's, each way, as Noktus's render scale: the render height by the window's, never past 1, or the render scale, held to a
 * quarter to 1; supersampling's samples a pixel enlarge it.
 */
float NoktusRenderScale(const NoktusSettings &settings, std::uint32_t window_height, int samples);

/** Whether Noktus can be drawn to: not before it has its window, or after it stops. */
bool NoktusOn();

/** Noktus draws to this window, on its own thread and paced to the display, or into a picture with no window at all. Nothing is drawn before this. */
void NoktusTakeWindow(SDL_Window *window); // null for a run with no window

/** Lets go of a window about to be closed, for a test that makes and closes windows of its own. */
void NoktusDropWindow();

/** The GPU drawing the game. */
std::string NoktusDeviceName();

/** What kind of GPU it is (noktus::GpuKind). */
enum class NoktusGpuKind : std::uint8_t { Discrete, Integrated, Software, Other };

/** The GPU Noktus draws on, for choosing settings by it. */
struct NoktusGpuFacts {
    std::string   name;
    NoktusGpuKind kind = NoktusGpuKind::Other;
    std::uint64_t memory = 0; /**< Bytes of its own memory (an integrated GPU's is the system's it may use). */
};

/** The GPU drawing the game, starting Noktus if it hasn't yet. Nothing where Noktus doesn't draw. */
std::optional<NoktusGpuFacts> NoktusGpu();

/**
 * The GPU's time a frame over the last few seconds' report (every 300 ticks), once each, where that stretch was play: the sun's shadows were
 * wanted (a town, a dungeon, a house) and enough frames were timed. Nothing otherwise.
 */
std::optional<double> NoktusTakePlayGpuMs();

/** The last tick as it ended, as RGBA. False before there is one. */
bool NoktusReadScreen(std::vector<std::uint8_t> &pixels, std::uint32_t &width, std::uint32_t &height);

/** Whether it has the game's window. */
bool NoktusHasWindow();

/** Takes the settings as they stand, now and for when Noktus starts. */
void NoktusApply(const NoktusSettings &settings);

/** The most supersampling, 1, 2 or 4, the GPU's memory has room for at the window's size with this anti-aliasing: what the Options screen offers. 4 with no Noktus drawing. */
int NoktusMostSupersampling(NoktusAntiAliasing anti_aliasing);

/** Whether NoktusAntiAliasing::Fsr is FSR: the GPU can run it. False before Noktus draws. */
bool NoktusFsrAvailable();

/** Names the pass Noktus records drawing in from now on. */
void NoktusSetPass(Pass pass);

/** Steps reach Noktus as they're begun and ended. */
void NoktusBeginStep(Step step);
void NoktusEndStep();

/** A step of the tick Noktus last ended, and what it found it reads and writes. */
struct NoktusStepReport {
    Step          step{};
    std::uint32_t commands = 0;
    bool          reads_screen = false;
    bool          reads_screen_depth = false;
    bool          writes_screen = false;
    bool          writes_screen_depth = false;
    std::uint32_t textures_read = 0;
    std::uint32_t textures_written = 0;
};

std::vector<NoktusStepReport> NoktusTickSteps();

/** A run of the last tick's draws and blits in one pass, as Noktus recorded them. */
struct NoktusPassStretch {
    Pass          pass;
    std::uint32_t draws = 0;
    std::uint32_t copies = 0;
};

/** The passes of the last tick Noktus was given, in order. Empty when Noktus isn't drawing. */
std::vector<NoktusPassStretch> NoktusTickPasses();

/** How many draws Noktus put in each class since the last call, by pass and by the rule that classed them. */
struct NoktusClassTally {
    Pass          pass;
    const char   *draw_class = ""; /**< Lives as long as the program, as rule does. */
    const char   *rule = "";
    std::uint64_t draws = 0;
};
std::vector<NoktusClassTally> NoktusTakeClassTally();

/** What the window is being sent: Off without HDR, a window or Noktus drawing it, or when HDR asked for fell back to SDR. */
HdrOutput NoktusHdrShown();

/** Patches drawn over the picture in HDR until others are given: up to two, later over earlier. Empty takes them away. */
void NoktusHdrPatches(std::span<const NoktusHdrPatch> patches);

/** The ticks a second to expect, as the setting changes. */
void NoktusTickRate(double ticks_per_second);

/** Mesh and 2D draws the last tick made. */
std::uint64_t NoktusDrawsLastTick();

/** Asks how far away the scene is under part of the frame, as the tick stands now. Answers come some ticks later: see NoktusDepthResult. */
void NoktusReadDepth(std::uint32_t slot, const gfx::LogicalRect &area);
std::optional<float> NoktusDepthResult(std::uint32_t slot);

/**
 * How open a place in the game's world is to a wind blowing along toward: 1 in the open, 0 under a roof or in a wall's lee, from the map as it
 * stood some ticks ago (noktus::Renderer::Shelter). 1 without Noktus.
 */
float NoktusShelter(const std::array<float, 3> &at, const std::array<float, 3> &toward);

/**
 * How hard the scene's wind (as NoktusSetWind takes it) blows at a place this tick, a share of its mean, as the grass bends to it there
 * (noktus::Renderer::Gust): about 1, from a fifth up. Nothing without Noktus.
 */
std::optional<float> NoktusGust(const std::array<float, 3> &at, const std::array<float, 3> &wind, float gustiness);

/**
 * The scene's wind for the tick being described (world::wind::Publish): its mean, along it, as hard as it is long; how gusty, 0 to 1; whether
 * the game is paused, its gusts' clock held.
 */
void NoktusSetWind(const std::array<float, 3> &wind, float gustiness, bool held = false);

/** Where the player stands this tick (world::wind::Publish): the grass is fullest round it. */
void NoktusSetPlayer(const std::array<float, 3> &place);

/** This tick's height over which nothing is the grass's ground (world::grass::CeilingHere: a dungeon's canopies). */
void NoktusSetGrassCeiling(float height);

/** How tall ground grass grows where the game is now, in metres, 0 for none (world::grass); outdoors only (a town's, a scene's: not in its
 *  interiors), or under any light (a dungeon's, which the game lights as indoors). */
void NoktusSetGrassHeight(float metres, bool outdoors_only = true);

/** Something pressing the grass aside this tick (world::bending::Publish): a capsule from one end to the other, in the game's world. */
void NoktusAddPush(const std::array<float, 3> &from, const std::array<float, 3> &to, float radius, float strength);
/** Whether DC_NOKTUS_DEPTH_PROBE asked for a read every tick. */
bool NoktusDepthProbe();

/** Frames shown a second, over the last few ticks. */
double NoktusFramesPerSecond();

/** The moment asked for by DC_NOKTUS_MOMENT, if any. */
std::optional<float> NoktusMoment();

void NoktusBeginTick();
void NoktusEndTick();

/** Finishes Noktus while its window can still be used. */
void NoktusStop();

/** Who the mesh draws from now on belong to, and how they move between ticks. */
void NoktusMotion(gfx::InterpKey key, bool no_interpolation, float teleport_distance, bool blend_vertices);
void NoktusCutMotion();
void NoktusCutCameraMotion();

/** Notes a texture's contents, for the textures Chronicle makes itself. */
void NoktusTexture(gfx::TextureHandle texture, const gfx::TextureDesc &desc);
void NoktusTexturePixels(gfx::TextureHandle texture, std::uint32_t level, std::uint32_t x, std::uint32_t y, std::uint32_t width,
                         std::uint32_t height, const void *pixels);
void NoktusDestroyTexture(gfx::TextureHandle texture);
/** A texture's surface-detail maps (render/surface_detail.hpp): read for it now, and gone with it. */
void NoktusTextureSurfaceMaps(gfx::TextureHandle texture, std::shared_ptr<const PortSurfaceMaps> maps);

/**
 * A texture that's a path's ground (render::IsPathPicture), its first level's pixels (RGBA, width by height): its map is worked out now
 * (render::MakePathMap) and handed to Noktus with its draws while grass grows (noktus::MeshDraw::path_map), gone with the texture.
 */
void NoktusTexturePath(gfx::TextureHandle texture, std::span<const std::uint8_t> rgba, std::uint32_t width, std::uint32_t height);

void NoktusCopyTexture(gfx::TextureHandle from, gfx::Rect rect, gfx::TextureHandle to, std::int32_t x, std::int32_t y);
void NoktusClear(bool color, const std::uint8_t *rgba, bool depth, float depth_value, const gfx::LogicalRect *rect);
void NoktusClearStencil();

void NoktusSurface(gfx::TextureHandle target, std::uint32_t width, std::uint32_t height, bool has_alpha, bool shares_depth, bool frame_target);
void NoktusSetTarget(gfx::TextureHandle target);
void NoktusSnapshotFrame(gfx::TextureHandle target);
/** A palette's colours from first on, for the paletted textures drawn through it. */
void NoktusPalette(gfx::TextureHandle palette, const std::uint32_t *colors, std::uint32_t first, std::uint32_t count);

bool NoktusCopyDepth(const gfx::LogicalRect &source);
void NoktusBlit(gfx::TextureHandle from, gfx::Rect from_rect, gfx::TextureHandle to, gfx::Rect to_rect, gfx::Filter filter);

/** A mesh, with its vertices' occlusion baked from its model's shape where it has it (data::model_meshes::Mesh::occlusion; shorter: open past it). */
void NoktusCreateMesh(gfx::MeshHandle mesh, std::span<const gfx::Vertex3D> vertices, std::span<const std::uint32_t> indices, std::span<const float> occlusion = {});
void NoktusUpdateMesh(gfx::MeshHandle mesh, std::uint32_t first, std::span<const gfx::Vertex3D> vertices);
void NoktusDestroyMesh(gfx::MeshHandle mesh);
/**
 * Makes a mesh skinned, posed on the GPU from now on: made again from its vertices at rest and its indices, with each vertex's weights, each joint's
 * inverse bind and parent. False, the mesh left as it was, if it can't be.
 */
bool NoktusSkinMesh(gfx::MeshHandle mesh, std::span<const gfx::Vertex3D> rest, std::span<const std::uint32_t> indices, std::span<const render::SkinWeights> weights,
                    std::span<const render::Matrix4> inverse_binds, std::span<const std::int32_t> parents);
/** Poses a mesh NoktusSkinMesh made skinned: each joint's matrix, in its place among the tick's draws. */
void NoktusPoseMesh(gfx::MeshHandle mesh, std::span<const render::Matrix4> joints, std::span<const render::MorphWeight> morphs = {});
/** A skinned mesh's morph targets (noktus::Renderer::MorphMesh). */
void NoktusMorphMesh(gfx::MeshHandle mesh, std::span<const std::array<float, 3>> offsets, std::uint32_t targets);
void NoktusDrawMesh(gfx::MeshHandle mesh, std::uint32_t first_index, std::uint32_t index_count, const gfx::MeshConstants &constants,
                    const gfx::TextureBinding &texture, const gfx::DrawState &state, const gfx::MeshTransform *transform);
void NoktusDrawImmediate(std::span<const gfx::Vertex3D> vertices, std::span<const std::uint32_t> indices, const gfx::MeshConstants &constants,
                         const gfx::TextureBinding &texture, const gfx::DrawState &state, const gfx::MeshTransform *transform);

void NoktusDraw2D(gfx::Primitive primitive, std::span<const gfx::Vertex2D> vertices, const gfx::TextureBinding &texture,
                  const gfx::DrawState &state, bool over_the_window = false);

} // namespace dc::render
