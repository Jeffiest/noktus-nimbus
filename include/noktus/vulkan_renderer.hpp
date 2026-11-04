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
    std::function<void(std::uint32_t *width, std::uint32_t *height)> pixel_size;
    Color                                        clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
};

/** Starts Vulkan on the best GPU that can draw to the window. Throws std::runtime_error if none can. */
std::unique_ptr<Renderer> CreateVulkanRenderer(const VulkanHost &host);

/** The last tick's picture as RGBA, for comparing and screenshots. Empty before the first tick ends, or during a tick. */
std::vector<std::uint8_t> ReadScreen(Renderer &renderer, std::uint32_t *width, std::uint32_t *height);

/** The GPU a renderer from CreateVulkanRenderer chose. */
std::string RendererDeviceName(const Renderer &renderer);

} // namespace noktus
