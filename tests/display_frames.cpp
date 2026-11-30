#include <array>
#include <cstdio>
#include <stdexcept>
#include <string_view>
#include <vector>

#include "test_window.hpp"

// Drawing between ticks: what moves, what doesn't, and that nothing a later tick reads is changed by it.
namespace {

constexpr noktus::Mat4          kIdentity = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
constexpr std::array<std::uint32_t, 6> kIndices = {0, 1, 2, 0, 2, 3};
constexpr noktus::ObjectKey     kObject = static_cast<noktus::ObjectKey>(1);

int g_failures = 0;

noktus::Mat4 At(float x) {
    noktus::Mat4 m = kIdentity;
    m[12] = x;
    return m;
}

// A quarter of the frame wide, at the left edge.
std::array<noktus::Vertex3D, 4> Quad(float offset = 0) {
    const noktus::Color white = {1, 1, 1, 1};
    return {noktus::Vertex3D{.position = {-1 + offset, -1, 0.5f}, .color = white}, noktus::Vertex3D{.position = {-0.5f + offset, -1, 0.5f}, .color = white},
            noktus::Vertex3D{.position = {-0.5f + offset, 1, 0.5f}, .color = white}, noktus::Vertex3D{.position = {-1 + offset, 1, 0.5f}, .color = white}};
}

noktus::MeshDraw Draw(noktus::MeshId mesh, float x) {
    noktus::MeshDraw draw;
    draw.mesh = mesh;
    draw.key = kObject;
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

// Which quarters of the frame hold something, as a letter each.
std::array<char, 5> Quarters(noktus::Renderer &renderer) {
    std::uint32_t                   width = 0;
    std::uint32_t                   height = 0;
    const std::vector<std::uint8_t> pixels = noktus::ReadScreen(renderer, &width, &height);
    std::array<char, 5>             out = {};
    for (std::uint32_t quarter = 0; quarter < 4; quarter++) {
        const std::uint8_t *pixel = pixels.data() + (static_cast<std::size_t>(240) * width + width * (quarter * 2 + 1) / 8) * 4;
        out[quarter] = pixel[0] > 64 ? 'W' : '.';
    }
    return out;
}

void Expect(noktus::Renderer &renderer, const char *what, const char *wanted) {
    const auto got = Quarters(renderer);
    const bool passed = std::string_view(got.data()) == wanted;
    std::printf("%s: %s, wanted %s\n", what, got.data(), wanted);
    g_failures += passed ? 0 : 1;
}

void Tick(noktus::Renderer &renderer, const noktus::MeshDraw &draw, const noktus::Camera &camera = {kIdentity, kIdentity}) {
    renderer.BeginTick();
    renderer.SetCamera(camera);
    renderer.Draw(draw);
    renderer.EndTick();
}

// The whole frame, showing a texture.
void Show(noktus::Renderer &renderer, noktus::TextureId texture, std::uint32_t width, std::uint32_t height, float shift = 0) {
    const noktus::Color                   white = {1, 1, 1, 1};
    const float                           w = static_cast<float>(width);
    const float                           h = static_cast<float>(height);
    const float                           left = shift;
    const float                           right = 640 + shift;
    const std::array<noktus::Vertex2D, 4> quad = {noktus::Vertex2D{.x = left, .y = 0, .u = 0, .v = 0, .color = white}, noktus::Vertex2D{.x = right, .y = 0, .u = w, .v = 0, .color = white},
                                                  noktus::Vertex2D{.x = right, .y = 480, .u = w, .v = h, .color = white}, noktus::Vertex2D{.x = left, .y = 480, .u = 0, .v = h, .color = white}};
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

} // namespace

int main() {
    TestWindow         window;
    noktus::VulkanHost host = window.Host();
    host.clear_color = {0, 0, 0, 1};
    {
        auto                  renderer = noktus::CreateVulkanRenderer(host);
        const auto            quad = Quad();
        const noktus::MeshId  mesh = renderer->CreateMesh(quad, kIndices);

        renderer->DrawBetweenTicks(0.5f); // before any tick: nothing to draw, and no harm

        // An object moves.
        Tick(*renderer, Draw(mesh, 0));
        Tick(*renderer, Draw(mesh, 1));
        Expect(*renderer, "the last tick", "..W.");
        renderer->DrawBetweenTicks(0.5f);
        Expect(*renderer, "halfway", ".W..");
        renderer->DrawBetweenTicks(0);
        Expect(*renderer, "at the tick before", "W...");
        renderer->DrawBetweenTicks(1);
        Expect(*renderer, "at the last tick", "..W.");

        // What doesn't move.
        noktus::MeshDraw still = Draw(mesh, 0);
        Tick(*renderer, still);
        still.transform = At(1);
        still.still = true;
        Tick(*renderer, still);
        renderer->DrawBetweenTicks(0.5f);
        Expect(*renderer, "still", "..W.");

        noktus::MeshDraw jump = Draw(mesh, 0);
        Tick(*renderer, jump);
        jump.transform = At(1);
        jump.jump_distance = 0.5f;
        Tick(*renderer, jump);
        renderer->DrawBetweenTicks(0.5f);
        Expect(*renderer, "a jump", "..W.");

        Tick(*renderer, Draw(mesh, 0));
        renderer->BeginTick();
        renderer->CutMotion();
        renderer->Draw(Draw(mesh, 1));
        renderer->EndTick();
        renderer->DrawBetweenTicks(0.5f);
        Expect(*renderer, "after a cut", "..W.");

        // A camera moves, and a camera cut leaves the objects moving.
        Tick(*renderer, Draw(mesh, 0), {At(0), kIdentity});
        Tick(*renderer, Draw(mesh, 0), {At(1), kIdentity});
        Expect(*renderer, "seen from a moved camera", "..W.");
        renderer->DrawBetweenTicks(0.5f);
        Expect(*renderer, "the camera halfway", ".W..");

        // The camera is already where it ends up, half a frame along; the object is on its way there from 0 to 1.
        Tick(*renderer, Draw(mesh, 0), {At(0), kIdentity});
        renderer->BeginTick();
        renderer->SetCamera({At(0.5f), kIdentity});
        renderer->CutCameraMotion();
        renderer->Draw(Draw(mesh, 1));
        renderer->EndTick();
        Expect(*renderer, "a camera cut's tick", "...W");
        renderer->DrawBetweenTicks(0.5f);
        Expect(*renderer, "after a camera cut, its object moving", "..W.");

        // A sprite tested against the scene goes with the camera; one drawn over everything doesn't.
        const auto sprite = [&](noktus::Layer2D layer, noktus::DepthTest test) {
            const noktus::Color                   white = {1, 1, 1, 1};
            const std::array<noktus::Vertex2D, 4> corners = {noktus::Vertex2D{.x = 320, .y = 0, .depth = 0.5f, .color = white}, noktus::Vertex2D{.x = 480, .y = 0, .depth = 0.5f, .color = white},
                                                             noktus::Vertex2D{.x = 480, .y = 480, .depth = 0.5f, .color = white}, noktus::Vertex2D{.x = 320, .y = 480, .depth = 0.5f, .color = white}};
            noktus::Draw2D                        draw;
            draw.vertices = corners;
            draw.layer = layer;
            draw.material.fogged = false;
            draw.material.lit = false;
            draw.material.depth_test = test;
            draw.material.depth_write = false;
            renderer->Draw(draw);
        };
        noktus::MeshDraw away = Draw(mesh, 0);
        away.key = noktus::ObjectKey::None;
        away.transform = At(-9); // only here to say which camera the sprite stands under
        for (const float x : {0.0f, 1.0f}) {
            renderer->BeginTick();
            renderer->SetCamera({At(x), kIdentity});
            renderer->Draw(away);
            sprite(noktus::Layer2D::World, noktus::DepthTest::NearerOrEqual);
            renderer->EndTick();
        }
        Expect(*renderer, "a sprite in its tick", "..W.");
        renderer->DrawBetweenTicks(0.5f);
        Expect(*renderer, "a sprite carried back halfway", ".W..");
        for (const float x : {0.0f, 1.0f}) {
            renderer->BeginTick();
            renderer->SetCamera({At(x), kIdentity});
            renderer->Draw(away);
            sprite(noktus::Layer2D::Ui, noktus::DepthTest::Always);
            renderer->EndTick();
        }
        renderer->DrawBetweenTicks(0.5f);
        Expect(*renderer, "a sprite over everything stays", "..W.");

        // A cut forgets what was drawn in several places, and a frame drawn after it doesn't bring that back.
        noktus::MeshDraw place = Draw(mesh, 0);
        place.jump_distance = 200;
        renderer->BeginTick();
        renderer->SetCamera({kIdentity, kIdentity});
        renderer->Draw(place);
        place.transform = At(1);
        renderer->Draw(place);
        renderer->EndTick();
        place.transform = At(0);
        renderer->BeginTick();
        renderer->CutMotion();
        renderer->Draw(place);
        renderer->EndTick();
        renderer->DrawBetweenTicks(0.5f);
        // Further than a place of something drawn in several may step in a tick, so this only moves if it's an ordinary object again.
        place.transform = At(50);
        renderer->BeginTick();
        renderer->Draw(place);
        renderer->EndTick();
        renderer->DrawBetweenTicks(0.015f);
        Expect(*renderer, "moving again after a cut", ".W..");

        // A posed mesh moves between its poses, and holds the tick's pose for what's drawn next.
        const auto left = Quad(0);
        const auto right = Quad(1);
        renderer->BeginTick();
        renderer->SetCamera({kIdentity, kIdentity});
        renderer->UpdateMesh(mesh, 0, left);
        renderer->Draw(Draw(mesh, 0));
        renderer->EndTick();
        renderer->BeginTick();
        renderer->UpdateMesh(mesh, 0, right);
        renderer->Draw(Draw(mesh, 0));
        renderer->EndTick();
        renderer->DrawBetweenTicks(0.5f);
        Expect(*renderer, "a pose halfway", ".W..");
        renderer->BeginTick();
        noktus::MeshDraw unmatched = Draw(mesh, 0);
        unmatched.key = noktus::ObjectKey::None;
        renderer->Draw(unmatched);
        renderer->EndTick();
        Expect(*renderer, "the next tick keeps the pose", "..W.");

        // Rewritten during a tick, each draw between ticks still gets its own version.
        renderer->BeginTick();
        renderer->UpdateMesh(mesh, 0, left);
        renderer->Draw(unmatched);
        renderer->UpdateMesh(mesh, 0, right);
        renderer->Draw(unmatched);
        renderer->EndTick();
        renderer->DrawBetweenTicks(1);
        Expect(*renderer, "each rewrite in its place", "W.W.");
        renderer->UpdateMesh(mesh, 0, left);

        // Cloth: vertices of a draw's own.
        noktus::MeshDraw cloth = Draw(noktus::MeshId::None, 0);
        cloth.vertices_move = true;
        renderer->BeginTick();
        renderer->Draw(left, kIndices, cloth);
        renderer->EndTick();
        renderer->BeginTick();
        renderer->Draw(right, kIndices, cloth);
        renderer->EndTick();
        renderer->DrawBetweenTicks(0.5f);
        Expect(*renderer, "vertices halfway", ".W..");

        // A copy within a texture happens once, however many frames are drawn.
        constexpr std::array<std::uint8_t, 16> sheet = {255, 255, 255, 255, 0, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0, 255};
        const noktus::TextureId                sliding = renderer->CreateTexture({.width = 4, .height = 1});
        renderer->UpdateTexture(sliding, 0, {0, 0, 4, 1}, sheet);
        renderer->BeginTick();
        renderer->Blit(sliding, {0, 0, 3, 1}, sliding, {1, 0, 3, 1}, noktus::Filter::Nearest);
        Show(*renderer, sliding, 4, 1);
        renderer->EndTick();
        Expect(*renderer, "copied in its tick", "WW..");
        renderer->DrawBetweenTicks(0.5f);
        renderer->DrawBetweenTicks(0.5f);
        Expect(*renderer, "not copied again", "WW..");

        // An update too.
        constexpr std::array<std::uint8_t, 4> black = {0, 0, 0, 255};
        constexpr std::array<std::uint8_t, 4> white = {255, 255, 255, 255};
        const noktus::TextureId               updated = renderer->CreateTexture({.width = 4, .height = 1});
        renderer->UpdateTexture(updated, 0, {0, 0, 4, 1}, sheet);
        renderer->BeginTick();
        renderer->UpdateTexture(updated, 0, {0, 0, 1, 1}, black);
        renderer->UpdateTexture(updated, 0, {3, 0, 1, 1}, white);
        Show(*renderer, updated, 4, 1);
        renderer->EndTick();
        renderer->UpdateTexture(updated, 0, {3, 0, 1, 1}, black);
        renderer->DrawBetweenTicks(1);
        Expect(*renderer, "an update isn't made again", "....");

        // Written to from a frame's picture, a plain texture's stand-in keeps the rest of it.
        const noktus::TextureId painted = renderer->CreateTexture({.width = 4, .height = 1});
        constexpr std::array<std::uint8_t, 16> all_white = {255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255};
        renderer->UpdateTexture(painted, 0, {0, 0, 4, 1}, all_white);
        renderer->BeginTick();
        renderer->Clear({0, 0, 0, 1}, true, 0.0f, false);
        renderer->Blit(noktus::TextureId::None, {0, 0, 1, 1}, painted, {0, 0, 1, 1}, noktus::Filter::Nearest);
        Show(*renderer, painted, 4, 1);
        renderer->EndTick();
        Expect(*renderer, "a plain texture written from the frame", ".WWW");
        renderer->DrawBetweenTicks(1);
        Expect(*renderer, "and its stand-in", ".WWW");

        // The same at twice the detail: its stand-in keeps the rest of it at its own size.
        const noktus::TextureId   detailed = renderer->CreateTexture({.width = 8, .height = 2, .logical_width = 4, .logical_height = 1});
        std::vector<std::uint8_t> detailed_white(std::size_t{8} * 2 * 4, 255);
        renderer->UpdateTexture(detailed, 0, {0, 0, 8, 2}, detailed_white);
        renderer->BeginTick();
        renderer->Clear({0, 0, 0, 1}, true, 0.0f, false);
        renderer->Blit(noktus::TextureId::None, {0, 0, 1, 1}, detailed, {0, 0, 1, 1}, noktus::Filter::Nearest);
        Show(*renderer, detailed, 4, 1);
        renderer->EndTick();
        Expect(*renderer, "a texture at twice the detail written from the frame", ".WWW");
        renderer->DrawBetweenTicks(1);
        Expect(*renderer, "and its stand-in", ".WWW");

        // Destroyed after the tick, a texture stays for frames drawn from it.
        const noktus::TextureId gone = renderer->CreateTexture({.width = 4, .height = 1});
        renderer->UpdateTexture(gone, 0, {0, 0, 4, 1}, sheet);
        renderer->BeginTick();
        Show(*renderer, gone, 4, 1);
        renderer->EndTick();
        renderer->DestroyTexture(gone);
        renderer->DrawBetweenTicks(1);
        Expect(*renderer, "a texture destroyed since", "W...");
        const noktus::MeshId gone_mesh = renderer->CreateMesh(quad, kIndices);
        Tick(*renderer, Draw(gone_mesh, 0));
        renderer->DestroyMesh(gone_mesh);
        renderer->DrawBetweenTicks(1);
        Expect(*renderer, "a mesh destroyed since", "W...");

        // Destroyed during the tick that drew it, it has to last until the next tick has ended.
        const noktus::TextureId gone_early = renderer->CreateTexture({.width = 4, .height = 1});
        renderer->UpdateTexture(gone_early, 0, {0, 0, 4, 1}, sheet);
        renderer->BeginTick();
        Show(*renderer, gone_early, 4, 1);
        renderer->DestroyTexture(gone_early);
        renderer->EndTick();
        renderer->DrawBetweenTicks(1);
        Expect(*renderer, "a texture destroyed in its tick", "W...");
        const noktus::MeshId gone_early_mesh = renderer->CreateMesh(quad, kIndices);
        renderer->BeginTick();
        renderer->Draw(Draw(gone_early_mesh, 0));
        renderer->DestroyMesh(gone_early_mesh);
        renderer->EndTick();
        renderer->DrawBetweenTicks(1);
        Expect(*renderer, "a mesh destroyed in its tick", "W...");

        // A surface: what's drawn to it between ticks is the frame's own, and a later tick finds what the last tick left there.
        const noktus::SurfaceId surface = renderer->Surface({.width = 640, .height = 480});
        Tick(*renderer, Draw(mesh, 0));
        renderer->BeginTick();
        renderer->DrawTo(surface);
        renderer->Clear({0, 0, 0, 1}, true, 0.0f, false);
        renderer->Draw(Draw(mesh, 1));
        renderer->DrawTo(noktus::SurfaceId::None);
        Show(*renderer, renderer->SurfaceTexture(surface), 640, 480);
        renderer->EndTick();
        Expect(*renderer, "through a surface", "..W.");
        renderer->DrawBetweenTicks(0.5f);
        Expect(*renderer, "through a surface, halfway", ".W..");
        renderer->BeginTick();
        Show(*renderer, renderer->SurfaceTexture(surface), 640, 480);
        renderer->EndTick();
        Expect(*renderer, "the surface kept the tick's picture", "..W.");

        // A copy into a surface a frame has drawn to happens in its place, or what's drawn would end up over it.
        const noktus::SurfaceId   layered = renderer->Surface({.width = 640, .height = 480});
        const noktus::TextureId   cover = renderer->CreateTexture({.width = 640, .height = 480});
        const std::vector<std::uint8_t> black_sheet = [] {
            std::vector<std::uint8_t> pixels(std::size_t{640} * 480 * 4, 0);
            for (std::size_t i = 3; i < pixels.size(); i += 4) {
                pixels[i] = 255;
            }
            return pixels;
        }();
        renderer->UpdateTexture(cover, 0, {0, 0, 640, 480}, black_sheet);
        renderer->BeginTick();
        renderer->DrawTo(layered);
        renderer->Draw(Draw(mesh, 0));
        renderer->DrawTo(noktus::SurfaceId::None);
        renderer->Blit(cover, {0, 0, 640, 480}, renderer->SurfaceTexture(layered), {0, 0, 640, 480}, noktus::Filter::Nearest);
        Show(*renderer, renderer->SurfaceTexture(layered), 640, 480);
        renderer->EndTick();
        Expect(*renderer, "covered by a copy", "....");
        renderer->DrawBetweenTicks(1);
        Expect(*renderer, "still covered between ticks", "....");

        // A grab of the frame is taken again from the frame being drawn.
        const noktus::SurfaceId grabbed = renderer->Surface({.width = 640, .height = 480, .follows_window = true});
        Tick(*renderer, Draw(mesh, 0));
        renderer->BeginTick();
        renderer->Draw(Draw(mesh, 1));
        renderer->GrabScreen(grabbed);
        renderer->Clear({0, 0, 0, 1}, true, 0.0f, false);
        Show(*renderer, renderer->SurfaceTexture(grabbed), 640, 480);
        renderer->EndTick();
        Expect(*renderer, "through a grab", "..W.");
        renderer->DrawBetweenTicks(0.5f);
        Expect(*renderer, "through a grab, halfway", ".W..");
        renderer->BeginTick();
        Show(*renderer, renderer->SurfaceTexture(grabbed), 640, 480);
        renderer->EndTick();
        Expect(*renderer, "the grab kept the tick's picture", "..W.");

        // The last frame is the tick's, not a frame drawn since.
        Tick(*renderer, Draw(mesh, 0));
        Tick(*renderer, Draw(mesh, 1));
        renderer->DrawBetweenTicks(0.5f);
        renderer->BeginTick();
        Show(*renderer, renderer->LastFrame(), 640, 480);
        renderer->EndTick();
        Expect(*renderer, "the last frame is the tick's", "..W.");

        // A feedback effect builds on the picture its tick saw, so a frame between ticks shows that one step on, not two. Each pass here moves the picture along a quarter.
        Tick(*renderer, Draw(mesh, 0));
        Expect(*renderer, "the start of a trail", "W...");
        renderer->BeginTick();
        Show(*renderer, renderer->LastFrame(), 640, 480, 160);
        renderer->EndTick();
        Expect(*renderer, "a trail, one step on", ".W..");
        renderer->DrawBetweenTicks(1);
        Expect(*renderer, "a trail between ticks, still one step on", ".W..");

        // The last frame is for reading.
        renderer->BeginTick();
        Show(*renderer, renderer->LastFrame(), 640, 480);
        renderer->Blit(noktus::TextureId::None, {0, 0, 640, 480}, renderer->LastFrame(), {0, 0, 640, 480}, noktus::Filter::Nearest);
        bool refused = false;
        try {
            renderer->DrawTo(static_cast<noktus::SurfaceId>(renderer->LastFrame()));
        } catch (const std::invalid_argument &) {
            refused = true;
        }
        renderer->EndTick();
        std::printf("drawing to the last frame: %s\n", refused ? "refused" : "allowed");
        g_failures += refused ? 0 : 1;

        std::printf("dropped draws: %llu\n", static_cast<unsigned long long>(renderer->DroppedDraws()));
        g_failures += renderer->DroppedDraws() == 0 ? 0 : 1;
    }
    std::puts(g_failures == 0 ? "display frames: passed" : "display frames: FAILED");
    return g_failures == 0 ? 0 : 1;
}
