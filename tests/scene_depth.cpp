#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <optional>
#include <thread>
#include <vector>

#include "test_window.hpp"

// Copying the scene's depth to a surface: what's drawn there is hidden by the scene exactly where it would be on the screen.
namespace {

std::array<noktus::Vertex2D, 4> Quad(float x0, float x1, float depth, noktus::Color color) {
    return {noktus::Vertex2D{.x = x0, .y = 0, .depth = depth, .u = x0, .v = 0, .color = color}, noktus::Vertex2D{.x = x1, .y = 0, .depth = depth, .u = x1, .v = 0, .color = color},
            noktus::Vertex2D{.x = x1, .y = 480, .depth = depth, .u = x1, .v = 480, .color = color}, noktus::Vertex2D{.x = x0, .y = 480, .depth = depth, .u = x0, .v = 480, .color = color}};
}

} // namespace

int main() {
    TestWindow         window;
    noktus::VulkanHost host = window.Host();
    bool passed = false;
    {
        auto renderer = noktus::CreateVulkanRenderer(host);
        const noktus::SurfaceId surface = renderer->Surface({.width = 320, .height = 240, .has_alpha = true});

        noktus::Draw2D draw;
        draw.material.fogged = false;
        draw.material.lit = false;

        renderer->BeginTick();
        // The scene: something half way back over the left half of the frame, nothing over the right.
        const auto scene = Quad(0, 320, 0.5f, {0.0f, 0.0f, 1.0f, 1.0f});
        draw.vertices = scene;
        draw.material.depth_test = noktus::DepthTest::Always;
        draw.material.depth_write = true;
        renderer->Draw(draw);

        renderer->DrawTo(surface);
        renderer->CopySceneDepth({0, 0, 640, 480});
        renderer->Clear({0.0f, 0.0f, 0.0f, 1.0f}, true, 0.0f, false);
        // Behind that half-way depth, across the surface: it should show only where the scene left nothing.
        const auto behind = std::array<noktus::Vertex2D, 4>{noktus::Vertex2D{.x = 0, .y = 0, .depth = 0.25f, .color = {1, 0, 0, 1}}, noktus::Vertex2D{.x = 320, .y = 0, .depth = 0.25f, .color = {1, 0, 0, 1}},
                                                            noktus::Vertex2D{.x = 320, .y = 240, .depth = 0.25f, .color = {1, 0, 0, 1}}, noktus::Vertex2D{.x = 0, .y = 240, .depth = 0.25f, .color = {1, 0, 0, 1}}};
        draw.vertices = behind;
        draw.material.depth_test = noktus::DepthTest::NearerOrEqual;
        draw.material.depth_write = false;
        renderer->Draw(draw);

        renderer->DrawTo(noktus::SurfaceId::None);
        const auto shown = Quad(0, 640, 1.0f, {1.0f, 1.0f, 1.0f, 1.0f});
        std::array<noktus::Vertex2D, 4> picture = shown;
        picture[1].u = picture[2].u = 320.0f;
        picture[2].v = picture[3].v = 240.0f;
        draw.vertices = picture;
        draw.material.albedo = renderer->SurfaceTexture(surface);
        draw.material.depth_test = noktus::DepthTest::Always;
        draw.material.black_is_clear = false;
        draw.material.filter = noktus::Filter::Nearest;
        renderer->Draw(draw);
        renderer->ReadDepth(0, {100, 100, 8, 16});
        renderer->ReadDepth(1, {400, 100, 8, 16});
        renderer->ReadDepth(2, {312, 100, 16, 16}); // across both: the farther wins
        renderer->ReadDepth(noktus::Renderer::kDepthReads, {100, 100, 8, 16}); // no such slot
        renderer->EndTick();

        std::uint32_t                   width = 0;
        std::uint32_t                   height = 0;
        const std::vector<std::uint8_t> pixels = noktus::ReadScreen(*renderer, &width, &height);
        const std::uint8_t             *left = pixels.data() + (static_cast<std::size_t>(240) * width + 160) * 4;
        const std::uint8_t             *right = pixels.data() + (static_cast<std::size_t>(240) * width + 480) * 4;
        std::printf("device: %s\nleft %d %d %d, right %d %d %d\n", noktus::RendererDeviceName(*renderer).c_str(), left[0], left[1], left[2], right[0], right[1], right[2]);
        passed = left[0] < 8 && right[0] > 100;
        // What the host chooses settings by: the GPU named as RendererDeviceName names it, of a kind Vulkan says, with memory of its own.
        const noktus::GpuFacts gpu = noktus::RendererGpu(*renderer);
        const char *const      kinds[] = {"discrete", "integrated", "software", "other"};
        std::printf("gpu: %s, %s, %.0f MB\n", gpu.name.c_str(), kinds[static_cast<int>(gpu.kind)], static_cast<double>(gpu.memory) / 1048576.0);
        passed = passed && gpu.name == noktus::RendererDeviceName(*renderer) && gpu.memory > 0;

        // A frame between ticks copies depth into its stand-in for the surface, and comes out the same.
        renderer->DrawBetweenTicks(1);
        const std::vector<std::uint8_t> again = noktus::ReadScreen(*renderer, &width, &height);
        const bool                      same = again == pixels;
        std::printf("between ticks: %s\n", same ? "the same" : "different");
        passed = passed && same;

        // An answer takes as long as the GPU does, and playing the tick again doesn't ask again.
        const bool nothing_yet = !renderer->DepthResult(3).has_value() && !renderer->DepthResult(noktus::Renderer::kDepthReads).has_value();
        for (int i = 0; i < 3; i++) {
            renderer->BeginTick();
            renderer->EndTick();
        }
        const std::optional<float> scene_depth = renderer->DepthResult(0);
        const std::optional<float> open_sky = renderer->DepthResult(1);
        const std::optional<float> across = renderer->DepthResult(2);
        std::printf("depth: %.3f, %.3f, %.3f\n", scene_depth.value_or(-1.0f), open_sky.value_or(-1.0f), across.value_or(-1.0f));
        passed = passed && nothing_yet && scene_depth && std::abs(*scene_depth - 0.5f) < 0.001f && open_sky && *open_sky == 0.0f && across && *across == 0.0f;
    }
    // Paced, a tick that only reads depth back plays its first time lean, leaving the screen alone: a frame shown of it answers, with its depth.
    {
        noktus::VulkanHost paced = host;
        paced.paced = true;
        paced.tick_rate = 240.0;
        auto           renderer = noktus::CreateVulkanRenderer(paced);
        noktus::Draw2D draw;
        draw.material.fogged = false;
        draw.material.lit = false;
        draw.material.depth_test = noktus::DepthTest::Always;
        draw.material.depth_write = true;
        const auto scene = Quad(0, 320, 0.5f, {0.0f, 0.0f, 1.0f, 1.0f});
        draw.vertices = scene;
        bool answered = false;
        for (int i = 0; i < 60 && !answered; i++) {
            renderer->BeginTick();
            renderer->Draw(draw);
            renderer->ReadDepth(0, {100, 100, 8, 16});
            renderer->ReadDepth(1, {400, 100, 8, 16});
            renderer->EndTick();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            const std::optional<float> scene_depth = renderer->DepthResult(0);
            const std::optional<float> open_sky = renderer->DepthResult(1);
            answered = scene_depth && std::abs(*scene_depth - 0.5f) < 0.001f && open_sky && *open_sky == 0.0f;
        }
        std::printf("paced, depth read back: %s\n", answered ? "answered" : "not answered");
        passed = passed && answered;
    }
    std::puts(passed ? "scene depth: passed" : "scene depth: FAILED");
    return passed ? 0 : 1;
}
