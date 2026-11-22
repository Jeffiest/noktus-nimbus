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

// A grey wall, and real water in front of it with a pattern of its own (MeshDraw::water_pattern) or none: red and black stripes, repeated 16 times
// across the water. The spread of the water's red along its middle, most less least.
int PatternedSpread(noktus::Renderer &renderer, noktus::TextureId pattern) {
    renderer.BeginTick();
    renderer.SetPass(noktus::Pass::Ground);
    noktus::MeshDraw wall = Plain(noktus::TextureId::None);
    wall.material.depth_write = true;
    const auto far = Rect(50.0f, -1.0f, 1.0f, {0.5f, 0.5f, 0.5f, 1});
    renderer.Draw(far, kQuad, wall);
    renderer.SetPass(noktus::Pass::Water);
    noktus::MeshDraw surface = Plain(noktus::TextureId::None);
    surface.material.depth_write = false;
    surface.material.wrap_u = surface.material.wrap_v = noktus::Wrap::Repeat;
    surface.refracts = true;
    surface.water_pattern = pattern;
    surface.uv_source = pattern == noktus::TextureId::None ? noktus::UvSource::Screen : noktus::UvSource::Mesh;
    const auto plane = pattern == noktus::TextureId::None ? Rect(10.0f, -0.6f, 0.6f, {1, 1, 1, 1}, 0.0f, 0.0f) : Rect(10.0f, -0.6f, 0.6f, {1, 1, 1, 1}, 16.0f);
    renderer.Draw(plane, kQuad, surface);
    renderer.EndTick();
    std::uint32_t                   width = 0;
    std::uint32_t                   height = 0;
    const std::vector<std::uint8_t> pixels = noktus::ReadScreen(renderer, &width, &height);
    int least = 255;
    int most = 0;
    for (std::uint32_t x = 200; x < 440; x++) {
        const int red = pixels[(static_cast<std::size_t>(240) * width + x) * 4];
        least = std::min(least, red);
        most = std::max(most, red);
    }
    return most - least;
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

// A lake seen at a slant: water level across the bottom half, a black floor under it, and a red post standing on the water drawn after it, as
// characters are drawn after the towns' water. How red the water is where it should show the post's reflection.
double Redness(noktus::Renderer &renderer);

double MirroredRed(noktus::Renderer &renderer, bool red_sky = false, noktus::Pass post_pass = noktus::Pass::Characters, float post_top = -3.0f,
                   noktus::Cull post_cull = noktus::Cull::None) {
    const noktus::Color black = {0, 0, 0, 1};
    const noktus::Color red = {1, 0, 0, 1};
    const noktus::Color white = {1, 1, 1, 1};
    const auto level = [](float y, noktus::Color color) {
        return std::array<noktus::Vertex3D, 4>{noktus::Vertex3D{.position = {-20.0f, y, 2.0f}, .color = color}, noktus::Vertex3D{.position = {20.0f, y, 2.0f}, .color = color},
                                               noktus::Vertex3D{.position = {20.0f, y, 50.0f}, .color = color}, noktus::Vertex3D{.position = {-20.0f, y, 50.0f}, .color = color}};
    };
    renderer.BeginTick();
    noktus::MeshDraw solid = Plain(noktus::TextureId::None);
    solid.material.depth_write = true;
    if (red_sky) {
        // A red sky across the top of the frame, far off.
        renderer.SetPass(noktus::Pass::Sky);
        const std::array<noktus::Vertex3D, 4> sky = {noktus::Vertex3D{.position = {-60.0f, -60.0f, 60.0f}, .color = red}, noktus::Vertex3D{.position = {60.0f, -60.0f, 60.0f}, .color = red},
                                                     noktus::Vertex3D{.position = {60.0f, -30.0f, 60.0f}, .color = red}, noktus::Vertex3D{.position = {-60.0f, -30.0f, 60.0f}, .color = red}};
        renderer.Draw(sky, kQuad, solid);
    }
    renderer.SetPass(noktus::Pass::Ground);
    renderer.Draw(level(3.0f, black), kQuad, solid);
    renderer.SetPass(noktus::Pass::Water);
    noktus::MeshDraw surface = Plain(noktus::TextureId::None);
    surface.material.blend = noktus::Blend::Alpha;
    surface.material.depth_write = false;
    surface.uv_source = noktus::UvSource::Screen;
    surface.refracts = true;
    surface.material.fog_color = black; // no fog's colour to set a least sky, which would outweigh the test's
    std::array<noktus::Vertex3D, 4> water = level(1.0f, white);
    for (noktus::Vertex3D &vertex : water) {
        vertex.u = vertex.v = 0.0f; // no ripple
    }
    renderer.Draw(water, kQuad, surface);
    renderer.SetPass(post_pass);
    if (red_sky) {
        renderer.EndTick();
        return Redness(renderer);
    }
    const std::array<noktus::Vertex3D, 4> post = {noktus::Vertex3D{.position = {-3.0f, post_top, 10.0f}, .color = red}, noktus::Vertex3D{.position = {3.0f, post_top, 10.0f}, .color = red},
                                                  noktus::Vertex3D{.position = {3.0f, 1.0f, 10.0f}, .color = red}, noktus::Vertex3D{.position = {-3.0f, 1.0f, 10.0f}, .color = red}};
    noktus::MeshDraw standing = solid;
    standing.material.cull = post_cull;
    // Culled on one side, wound to face the camera.
    const std::array<noktus::Vertex3D, 4> facing = {post[0], post[3], post[2], post[1]};
    renderer.Draw(post_cull == noktus::Cull::None ? post : facing, kQuad, standing);
    renderer.EndTick();
    return Redness(renderer);
}

// How much redder than green the water is where the post's reflection falls: half way down the lower half's ndc, about the middle.
double Redness(noktus::Renderer &renderer) {
    std::uint32_t                   width = 0;
    std::uint32_t                   height = 0;
    const std::vector<std::uint8_t> pixels = noktus::ReadScreen(renderer, &width, &height);
    double sum = 0.0;
    int    count = 0;
    for (std::uint32_t y = 306; y < 318; y++) {
        for (std::uint32_t x = 300; x < 340; x++) {
            const std::size_t at = (static_cast<std::size_t>(y) * width + x) * 4;
            sum += static_cast<double>(pixels[at]) - static_cast<double>(pixels[at + 1]); // red over green: the post's, not grey
            count++;
        }
    }
    return sum / count;
}

// The red of rows 200 to 279 across the middle of Deep's picture, drawn as many ticks after the last as asked, so the water's waves have moved on.
std::vector<std::uint8_t> DeepRow(noktus::Renderer &renderer, noktus::TextureId stripes, int ticks) {
    for (int i = 1; i < ticks; i++) {
        renderer.BeginTick();
        renderer.EndTick();
    }
    Deep(renderer, stripes);
    std::uint32_t                   width = 0;
    std::uint32_t                   height = 0;
    const std::vector<std::uint8_t> pixels = noktus::ReadScreen(renderer, &width, &height);
    std::vector<std::uint8_t>       rows;
    for (std::uint32_t y = 200; y < 280; y++) {
        for (std::uint32_t x = 250; x < 390; x++) {
            rows.push_back(pixels[(static_cast<std::size_t>(y) * width + x) * 4]);
        }
    }
    return rows;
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
    // Switched to real water while running, it's as it would have been from the start.
    {
        host.water_clarity = 0.0f;
        auto renderer = noktus::CreateVulkanRenderer(host);
        renderer->SetCamera({kIdentity, kPerspective});
        const noktus::TextureId          stripes = renderer->CreateTexture({.name = "water stripes", .width = 2, .height = 1, .has_alpha = false});
        const std::array<std::uint8_t, 8> texels = {0, 0, 0, 255, 255, 255, 255, 255};
        renderer->UpdateTexture(stripes, 0, {0, 0, 2, 1}, texels);
        Deep(*renderer, stripes);
        noktus::SetWaterClarity(*renderer, 40.0f);
        const std::array<double, 2> switched = Deep(*renderer, stripes);
        renderer->DestroyTexture(stripes);
        std::printf("real water switched on while running: red %.1f blue %.1f\n", switched[0], switched[1]);
        Check("real water switched on while running is as from the start", std::abs(switched[0] - real[0]) <= 1.0 && std::abs(switched[1] - real[1]) <= 1.0);
    }
    // Real water has waves, which move with the ticks: what's seen through it, the stripes' edge, sways from one tick to another. The game's water
    // over the same edge holds still.
    std::array<int, 2> swayed = {};
    host.world_units_per_metre = 10.0f; // as Chronicle's world: the test's water a metre away, not ten
    for (const float clarity : {0.0f, 60.0f}) {
        host.water_clarity = clarity;
        auto renderer = noktus::CreateVulkanRenderer(host);
        renderer->SetCamera({kIdentity, kPerspective});
        const noktus::TextureId          stripes = renderer->CreateTexture({.name = "water stripes", .width = 2, .height = 1, .has_alpha = false});
        const std::array<std::uint8_t, 8> texels = {0, 0, 0, 255, 255, 255, 255, 255};
        renderer->UpdateTexture(stripes, 0, {0, 0, 2, 1}, texels);
        const std::vector<std::uint8_t> first = DeepRow(*renderer, stripes, 1);
        const std::vector<std::uint8_t> later = DeepRow(*renderer, stripes, 20);
        for (std::size_t i = 0; i < first.size() && i < later.size(); i++) {
            swayed[clarity == 0.0f ? 0 : 1] += std::abs(first[i] - later[i]) > 2 ? 1 : 0;
        }
        renderer->DestroyTexture(stripes);
    }
    // Planar reflections show what the screen can't: the post, drawn after the water, as the towns' characters are.
    std::array<double, 2> mirrored = {};
    host.water_clarity = 60.0f;
    for (const bool planar : {false, true}) {
        host.planar_reflections = planar;
        auto renderer = noktus::CreateVulkanRenderer(host);
        renderer->SetCamera({kIdentity, kPerspective});
        mirrored[planar ? 1 : 0] = MirroredRed(*renderer);
    }
    std::printf("the post's red in the water: %.1f screen-space, %.1f planar\n", mirrored[0], mirrored[1]);
    Check("planar reflections show what's drawn after the water", mirrored[1] > mirrored[0] + 10.0);
    // A screen-space reflection that finds nothing reads the generic environment, made from the sky the frame drew: red here, above.
    host.planar_reflections = false;
    {
        auto renderer = noktus::CreateVulkanRenderer(host);
        renderer->SetCamera({kIdentity, kPerspective});
        const double red = MirroredRed(*renderer, true);
        std::printf("a red sky in the water, where screen-space reflections find nothing: %.1f\n", red);
        Check("missed reflections show the generic environment, made from the frame's sky", red > 5.0);
    }
    // Without planar reflections, the area's own environment: a tall post drawn after the water, which the screen-space march can't see, shows in
    // the water once the probe has drawn the face it stands in (one face a frame, six frames).
    {
        auto renderer = noktus::CreateVulkanRenderer(host);
        renderer->SetCamera({kIdentity, kPerspective});
        // Culled on its back, as the game culls some meshes: a cube map's faces turn the camera's hand round, so the probe must turn its culling too.
        const double first = MirroredRed(*renderer, false, noktus::Pass::Ground, -8.0f, noktus::Cull::Back);
        double       later = first;
        for (int i = 0; i < 7; i++) {
            later = MirroredRed(*renderer, false, noktus::Pass::Ground, -8.0f, noktus::Cull::Back);
        }
        std::uint32_t                   width = 0;
        std::uint32_t                   height = 0;
        const std::vector<std::uint8_t> pixels = noktus::ReadScreen(*renderer, &width, &height);
        const std::size_t               middle = (static_cast<std::size_t>(200) * width + 320) * 4; // the post itself, on the screen
        Check("the post, culled on its back, faces the camera", pixels[middle] > 100 && pixels[middle + 1] < 30);
        std::printf("a post drawn after the water, in screen-space reflections: %.1f at first, %.1f once the probe has drawn round\n", first, later);
        Check("the area's probe shows what the screen-space march can't", later > first + 5.0);
    }
    // Real water with a pattern of its own carries it: a river's flowing texture.
    {
        host.water_clarity = 60.0f;
        auto renderer = noktus::CreateVulkanRenderer(host);
        renderer->SetCamera({kIdentity, kPerspective});
        const noktus::TextureId          pattern = renderer->CreateTexture({.name = "water pattern", .width = 2, .height = 1, .has_alpha = false});
        const std::array<std::uint8_t, 8> texels = {255, 0, 0, 255, 0, 0, 0, 255};
        renderer->UpdateTexture(pattern, 0, {0, 0, 2, 1}, texels);
        const int plain = PatternedSpread(*renderer, noktus::TextureId::None);
        const int patterned = PatternedSpread(*renderer, pattern);
        std::printf("the water's red along its middle spreads %d without a pattern, %d with one\n", plain, patterned);
        Check("real water carries its own pattern", patterned > plain + 20);
    }
    std::printf("over 140 by 80 pixels, 20 ticks apart: %d changed as the game drew the water, %d as real water\n", swayed[0], swayed[1]);
    Check("the game's water holds still", swayed[0] == 0);
    Check("real water's waves move what's seen through it", swayed[1] > 0);
    std::printf("%s\n", g_failures == 0 ? "all passed" : "FAILURES");
    return g_failures == 0 ? 0 : 1;
}
