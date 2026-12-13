#include "render/noktus_host.hpp"
#include "render/path_map.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <numbers>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "noktus/vulkan_renderer.hpp"
#include "platform/clock.hpp"
#include "platform/load_work_profile.hpp"
#include "platform/paths.hpp"
#include "render/draw3d.hpp"
#include "render/noktus_adapter.hpp"
#include "render/passes.hpp"
#include "render/renderer_calls.hpp"
#include "render/supersampling.hpp"
#include "render/foliage.hpp"
#include "render/sway.hpp"
#include "render/surface_detail.hpp"
#include "render/texture_registry.hpp"
#include "platform/png_image.hpp"
#include "platform/datapacks.hpp"
#include "data/data_read.hpp"
#include "ktx2.hpp"

namespace dc::render {

namespace {

// The way the shadows fall: the main light's, but never from lower than kLowestSun above the horizon (decision 3), y being up, as the towns' sun is held
// (EdLimitShadowLight): a dungeon's or an interior's main light can come in low, which would stretch a character's shadow across the room.
// The lowest the sun's shadows fall from, in degrees (SetMapCastsTallWhole): 27, or a forest's higher. Game thread.
float g_lowest_sun = 27.0f;

noktus::Vec3 ShadowsFallingFrom(const noktus::Vec3 &falling) {
    const float     kLowestSun = g_lowest_sun * std::numbers::pi_v<float> / 180.0f;
    const float     length = std::sqrt(falling.x * falling.x + falling.y * falling.y + falling.z * falling.z);
    const float     across = std::sqrt(falling.x * falling.x + falling.z * falling.z);
    if (!(length > 1e-6f)) {
        return falling;
    }
    if (!(across > 1e-6f)) {
        return {0.0f, -1.0f, 0.0f}; // straight up or down: from overhead
    }
    if (-falling.y / length >= std::sin(kLowestSun)) {
        return falling;
    }
    return {falling.x / across * std::cos(kLowestSun), -std::sin(kLowestSun), falling.z / across * std::cos(kLowestSun)};
}

// Whether Noktus draws the scene in linear light, where the game's light becomes modern light (ModernLight).
std::atomic<bool> g_linear = false;
// Whether bloom spreads light past white (VulkanHost::bloom above 0), which glows need.
std::atomic<bool> g_bloom = false;
std::atomic<bool> g_real_water = false;

// Whether the scene is outdoors (SetOutdoorLight). Game thread.
bool g_outdoors = false;
// How tall ground grass grows here (world::grass, NoktusSetGrassHeight). Game thread.
float g_grass_height = 0.0f;
bool  g_grass_outdoors_only = true;
// Where the map casts indoors (SetMapCastsBelow): up to this height. Game thread.
std::optional<float> g_map_casts_below;
// Whether the map's parts standing on the floor and rising past it cast their whole height (SetMapCastsTallWhole); and whether the draw being
// made is one (CastsWholeScope). Game thread.
bool g_tall_cast_whole = false;
bool g_casts_whole = false;

// Whether point lights reach the meshes drawn now (SetPointLit). Game thread.
bool g_point_lit = true;
// Whether the self-lit map drawn now is lit (SetPaintedLit). Game thread.
bool g_painted_lit = false;

// The game's world is y up. Outdoors, the ambient from the ground below as a share of that from the sky above: half, so the undersides of things are
// darker than what faces the sky, walls keeping the game's ambient; DC_NOKTUS_GROUND sets it, 1 for the game's ambient alike from every side, as it
// is indoors.
noktus::SceneLight SceneLightOfTheWorld() {
    static const float ground = [] {
        const char *asked = std::getenv("DC_NOKTUS_GROUND");
        return asked != nullptr ? std::strtof(asked, nullptr) : 0.5f;
    }();
    return {
        .up = {0.0f, 1.0f, 0.0f},
        .ground = g_outdoors ? ground : 1.0f
    };
}

bool SameSceneLight(const noktus::SceneLight &a, const noktus::SceneLight &b) {
    return a.up.x == b.up.x && a.up.y == b.up.y && a.up.z == b.up.z && a.ground == b.ground;
}

// A paletted texture, kept as the game gave it. Noktus has no palettes: what it draws is one of these through a palette, made as it's first drawn that way, and made again when either
// changes. The game draws one image through another's palette, for text colours, so it's the pair that counts.
struct Indexed {
    std::uint32_t                          width = 0;
    std::uint32_t                          height = 0;
    bool                                   has_alpha = true;
    std::vector<std::vector<std::uint8_t>> levels;
    std::uint64_t                          version = 1;
};

struct Palette {
    std::array<std::uint32_t, 256> colors = {};
    std::uint64_t                  version = 1;
};

struct Expanded {
    noktus::TextureId id = noktus::TextureId::None;
    std::uint64_t     indexed_version = 0;
    std::uint64_t     palette_version = 0;
};

// A surface-detail map in Noktus (render/surface_detail.hpp), shared by every texture whose maps are the same bake, as a house's sets for the times
// of day: gone with the last of them.
struct DetailMap {
    noktus::TextureId id = noktus::TextureId::None; // None: it couldn't be read
    int               users = 0;
};

// A texture's surface-detail maps: their paths as its document gave them, and once made, the maps they are.
struct Detailed {
    std::shared_ptr<const PortSurfaceMaps> maps;
    bool                                   made = false;
    noktus::TextureId                      normal = noktus::TextureId::None;
    noktus::TextureId                      occlusion = noktus::TextureId::None;
};

// A path's map (NoktusTexturePath), made in Noktus the first time it's drawn.
struct PathGround {
    PathMap           map;
    noktus::TextureId id = noktus::TextureId::None;
};

struct Mirror {
    std::unordered_map<gfx::TextureHandle, PathGround>       paths;       // the textures that are paths' ground
    std::unordered_map<std::string, DetailMap>               detail_maps; // by their first level's path
    std::unordered_map<gfx::TextureHandle, Detailed>         detailed;    // the textures that have maps
    std::string                                              path;
    SDL_Window                                              *window = nullptr;
    int                                                      ticks_since_report = 0;
    int                                                      most_samples = 4;   // supersampling the GPU's memory has room for at room_width x room_height
    int                                                      most_temporal_samples = 4; // and with TAA, which keeps frames
    int                                                      most_fsr_samples = 4;      // and with FSR, which keeps more
    std::uint32_t                                            room_width = 0;
    std::uint32_t                                            room_height = 0;
    int                                                      drawn_samples = 0;  // what the renderer was last told
    float                                                    drawn_scale = 0.0f; // and the render scale it was told
    std::unique_ptr<noktus::Renderer>                        renderer;
    std::unordered_map<gfx::TextureHandle, noktus::TextureId> textures;
    std::unordered_map<gfx::MeshHandle, noktus::MeshId>       meshes;
    std::unordered_map<gfx::MeshHandle, std::vector<float>>   mesh_occlusion; // a world model's, baked from its shape: kept for its updates
    std::unordered_map<gfx::TextureHandle, noktus::SurfaceId> surfaces;
    bool                                                     target_known = true; // false: drawing to a target Noktus lacks
    std::uint64_t                                            meshes_drawn = 0;
    std::uint64_t                                            frames_at_rate = 0;
    std::chrono::steady_clock::time_point                    rate_since;
    double                                                   frames_per_second = 0.0;
    bool                                                     play_seen = false; // the sun's shadows wanted since the last report: play, not a menu or the title
    std::optional<double>                                    play_gpu_ms;       // the GPU's time a frame over the last report's stretch of play (NoktusTakePlayGpuMs)
    std::unordered_map<gfx::TextureHandle, Indexed>          indexed;
    std::unordered_map<gfx::TextureHandle, Palette>          palettes;
    std::map<std::pair<gfx::TextureHandle, gfx::TextureHandle>, Expanded> expanded;
    std::set<gfx::TextureHandle>                             frame_images; // hold a picture of the frame, so they lie where it does
    std::mutex                                               lock;
    bool                                                     open = false;
    noktus::SceneLight                                       scene_light; // the scene light last given
    // Point lights wait for the world's camera, the first lit draw of the world in the tick: the scene they light is the one Noktus is given them in.
    std::vector<noktus::PointLight>                          lights_waiting;
    std::vector<noktus::ContactShadow>                                              contacts_waiting; // contact shadows given before the world's camera was known this tick
    std::unordered_set<std::uint64_t>                                               contact_keys;     // the contact shadows given this tick: one a character, whatever draws its shadow twice
    std::optional<noktus::Camera>                            world_camera; // this tick's, once a lit draw of the world has set it
    std::optional<noktus::Camera>                            camera;       // the camera last given, put back after a point light's
    float                                                                           sun_distance = 0.0f; // this tick's sun's shadow distance (SetSunShadows), 0 for no sun
    std::optional<noktus::Vec3>                                                     sun;                 // its direction, once the first lit draw of the world has given it
    std::optional<noktus::Vec3>                                                     sun_falling;         // the way its shadows fall, as given to Noktus then (ShadowsFallingFrom under that moment's lowest sun)
    bool                                                                            linear_ended = false; // EndLinearLight was asked this tick: a glow given after it would come too late for bloom
    bool                                                                            sun_before = false;  // the tick before had a sun: the game's shadows stay given way
    std::optional<noktus::Vec3>                                                     sun_falling_before;  // the way the tick before's sun's shadows fell (SunFalling)
    float                                                                           sun_distance_before = 0.0f; // and how far they reached
    std::optional<noktus::Pass>                              pass;
    bool                                                     on_screen = true;
    std::uint64_t                                            drawn = 0;
    std::uint64_t                                            skipped = 0;
    std::uint64_t                                            elsewhere = 0;
    noktus::ObjectKey                                        key = noktus::ObjectKey::None;
    bool                                                     still = false;
    float                                                    jump_distance = std::numeric_limits<float>::infinity();
    bool                                                     vertices_move = false;
    std::uint64_t                                            draws_at_tick_end = 0;
    std::uint64_t                                            draws_last_tick = 0;
    HdrOutput                                                hdr;
    NoktusHdr                                                hdr_asked = NoktusHdr::Off;
};

bool        g_failed = false;
bool        g_ready = false; // there's a window to draw on, or none is wanted
SDL_Window *g_game_window = nullptr;
NoktusSettings g_settings;
// For a swapchain that asks, on the render thread.
std::atomic<std::uint32_t> g_window_width = 0;
std::atomic<std::uint32_t> g_window_height = 0;

Mirror &State();

template <typename Work>
void Guarded(Work work) {
    try {
        work();
    } catch (const std::exception &error) {
        std::fprintf(stderr, "noktus: stopped: %s\n", error.what());
        if (g_game_window != nullptr) {
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Noktus Nimbus", error.what(), g_game_window);
        }
        std::_Exit(1); // nothing else can draw
    }
}

Mirror &State() {
    static Mirror mirror;
    return mirror;
}

const char *RequestedPath() {
    static const char *path = std::getenv("DC_NOKTUS_MIRROR");
    return path != nullptr && *path != '\0' ? path : nullptr;
}

bool InterpolationForcedOff() {
    const char *setting = std::getenv("DC_NOKTUS_INTERPOLATE");
    return setting != nullptr && std::string_view(setting) == "0";
}

void DropWindow(Mirror &mirror) {
    mirror.window = nullptr;
}

Pass FromNoktusPass(noktus::Pass pass);

void ReportGpu(const noktus::PaceReport &pace);

noktus::PaceReport ReportPace(Mirror &mirror) {
    const noktus::PaceReport pace = noktus::TakePace(*mirror.renderer);
    // Where the missed frames were held up (they needn't add up to them): sent late is the game or the render thread, GPU late the GPU (any wait in it
    // for the window's image too), waiting for the window and in time the display's side.
    char late[192] = "";
    if (pace.late_sent + pace.late_window + pace.late_done + pace.late_in_time != 0) {
        const int written = std::snprintf(late, sizeof(late), " (of them sent late %llu, waiting for the window %llu, GPU late %llu, in time %llu",
                                          static_cast<unsigned long long>(pace.late_sent), static_cast<unsigned long long>(pace.late_window),
                                          static_cast<unsigned long long>(pace.late_done), static_cast<unsigned long long>(pace.late_in_time));
        if (written > 0 && static_cast<std::size_t>(written) < sizeof(late)) {
            std::snprintf(late + written, sizeof(late) - static_cast<std::size_t>(written), pace.late_in_time != 0 ? " by %.1f ms or more)" : ")", pace.least_spare);
        }
    }
    std::fprintf(stderr, "noktus pacing: %llu frames, %llu ticks, mean %.2f ms, slowest 1%% %.2f ms, worst %.2f ms, held %llu, missed %llu%s, %d ahead, display timing %s, %s, target lead %.1f ms, work: frame %.3f ms, of it waiting %.3f ms, tick %.3f ms, link %.3f ms, %d workers, late pipelines %llu\n",
                 static_cast<unsigned long long>(pace.frames), static_cast<unsigned long long>(pace.ticks), pace.mean_interval, pace.slowest_1_percent, pace.worst_interval,
                 static_cast<unsigned long long>(pace.held), static_cast<unsigned long long>(pace.missed), late, pace.frames_ahead, pace.display_timing ? "yes" : "no", pace.variable ? "variable" : "fixed", pace.lead,
                 pace.mean_frame_work, pace.mean_frame_wait, pace.mean_tick_work, pace.mean_link_work, pace.workers, static_cast<unsigned long long>(pace.late_pipelines));
    ReportGpu(pace);
    return pace;
}

// How long the GPU took, by pass, and the memory it holds. With no window too (offscreen, as the harness runs), where pacing means nothing but these still do.
void ReportGpu(const noktus::PaceReport &pace) {
    const noktus::GpuMemory &memory = pace.memory;
    const std::string budget = memory.device_budget == 0 ? std::string()
                                                         : std::format("; the driver counts {:.0f} MB used of {:.0f} allowed", static_cast<double>(memory.device_usage) / 1048576.0,
                                                                       static_cast<double>(memory.device_budget) / 1048576.0);
    std::fprintf(stderr, "noktus memory: %llu objects (most %llu) in %llu blocks, %.0f MB in the GPU's memory (most %.0f), %.0f MB in the host's%s\n",
                 static_cast<unsigned long long>(memory.objects), static_cast<unsigned long long>(memory.most_objects), static_cast<unsigned long long>(memory.blocks),
                 static_cast<double>(memory.device_bytes) / 1048576.0, static_cast<double>(memory.most_device_bytes) / 1048576.0, static_cast<double>(memory.host_bytes) / 1048576.0,
                 budget.c_str());
    const noktus::GpuTimes &gpu = pace.gpu;
    if (!gpu.measured) {
        std::fprintf(stderr, "noktus gpu: not timed, as this GPU can't time its work\n");
        return;
    }
    // Passes in the order the game draws them, so that one report reads against the next.
    std::string passes;
    for (std::size_t i = 0; i < gpu.mean_pass.size(); i++) {
        if (gpu.mean_pass[i] >= 0.0005) {
            passes += std::format(", {} {:.3f}", PassName(FromNoktusPass(static_cast<noktus::Pass>(i))), gpu.mean_pass[i]);
        }
    }
    // How long frames waited between being sent and the GPU beginning them (or the window giving back the image they're drawn into), where the GPU's clock
    // can be read beside the host's; and saying so where it can't, so a report without the figure isn't taken for one where nothing waited.
    const std::string queued = gpu.mean_queued >= 0.0 ? std::format("; begun after sending: mean {:.3f} ms, most {:.3f} ms", gpu.mean_queued, gpu.most_queued)
                               : !gpu.clock_read     ? std::string("; begun after sending: not known, as the GPU's clock can't be read beside the host's")
                                                     : std::string();
    std::fprintf(stderr,
                 "noktus gpu: %llu frames, mean %.3f ms, worst %.3f ms; before the scene: shadows %.3f, occlusion %.3f, reflection %.3f, probe %.3f; by pass%s, "
                 "finishing %.3f%s\n",
                 static_cast<unsigned long long>(gpu.frames), gpu.mean_frame, gpu.worst_frame, gpu.mean_shadows, gpu.mean_occlusion, gpu.mean_reflection,
                 gpu.mean_probe, passes.c_str(), gpu.mean_finish, queued.c_str());
}

// With DC_NOKTUS_MOTION_OUT=<prefix>, the last tick drawn halfway, then at its end, and the second frame's motion: what the harness's motion check moves
// the first along to compare with the second. Pictures as PNG, motion (x then y, a pixel each) and reactive as raw 32-bit floats, their size in a JSON beside.
void WriteMotionPair(Mirror &mirror) {
    const char *prefix = std::getenv("DC_NOKTUS_MOTION_OUT");
    if (prefix == nullptr || *prefix == '\0') {
        return;
    }
    std::uint32_t                   width = 0;
    std::uint32_t                   height = 0;
    const std::vector<std::uint8_t> first = noktus::ReadMoment(*mirror.renderer, 0.5f, &width, &height);
    const std::vector<std::uint8_t> second = noktus::ReadMoment(*mirror.renderer, 1.0f, &width, &height);
    const noktus::MotionPicture     motion = noktus::ReadMotion(*mirror.renderer);
    if (first.empty() || second.empty() || motion.motion.empty()) {
        return;
    }
    const std::string base = prefix;
    gfx::WritePng(base + ".first.png", first.data(), width, height);
    gfx::WritePng(base + ".second.png", second.data(), width, height);
    std::ofstream(base + ".motion.f32", std::ios::binary).write(reinterpret_cast<const char *>(motion.motion.data()), static_cast<std::streamsize>(motion.motion.size() * sizeof(float)));
    std::ofstream(base + ".reactive.f32", std::ios::binary)
        .write(reinterpret_cast<const char *>(motion.reactive.data()), static_cast<std::streamsize>(motion.reactive.size() * sizeof(float)));
    std::ofstream(base + ".motion.json") << std::format(R"({{"width": {}, "height": {}, "continues": {}}})", motion.width, motion.height, motion.continues);
}

void WriteLastPicture() {
    Mirror &mirror = State();
    if (mirror.renderer) {
        Guarded([&] {
            WriteMotionPair(mirror);
            if (mirror.path.empty()) {
                return;
            }
            std::uint32_t                   width = 0;
            std::uint32_t                   height = 0;
            const std::vector<std::uint8_t> pixels = noktus::ReadScreen(*mirror.renderer, &width, &height);
            if (!pixels.empty()) {
                gfx::WritePng(mirror.path, pixels.data(), width, height);
            }
            if (const std::optional<float> moment = NoktusMoment()) {
                const std::vector<std::uint8_t> between = noktus::ReadMoment(*mirror.renderer, *moment, &width, &height);
                if (!between.empty()) {
                    gfx::WritePng(std::filesystem::path(mirror.path).replace_extension(".between.png"), between.data(), width, height);
                }
            }
        });
        std::fprintf(stderr, "noktus mirror: %llu drawn, %llu skipped for a texture it lacks, %llu to other targets, %llu dropped, %zu paletted pictures\n",
                     static_cast<unsigned long long>(mirror.drawn + mirror.meshes_drawn), static_cast<unsigned long long>(mirror.skipped),
                     static_cast<unsigned long long>(mirror.elsewhere), static_cast<unsigned long long>(mirror.renderer->DroppedDraws()), mirror.expanded.size());
        if (mirror.window != nullptr) {
            ReportPace(mirror);
        } else {
            ReportGpu(noktus::TakePace(*mirror.renderer));
        }
        mirror.renderer.reset();
        DropWindow(mirror);
        // Nothing here means anything to a renderer started after this one.
        mirror.textures.clear();
        mirror.meshes.clear();
        mirror.mesh_occlusion.clear();
        mirror.surfaces.clear();
        mirror.indexed.clear();
        mirror.palettes.clear();
        mirror.expanded.clear();
        mirror.frame_images.clear();
        mirror.detailed.clear();
        mirror.detail_maps.clear();
        for (auto &[texture, path] : mirror.paths) {
            path.id = noktus::TextureId::None; // the renderer's gone with it; made again in the next one when drawn
        }
        mirror.frames_at_rate = 0;
        mirror.frames_per_second = 0.0;
        mirror.rate_since = std::chrono::steady_clock::now();
    }
}

noktus::PresentMode ToPresentMode(gfx::PresentMode mode) {
    switch (mode) {
        case gfx::PresentMode::Mailbox:
            return noktus::PresentMode::Fast;
        case gfx::PresentMode::Immediate:
            return noktus::PresentMode::Off;
        case gfx::PresentMode::Fifo:
            break;
    }
    return noktus::PresentMode::VSync;
}

// Unnamed has no counterpart, since Noktus keeps the last pass named: a trace counts draws there, and there should be none.
// Switches with no default, so that -Wswitch warns of a pass added on either side without a counterpart.
std::optional<noktus::Pass> ToNoktusPass(Pass pass) {
    switch (pass) {
        case Pass::Unnamed:
        case Pass::Count:
            return std::nullopt;
        case Pass::TextureAnimation:
            return noktus::Pass::TextureAnimation;
        case Pass::Sky:
            return noktus::Pass::Sky;
        case Pass::Ground:
            return noktus::Pass::Ground;
        case Pass::Fishing:
            return noktus::Pass::Fishing;
        case Pass::Water:
            return noktus::Pass::Water;
        case Pass::DepthOfField:
            return noktus::Pass::DepthOfField;
        case Pass::Characters:
            return noktus::Pass::Characters;
        case Pass::Shadows:
            return noktus::Pass::Shadows;
        case Pass::MovingParts:
            return noktus::Pass::MovingParts;
        case Pass::Effects:
            return noktus::Pass::Effects;
        case Pass::LensFlare:
            return noktus::Pass::LensFlare;
        case Pass::Overlay:
            return noktus::Pass::Overlay;
        case Pass::Menu:
            return noktus::Pass::Menu;
        case Pass::Fade:
            return noktus::Pass::Fade;
        case Pass::Title:
            return noktus::Pass::Title;
        case Pass::Opening:
            return noktus::Pass::Opening;
        case Pass::Attract:
            return noktus::Pass::Attract;
        case Pass::Screen:
            return noktus::Pass::Screen;
    }
    return std::nullopt;
}

Pass FromNoktusPass(noktus::Pass pass) {
    switch (pass) {
        case noktus::Pass::TextureAnimation:
            return Pass::TextureAnimation;
        case noktus::Pass::Sky:
            return Pass::Sky;
        case noktus::Pass::Ground:
            return Pass::Ground;
        case noktus::Pass::Fishing:
            return Pass::Fishing;
        case noktus::Pass::Water:
            return Pass::Water;
        case noktus::Pass::DepthOfField:
            return Pass::DepthOfField;
        case noktus::Pass::Characters:
            return Pass::Characters;
        case noktus::Pass::Shadows:
            return Pass::Shadows;
        case noktus::Pass::MovingParts:
            return Pass::MovingParts;
        case noktus::Pass::Effects:
            return Pass::Effects;
        case noktus::Pass::LensFlare:
            return Pass::LensFlare;
        case noktus::Pass::Overlay:
            return Pass::Overlay;
        case noktus::Pass::Menu:
            return Pass::Menu;
        case noktus::Pass::Fade:
            return Pass::Fade;
        case noktus::Pass::Title:
            return Pass::Title;
        case noktus::Pass::Opening:
            return Pass::Opening;
        case noktus::Pass::Attract:
            return Pass::Attract;
        case noktus::Pass::Screen:
            return Pass::Screen;
        case noktus::Pass::Count:
            break;
    }
    return Pass::Unnamed;
}

const char *HdrName(NoktusHdr mode) {
    return mode == NoktusHdr::Hdr10 ? "hdr10" : mode == NoktusHdr::ScRgb ? "scrgb"
                                                                         : "off";
}

// Windows says how bright it shows SDR's white and how far past that the display goes, and those are what HDR starts from.
HdrOutput HdrForWindow(Mirror &mirror) {
    NoktusSettings settings = g_settings;
    if (const char *const asked = std::getenv("DC_NOKTUS_HDR")) {
        const std::string_view mode = asked;
        if (mode == "hdr10" || mode == "scrgb" || mode == "off") {
            settings.hdr = mode == "hdr10" ? NoktusHdr::Hdr10 : mode == "scrgb" ? NoktusHdr::ScRgb
                                                                                : NoktusHdr::Off;
        } else {
            static const bool warned = (std::fprintf(stderr, "DC_NOKTUS_HDR: %s isn't hdr10, scrgb or off, so the setting stands\n", asked), true);
            static_cast<void>(warned);
        }
    }
    const char *const force = std::getenv("DC_NOKTUS_HDR_FORCE");
    settings.force_hdr = force != nullptr && std::string_view(force) == "1";
    const SDL_PropertiesID properties = SDL_GetWindowProperties(mirror.window);
    const float            white = SDL_GetFloatProperty(properties, SDL_PROP_WINDOW_SDR_WHITE_LEVEL_FLOAT, 1.0f);
    // SDL's flag means there's room past SDR's white, which a dim panel with SDR's brightness turned up doesn't have. Any white but 1 says HDR is on all the same.
    const bool      display_hdr = SDL_GetBooleanProperty(properties, SDL_PROP_WINDOW_HDR_ENABLED_BOOLEAN, false) || white != 1.0f;
    const HdrOutput output = ChooseHdr(settings, display_hdr, white, SDL_GetFloatProperty(properties, SDL_PROP_WINDOW_HDR_HEADROOM_FLOAT, 1.0f));
    if (output != mirror.hdr || settings.hdr != mirror.hdr_asked) {
        if (settings.hdr != NoktusHdr::Off && output.mode == NoktusHdr::Off) {
            std::fprintf(stderr, "noktus: %s asked for, but the display isn't in HDR, so it stays SDR\n", HdrName(settings.hdr));
        } else if (output.mode != NoktusHdr::Off) {
            std::fprintf(stderr, "noktus: %s asked for, the display %s in HDR, paper white %.0f nits, peak %.0f nits\n", HdrName(output.mode), display_hdr ? "is" : "isn't said to be", output.paper_white, output.peak);
        }
    }
    mirror.hdr = output;
    mirror.hdr_asked = settings.hdr;
    return output;
}

noktus::DisplayOutput ToDisplayOutput(NoktusHdr mode) {
    return mode == NoktusHdr::ScRgb ? noktus::DisplayOutput::ScRgb : mode == NoktusHdr::Hdr10 ? noktus::DisplayOutput::Hdr10
                                                                                              : noktus::DisplayOutput::Sdr;
}

// Water's reflections as the settings say, unless DC_NOKTUS_REFLECTIONS (planar or screen) asks otherwise, for comparing.
bool PlanarReflections(const NoktusSettings &settings) {
    if (const char *reflections = std::getenv("DC_NOKTUS_REFLECTIONS")) {
        return std::string_view(reflections) != "screen";
    }
    return settings.planar_reflections;
}

// The Shadows row's steps, Low to Ultra: the sun's map, texels a side, and how far its shadows reach by the area's own distance. High is what was
// drawn before there was a row. The map's size is what costs (measured in Noktus's step 12, slice 4: a 1024 map about 0.1 to 0.4 ms less on the
// RTX 3070 at 1080p, a 4096 one 0.4 to 0.5 more); the reach costs next to nothing, and spreads the map's texels further, so blurs.
constexpr std::uint32_t kShadowMapSizes[] = {1024, 2048, 2048, 4096};
constexpr float         kShadowReaches[] = {0.5f, 0.75f, 1.0f, 1.5f};

int ShadowQuality(const NoktusSettings &settings) {
    return std::clamp(settings.shadow_quality, 0, 3);
}

// Each of the Quality page's own rows as the settings say, unless its DC_NOKTUS_* switch asks otherwise, for comparing: the switch wins.
bool AmbientOcclusion(const NoktusSettings &settings) {
    if (const char *occlusion = std::getenv("DC_NOKTUS_AO")) {
        return std::string_view(occlusion) != "0";
    }
    return settings.ambient_occlusion;
}

float Bloom(const NoktusSettings &settings) {
    if (const char *bloom = std::getenv("DC_NOKTUS_BLOOM")) {
        return std::strtof(bloom, nullptr);
    }
    return g_linear && settings.glow ? 1.0f : 0.0f;
}

float WaterClarity(const NoktusSettings &settings) {
    if (const char *clarity = std::getenv("DC_NOKTUS_WATER_CLARITY")) {
        return std::strtof(clarity, nullptr);
    }
    return settings.real_water ? noktus::VulkanHost{}.water_clarity : 0.0f;
}

std::uint32_t PointLights(const NoktusSettings &settings) {
    return static_cast<std::uint32_t>(std::clamp(settings.point_lights, 0, 256));
}

// The flags Chronicle's own drawing goes by (what it gives as glows, water it hands Noktus to draw as water), kept with what Noktus is told.
void NoteQuality(float bloom, float clarity) {
    g_bloom = bloom > 0.0f && std::isfinite(bloom);
    g_real_water = clarity > 0.0f && std::isfinite(clarity);
}

// The supersampling the GPU's memory has room for with this anti-aliasing, as last worked out.
int MostSamples(const Mirror &mirror, NoktusAntiAliasing mode) {
    return mode == NoktusAntiAliasing::Fsr ? mirror.most_fsr_samples : mode == NoktusAntiAliasing::Taa ? mirror.most_temporal_samples : mirror.most_samples;
}

// The supersampling asked for, held to what the GPU's memory has room for at the window's size. That's worked out again when the window changes size
// or the settings do, not as the budget drifts, so that the picture's size doesn't come and go with what other programs hold.
void ApplySupersampling(Mirror &mirror, bool settings_changed) {
    const noktus::MemoryRoom room = noktus::RoomFor(*mirror.renderer);
    if (settings_changed || room.window_width != mirror.room_width || room.window_height != mirror.room_height) {
        mirror.room_width = room.window_width;
        mirror.room_height = room.window_height;
        const GpuRoom gpu = {.heap = room.heap, .budget = room.budget};
        mirror.most_samples = MostSupersamplingFor(gpu, room.window_width, room.window_height, FramesKept::None);
        mirror.most_temporal_samples = MostSupersamplingFor(gpu, room.window_width, room.window_height, FramesKept::Taa);
        mirror.most_fsr_samples = MostSupersamplingFor(gpu, room.window_width, room.window_height, FramesKept::Fsr);
    }
    const int most = MostSamples(mirror, g_settings.anti_aliasing);
    const int samples = std::min(std::clamp(g_settings.supersampling, 1, 4), most);
    // DC_NOKTUS_RENDER_SCALE, read once: a number, or it's ignored.
    static const std::optional<float> forced = [] -> std::optional<float> {
        const char *const asked = std::getenv("DC_NOKTUS_RENDER_SCALE");
        if (asked == nullptr) {
            return std::nullopt;
        }
        char       *end = nullptr;
        const float value = std::strtof(asked, &end);
        return end != asked && *end == '\0' && std::isfinite(value) ? std::optional<float>(value) : std::nullopt;
    }();
    NoktusSettings settings = g_settings;
    if (forced) {
        settings.render_scale = *forced;
        settings.render_height = 0;
    }
    const float scale = NoktusRenderScale(settings, room.window_height, samples);
    if (samples == mirror.drawn_samples && scale == mirror.drawn_scale) {
        return;
    }
    if (samples < g_settings.supersampling && samples != mirror.drawn_samples) {
        const std::string why = room.budget != 0 ? std::format("{:.0f} MB the system allows of the GPU's {:.0f}", static_cast<double>(room.budget) / 1048576.0,
                                                               static_cast<double>(room.heap) / 1048576.0)
                                                 : std::format("the GPU's {:.0f} MB, its driver giving no budget", static_cast<double>(room.heap) / 1048576.0);
        std::fprintf(stderr, "noktus: supersampling held to %dx of %dx, for a %ux%u window in %s\n", samples, g_settings.supersampling, room.window_width,
                     room.window_height, why.c_str());
    }
    if (scale != mirror.drawn_scale) {
        std::fprintf(stderr, "noktus: drawn at %.0f%% of the %ux%u window\n", static_cast<double>(scale) * 100.0, room.window_width, room.window_height);
    }
    noktus::SetRenderScale(*mirror.renderer, scale);
    mirror.drawn_samples = samples;
    mirror.drawn_scale = scale;
}

// The setting, unless DC_NOKTUS_ANTI_ALIASING says otherwise for a scripted run.
noktus::AntiAliasing ToAntiAliasing(NoktusAntiAliasing mode) {
    if (const char *forced = std::getenv("DC_NOKTUS_ANTI_ALIASING")) {
        std::string asked = forced;
        std::ranges::transform(asked, asked.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        mode = asked == "fsr"    ? NoktusAntiAliasing::Fsr
               : asked == "taa"  ? NoktusAntiAliasing::Taa
               : asked == "smaa" ? NoktusAntiAliasing::Smaa
                                 : NoktusAntiAliasing::Off;
    }
    switch (mode) {
        case NoktusAntiAliasing::Smaa:
            return noktus::AntiAliasing::Smaa;
        case NoktusAntiAliasing::Taa:
            return noktus::AntiAliasing::Taa;
        case NoktusAntiAliasing::Fsr:
            return noktus::AntiAliasing::Fsr;
        case NoktusAntiAliasing::Off:
            break;
    }
    return noktus::AntiAliasing::Off;
}

void Start(Mirror &mirror) {
    if (mirror.renderer) {
        return;
    }
    mirror.path = RequestedPath() != nullptr ? RequestedPath() : "";
    const gfx::LogicalMapping mapping = gfx::GetLogicalMapping(gfx::kMainTarget);
    noktus::VulkanHost        host;
    host.pixel_size = [width = mapping.pixel_width, height = mapping.pixel_height](std::uint32_t *w, std::uint32_t *h) {
        *w = width;
        *h = height;
    };
    if (g_game_window != nullptr) {
        mirror.window = g_game_window;
        std::uint32_t      count = 0;
        const char *const *names = SDL_Vulkan_GetInstanceExtensions(&count);
        host.instance_extensions.assign(names, names + count);
        host.create_surface = [window = mirror.window](void *instance, void **surface) {
            return SDL_Vulkan_CreateSurface(window, static_cast<VkInstance>(instance), nullptr, reinterpret_cast<VkSurfaceKHR *>(surface));
        };
        int width = 0;
        int height = 0;
        SDL_GetWindowSizeInPixels(mirror.window, &width, &height);
        g_window_width.store(static_cast<std::uint32_t>(width));
        g_window_height.store(static_cast<std::uint32_t>(height));
        host.pixel_size = [](std::uint32_t *w, std::uint32_t *h) {
            *w = g_window_width.load();
            *h = g_window_height.load();
        };
        host.paced = true;
        host.tick_rate = ClockTickRate();
        const HdrOutput output = HdrForWindow(mirror);
        host.display_output = ToDisplayOutput(output.mode);
        host.paper_white = output.paper_white;
        host.peak_brightness = output.peak;
        if (const char *cushion = std::getenv("DC_NOKTUS_CUSHION")) {
            host.cushion = std::strtod(cushion, nullptr);
        }
    }
    if (const char *paint = std::getenv("DC_NOKTUS_PAINT_WINDOW")) {
        host.paint_window = std::string_view(paint) == "1";
    }
    if (const char *target = std::getenv("DC_NOKTUS_TARGET_TIMES")) {
        host.target_present_times = std::string_view(target) != "0";
    }
    host.frame_width = gfx::LogicalWidth();
    host.frame_height = gfx::LogicalHeight();
    host.interpolate = g_settings.interpolate && !InterpolationForcedOff();
    host.present_mode = ToPresentMode(g_settings.present_mode);
    host.frame_limit = g_settings.max_fps;
    host.anisotropy = g_settings.anisotropy;
    host.anti_aliasing = ToAntiAliasing(g_settings.anti_aliasing);
    // Not supersampled until it's known there's room: ApplySupersampling raises it once the renderer can say what the GPU has.
    host.render_scale = 1.0f;
    host.taa_ready = true; // so the Options screen can turn it on without a pause
    // Beside config.json, so that it goes wherever the player's settings do.
    host.pipeline_cache = PathsSaveRoot() / "noktus_pipelines.cache";
    if (const char *view = std::getenv("DC_NOKTUS_CLASS_VIEW")) {
        host.class_view = std::string_view(view) == "1";
    }
    // Step 7: the scene in linear light, on since 2026-11-12, the owner's choice; DC_NOKTUS_LINEAR=0 draws it in the display's encoding, to compare.
    host.linear = true;
    if (const char *linear = std::getenv("DC_NOKTUS_LINEAR")) {
        host.linear = std::string_view(linear) != "0";
    }
    g_linear = host.linear;
    // Bloom: light past white spreading around what gives it, with the linear scene, Quality's Glow row; DC_NOKTUS_BLOOM sets its strength, 0 for none.
    host.bloom = Bloom(g_settings);
    // Water's colour by depth (Noktus's VulkanHost::water_clarity), Quality's Water row; DC_NOKTUS_WATER_CLARITY sets it, in the world's units, 0 for
    // water as the game drew it.
    host.water_clarity = WaterClarity(g_settings);
    NoteQuality(host.bloom, host.water_clarity);
    host.shadow_map_size = kShadowMapSizes[ShadowQuality(g_settings)];
    host.point_lights = PointLights(g_settings);
    // The game's world is about ten units to a metre (Toan stands about 14): water's waves and ambient occlusion's reach are sized by it.
    host.world_units_per_metre = 10.0f;
    // A tick's first playing, never shown, leaving the screen alone where nothing reads it back (Noktus's step 12), on; DC_NOKTUS_LEAN_TICKS=0 draws
    // it whole, to compare.
    if (const char *lean = std::getenv("DC_NOKTUS_LEAN_TICKS")) {
        host.lean_ticks = std::string_view(lean) != "0";
    }
    // A frame drawn smaller than the window goes out in one draw where nothing else needs the window's picture (Noktus's step 12, for large windows);
    // DC_NOKTUS_OUTPUT_IN_ONE=0 draws the window's own target first, to compare.
    if (const char *one = std::getenv("DC_NOKTUS_OUTPUT_IN_ONE")) {
        host.output_in_one = std::string_view(one) != "0";
    }
    // The sun's far cascades kept between a tick's frames (Noktus's step 12), on; DC_NOKTUS_SHADOW_CACHE=0 draws them every frame, to compare.
    if (const char *cache = std::getenv("DC_NOKTUS_SHADOW_CACHE")) {
        host.keep_far_cascades = std::string_view(cache) != "0";
    }
    // Ambient occlusion (Noktus's step 9), Quality's row; DC_NOKTUS_AO=0 leaves it out, 1 puts it in, to compare.
    host.ambient_occlusion = AmbientOcclusion(g_settings);
    // DC_NOKTUS_NO_REBAR=1: Noktus's buffers kept out of the GPU's memory the CPU can map, to measure a card without resizable BAR.
    if (const char *rebar = std::getenv("DC_NOKTUS_NO_REBAR")) {
        host.no_resizable_bar = std::string_view(rebar) == "1";
    }
    // DC_NOKTUS_AO_STRENGTH (0 for none) and DC_NOKTUS_AO_RADIUS (in metres) tune it, by eye; anything but a number leaves Noktus's own.
    const auto number = [](const char *name, float *into) {
        if (const char *asked = std::getenv(name)) {
            char       *end = nullptr;
            const float wanted = std::strtof(asked, &end);
            if (end != asked && *end == '\0') {
                *into = wanted;
            }
        }
    };
    number("DC_NOKTUS_AO_STRENGTH", &host.occlusion_strength);
    number("DC_NOKTUS_AO_RADIUS", &host.occlusion_radius);
    host.planar_reflections = PlanarReflections(g_settings);
    // Step 11: fog mixed in the display's encoding, as the game's, by the owner's choice (2026-11-18: in light, Matataki's bright fog washed its
    // dark distance grey); DC_NOKTUS_FOG_LIGHT=1 mixes it in light, to compare.
    if (const char *fog = std::getenv("DC_NOKTUS_FOG_LIGHT")) {
        host.fog_in_light = std::string_view(fog) == "1";
    }
    if (const char *toe = std::getenv("DC_NOKTUS_TONE_TOE")) {
        host.tone_map_toe = std::strtof(toe, nullptr);
    }
    if (const char *motion = std::getenv("DC_NOKTUS_MOTION")) {
        host.motion = std::string_view(motion) == "1";
    }
    if (const char *view = std::getenv("DC_NOKTUS_MOTION_VIEW"); view != nullptr && std::string_view(view) == "1") {
        host.motion = host.motion_view = true;
    }
    if (const char *workers = std::getenv("DC_NOKTUS_WORKERS")) {
        host.workers = static_cast<int>(std::strtol(workers, nullptr, 10));
    }
    if (const char *from = std::getenv("DC_NOKTUS_PARALLEL_FROM")) {
        host.parallel_from = std::strtoull(from, nullptr, 10);
    }
    try {
        mirror.renderer = noktus::CreateVulkanRenderer(host);
    } catch (...) {
        DropWindow(mirror);
        throw;
    }
    std::fprintf(stderr, "noktus: drawing on %s, window: %s\n", noktus::RendererDeviceName(*mirror.renderer).c_str(), noktus::DescribeWindow(*mirror.renderer).c_str());
    mirror.drawn_samples = 1; // as host.render_scale started it
    mirror.drawn_scale = 1.0f;
    ApplySupersampling(mirror, true);
    mirror.textures[gfx::kPreviousFrame] = mirror.renderer->LastFrame();
    if (const std::optional<noktus::Pass> pass = ToNoktusPass(CurrentPass())) {
        mirror.renderer->SetPass(*pass);
    }
    std::atexit(WriteLastPicture);
}

// The game's vertices as Noktus's; the first's occlusion baked from its model's shape `occlusion[first]` on, where it has it (1 past it).
std::vector<noktus::Vertex3D> Converted(std::span<const gfx::Vertex3D> vertices, std::span<const float> occlusion = {}, std::size_t first = 0) {
    std::vector<noktus::Vertex3D> out;
    out.reserve(vertices.size());
    for (const gfx::Vertex3D &vertex : vertices) {
        noktus::Vertex3D made;
        if (first + out.size() < occlusion.size()) {
            made.occlusion = occlusion[first + out.size()];
        }
        made.position = {vertex.position[0], vertex.position[1], vertex.position[2]};
        made.normal = {vertex.normal[0], vertex.normal[1], vertex.normal[2]};
        made.u = vertex.uv[0];
        made.v = vertex.uv[1];
        made.color = {static_cast<float>(vertex.color[0]) / 128.0f, static_cast<float>(vertex.color[1]) / 128.0f,
                      static_cast<float>(vertex.color[2]) / 128.0f, static_cast<float>(vertex.color[3]) / 128.0f};
        out.push_back(made);
    }
    return out;
}

std::optional<noktus::TextureId> Expand(Mirror &mirror, gfx::TextureHandle texture, gfx::TextureHandle palette) {
    const auto image = mirror.indexed.find(texture);
    const auto colors = mirror.palettes.find(palette);
    if (image == mirror.indexed.end() || colors == mirror.palettes.end()) {
        return std::nullopt;
    }
    Expanded &made = mirror.expanded[{texture, palette}];
    Guarded([&] {
        if (made.id == noktus::TextureId::None) {
            noktus::TextureDesc desc;
            desc.width = image->second.width;
            desc.height = image->second.height;
            desc.levels = static_cast<std::uint32_t>(image->second.levels.size());
            desc.has_alpha = image->second.has_alpha;
            made.id = mirror.renderer->CreateTexture(desc);
        }
        if (made.indexed_version == image->second.version && made.palette_version == colors->second.version) {
            return;
        }
        std::vector<std::uint32_t> pixels;
        for (std::size_t level = 0; level < image->second.levels.size(); level++) {
            const std::vector<std::uint8_t> &indices = image->second.levels[level];
            pixels.resize(indices.size());
            std::ranges::transform(indices, pixels.begin(), [&](std::uint8_t index) { return colors->second.colors[index]; });
            const std::uint32_t width = std::max(image->second.width >> level, 1u);
            const std::uint32_t height = std::max(image->second.height >> level, 1u);
            mirror.renderer->UpdateTexture(made.id, static_cast<std::uint32_t>(level), {0, 0, width, height}, std::span(reinterpret_cast<const std::uint8_t *>(pixels.data()), pixels.size() * 4));
        }
        made.indexed_version = image->second.version;
        made.palette_version = colors->second.version;
    });
    if (made.id == noktus::TextureId::None) {
        return std::nullopt;
    }
    return made.id;
}

// What Noktus knows a texture as, in the way this draw uses it.
std::optional<noktus::TextureId> Sampled(Mirror &mirror, const gfx::TextureBinding &binding) {
    const auto found = mirror.textures.find(binding.texture);
    if (found != mirror.textures.end()) {
        return found->second;
    }
    return Expand(mirror, binding.texture, binding.palette);
}

// How much light of its own a frame marked as a light gives, as a share of it as drawn: with the linear scene, enough to pass white and bloom.
// DC_NOKTUS_LIGHTS sets it, 0 for none.
float LightShare() {
    static const float share = [] {
        const char *asked = std::getenv("DC_NOKTUS_LIGHTS");
        return asked != nullptr ? std::strtof(asked, nullptr) : 1.0f;
    }();
    return share;
}

// A mesh draw as Noktus takes it, or false for one it can't take yet.
// The level below, each texel the mean of the two by two above it; a normal map's made unit again (in red and green; blue worked out by the shader).
std::vector<std::uint8_t> HalveMap(const std::vector<std::uint8_t> &above, int width, int height, bool normal) {
    const int                 half_width = std::max(width / 2, 1);
    const int                 half_height = std::max(height / 2, 1);
    std::vector<std::uint8_t> below(static_cast<std::size_t>(half_width) * half_height * 4);
    for (int y = 0; y < half_height; y++) {
        for (int x = 0; x < half_width; x++) {
            float sum[4] = {};
            for (int d = 0; d < 4; d++) {
                const int sx = std::min(x * 2 + d % 2, width - 1);
                const int sy = std::min(y * 2 + d / 2, height - 1);
                for (int c = 0; c < 4; c++) {
                    sum[c] += above[(static_cast<std::size_t>(sy) * width + sx) * 4 + c] / 4.0f;
                }
            }
            std::uint8_t *texel = &below[(static_cast<std::size_t>(y) * half_width + x) * 4];
            if (normal) {
                float v[3];
                for (int c = 0; c < 3; c++) {
                    v[c] = sum[c] / 127.5f - 1.0f;
                }
                const float length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
                for (int c = 0; c < 3; c++) {
                    texel[c] = static_cast<std::uint8_t>(std::lround(((length > 1e-6f ? v[c] / length : (c == 2 ? 1.0f : 0.0f)) + 1.0f) * 127.5f));
                }
                texel[3] = 255;
            } else {
                for (int c = 0; c < 4; c++) {
                    texel[c] = static_cast<std::uint8_t>(std::lround(sum[c]));
                }
            }
        }
    }
    return below;
}

// A surface-detail map (render/surface_detail.hpp), made once: from a pack, its picture at the first level's path (a PNG or an RGBA KTX2, any
// size, its levels made here); otherwise the data's levels as they are, BC5 for a normal map, BC4 for occlusion. None if neither can be read.
noktus::TextureId MapTexture(Mirror &mirror, const std::vector<std::string> &levels, bool normal, bool green_up) {
    if (levels.empty()) {
        return noktus::TextureId::None;
    }
    noktus::TextureId made = noktus::TextureId::None;
    const std::size_t dot = levels.front().rfind('.');
    const std::string base = dot != std::string::npos && levels.front().find('/', dot) == std::string::npos ? levels.front().substr(0, dot) : levels.front();
    const std::array<std::string, 2> alternatives = {base + ".ktx2", base + ".png"};
    std::vector<std::uint8_t>        bytes;
    if (const vfs::Ref picture = platform::datapacks::FindFirst(alternatives); picture && vfs::Read(picture, bytes)) {
        std::vector<std::uint8_t> rgba;
        int                       width = 0;
        int                       height = 0;
        std::uint32_t             ktx2_width = 0;
        std::uint32_t             ktx2_height = 0;
        bool                      read = false;
        if (dcdata::ktx2::IsKtx2(bytes)) {
            read = dcdata::ktx2::Decode(bytes, ktx2_width, ktx2_height, rgba);
            width = static_cast<int>(ktx2_width);
            height = static_cast<int>(ktx2_height);
        } else {
            read = platform::PngDecodeRgba(bytes, width, height, rgba);
        }
        if (read && width > 0 && height > 0) {
            if (normal && green_up) {
                for (std::size_t i = 1; i < rgba.size(); i += 4) {
                    rgba[i] = static_cast<std::uint8_t>(255 - rgba[i]); // to the baked maps' green, down the picture, as the shader reads it
                }
            }
            std::vector<std::vector<std::uint8_t>> chain = {std::move(rgba)};
            std::vector<std::pair<int, int>>        sizes = {{width, height}};
            while (sizes.back().first > 1 || sizes.back().second > 1) {
                chain.push_back(HalveMap(chain.back(), sizes.back().first, sizes.back().second, normal));
                sizes.emplace_back(std::max(sizes.back().first / 2, 1), std::max(sizes.back().second / 2, 1));
            }
            Guarded([&] {
                made = mirror.renderer->CreateTexture({.name = "surface detail", .width = static_cast<std::uint32_t>(width), .height = static_cast<std::uint32_t>(height),
                                                       .levels = static_cast<std::uint32_t>(chain.size()), .has_alpha = false});
                for (std::size_t level = 0; level < chain.size(); level++) {
                    mirror.renderer->UpdateTexture(made, static_cast<std::uint32_t>(level),
                                                   {0, 0, static_cast<std::uint32_t>(sizes[level].first), static_cast<std::uint32_t>(sizes[level].second)}, chain[level]);
                }
            });
        } else {
            std::fprintf(stderr, "datapacks: %s: a surface map the game can't read; not used\n", picture.Display().c_str());
        }
    }
    if (made == noktus::TextureId::None) {
        std::vector<std::vector<std::uint8_t>> blocks;
        std::uint32_t                          width = 0;
        std::uint32_t                          height = 0;
        bool                                   whole = true;
        for (std::size_t level = 0; level < levels.size() && whole; level++) {
            std::uint32_t level_width = 0;
            std::uint32_t level_height = 0;
            std::uint32_t format = 0;
            blocks.emplace_back();
            whole = data::DataReadReadFile(levels[level], bytes) && dcdata::ktx2::DecodeBlocks(bytes, level_width, level_height, format, blocks.back()) &&
                    format == (normal ? dcdata::ktx2::kBc5Unorm : dcdata::ktx2::kBc4Unorm);
            if (level == 0) {
                width = level_width;
                height = level_height;
            }
            whole = whole && level_width == std::max(width >> level, 1u) && level_height == std::max(height >> level, 1u);
        }
        if (whole) {
            Guarded([&] {
                made = mirror.renderer->CreateTexture({.name = "surface detail", .width = width, .height = height, .levels = static_cast<std::uint32_t>(levels.size()),
                                                       .has_alpha = false, .format = normal ? noktus::TextureFormat::Bc5 : noktus::TextureFormat::Bc4});
                for (std::size_t level = 0; level < levels.size(); level++) {
                    mirror.renderer->UpdateTexture(made, static_cast<std::uint32_t>(level), {0, 0, std::max(width >> level, 1u), std::max(height >> level, 1u)}, blocks[level]);
                }
            });
        } else {
            std::fprintf(stderr, "surface detail: %s can't be read\n", levels.front().c_str());
        }
    }
    return made;
}

// A texture's map, shared with the others whose maps are the same bake: read the first time (as the texture's made, or as it's first drawn
// when surface detail was off then).
noktus::TextureId AcquireMap(Mirror &mirror, const std::vector<std::string> &levels, bool normal, bool green_up) {
    if (levels.empty()) {
        return noktus::TextureId::None;
    }
    if (const auto found = mirror.detail_maps.find(levels.front()); found != mirror.detail_maps.end()) {
        found->second.users++;
        return found->second.id;
    }
    const noktus::TextureId made = MapTexture(mirror, levels, normal, green_up);
    mirror.detail_maps[levels.front()] = {.id = made, .users = 1};
    return made;
}

void ReleaseMap(Mirror &mirror, const std::vector<std::string> &levels) {
    if (levels.empty()) {
        return;
    }
    const auto found = mirror.detail_maps.find(levels.front());
    if (found == mirror.detail_maps.end() || --found->second.users > 0) {
        return;
    }
    if (found->second.id != noktus::TextureId::None && mirror.renderer) {
        Guarded([&] { mirror.renderer->DestroyTexture(found->second.id); });
    }
    mirror.detail_maps.erase(found);
}

void MakeMaps(Mirror &mirror, Detailed &detailed) {
    if (!detailed.made && mirror.renderer) {
        detailed.normal = AcquireMap(mirror, detailed.maps->normal, true, detailed.maps->green_up);
        detailed.occlusion = AcquireMap(mirror, detailed.maps->occlusion, false, false);
        detailed.made = true;
    }
}

void ReleaseMaps(Mirror &mirror, Detailed &detailed) {
    if (detailed.made) {
        ReleaseMap(mirror, detailed.maps->normal);
        ReleaseMap(mirror, detailed.maps->occlusion);
        detailed = {.maps = detailed.maps};
    }
}

bool Prepare(Mirror &mirror, const gfx::MeshConstants &constants, const gfx::TextureBinding &texture, const gfx::DrawState &state,
             const gfx::MeshTransform *transform, noktus::MeshDraw &draw) {
    if (!mirror.open || transform == nullptr) {
        return false;
    }
    if (!mirror.target_known) {
        mirror.elsewhere++;
        return false;
    }
    MeshScene scene = ToMeshScene(constants, *transform, texture, state);
    if (texture.texture != gfx::kNullTexture) {
        const std::optional<noktus::TextureId> sampled = Sampled(mirror, texture);
        if (!sampled) {
            mirror.skipped++;
            return false;
        }
        scene.draw.material.albedo = *sampled;
    } else {
        scene.draw.material.albedo = noktus::TextureId::None;
    }
    scene.draw.refracts = Refracting();
    // A river's or a lake's water, as real water: drawn from what's behind it, its own texture laid over as its pattern, lit by the sky (a waterfall,
    // standing upright, keeps its texture as the game drew it: Noktus's water_pattern).
    // Only its surface, as it covers or mixes over what's behind (not a layer it adds, which as water would add the screen to itself), mapped by its
    // own uvs. With the Water row's Original, as the game drew it: as clear water drawn from what's behind, it would lose its own colour.
    if (RiverWater() && g_real_water && !scene.draw.refracts && scene.draw.material.albedo != noktus::TextureId::None && scene.draw.uv_source == noktus::UvSource::Mesh &&
        (scene.draw.material.blend == noktus::Blend::Opaque || scene.draw.material.blend == noktus::Blend::Alpha)) {
        scene.draw.refracts = true;
        scene.draw.water_pattern = scene.draw.material.albedo;
        scene.draw.material.lit = false;
    }
    if (Draw3DIsLight()) {
        const float share = LightShare();
        scene.draw.material.emissive = {share, share, share, 1.0f};
    }
    if (scene.draw.material.lit && texture.texture != gfx::kNullTexture && surface_detail::Wanted()) {
        if (const auto detailed = mirror.detailed.find(texture.texture); detailed != mirror.detailed.end()) {
            MakeMaps(mirror, detailed->second);
            scene.draw.detail_normal = detailed->second.normal;
            scene.draw.detail_occlusion = detailed->second.occlusion;
            // A model's own maps as its maker made them (glTF's normal scale); the ones worked out from the game's textures, softened.
            scene.draw.detail_strength = detailed->second.maps->normal_scale.value_or(surface_detail::kStrength);
            scene.draw.detail_tiles = surface_detail::kTiles;
            if (detailed->second.maps->roughness_in_occlusion) {
                scene.draw.specular = 1.0f;
                scene.draw.roughness = detailed->second.maps->roughness;
                scene.draw.roughness_map = true;
            }
        }
    }
    if (scene.draw.material.lit && foliage::Wanted()) {
        scene.draw.foliage = true;
        scene.draw.volume = foliage::InVolume();
    }
    scene.draw.thin = foliage::InThin();
    scene.draw.lift = foliage::Lifted();
    scene.draw.edge_noise = GroundEdgeSide();
    if (const std::optional<sway::Shape> shape = sway::Wanted()) {
        scene.draw.sway = {.on = true,
                           .base = {shape->base[0], shape->base[1], shape->base[2]},
                           .height = shape->height,
                           .bend = shape->bend,
                           .flutter = shape->flutter,
                           .leaves = shape->leaves,
                           .strand_cells = shape->strand_cells};
    }
    // The scene's light falls on what's lit, not on what shows its own colour.
    const noktus::SceneLight wanted = Draw3DSelfLit() ? noktus::SceneLight{} : SceneLightOfTheWorld();
    if (!SameSceneLight(wanted, mirror.scene_light)) {
        mirror.renderer->SetSceneLight(wanted);
        mirror.scene_light = wanted;
    }
    mirror.renderer->SetCamera(scene.camera);
    mirror.camera = scene.camera;
    // The opening and the attract movie are each one pass for the whole frame, their world among it: without its camera, their fires fall back to
    // the game's halo and a core sprite, and their lights light nothing.
    const bool world_pass = mirror.pass == noktus::Pass::Ground || mirror.pass == noktus::Pass::Characters || mirror.pass == noktus::Pass::MovingParts ||
                            mirror.pass == noktus::Pass::Opening || mirror.pass == noktus::Pass::Attract;
    const bool of_the_world = world_pass && mirror.on_screen && scene.draw.material.lit && !Draw3DSelfLit();
    if (!mirror.world_camera && of_the_world) {
        mirror.world_camera = scene.camera;
        for (const noktus::PointLight &light : mirror.lights_waiting) {
            mirror.renderer->AddPointLight(light);
        }
        mirror.lights_waiting.clear();
        for (const noktus::ContactShadow &shadow : mirror.contacts_waiting) {
            mirror.renderer->AddContactShadow(shadow);
        }
        mirror.contacts_waiting.clear();
    }
    // The sun: the direction of the first lit draw of the world's main light, the very one each draw is lit by.
    if (of_the_world && mirror.sun_distance > 0.0f && !mirror.sun && scene.draw.lighting.light_count > 0) {
        const noktus::Vec3 &towards = scene.draw.lighting.lights[0].direction;
        // A draw whose main light is switched off (Georama's dimmed cursor) can't say where the sun is.
        if (towards.x * towards.x + towards.y * towards.y + towards.z * towards.z > 1e-6f) {
            mirror.sun = towards;
            mirror.sun_falling = ShadowsFallingFrom(towards);
            // Indoors and in the dungeons the map casts nothing (below), so ambient occlusion takes the main light there too.
            mirror.renderer->SetSun({.direction = *mirror.sun_falling, .distance = mirror.sun_distance, .world_casts = g_outdoors});
        }
    }
    draw = std::move(scene.draw);
    // The map's own surfaces cover what's under them from the wind (world::wind); what stands and moves on it doesn't. Indoors and in the
    // dungeons, as for the sun's shadows below, a ceiling or a canopy over every floor would still all wind: there the map covers only up to
    // the height it casts to, its walls and pillars, or nothing.
    draw.shelters = of_the_world && mirror.pass == noktus::Pass::Ground && (g_outdoors || g_map_casts_below.has_value());
    // Ground grass on the towns' and the grassy dungeons' ground (roadmap GENERATED_VEGETATION, slice 2), where Noktus finds it grass's
    // colour: the Grass row's, or DC_GRASS=0 or 1 over it, to compare.
    static const int forced = [] {
        const char *value = std::getenv("DC_GRASS");
        return value == nullptr || value[0] == '\0' ? -1 : value[0] == '1' ? 1 : 0;
    }();
    const bool grass = forced >= 0 ? forced == 1 : g_settings.grass;
    draw.grass_height = grass && (g_outdoors || !g_grass_outdoors_only) && of_the_world && mirror.pass == noktus::Pass::Ground ? g_grass_height : 0.0f;
    // A dungeon's floors the game draws blended (Wise Owl Forest's), still its ground.
    draw.grass_when_blended = draw.grass_height > 0.0f && !g_grass_outdoors_only;
    // A path's ground drawn with depth and a soft edge where the grass grows round it, its map made in Noktus the first time; elsewhere its cutout,
    // as the game drew it.
    if (draw.grass_height > 0.0f && texture.texture != gfx::kNullTexture) {
        if (const auto path = mirror.paths.find(texture.texture); path != mirror.paths.end()) {
            if (path->second.id == noktus::TextureId::None && mirror.renderer && !path->second.map.levels.empty()) {
                const PathMap &map = path->second.map;
                path->second.id = mirror.renderer->CreateTexture(
                    {.name = "path", .width = map.width, .height = map.height, .levels = static_cast<std::uint32_t>(map.levels.size()), .has_alpha = false});
                for (std::size_t level = 0; level < map.levels.size(); level++) {
                    mirror.renderer->UpdateTexture(path->second.id, static_cast<std::uint32_t>(level),
                                                   {0, 0, std::max(map.width >> level, 1u), std::max(map.height >> level, 1u)}, map.levels[level]);
                }
            }
            draw.path_map = path->second.id;
        }
    }
    if (mirror.sun) {
        // A draw's light that falls as the sun's does is the sun's, shadowed; the world's solid draws cast.
        const auto unit = [](const noktus::Vec3 &v) {
            const float length = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
            return length > 1e-6f ? noktus::Vec3{v.x / length, v.y / length, v.z / length} : noktus::Vec3{};
        };
        const noktus::Vec3 sun = unit(*mirror.sun);
        for (int i = 0; i < std::min(draw.lighting.light_count, noktus::kMaxDirectionalLights); i++) {
            noktus::DirectionalLight &light = draw.lighting.lights[static_cast<std::size_t>(i)];
            const noktus::Vec3        towards = unit(light.direction);
            light.shadowed = towards.x * sun.x + towards.y * sun.y + towards.z * sun.z > 0.9995f;
        }
        // Indoors and in the dungeons the main light stands for a room's light, not a sun: their maps' ceilings, decks and canopies would put
        // every floor in shade, so there only what stands and moves casts (characters, monsters, moving parts), onto the map; or the map too, up
        // to a height below its ceilings (SetMapCastsBelow).
        const bool map_indoors = !g_outdoors && mirror.pass == noktus::Pass::Ground;
        draw.casts_shadow = of_the_world && (!map_indoors || g_map_casts_below.has_value());
        if (draw.casts_shadow && map_indoors && !g_casts_whole) {
            draw.cast_up = {0.0f, 1.0f, 0.0f};
            draw.cast_height = *g_map_casts_below;
        }
    }
    // Out of view, given only for its shadow: nothing at all where it wouldn't cast one.
    if (ShadowOnly()) {
        if (!draw.casts_shadow) {
            WithholdDraw();
            return false;
        }
        draw.shadow_only = true;
    }
    draw.point_lit = g_point_lit;
    draw.key = mirror.key;
    draw.still = mirror.still;
    draw.jump_distance = mirror.jump_distance;
    draw.vertices_move = mirror.vertices_move;
    return true;
}

noktus::Primitive2D ToPrimitive(gfx::Primitive primitive) {
    switch (primitive) {
        case gfx::Primitive::Triangles:
            return noktus::Primitive2D::Triangles;
        case gfx::Primitive::TriangleStrip:
            return noktus::Primitive2D::TriangleStrip;
        case gfx::Primitive::TriangleFan:
            return noktus::Primitive2D::TriangleFan;
        case gfx::Primitive::Lines:
            return noktus::Primitive2D::Lines;
        case gfx::Primitive::LineStrip:
            return noktus::Primitive2D::LineStrip;
        case gfx::Primitive::Quads:
            break;
    }
    return noktus::Primitive2D::Quads;
}

noktus::Layer2D ToLayer(Layer2D layer) {
    switch (layer) {
        case Layer2D::World:
            return noktus::Layer2D::World;
        case Layer2D::Window:
            return noktus::Layer2D::Window;
        case Layer2D::Cover:
            return noktus::Layer2D::Cover;
        default:
            return noktus::Layer2D::Ui;
    }
}

} // namespace

HdrOutput ChooseHdr(const NoktusSettings &settings, bool display_hdr, float white, float headroom) {
    HdrOutput output;
    if (settings.hdr == NoktusHdr::Off || (!display_hdr && !settings.force_hdr)) {
        return output;
    }
    output.mode = settings.hdr;
    if (display_hdr) {
        output.paper_white = white * 80.0f;
        output.peak = output.paper_white * std::max(headroom, 1.0f);
    }
    if (settings.paper_white > 0.0f) {
        output.paper_white = settings.paper_white;
    }
    if (settings.peak > 0.0f) {
        output.peak = settings.peak;
    }
    output.paper_white = std::min(output.paper_white, output.peak);
    return output;
}

bool NoktusOn() {
    return g_ready && !g_failed;
}

bool NoktusHasWindow() {
    return g_game_window != nullptr;
}

bool NoktusDepthProbe() {
    static const bool probe = [] {
        const char *setting = std::getenv("DC_NOKTUS_DEPTH_PROBE");
        return setting != nullptr && std::string_view(setting) == "1";
    }();
    return probe;
}

// Noktus draws no smaller than a quarter each way.
constexpr float kLeastRenderScale = 0.25f;

float NoktusRenderScale(const NoktusSettings &settings, std::uint32_t window_height, int samples) {
    float scale = std::isfinite(settings.render_scale) ? std::clamp(settings.render_scale, kLeastRenderScale, 1.0f) : 1.0f;
    if (settings.render_height > 0 && window_height > 0) {
        scale = std::clamp(static_cast<float>(settings.render_height) / static_cast<float>(window_height), kLeastRenderScale, 1.0f);
    }
    return scale * std::sqrt(static_cast<float>(std::clamp(samples, 1, 4)));
}

int NoktusMostSupersampling(NoktusAntiAliasing anti_aliasing) {
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (!mirror.renderer || !NoktusOn()) {
        return 4;
    }
    // What the picture is held to, worked out when it last was, so the row and the picture agree.
    return MostSamples(mirror, anti_aliasing);
}

bool NoktusFsrAvailable() {
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    return mirror.renderer && NoktusOn() && noktus::FsrAvailable(*mirror.renderer);
}

void NoktusApply(const NoktusSettings &settings) {
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    g_settings = settings;
    if (mirror.renderer && NoktusOn()) {
        noktus::SetInterpolation(*mirror.renderer, settings.interpolate && !InterpolationForcedOff());
        noktus::SetPresentMode(*mirror.renderer, ToPresentMode(settings.present_mode));
        noktus::SetFrameLimit(*mirror.renderer, settings.max_fps);
        noktus::SetAnisotropy(*mirror.renderer, settings.anisotropy);
        noktus::SetAntiAliasing(*mirror.renderer, ToAntiAliasing(settings.anti_aliasing));
        noktus::SetPlanarReflections(*mirror.renderer, PlanarReflections(settings));
        noktus::SetShadowMapSize(*mirror.renderer, kShadowMapSizes[ShadowQuality(settings)]);
        noktus::SetAmbientOcclusion(*mirror.renderer, AmbientOcclusion(settings));
        noktus::SetPointLights(*mirror.renderer, PointLights(settings));
        noktus::SetVegetationDistance(*mirror.renderer, std::clamp(settings.vegetation_distance, 0, 2));
        const float bloom = Bloom(settings);
        const float clarity = WaterClarity(settings);
        noktus::SetBloom(*mirror.renderer, bloom);
        noktus::SetWaterClarity(*mirror.renderer, clarity);
        NoteQuality(bloom, clarity);
        ApplySupersampling(mirror, true);
        if (mirror.window != nullptr) {
            const HdrOutput output = HdrForWindow(mirror);
            noktus::SetDisplayOutput(*mirror.renderer, ToDisplayOutput(output.mode));
            noktus::SetHdrBrightness(*mirror.renderer, output.paper_white, output.peak);
        }
    }
}

void NoktusSetPass(Pass pass) {
    const std::optional<noktus::Pass> named = ToNoktusPass(pass);
    if (!named || !NoktusOn()) {
        return;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (mirror.renderer) {
        mirror.renderer->SetPass(*named);
        mirror.pass = *named;
    }
}

namespace {

noktus::Step ToNoktusStep(Step step) {
    switch (step) {
        case Step::Water:
            return noktus::Step::Water;
        case Step::DepthOfField:
            return noktus::Step::DepthOfField;
        case Step::Haze:
            return noktus::Step::Haze;
        case Step::DepthReads:
            return noktus::Step::DepthReads;
        case Step::Count:
            break;
    }
    return noktus::Step::Count;
}

Step FromNoktusStep(noktus::Step step) {
    switch (step) {
        case noktus::Step::Water:
            return Step::Water;
        case noktus::Step::DepthOfField:
            return Step::DepthOfField;
        case noktus::Step::Haze:
            return Step::Haze;
        case noktus::Step::DepthReads:
            return Step::DepthReads;
        case noktus::Step::Count:
            break;
    }
    return Step::Count;
}

} // namespace

bool ModernFocus() {
    return NoktusOn();
}

bool ModernLight() {
    return g_linear && NoktusOn();
}

bool ModernWater() {
    return g_real_water && NoktusOn();
}

// Real shadows from the sun, unless DC_NOKTUS_SHADOWS=0: for comparing with the game's own.
bool ShadowsWanted() {
    static const bool wanted = [] {
        const char *asked = std::getenv("DC_NOKTUS_SHADOWS");
        return asked == nullptr || std::strcmp(asked, "0") != 0;
    }();
    return wanted;
}

void SetSunShadows(float distance) {
    if (!ModernLight() || !ShadowsWanted() || !(distance > 0.0f)) {
        return;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (mirror.open) {
        mirror.sun_distance = distance * kShadowReaches[ShadowQuality(g_settings)];
        mirror.play_seen = true;
    }
}

bool SunFalling(float falling[3], float *distance) {
    if (!ModernLight() || !ShadowsWanted()) {
        return false;
    }
    Mirror                     &mirror = State();
    std::scoped_lock            guard(mirror.lock);
    std::optional<noktus::Vec3> way = mirror.sun_falling_before;
    float                       reach = mirror.sun_distance_before;
    if (mirror.sun_falling) {
        way = mirror.sun_falling; // as the shadows were given to fall, not under whatever lowest sun holds now
        reach = mirror.sun_distance;
    }
    const float length = way ? std::sqrt(way->x * way->x + way->y * way->y + way->z * way->z) : 0.0f;
    if (!(length > 1e-6f) || !(reach > 0.0f)) {
        return false;
    }
    falling[0] = way->x / length;
    falling[1] = way->y / length;
    falling[2] = way->z / length;
    *distance = reach;
    return true;
}

bool SunShadows() {
    if (!ModernLight() || !ShadowsWanted()) {
        return false;
    }
    // Only where a sun was given, this tick or the one before: the game's shadows may be drawn before this tick's is found.
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    return mirror.sun.has_value() || mirror.sun_before;
}

void SetPointLit(bool on) {
    g_point_lit = on;
}

void SetMapCastsTallWhole(bool on, float lowest_sun) {
    g_tall_cast_whole = on;
    g_lowest_sun = on ? lowest_sun : 27.0f;
}

bool MapCastsWhole(float low, float high) {
    return g_tall_cast_whole && g_map_casts_below && low < *g_map_casts_below && high > *g_map_casts_below;
}

CastsWholeScope::CastsWholeScope(bool whole) : previous(g_casts_whole) {
    g_casts_whole = whole;
}

CastsWholeScope::~CastsWholeScope() {
    g_casts_whole = previous;
}

void SetMapCastsBelow(std::optional<float> height) {
    g_map_casts_below = height;
}

void SetPaintedLit(bool on) {
    g_painted_lit = on;
}

bool PaintedLit() {
    return g_painted_lit && ModernLight();
}

void AddContactShadow(const ContactShadowGiven &given) {
    if (!ModernLight()) {
        return;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (!mirror.open || !mirror.renderer) {
        return;
    }
    if (given.key != 0 && !mirror.contact_keys.insert(given.key).second) {
        return;
    }
    const noktus::ContactShadow shadow = {
        .key = static_cast<noktus::ObjectKey>(given.key),
        .position = {given.position[0], given.position[1], given.position[2]},
        .up = {0.0f,              1.0f,              0.0f             },
        .radius = given.radius,
        .strength = given.strength
    };
    if (!mirror.world_camera) {
        mirror.contacts_waiting.push_back(shadow);
        return;
    }
    // Given in the world's camera, then the camera as it was, for what's recorded next.
    Guarded([&] {
        mirror.renderer->SetCamera(*mirror.world_camera);
        mirror.renderer->AddContactShadow(shadow);
        if (mirror.camera) {
            mirror.renderer->SetCamera(*mirror.camera);
        }
    });
}

void SetOutdoorLight(bool outdoors) {
    g_outdoors = outdoors;
}

bool OutdoorLight() {
    return g_outdoors;
}

void AddPointLight(const PointLightGiven &given) {
    if (!ModernLight()) {
        return;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (!mirror.open || !mirror.renderer) {
        return;
    }
    const noktus::PointLight light = {
        .key = static_cast<noktus::ObjectKey>(given.key),
        .position = {given.position[0], given.position[1], given.position[2]},
        .color = {given.color[0], given.color[1], given.color[2], 1.0f},
        .range = given.range,
        .size = given.size
    };
    if (!mirror.world_camera) {
        mirror.lights_waiting.push_back(light);
        return;
    }
    // Given in the world's camera, then the camera as it was, for what's recorded next.
    Guarded([&] {
        mirror.renderer->SetCamera(*mirror.world_camera);
        mirror.renderer->AddPointLight(light);
        if (mirror.camera) {
            mirror.renderer->SetCamera(*mirror.camera);
        }
    });
}

bool ModernGlow() {
    static const bool halos = [] {
        const char *asked = std::getenv("DC_NOKTUS_HALOS");
        return asked != nullptr && std::strcmp(asked, "1") == 0;
    }();
    return !halos && g_bloom && ModernLight();
}

bool AddGlow(const GlowGiven &given) {
    if (!ModernGlow()) {
        return false;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    // After the scene's light was ended this tick (the dungeons' shimmer ends it before their fires are drawn), the game's halo stands.
    if (!mirror.open || !mirror.renderer || !mirror.world_camera || mirror.linear_ended) {
        return false;
    }
    const noktus::Glow glow = {
        .position = {given.position[0], given.position[1], given.position[2]},
        .color = {given.color[0], given.color[1], given.color[2], 1.0f},
        .size = given.size,
        .seen_through = given.seen_through
    };
    // In the world's camera, then the camera as it was, for what's recorded next.
    Guarded([&] {
        mirror.renderer->SetCamera(*mirror.world_camera);
        mirror.renderer->AddGlow(glow);
        if (mirror.camera) {
            mirror.renderer->SetCamera(*mirror.camera);
        }
    });
    return true;
}

void ApplyFocus(const FocusSettings &settings) {
    if (!NoktusOn()) {
        return;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (mirror.renderer) {
        mirror.renderer->ApplyFocus({.near = settings.near,
                                     .near_band = settings.near_band,
                                     .near_blur = settings.near_blur,
                                     .near_spread = settings.near_spread,
                                     .far = settings.far,
                                     .far_band = settings.far_band,
                                     .far_blur = settings.far_blur,
                                     .far_spread = settings.far_spread,
                                     .haze = settings.haze,
                                     .haze_start = settings.haze_start,
                                     .haze_end = settings.haze_end});
    }
}

bool ModernFire() {
    static const bool game = [] {
        const char *asked = std::getenv("DC_NOKTUS_FIRE_GAME");
        return asked != nullptr && std::strcmp(asked, "1") == 0;
    }();
    // With modern glows only (bloom on, the game's halos not asked for): the bridge it ends kept the game's halos from washing the dungeons orange.
    return !game && ModernGlow();
}

bool AddFire(const FireGiven &given) {
    if (!ModernFire()) {
        return false;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    // After the scene's light was ended this tick, Noktus draws no flames: the game's stand.
    if (!mirror.open || !mirror.renderer || !mirror.world_camera || mirror.linear_ended) {
        return false;
    }
    const noktus::Fire fire = {
        .key = static_cast<noktus::ObjectKey>(given.key),
        .position = {given.position[0], given.position[1], given.position[2]},
        .height = given.height,
        .width = given.width,
        .light = {given.light[0], given.light[1], given.light[2], 1.0f},
        .fog = given.fog,
        .seen_through = given.seen_through,
        .glow = given.glow,
        .calm = given.calm,
        .hue = {given.hue[0], given.hue[1], given.hue[2], 1.0f},
        .cupped = given.cupped
    };
    // In the world's camera, then the camera as it was, for what's recorded next.
    Guarded([&] {
        mirror.renderer->SetCamera(*mirror.world_camera);
        mirror.renderer->AddFire(fire);
        if (mirror.camera) {
            mirror.renderer->SetCamera(*mirror.camera);
        }
    });
    return true;
}

bool ModernHeat() {
    static const bool wanted = [] {
        const char *asked = std::getenv("DC_NOKTUS_HEAT");
        return asked == nullptr || std::strcmp(asked, "0") != 0;
    }();
    return wanted && ModernFocus();
}

void ApplyHeat(std::span<const HeatGiven> heat) {
    if (!ModernHeat() || heat.empty()) {
        return;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (!mirror.open || !mirror.renderer || !mirror.world_camera) {
        return;
    }
    std::vector<noktus::HeatSource> sources;
    sources.reserve(heat.size());
    for (const HeatGiven &given : heat) {
        sources.push_back({
            .position = {given.position[0], given.position[1], given.position[2]},
              .radius = given.radius, .height = given.height, .strength = given.strength
        });
    }
    // In the world's camera, then the camera as it was, for what's recorded next.
    Guarded([&] {
        mirror.renderer->SetCamera(*mirror.world_camera);
        mirror.renderer->ApplyHeat(sources);
        if (mirror.camera) {
            mirror.renderer->SetCamera(*mirror.camera);
        }
    });
}

void EndLinearLight() {
    if (!ModernFocus()) {
        return;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (mirror.open && mirror.renderer) {
        mirror.linear_ended = true;
        Guarded([&] { mirror.renderer->EndLinearLight(); });
    }
}

void NoktusBeginStep(Step step) {
    if (!NoktusOn()) {
        return;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (mirror.renderer) {
        mirror.renderer->BeginStep(ToNoktusStep(step));
    }
}

void NoktusEndStep() {
    if (!NoktusOn()) {
        return;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (mirror.renderer) {
        mirror.renderer->EndStep();
    }
}

std::vector<NoktusStepReport> NoktusTickSteps() {
    std::vector<NoktusStepReport> steps;
    if (!NoktusOn()) {
        return steps;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (mirror.renderer) {
        for (const noktus::StepReport &report : noktus::TickSteps(*mirror.renderer)) {
            steps.push_back({.step = FromNoktusStep(report.step),
                             .commands = report.commands,
                             .reads_screen = report.reads_screen,
                             .reads_screen_depth = report.reads_screen_depth,
                             .writes_screen = report.writes_screen,
                             .writes_screen_depth = report.writes_screen_depth,
                             .textures_read = report.textures_read,
                             .textures_written = report.textures_written});
        }
    }
    return steps;
}

std::vector<NoktusClassTally> NoktusTakeClassTally() {
    std::vector<NoktusClassTally> tally;
    if (!NoktusOn()) {
        return tally;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (!mirror.renderer) {
        return tally;
    }
    for (const noktus::ClassTally &counted : noktus::TakeClassTally(*mirror.renderer)) {
        const char *name = "";
        switch (counted.draw_class) {
            case noktus::DrawClass::Opaque:
                name = "Opaque";
                break;
            case noktus::DrawClass::Cutout:
                name = "Cutout";
                break;
            case noktus::DrawClass::Transparent:
                name = "Transparent";
                break;
            case noktus::DrawClass::Decal:
                name = "Decal";
                break;
            case noktus::DrawClass::Effect:
                name = "Effect";
                break;
            case noktus::DrawClass::ShadowVolume:
                name = "ShadowVolume";
                break;
            case noktus::DrawClass::Screen:
                name = "Screen";
                break;
            case noktus::DrawClass::Interface:
                name = "Interface";
                break;
            case noktus::DrawClass::Count:
                break;
        }
        tally.push_back({.pass = FromNoktusPass(counted.pass), .draw_class = name, .rule = counted.rule, .draws = counted.draws});
    }
    return tally;
}

std::vector<NoktusPassStretch> NoktusTickPasses() {
    std::vector<NoktusPassStretch> stretches;
    if (!NoktusOn()) {
        return stretches;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (mirror.renderer) {
        for (const noktus::PassStretch &stretch : noktus::TickPasses(*mirror.renderer)) {
            stretches.push_back({.pass = FromNoktusPass(stretch.pass), .draws = stretch.draws, .copies = stretch.copies});
        }
    }
    return stretches;
}

HdrOutput NoktusHdrShown() {
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    // What was asked for may have fallen back to SDR, where no patch shows.
    if (!mirror.renderer || !NoktusOn() || mirror.window == nullptr || noktus::ShownOutput(*mirror.renderer) == noktus::DisplayOutput::Sdr) {
        return {};
    }
    return mirror.hdr;
}

void NoktusHdrPatches(std::span<const NoktusHdrPatch> patches) {
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (!mirror.renderer || !NoktusOn()) {
        return;
    }
    std::vector<noktus::HdrPatch> given;
    for (const NoktusHdrPatch &patch : patches) {
        given.push_back({.x = patch.x, .y = patch.y, .width = patch.width, .height = patch.height, .nits = patch.nits});
    }
    noktus::SetHdrPatches(*mirror.renderer, given);
}

void NoktusTickRate(double ticks_per_second) {
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (mirror.renderer && NoktusOn()) {
        noktus::SetTickRate(*mirror.renderer, ticks_per_second);
    }
}

std::uint64_t NoktusDrawsLastTick() {
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    return mirror.draws_last_tick;
}

void NoktusReadDepth(std::uint32_t slot, const gfx::LogicalRect &area) {
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (mirror.open) {
        Guarded([&] { mirror.renderer->ReadDepth(slot, {area.x, area.y, area.w, area.h}); });
    }
}

std::optional<float> NoktusDepthResult(std::uint32_t slot) {
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    return mirror.renderer ? mirror.renderer->DepthResult(slot) : std::nullopt;
}

void NoktusSetWind(const std::array<float, 3> &wind, float gustiness, bool held) {
    if (!NoktusOn()) {
        return;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (mirror.open) {
        const float speed = std::sqrt(wind[0] * wind[0] + wind[1] * wind[1] + wind[2] * wind[2]);
        Guarded([&] { mirror.renderer->SetWind({.toward = {wind[0], wind[1], wind[2]}, .speed = speed, .gustiness = gustiness, .held = held}); });
    }
}

void NoktusSetGrassHeight(float metres, bool outdoors_only) {
    g_grass_height = std::isfinite(metres) ? std::max(metres, 0.0f) : 0.0f;
    g_grass_outdoors_only = outdoors_only;
}

void NoktusAddPush(const std::array<float, 3> &from, const std::array<float, 3> &to, float radius, float strength) {
    if (!NoktusOn()) {
        return;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (mirror.open) {
        Guarded([&] {
            mirror.renderer->AddPush({.from = {from[0], from[1], from[2]}, .to = {to[0], to[1], to[2]}, .radius = radius, .strength = strength});
        });
    }
}

void NoktusSetPlayer(const std::array<float, 3> &place) {
    if (!NoktusOn()) {
        return;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (mirror.open) {
        Guarded([&] { mirror.renderer->SetPlayer({place[0], place[1], place[2]}); });
    }
}

void NoktusSetGrassCeiling(float height) {
    if (!NoktusOn()) {
        return;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (mirror.open) {
        Guarded([&] { mirror.renderer->SetGrassCeiling(height); });
    }
}

float NoktusShelter(const std::array<float, 3> &at, const std::array<float, 3> &toward) {
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    return mirror.renderer ? mirror.renderer->Shelter({at[0], at[1], at[2]}, {toward[0], toward[1], toward[2]}) : 1.0f;
}

std::optional<float> NoktusGust(const std::array<float, 3> &at, const std::array<float, 3> &wind, float gustiness) {
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (!mirror.renderer || !NoktusOn()) {
        return std::nullopt;
    }
    const float speed = std::sqrt(wind[0] * wind[0] + wind[1] * wind[1] + wind[2] * wind[2]);
    return mirror.renderer->Gust({at[0], at[1], at[2]}, {.toward = {wind[0], wind[1], wind[2]}, .speed = speed, .gustiness = gustiness});
}

double NoktusFramesPerSecond() {
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    return mirror.frames_per_second;
}

void NoktusTakeWindow(SDL_Window *window) {
    g_game_window = window;
    g_ready = true;
}

void NoktusDropWindow() {
    WriteLastPicture();
    g_game_window = nullptr;
    g_ready = false;
}

std::optional<NoktusGpuFacts> NoktusGpu() {
    Mirror                       &mirror = State();
    std::scoped_lock              guard(mirror.lock);
    std::optional<NoktusGpuFacts> facts;
    if (NoktusOn()) {
        Guarded([&] {
            Start(mirror);
            const noktus::GpuFacts gpu = noktus::RendererGpu(*mirror.renderer);
            constexpr NoktusGpuKind kinds[] = {NoktusGpuKind::Discrete, NoktusGpuKind::Integrated, NoktusGpuKind::Software, NoktusGpuKind::Other};
            facts = NoktusGpuFacts{.name = gpu.name, .kind = kinds[static_cast<int>(gpu.kind)], .memory = gpu.memory};
        });
    }
    return facts;
}

std::optional<double> NoktusTakePlayGpuMs() {
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    return std::exchange(mirror.play_gpu_ms, std::nullopt);
}

std::string NoktusDeviceName() {
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    std::string      name;
    if (NoktusOn()) {
        Guarded([&] {
            Start(mirror);
            name = noktus::RendererDeviceName(*mirror.renderer);
        });
    }
    return name;
}

bool NoktusReadScreen(std::vector<std::uint8_t> &pixels, std::uint32_t &width, std::uint32_t &height) {
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (!mirror.renderer) {
        return false;
    }
    // With a window, the last picture is whatever frame came last: asking for the tick's end gives the same picture each run.
    Guarded([&] { pixels = mirror.window != nullptr ? noktus::ReadMoment(*mirror.renderer, 1.0f, &width, &height) : noktus::ReadScreen(*mirror.renderer, &width, &height); });
    return !pixels.empty();
}

void NoktusStop() {
    WriteLastPicture();
    g_failed = true; // it's finished, and nothing is to start it again
}

std::optional<float> NoktusMoment() {
    static const char *moment = std::getenv("DC_NOKTUS_MOMENT");
    if (moment == nullptr || *moment == '\0') {
        return std::nullopt;
    }
    return std::strtof(moment, nullptr);
}

void NoktusBeginTick() {
    if (!NoktusOn()) {
        return;
    }
    Mirror               &mirror = State();
    std::scoped_lock      guard(mirror.lock);
    Guarded([&] {
        Start(mirror);
        // What's being drawn to: the window, or with none the size the run asked for.
        const gfx::LogicalMapping main = gfx::GetLogicalMapping(gfx::kMainTarget);
        int                       width = static_cast<int>(main.pixel_width);
        int                       height = static_cast<int>(main.pixel_height);
        if (mirror.window != nullptr) {
            SDL_GetWindowSizeInPixels(mirror.window, &width, &height);
            g_window_width.store(static_cast<std::uint32_t>(width));
            g_window_height.store(static_cast<std::uint32_t>(height));
        }
        mirror.renderer->Resize(static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height));
        const gfx::FrameLayout layout = gfx::CurrentFrameLayout();
        mirror.renderer->SetLayout({.fit = layout.aspect == gfx::AspectMode::Fill ? noktus::FrameFit::Fill : noktus::FrameFit::Letterbox, .interface_scale = layout.ui_scale});
        mirror.renderer->BeginTick();
        mirror.scene_light = SceneLightOfTheWorld();
        mirror.renderer->SetSceneLight(mirror.scene_light);
        mirror.open = true;
        mirror.target_known = true;
    });
}

void NoktusEndTick() {
    if (!NoktusOn()) {
        return;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (mirror.open) {
        // Lights given in a tick with no lit draw of the world light nothing.
        mirror.lights_waiting.clear();
        mirror.contacts_waiting.clear();
        mirror.contact_keys.clear();
        mirror.world_camera.reset();
        mirror.sun_falling_before = mirror.sun_falling;
        mirror.sun_distance_before = mirror.sun_distance;
        mirror.sun_distance = 0.0f;
        mirror.linear_ended = false;
        mirror.sun_before = mirror.sun.has_value();
        mirror.sun.reset();
        mirror.sun_falling.reset();
        Guarded([&] { mirror.renderer->EndTick(); });
        mirror.open = false;
        mirror.draws_last_tick = mirror.drawn + mirror.meshes_drawn - mirror.draws_at_tick_end;
        mirror.draws_at_tick_end = mirror.drawn + mirror.meshes_drawn;
        if (mirror.window != nullptr) {
            const auto now = std::chrono::steady_clock::now();
            const double seconds = std::chrono::duration<double>(now - mirror.rate_since).count();
            if (seconds >= 0.5) {
                const std::uint64_t frames = noktus::FramesShown(*mirror.renderer);
                mirror.frames_per_second = static_cast<double>(frames - mirror.frames_at_rate) / seconds;
                mirror.frames_at_rate = frames;
                mirror.rate_since = now;
            }
        }
        // Every 30 ticks, for a window that's changed size.
        if (mirror.ticks_since_report % 30 == 0) {
            Guarded([&] { ApplySupersampling(mirror, false); });
        }
        // Every few seconds, so that a load doesn't hide how play went.
        if (++mirror.ticks_since_report == 300) {
            mirror.ticks_since_report = 0;
            noktus::PaceReport pace;
            if (mirror.window != nullptr) {
                pace = ReportPace(mirror);
            } else {
                pace = noktus::TakePace(*mirror.renderer);
                ReportGpu(pace);
            }
            constexpr std::uint64_t kTimedEnough = 100;
            if (std::exchange(mirror.play_seen, false) && pace.gpu.measured && pace.gpu.frames >= kTimedEnough) {
                mirror.play_gpu_ms = pace.gpu.mean_frame;
            }
        }
    }
}

void NoktusMotion(gfx::InterpKey key, bool no_interpolation, float teleport_distance, bool blend_vertices) {
    if (!NoktusOn()) {
        return;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    mirror.key = static_cast<noktus::ObjectKey>(key);
    mirror.still = no_interpolation;
    mirror.jump_distance = teleport_distance;
    mirror.vertices_move = blend_vertices;
}

void NoktusCutMotion() {
    if (!NoktusOn()) {
        return;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (mirror.renderer) {
        Guarded([&] { mirror.renderer->CutMotion(); });
    }
}

void NoktusCutCameraMotion() {
    if (!NoktusOn()) {
        return;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (mirror.renderer) {
        Guarded([&] { mirror.renderer->CutCameraMotion(); });
    }
}

void NoktusTexture(gfx::TextureHandle texture, const gfx::TextureDesc &desc) {
    const platform::load_profile::Span profile(platform::load_profile::Kind::GpuObjects);
    if (!NoktusOn() || texture == gfx::kNullTexture || (desc.format != gfx::TextureFormat::Rgba8 && desc.format != gfx::TextureFormat::Index8)) {
        return;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (desc.format == gfx::TextureFormat::Index8) {
        Indexed &image = mirror.indexed[texture];
        image = {.width = desc.width, .height = desc.height, .has_alpha = desc.has_alpha};
        image.levels.resize(std::max(desc.mip_levels, 1u));
        for (std::size_t level = 0; level < image.levels.size(); level++) {
            image.levels[level].resize(static_cast<std::size_t>(std::max(desc.width >> level, 1u)) * std::max(desc.height >> level, 1u));
        }
        return;
    }
    Guarded([&] {
        Start(mirror);
        noktus::TextureDesc made;
        made.width = desc.width;
        made.height = desc.height;
        made.levels = desc.mip_levels;
        made.has_alpha = desc.has_alpha;
        made.logical_width = desc.logical_width;
        made.logical_height = desc.logical_height;
        mirror.textures[texture] = mirror.renderer->CreateTexture(made);
    });
}

void NoktusTexturePixels(gfx::TextureHandle texture, std::uint32_t level, std::uint32_t x, std::uint32_t y, std::uint32_t width,
                         std::uint32_t height, const void *pixels) {
    const platform::load_profile::Span profile(platform::load_profile::Kind::GpuObjects);
    if (!NoktusOn()) {
        return;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (const auto image = mirror.indexed.find(texture); image != mirror.indexed.end() && level < image->second.levels.size()) {
        const auto         *indices = static_cast<const std::uint8_t *>(pixels);
        const std::uint32_t row = std::max(image->second.width >> level, 1u);
        const std::uint32_t rows = std::max(image->second.height >> level, 1u);
        if (x > row || width > row - x || y > rows || height > rows - y) {
            return;
        }
        for (std::uint32_t line = 0; line < height; line++) {
            std::memcpy(image->second.levels[level].data() + static_cast<std::size_t>(y + line) * row + x, indices + static_cast<std::size_t>(line) * width, width);
        }
        image->second.version++;
        return;
    }
    const auto       found = mirror.textures.find(texture);
    if (found != mirror.textures.end()) {
        const auto *bytes = static_cast<const std::uint8_t *>(pixels);
        Guarded([&] {
            mirror.renderer->UpdateTexture(found->second, level, {x, y, width, height}, std::span(bytes, static_cast<std::size_t>(width) * height * 4));
        });
    }
}

void NoktusPalette(gfx::TextureHandle palette, const std::uint32_t *colors, std::uint32_t first, std::uint32_t count) {
    if (!NoktusOn()) {
        return;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (first > std::tuple_size_v<decltype(Palette::colors)> || count > std::tuple_size_v<decltype(Palette::colors)> - first) {
        return;
    }
    Palette &kept = mirror.palettes[palette];
    // Text sets its palette on every pass, and a colour rarely changes: making every picture drawn through it again would cost far more than looking.
    if (!std::equal(colors, colors + count, kept.colors.begin() + first)) {
        std::copy_n(colors, count, kept.colors.begin() + first);
        kept.version++;
    }
}

void NoktusDestroyTexture(gfx::TextureHandle texture) {
    if (!NoktusOn()) {
        return;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    mirror.surfaces.erase(texture);
    mirror.frame_images.erase(texture);
    if (mirror.indexed.erase(texture) + mirror.palettes.erase(texture) != 0) {
        for (auto made = mirror.expanded.begin(); made != mirror.expanded.end();) {
            if (made->first.first != texture && made->first.second != texture) {
                ++made;
                continue;
            }
            if (mirror.renderer && made->second.id != noktus::TextureId::None) {
                Guarded([&] { mirror.renderer->DestroyTexture(made->second.id); });
            }
            made = mirror.expanded.erase(made);
        }
    }
    if (const auto detailed = mirror.detailed.find(texture); detailed != mirror.detailed.end()) {
        ReleaseMaps(mirror, detailed->second);
        mirror.detailed.erase(detailed);
    }
    if (const auto path = mirror.paths.find(texture); path != mirror.paths.end()) {
        if (mirror.renderer && path->second.id != noktus::TextureId::None) {
            mirror.renderer->DestroyTexture(path->second.id);
        }
        mirror.paths.erase(path);
    }
    const auto found = mirror.textures.find(texture);
    if (found != mirror.textures.end() && mirror.renderer) {
        mirror.renderer->DestroyTexture(found->second);
        mirror.textures.erase(found);
    }
}

void NoktusTexturePath(gfx::TextureHandle texture, std::span<const std::uint8_t> rgba, std::uint32_t width, std::uint32_t height) {
    if (!NoktusOn() || texture == gfx::kNullTexture) {
        return;
    }
    PathMap          map = MakePathMap(rgba, width, height); // before the lock: a picture's worth of work
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    PathGround      &path = mirror.paths[texture];
    if (mirror.renderer && path.id != noktus::TextureId::None) {
        mirror.renderer->DestroyTexture(path.id);
    }
    path = {.map = std::move(map)};
}

void NoktusTextureSurfaceMaps(gfx::TextureHandle texture, std::shared_ptr<const PortSurfaceMaps> maps) {
    if (!NoktusOn() || texture == gfx::kNullTexture || !maps) {
        return;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    Detailed        &detailed = mirror.detailed[texture];
    ReleaseMaps(mirror, detailed);
    detailed = {.maps = std::move(maps)};
    // Read now, as the texture's made (while a scene loads), rather than as it's first drawn. With surface detail off, not until it's drawn with it.
    if (surface_detail::On()) {
        MakeMaps(mirror, detailed);
    }
}

namespace {

// A texture as Noktus knows it, or false. The screen is TextureId::None.
bool Known(Mirror &mirror, gfx::TextureHandle handle, noktus::TextureId *id) {
    if (handle == gfx::kMainTarget) {
        *id = noktus::TextureId::None;
        return true;
    }
    const auto found = mirror.textures.find(handle);
    if (found == mirror.textures.end()) {
        return false;
    }
    *id = found->second;
    return true;
}

noktus::TexelRect Texels(gfx::Rect rect) {
    return {static_cast<std::uint32_t>(std::max(rect.x, 0)), static_cast<std::uint32_t>(std::max(rect.y, 0)), static_cast<std::uint32_t>(std::max(rect.w, 0)),
            static_cast<std::uint32_t>(std::max(rect.h, 0))};
}

} // namespace

namespace {

// A copy between paletted textures, on what's kept of them. Texture animations move frames along a sheet this way, so a copy within one texture reads what it held before.
bool CopyIndexed(Mirror &mirror, gfx::TextureHandle from, const gfx::Rect &from_rect, gfx::TextureHandle to, const gfx::Rect &to_rect) {
    const auto source = mirror.indexed.find(from);
    const auto target = mirror.indexed.find(to);
    if (source == mirror.indexed.end() || target == mirror.indexed.end() || from_rect.w <= 0 || from_rect.h <= 0 || to_rect.w <= 0 || to_rect.h <= 0) {
        return false;
    }
    std::vector<std::uint8_t>       held;
    if (from == to) {
        held = source->second.levels[0];
    }
    const std::vector<std::uint8_t> &before = from == to ? held : source->second.levels[0];
    const auto                      source_width = static_cast<std::int64_t>(source->second.width);
    const auto                      source_height = static_cast<std::int64_t>(source->second.height);
    const auto                      target_width = static_cast<std::int64_t>(target->second.width);
    const auto                      target_height = static_cast<std::int64_t>(target->second.height);
    std::vector<std::uint8_t>      &after = target->second.levels[0];
    bool                            changed = false;
    for (std::int64_t y = 0; y < to_rect.h; y++) {
        const std::int64_t to_y = to_rect.y + y;
        const std::int64_t from_y = from_rect.y + y * from_rect.h / to_rect.h;
        if (to_y < 0 || to_y >= target_height || from_y < 0 || from_y >= source_height) {
            continue;
        }
        for (std::int64_t x = 0; x < to_rect.w; x++) {
            const std::int64_t to_x = to_rect.x + x;
            const std::int64_t from_x = from_rect.x + x * from_rect.w / to_rect.w;
            if (to_x >= 0 && to_x < target_width && from_x >= 0 && from_x < source_width) {
                std::uint8_t      &texel = after[static_cast<std::size_t>(to_y * target_width + to_x)];
                const std::uint8_t wanted = before[static_cast<std::size_t>(from_y * source_width + from_x)];
                changed = changed || texel != wanted;
                texel = wanted;
            }
        }
    }
    // As with palettes: a copy that changes nothing shouldn't make every picture of this texture again.
    if (changed) {
        target->second.version++;
    }
    return true;
}

} // namespace

void NoktusCopyTexture(gfx::TextureHandle from, gfx::Rect rect, gfx::TextureHandle to, std::int32_t x, std::int32_t y) {
    if (!NoktusOn()) {
        return;
    }
    Mirror           &mirror = State();
    std::scoped_lock  guard(mirror.lock);
    if (CopyIndexed(mirror, from, rect, to, {x, y, rect.w, rect.h})) {
        return;
    }
    noktus::TextureId source = noktus::TextureId::None;
    noktus::TextureId target = noktus::TextureId::None;
    if (!mirror.renderer || !Known(mirror, from, &source) || !Known(mirror, to, &target)) {
        return;
    }
    const noktus::TexelRect texels = Texels(rect);
    Guarded([&] { mirror.renderer->Blit(source, texels, target, {static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y), texels.width, texels.height}, noktus::Filter::Nearest); });
}

void NoktusBlit(gfx::TextureHandle from, gfx::Rect from_rect, gfx::TextureHandle to, gfx::Rect to_rect, gfx::Filter filter) {
    if (!NoktusOn()) {
        return;
    }
    Mirror           &mirror = State();
    std::scoped_lock  guard(mirror.lock);
    if (CopyIndexed(mirror, from, from_rect, to, to_rect)) {
        return;
    }
    noktus::TextureId source = noktus::TextureId::None;
    noktus::TextureId target = noktus::TextureId::None;
    if (mirror.renderer && Known(mirror, from, &source) && Known(mirror, to, &target)) {
        Guarded([&] { mirror.renderer->Blit(source, Texels(from_rect), target, Texels(to_rect), filter == gfx::Filter::Nearest ? noktus::Filter::Nearest : noktus::Filter::Linear); });
    }
}

void NoktusSurface(gfx::TextureHandle target, std::uint32_t width, std::uint32_t height, bool has_alpha, bool shares_depth, bool frame_target) {
    const platform::load_profile::Span profile(platform::load_profile::Kind::GpuObjects);
    if (!NoktusOn()) {
        return;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (target == gfx::kNullTexture || mirror.surfaces.contains(target)) {
        return;
    }
    Guarded([&] {
        Start(mirror);
        noktus::SurfaceDesc desc;
        desc.width = width;
        desc.height = height;
        desc.has_alpha = has_alpha;
        desc.shares_scene_depth = shares_depth;
        desc.follows_window = frame_target;
        if (shares_depth || frame_target) {
            mirror.frame_images.insert(target);
        }
        const noktus::SurfaceId surface = mirror.renderer->Surface(desc);
        mirror.surfaces[target] = surface;
        mirror.textures[target] = mirror.renderer->SurfaceTexture(surface);
    });
}

void NoktusSetTarget(gfx::TextureHandle target) {
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (!mirror.open) {
        return;
    }
    const auto found = mirror.surfaces.find(target);
    mirror.target_known = target == gfx::kMainTarget || found != mirror.surfaces.end();
    mirror.on_screen = target == gfx::kMainTarget;
    if (mirror.target_known) {
        Guarded([&] { mirror.renderer->DrawTo(target == gfx::kMainTarget ? noktus::SurfaceId::None : found->second); });
    }
}

void NoktusSnapshotFrame(gfx::TextureHandle target) {
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    const auto       found = mirror.surfaces.find(target);
    if (mirror.open && found != mirror.surfaces.end()) {
        Guarded([&] { mirror.renderer->GrabScreen(found->second); });
    }
}

bool NoktusCopyDepth(const gfx::LogicalRect &source) {
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    bool             copied = false;
    if (mirror.open && mirror.target_known) {
        Guarded([&] { copied = mirror.renderer->CopySceneDepth({source.x, source.y, source.w, source.h}); });
    }
    return copied;
}

void NoktusClear(bool color, const std::uint8_t *rgba, bool depth, float depth_value, const gfx::LogicalRect *rect) {
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (!mirror.open || !mirror.target_known) {
        return;
    }
    noktus::Color clear = {0.0f, 0.0f, 0.0f, 0.0f};
    if (color && rgba != nullptr) {
        clear = {static_cast<float>(rgba[0]) / 255.0f, static_cast<float>(rgba[1]) / 255.0f, static_cast<float>(rgba[2]) / 255.0f, std::min(static_cast<float>(rgba[3]) / 128.0f, 1.0f)};
    }
    std::optional<noktus::Rect> area;
    if (rect != nullptr) {
        area = noktus::Rect{rect->x, rect->y, rect->w, rect->h};
    }
    Guarded([&] { mirror.renderer->Clear(clear, color, depth_value, depth, area); });
}

void NoktusClearStencil() {
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (mirror.open && mirror.target_known) {
        Guarded([&] { mirror.renderer->ClearShadowVolumes(); });
    }
}

void NoktusCreateMesh(gfx::MeshHandle mesh, std::span<const gfx::Vertex3D> vertices, std::span<const std::uint32_t> indices, std::span<const float> occlusion) {
    const platform::load_profile::Span profile(platform::load_profile::Kind::GpuObjects);
    if (!NoktusOn()) {
        return;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (occlusion.empty()) {
        mirror.mesh_occlusion.erase(mesh);
    } else {
        mirror.mesh_occlusion[mesh].assign(occlusion.begin(), occlusion.end());
    }
    Guarded([&] {
        Start(mirror);
        mirror.meshes[mesh] = mirror.renderer->CreateMesh(Converted(vertices, occlusion), indices);
    });
}

void NoktusUpdateMesh(gfx::MeshHandle mesh, std::uint32_t first, std::span<const gfx::Vertex3D> vertices) {
    if (!NoktusOn()) {
        return;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    const auto       found = mirror.meshes.find(mesh);
    if (found != mirror.meshes.end() && mirror.renderer) {
        const auto        shade = mirror.mesh_occlusion.find(mesh);
        std::span<const float> occlusion = shade != mirror.mesh_occlusion.end() ? std::span<const float>(shade->second) : std::span<const float>();
        Guarded([&] { mirror.renderer->UpdateMesh(found->second, first, Converted(vertices, occlusion, first)); });
    }
}

bool NoktusSkinMesh(gfx::MeshHandle mesh, std::span<const gfx::Vertex3D> rest, std::span<const std::uint32_t> indices, std::span<const render::SkinWeights> weights,
                    std::span<const render::Matrix4> inverse_binds, std::span<const std::int32_t> parents) {
    if (!NoktusOn()) {
        return false;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    const auto       found = mirror.meshes.find(mesh);
    if (found == mirror.meshes.end() || !mirror.renderer) {
        return false;
    }
    std::vector<noktus::SkinWeights> skin(weights.size());
    for (std::size_t i = 0; i < weights.size(); i++) {
        skin[i].joints = weights[i].joints;
        skin[i].weights = weights[i].weights;
    }
    const std::vector<noktus::Mat4> binds(inverse_binds.begin(), inverse_binds.end());
    noktus::MeshId                  made = noktus::MeshId::None;
    const auto             shade = mirror.mesh_occlusion.find(mesh);
    std::span<const float> occlusion = shade != mirror.mesh_occlusion.end() ? std::span<const float>(shade->second) : std::span<const float>();
    Guarded([&] { made = mirror.renderer->CreateSkinnedMesh(Converted(rest, occlusion), indices, skin, binds, parents); });
    if (made == noktus::MeshId::None) {
        return false;
    }
    // Draws already given this tick keep the mesh they named, which goes once no tick needs it.
    Guarded([&] { mirror.renderer->DestroyMesh(found->second); });
    found->second = made;
    return true;
}

void NoktusPoseMesh(gfx::MeshHandle mesh, std::span<const render::Matrix4> joints, std::span<const render::MorphWeight> morphs) {
    if (!NoktusOn()) {
        return;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    const auto       found = mirror.meshes.find(mesh);
    if (found != mirror.meshes.end() && mirror.renderer) {
        const std::vector<noktus::Mat4> posed(joints.begin(), joints.end());
        std::vector<noktus::MorphWeight> weighed;
        for (const render::MorphWeight &morph : morphs) {
            weighed.push_back({morph.target, morph.weight});
        }
        Guarded([&] { mirror.renderer->PoseMesh(found->second, posed, weighed); });
    }
}

void NoktusMorphMesh(gfx::MeshHandle mesh, std::span<const std::array<float, 3>> offsets, std::uint32_t targets) {
    if (!NoktusOn()) {
        return;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    const auto       found = mirror.meshes.find(mesh);
    if (found != mirror.meshes.end() && mirror.renderer) {
        std::vector<noktus::Vec3> moved;
        moved.reserve(offsets.size());
        for (const auto &offset : offsets) {
            moved.push_back({offset[0], offset[1], offset[2]});
        }
        Guarded([&] { mirror.renderer->MorphMesh(found->second, moved, targets); });
    }
}

void NoktusDestroyMesh(gfx::MeshHandle mesh) {
    if (!NoktusOn()) {
        return;
    }
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    const auto       found = mirror.meshes.find(mesh);
    if (found != mirror.meshes.end() && mirror.renderer) {
        Guarded([&] { mirror.renderer->DestroyMesh(found->second); });
        mirror.meshes.erase(found);
    }
    mirror.mesh_occlusion.erase(mesh);
}

void NoktusDrawMesh(gfx::MeshHandle mesh, std::uint32_t first_index, std::uint32_t index_count, const gfx::MeshConstants &constants,
                    const gfx::TextureBinding &texture, const gfx::DrawState &state, const gfx::MeshTransform *transform) {
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    const auto       found = mirror.meshes.find(mesh);
    noktus::MeshDraw draw;
    if (found == mirror.meshes.end() || !Prepare(mirror, constants, texture, state, transform, draw)) {
        return;
    }
    draw.mesh = found->second;
    draw.first_index = first_index;
    draw.index_count = index_count;
    draw.vertex_occlusion = draw.material.lit && mirror.mesh_occlusion.contains(mesh);
    Guarded([&] { mirror.renderer->Draw(draw); });
    mirror.meshes_drawn++;
}

void NoktusDrawImmediate(std::span<const gfx::Vertex3D> vertices, std::span<const std::uint32_t> indices, const gfx::MeshConstants &constants,
                         const gfx::TextureBinding &texture, const gfx::DrawState &state, const gfx::MeshTransform *transform) {
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    noktus::MeshDraw draw;
    if (!Prepare(mirror, constants, texture, state, transform, draw)) {
        return;
    }
    draw.index_count = static_cast<std::uint32_t>(indices.size());
    // A shadow volume is put together for this tick's camera, pose and light, with whatever triangles that takes. Other flat shadows reach here too, if any are ever immediate: moving with
    // their object is right for those as well.
    draw.rebuilt = (constants.flags & gfx::kMeshShadow) != 0;
    Guarded([&] { mirror.renderer->Draw(Converted(vertices), indices, draw); });
    mirror.meshes_drawn++;
}

void NoktusDraw2D(gfx::Primitive primitive, std::span<const gfx::Vertex2D> vertices, const gfx::TextureBinding &texture,
                  const gfx::DrawState &state, bool over_the_window) {
    Mirror          &mirror = State();
    std::scoped_lock guard(mirror.lock);
    if (!mirror.open || vertices.empty()) {
        return;
    }
    if (!mirror.target_known) {
        mirror.elsewhere++;
        return;
    }
    const bool textured = texture.texture != gfx::kNullTexture;
    noktus::Draw2D draw;
    draw.material = ToMaterial(state, texture);
    if (textured) {
        const std::optional<noktus::TextureId> sampled = Sampled(mirror, texture);
        if (!sampled) {
            mirror.skipped++;
            return;
        }
        draw.material.albedo = *sampled;
    } else {
        draw.material.albedo = noktus::TextureId::None;
    }
    std::vector<noktus::Vertex2D> converted;
    converted.reserve(vertices.size());
    for (const gfx::Vertex2D &vertex : vertices) {
        converted.push_back(ToVertex2D(vertex, textured));
    }
    draw.vertices = converted;
    draw.primitive = ToPrimitive(primitive);
    draw.layer = ToLayer(DrawLayer2D(primitive, vertices, texture, state));
    draw.over_the_window = over_the_window;
    // Whole draws anchor by the centre of their bounds, as today's renderer decides it.
    const gfx::UiAnchor anchor = gfx::CurrentUiAnchor();
    float               low_x = vertices[0].x, high_x = vertices[0].x, low_y = vertices[0].y, high_y = vertices[0].y;
    for (const gfx::Vertex2D &vertex : vertices) {
        low_x = std::min(low_x, vertex.x);
        high_x = std::max(high_x, vertex.x);
        low_y = std::min(low_y, vertex.y);
        high_y = std::max(high_y, vertex.y);
    }
    const float centre_x = (low_x + high_x) * 0.5f;
    const float centre_y = (low_y + high_y) * 0.5f;
    // Depth places a draw among the meshes, and a picture of the frame, or one composed against it (FramePictureScope), lies where the frame does.
    draw.follows_interface_size = state.depth_test == gfx::DepthTest::Always && !state.depth_write && texture.texture != gfx::kPreviousFrame &&
                                  !mirror.frame_images.contains(texture.texture) && !DrawingFramePicture();
    if (draw.follows_interface_size) {
        draw.anchor.x = centre_x < anchor.left_until ? -1 : centre_x >= anchor.right_from ? 1
                                                                                          : 0;
        draw.anchor.y = centre_y < anchor.top_until ? -1 : centre_y >= anchor.bottom_from ? 1
                                                                                          : 0;
        draw.anchor.max_aspect = anchor.max_aspect;
        draw.anchor.moves_clip = anchor.scissor && (draw.anchor.x != 0 || draw.anchor.y != 0);
    }
    Guarded([&] { mirror.renderer->Draw(draw); });
    mirror.drawn++;
}

} // namespace dc::render
