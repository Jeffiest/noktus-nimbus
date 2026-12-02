#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <string_view>
#include <thread>
#include <vector>

#include "test_window.hpp"

// Ticks handed to the render thread: nothing lost, nothing out of order, and everything the game does beside it stays safe.
namespace {

constexpr noktus::Mat4                 kIdentity = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
constexpr std::array<std::uint32_t, 6> kIndices = {0, 1, 2, 0, 2, 3};
constexpr std::array<std::uint8_t, 4>  kWhite = {255, 255, 255, 255};
constexpr std::array<std::uint8_t, 4>  kBlack = {0, 0, 0, 255};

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

noktus::MeshDraw Draw(noktus::MeshId mesh, float x) {
    noktus::MeshDraw draw;
    draw.mesh = mesh;
    draw.key = static_cast<noktus::ObjectKey>(1);
    draw.transform = At(x);
    draw.local = draw.projection = kIdentity;
    draw.material.lit = false;
    draw.material.fogged = false;
    draw.material.depth_test = noktus::DepthTest::Always;
    draw.material.depth_write = false;
    draw.vertex_colors = true;
    draw.index_count = 6;
    return draw;
}

void Show(noktus::Renderer &renderer, noktus::TextureId texture, float width, float height) {
    const noktus::Color                   white = {1, 1, 1, 1};
    const std::array<noktus::Vertex2D, 4> quad = {noktus::Vertex2D{.x = 0, .y = 0, .u = 0, .v = 0, .color = white}, noktus::Vertex2D{.x = 640, .y = 0, .u = width, .v = 0, .color = white},
                                                  noktus::Vertex2D{.x = 640, .y = 480, .u = width, .v = height, .color = white}, noktus::Vertex2D{.x = 0, .y = 480, .u = 0, .v = height, .color = white}};
    noktus::Draw2D                        draw;
    draw.vertices = quad;
    draw.material.albedo = texture;
    draw.material.filter = noktus::Filter::Nearest;
    draw.material.black_is_clear = false;
    draw.material.fogged = false;
    draw.material.lit = false;
    draw.material.depth_test = noktus::DepthTest::Always;
    draw.material.depth_write = false;
    renderer.Draw(draw);
}

// The picture at a moment, as a letter for each eighth of the frame across the middle. Read in one go, since the render thread is drawing frames all the while.
std::array<char, 9> Eighths(noktus::Renderer &renderer, float moment) {
    std::uint32_t                   width = 0;
    std::uint32_t                   height = 0;
    const std::vector<std::uint8_t> pixels = noktus::ReadMoment(renderer, moment, &width, &height);
    std::array<char, 9>             out = {};
    for (std::uint32_t eighth = 0; eighth < 8; eighth++) {
        out[eighth] = pixels.empty() ? '?' : pixels[(static_cast<std::size_t>(height / 2) * width + width * (eighth * 2 + 1) / 16) * 4] > 64 ? 'W' : '.';
    }
    return out;
}

} // namespace

int main() {
    TestWindow         window;
    noktus::VulkanHost host = window.Host();
    host.clear_color = {0, 0, 0, 1};
    host.paced = true;
    host.tick_rate = 240.0;
    {
        auto                                  renderer = noktus::CreateVulkanRenderer(host);
        const noktus::Color                   white = {1, 1, 1, 1};
        const std::array<noktus::Vertex3D, 4> quad = {noktus::Vertex3D{.position = {-0.25f, -1, 0.5f}, .color = white}, noktus::Vertex3D{.position = {0.25f, -1, 0.5f}, .color = white},
                                                      noktus::Vertex3D{.position = {0.25f, 1, 0.5f}, .color = white}, noktus::Vertex3D{.position = {-0.25f, 1, 0.5f}, .color = white}};
        const noktus::MeshId                  mesh = renderer->CreateMesh(quad, kIndices);
        renderer->SetCamera({kIdentity, kIdentity});

        // Ticks at their own pace, with the game making and destroying things all the while.
        constexpr int kTicks = 300;
        for (int i = 0; i < kTicks; i++) {
            const noktus::TextureId texture = renderer->CreateTexture({.width = 1, .height = 1});
            renderer->UpdateTexture(texture, 0, {0, 0, 1, 1}, kWhite);
            const noktus::MeshId made = renderer->CreateMesh(quad, kIndices);
            renderer->BeginTick();
            renderer->UpdateTexture(texture, 0, {0, 0, 1, 1}, kBlack);
            Show(*renderer, texture, 1, 1);
            renderer->Draw(Draw(made, 0));
            renderer->Draw(quad, kIndices, Draw(noktus::MeshId::None, 0));
            renderer->DestroyTexture(texture);
            renderer->DestroyMesh(made);
            renderer->EndTick();
            std::this_thread::sleep_for(std::chrono::milliseconds(i % 50 == 49 ? 20 : 2));
        }
        Check("the last tick's picture", Eighths(*renderer, 1)[3] == 'W');
        const noktus::PaceReport report = noktus::TakePace(*renderer);
        std::printf("frames %llu, ticks %llu, held %llu, missed %llu, display timing %d\n", static_cast<unsigned long long>(report.frames), static_cast<unsigned long long>(report.ticks),
                    static_cast<unsigned long long>(report.held), static_cast<unsigned long long>(report.missed), report.display_timing);
        Check("no tick lost", report.ticks == kTicks);
        Check("frames were shown", report.frames > 0);

        // What's done between ticks comes after the tick before it, though that tick may still be waiting for its moment.
        const noktus::TextureId later = renderer->CreateTexture({.width = 1, .height = 1});
        renderer->UpdateTexture(later, 0, {0, 0, 1, 1}, kWhite);
        for (int i = 0; i < 50; i++) {
            renderer->UpdateTexture(later, 0, {0, 0, 1, 1}, kWhite);
            renderer->BeginTick();
            Show(*renderer, later, 1, 1);
            renderer->EndTick();
            renderer->UpdateTexture(later, 0, {0, 0, 1, 1}, kBlack);
            renderer->BeginTick();
            Show(*renderer, renderer->LastFrame(), 640, 480);
            renderer->EndTick();
            if (Eighths(*renderer, 1)[3] != 'W') {
                Check("an update between ticks waits for the tick before it", false);
                break;
            }
        }

        // Each tick here moves the last one's picture along, so a tick played out of order or twice leaves it in the wrong place.
        for (int trial = 0; trial < 20; trial++) {
            renderer->BeginTick();
            renderer->Draw(Draw(mesh, -0.75f));
            renderer->EndTick();
            for (int step = 0; step < 2; step++) {
                renderer->BeginTick();
                const noktus::Color                   full = {1, 1, 1, 1};
                const std::array<noktus::Vertex2D, 4> moved = {noktus::Vertex2D{.x = 160, .y = 0, .u = 0, .v = 0, .color = full}, noktus::Vertex2D{.x = 800, .y = 0, .u = 640, .v = 0, .color = full},
                                                               noktus::Vertex2D{.x = 800, .y = 480, .u = 640, .v = 480, .color = full}, noktus::Vertex2D{.x = 160, .y = 480, .u = 0, .v = 480, .color = full}};
                noktus::Draw2D                        draw;
                draw.vertices = moved;
                draw.material.albedo = renderer->LastFrame();
                draw.material.filter = noktus::Filter::Nearest;
                draw.material.black_is_clear = false;
                draw.material.fogged = false;
                draw.material.lit = false;
                draw.material.depth_test = noktus::DepthTest::Always;
                draw.material.depth_write = false;
                renderer->Draw(draw);
                renderer->EndTick();
            }
            const auto picture = Eighths(*renderer, 1);
            if (picture[3] != '.' || picture[5] != 'W' || picture[7] != '.') {
                Check("ticks are played in order, once each", false);
                break;
            }
        }

        // The same through a copy of the screen each tick takes after drawing the last one's moved along; through a surface drawn from that copy,
        // as the title's fog is; and through the last picture again: ticks in a row, and ticks with frames shown between them (which, a tick played
        // lean, make what it skipped). A tick here reads what the one before made, so none may be taken from a frame of an older tick. Drawn smaller
        // than the window too, where frames shown go out in one draw and keep the last picture apart: the last picture moved along among the
        // world, and in the interface (begun there too), which the last picture holds as the screen did.
        {
            enum class Through { Copy, Surface, LastPicture, LastPictureOfInterface };
            const noktus::SurfaceId copy = renderer->Surface({.width = 640, .height = 480, .has_alpha = false});
            const noktus::SurfaceId drawn = renderer->Surface({.width = 640, .height = 480, .has_alpha = false});
            const auto              moved_along = [&](noktus::TextureId from, float by = 160.0f, noktus::Layer2D layer = noktus::Layer2D::Ui) {
                const noktus::Color                   full = {1, 1, 1, 1};
                const std::array<noktus::Vertex2D, 4> moved = {noktus::Vertex2D{.x = by, .y = 0, .u = 0, .v = 0, .color = full}, noktus::Vertex2D{.x = by + 640, .y = 0, .u = 640, .v = 0, .color = full},
                                                               noktus::Vertex2D{.x = by + 640, .y = 480, .u = 640, .v = 480, .color = full}, noktus::Vertex2D{.x = by, .y = 480, .u = 0, .v = 480, .color = full}};
                noktus::Draw2D                        draw;
                draw.vertices = moved;
                draw.layer = layer;
                draw.material.albedo = from;
                draw.material.filter = noktus::Filter::Nearest;
                draw.material.black_is_clear = false;
                draw.material.fogged = false;
                draw.material.lit = false;
                draw.material.depth_test = noktus::DepthTest::Always;
                draw.material.depth_write = false;
                renderer->Draw(draw);
            };
            const auto keep = [&](Through through) {
                if (through == Through::Copy || through == Through::Surface) {
                    renderer->GrabScreen(copy);
                }
                if (through == Through::Surface) {
                    renderer->DrawTo(drawn);
                    moved_along(renderer->SurfaceTexture(copy), 0.0f);
                    renderer->DrawTo(noktus::SurfaceId::None);
                }
            };
            const auto first = [&](Through through) {
                if (through != Through::LastPictureOfInterface) {
                    renderer->Draw(Draw(mesh, -0.75f));
                    return;
                }
                // Where the mesh would be: the frame's first quarter, its left eighths.
                const noktus::Color                   full = {1, 1, 1, 1};
                const std::array<noktus::Vertex2D, 4> left = {noktus::Vertex2D{.x = 0, .y = 0, .color = full}, noktus::Vertex2D{.x = 160, .y = 0, .color = full},
                                                              noktus::Vertex2D{.x = 160, .y = 480, .color = full}, noktus::Vertex2D{.x = 0, .y = 480, .color = full}};
                noktus::Draw2D                        over;
                over.vertices = left;
                over.layer = noktus::Layer2D::Ui;
                over.material.lit = false;
                over.material.fogged = false;
                over.material.depth_test = noktus::DepthTest::Always;
                over.material.depth_write = false;
                renderer->Draw(over);
            };
            for (const float scale : {1.0f, 0.5f})
            for (const Through through : {Through::Copy, Through::Surface, Through::LastPicture, Through::LastPictureOfInterface}) {
                noktus::SetRenderScale(*renderer, scale);
                for (const bool paused : {false, true}) {
                    bool in_order = true;
                    for (int trial = 0; trial < 6 && in_order; trial++) {
                        renderer->BeginTick();
                        first(through);
                        keep(through);
                        renderer->EndTick();
                        for (int step = 0; step < 2; step++) {
                            if (paused) {
                                std::this_thread::sleep_for(std::chrono::milliseconds(15));
                            }
                            renderer->BeginTick();
                            // The last picture moved along among the world, or in the interface: drawn smaller, frames shown keep the scene alone, or
                            // the interface laid over it.
                            moved_along(through == Through::Copy      ? renderer->SurfaceTexture(copy)
                                        : through == Through::Surface ? renderer->SurfaceTexture(drawn)
                                                                      : renderer->LastFrame(),
                                        160.0f, through == Through::LastPicture ? noktus::Layer2D::World : noktus::Layer2D::Ui);
                            keep(through);
                            renderer->EndTick();
                        }
                        if (paused) {
                            std::this_thread::sleep_for(std::chrono::milliseconds(15));
                        }
                        const auto picture = Eighths(*renderer, 1);
                        in_order = picture[3] == '.' && picture[5] == 'W' && picture[7] == '.';
                    }
                    std::printf("moved along through %s, %s, drawn at %.1f: %s\n",
                                through == Through::Copy      ? "a copy of the screen"
                                : through == Through::Surface ? "a surface drawn from it"
                                : through == Through::LastPicture ? "the last picture"
                                                                  : "the last picture, in the interface",
                                paused ? "frames shown between ticks" : "ticks in a row", scale, in_order ? "in order" : "out of order");
                    Check("each tick reads what the one before made", in_order);
                }
            }
            noktus::SetRenderScale(*renderer, 1.0f);
            renderer->DestroyTexture(renderer->SurfaceTexture(copy));
            renderer->DestroyTexture(renderer->SurfaceTexture(drawn));
        }

        // A tick the display doesn't wait for: ended with no pause, every one still arrives.
        noktus::TakePace(*renderer);
        for (int i = 0; i < 200; i++) {
            renderer->BeginTick();
            renderer->Draw(Draw(mesh, 0));
            renderer->EndTick();
        }
        renderer->DrawBetweenTicks(1);
        Check("ticks faster than the display all arrive", noktus::TakePace(*renderer).ticks == 200);

        // Stopped with a tick still in hand.
        renderer->BeginTick();
        renderer->Draw(Draw(mesh, 0));
        renderer->EndTick();
        renderer->BeginTick();
        renderer->Draw(Draw(mesh, 0));
        std::printf("dropped draws: %llu\n", static_cast<unsigned long long>(renderer->DroppedDraws()));
        g_failures += renderer->DroppedDraws() == 0 ? 0 : 1;
    }
    Check("stopped with a tick in hand", true);

    // A surface drawn from the screen is the frames' to make, played lean: what's copied into it from elsewhere first too. Each tick clears it from
    // a black texture, copies a white band into a place of its own and draws a corner of a copy of the screen into it; the tick after shows what it
    // left: the last tick's band, from 480 across.
    for (const bool paused : {false, true}) {
        auto                renderer = noktus::CreateVulkanRenderer(host);
        const noktus::Color white = {1, 1, 1, 1};
        const auto          whole = [&](noktus::TextureId from, float size) {
            const std::array<noktus::Vertex2D, 4> corner = {noktus::Vertex2D{.x = 0, .y = 0, .u = 0, .v = 0, .color = white}, noktus::Vertex2D{.x = size, .y = 0, .u = size, .v = 0, .color = white},
                                                            noktus::Vertex2D{.x = size, .y = size * 0.75f, .u = size, .v = size * 0.75f, .color = white},
                                                            noktus::Vertex2D{.x = 0, .y = size * 0.75f, .u = 0, .v = size * 0.75f, .color = white}};
            noktus::Draw2D                        draw;
            draw.vertices = corner;
            draw.material.albedo = from;
            draw.material.filter = noktus::Filter::Nearest;
            draw.material.black_is_clear = false;
            draw.material.fogged = false;
            draw.material.lit = false;
            draw.material.depth_test = noktus::DepthTest::Always;
            draw.material.depth_write = false;
            renderer->Draw(draw);
        };
        const noktus::TextureId   black = renderer->CreateTexture({.width = 640, .height = 480, .has_alpha = false});
        std::vector<std::uint8_t> black_texels(static_cast<std::size_t>(640) * 480 * 4, 0);
        for (std::size_t i = 3; i < black_texels.size(); i += 4) {
            black_texels[i] = 255;
        }
        renderer->UpdateTexture(black, 0, {0, 0, 640, 480}, black_texels);
        const noktus::TextureId         band = renderer->CreateTexture({.width = 160, .height = 480, .has_alpha = false});
        const std::vector<std::uint8_t> band_texels(static_cast<std::size_t>(160) * 480 * 4, 255);
        renderer->UpdateTexture(band, 0, {0, 0, 160, 480}, band_texels);
        const noktus::SurfaceId copy = renderer->Surface({.width = 640, .height = 480, .has_alpha = false});
        const noktus::SurfaceId drawn = renderer->Surface({.width = 640, .height = 480, .has_alpha = false});
        for (int tick = 0; tick < 12; tick++) {
            renderer->BeginTick();
            renderer->GrabScreen(copy);
            renderer->Blit(black, {0, 0, 640, 480}, renderer->SurfaceTexture(drawn), {0, 0, 640, 480}, noktus::Filter::Nearest);
            renderer->Blit(band, {0, 0, 160, 480}, renderer->SurfaceTexture(drawn), {static_cast<std::uint32_t>(240 * (tick % 3)), 0, 160, 480}, noktus::Filter::Nearest);
            renderer->DrawTo(drawn);
            whole(renderer->SurfaceTexture(copy), 8.0f);
            renderer->DrawTo(noktus::SurfaceId::None);
            whole(renderer->SurfaceTexture(drawn), 640.0f);
            renderer->EndTick();
            if (paused) {
                std::this_thread::sleep_for(std::chrono::milliseconds(15));
            }
        }
        renderer->BeginTick();
        whole(renderer->SurfaceTexture(drawn), 640.0f);
        renderer->EndTick();
        if (paused) {
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
        const auto picture = Eighths(*renderer, 1);
        std::printf("a surface drawn from the screen, copied into first, %s: %s\n", paused ? "frames shown between ticks" : "ticks in a row", picture.data());
        Check("what's copied into a surface drawn from the screen stays", picture[0] == '.' && picture[3] == '.' && picture[4] == '.' && picture[6] == 'W' && picture[7] == 'W');
        renderer->DestroyTexture(black);
        renderer->DestroyTexture(band);
        renderer->DestroyTexture(renderer->SurfaceTexture(copy));
        renderer->DestroyTexture(renderer->SurfaceTexture(drawn));
    } // getting here is the check: a render thread that won't stop hangs in the destructor

    // Everything that can be done between ticks queues for the next, in order, and things destroyed just after still arrive.
    {
        auto                                  renderer = noktus::CreateVulkanRenderer(host);
        const noktus::Color                   white = {1, 1, 1, 1};
        const std::array<noktus::Vertex3D, 4> left = {noktus::Vertex3D{.position = {-1, -1, 0.5f}, .color = white}, noktus::Vertex3D{.position = {-0.5f, -1, 0.5f}, .color = white},
                                                      noktus::Vertex3D{.position = {-0.5f, 1, 0.5f}, .color = white}, noktus::Vertex3D{.position = {-1, 1, 0.5f}, .color = white}};
        const std::array<noktus::Vertex3D, 4> right = {noktus::Vertex3D{.position = {0.5f, -1, 0.5f}, .color = white}, noktus::Vertex3D{.position = {1, -1, 0.5f}, .color = white},
                                                       noktus::Vertex3D{.position = {1, 1, 0.5f}, .color = white}, noktus::Vertex3D{.position = {0.5f, 1, 0.5f}, .color = white}};
        const noktus::MeshId                  mesh = renderer->CreateMesh(left, kIndices);
        renderer->SetCamera({kIdentity, kIdentity});
        noktus::MeshDraw still = Draw(mesh, 0);
        still.key = noktus::ObjectKey::None;
        renderer->BeginTick();
        renderer->Draw(still);
        renderer->EndTick();
        renderer->UpdateMesh(mesh, 0, right);
        renderer->BeginTick();
        renderer->Draw(still);
        renderer->EndTick();
        auto picture = Eighths(*renderer, 1);
        Check("a mesh updated between ticks", picture[0] == '.' && picture[7] == 'W');

        const noktus::TextureId from = renderer->CreateTexture({.width = 1, .height = 1});
        const noktus::TextureId to = renderer->CreateTexture({.width = 1, .height = 1});
        renderer->UpdateTexture(from, 0, {0, 0, 1, 1}, kWhite);
        renderer->UpdateTexture(to, 0, {0, 0, 1, 1}, kBlack);
        renderer->SetPass(noktus::Pass::Effects);
        renderer->Blit(from, {0, 0, 1, 1}, to, {0, 0, 1, 1}, noktus::Filter::Nearest);
        renderer->DestroyTexture(from);
        renderer->BeginTick();
        renderer->SetPass(noktus::Pass::Overlay);
        Show(*renderer, to, 1, 1);
        renderer->EndTick();
        const std::vector<noktus::PassStretch> stretches = noktus::TickPasses(*renderer);
        Check("a copy between ticks, from a texture destroyed straight after", Eighths(*renderer, 1)[3] == 'W');
        Check("and it goes in the next tick as no pass's", stretches.size() == 1 && stretches[0].pass == noktus::Pass::Overlay && stretches[0].copies == 0);

        // Resizing while frames are being paced.
        for (int i = 0; i < 8; i++) {
            renderer->Resize(320 + static_cast<std::uint32_t>(i) * 40, 240 + static_cast<std::uint32_t>(i) * 30);
            renderer->BeginTick();
            Show(*renderer, to, 1, 1);
            renderer->EndTick();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        noktus::ReadMoment(*renderer, 1, &width, &height);
        Check("resized while paced", width == 600 && height == 450 && Eighths(*renderer, 1)[3] == 'W');
    }

    // Motion matched on a worker, or on the render thread with none: the same moment comes out, and draws shared among workers in a paced frame too.
    for (const int workers : {0, 2}) {
        noktus::VulkanHost moving = host;
        moving.workers = workers;
        moving.parallel_from = 1;
        auto                                  renderer = noktus::CreateVulkanRenderer(moving);
        const noktus::Color                   white = {1, 1, 1, 1};
        const std::array<noktus::Vertex3D, 4> quad = {noktus::Vertex3D{.position = {-0.25f, -1, 0.5f}, .color = white}, noktus::Vertex3D{.position = {0.25f, -1, 0.5f}, .color = white},
                                                      noktus::Vertex3D{.position = {0.25f, 1, 0.5f}, .color = white}, noktus::Vertex3D{.position = {-0.25f, 1, 0.5f}, .color = white}};
        const noktus::MeshId                  mesh = renderer->CreateMesh(quad, kIndices);
        renderer->SetCamera({kIdentity, kIdentity});
        bool right = true;
        for (int trial = 0; trial < 20; trial++) {
            // The two ticks differ in what's in them, and each pair from the last: a link from the wrong pair of ticks lands the wrong draws.
            const int extra = trial % 5;
            for (int side = 0; side < 2; side++) {
                renderer->BeginTick();
                for (int i = 0; i < 10 + extra + side * 3; i++) {
                    noktus::MeshDraw other = Draw(mesh, 5.0f); // well off the frame
                    other.key = static_cast<noktus::ObjectKey>(100 + i + side * 7 + trial);
                    renderer->Draw(other);
                }
                renderer->Draw(Draw(mesh, side == 0 ? -0.75f : 0.25f));
                renderer->EndTick();
            }
            const auto picture = Eighths(*renderer, 0.5f); // halfway from the first quarter to the third: the second
            right = right && picture[1] == '.' && picture[2] == 'W' && picture[3] == 'W' && picture[5] == '.';
        }
        const noktus::PaceReport pace = noktus::TakePace(*renderer);
        right = right && pace.workers == workers && (workers == 0 || pace.mean_link_work > 0.0);
        std::printf("with %d workers: ", workers);
        Check("a moment between ticks comes out right, paced", right);
    }

    // A driver can block for a whole refresh as a frame goes to be shown, and a load makes hundreds of calls like these, with work between them. Each waiting for that would take seconds.
    {
        std::atomic<int> presents = 0;
        host.before_present = [&presents] {
            presents++;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        };
        auto                                  renderer = noktus::CreateVulkanRenderer(host);
        const std::array<noktus::Vertex3D, 4> quad = {noktus::Vertex3D{.position = {-1, -1, 0.5f}}, noktus::Vertex3D{.position = {1, -1, 0.5f}}, noktus::Vertex3D{.position = {1, 1, 0.5f}},
                                                      noktus::Vertex3D{.position = {-1, 1, 0.5f}}};
        const auto                            tick = [&] {
            renderer->BeginTick();
            renderer->Clear({0, 0, 0, 1}, true, 0.0f, true);
            renderer->EndTick();
        };
        const auto beside_presents = [&](const char *what, const auto &call) {
            for (int i = 0; i < 5; i++) {
                tick();
            }
            const int  shown_before = presents.load();
            const auto started = std::chrono::steady_clock::now();
            for (int i = 0; i < 50; i++) {
                call();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
            const int    shown = presents.load() - shown_before;
            std::printf("50 %s beside a 20 ms present: %.3f s, %d shown\n", what, seconds, shown);
            return seconds < 0.2 && shown >= 1; // with none shown it hasn't been tried
        };
        Check("a present that blocks leaves meshes free", beside_presents("meshes", [&] { renderer->DestroyMesh(renderer->CreateMesh(quad, kIndices)); }));
        std::vector<noktus::TextureId> textures;
        Check("and textures", beside_presents("textures", [&] { textures.push_back(renderer->CreateTexture({.width = 4, .height = 4, .levels = 1, .has_alpha = true})); }));
        renderer->BeginTick();
        Show(*renderer, textures.front(), 4, 4);
        renderer->EndTick();
        // Fresh memory may be zero anyway: it's the validation layer that sees a clear missed, from this drawing.
        Check("a new texture starts clear", Eighths(*renderer, 1.0f)[3] == '.');
        std::vector<noktus::SurfaceId> surfaces;
        Check("and surfaces", beside_presents("surfaces", [&] { surfaces.push_back(renderer->Surface({.width = 64, .height = 64})); }));
        renderer->BeginTick();
        Show(*renderer, static_cast<noktus::TextureId>(surfaces.front()), 64, 64);
        renderer->EndTick();
        Check("a new surface starts black", Eighths(*renderer, 1.0f)[3] == '.');
    }
    host.before_present = nullptr;

    // Each tick as it ended, with motion off.
    host.interpolate = false;
    {
        auto                                  renderer = noktus::CreateVulkanRenderer(host);
        const noktus::Color                   white = {1, 1, 1, 1};
        const std::array<noktus::Vertex3D, 4> quad = {noktus::Vertex3D{.position = {-0.25f, -1, 0.5f}, .color = white}, noktus::Vertex3D{.position = {0.25f, -1, 0.5f}, .color = white},
                                                      noktus::Vertex3D{.position = {0.25f, 1, 0.5f}, .color = white}, noktus::Vertex3D{.position = {-0.25f, 1, 0.5f}, .color = white}};
        const noktus::MeshId                  mesh = renderer->CreateMesh(quad, kIndices);
        renderer->SetCamera({kIdentity, kIdentity});
        for (int i = 0; i < 30; i++) {
            renderer->BeginTick();
            renderer->Draw(Draw(mesh, 0));
            renderer->EndTick();
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
        }
        Check("motion off still shows ticks", noktus::TakePace(*renderer).ticks > 0);
    }
    {
        // Frames follow the limit, and the display's mode can change under running ticks.
        host.interpolate = true;
        host.tick_rate = 60.0;
        auto       renderer = noktus::CreateVulkanRenderer(host);
        const auto ticks_for = [&](double seconds) {
            const std::uint64_t before = noktus::FramesShown(*renderer);
            const auto          until = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
            while (std::chrono::steady_clock::now() < until) {
                renderer->BeginTick();
                renderer->Clear({0, 0, 0, 1}, true, 0.0f, true);
                renderer->EndTick();
                std::this_thread::sleep_for(std::chrono::milliseconds(16));
            }
            return noktus::FramesShown(*renderer) - before;
        };
        ticks_for(0.3);
        noktus::SetFrameLimit(*renderer, 20.0);
        ticks_for(0.2); // to settle
        const std::uint64_t limited = ticks_for(1.0);
        std::printf("limited to 20: %llu frames in a second\n", static_cast<unsigned long long>(limited));
        Check("frames follow the limit", limited >= 15 && limited <= 24);
        noktus::SetFrameLimit(*renderer, 0.0);
        for (const noktus::PresentMode mode : {noktus::PresentMode::Fast, noktus::PresentMode::Off, noktus::PresentMode::VSync}) {
            noktus::SetPresentMode(*renderer, mode);
            ticks_for(0.1);
            Check("frames go on after changing how they're shown", ticks_for(0.2) > 0);
        }
        for (const noktus::DisplayOutput output : {noktus::DisplayOutput::Hdr10, noktus::DisplayOutput::ScRgb, noktus::DisplayOutput::Sdr}) {
            noktus::SetDisplayOutput(*renderer, output);
            noktus::SetHdrBrightness(*renderer, 150.0f, 600.0f);
            ticks_for(0.1);
            Check("frames go on after changing what the window is sent", ticks_for(0.2) > 0);
        }
        noktus::SetTickRate(*renderer, 30.0);
        noktus::SetAnisotropy(*renderer, 16);
        Check("the tick rate and filtering can change while running", ticks_for(0.2) > 0);
    }
    // A compressed texture updated in a tick after an ordinary one: its bytes in the tick start on a whole block (16 for BC5), as a copy's buffer
    // offset must (the validation layer sees one that doesn't), and it's drawn as given, or unpacked where the GPU has no BC formats.
    {
        auto                    renderer = noktus::CreateVulkanRenderer(host);
        const noktus::TextureId plain = renderer->CreateTexture({.width = 1, .height = 1});
        const noktus::TextureId packed = renderer->CreateTexture({.width = 4, .height = 4, .has_alpha = false, .format = noktus::TextureFormat::Bc5});
        std::array<std::uint8_t, 16> block = {};
        block[0] = block[1] = 255; // red's ends both 255, so every texel's red; green's both 0
        renderer->BeginTick();
        renderer->UpdateTexture(plain, 0, {0, 0, 1, 1}, kWhite);
        renderer->UpdateTexture(packed, 0, {0, 0, 4, 4}, block);
        Show(*renderer, packed, 4, 4);
        renderer->EndTick();
        Check("a BC5 texture updated in a tick after an RGBA one", Eighths(*renderer, 1)[3] == 'W');
        renderer->DestroyTexture(plain);
        renderer->DestroyTexture(packed);
    }
    std::puts(g_failures == 0 ? "paced: passed" : "paced: FAILED");
    return g_failures == 0 ? 0 : 1;
}
