#include <array>
#include <cstdio>
#include <string_view>
#include <vector>

#include "test_window.hpp"

// A mesh updated during a tick: what's already drawn keeps the old shape, as a character's poses rely on.
namespace {

constexpr noktus::Mat4 kIdentity = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

std::array<noktus::Vertex3D, 4> Quad(float left, float right) {
    const noktus::Color white = {1, 1, 1, 1};
    return {noktus::Vertex3D{.position = {left, -1, 0.5f}, .color = white}, noktus::Vertex3D{.position = {right, -1, 0.5f}, .color = white},
            noktus::Vertex3D{.position = {right, 1, 0.5f}, .color = white}, noktus::Vertex3D{.position = {left, 1, 0.5f}, .color = white}};
}

char Colour(const std::vector<std::uint8_t> &pixels, std::uint32_t width, std::uint32_t x) {
    const std::uint8_t *pixel = pixels.data() + (static_cast<std::size_t>(240) * width + x) * 4;
    return pixel[0] > 64 ? 'W' : '.'; // untextured, a mesh's white is half of full brightness
}

} // namespace

int main() {
    TestWindow         window;
    noktus::VulkanHost host = window.Host();
    host.clear_color = {0, 0, 0, 1};
    bool passed = false;
    {
        auto                                renderer = noktus::CreateVulkanRenderer(host);
        const auto                          left = Quad(-1, 0);
        const auto                          right = Quad(0, 1);
        constexpr std::array<std::uint32_t, 6> indices = {0, 1, 2, 0, 2, 3};
        const noktus::MeshId                mesh = renderer->CreateMesh(left, indices);
        renderer->SetCamera({kIdentity, kIdentity});

        noktus::MeshDraw draw;
        draw.mesh = mesh;
        draw.transform = draw.local = draw.projection = kIdentity;
        draw.material.lit = false;
        draw.material.fogged = false;
        draw.material.depth_test = noktus::DepthTest::Always;
        draw.material.depth_write = false;
        draw.vertex_colors = true;
        draw.index_count = 6;

        renderer->BeginTick();
        renderer->Draw(draw);
        renderer->UpdateMesh(mesh, 0, right);
        renderer->Draw(draw);
        renderer->EndTick();

        std::uint32_t                   width = 0;
        std::uint32_t                   height = 0;
        std::vector<std::uint8_t>       pixels = noktus::ReadScreen(*renderer, &width, &height);
        const char                      before = Colour(pixels, width, 160);
        const char                      after = Colour(pixels, width, 480);
        std::printf("before the update %c, after it %c\n", before, after);

        // Between ticks an update lands too, and one running past the mesh's end is refused.
        renderer->UpdateMesh(mesh, 0, left);
        renderer->UpdateMesh(mesh, 1, right);
        renderer->BeginTick();
        renderer->Draw(draw);
        renderer->EndTick();
        pixels = noktus::ReadScreen(*renderer, &width, &height);
        const char moved = Colour(pixels, width, 160);
        const char left_behind = Colour(pixels, width, 480);
        std::printf("between ticks: left %c, right %c\n", moved, left_behind);

        // Each update keeps its own data, among whatever else the tick is placing: an immediate mesh and another update.
        const auto first = Quad(-1, -0.5f);
        const auto second = Quad(-0.5f, 0);
        const auto third = Quad(0, 0.5f);
        const auto fourth = Quad(0.5f, 1);
        renderer->UpdateMesh(mesh, 0, first);
        renderer->BeginTick();
        renderer->Draw(fourth, indices, draw);
        renderer->Draw(draw);
        renderer->UpdateMesh(mesh, 0, second);
        renderer->Draw(draw);
        renderer->UpdateMesh(mesh, 0, third);
        renderer->Draw(draw);
        renderer->EndTick();
        pixels = noktus::ReadScreen(*renderer, &width, &height);
        const std::array<char, 5> columns = {Colour(pixels, width, 80), Colour(pixels, width, 240), Colour(pixels, width, 400), Colour(pixels, width, 560), 0};
        std::printf("several in a tick: %s\n", columns.data());
        passed = before == 'W' && after == 'W' && moved == 'W' && left_behind == '.' && std::string_view(columns.data()) == "WWWW";
    }
    std::puts(passed ? "meshes: passed" : "meshes: FAILED");
    return passed ? 0 : 1;
}
