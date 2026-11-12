#include <array>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "test_window.hpp"

// The game darkens the screen where shadow volumes marked it by one amount, after the world's fog. Noktus darkens by that times how clear of fog the
// surface is, so a shadow far into the fog fades with what it falls on.
namespace {

constexpr noktus::Mat4 kIdentity = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
// Eye to clip with w the eye's depth and depth one over it: near is more, as Noktus's depth goes. Column by column.
constexpr noktus::Mat4 kPerspective = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0};

int g_failures = 0;

// A wall at a depth, filling half the frame: the left half or the right.
std::array<noktus::Vertex3D, 4> Wall(float z, bool left) {
    const noktus::Color white = {1, 1, 1, 1};
    const float         a = left ? -z : 0.0f;
    const float         b = left ? 0.0f : z;
    return {noktus::Vertex3D{.position = {a, -z, z}, .color = white}, noktus::Vertex3D{.position = {b, -z, z}, .color = white},
            noktus::Vertex3D{.position = {b, z, z}, .color = white}, noktus::Vertex3D{.position = {a, z, z}, .color = white}};
}

noktus::Draw2D Cover(noktus::Color color) {
    static std::array<noktus::Vertex2D, 4> quad;
    quad = {noktus::Vertex2D{.x = 0, .y = 0, .color = color}, noktus::Vertex2D{.x = 640, .y = 0, .color = color},
            noktus::Vertex2D{.x = 640, .y = 480, .color = color}, noktus::Vertex2D{.x = 0, .y = 480, .color = color}};
    noktus::Draw2D draw;
    draw.layer = noktus::Layer2D::Window;
    draw.vertices = quad;
    draw.material.fogged = false;
    draw.material.lit = false;
    draw.material.depth_test = noktus::DepthTest::Always;
    draw.material.depth_write = false;
    return draw;
}

enum class Shade { None, Volume, Mesh };

std::array<int, 2> Frame(noktus::Renderer &renderer, Shade shade, float far_z = 50.0f) {
    constexpr std::array<std::uint32_t, 6> indices = {0, 1, 2, 0, 2, 3};
    noktus::MeshDraw                       wall;
    wall.transform = wall.local = wall.projection = kIdentity;
    wall.material.lit = false;
    wall.material.fogged = true;
    wall.material.fog_color = {0.5f, 0.5f, 0.5f, 1};
    wall.material.depth_test = noktus::DepthTest::NearerOrEqual;
    wall.vertex_colors = true;
    wall.index_count = 6;
    // Clear at 2, all fog by 50.
    wall.lighting.fog = {.color = {0.5f, 0.5f, 0.5f, 1}, .offset = -10.0f, .scale = 530.0f, .minimum = 0.0f, .maximum = 255.0f};
    renderer.BeginTick();
    renderer.SetPass(noktus::Pass::Ground);
    const auto near = Wall(2.0f, true);
    const auto far = Wall(far_z, false);
    renderer.Draw(near, indices, wall);
    renderer.Draw(far, indices, wall);
    if (shade == Shade::Mesh) {
        // A shade mesh over both walls, as the game's darkening decals: half dark, fogged as the walls are.
        noktus::MeshDraw dark = wall;
        dark.material.blend = noktus::Blend::Darken;
        dark.material.depth_write = false;
        dark.opacity = 0.5f;
        dark.vertex_colors = false;
        renderer.Draw(near, indices, dark);
        renderer.Draw(far, indices, dark);
    }
    if (shade == Shade::Volume) {
        renderer.SetPass(noktus::Pass::Shadows);
        noktus::Draw2D mark = Cover({1, 1, 1, 1});
        mark.material.shadow_volume = noktus::ShadowVolume::Enter;
        mark.material.writes_color = false;
        renderer.Draw(mark);
        noktus::Draw2D darken = Cover({0, 0, 0, 0.5f});
        darken.material.blend = noktus::Blend::Darken;
        darken.material.shadow_volume = noktus::ShadowVolume::InShadow;
        renderer.Draw(darken);
    }
    renderer.EndTick();
    std::uint32_t                   width = 0;
    std::uint32_t                   height = 0;
    const std::vector<std::uint8_t> pixels = noktus::ReadScreen(renderer, &width, &height);
    const auto at = [&](std::uint32_t x) { return static_cast<int>(pixels[(static_cast<std::size_t>(height / 2) * width + x) * 4]); };
    return {at(width / 4), at(width * 3 / 4)};
}

} // namespace

int main() {
    TestWindow         window;
    noktus::VulkanHost host = window.Host();
    host.clear_color = {0, 0, 0, 1};
    {
        auto renderer = noktus::CreateVulkanRenderer(host);
        renderer->SetCamera({kIdentity, kPerspective});
        const std::array<int, 2> plain = Frame(*renderer, Shade::None);
        const std::array<int, 2> shadowed = Frame(*renderer, Shade::Volume);
        std::printf("near wall %d, shadowed %d; far wall in fog %d, shadowed %d\n", plain[0], shadowed[0], plain[1], shadowed[1]);
        const bool near_darkened = std::abs(shadowed[0] - plain[0] / 2) <= 2;
        const bool far_kept = std::abs(shadowed[1] - plain[1]) <= 1;
        std::printf("%s a shadow near, clear of fog, darkens by its amount\n", near_darkened ? "ok    " : "FAILED");
        std::printf("%s a shadow deep in the fog fades with what it falls on\n", far_kept ? "ok    " : "FAILED");
        g_failures += (near_darkened ? 0 : 1) + (far_kept ? 0 : 1);
        const std::array<int, 2> shaded = Frame(*renderer, Shade::Mesh);
        std::printf("shade mesh: near %d, far %d\n", shaded[0], shaded[1]);
        const bool mesh_near = std::abs(shaded[0] - plain[0] / 2) <= 2;
        const bool mesh_far = std::abs(shaded[1] - plain[1]) <= 1;
        std::printf("%s a shade mesh near darkens by its amount\n", mesh_near ? "ok    " : "FAILED");
        std::printf("%s a shade mesh deep in the fog fades with what it falls on\n", mesh_far ? "ok    " : "FAILED");
        g_failures += (mesh_near ? 0 : 1) + (mesh_far ? 0 : 1);

        // Partway into the fog (w 4, about half clear), the darkening's fade, from the scene's depth, and the shade mesh's, from its vertices' fog, agree:
        // only if the depth gives the right distance back.
        const std::array<int, 2> half_volume = Frame(*renderer, Shade::Volume, 4.0f);
        const std::array<int, 2> half_mesh = Frame(*renderer, Shade::Mesh, 4.0f);
        const std::array<int, 2> half_plain = Frame(*renderer, Shade::None, 4.0f);
        std::printf("partway into the fog: plain %d, darkened by the volume %d, by a shade mesh %d\n", half_plain[1], half_volume[1], half_mesh[1]);
        const bool agree = std::abs(half_volume[1] - half_mesh[1]) <= 2 && half_volume[1] < half_plain[1] - 10 && half_volume[1] > half_plain[1] / 2 + 10;
        std::printf("%s partway into the fog, a shadow fades as far as a shade mesh does\n", agree ? "ok    " : "FAILED");
        g_failures += agree ? 0 : 1;
    }
    std::printf("%s\n", g_failures == 0 ? "all passed" : "FAILURES");
    return g_failures == 0 ? 0 : 1;
}
