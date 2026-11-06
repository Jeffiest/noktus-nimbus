#pragma once

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include "noktus/vulkan_renderer.hpp"

/** A hidden window for a test to start a renderer on. */
class TestWindow {
public:
    explicit TestWindow(int width = 640, int height = 480) : width_(width), height_(height) {
        if (!SDL_Init(SDL_INIT_VIDEO)) {
            std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
            std::exit(1);
        }
        window_ = SDL_CreateWindow("Noktus Nimbus", width, height, SDL_WINDOW_VULKAN | SDL_WINDOW_HIDDEN);
        if (window_ == nullptr) {
            std::fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
            std::exit(1);
        }
    }

    ~TestWindow() {
        SDL_DestroyWindow(window_);
        SDL_Quit();
    }

    noktus::VulkanHost Host() const {
        noktus::VulkanHost host;
        host.target_present_times = std::getenv("NOKTUS_NO_TARGET_TIMES") == nullptr;
        host.frame_width = 640.0f;
        host.frame_height = 480.0f;
        std::uint32_t      count = 0;
        const char *const *names = SDL_Vulkan_GetInstanceExtensions(&count);
        host.instance_extensions.assign(names, names + count);
        host.create_surface = [window = window_](void *instance, void **surface) {
            return SDL_Vulkan_CreateSurface(window, static_cast<VkInstance>(instance), nullptr, reinterpret_cast<VkSurfaceKHR *>(surface));
        };
        host.pixel_size = [w = width_, h = height_](std::uint32_t *width, std::uint32_t *height) {
            *width = static_cast<std::uint32_t>(w);
            *height = static_cast<std::uint32_t>(h);
        };
        return host;
    }

private:
    SDL_Window *window_ = nullptr;
    int         width_ = 0;
    int         height_ = 0;
};
