#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "test_window.hpp"

// Starts the renderer on a hidden window and presents a run of cleared frames.
int main() {
    TestWindow         window;
    noktus::VulkanHost host = window.Host();
    bool passed = false;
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
        const auto near = [](const std::uint8_t *pixel, int r, int g, int b) { return std::abs(pixel[0] - r) <= 2 && std::abs(pixel[1] - g) <= 2 && std::abs(pixel[2] - b) <= 2; };
        passed = near(inside, 140, 26, 38) && near(outside, 25, 51, 76);
    }
    std::puts(passed ? "clean shutdown" : "window clears: FAILED");
    return passed ? 0 : 1;
}
