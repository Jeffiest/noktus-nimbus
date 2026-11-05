#include <array>
#include <chrono>
#include <cstdio>
#include <string_view>
#include <thread>
#include <vector>

#include "test_window.hpp"

// Ticks handed to the render thread: nothing lost, nothing out of order, and everything the game does beside it stays safe.
namespace {

constexpr noktus::Mat4                 kIdentity = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
constexpr std::array<std::uint32_t, 6> kIndices = {0, 1, 2, 0, 2, 3};
constexpr std::array<std::uint8_t, 4>  kWhite = {255, 255, 255, 255};
constexpr std::array<std::uint8_t, 4>  kBlack = {0, 0, 0, 255};

int g_failures = 0;

void Check(const char *what, bool passed) {
    std::printf("%s %s\n", passed ? "ok    " : "FAILED", what);
    g_failures += passed ? 0 : 1;
}

noktus::Mat4 At(float x) {
    noktus::Mat4 m = kIdentity;
    m[12] = x;
    return m;
}

noktus::MeshDraw Draw(noktus::MeshId mesh, float x) {
    noktus::MeshDraw draw;
    draw.mesh = mesh;
    draw.key = static_cast<noktus::ObjectKey>(1);
    draw.transform = At(x);
    draw.local = draw.projection = kIdentity;
    draw.material.lit = false;
    draw.material.fogged = false;
    draw.material.depth_test = noktus::DepthTest::Always;
    draw.material.depth_write = false;
    draw.vertex_colors = true;
    draw.index_count = 6;
    return draw;
}

void Show(noktus::Renderer &renderer, noktus::TextureId texture, float width, float height) {
    const noktus::Color                   white = {1, 1, 1, 1};
    const std::array<noktus::Vertex2D, 4> quad = {noktus::Vertex2D{.x = 0, .y = 0, .u = 0, .v = 0, .color = white}, noktus::Vertex2D{.x = 640, .y = 0, .u = width, .v = 0, .color = white},
                                                  noktus::Vertex2D{.x = 640, .y = 480, .u = width, .v = height, .color = white}, noktus::Vertex2D{.x = 0, .y = 480, .u = 0, .v = height, .color = white}};
    noktus::Draw2D                        draw;
    draw.vertices = quad;
    draw.material.albedo = texture;
    draw.material.filter = noktus::Filter::Nearest;
    draw.material.black_is_clear = false;
    draw.material.fogged = false;
    draw.material.lit = false;
    draw.material.depth_test = noktus::DepthTest::Always;
    draw.material.depth_write = false;
    renderer.Draw(draw);
}

char Middle(noktus::Renderer &renderer) {
    std::uint32_t                   width = 0;
    std::uint32_t                   height = 0;
    const std::vector<std::uint8_t> pixels = noktus::ReadScreen(renderer, &width, &height);
    return pixels.empty() ? '?' : pixels[(static_cast<std::size_t>(height / 2) * width + width / 2) * 4] > 64 ? 'W' : '.';
}

// Eighths of the frame, across the middle.
char Column(noktus::Renderer &renderer, std::uint32_t eighth) {
    std::uint32_t                   width = 0;
    std::uint32_t                   height = 0;
    const std::vector<std::uint8_t> pixels = noktus::ReadScreen(renderer, &width, &height);
    return pixels.empty() ? '?' : pixels[(static_cast<std::size_t>(height / 2) * width + width * (eighth * 2 + 1) / 16) * 4] > 64 ? 'W' : '.';
}

} // namespace

int main() {
    TestWindow         window;
    noktus::VulkanHost host = window.Host();
    host.clear_color = {0, 0, 0, 1};
    host.paced = true;
    host.tick_rate = 240.0;
    {
        auto                                  renderer = noktus::CreateVulkanRenderer(host);
        const noktus::Color                   white = {1, 1, 1, 1};
        const std::array<noktus::Vertex3D, 4> quad = {noktus::Vertex3D{.position = {-0.25f, -1, 0.5f}, .color = white}, noktus::Vertex3D{.position = {0.25f, -1, 0.5f}, .color = white},
                                                      noktus::Vertex3D{.position = {0.25f, 1, 0.5f}, .color = white}, noktus::Vertex3D{.position = {-0.25f, 1, 0.5f}, .color = white}};
        const noktus::MeshId                  mesh = renderer->CreateMesh(quad, kIndices);
        renderer->SetCamera({kIdentity, kIdentity});

        // Ticks at their own pace, with the game making and destroying things all the while.
        constexpr int kTicks = 300;
        for (int i = 0; i < kTicks; i++) {
            const noktus::TextureId texture = renderer->CreateTexture({.width = 1, .height = 1});
            renderer->UpdateTexture(texture, 0, {0, 0, 1, 1}, kWhite);
            const noktus::MeshId made = renderer->CreateMesh(quad, kIndices);
            renderer->BeginTick();
            renderer->UpdateTexture(texture, 0, {0, 0, 1, 1}, kBlack);
            Show(*renderer, texture, 1, 1);
            renderer->Draw(Draw(made, 0));
            renderer->Draw(quad, kIndices, Draw(noktus::MeshId::None, 0));
            renderer->DestroyTexture(texture);
            renderer->DestroyMesh(made);
            renderer->EndTick();
            std::this_thread::sleep_for(std::chrono::milliseconds(i % 50 == 49 ? 20 : 2));
        }
        renderer->DrawBetweenTicks(1);
        Check("the last tick's picture", Middle(*renderer) == 'W');
        const noktus::PaceReport report = noktus::TakePace(*renderer);
        std::printf("frames %llu, ticks %llu, held %llu, missed %llu, display timing %d\n", static_cast<unsigned long long>(report.frames), static_cast<unsigned long long>(report.ticks),
                    static_cast<unsigned long long>(report.held), static_cast<unsigned long long>(report.missed), report.display_timing);
        Check("no tick lost", report.ticks == kTicks);
        Check("frames were shown", report.frames > 0);

        // What's done between ticks comes after the tick before it, though that tick may still be waiting for its moment.
        const noktus::TextureId later = renderer->CreateTexture({.width = 1, .height = 1});
        renderer->UpdateTexture(later, 0, {0, 0, 1, 1}, kWhite);
        for (int i = 0; i < 50; i++) {
            renderer->UpdateTexture(later, 0, {0, 0, 1, 1}, kWhite);
            renderer->BeginTick();
            Show(*renderer, later, 1, 1);
            renderer->EndTick();
            renderer->UpdateTexture(later, 0, {0, 0, 1, 1}, kBlack);
            renderer->BeginTick();
            Show(*renderer, renderer->LastFrame(), 640, 480);
            renderer->EndTick();
            renderer->DrawBetweenTicks(1);
            if (Middle(*renderer) != 'W') {
                Check("an update between ticks waits for the tick before it", false);
                break;
            }
        }

        // Each tick here moves the last one's picture along, so a tick played out of order or twice leaves it in the wrong place.
        for (int trial = 0; trial < 20; trial++) {
            renderer->BeginTick();
            renderer->Draw(Draw(mesh, -0.75f));
            renderer->EndTick();
            for (int step = 0; step < 2; step++) {
                renderer->BeginTick();
                const noktus::Color                   full = {1, 1, 1, 1};
                const std::array<noktus::Vertex2D, 4> moved = {noktus::Vertex2D{.x = 160, .y = 0, .u = 0, .v = 0, .color = full}, noktus::Vertex2D{.x = 800, .y = 0, .u = 640, .v = 0, .color = full},
                                                               noktus::Vertex2D{.x = 800, .y = 480, .u = 640, .v = 480, .color = full}, noktus::Vertex2D{.x = 160, .y = 480, .u = 0, .v = 480, .color = full}};
                noktus::Draw2D                        draw;
                draw.vertices = moved;
                draw.material.albedo = renderer->LastFrame();
                draw.material.filter = noktus::Filter::Nearest;
                draw.material.black_is_clear = false;
                draw.material.fogged = false;
                draw.material.lit = false;
                draw.material.depth_test = noktus::DepthTest::Always;
                draw.material.depth_write = false;
                renderer->Draw(draw);
                renderer->EndTick();
            }
            renderer->DrawBetweenTicks(1);
            if (Column(*renderer, 3) != '.' || Column(*renderer, 5) != 'W' || Column(*renderer, 7) != '.') {
                Check("ticks are played in order, once each", false);
                break;
            }
        }

        // A tick the display doesn't wait for: ended with no pause, every one still arrives.
        noktus::TakePace(*renderer);
        for (int i = 0; i < 200; i++) {
            renderer->BeginTick();
            renderer->Draw(Draw(mesh, 0));
            renderer->EndTick();
        }
        renderer->DrawBetweenTicks(1);
        Check("ticks faster than the display all arrive", noktus::TakePace(*renderer).ticks == 200);

        // Stopped with a tick still in hand.
        renderer->BeginTick();
        renderer->Draw(Draw(mesh, 0));
        renderer->EndTick();
        renderer->BeginTick();
        renderer->Draw(Draw(mesh, 0));
        std::printf("dropped draws: %llu\n", static_cast<unsigned long long>(renderer->DroppedDraws()));
        g_failures += renderer->DroppedDraws() == 0 ? 0 : 1;
    }
    Check("stopped with a tick in hand", true); // getting here is the check: a render thread that won't stop hangs in the destructor

    // Each tick as it ended, with motion off.
    host.interpolate = false;
    {
        auto                                  renderer = noktus::CreateVulkanRenderer(host);
        const noktus::Color                   white = {1, 1, 1, 1};
        const std::array<noktus::Vertex3D, 4> quad = {noktus::Vertex3D{.position = {-0.25f, -1, 0.5f}, .color = white}, noktus::Vertex3D{.position = {0.25f, -1, 0.5f}, .color = white},
                                                      noktus::Vertex3D{.position = {0.25f, 1, 0.5f}, .color = white}, noktus::Vertex3D{.position = {-0.25f, 1, 0.5f}, .color = white}};
        const noktus::MeshId                  mesh = renderer->CreateMesh(quad, kIndices);
        renderer->SetCamera({kIdentity, kIdentity});
        for (int i = 0; i < 30; i++) {
            renderer->BeginTick();
            renderer->Draw(Draw(mesh, 0));
            renderer->EndTick();
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
        }
        Check("motion off still shows ticks", noktus::TakePace(*renderer).ticks > 0);
    }
    std::puts(g_failures == 0 ? "paced: passed" : "paced: FAILED");
    return g_failures == 0 ? 0 : 1;
}
