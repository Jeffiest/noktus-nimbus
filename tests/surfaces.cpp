#include <array>
#include <cstdio>
#include <stdexcept>
#include <vector>

#include "test_window.hpp"

// Wide-window behaviour on the GPU: 1280 by 720 puts the 4:3 frame at 160 to 1120, scale 1.5, with sides past it.
namespace {

constexpr noktus::Color kRed = {1, 0, 0, 1};
constexpr noktus::Color kGreen = {0, 1, 0, 1};
constexpr noktus::Color kBlack = {0, 0, 0, 1};

int g_failures = 0;

noktus::Draw2D Plain(noktus::Layer2D layer) {
    noktus::Draw2D draw;
    draw.layer = layer;
    draw.material.fogged = false;
    draw.material.lit = false;
    draw.material.depth_test = noktus::DepthTest::Always;
    draw.material.depth_write = false;
    return draw;
}

std::array<noktus::Vertex2D, 4> Quad(float left, float right, noktus::Color color) {
    return {noktus::Vertex2D{.x = left, .y = 0, .u = left, .v = 0, .color = color}, noktus::Vertex2D{.x = right, .y = 0, .u = right, .v = 0, .color = color},
            noktus::Vertex2D{.x = right, .y = 480, .u = right, .v = 480, .color = color}, noktus::Vertex2D{.x = left, .y = 480, .u = left, .v = 480, .color = color}};
}

void Fill(noktus::Renderer &renderer, float left, float right, noktus::Color color, noktus::Layer2D layer, noktus::Anchor anchor = {}) {
    const auto     quad = Quad(left, right, color);
    noktus::Draw2D draw = Plain(layer);
    draw.vertices = quad;
    draw.anchor = anchor;
    renderer.Draw(draw);
}

void Show(noktus::Renderer &renderer, noktus::TextureId texture) {
    const auto     quad = Quad(0, 640, {1, 1, 1, 1});
    noktus::Draw2D draw = Plain(noktus::Layer2D::Window);
    draw.vertices = quad;
    draw.material.albedo = texture;
    draw.material.filter = noktus::Filter::Nearest;
    draw.material.black_is_clear = false;
    renderer.Draw(draw);
}

char Colour(const std::vector<std::uint8_t> &pixels, std::uint32_t width, std::uint32_t x) {
    const std::uint8_t *pixel = pixels.data() + (static_cast<std::size_t>(360) * width + x) * 4;
    return pixel[0] > 128 ? 'R' : pixel[1] > 128 ? 'G' : '.';
}

void Expect(noktus::Renderer &renderer, const char *what, std::uint32_t x, char wanted) {
    std::uint32_t                   width = 0;
    std::uint32_t                   height = 0;
    const std::vector<std::uint8_t> pixels = noktus::ReadScreen(renderer, &width, &height);
    const char                      got = Colour(pixels, width, x);
    std::printf("%s, x %u: %c, wanted %c\n", what, x, got, wanted);
    g_failures += got == wanted ? 0 : 1;
}

} // namespace

int main() {
    TestWindow         window(1280, 720);
    noktus::VulkanHost host = window.Host();
    host.clear_color = kBlack;
    {
        auto renderer = noktus::CreateVulkanRenderer(host);

        renderer->BeginTick();
        Fill(*renderer, 0, 640, kRed, noktus::Layer2D::Window);
        renderer->EndTick();
        Expect(*renderer, "Window reaches past the frame", 20, 'R');

        renderer->BeginTick();
        Fill(*renderer, 0, 640, kRed, noktus::Layer2D::Ui);
        renderer->EndTick();
        Expect(*renderer, "Ui stays in the frame", 20, '.');
        Expect(*renderer, "Ui fills the frame", 640, 'R');

        renderer->BeginTick();
        Fill(*renderer, 0, 100, kRed, noktus::Layer2D::Ui, {.x = -1});
        renderer->EndTick();
        Expect(*renderer, "an anchored draw follows the window's edge", 20, 'R');
        Expect(*renderer, "and leaves the frame's", 200, '.');

        // A picture of the screen drawn back shows its sides in place, not its middle stretched over them.
        const noktus::SurfaceId grab = renderer->Surface({.width = 640, .height = 480, .has_alpha = false, .follows_window = true});
        renderer->BeginTick();
        Fill(*renderer, 0, 100, kGreen, noktus::Layer2D::Window);
        Fill(*renderer, 100, 640, kRed, noktus::Layer2D::Window);
        renderer->GrabScreen(grab);
        renderer->Clear(kBlack, true, 0.0f, false);
        Show(*renderer, renderer->SurfaceTexture(grab));
        renderer->EndTick();
        Expect(*renderer, "the left side comes back", 20, 'G');
        Expect(*renderer, "up to where it ended", 290, 'G');
        Expect(*renderer, "and no further", 330, 'R');
        Expect(*renderer, "the right side comes back", 1260, 'R');

        // A surface narrower than 640 still lays its width over the whole frame.
        const noktus::SurfaceId narrow = renderer->Surface({.width = 320, .height = 480, .follows_window = true});
        renderer->BeginTick();
        renderer->DrawTo(narrow);
        Fill(*renderer, 0, 160, kGreen, noktus::Layer2D::Window);
        Fill(*renderer, 160, 320, kRed, noktus::Layer2D::Window);
        renderer->DrawTo(noktus::SurfaceId::None);
        {
            auto quad = Quad(0, 640, {1, 1, 1, 1});
            quad[1].u = quad[2].u = 320.0f;
            noktus::Draw2D draw = Plain(noktus::Layer2D::Window);
            draw.vertices = quad;
            draw.material.albedo = renderer->SurfaceTexture(narrow);
            draw.material.filter = noktus::Filter::Nearest;
            draw.material.black_is_clear = false;
            renderer->Draw(draw);
        }
        renderer->EndTick();
        Expect(*renderer, "a narrow surface's left half", 630, 'G');
        Expect(*renderer, "and its right half", 650, 'R');

        // A clear of part of the screen leaves the rest.
        renderer->BeginTick();
        Fill(*renderer, 0, 640, kRed, noktus::Layer2D::Window);
        renderer->Clear(kBlack, true, 0.0f, false, noktus::Rect{100, 0, 100, 480});
        renderer->EndTick();
        Expect(*renderer, "inside the cleared part", 385, '.');
        Expect(*renderer, "outside it", 640, 'R');

        // The last tick's picture is there for the next tick to read, without anything else between them.
        renderer->BeginTick();
        Fill(*renderer, 0, 640, kGreen, noktus::Layer2D::Window);
        renderer->EndTick();
        renderer->BeginTick();
        Show(*renderer, renderer->LastFrame());
        renderer->EndTick();
        Expect(*renderer, "last frame's middle", 640, 'G');
        Expect(*renderer, "last frame's side", 20, 'G');

        // A tick that ends on a surface leaves the next one starting on the screen.
        renderer->BeginTick();
        Fill(*renderer, 0, 640, kRed, noktus::Layer2D::Window);
        renderer->DrawTo(grab);
        renderer->EndTick();
        renderer->BeginTick();
        Fill(*renderer, 0, 640, kGreen, noktus::Layer2D::Window);
        renderer->EndTick();
        Expect(*renderer, "the tick after one ending on a surface", 640, 'G');

        // A tick the game leaves without ending carries on, rather than waiting on a tick that was never sent.
        renderer->BeginTick();
        Fill(*renderer, 0, 640, kRed, noktus::Layer2D::Window);
        renderer->BeginTick();
        renderer->EndTick();
        Expect(*renderer, "a tick begun twice", 640, 'R');

        // Destroying the surface being drawn to goes back to the screen.
        const noktus::SurfaceId brief = renderer->Surface({.width = 64, .height = 64});
        renderer->BeginTick();
        renderer->DrawTo(brief);
        renderer->DestroyTexture(renderer->SurfaceTexture(brief));
        Fill(*renderer, 0, 640, kGreen, noktus::Layer2D::Window);
        renderer->EndTick();
        Expect(*renderer, "after destroying the surface in use", 640, 'G');

        // A surface sharing the scene's depth is hidden by the scene.
        const noktus::SurfaceId shared = renderer->Surface({.has_alpha = true, .shares_scene_depth = true});
        renderer->BeginTick();
        {
            auto           near = Quad(0, 320, kGreen);
            noktus::Draw2D draw = Plain(noktus::Layer2D::Ui);
            for (noktus::Vertex2D &vertex : near) {
                vertex.depth = 0.5f;
            }
            draw.vertices = near;
            draw.material.depth_write = true;
            renderer->Draw(draw);
            renderer->DrawTo(shared);
            renderer->Clear(kBlack, true, 0.0f, false);
            auto far = Quad(0, 640, kRed);
            for (noktus::Vertex2D &vertex : far) {
                vertex.depth = 0.25f;
            }
            noktus::Draw2D behind = Plain(noktus::Layer2D::Ui);
            behind.vertices = far;
            behind.material.depth_test = noktus::DepthTest::NearerOrEqual;
            renderer->Draw(behind);
            renderer->DrawTo(noktus::SurfaceId::None);
            Show(*renderer, renderer->SurfaceTexture(shared));
        }
        renderer->EndTick();
        Expect(*renderer, "behind the scene", 400, '.');
        Expect(*renderer, "clear of it", 900, 'R');

        // Drawing to a surface that's gone is the caller's mistake, and says so.
        {
            const noktus::SurfaceId gone = renderer->Surface({.width = 640, .height = 480});
            renderer->DestroyTexture(renderer->SurfaceTexture(gone));
            const noktus::TextureId plain = renderer->CreateTexture({.width = 4, .height = 4});
            const auto refused = [&](noktus::SurfaceId surface) {
                try {
                    renderer->DrawTo(surface);
                } catch (const std::invalid_argument &) {
                    return true;
                }
                return false;
            };
            renderer->BeginTick();
            const bool gone_refused = refused(gone);
            const bool plain_refused = refused(static_cast<noktus::SurfaceId>(plain));
            Fill(*renderer, 0, 640, kRed, noktus::Layer2D::Window);
            renderer->EndTick();
            std::printf("drawing to a surface that's gone: %s, to a plain texture: %s\n", gone_refused ? "refused" : "allowed", plain_refused ? "refused" : "allowed");
            g_failures += gone_refused && plain_refused ? 0 : 1;
        }

        // Drawing between ticks does nothing, and costs nothing.
        Fill(*renderer, 0, 640, kRed, noktus::Layer2D::Window);
        renderer->Clear(kBlack, true, 0.0f, false);
        Expect(*renderer, "nothing changes between ticks", 900, 'R');

        std::printf("dropped draws: %llu\n", static_cast<unsigned long long>(renderer->DroppedDraws()));
        g_failures += renderer->DroppedDraws() == 0 ? 0 : 1;
    }
    std::puts(g_failures == 0 ? "surfaces: passed" : "surfaces: FAILED");
    return g_failures == 0 ? 0 : 1;
}
