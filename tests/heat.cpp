#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <vector>

#include "test_window.hpp"

// Fires' heat (Renderer::ApplyHeat): what's behind a source's column of rising air is bent; what's nearer, or outside the column, stays as drawn.
namespace {

constexpr noktus::Mat4 kIdentity = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
// Eye to clip with w the eye's depth and depth one over it, near being more, as Noktus's depth goes. Column by column.
constexpr noktus::Mat4 kPerspective = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0};

int g_failures = 0;

void Check(const char *what, bool passed) {
    std::printf("%s %s\n", passed ? "ok    " : "FAILED", what);
    g_failures += passed ? 0 : 1;
}

// A wall at a depth filling the left or right half of the frame, striped across.
std::array<noktus::Vertex3D, 4> Wall(float z, bool left) {
    const noktus::Color white = {1, 1, 1, 1};
    const float         a = left ? -z : 0.0f;
    const float         b = left ? 0.0f : z;
    return {noktus::Vertex3D{.position = {a, -z, z}, .u = 0, .v = 0, .color = white}, noktus::Vertex3D{.position = {b, -z, z}, .u = 32, .v = 0, .color = white},
            noktus::Vertex3D{.position = {b, z, z}, .u = 32, .v = 1, .color = white}, noktus::Vertex3D{.position = {a, z, z}, .u = 0, .v = 1, .color = white}};
}

struct Picture {
    std::vector<std::uint8_t> pixels;
    std::uint32_t             width = 0;
    std::uint32_t             height = 0;
    int                       Red(std::uint32_t x, std::uint32_t y) const { return pixels[(static_cast<std::size_t>(y) * width + x) * 4]; }
};

// A near wall on the left, a far one on the right, and heat rising from a point between them in depth, in the middle of the screen.
Picture Scene(noktus::Renderer &renderer, noktus::TextureId stripes, std::span<const noktus::HeatSource> heat) {
    constexpr std::array<std::uint32_t, 6> indices = {0, 1, 2, 0, 2, 3};
    noktus::MeshDraw                       wall;
    wall.transform = wall.local = wall.projection = kIdentity;
    wall.material.albedo = stripes;
    wall.material.filter = noktus::Filter::Nearest;
    wall.material.wrap_u = noktus::Wrap::Repeat;
    wall.material.lit = false;
    wall.material.fogged = false;
    wall.material.black_is_clear = false;
    wall.material.depth_test = noktus::DepthTest::NearerOrEqual;
    wall.vertex_colors = true;
    wall.index_count = 6;
    renderer.BeginTick();
    renderer.SetPass(noktus::Pass::Ground);
    const auto near = Wall(2.0f, true);
    const auto far = Wall(50.0f, false);
    renderer.Draw(near, indices, wall);
    renderer.Draw(far, indices, wall);
    renderer.SetPass(noktus::Pass::Effects);
    renderer.ApplyHeat(heat);
    renderer.EndTick();
    Picture picture;
    picture.pixels = noktus::ReadScreen(renderer, &picture.width, &picture.height);
    return picture;
}

// The walls, then a dim grey added over the left half of the screen, with the linear light ended between them or not.
Picture Added(noktus::Renderer &renderer, noktus::TextureId stripes, bool end_linear) {
    constexpr std::array<std::uint32_t, 6> indices = {0, 1, 2, 0, 2, 3};
    noktus::MeshDraw                       wall;
    wall.transform = wall.local = wall.projection = kIdentity;
    wall.material.albedo = stripes;
    wall.material.filter = noktus::Filter::Nearest;
    wall.material.wrap_u = noktus::Wrap::Repeat;
    wall.material.lit = false;
    wall.material.fogged = false;
    wall.material.black_is_clear = false;
    wall.material.depth_test = noktus::DepthTest::NearerOrEqual;
    wall.vertex_colors = true;
    wall.index_count = 6;
    renderer.BeginTick();
    renderer.SetPass(noktus::Pass::Ground);
    const auto near = Wall(2.0f, true);
    renderer.Draw(near, indices, wall);
    renderer.SetPass(noktus::Pass::Effects);
    if (end_linear) {
        renderer.EndLinearLight();
    }
    const noktus::Color                   grey = {0.3f, 0.3f, 0.3f, 1.0f};
    const std::array<noktus::Vertex2D, 4> corners = {noktus::Vertex2D{.x = 0, .y = 0, .color = grey}, noktus::Vertex2D{.x = 320, .y = 0, .color = grey},
                                                     noktus::Vertex2D{.x = 320, .y = 480, .color = grey}, noktus::Vertex2D{.x = 0, .y = 480, .color = grey}};
    noktus::Draw2D glow;
    glow.vertices = corners;
    glow.layer = noktus::Layer2D::World;
    glow.material.lit = false;
    glow.material.fogged = false;
    glow.material.blend = noktus::Blend::Additive;
    glow.material.depth_test = noktus::DepthTest::Always;
    glow.material.depth_write = false;
    renderer.Draw(glow);
    renderer.EndTick();
    Picture picture;
    picture.pixels = noktus::ReadScreen(renderer, &picture.width, &picture.height);
    return picture;
}

int Changed(const Picture &a, const Picture &b, std::uint32_t left, std::uint32_t top, std::uint32_t right, std::uint32_t bottom) {
    int changed = 0;
    for (std::uint32_t y = top; y < bottom; y++) {
        for (std::uint32_t x = left; x < right; x++) {
            changed += a.Red(x, y) != b.Red(x, y) ? 1 : 0;
        }
    }
    return changed;
}

} // namespace

int main() {
    TestWindow         window(640, 480);
    noktus::VulkanHost host = window.Host();
    host.clear_color = {0, 0, 0, 1};
    host.tick_rate = 60.0;
    {
        auto renderer = noktus::CreateVulkanRenderer(host);
        renderer->SetCamera({kIdentity, kPerspective});
        const noktus::TextureId          stripes = renderer->CreateTexture({.name = "heat stripes", .width = 2, .height = 1, .has_alpha = false});
        const std::array<std::uint8_t, 8> texels = {0, 0, 0, 255, 255, 255, 255, 255};
        renderer->UpdateTexture(stripes, 0, {0, 0, 2, 1}, texels);

        const Picture still = Scene(*renderer, stripes, {});
        // At a depth of 10, half a unit each side of the middle (a sixteenth of the screen's width each way), rising 4 units (a fifth of its height).
        const std::array<noktus::HeatSource, 1> torch = {noktus::HeatSource{.position = {0.0f, -2.0f, 10.0f}, .radius = 0.6f, .height = 4.0f, .strength = 1.0f}};
        const Picture bent = Scene(*renderer, stripes, torch);
        const int     far = Changed(still, bent, 320, 0, 640, 480);
        const int     near = Changed(still, bent, 0, 0, 318, 480);
        std::printf("heat: far pixels changed %d, near %d\n", far, near);
        Check("what's behind the rising air is bent", far > 50);
        Check("what's nearer than the heat stays as drawn", near == 0);
        Check("and outside its column, everything does", Changed(still, bent, 400, 0, 640, 480) == 0);
        const Picture later = Scene(*renderer, stripes, torch);
        Check("the air moves from tick to tick", Changed(bent, later, 320, 0, 640, 480) > 0);
        // A source that isn't one changes nothing, rather than writing NaN over the screen.
        const std::array<noktus::HeatSource, 2> broken = {noktus::HeatSource{.position = {std::nanf(""), 0.0f, 10.0f}, .radius = 0.6f, .height = 4.0f},
                                                          noktus::HeatSource{.position = {0.0f, -2.0f, 10.0f}, .radius = 0.0f, .height = 4.0f}};
        Check("sources that aren't finite or have no size are refused", Changed(still, Scene(*renderer, stripes, broken), 0, 0, 640, 480) == 0);
        // Behind the camera, nothing.
        const std::array<noktus::HeatSource, 1> behind = {noktus::HeatSource{.position = {0.0f, -2.0f, -10.0f}, .radius = 0.6f, .height = 4.0f}};
        Check("a source behind the eye bends nothing", Changed(still, Scene(*renderer, stripes, behind), 0, 0, 640, 480) == 0);
        // Without the linear scene there's no linear light to end.
        Check("ending linear light without it changes nothing", Changed(Added(*renderer, stripes, false), Added(*renderer, stripes, true), 0, 0, 640, 480) == 0);
        renderer->DestroyTexture(stripes);
    }
    // With it, what's added after the end is blended on the finished picture, as the PS2 blended, and differs from what's added in linear light.
    host.linear = true;
    {
        auto renderer = noktus::CreateVulkanRenderer(host);
        renderer->SetCamera({kIdentity, kPerspective});
        const noktus::TextureId          stripes = renderer->CreateTexture({.name = "heat stripes", .width = 2, .height = 1, .has_alpha = false});
        const std::array<std::uint8_t, 8> texels = {0, 0, 0, 255, 255, 255, 255, 255};
        renderer->UpdateTexture(stripes, 0, {0, 0, 2, 1}, texels);
        const Picture linear = Added(*renderer, stripes, false);
        const Picture ended = Added(*renderer, stripes, true);
        std::printf("linear light ended before a glow: %d pixels differ\n", Changed(linear, ended, 0, 0, 320, 480));
        Check("ending linear light changes how what's added after it blends", Changed(linear, ended, 0, 0, 320, 480) > 1000);
        Check("and nothing where nothing was added", Changed(linear, ended, 330, 0, 640, 480) == 0);
        renderer->DestroyTexture(stripes);
    }
    std::printf("%s\n", g_failures == 0 ? "all passed" : "FAILURES");
    return g_failures == 0 ? 0 : 1;
}
