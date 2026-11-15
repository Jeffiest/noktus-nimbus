#include <algorithm>
#include <array>
#include <cstdio>
#include <vector>

#include "test_window.hpp"

// Water drawn from what's behind it (MeshDraw::refracts): what's behind, shifted by the ripple, and never what stands in front of the water.
namespace {

constexpr noktus::Mat4 kIdentity = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
// Eye to clip with w the eye's depth and depth one over it, near being more, as Noktus's depth goes. Column by column.
constexpr noktus::Mat4 kPerspective = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0};
constexpr std::array<std::uint32_t, 6> kQuad = {0, 1, 2, 0, 2, 3};

int g_failures = 0;

void Check(const char *what, bool passed) {
    std::printf("%s %s\n", passed ? "ok    " : "FAILED", what);
    g_failures += passed ? 0 : 1;
}

// A rectangle at a depth, from one ndc x to another, the whole height, its texture repeated u_span times across it.
std::array<noktus::Vertex3D, 4> Rect(float z, float left, float right, noktus::Color color, float u_span = 0.0f, float shift = 0.0f) {
    const bool  shifted = shift != 0.0f;
    const float u0 = shifted ? shift : 0.0f;
    const float u1 = shifted ? shift : u_span;
    const float v1 = shifted ? 0.0f : 1.0f;
    return {noktus::Vertex3D{.position = {left * z, -z, z}, .u = u0, .v = 0, .color = color}, noktus::Vertex3D{.position = {right * z, -z, z}, .u = u1, .v = 0, .color = color},
            noktus::Vertex3D{.position = {right * z, z, z}, .u = u1, .v = v1, .color = color}, noktus::Vertex3D{.position = {left * z, z, z}, .u = u0, .v = v1, .color = color}};
}

noktus::MeshDraw Plain(noktus::TextureId texture) {
    noktus::MeshDraw draw;
    draw.transform = draw.local = draw.projection = kIdentity;
    draw.material.albedo = texture;
    draw.material.filter = noktus::Filter::Nearest;
    draw.material.wrap_u = noktus::Wrap::Repeat;
    draw.material.lit = false;
    draw.material.fogged = false;
    draw.material.black_is_clear = false;
    draw.material.depth_test = noktus::DepthTest::NearerOrEqual;
    draw.vertex_colors = true;
    draw.index_count = 6;
    return draw;
}

struct Picture {
    std::vector<std::uint8_t> pixels;
    std::uint32_t             width = 0;
    std::uint32_t             height = 0;
    int                       At(std::uint32_t x, std::uint32_t y, int channel) const { return pixels[(static_cast<std::size_t>(y) * width + x) * 4 + channel]; }
};

// A striped wall far off, a red post near on the left, and water between them over the middle, drawn from what's behind it, shifted a tenth of the
// screen to the left (64 pixels).
Picture Scene(noktus::Renderer &renderer, noktus::TextureId stripes, bool water, bool writes_depth = false) {
    const noktus::Color white = {1, 1, 1, 1};
    const noktus::Color red = {1, 0, 0, 1};
    renderer.BeginTick();
    renderer.SetPass(noktus::Pass::Ground);
    noktus::MeshDraw wall = Plain(stripes);
    wall.material.depth_write = true;
    const auto far = Rect(50.0f, -1.0f, 1.0f, white, 32.0f);
    renderer.Draw(far, kQuad, wall);
    noktus::MeshDraw post = Plain(noktus::TextureId::None);
    post.material.depth_write = true;
    const auto near = Rect(2.0f, -1.0f, -0.2f, red);
    renderer.Draw(near, kQuad, post);
    if (water) {
        renderer.SetPass(noktus::Pass::Water);
        noktus::MeshDraw surface = Plain(noktus::TextureId::None);
        surface.material.blend = noktus::Blend::Alpha;
        surface.material.depth_write = writes_depth;
        surface.material.filter = noktus::Filter::Nearest;
        surface.material.wrap_u = surface.material.wrap_v = noktus::Wrap::Clamp;
        surface.uv_source = noktus::UvSource::Screen;
        surface.refracts = true;
        const auto plane = Rect(10.0f, -0.6f, 0.6f, white, 0.0f, -0.1f); // what's behind as it is
        renderer.Draw(plane, kQuad, surface);
        if (writes_depth) {
            // Drawn after the water and behind it: hidden by the depth it wrote, as on the PS2.
            renderer.SetPass(noktus::Pass::Effects);
            noktus::MeshDraw behind = Plain(noktus::TextureId::None);
            const auto       green = Rect(20.0f, 0.0f, 0.4f, {0, 1, 0, 1});
            renderer.Draw(green, kQuad, behind);
        }
    }
    renderer.EndTick();
    Picture picture;
    picture.pixels = noktus::ReadScreen(renderer, &picture.width, &picture.height);
    return picture;
}

// The wall, and the game's clear water 40 units in front of it; the water's mean red and blue over its middle.
std::array<double, 2> Deep(noktus::Renderer &renderer, noktus::TextureId stripes) {
    const noktus::Color white = {1, 1, 1, 1};
    renderer.BeginTick();
    renderer.SetPass(noktus::Pass::Ground);
    noktus::MeshDraw wall = Plain(stripes);
    wall.material.depth_write = true;
    const auto far = Rect(50.0f, -1.0f, 1.0f, white, 32.0f);
    renderer.Draw(far, kQuad, wall);
    renderer.SetPass(noktus::Pass::Water);
    noktus::MeshDraw surface = Plain(noktus::TextureId::None);
    surface.material.blend = noktus::Blend::Alpha;
    surface.material.depth_write = false;
    surface.uv_source = noktus::UvSource::Screen;
    surface.refracts = true;
    const auto plane = Rect(10.0f, -0.6f, 0.6f, {1, 1, 1, 1}, 0.0f, 0.0f); // the game's neutral water, a clear refraction
    renderer.Draw(plane, kQuad, surface);
    renderer.EndTick();
    std::uint32_t                   width = 0;
    std::uint32_t                   height = 0;
    const std::vector<std::uint8_t> pixels = noktus::ReadScreen(renderer, &width, &height);
    std::array<double, 2> sum = {};
    for (std::uint32_t x = 250; x < 390; x++) {
        sum[0] += pixels[(static_cast<std::size_t>(240) * width + x) * 4];
        sum[1] += pixels[(static_cast<std::size_t>(240) * width + x) * 4 + 2];
    }
    return {sum[0] / 140.0, sum[1] / 140.0};
}

} // namespace

int main() {
    TestWindow         window(640, 480);
    noktus::VulkanHost host = window.Host();
    host.clear_color = {0, 0, 0, 1};
    host.tick_rate = 60.0;
    host.water_clarity = 0.0f; // first, water as the game drew it
    {
        auto renderer = noktus::CreateVulkanRenderer(host);
        renderer->SetCamera({kIdentity, kPerspective});
        const noktus::TextureId          stripes = renderer->CreateTexture({.name = "water stripes", .width = 2, .height = 1, .has_alpha = false});
        const std::array<std::uint8_t, 8> texels = {0, 0, 0, 255, 255, 255, 255, 255};
        renderer->UpdateTexture(stripes, 0, {0, 0, 2, 1}, texels);

        const Picture dry = Scene(*renderer, stripes, false);
        const Picture wet = Scene(*renderer, stripes, true);
        // Right of the post, the water's shifted samples land on it: they're nearer than the water, so its own place is taken instead.
        int red_in_water = 0;
        for (std::uint32_t x = 260; x < 320; x++) {
            red_in_water += wet.At(x, 240, 0) > 200 && wet.At(x, 240, 1) < 50 && wet.At(x, 240, 2) < 50 ? 1 : 0;
        }
        // Further right, it shows the wall 64 pixels to its left.
        int shifted = 0;
        int differs = 0;
        for (std::uint32_t x = 400; x < 500; x++) {
            shifted += wet.At(x, 240, 0) == dry.At(x - 64, 240, 0) ? 1 : 0;
            differs += wet.At(x, 240, 0) != dry.At(x, 240, 0) ? 1 : 0;
        }
        int post_kept = 0;
        for (std::uint32_t x = 200; x < 250; x++) {
            post_kept += wet.At(x, 240, 0) == dry.At(x, 240, 0) && wet.At(x, 240, 1) == dry.At(x, 240, 1) ? 1 : 0;
        }
        std::printf("water: %d red pixels pulled in, %d of 100 shifted as asked (%d changed), post kept on %d of 50\n", red_in_water, shifted, differs, post_kept);
        Check("what stands in front of the water isn't pulled into it", red_in_water == 0);
        Check("what's behind is seen shifted by the ripple", shifted >= 95 && differs > 20);
        Check("the water is hidden by what stands in front of it", post_kept == 50);
        // The dungeons' water writes depth: drawn the same, and what's drawn after it behind it stays hidden.
        const Picture deep = Scene(*renderer, stripes, true, true);
        int same = 0;
        int green = 0;
        for (std::uint32_t x = 330; x < 440; x++) {
            same += deep.At(x, 240, 0) == wet.At(x, 240, 0) && deep.At(x, 240, 1) == wet.At(x, 240, 1) ? 1 : 0;
            green += deep.At(x, 240, 1) > 200 && deep.At(x, 240, 0) < 50 ? 1 : 0;
        }
        std::printf("water writing depth: %d of 110 as without, %d green pixels through it\n", same, green);
        Check("water writing depth is drawn as water that doesn't", same == 110);
        Check("and what's drawn after it behind it stays hidden", green == 0);
        renderer->DestroyTexture(stripes);
    }
    // As real water: seen through 40 units of it, what's behind loses red first and turns towards the water's blue, the game's clear water being grey.
    host.linear = true;
    std::array<double, 2> game = {};
    std::array<double, 2> real = {};
    for (const float clarity : {0.0f, 40.0f}) {
        host.water_clarity = clarity;
        auto renderer = noktus::CreateVulkanRenderer(host);
        renderer->SetCamera({kIdentity, kPerspective});
        const noktus::TextureId          stripes = renderer->CreateTexture({.name = "water stripes", .width = 2, .height = 1, .has_alpha = false});
        const std::array<std::uint8_t, 8> texels = {0, 0, 0, 255, 255, 255, 255, 255};
        renderer->UpdateTexture(stripes, 0, {0, 0, 2, 1}, texels);
        (clarity == 0.0f ? game : real) = Deep(*renderer, stripes);
        renderer->DestroyTexture(stripes);
    }
    std::printf("through 40 units of water: red %.1f blue %.1f as the game drew it, red %.1f blue %.1f as real water\n", game[0], game[1], real[0], real[1]);
    Check("seen through water, what's behind loses red first", real[0] < game[0] * 0.9);
    Check("and is bluer than it", real[1] / std::max(real[0], 1.0) > game[1] / std::max(game[0], 1.0) * 1.2);
    std::printf("%s\n", g_failures == 0 ? "all passed" : "FAILURES");
    return g_failures == 0 ? 0 : 1;
}
