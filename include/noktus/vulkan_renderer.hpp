#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "noktus/renderer.hpp"

namespace noktus {

/** What the program hosting a renderer provides. Handles are untyped so that a game needs no Vulkan or window headers of its own. */
struct VulkanHost {
    std::string                                  app_name = "Noktus Nimbus";
    std::vector<const char *>                    instance_extensions;
    std::function<bool(void *instance, void **)> create_surface; /**< Makes the window's surface. Left empty, nothing is shown. */
    std::function<void(std::uint32_t *width, std::uint32_t *height)> pixel_size; /**< When paced, may be called on the render thread. */
    Color                                        clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    /**
     * Draws on a thread of its own, paced to the display, needing a surface. Ticks only hand over, so a slow tick can't hold up the display, or the display a tick.
     * Left off, each tick is drawn in EndTick: what comparing pictures needs, since nothing depends on timing.
     */
    bool   paced = false;
    double tick_rate = 60.0;  /**< Ticks a second, when paced. */
    double cushion = 0.1;     /**< How far behind the newest tick to stand, in ticks, when paced: more is steadier when ticks arrive unevenly, less answers input sooner. */
    bool   interpolate = true; /**< Moves things between ticks, when paced. Off, each frame shows the last tick as it ended. */
};

/** How paced frames have gone. Times are milliseconds between frames reaching the display. */
struct PaceReport {
    std::uint64_t frames = 0;
    std::uint64_t ticks = 0;
    std::uint64_t held = 0;           /**< Frames that stopped at the last tick because the next was late. */
    std::uint64_t missed = 0;         /**< Frames that took more than one refresh. */
    double        mean_interval = 0.0;
    double        slowest_1_percent = 0.0;
    double        worst_interval = 0.0;
    bool          display_timing = false; /**< Whether the driver says when frames reach the display. Otherwise these are the renderer's own timings. */
    bool          variable = false;       /**< Whether frames were being shown as they finished, not on a fixed grid. */
    int           frames_ahead = 1;       /**< Frames queued for the display: more when a frame can't be finished in one refresh, at the cost of that much latency. */
};

/** Starts Vulkan on the best GPU that can draw to the window. Throws std::runtime_error if none can. */
std::unique_ptr<Renderer> CreateVulkanRenderer(const VulkanHost &host);

/** The picture last drawn as RGBA, for comparing and screenshots. Empty before the first tick ends, or during a tick. */
std::vector<std::uint8_t> ReadScreen(Renderer &renderer, std::uint32_t *width, std::uint32_t *height);

/** How paced frames have gone since the last report, starting a new one. */
PaceReport TakePace(Renderer &renderer);

/** The GPU a renderer from CreateVulkanRenderer chose. */
std::string RendererDeviceName(const Renderer &renderer);

} // namespace noktus
