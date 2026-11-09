#include <array>
#include <cmath>
#include <cstdio>
#include <optional>
#include <vector>

#include "test_window.hpp"

// With motion asked for, each frame says where each pixel was in the frame before: read back, it's the move the test made, as FSR and DLSS take it
// (the earlier place less the current one, in fractions of the picture).
namespace {

constexpr noktus::Mat4 kIdentity = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

int g_failures = 0;

void Check(const char *what, bool passed) {
    std::printf("%s %s\n", passed ? "ok    " : "FAILED", what);
    g_failures += passed ? 0 : 1;
}

bool Near(float a, float b) { return std::fabs(a - b) < 2e-3f; }

noktus::Mat4 At(float x, float y = 0.0f) {
    noktus::Mat4 m = kIdentity;
    m[12] = x;
    m[13] = y;
    return m;
}

std::array<noktus::Vertex3D, 4> Quad(float half, float z, float alpha = 1.0f) {
    const noktus::Color colour = {1, 1, 1, alpha};
    return {noktus::Vertex3D{.position = {-half, -half, z}, .color = colour}, noktus::Vertex3D{.position = {half, -half, z}, .color = colour},
            noktus::Vertex3D{.position = {half, half, z}, .color = colour}, noktus::Vertex3D{.position = {-half, half, z}, .color = colour}};
}

constexpr std::array<std::uint32_t, 6> kIndices = {0, 1, 2, 0, 2, 3};

noktus::MeshDraw Solid(noktus::MeshId mesh) {
    noktus::MeshDraw draw;
    draw.mesh = mesh;
    draw.transform = draw.local = draw.projection = kIdentity;
    draw.material.lit = false;
    draw.material.fogged = false;
    draw.material.depth_test = noktus::DepthTest::NearerOrEqual;
    draw.material.depth_write = true;
    draw.vertex_colors = true;
    draw.index_count = 6;
    return draw;
}

struct Pixel {
    float x = 0.0f;
    float y = 0.0f;
    float reactive = 0.0f;
};

Pixel At(const noktus::MotionPicture &picture, std::uint32_t x, std::uint32_t y) {
    const std::size_t at = static_cast<std::size_t>(y) * picture.width + x;
    return {picture.motion[at * 2], picture.motion[at * 2 + 1], picture.reactive[at]};
}

} // namespace

int main() {
    TestWindow         window;
    noktus::VulkanHost host = window.Host();
    host.clear_color = {0, 0, 0, 1};
    host.motion = true;
    {
        auto                 renderer = noktus::CreateVulkanRenderer(host);
        const auto           quad = Quad(0.5f, 0.5f);
        const noktus::MeshId mesh = renderer->CreateMesh(quad, kIndices);

        // A still quad under a camera moving a fifth of the screen's width (0.2 in clip space, which spans 2): it was a tenth of the picture left.
        noktus::MeshDraw still = Solid(mesh);
        renderer->SetCamera({kIdentity, kIdentity});
        renderer->BeginTick();
        renderer->Draw(still);
        renderer->EndTick();
        noktus::MotionPicture picture = noktus::ReadMotion(*renderer);
        Check("the first frame follows nothing", picture.width == 640 && !picture.continues);
        renderer->SetCamera({At(0.2f), kIdentity});
        renderer->BeginTick();
        renderer->Draw(still);
        renderer->EndTick();
        picture = noktus::ReadMotion(*renderer);
        Pixel centre = At(picture, 320, 240);
        std::printf("       camera moved: %.4f %.4f, reactive %.2f\n", centre.x, centre.y, centre.reactive);
        Check("the next follows the one before", picture.continues);
        Check("under a moving camera a still object was where the camera left it", Near(centre.x, -0.1f) && Near(centre.y, 0.0f) && centre.reactive == 0.0f);
        Check("and where nothing's drawn nothing moved", At(picture, 10, 10).x == 0.0f);

        // An object that moves on its own, the camera still: half a tenth to the right and down, so it was that much up and left.
        noktus::MeshDraw moving = Solid(mesh);
        moving.key = static_cast<noktus::ObjectKey>(7);
        renderer->BeginTick();
        renderer->Draw(moving);
        renderer->EndTick();
        moving.transform = At(0.1f, 0.1f);
        renderer->BeginTick();
        renderer->Draw(moving);
        renderer->EndTick();
        picture = noktus::ReadMotion(*renderer);
        centre = At(picture, 330, 250);
        std::printf("       object moved: %.4f %.4f\n", centre.x, centre.y);
        Check("an object's own move is told", Near(centre.x, -0.05f) && Near(centre.y, -0.05f));

        // Between ticks: drawn halfway, it was at the tick's end in the frame before, so a half of the move ahead of where it is.
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        noktus::ReadMoment(*renderer, 0.5f, &width, &height);
        picture = noktus::ReadMotion(*renderer);
        centre = At(picture, 330, 250);
        std::printf("       halfway after the end: %.4f %.4f\n", centre.x, centre.y);
        Check("a frame between ticks follows the frame before it", picture.continues && Near(centre.x, 0.025f) && Near(centre.y, 0.025f));

        // Vertices that move: an immediate mesh whose points are the same from tick to tick, moved a tenth of clip space right.
        noktus::MeshDraw points = Solid(noktus::MeshId::None);
        points.key = static_cast<noktus::ObjectKey>(9);
        points.vertices_move = true;
        renderer->BeginTick();
        renderer->Draw(Quad(0.5f, 0.5f), kIndices, points);
        renderer->EndTick();
        std::array<noktus::Vertex3D, 4> right = Quad(0.5f, 0.5f);
        for (noktus::Vertex3D &vertex : right) {
            vertex.position.x += 0.1f;
        }
        renderer->BeginTick();
        renderer->Draw(right, kIndices, points);
        renderer->EndTick();
        picture = noktus::ReadMotion(*renderer);
        centre = At(picture, 330, 240);
        std::printf("       vertices moved: %.4f %.4f\n", centre.x, centre.y);
        Check("vertices that move say where they were", Near(centre.x, -0.05f) && Near(centre.y, 0.0f));

        // A see-through surface over the solid one leaves its motion, and says how little the history counts there. It writes depth: one that doesn't
        // is a decal, lying on what's under it, whose history is good.
        noktus::MeshDraw glass = Solid(renderer->CreateMesh(Quad(0.25f, 0.75f, 0.5f), kIndices));
        glass.material.blend = noktus::Blend::Alpha;
        renderer->SetCamera({kIdentity, kIdentity});
        renderer->BeginTick();
        renderer->Draw(still);
        renderer->EndTick();
        renderer->SetCamera({At(0.2f), kIdentity});
        renderer->BeginTick();
        renderer->Draw(still);
        renderer->Draw(glass);
        renderer->EndTick();
        picture = noktus::ReadMotion(*renderer);
        centre = At(picture, 384, 240);
        std::printf("       under glass: %.4f %.4f, reactive %.2f\n", centre.x, centre.y, centre.reactive);
        Check("what's seen through keeps its motion", Near(centre.x, -0.1f));
        Check("and its history counts less", centre.reactive > 0.4f && centre.reactive < 1.0f);
        Check("beside the glass it counts in full", At(picture, 300, 160).reactive == 0.0f);

        // What adds counts by its colour: added black changes nothing, so the history there counts in full.
        noktus::MeshDraw dark = Solid(renderer->CreateMesh(Quad(0.25f, 0.75f), kIndices));
        dark.material.blend = noktus::Blend::Additive;
        dark.vertex_colors = true;
        dark.material.tint = {0, 0, 0, 1};
        noktus::MeshDraw bright = Solid(renderer->CreateMesh(Quad(0.125f, 0.8f), kIndices));
        bright.material.blend = noktus::Blend::Additive;
        renderer->SetCamera({kIdentity, kIdentity});
        renderer->BeginTick();
        renderer->Draw(still);
        renderer->Draw(dark);
        renderer->Draw(bright);
        renderer->EndTick();
        picture = noktus::ReadMotion(*renderer);
        std::printf("       added: black %.2f, white %.2f\n", At(picture, 370, 240).reactive, At(picture, 320, 240).reactive);

        Check("added black leaves the history counting", At(picture, 370, 240).reactive == 0.0f);
        Check("added light doesn't", At(picture, 320, 240).reactive > 0.4f);

        // A clear of the screen partway takes what was there, and its motion.
        renderer->SetCamera({kIdentity, kIdentity});
        renderer->BeginTick();
        renderer->Draw(still);
        renderer->EndTick();
        renderer->SetCamera({At(0.2f), kIdentity});
        renderer->BeginTick();
        renderer->Draw(still);
        renderer->Clear({0, 0, 0, 1}, true, 0.0f, true, std::nullopt);
        renderer->EndTick();
        picture = noktus::ReadMotion(*renderer);
        Check("a clear takes the motion of what it cleared", At(picture, 320, 240).x == 0.0f && At(picture, 320, 240).reactive == 0.0f);

        // A cut: its tick's first frame follows nothing, and the frames between its ticks follow each other again.
        renderer->BeginTick();
        renderer->CutMotion();
        renderer->Draw(moving);
        renderer->EndTick();
        picture = noktus::ReadMotion(*renderer);
        Check("after a cut, the first frame follows nothing", !picture.continues);
        noktus::ReadMoment(*renderer, 0.5f, &width, &height);
        Check("the next frame of the same tick follows it", noktus::ReadMotion(*renderer).continues);
    }
    std::printf("motion vectors: %s\n", g_failures == 0 ? "passed" : "FAILED");
    return g_failures == 0 ? 0 : 1;
}
