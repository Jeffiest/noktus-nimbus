#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <chrono>
#include <cstdio>
#include <vector>

#include "noktus/vulkan_renderer.hpp"

// Starts the renderer on a hidden window and presents a run of cleared frames.
int main() {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window *window = SDL_CreateWindow("Noktus Nimbus", 640, 480, SDL_WINDOW_VULKAN | SDL_WINDOW_HIDDEN);
    if (window == nullptr) {
        std::fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
        return 1;
    }
    noktus::VulkanHost host;
    std::uint32_t      count = 0;
    const char *const *names = SDL_Vulkan_GetInstanceExtensions(&count);
    host.instance_extensions.assign(names, names + count);
    host.create_surface = [&](void *instance, void **surface) {
        return SDL_Vulkan_CreateSurface(window, static_cast<VkInstance>(instance), nullptr, reinterpret_cast<VkSurfaceKHR *>(surface));
    };
    host.pixel_size = [&](std::uint32_t *width, std::uint32_t *height) {
        int w = 0;
        int h = 0;
        SDL_GetWindowSizeInPixels(window, &w, &h);
        *width = static_cast<std::uint32_t>(w);
        *height = static_cast<std::uint32_t>(h);
    };
    host.clear_color = {0.1f, 0.2f, 0.3f, 1.0f};
    {
        auto renderer = noktus::CreateVulkanRenderer(host);
        std::printf("device: %s\n", noktus::RendererDeviceName(*renderer).c_str());
        const auto start = std::chrono::steady_clock::now();
        constexpr int kFrames = 240;
        for (int frame = 0; frame < kFrames; frame++) {
            renderer->BeginTick();
            renderer->SetPass(noktus::Pass::Sky);
            renderer->EndTick();
        }
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        std::printf("%d frames in %.3f s\n", kFrames, seconds);

        // A red rectangle over the top left, half see-through over the clear colour.
        const noktus::Vertex2D quad[4] = {{.x = 0, .y = 0, .color = {1, 0, 0, 0.5f}},
                                          {.x = 320, .y = 0, .color = {1, 0, 0, 0.5f}},
                                          {.x = 320, .y = 240, .color = {1, 0, 0, 0.5f}},
                                          {.x = 0, .y = 240, .color = {1, 0, 0, 0.5f}}};
        noktus::Draw2D draw;
        draw.vertices = quad;
        draw.material.blend = noktus::Blend::Alpha;
        draw.material.fogged = false;
        renderer->BeginTick();
        renderer->Draw(draw);
        renderer->EndTick();
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        const std::vector<std::uint8_t> pixels = noktus::ReadScreen(*renderer, &width, &height);
        const std::uint8_t             *inside = pixels.data() + (static_cast<std::size_t>(10) * width + 10) * 4;
        const std::uint8_t             *outside = pixels.data() + (static_cast<std::size_t>(400) * width + 600) * 4;
        std::printf("inside %d %d %d, outside %d %d %d\n", inside[0], inside[1], inside[2], outside[0], outside[1], outside[2]);
    }
    SDL_DestroyWindow(window);
    SDL_Quit();
    std::puts("clean shutdown");
    return 0;
}
