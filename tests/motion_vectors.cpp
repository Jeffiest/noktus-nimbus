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

        // A pose: the mesh rewritten each tick, as a character's body is, a tenth of clip space further right.
        const noktus::MeshId posed = renderer->CreateMesh(Quad(0.5f, 0.5f), kIndices);
        noktus::MeshDraw     body = Solid(posed);
        body.key = static_cast<noktus::ObjectKey>(11);
        renderer->BeginTick();
        renderer->UpdateMesh(posed, 0, Quad(0.5f, 0.5f));
        renderer->Draw(body);
        renderer->EndTick();
        renderer->BeginTick();
        renderer->UpdateMesh(posed, 0, right);
        renderer->Draw(body);
        renderer->EndTick();
        picture = noktus::ReadMotion(*renderer);
        centre = At(picture, 330, 240);
        std::printf("       posed: %.4f %.4f\n", centre.x, centre.y);
        Check("a pose says where it was", Near(centre.x, -0.05f) && Near(centre.y, 0.0f));
        noktus::ReadMoment(*renderer, 0.5f, &width, &height);
        centre = At(noktus::ReadMotion(*renderer), 330, 240);
        std::printf("       posed, halfway after the end: %.4f\n", centre.x);
        Check("and between ticks too", Near(centre.x, 0.025f));
        // A pose that stops: drawn with no new pose, the mesh moves from where the frame before (halfway) drew it to where the pose left it, and then
        // stands still.
        renderer->BeginTick();
        renderer->Draw(body);
        renderer->EndTick();
        const float stopping = At(noktus::ReadMotion(*renderer), 330, 240).x;
        renderer->BeginTick();
        renderer->Draw(body);
        renderer->EndTick();
        const float stopped = At(noktus::ReadMotion(*renderer), 330, 240).x;
        std::printf("       a pose stopping: %.4f, then %.4f\n", stopping, stopped);
        Check("a pose that stops arrives, then stands still", Near(stopping, -0.025f) && stopped == 0.0f);
        // Drawn before the tick poses it, it's where the frame before left it, and after, where the pose moved it from.
        std::array<noktus::Vertex3D, 4> further = right;
        for (noktus::Vertex3D &vertex : further) {
            vertex.position.x += 0.1f;
        }
        noktus::MeshDraw other = Solid(mesh);
        other.key = static_cast<noktus::ObjectKey>(12);
        renderer->BeginTick();
        renderer->Draw(body);
        renderer->UpdateMesh(posed, 0, further);
        renderer->EndTick();
        Check("drawn before the tick poses it, it stands still", At(noktus::ReadMotion(*renderer), 330, 240).x == 0.0f);
        // Written outside a tick, as the renderer does at once when unpaced, long after its last pose: it moves once, then stands still.
        for (int i = 0; i < 3; i++) {
            renderer->BeginTick();
            renderer->Draw(body);
            renderer->EndTick();
        }
        std::array<noktus::Vertex3D, 4> outside = further;
        for (noktus::Vertex3D &vertex : outside) {
            vertex.position.x += 0.1f;
        }
        renderer->UpdateMesh(posed, 0, outside);
        renderer->BeginTick();
        renderer->Draw(body);
        renderer->EndTick();
        const float written = At(noktus::ReadMotion(*renderer), 400, 240).x;
        renderer->BeginTick();
        renderer->Draw(body);
        renderer->EndTick();
        const float standing = At(noktus::ReadMotion(*renderer), 400, 240).x;
        std::printf("       written outside a tick: %.4f, then %.4f\n", written, standing);
        Check("written outside a tick, it moves once, then stands still", Near(written, -0.05f) && standing == 0.0f);
        renderer->BeginTick();
        renderer->Draw(still);
        renderer->EndTick();
        Check("a mesh never posed stands still", At(noktus::ReadMotion(*renderer), 320, 240).x == 0.0f);

        // A skinned mesh posed on the GPU, its one joint a tenth of clip space further right each tick: as a pose given as vertices.
        const auto                       rest = Quad(0.5f, 0.5f);
        const std::array<noktus::SkinWeights, 4> weights = [] {
            std::array<noktus::SkinWeights, 4> all{};
            for (noktus::SkinWeights &weight : all) {
                weight.weights[0] = 1.0f;
            }
            return all;
        }();
        const std::array<noktus::Mat4, 1> bind = {kIdentity};
        const noktus::MeshId              skinned = renderer->CreateSkinnedMesh(rest, kIndices, weights, bind);
        noktus::MeshDraw                  figure = Solid(skinned);
        figure.key = static_cast<noktus::ObjectKey>(13);
        figure.vertices_move = true;
        const auto pose = [&](float x) {
            const std::array<noktus::Mat4, 1> joint = {At(x)};
            renderer->BeginTick();
            renderer->PoseMesh(skinned, joint);
            renderer->Draw(figure);
            renderer->EndTick();
        };
        pose(0.0f);
        pose(0.1f);
        centre = At(noktus::ReadMotion(*renderer), 330, 240);
        std::printf("       skinned: %.4f %.4f\n", centre.x, centre.y);
        Check("a skinned pose says where it was", Near(centre.x, -0.05f) && Near(centre.y, 0.0f));
        noktus::ReadMoment(*renderer, 0.5f, &width, &height);
        centre = At(noktus::ReadMotion(*renderer), 330, 240);
        std::printf("       skinned, halfway after the end: %.4f\n", centre.x);
        Check("and between ticks too", Near(centre.x, 0.025f));
        renderer->BeginTick();
        renderer->Draw(figure);
        renderer->EndTick();
        const float skinned_stopping = At(noktus::ReadMotion(*renderer), 330, 240).x;
        renderer->BeginTick();
        renderer->Draw(figure);
        renderer->EndTick();
        const float skinned_stopped = At(noktus::ReadMotion(*renderer), 330, 240).x;
        std::printf("       a skinned pose stopping: %.4f, then %.4f\n", skinned_stopping, skinned_stopped);
        Check("a skinned pose that stops arrives, then stands still", Near(skinned_stopping, -0.025f) && skinned_stopped == 0.0f);

        // A sprite in the scene, standing still in the world: the game places it where each tick's camera sees it, a tenth of the picture further right
        // once the camera has moved, so it was where the camera before saw it. Left of the quad, so only the sprite says so.
        const auto sprite = [&](float left) {
            const noktus::Color                   white = {1, 1, 1, 1};
            const std::array<noktus::Vertex2D, 4> corners = {noktus::Vertex2D{.x = left, .y = 200, .depth = 0.9f, .color = white},
                                                             noktus::Vertex2D{.x = left + 60, .y = 200, .depth = 0.9f, .color = white},
                                                             noktus::Vertex2D{.x = left + 60, .y = 280, .depth = 0.9f, .color = white},
                                                             noktus::Vertex2D{.x = left, .y = 280, .depth = 0.9f, .color = white}};
            noktus::Draw2D draw;
            draw.vertices = corners;
            draw.layer = noktus::Layer2D::World;
            draw.material.lit = false;
            draw.material.fogged = false;
            draw.material.depth_test = noktus::DepthTest::NearerOrEqual;
            draw.material.depth_write = true;
            renderer->Draw(draw);
        };
        renderer->SetCamera({kIdentity, kIdentity});
        renderer->BeginTick();
        renderer->Draw(still);
        sprite(40);
        renderer->EndTick();
        renderer->SetCamera({At(0.2f), kIdentity});
        renderer->BeginTick();
        renderer->Draw(still);
        sprite(104);
        renderer->EndTick();
        const Pixel seen = At(noktus::ReadMotion(*renderer), 130, 240);
        noktus::ReadMoment(*renderer, 0.5f, &width, &height);
        const Pixel halfway = At(noktus::ReadMotion(*renderer), 110, 240);
        std::printf("       a sprite in the scene: %.4f %.4f, halfway after the end %.4f\n", seen.x, seen.y, halfway.x);
        Check("a sprite in the scene was where the camera before saw it", Near(seen.x, -0.1f) && Near(seen.y, 0.0f) && seen.reactive == 0.0f);
        Check("and between ticks, where the frame before drew it", Near(halfway.x, 0.05f));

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

        // A see-through surface that's solid in places (a face over a head) is a surface like any other there: it says where it was, and its history
        // counts. Its texture is solid on the left and half clear on the right; it moves a twentieth of the picture on its own, over the still quad.
        const noktus::TextureId               half = renderer->CreateTexture({.name = "half solid", .width = 2, .height = 1});
        const std::array<std::uint8_t, 8>     half_pixels = {255, 255, 255, 255, 255, 255, 255, 128};
        renderer->UpdateTexture(half, 0, {0, 0, 2, 1}, half_pixels);
        std::array<noktus::Vertex3D, 4>       face = Quad(0.25f, 0.75f);
        const std::array<std::array<float, 2>, 4> face_uv = {{{0, 0}, {1, 0}, {1, 1}, {0, 1}}};
        for (std::size_t i = 0; i < face.size(); i++) {
            face[i].u = face_uv[i][0];
            face[i].v = face_uv[i][1];
        }
        noktus::MeshDraw face_draw = Solid(renderer->CreateMesh(face, kIndices));
        face_draw.key = static_cast<noktus::ObjectKey>(13);
        face_draw.material.blend = noktus::Blend::Alpha;
        face_draw.material.albedo = half;
        face_draw.material.filter = noktus::Filter::Nearest;
        renderer->SetCamera({kIdentity, kIdentity});
        renderer->BeginTick();
        renderer->Draw(still);
        renderer->Draw(face_draw);
        renderer->EndTick();
        face_draw.transform = At(0.1f);
        renderer->BeginTick();
        renderer->Draw(still);
        renderer->Draw(face_draw);
        renderer->EndTick();
        picture = noktus::ReadMotion(*renderer);
        const Pixel solid_part = At(picture, 335, 240);
        const Pixel clear_part = At(picture, 380, 240);
        std::printf("       half solid: solid %.4f reactive %.2f, half clear %.4f reactive %.2f\n", solid_part.x, solid_part.reactive, clear_part.x, clear_part.reactive);
        Check("where a see-through surface is solid, it says where it was and its history counts", Near(solid_part.x, -0.05f) && solid_part.reactive == 0.0f);
        Check("where it's half clear, what's seen through keeps its motion, its history counting less", clear_part.x == 0.0f && clear_part.reactive > 0.4f);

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

        // The sky writes no depth, a decal's rule, but nothing under it said where it was: under a camera moving a fifth of the screen, it says so
        // itself, or anti-aliasing would take the sky as standing still and smear it.
        noktus::MeshDraw sky = Solid(mesh);
        sky.material.depth_write = false;
        renderer->SetCamera({kIdentity, kIdentity});
        renderer->BeginTick();
        renderer->SetPass(noktus::Pass::Sky);
        renderer->Draw(sky);
        renderer->EndTick();
        renderer->SetCamera({At(0.2f), kIdentity});
        renderer->BeginTick();
        renderer->SetPass(noktus::Pass::Sky);
        renderer->Draw(sky);
        renderer->EndTick();
        const Pixel sky_seen = At(noktus::ReadMotion(*renderer), 320, 240);
        std::printf("       the sky: %.4f\n", sky_seen.x);
        Check("the sky says where it was, though it writes no depth", Near(sky_seen.x, -0.1f));
        renderer->SetPass(noktus::Pass::Screen);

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
    // The motion view: what's shown, and read back, is the motion as colour. Moved a tenth of the picture left, the quad was to the right of where it is,
    // which is hue a half turn round, cyan, at full brightness; where nothing moved, black.
    host.motion_view = true;
    {
        auto                   renderer = noktus::CreateVulkanRenderer(host);
        const noktus::MeshDraw still = Solid(renderer->CreateMesh(Quad(0.5f, 0.5f), kIndices));
        renderer->SetCamera({kIdentity, kIdentity});
        renderer->BeginTick();
        renderer->Draw(still);
        renderer->EndTick();
        renderer->SetCamera({At(0.2f), kIdentity});
        renderer->BeginTick();
        renderer->Draw(still);
        renderer->EndTick();
        std::uint32_t                   width = 0;
        std::uint32_t                   height = 0;
        const std::vector<std::uint8_t> shown = noktus::ReadScreen(*renderer, &width, &height);
        const auto                      rgb = [&](std::uint32_t x, std::uint32_t y) {
            const std::size_t at = (static_cast<std::size_t>(y) * width + x) * 4;
            return std::array<int, 3>{shown[at], shown[at + 1], shown[at + 2]};
        };
        const std::array<int, 3> moved = rgb(320, 240);
        const std::array<int, 3> still_there = rgb(10, 10);
        std::printf("       the motion view: moved %d %d %d, still %d %d %d\n", moved[0], moved[1], moved[2], still_there[0], still_there[1], still_there[2]);
        Check("the motion view shows a move as its colour", width == 640 && moved[0] < 8 && moved[1] > 247 && moved[2] > 247);
        Check("and no move as black", still_there[0] < 8 && still_there[1] < 8 && still_there[2] < 8);
    }
    std::printf("motion vectors: %s\n", g_failures == 0 ? "passed" : "FAILED");
    return g_failures == 0 ? 0 : 1;
}
