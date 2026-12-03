#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "noktus/renderer.hpp"

namespace noktus {

/** How frames reach the display. What's asked for and can't be done falls back towards VSync. */
enum class PresentMode : std::uint8_t {
    VSync, /**< Each frame waits its turn at a refresh. Nothing tears. */
    Fast,  /**< Frames run ahead, and each refresh shows the newest. Nothing tears, with less delay. */
    Off,   /**< Each frame is shown as it's ready, which can tear. */
};

/** What the window is sent. What's asked for and can't be done falls back: HDR10 to scRGB, and either to SDR. */
enum class DisplayOutput : std::uint8_t {
    Sdr,   /**< 8 bits, as a display without HDR takes it. */
    Hdr10, /**< 10 bits in Rec.2020 with the PQ curve, at half the memory traffic of scRGB. */
    ScRgb, /**< 16-bit float, linear, in Rec.709's colours. */
};

/** How edges are smoothed, always at the picture's own size, before the interface goes on, so the game's 2D stays sharp. */
enum class AntiAliasing : std::uint8_t {
  Off,  /**< Drawn as it always was. */
  Smaa, /**< Of each frame alone: SMAA 1x, its edges found by colour where depth
           says the geometry steps, so texture detail isn't blurred. */
  Taa,  /**< Over frames, along motion, with a light sharpen after: needs
           VulkanHost::taa_ready, or Taa at start. */
};

/** What the program hosting a renderer provides. Handles are untyped so that a game needs no Vulkan or window headers of its own. */
struct VulkanHost {
    std::string                                  app_name = "Noktus Nimbus";
    std::vector<const char *>                    instance_extensions;
    std::function<bool(void *instance, void **)> create_surface; /**< Makes the window's surface. Left empty, nothing is shown. */
    std::function<void(std::uint32_t *width, std::uint32_t *height)> pixel_size; /**< When paced, may be called on the render thread. */
    Color                                        clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    float                                        frame_width = 0.0f;  /**< The space the game lays its 2D out in, which is fitted to the window. Needed: there's no default. */
    float                                        frame_height = 0.0f;
    /**
     * Draws on a thread of its own, paced to the display, needing a surface. Ticks only hand over, so a slow tick can't hold up the display, or the display a tick.
     * Left off, each tick is drawn in EndTick: what comparing pictures needs, since nothing depends on timing.
     */
    bool   paced = false;
    double tick_rate = 60.0;  /**< Ticks a second, when paced. */
    double cushion = 0.1;     /**< How far behind the newest tick to stand, in ticks, when paced: more is steadier when ticks arrive unevenly, less answers input sooner. */
    bool   interpolate = true; /**< Moves things between ticks, when paced. Off, each frame shows the last tick as it ended. */
    int    workers = -1;      /**< Threads sharing out the drawing work, beside the game's and the render thread, up to 6. Below 0, as many as the machine has to spare. */
    std::size_t parallel_from = 512; /**< Mesh draws in a tick before they're shared out. Measured: no gain at 330, about 30% at 1,000. */
    PresentMode present_mode = PresentMode::VSync; /**< With a window. */
    double      frame_limit = 0.0;                 /**< Most frames a second, when paced. 0 is no limit. */
    std::function<void()> before_present;          /**< Called on the render thread as each frame goes to be shown, holding the queue. For tests, to stand in for a driver that blocks there. */
    bool        paint_window = false;              /**< Paints the window magenta in place of the picture, to tell a window that shows nothing from a picture that's black. */
    bool        target_present_times = true;       /**< Tells the display when each frame should be seen, when paced, where the driver and display allow it. */
    int         anisotropy = 0;                    /**< Samples for meshes' filtered textures. Below 2 is none. */
    DisplayOutput display_output = DisplayOutput::Sdr; /**< With a window. */
    float         paper_white = 203.0f;                /**< Nits that SDR's white is shown at, in HDR. */
    float         peak_brightness = 1000.0f;           /**< The most nits to send, in HDR. What's past SDR's white eases towards it. */
    std::filesystem::path pipeline_cache;              /**< A file to keep made pipelines in between runs, so that starting is quicker. Empty, none is kept. */
    bool          class_view = false;                  /**< Draws each draw in its class's colour, keeping its alpha and blend: see DrawClass. For checking classes by eye. */
    bool          motion = false;                      /**< Writes motion and reactive beside the scene, for anti-aliasing: see ReadMotion. Off, nothing is written and nothing made for it. */
    AntiAliasing  anti_aliasing = AntiAliasing::Off;   /**< At start: see SetAntiAliasing. */
    float         render_scale = 1.0f;                 /**< At start: see SetRenderScale. */
    bool          taa_ready = false;                   /**< Makes anti-aliasing's pipelines at start (as motion does), so SetAntiAliasing can turn it on without a pause. */
    bool          linear = false;                      /**< The scene in linear light, blended so, until the frame's interface, full-frame 2D or end, where it's tone-mapped and goes back to the display's encoding: see Finish in renderer.cpp. Off, everything is in that encoding, as the game's art. */
    float         bloom = 0.0f;                        /**< With linear, how much of the light past white spreads around what gives it, at the frame's finish (Bloom in renderer.cpp). 0 is none. */
    float         water_clarity = 60.0f;               /**< Water (MeshDraw::refracts) as real water: what's behind taken by it with depth (at 60, about a quarter of the red over 25 units),
                                                            its own colour scattered back, small waves on its surface, and what it reflects by the angle it's seen at. 0 for water as the game drew it. */
    bool          planar_reflections = true;           /**< At start: see SetPlanarReflections. */
    float         world_units_per_metre = 1.0f;        /**< How many of the scene's units make a metre: water's waves and ambient occlusion's reach are sized by it. */
    bool          lean_ticks = true;                   /**< Paced, a tick's first playing (drawn, never shown) draws only what lasts past it: its updates, and what's drawn into surfaces but not from the screen. The frames shown draw the screen whole, answer its depth reads, and stand for it where the next tick reads what it made. Off, every first playing draws it all. */
    bool          output_in_one = true;                /**< Drawn smaller than the window, a frame shown between ticks goes out in one draw: the scene scaled up, the interface laid over it and the display's encoding together, where nothing else needs the window's picture. Off, the window's own target is drawn whole first, as for a picture read back. */
    std::uint32_t shadow_map_size = 2048;              /**< At start: see SetShadowMapSize. */
    std::uint32_t point_lights = 256;                  /**< At start: see SetPointLights. */
    bool          keep_far_cascades = true;            /**< Between a tick's frames, only the sun's near cascade is drawn again, the far ones kept from the tick's first playing (a far shadow a tick behind at most). Off, every frame draws them all. */
    bool          no_resizable_bar = false;            /**< For measuring: buffers kept out of the GPU's own memory the CPU can map, as on a card without resizable BAR whose small window is spent. */
    bool          ambient_occlusion = true;            /**< With linear, what's lit there darkened where its surroundings close it in (corners, and where things meet): the ambient, point lights and lights casting no real shadow, never the sun's light where its shadows fall. */
    float         occlusion_strength = 2.0f;           /**< With ambient_occlusion, how strongly: the share of that light reaching raised to this, 1 as GTAO works it out, more darker, 0 none. 2, the owner finding 1 too faint (2026-11-17). */
    float         occlusion_radius = 1.0f;             /**< With ambient_occlusion, how far round a pixel what stands there counts, in metres (world_units_per_metre). 1, its halo round what stands on the ground too wide at 1.5 once it took lamps' and fires' light (the owner, 2026-11-17). */
    bool          fog_in_light = false;                /**< With linear, what covers (solid or see-through) fogged in light, its share set so a middling surface fogs as the game's did (step 11). Off, as by default, in the display's encoding, as the game's: in light, a bright fog over a dark distance washes it grey (the owner, 2026-11-18). */
    float         tone_map_toe = 0.0f;                 /**< With linear, Khronos PBR Neutral's offset for darks: the reference's 0.04 cancels PBR surfaces' specular lift, which the game's surfaces haven't, so 0 leaves its darks as they are. */
    bool          motion_view = false;                 /**< With motion, the window shows it in place of the picture, and so does a picture read back: direction as hue, length as brightness (full at a hundredth of the picture), reactive in magenta. For checking by eye. Feedback effects still see the picture. */
};

/** A rectangle of the frame shown at a brightness of its own, for setting HDR by eye. Its nits go to the display as they are, with nothing eased towards the peak, so what can't be shown is the display's own limit. */
struct HdrPatch {
    float x = 0.0f; /**< In the frame's 2D space, as interface draws at their own size are. */
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    float nits = 0.0f;
};

/** How many patches can be shown at once. */
constexpr std::size_t kMostHdrPatches = 2;

/** A run of a tick's draws and copies in one pass, in the order they came. */
struct PassStretch {
    Pass          pass = Pass::Screen;
    std::uint32_t draws = 0;
    std::uint32_t copies = 0; /**< Blits between textures and surfaces. */
};

/** A step of the last tick, and what the renderer found it reads and writes. */
struct StepReport {
    Step          step = Step::Count;
    std::uint32_t commands = 0;
    bool          reads_screen = false;       /**< The screen's colour. */
    bool          reads_screen_depth = false; /**< The screen's depth, directly or through a surface sharing it. */
    bool          writes_screen = false;
    bool          writes_screen_depth = false;
    std::uint32_t textures_read = 0;    /**< Textures and surfaces. */
    std::uint32_t textures_written = 0;
};

/** What kind of surface a draw is, which decides the pass it can go in. Classed from the draw alone, never from its place in the game's order. */
enum class DrawClass : std::uint8_t {
    Opaque,       /**< Solid wherever it draws, and writes depth. */
    Cutout,       /**< As opaque, with clear texels thrown away. Filtered edges count, by the owner's choice: their pixels may differ where order changes. */
    Transparent,  /**< Lets what's behind it show. */
    Decal,        /**< Writes no depth, so drawn after what's under it, in the game's own order: ground decals, and sky, water and title layers. */
    Effect,       /**< Adds, takes away or otherwise works on what's there. */
    ShadowVolume, /**< Marks or darkens what's in shadow. */
    Screen,       /**< Covers the frame, or ignores depth. */
    Interface,    /**< The interface's 2D. */
    Count,
};

/** How many draws of a pass fell in a class, by the rule that put them there. */
struct ClassTally {
    Pass          pass = Pass::Screen;
    DrawClass     draw_class = DrawClass::Transparent;
    const char   *rule = ""; /**< Lives as long as the program. */
    std::uint64_t draws = 0;
};

/**
 * Where the GPU's time went in the frames drawn since the last report, from timestamps it writes as it goes. A span ends when the next begins, which the GPU
 * marks once everything before it is done, so work running alongside a change of pass counts towards the pass before. A frame is counted once its slot comes round
 * again, so the last one or two before a report fall in the next.
 */
struct GpuTimes {
    bool          measured = false; /**< Whether the GPU can time its work. Without it, everything here is 0. */
    std::uint64_t frames = 0;       /**< Frames timed: every one drawn, a tick's first playing among them, and not a picture shown again. */
    double        mean_frame = 0.0; /**< Milliseconds from a frame's first command to its last. */
    double        worst_frame = 0.0;
    std::array<double, static_cast<std::size_t>(Pass::Count)> mean_pass{}; /**< Of mean_frame, each pass's commands as played, the frame's start counted in the first. */
    double        mean_finish = 0.0; /**< And the rest: the interface laid over the screen, the picture kept, the output pass to the window, and a frame's start when nothing in it named a pass. */
    /** Of mean_frame, the work done before the scene's first pass: the sun's shadow map, ambient occlusion (its depth and its occlusion), the planar reflection, and a
     *  face of the area's probe. Not counted in mean_pass. */
    double        mean_shadows = 0.0;
    double        mean_occlusion = 0.0;
    double        mean_reflection = 0.0;
    double        mean_probe = 0.0;
    /** Whether the GPU's timestamp counter has been read beside the host's clock, so its work can be placed in time: not every driver can. */
    bool          clock_read = false;
    /** Milliseconds a frame waited after it was sent before its first timestamp: the GPU still busy with what came before or with other work, or, where a
     *  driver holds that timestamp for it, the window still holding the image the frame is drawn into. Less than 0 where not known. */
    double        mean_queued = -1.0;
    double        most_queued = -1.0;
};

/** GPU memory held when the report was taken, and the most at once since the one before. */
struct GpuMemory {
    std::uint64_t objects = 0;      /**< Images and buffers held. */
    std::uint64_t most_objects = 0;
    std::uint64_t blocks = 0;       /**< The driver's allocations they share, of which drivers hand out only so many: 4096 on some. */
    std::uint64_t device_bytes = 0; /**< Held in the GPU's own memory. */
    std::uint64_t most_device_bytes = 0;
    std::uint64_t host_bytes = 0;   /**< In the host's. */
    std::uint64_t device_budget = 0; /**< What the system lets this process have of the GPU's memory now, everything of its included. 0 if the driver can't say. The largest device-local heap's. */
    std::uint64_t device_usage = 0;  /**< And what it has, by the driver's count: more than device_bytes by blocks' unused room and what the driver keeps for itself. */
};

/** How paced frames have gone. Times are milliseconds between frames reaching the display. */
struct PaceReport {
    std::uint64_t frames = 0;
    std::uint64_t ticks = 0;
    std::uint64_t held = 0;           /**< Frames that stopped at the last tick because the next was late. */
    std::uint64_t missed = 0;         /**< Frames that took more than one refresh. With target times, how many times frames began to arrive late or gave up on the refresh due: events, not frames. */
    // Where missed frames were held up, as far as is known. Without target times, work ending within a millisecond of the refresh counts as late for it. These don't add up to missed: frames whose timing isn't known are in none, nor, with target
    // times, those that gave up on their refresh before they began; and with them, only the first late frame of a run is counted, as missed counts it.
    std::uint64_t late_sent = 0;     /**< Handed to the display after the refresh they were meant for, less their waits for the GPU and the window's image: held up by the game or the render thread. Without target times only. */
    std::uint64_t late_window = 0;   /**< Late for waiting for the window's image (a new swapchain included): the display or the window system. Without target times only. */
    std::uint64_t late_done = 0;     /**< Late for the GPU: waiting for it before the frame began, or its work, and what was sent before it, ending after that refresh. Its work counts any wait inside it for the window's image. With target times, handed over late too. */
    std::uint64_t late_in_time = 0;  /**< Both in time: held up after that, by the driver or the window system, or, without target times, the render thread woken late. */
    double        least_spare = 0.0; /**< Milliseconds the closest of those was in time by: a little may still have been too late for the display. */
    double        mean_interval = 0.0;
    double        slowest_1_percent = 0.0;
    double        worst_interval = 0.0;
    bool          display_timing = false; /**< Whether the driver says when frames reach the display. Otherwise these are the renderer's own timings. */
    bool          targeted = false;       /**< Whether frames were sent with the time they should be seen. */
    double        lead = 0.0;             /**< With those, milliseconds before that time a frame's drawing began. */
    bool          variable = false;       /**< Whether frames were being shown as they finished, not on a fixed grid. */
    int           frames_ahead = 1;       /**< Frames queued for the display: more when a frame can't be finished in one refresh, at the cost of that much latency. */
    double        mean_frame_work = 0.0;  /**< Milliseconds the render thread spent on a frame between ticks, waits for the GPU and the swapchain included. */
    double        mean_frame_wait = 0.0;  /**< How much of mean_frame_work was those waits, which leave the game's thread free. What's left is what can hold it up. */
    double        mean_tick_work = 0.0;   /**< And on a tick's first playing. */
    double        mean_link_work = 0.0;   /**< Milliseconds matching a tick to the last, alongside its playing, on a worker where there is one. */
    int           workers = 0;            /**< Threads sharing the work, beside the game's and the render thread. */
    std::uint64_t late_pipelines = 0;     /**< Pipelines made while drawing since the last report. Every one is made ahead, so any here is a hitch to find. */
    GpuTimes      gpu;                    /**< Paced or not. */
    GpuMemory     memory;
};

/** Starts Vulkan on the best GPU that can draw to the window. Throws std::runtime_error if none can. */
std::unique_ptr<Renderer> CreateVulkanRenderer(const VulkanHost &host);

/** The picture last drawn as RGBA, for comparing and screenshots. Empty before the first tick ends, or during a tick. When paced that's whatever frame the render thread drew last: see ReadMoment. */
std::vector<std::uint8_t> ReadScreen(Renderer &renderer, std::uint32_t *width, std::uint32_t *height);

/** Draws the last tick at a moment, as DrawBetweenTicks does, and reads that picture, with no frame coming between the two. */
std::vector<std::uint8_t> ReadMoment(Renderer &renderer, float moment, std::uint32_t *width, std::uint32_t *height);

/** What the picture last drawn looks like sent to a display this way, in that output's own format: a 32-bit A2B10G10R10 word a pixel for HDR10, four 16-bit floats for scRGB, and RGBA bytes for SDR. Empty as ReadScreen is. */
std::vector<std::uint8_t> ReadOutput(Renderer &renderer, DisplayOutput output, std::uint32_t *width, std::uint32_t *height);

/**
 * Where each pixel of the picture last drawn was in the frame drawn before it, and how little its history counts, as FSR and DLSS take them. Motion is the
 * earlier place less the current one, in fractions of the picture's width and height (FSR's motion vector scale is the picture's size), with no camera
 * jitter; reactive is 0 to 1, as FSR's reactive mask. The depth that goes with them is reversed, 1 near and 0 far.
 */
struct MotionPicture {
    std::uint32_t      width = 0;
    std::uint32_t      height = 0;
    std::vector<float> motion;   /**< Two a pixel, x then y, rows from the top. */
    std::vector<float> reactive; /**< One a pixel. */
    bool               continues = false; /**< The frame follows the one drawn before it: false after a cut, a resize, ticks skipped or the first frame, when history is to be dropped. */
};

/** Empty without VulkanHost::motion, and as ReadScreen is. At the picture's own size, which a render scale above 1 makes larger than ReadScreen's. */
MotionPicture ReadMotion(Renderer &renderer);

/** Moves things between ticks when paced, or not: each frame then shows the last tick as it ended. */
void SetInterpolation(Renderer &renderer, bool interpolate);

/** How frames reach the display from the next frame on. */
void SetPresentMode(Renderer &renderer, PresentMode mode);

/** What the window is sent from the next frame on, when paced. */
void SetDisplayOutput(Renderer &renderer, DisplayOutput output);

/** How bright HDR is from the next frame on, in nits. Paper white is held to the peak. The display's HDR metadata only follows when paced. */
void SetHdrBrightness(Renderer &renderer, float paper_white, float peak_brightness);

/** Patches drawn over the picture from the next frame on, later ones over earlier ones, in HDR only: SDR has nothing past its white to show. Empty takes them away. Throws std::invalid_argument past kMostHdrPatches. */
void SetHdrPatches(Renderer &renderer, std::span<const HdrPatch> patches);

/** The most frames a second from the next frame on, when paced. 0 is no limit. */
void SetFrameLimit(Renderer &renderer, double frames_per_second);

/** Samples for meshes' filtered textures from the next frame on. Below 2 is none, and the GPU's limit is the most. */
void SetAnisotropy(Renderer &renderer, int samples);

/** How edges are smoothed from the next frame on. Either writes motion as VulkanHost::motion does (SMAA for its reactive, to leave the 2D alone), and needs it or taa_ready made at start, and a GPU that can, else it's drawn as Off. */
void SetAntiAliasing(Renderer &renderer, AntiAliasing mode);

/** Water's reflections: planar (the scene drawn again from a camera mirrored in its plane), or, off, screen-space, where they miss the area's own
    cube map drawn by a probe at the camera. Takes effect from the next frame. */
void SetPlanarReflections(Renderer &renderer, bool planar);

/** The sun's shadow map, texels a side for each cascade, held to 512 to 4096: larger is sharper and costs more memory and drawing. Taken as a frame
    begins anew; the map is made again, its cascades all drawn again. */
void SetShadowMapSize(Renderer &renderer, std::uint32_t size);

/** VulkanHost::ambient_occlusion, from the next frame. */
void SetAmbientOcclusion(Renderer &renderer, bool on);

/** VulkanHost::bloom, from the next frame: 0 is none, and no glows with it. */
void SetBloom(Renderer &renderer, float bloom);

/** VulkanHost::water_clarity, from the next frame: 0 is water as the game drew it. */
void SetWaterClarity(Renderer &renderer, float clarity);

/** The most point lights a frame lights, the nearest the camera, from the next frame: up to 256, 0 none. */
void SetPointLights(Renderer &renderer, std::uint32_t lights);

/**
 * How large the picture is drawn, by the window's size, from the next tick on: above 1 supersamples, the picture drawn larger and filtered down to the
 * window (and to pictures read back), 2 for four samples a pixel; below 1 it's drawn smaller and scaled up to the window (Catmull-Rom), for speed. It's
 * held to a quarter to 2, and to what the GPU can make, up to 8K.
 */
void SetRenderScale(Renderer &renderer, float scale);

/** What there's room for in the GPU's memory, to choose settings that fit, and the window's size in pixels, which the render scale multiplies. */
struct MemoryRoom {
    std::uint64_t heap = 0;   /**< The GPU's own memory in all. */
    std::uint64_t budget = 0; /**< What the system lets this process have of it now, everything of its own included. 0 if the driver can't say. */
    std::uint32_t window_width = 0;
    std::uint32_t window_height = 0;
};
MemoryRoom RoomFor(const Renderer &renderer);

/** How many ticks a second to expect, when paced. */
void SetTickRate(Renderer &renderer, double ticks_per_second);

/** Paced frames shown so far. */
std::uint64_t FramesShown(const Renderer &renderer);

/** How paced frames have gone since the last report, starting a new one. */
PaceReport TakePace(Renderer &renderer);

/** Every draw's class since the last call, counted by pass, class and rule, starting a new count. Call it from the thread describing ticks. */
std::vector<ClassTally> TakeClassTally(Renderer &renderer);

/** The passes of the last tick ended, in order, as the game named them: commands that are neither draws nor blits aren't counted, nor blits made between ticks. Call it from the thread describing ticks. */
std::vector<PassStretch> TickPasses(Renderer &renderer);

/** The steps of the last tick ended, in order. Call it from the thread describing ticks. */
std::vector<StepReport> TickSteps(Renderer &renderer);

/** What the window is being sent now, which may be less than was asked for: SDR without a window. A change asked for shows here once the frame after it has begun. */
DisplayOutput ShownOutput(Renderer &renderer);

/** What the window was given, in words, for reports: "none" without one. */
std::string DescribeWindow(Renderer &renderer);

/** The GPU a renderer from CreateVulkanRenderer chose. */
std::string RendererDeviceName(const Renderer &renderer);

/** What kind of GPU it is, as Vulkan says. */
enum class GpuKind : std::uint8_t {
    Discrete,   /**< A card or chip of its own, with its own memory. */
    Integrated, /**< Part of the CPU, sharing the system's memory. */
    Software,   /**< Drawn by the CPU (lavapipe, SwiftShader). */
    Other,      /**< Virtual, or Vulkan can't say. */
};

/** The GPU a renderer chose, for a host choosing settings by it. */
struct GpuFacts {
    std::string   name;
    GpuKind       kind = GpuKind::Other;
    std::uint64_t memory = 0; /**< Bytes in its largest heap of its own memory (MemoryRoom::heap): an integrated GPU's is the system's it may use. */
};
GpuFacts RendererGpu(const Renderer &renderer);

} // namespace noktus
