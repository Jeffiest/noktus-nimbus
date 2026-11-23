#include <array>
#include <memory>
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

// The interface: a slanted white quad in the top left, drawn over the scene. Layered, a half-clear one beside it too, that tests no depth and
// blends as the interface's own target holds (into which it's drawn, laid over the scene after: Tick::FlatRecord::interface_target).
void Interface(noktus::Renderer &renderer, bool layered = false) {
    if (layered) {
        const noktus::Color                   half = {1, 1, 1, 0.5f};
        const std::array<noktus::Vertex2D, 4> beside = {noktus::Vertex2D{.x = 140, .y = 20, .color = half}, noktus::Vertex2D{.x = 240, .y = 30, .color = half},
                                                        noktus::Vertex2D{.x = 230, .y = 90, .color = half}, noktus::Vertex2D{.x = 150, .y = 100, .color = half}};
        noktus::Draw2D over;
        over.vertices = beside;
        over.layer = noktus::Layer2D::Ui;
        over.material.lit = false;
        over.material.fogged = false;
        over.material.blend = noktus::Blend::Alpha;
        over.material.depth_test = noktus::DepthTest::Always;
        over.material.depth_write = false;
        renderer.Draw(over);
        return;
    }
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

void Frame(noktus::Renderer &renderer, bool interface = false, bool layered = false) {
    renderer.BeginTick();
    renderer.Draw(kTriangle, kIndices, Solid());
    if (interface) {
        Interface(renderer, layered);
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
        // Rebuilt at each pixel's middle from the jittered samples around it, an edge is soft by a pixel or two even with no history.
        std::printf("       TAA's first frame: %d pixels between\n", Read(*renderer).Between(0, 120, 640, 480));
        for (int i = 0; i < 24; i++) {
            Frame(*renderer, true);
        }
        const Picture settled = Read(*renderer);
        const int     steps = settled.Between(0, 120, 640, 480);
        std::printf("       settled: %d pixels between; inside %d, outside %d\n", steps, settled.Red(320, 300), settled.Red(600, 450));
        // The triangle's edges are some 900 pixels long.
        Check("settled, a still edge has steps between its colours", steps > 500);
        Check("and flat areas keep their colour", settled.Red(320, 300) == 255 && settled.Red(600, 450) == 0);
        {
            // Settled, it holds steady: each frame is rebuilt at the pixels' middles, so fine detail doesn't shake with the jitter.
            Frame(*renderer, true);
            const Picture next = Read(*renderer);
            int           shaking = 0;
            for (std::size_t i = 0; i < settled.pixels.size(); i += 4) {
                shaking += std::abs(static_cast<int>(settled.pixels[i]) - static_cast<int>(next.pixels[i])) > 16 ? 1 : 0;
            }
            std::printf("       settled, %d pixels shaking frame to frame\n", shaking);
            Check("settled, a still edge holds steady from frame to frame", shaking <= 4);
        }
        Check("the interface laid over it is as drawn", settled.Between(0, 0, 125, 110) == 0 && settled.Red(70, 60) == 255);
        const noktus::MotionPicture still = noktus::ReadMotion(*renderer);
        bool                        unjittered = still.continues;
        for (const float moved : still.motion) {
            unjittered = unjittered && moved == 0.0f;
        }
        Check("motion stays unjittered: still, nothing moved", unjittered);

        // A bright light added over the scene in the world: its history counts for little, so the frame stands in for it, its jitter taken out, and it
        // holds steady from frame to frame instead of shaking with the jitter (as Toan's face did).
        {
            noktus::MeshDraw glow = Solid();
            glow.key = static_cast<noktus::ObjectKey>(5);
            glow.material.blend = noktus::Blend::Additive;
            glow.material.depth_write = false;
            constexpr noktus::Color                   kDim = {0.6f, 0.6f, 0.6f, 1};
            constexpr std::array<noktus::Vertex3D, 3> kGlow = {noktus::Vertex3D{.position = {0.2f, 0.1f, 0.6f}, .color = kDim},
                                                               noktus::Vertex3D{.position = {0.8f, 0.3f, 0.6f}, .color = kDim},
                                                               noktus::Vertex3D{.position = {0.4f, 0.8f, 0.6f}, .color = kDim}};
            const auto glowing = [&] {
                renderer->BeginTick();
                renderer->Draw(kTriangle, kIndices, Solid());
                renderer->Draw(kGlow, kIndices, glow);
                renderer->EndTick();
                return Read(*renderer);
            };
            for (int i = 0; i < 12; i++) {
                glowing();
            }
            const Picture one = glowing();
            const Picture two = glowing();
            int           unsteady = 0;
            for (std::size_t i = 0; i < one.pixels.size(); i += 4) {
                unsteady += std::abs(static_cast<int>(one.pixels[i]) - static_cast<int>(two.pixels[i])) > 16 ? 1 : 0;
            }
            std::printf("       a light added over the scene: %d pixels shaking frame to frame\n", unsteady);
            Check("a light added in the world holds steady, its jitter taken out", unsteady <= 4);
        }

        // The camera moves a hundredth of the picture each tick: the edge follows its motion, and stays smooth.
        for (int i = 1; i <= 4; i++) {
            renderer->SetCamera({At(0.02f * static_cast<float>(i)), kIdentity});
            Frame(*renderer);
        }
        const Picture moving = Read(*renderer);
        std::printf("       moving: %d pixels between; inside %d, outside %d\n", moving.Between(0, 0, 640, 480), moving.Red(320, 300), moving.Red(600, 450));
        Check("moving, the edge stays smooth", moving.Between(0, 0, 640, 480) > 300);

        // A cut, the triangle jumping across the screen: nothing of where it was stays.
        noktus::MeshDraw jumped = Solid();
        jumped.transform = At(-0.9f);
        renderer->BeginTick();
        renderer->CutMotion();
        renderer->Draw(kTriangle, kIndices, jumped);
        renderer->EndTick();
        Check("after a cut, the history is dropped: no ghost where it was", Read(*renderer).Red(400, 250) == 0);

        // SMAA: one frame is enough, with nothing jittered and no history.
        noktus::SetAntiAliasing(*renderer, noktus::AntiAliasing::Smaa);
        renderer->SetCamera({kIdentity, kIdentity});
        Frame(*renderer, true);
        const Picture smaa = Read(*renderer);
        const int     smaa_steps = smaa.Between(0, 120, 640, 480);
        std::printf("       SMAA: %d pixels between; inside %d, outside %d\n", smaa_steps, smaa.Red(320, 300), smaa.Red(600, 450));
        Check("SMAA smooths a slanted edge in its first frame", smaa_steps > 300);
        Check("and flat areas keep their colour", smaa.Red(320, 300) == 255 && smaa.Red(600, 450) == 0);
        Check("the interface laid over it is as drawn", smaa.Between(0, 0, 125, 110) == 0 && smaa.Red(70, 60) == 255);
        Frame(*renderer, true);
        Check("and SMAA doesn't jitter: the next frame is the same", Read(*renderer).pixels == smaa.pixels);

        noktus::SetAntiAliasing(*renderer, noktus::AntiAliasing::Off);
        Frame(*renderer);
        Check("turned off, edges are as drawn again", Read(*renderer).Between(0, 0, 640, 480) == 0);
        Check("and nothing writes motion", noktus::ReadMotion(*renderer).motion.empty());
    }
    // Supersampling: drawn at twice the window's size each way and filtered down, a slanted edge has steps of a quarter, with no anti-aliasing at all.
    host.render_scale = 2.0f;
    {
        auto renderer = noktus::CreateVulkanRenderer(host);
        renderer->SetCamera({kIdentity, kIdentity});
        Frame(*renderer);
        const Picture scaled = Read(*renderer);
        std::printf("       supersampled: %u x %u, %d pixels between; inside %d, outside %d\n", scaled.width, scaled.height, scaled.Between(0, 120, 640, 480),
                    scaled.Red(320, 300), scaled.Red(600, 450));
        Check("supersampled, it's read at the window's size", scaled.width == 640 && scaled.height == 480);
        Check("a slanted edge has steps between its colours", scaled.Between(0, 120, 640, 480) > 300);
        Check("and flat areas keep their colour", scaled.Red(320, 300) == 255 && scaled.Red(600, 450) == 0);
        bool quarters = true; // four samples a pixel: every step is a quarter, more or less a level
        for (std::size_t i = 0; i < scaled.pixels.size(); i += 4) {
            const int red = scaled.pixels[i];
            const int nearest = (red * 4 + 127) / 255 * 255 / 4;
            quarters = quarters && std::abs(red - nearest) <= 2;
        }
        Check("and each step is a quarter, four samples a pixel", quarters);
        // A line a pixel wide stays as bright: drawn as wide as the picture is larger, it isn't thinned by being filtered down.
        {
            const noktus::Color                   white = {1, 1, 1, 1};
            const std::array<noktus::Vertex2D, 2> ends = {noktus::Vertex2D{.x = 100, .y = 400, .color = white}, noktus::Vertex2D{.x = 500, .y = 400, .color = white}};
            noktus::Draw2D                        line;
            line.primitive = noktus::Primitive2D::Lines;
            line.vertices = ends;
            line.material.lit = false;
            line.material.fogged = false;
            renderer->BeginTick();
            renderer->Draw(line);
            renderer->EndTick();
            const Picture lined = Read(*renderer);
            int           across = 0; // its brightness, summed across it
            for (std::uint32_t y = 394; y < 406; y++) {
                across += lined.Red(300, y);
            }
            std::printf("       a line, supersampled: %d summed across it\n", across);
            Check("a line supersampled keeps its brightness", across >= 240 && across <= 270);
        }

        noktus::SetRenderScale(*renderer, 1.0f);
        Frame(*renderer);
        const Picture plain = Read(*renderer);
        Check("set back to 1, edges are as drawn again", plain.width == 640 && plain.Between(0, 0, 640, 480) == 0);
        noktus::SetRenderScale(*renderer, 2.0f);
        noktus::SetAntiAliasing(*renderer, noktus::AntiAliasing::Smaa);
        Frame(*renderer);
        Check("supersampling and SMAA go together", Read(*renderer).Between(0, 120, 640, 480) > 300);
    }
    // Drawn smaller, for speed: at half the window's size each way, the picture is scaled up to the window, read at its size, its flat areas keeping their
    // colour and its edge soft over a few pixels at most, as Catmull-Rom scales it.
    host.render_scale = 0.5f;
    {
        auto renderer = noktus::CreateVulkanRenderer(host);
        renderer->SetCamera({kIdentity, kIdentity});
        Frame(*renderer);
        const Picture small = Read(*renderer);
        std::printf("       drawn at half: %u x %u, %d pixels between; inside %d, outside %d\n", small.width, small.height, small.Between(0, 120, 640, 480),
                    small.Red(320, 300), small.Red(600, 450));
        Check("drawn smaller, it's read at the window's size", small.width == 640 && small.height == 480);
        Check("and flat areas keep their colour", small.Red(320, 300) == 255 && small.Red(600, 450) == 0);
        // Catmull-Rom reaches two of the picture's texels either side, four of the window's at half: a slanted edge about that soft on each row.
        Check("and its edge is soft over a few pixels, not many", small.Between(0, 120, 640, 480) > 0 && small.Between(0, 120, 640, 480) < 6 * 480);
        // The interface is drawn at the window's own size over the scene scaled up: its edges as drawn, none of the scaling's softness.
        Frame(*renderer, true);
        const Picture over = Read(*renderer);
        std::printf("       interface over the half-size scene: %d pixels between in it, %d in the scene\n", over.Between(0, 0, 130, 110), over.Between(0, 120, 640, 480));
        Check("the interface over it stays sharp, at the window's size", over.Between(0, 0, 130, 110) == 0 && over.Red(70, 60) == 255);
        Check("while the scene under it is scaled up", over.Between(0, 120, 640, 480) > 0);
        noktus::SetAntiAliasing(*renderer, noktus::AntiAliasing::Taa);
        for (int i = 0; i < 8; i++) {
            Frame(*renderer, true);
        }
        Check("with TAA too", Read(*renderer).Between(0, 0, 130, 110) == 0);
        noktus::SetAntiAliasing(*renderer, noktus::AntiAliasing::Off);
        // A quad of the interface's layer drawn from a grab of the screen (a fire's heat shimmer) is the world's: it brings no early split, so the
        // world drawn after it is still drawn at the scene's size and scaled up.
        {
            const noktus::SurfaceId               grab = renderer->Surface({.width = 640, .height = 480, .has_alpha = false, .follows_window = true});
            const noktus::Color                   white = {1, 1, 1, 1};
            const std::array<noktus::Vertex2D, 4> corners = {noktus::Vertex2D{.x = 300, .y = 20, .color = white}, noktus::Vertex2D{.x = 340, .y = 20, .color = white},
                                                             noktus::Vertex2D{.x = 340, .y = 40, .color = white}, noktus::Vertex2D{.x = 300, .y = 40, .color = white}};
            for (int i = 0; i < 2; i++) {
                renderer->BeginTick();
                renderer->GrabScreen(grab);
                noktus::Draw2D shimmer;
                shimmer.vertices = corners;
                shimmer.layer = noktus::Layer2D::Ui;
                shimmer.material.lit = false;
                shimmer.material.fogged = false;
                shimmer.material.albedo = renderer->SurfaceTexture(grab);
                renderer->Draw(shimmer);
                renderer->Draw(kTriangle, kIndices, Solid());
                renderer->EndTick();
            }
            const int soft = Read(*renderer).Between(0, 120, 640, 480);
            std::printf("       the world after a quad drawn from a grab: %d pixels between\n", soft);
            Check("the world after a quad drawn from a grab is still drawn smaller", soft > 0);
            renderer->DestroyTexture(renderer->SurfaceTexture(grab));
        }
        noktus::SetRenderScale(*renderer, 1.0f);
        Frame(*renderer);
        Check("set back to 1, edges are as drawn again", Read(*renderer).Between(0, 0, 640, 480) == 0);
    }
    // A frame drawn smaller goes out in one draw (VulkanHost::output_in_one): the scene scaled up, the interface laid over it and the output's
    // encoding together. The same as the window's own target drawn whole first: with SMAA and TAA, with an interface and without, and read again
    // after it's been shown.
    {
        // Each case, through one and the other, a renderer at a time (they share the window).
        std::array<std::vector<std::vector<std::uint8_t>>, 2> seen;
        int                                                    worst = 0;
        for (const bool in_one : {true, false}) {
            noktus::VulkanHost one = host;
            one.output_in_one = in_one;
            auto renderer = noktus::CreateVulkanRenderer(one);
            renderer->SetCamera({kIdentity, kIdentity});
            for (const noktus::AntiAliasing mode : {noktus::AntiAliasing::Smaa, noktus::AntiAliasing::Taa}) {
                for (const int interface : {0, 1, 2}) { // none, onto the window's target, in the interface's own
                    noktus::SetAntiAliasing(*renderer, mode);
                    for (int frame = 0; frame < 4; frame++) {
                        Frame(*renderer, interface != 0, interface == 2);
                    }
                    std::uint32_t                   width = 0;
                    std::uint32_t                   height = 0;
                    const std::vector<std::uint8_t> moment = noktus::ReadMoment(*renderer, 1.0f, &width, &height);
                    const std::vector<std::uint8_t> again = noktus::ReadScreen(*renderer, &width, &height);
                    for (std::size_t b = 0; b < again.size() && b < moment.size(); b++) {
                        worst = std::max(worst, std::abs(again[b] - moment[b]));
                    }
                    seen[in_one ? 0 : 1].push_back(moment);
                }
            }
        }
        bool whole = seen[0].size() == seen[1].size();
        for (std::size_t c = 0; whole && c < seen[0].size(); c++) {
            whole = !seen[0][c].empty() && seen[0][c].size() == seen[1][c].size();
            for (std::size_t b = 0; whole && b < seen[0][c].size(); b++) {
                worst = std::max(worst, std::abs(seen[0][c][b] - seen[1][c][b]));
            }
        }
        std::printf("       in one draw against the window's target drawn first: worst %d levels apart\n", worst);
        Check("in one draw, the picture is read whole", whole);
        Check("a frame drawn smaller goes out in one draw as it would through the window's target", whole && worst <= 1);
    }
    std::printf("anti-aliasing: %s\n", g_failures == 0 ? "passed" : "FAILED");
    return g_failures == 0 ? 0 : 1;
}
