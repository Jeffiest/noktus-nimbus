#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "noktus/vulkan_renderer.hpp"

// Many mesh draws shared among workers: the picture has to come out exactly as it does on one thread, moving or not.
namespace {

constexpr noktus::Mat4                 kIdentity = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
constexpr std::array<std::uint32_t, 6> kIndices = {0, 1, 2, 0, 2, 3};
int g_draws = 12000; // fewer on the command line, for a thread checker on a software driver

struct Result {
    std::vector<std::uint8_t> tick;
    std::vector<std::uint8_t> between;
    double                    milliseconds = 0.0;
    std::uint64_t             dropped = 0;
    int                       workers = 0;
};

// Each draw has a cell of its own, and a colour of its own, so any one of them being wrong shows in the picture.
noktus::Mat4 Placed(int i, int tick) {
    noktus::Mat4 m = kIdentity;
    const float  turn = 0.05f * static_cast<float>(i % 17) * static_cast<float>(tick);
    m[0] = m[5] = 0.0055f * std::cos(turn);
    m[1] = 0.0055f * std::sin(turn);
    m[4] = -m[1];
    m[12] = -0.99f + (2.0f / 120.0f) * static_cast<float>(i % 120) + 0.004f * static_cast<float>(tick);
    m[13] = -0.99f + (2.0f / 100.0f) * static_cast<float>((i / 120) % 100);
    return m;
}

noktus::MeshDraw Draw(noktus::MeshId mesh, int i, int tick) {
    noktus::MeshDraw draw;
    draw.mesh = mesh;
    draw.key = static_cast<noktus::ObjectKey>(i + 1);
    draw.transform = Placed(i, tick);
    draw.local = draw.projection = kIdentity;
    draw.material.lit = false;
    draw.material.fogged = false;
    draw.material.depth_test = noktus::DepthTest::Always;
    draw.material.depth_write = false;
    draw.material.tint = {static_cast<float>(i % 7 + 1) / 8.0f, static_cast<float>(i % 11 + 1) / 12.0f, static_cast<float>(i % 13 + 1) / 14.0f, 1.0f};
    draw.vertex_colors = true;
    draw.index_count = 6;
    return draw;
}

Result Run(const noktus::VulkanHost &base, int workers, std::size_t parallel_from, int draws) {
    noktus::VulkanHost host = base;
    host.workers = workers;
    host.parallel_from = parallel_from;
    auto                                  renderer = noktus::CreateVulkanRenderer(host);
    const noktus::Color                   white = {1, 1, 1, 1};
    const std::array<noktus::Vertex3D, 4> quad = {noktus::Vertex3D{.position = {-1, -1, 0.5f}, .color = white}, noktus::Vertex3D{.position = {1, -1, 0.5f}, .color = white},
                                                  noktus::Vertex3D{.position = {1, 1, 0.5f}, .color = white}, noktus::Vertex3D{.position = {-1, 1, 0.5f}, .color = white}};
    const noktus::MeshId                  mesh = renderer->CreateMesh(quad, kIndices);
    const noktus::SurfaceId               surface = renderer->Surface({.width = 320, .height = 240});
    const auto                            tick = [&](int number) {
        renderer->BeginTick();
        renderer->SetCamera({kIdentity, kIdentity});
        // Some go to a surface of another size first, then its picture is drawn under the rest. Some have vertices of their own.
        renderer->DrawTo(surface);
        renderer->Clear({0, 0, 0, 1}, true, 0.0f, false);
        for (int i = 0; i < draws / 8; i++) {
            renderer->Draw(Draw(mesh, i, number));
        }
        renderer->DrawTo(noktus::SurfaceId::None);
        const std::array<noktus::Vertex2D, 4> corners = {noktus::Vertex2D{.x = 0, .y = 0, .u = 0, .v = 0, .color = white}, noktus::Vertex2D{.x = 640, .y = 0, .u = 640, .v = 0, .color = white},
                                                         noktus::Vertex2D{.x = 640, .y = 480, .u = 640, .v = 480, .color = white}, noktus::Vertex2D{.x = 0, .y = 480, .u = 0, .v = 480, .color = white}};
        noktus::Draw2D                        picture;
        picture.vertices = corners;
        picture.material.albedo = renderer->SurfaceTexture(surface);
        picture.material.black_is_clear = false;
        picture.material.fogged = false;
        picture.material.lit = false;
        picture.material.depth_test = noktus::DepthTest::Always;
        picture.material.depth_write = false;
        renderer->Draw(picture);
        for (int i = draws / 8; i < draws; i++) {
            if (i % 64 == 0) {
                renderer->Draw(quad, kIndices, Draw(noktus::MeshId::None, i, number));
            } else {
                renderer->Draw(Draw(mesh, i, number));
            }
        }
        renderer->EndTick();
    };
    tick(0);
    tick(1);
    Result        result;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    result.tick = noktus::ReadScreen(*renderer, &width, &height);
    renderer->DrawBetweenTicks(0.5f); // warms up what's made on first use, and links the ticks
    const auto started = std::chrono::steady_clock::now();
    const int  frames = draws >= 1000 ? 50 : 3;
    for (int i = 0; i < frames; i++) {
        renderer->DrawBetweenTicks(0.5f);
    }
    result.between = noktus::ReadScreen(*renderer, &width, &height);
    result.milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count() / frames;
    result.dropped = renderer->DroppedDraws();
    result.workers = noktus::TakePace(*renderer).workers;
    return result;
}

bool Same(const Result &a, const Result &b) { return a.tick == b.tick && a.between == b.between && a.dropped == b.dropped; }

} // namespace

int main(int count, char **arguments) {
    if (count > 1) {
        g_draws = std::atoi(arguments[1]);
    }
    // No window: presenting would make every frame wait for the display, and hide what the work costs.
    noktus::VulkanHost host;
    host.frame_width = 640.0f;
    host.frame_height = 480.0f;
    host.pixel_size = [](std::uint32_t *width, std::uint32_t *height) {
        *width = 640;
        *height = 480;
    };
    host.clear_color = {0, 0, 0, 1};
    const Result one = Run(host, 0, 1000000, g_draws);
    bool         passed = !one.tick.empty() && one.tick != one.between && one.dropped == 0;
    std::printf("no workers: %.2f ms a frame\n", one.milliseconds);
    for (const int workers : {1, 2, 4, 6}) {
        const Result shared = Run(host, workers, 1, g_draws);
        const bool   same = Same(shared, one) && shared.workers == workers;
        std::printf("%d workers: %.2f ms a frame, %s\n", workers, shared.milliseconds, same ? "the same picture" : "A DIFFERENT PICTURE");
        passed = passed && same;
    }
    if (count == 1) {
        // More draws than there's room for: the same ones are lost, with or without workers.
        const Result alone = Run(host, 0, 1000000, 16500);
        const Result shared = Run(host, 4, 1, 16500);
        std::printf("too many draws: %llu dropped, %s\n", static_cast<unsigned long long>(shared.dropped), Same(alone, shared) ? "the same picture" : "A DIFFERENT PICTURE");
        passed = passed && Same(alone, shared) && alone.dropped > 0;
    }
    std::puts(passed ? "shared frames: passed" : "shared frames: FAILED");
    return passed ? 0 : 1;
}
