#include <array>
#include <cstdio>
#include <vector>

#include "noktus/vulkan_renderer.hpp"

// Changing the window's size and how the frame sits in it: everything sized from the window comes back at the new size, and ticks go on.
namespace {

constexpr noktus::Color kWhite = {1, 1, 1, 1};
constexpr noktus::Color kRed = {1, 0, 0, 1};

int g_failures = 0;

void Check(const char *what, bool passed) {
    std::printf("%s %s\n", passed ? "ok    " : "FAILED", what);
    g_failures += passed ? 0 : 1;
}

void Fill(noktus::Renderer &renderer, float left, float right, noktus::Color color, noktus::Layer2D layer, bool interface = false, noktus::Anchor anchor = {}) {
    const std::array<noktus::Vertex2D, 4> quad = {noktus::Vertex2D{.x = left, .y = 0, .color = color}, noktus::Vertex2D{.x = right, .y = 0, .color = color},
                                                  noktus::Vertex2D{.x = right, .y = 480, .color = color}, noktus::Vertex2D{.x = left, .y = 480, .color = color}};
    noktus::Draw2D                        draw;
    draw.vertices = quad;
    draw.layer = layer;
    draw.anchor = anchor;
    draw.follows_interface_size = interface;
    draw.material.fogged = false;
    draw.material.lit = false;
    draw.material.depth_test = noktus::DepthTest::Always;
    draw.material.depth_write = false;
    renderer.Draw(draw);
}

char At(noktus::Renderer &renderer, std::uint32_t x, std::uint32_t *width_out = nullptr) {
    std::uint32_t                   width = 0;
    std::uint32_t                   height = 0;
    const std::vector<std::uint8_t> pixels = noktus::ReadScreen(renderer, &width, &height);
    if (width_out != nullptr) {
        *width_out = width;
    }
    if (x >= width) {
        return '?';
    }
    const std::uint8_t *pixel = pixels.data() + (static_cast<std::size_t>(height / 2) * width + x) * 4;
    return pixel[0] > 128 ? (pixel[1] > 128 ? 'W' : 'R') : '.';
}

} // namespace

int main() {
    noktus::VulkanHost host;
    host.frame_width = 640.0f;
    host.frame_height = 480.0f;
    host.pixel_size = [](std::uint32_t *width, std::uint32_t *height) {
        *width = 640;
        *height = 480;
    };
    host.clear_color = {0, 0, 0, 1};
    auto                    renderer = noktus::CreateVulkanRenderer(host);
    const noktus::SurfaceId follows = renderer->Surface({.width = 640, .height = 480, .follows_window = true});
    const noktus::SurfaceId plain = renderer->Surface({.width = 320, .height = 240});

    const auto tick = [&] {
        renderer->BeginTick();
        renderer->DrawTo(follows);
        renderer->Clear({1, 0, 0, 1}, true, 0.0f, false);
        renderer->DrawTo(plain);
        renderer->Clear({1, 1, 1, 1}, true, 0.0f, false);
        renderer->DrawTo(noktus::SurfaceId::None);
        // The whole of the surface that follows the window, then the frame's middle.
        const std::array<noktus::Vertex2D, 4> quad = {noktus::Vertex2D{.x = 0, .y = 0, .u = 0, .v = 0, .color = kWhite}, noktus::Vertex2D{.x = 640, .y = 0, .u = 640, .v = 0, .color = kWhite},
                                                      noktus::Vertex2D{.x = 640, .y = 480, .u = 640, .v = 480, .color = kWhite}, noktus::Vertex2D{.x = 0, .y = 480, .u = 0, .v = 480, .color = kWhite}};
        noktus::Draw2D                        draw;
        draw.vertices = quad;
        draw.layer = noktus::Layer2D::Window;
        draw.material.albedo = renderer->SurfaceTexture(follows);
        draw.material.black_is_clear = false;
        draw.material.fogged = false;
        draw.material.lit = false;
        draw.material.depth_test = noktus::DepthTest::Always;
        draw.material.depth_write = false;
        renderer->Draw(draw);
        renderer->EndTick();
    };

    tick();
    std::uint32_t width = 0;
    Check("the start: red over the frame", At(*renderer, 320, &width) == 'R' && width == 640);

    renderer->Resize(1280, 720);
    tick();
    Check("wider: the picture is the new size", At(*renderer, 640, &width) == 'R' && width == 1280);
    Check("wider: the surface reaches the window's edge", At(*renderer, 5) == 'R' && At(*renderer, 1274) == 'R');

    renderer->BeginTick();
    renderer->Clear({0, 0, 0, 1}, true, 0.0f, false);
    renderer->EndTick();
    renderer->DrawBetweenTicks(1);
    Check("a frame between ticks after a resize, drawn on the new image", At(*renderer, 5) == '.' && At(*renderer, 1200, &width) == '.' && width == 1280);

    // A surface written once and only read since keeps its picture through a change.
    tick();
    const auto show_plain = [&] {
        renderer->BeginTick();
        const std::array<noktus::Vertex2D, 4> quad = {noktus::Vertex2D{.x = 0, .y = 0, .u = 0, .v = 0, .color = kWhite}, noktus::Vertex2D{.x = 640, .y = 0, .u = 320, .v = 0, .color = kWhite},
                                                      noktus::Vertex2D{.x = 640, .y = 480, .u = 320, .v = 240, .color = kWhite}, noktus::Vertex2D{.x = 0, .y = 480, .u = 0, .v = 240, .color = kWhite}};
        noktus::Draw2D                        draw;
        draw.vertices = quad;
        draw.material.albedo = renderer->SurfaceTexture(plain);
        draw.material.black_is_clear = false;
        draw.material.fogged = false;
        draw.material.lit = false;
        draw.material.depth_test = noktus::DepthTest::Always;
        draw.material.depth_write = false;
        renderer->Draw(draw);
        renderer->EndTick();
    };
    renderer->Resize(1000, 720);
    show_plain();
    Check("a surface keeps its picture through a resize", At(*renderer, 500) == 'W');
    renderer->Resize(1280, 720);
    tick();

    renderer->SetLayout({.fit = noktus::FrameFit::Letterbox});
    tick();
    Check("letterboxed: bars at the sides", At(*renderer, 5) == '.' && At(*renderer, 1274) == '.');
    Check("letterboxed: the frame between them", At(*renderer, 170) == 'R' && At(*renderer, 1110) == 'R');
    renderer->BeginTick();
    renderer->Clear({1, 0, 0, 1}, true, 0.0f, false);
    renderer->EndTick();
    Check("letterboxed: a clear stays out of the bars", At(*renderer, 5) == '.' && At(*renderer, 640) == 'R');
    renderer->BeginTick();
    Fill(*renderer, -500, 1140, kRed, noktus::Layer2D::World);
    renderer->EndTick();
    Check("letterboxed: so does a draw past the frame", At(*renderer, 5) == '.' && At(*renderer, 1274) == '.' && At(*renderer, 640) == 'R');
    renderer->BeginTick();
    {
        const std::array<noktus::Vertex2D, 4> corner = {noktus::Vertex2D{.x = -100, .y = 0, .color = kWhite}, noktus::Vertex2D{.x = -50, .y = 0, .color = kWhite},
                                                        noktus::Vertex2D{.x = -50, .y = 480, .color = kWhite}, noktus::Vertex2D{.x = -100, .y = 480, .color = kWhite}};
        noktus::Draw2D                        draw;
        draw.vertices = corner;
        draw.over_the_window = true;
        draw.material.fogged = false;
        draw.material.lit = false;
        draw.material.depth_test = noktus::DepthTest::Always;
        draw.material.depth_write = false;
        renderer->Draw(draw);
    }
    renderer->EndTick();
    Check("letterboxed: something over the window still shows", At(*renderer, 40) == 'W');

    renderer->SetLayout({.fit = noktus::FrameFit::Fill});
    tick();
    Check("back to filling the window", At(*renderer, 5) == 'R');

    // The interface scales about the frame's centre, and what doesn't follow it stays.
    renderer->SetLayout({.fit = noktus::FrameFit::Fill, .interface_scale = 0.5f});
    renderer->BeginTick();
    Fill(*renderer, 0, 640, kRed, noktus::Layer2D::Ui, true);
    renderer->EndTick();
    Check("a smaller interface: the middle", At(*renderer, 640) == 'R');
    Check("a smaller interface: not the frame's edge", At(*renderer, 200) == '.' && At(*renderer, 390) == '.' && At(*renderer, 410) == 'R');
    renderer->BeginTick();
    Fill(*renderer, 0, 640, kRed, noktus::Layer2D::Ui, false);
    renderer->EndTick();
    Check("what doesn't follow it stays the frame's size", At(*renderer, 200) == 'R');

    // Anchored, to the left edge: 40 logical across at the smaller size is 30 pixels.
    renderer->BeginTick();
    Fill(*renderer, 0, 40, kWhite, noktus::Layer2D::Ui, true, {.x = -1});
    renderer->EndTick();
    Check("anchored to the window's edge", At(*renderer, 10) == 'W' && At(*renderer, 40) == '.');

    // A piece hiding past its frame stays hidden on a wider window, though the window could show it.
    renderer->SetLayout({.fit = noktus::FrameFit::Fill});
    renderer->BeginTick();
    Fill(*renderer, -100, -20, kWhite, noktus::Layer2D::Ui, true, {.x = -1});
    renderer->EndTick();
    Check("an anchored piece past its frame stays hidden", At(*renderer, 60) == '.' && At(*renderer, 10) == '.');

    // An anchored piece stops at its frame's edge, and a clip moving with it moves.
    renderer->BeginTick();
    Fill(*renderer, 0, 40, kWhite, noktus::Layer2D::Ui, true, {.x = 1});
    renderer->EndTick();
    Check("anchored to the right: moved by the window's margin", At(*renderer, 340) == 'W' && At(*renderer, 170) == '.');
    renderer->BeginTick();
    Fill(*renderer, 0, 40, kWhite, noktus::Layer2D::Ui, true, {.x = 1, .max_aspect = 4.0f / 3.0f});
    renderer->EndTick();
    Check("held to a narrower area, it stays with the frame", At(*renderer, 170) == 'W' && At(*renderer, 330) == '.');

    // A size of nothing, or more than any GPU can make, changes nothing.
    renderer->SetLayout({});
    renderer->Resize(0, 0);
    tick();
    Check("no size at all is ignored", At(*renderer, 640, &width) == 'R' && width == 1280);
    renderer->Resize(1000000, 720);
    tick();
    Check("nor one too large", At(*renderer, 640, &width) == 'R' && width == 1280);

    // Anything shrunk or made again keeps going.
    for (int i = 0; i < 6; i++) {
        renderer->Resize(320 + static_cast<std::uint32_t>(i) * 200, 240 + static_cast<std::uint32_t>(i) * 100);
        tick();
        renderer->DrawBetweenTicks(0.5f);
    }
    Check("many sizes in a row", At(*renderer, 700, &width) == 'R' && width == 1320);
    std::printf("dropped draws: %llu\n", static_cast<unsigned long long>(renderer->DroppedDraws()));
    g_failures += renderer->DroppedDraws() == 0 ? 0 : 1;
    std::puts(g_failures == 0 ? "window shapes: passed" : "window shapes: FAILED");
    return g_failures == 0 ? 0 : 1;
}
