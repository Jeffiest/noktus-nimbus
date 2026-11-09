#include <array>
#include <cstdlib>
#include <cstdio>
#include <vector>

#include "test_window.hpp"

// TAA folds jittered frames together along their motion: a still slanted edge settles into steps between its colours, flat areas keep theirs, the
// interface laid over it stays as drawn, and motion stays unjittered. Off, edges are as drawn.
namespace {

constexpr noktus::Mat4 kIdentity = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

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

// A white triangle whose edges slant, on black. Untextured, a colour is shown at its share of the brightest light can make.
constexpr float                         kWhite = 255.0f / 128.0f;
constexpr noktus::Color                 kLit = {kWhite, kWhite, kWhite, 1};
constexpr std::array<noktus::Vertex3D, 3> kTriangle = {noktus::Vertex3D{.position = {-0.6f, -0.5f, 0.5f}, .color = kLit},
                                                       noktus::Vertex3D{.position = {0.5f, -0.3f, 0.5f}, .color = kLit},
                                                       noktus::Vertex3D{.position = {0.1f, 0.6f, 0.5f}, .color = kLit}};
constexpr std::array<std::uint32_t, 3> kIndices = {0, 1, 2};

noktus::MeshDraw Solid() {
    noktus::MeshDraw draw;
    draw.transform = draw.local = draw.projection = kIdentity;
    draw.key = static_cast<noktus::ObjectKey>(3);
    draw.material.lit = false;
    draw.material.fogged = false;
    draw.material.depth_test = noktus::DepthTest::NearerOrEqual;
    draw.material.depth_write = true;
    draw.vertex_colors = true;
    draw.index_count = 3;
    return draw;
}

// The interface: a slanted white quad in the top left, drawn over the scene.
void Interface(noktus::Renderer &renderer) {
    const noktus::Color                   white = {1, 1, 1, 1};
    const std::array<noktus::Vertex2D, 4> corners = {noktus::Vertex2D{.x = 20, .y = 20, .color = white}, noktus::Vertex2D{.x = 120, .y = 30, .color = white},
                                                     noktus::Vertex2D{.x = 110, .y = 90, .color = white}, noktus::Vertex2D{.x = 30, .y = 100, .color = white}};
    noktus::Draw2D draw;
    draw.vertices = corners;
    draw.layer = noktus::Layer2D::Ui;
    draw.material.lit = false;
    draw.material.fogged = false;
    renderer.Draw(draw);
}

void Frame(noktus::Renderer &renderer, bool interface = false) {
    renderer.BeginTick();
    renderer.Draw(kTriangle, kIndices, Solid());
    if (interface) {
        Interface(renderer);
    }
    renderer.EndTick();
}

struct Picture {
    std::vector<std::uint8_t> pixels;
    std::uint32_t             width = 0;
    std::uint32_t             height = 0;

    int Red(std::uint32_t x, std::uint32_t y) const { return pixels[(static_cast<std::size_t>(y) * width + x) * 4]; }

    // Pixels between black and white, within a rectangle: the steps an anti-aliased edge has.
    int Between(std::uint32_t left, std::uint32_t top, std::uint32_t right, std::uint32_t bottom) const {
        int count = 0;
        for (std::uint32_t y = top; y < bottom; y++) {
            for (std::uint32_t x = left; x < right; x++) {
                const int red = Red(x, y);
                count += red > 16 && red < 240 ? 1 : 0;
            }
        }
        return count;
    }
};

Picture Read(noktus::Renderer &renderer) {
    Picture picture;
    picture.pixels = noktus::ReadScreen(renderer, &picture.width, &picture.height);
    return picture;
}

} // namespace

int main() {
    TestWindow         window;
    noktus::VulkanHost host = window.Host();
    host.clear_color = {0, 0, 0, 1};
    host.taa_ready = true;
    {
        auto renderer = noktus::CreateVulkanRenderer(host);
        renderer->SetCamera({kIdentity, kIdentity});
        for (int i = 0; i < 4; i++) {
            Frame(*renderer, true);
        }
        Picture off = Read(*renderer);
        std::printf("       off: %d pixels between, of the scene; inside %d\n", off.Between(0, 120, 640, 480), off.Red(320, 300));
        Check("off, a slanted edge is as drawn: no steps", off.width == 640 && off.Between(0, 0, 640, 480) == 0);
        Check("and nothing writes motion", noktus::ReadMotion(*renderer).motion.empty());

        noktus::SetAntiAliasing(*renderer, noktus::AntiAliasing::Taa);
        Frame(*renderer, true);
        const Picture first = Read(*renderer);
        std::printf("       TAA's first frame: %d pixels between; inside %d %d %d\n", first.Between(0, 120, 640, 480), first.Red(320, 300), first.pixels[(300*640+320)*4+1], first.pixels[(300*640+320)*4+3]);
        Check("TAA's first frame follows nothing, so its edges are as drawn", first.Between(0, 120, 640, 480) == 0);
        for (int i = 0; i < 24; i++) {
            Frame(*renderer, true);
        }
        const Picture settled = Read(*renderer);
        const int     steps = settled.Between(0, 120, 640, 480);
        std::printf("       settled: %d pixels between; inside %d, outside %d\n", steps, settled.Red(320, 300), settled.Red(600, 450));
        // The triangle's edges are some 900 pixels long.
        Check("settled, a still edge has steps between its colours", steps > 500);
        Check("and flat areas keep their colour", settled.Red(320, 300) == 255 && settled.Red(600, 450) == 0);
        Check("the interface laid over it is as drawn", settled.Between(0, 0, 160, 120) == 0 && settled.Red(70, 60) == 255);
        const noktus::MotionPicture still = noktus::ReadMotion(*renderer);
        bool                        unjittered = still.continues;
        for (const float moved : still.motion) {
            unjittered = unjittered && moved == 0.0f;
        }
        Check("motion stays unjittered: still, nothing moved", unjittered);

        // The camera moves a hundredth of the picture each tick: the edge follows its motion, and stays smooth.
        for (int i = 1; i <= 4; i++) {
            renderer->SetCamera({At(0.02f * static_cast<float>(i)), kIdentity});
            Frame(*renderer);
        }
        const Picture moving = Read(*renderer);
        std::printf("       moving: %d pixels between; inside %d, outside %d\n", moving.Between(0, 0, 640, 480), moving.Red(320, 300), moving.Red(600, 450));
        Check("moving, the edge stays smooth", moving.Between(0, 0, 640, 480) > 300);

        renderer->BeginTick();
        renderer->CutMotion();
        renderer->Draw(kTriangle, kIndices, Solid());
        renderer->EndTick();
        Check("after a cut, the history is dropped", Read(*renderer).Between(0, 0, 640, 480) == 0);

        // SMAA: one frame is enough, with nothing jittered and no history.
        noktus::SetAntiAliasing(*renderer, noktus::AntiAliasing::Smaa);
        renderer->SetCamera({kIdentity, kIdentity});
        Frame(*renderer, true);
        const Picture smaa = Read(*renderer);
        const int     smaa_steps = smaa.Between(0, 120, 640, 480);
        std::printf("       SMAA: %d pixels between; inside %d, outside %d\n", smaa_steps, smaa.Red(320, 300), smaa.Red(600, 450));
        Check("SMAA smooths a slanted edge in its first frame", smaa_steps > 300);
        Check("and flat areas keep their colour", smaa.Red(320, 300) == 255 && smaa.Red(600, 450) == 0);
        Check("the interface laid over it is as drawn", smaa.Between(0, 0, 160, 120) == 0 && smaa.Red(70, 60) == 255);
        Frame(*renderer, true);
        Check("and SMAA doesn't jitter: the next frame is the same", Read(*renderer).pixels == smaa.pixels);

        // SMAA T2x: two jitters, each frame blended with the one before, so a still picture holds steady from frame to frame.
        noktus::SetAntiAliasing(*renderer, noktus::AntiAliasing::SmaaT2x);
        Frame(*renderer, true);
        Check("T2x's first frame is SMAA's alone, with nothing before it", Read(*renderer).Between(0, 120, 640, 480) > 300);
        for (int i = 0; i < 4; i++) {
            Frame(*renderer, true);
        }
        const Picture t2x = Read(*renderer);
        Frame(*renderer, true);
        const Picture t2x_next = Read(*renderer);
        int unsteady = 0; // pixels changing by more than 8 levels
        for (std::size_t i = 0; i < t2x.pixels.size(); i += 4) {
            unsteady += std::abs(static_cast<int>(t2x.pixels[i]) - static_cast<int>(t2x_next.pixels[i])) > 8 ? 1 : 0;
        }
        std::printf("       T2x: %d pixels between; inside %d, outside %d; %d unsteady\n", t2x.Between(0, 120, 640, 480), t2x.Red(320, 300), t2x.Red(600, 450),
                    unsteady);
        Check("T2x smooths a slanted edge", t2x.Between(0, 120, 640, 480) > 300);
        Check("and flat areas keep their colour", t2x.Red(320, 300) == 255 && t2x.Red(600, 450) == 0);
        Check("the interface laid over it is as drawn", t2x.Between(0, 0, 160, 120) == 0 && t2x.Red(70, 60) == 255);
        // Two jitters can't agree at a sharp tip, where one covers a sliver the other's neighbourhood doesn't hold: the triangle's has two such pixels.
        Check("and a still picture holds steady from frame to frame, but at a sharp tip", unsteady <= 4);
        Check("motion stays unjittered", [&] {
            const noktus::MotionPicture moved = noktus::ReadMotion(*renderer);
            bool                        still = !moved.motion.empty();
            for (const float m : moved.motion) {
                still = still && m == 0.0f;
            }
            return still;
        }());

        noktus::SetAntiAliasing(*renderer, noktus::AntiAliasing::Off);
        Frame(*renderer);
        Check("turned off, edges are as drawn again", Read(*renderer).Between(0, 0, 640, 480) == 0);
        Check("and nothing writes motion", noktus::ReadMotion(*renderer).motion.empty());
    }
    std::printf("anti-aliasing: %s\n", g_failures == 0 ? "passed" : "FAILED");
    return g_failures == 0 ? 0 : 1;
}
