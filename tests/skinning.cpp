#include <array>
#include <cmath>
#include <cstdio>
#include <vector>

#include "test_window.hpp"

// Skinned meshes posed on the GPU: at rest until posed, moved by their joints, what weights leave below 1 kept at rest, posed more than once in a
// tick, and between ticks turned at their joints rather than sliding straight; and morph targets weighed, blending between ticks.
namespace {

constexpr noktus::Mat4      kIdentity = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
constexpr noktus::ObjectKey kObject = static_cast<noktus::ObjectKey>(1);
constexpr float             kPi = 3.14159265358979f;

int g_failures = 0;

noktus::Mat4 Translate(float x, float y) {
    noktus::Mat4 m = kIdentity;
    m[12] = x;
    m[13] = y;
    return m;
}

// Turned about z, then moved to (x, y).
noktus::Mat4 Turn(float angle, float x, float y) {
    noktus::Mat4 m = Translate(x, y);
    m[0] = std::cos(angle);
    m[1] = std::sin(angle);
    m[4] = -std::sin(angle);
    m[5] = std::cos(angle);
    return m;
}

noktus::Mat4 Multiply(const noktus::Mat4 &a, const noktus::Mat4 &b) {
    noktus::Mat4 out{};
    for (std::size_t column = 0; column < 4; column++) {
        for (std::size_t row = 0; row < 4; row++) {
            for (std::size_t k = 0; k < 4; k++) {
                out[column * 4 + row] += a[k * 4 + row] * b[column * 4 + k];
            }
        }
    }
    return out;
}

// A bar along x in clip space, 0.1 high: from 0 to 0.25 carried by joint 0 at the origin, its end at 0.5 by joint 1, bound at 0.25. Its last
// vertices carry `last` of joint 1 alone, the rest left at rest.
struct Bar {
    std::vector<noktus::Vertex3D>    vertices;
    std::vector<std::uint32_t>       indices;
    std::vector<noktus::SkinWeights> weights;
};

Bar MakeBar(float last = 1.0f) {
    Bar                 bar;
    const noktus::Color white = {1, 1, 1, 1};
    for (const float x : {0.0f, 0.25f, 0.5f}) {
        for (const float y : {-0.05f, 0.05f}) {
            bar.vertices.push_back({.position = {x, y, 0.5f}, .normal = {0, 0, -1}, .color = white});
            noktus::SkinWeights weights;
            if (x < 0.4f) {
                weights.weights[0] = 1.0f;
            } else {
                weights.joints[0] = 1;
                weights.weights[0] = last;
            }
            bar.weights.push_back(weights);
        }
    }
    bar.indices = {0, 2, 3, 0, 3, 1, 2, 4, 5, 2, 5, 3};
    return bar;
}

noktus::MeshDraw Draw(noktus::MeshId mesh, float x = 0.0f) {
    noktus::MeshDraw draw;
    draw.mesh = mesh;
    draw.key = kObject;
    draw.transform = Translate(x, 0.0f);
    draw.local = draw.projection = kIdentity;
    draw.vertices_move = true;
    draw.material.lit = false;
    draw.material.fogged = false;
    draw.material.depth_test = noktus::DepthTest::Always;
    draw.material.depth_write = false;
    draw.vertex_colors = true;
    draw.index_count = 12;
    return draw;
}

// Whether the picture holds something at a point of clip space.
bool Lit(noktus::Renderer &renderer, float x, float y) {
    std::uint32_t                   width = 0;
    std::uint32_t                   height = 0;
    const std::vector<std::uint8_t> pixels = noktus::ReadScreen(renderer, &width, &height);
    const auto                      column = static_cast<std::size_t>((x + 1.0f) * 0.5f * static_cast<float>(width));
    const auto                      row = static_cast<std::size_t>((y + 1.0f) * 0.5f * static_cast<float>(height));
    return pixels[(row * width + column) * 4] > 64;
}

void Expect(noktus::Renderer &renderer, const char *what, float x, float y, bool wanted) {
    const bool got = Lit(renderer, x, y);
    std::printf("%s: %s, wanted %s\n", what, got ? "drawn" : "empty", wanted ? "drawn" : "empty");
    g_failures += got == wanted ? 0 : 1;
}

void Tick(noktus::Renderer &renderer, const std::vector<noktus::Mat4> &joints, noktus::MeshId mesh) {
    renderer.BeginTick();
    renderer.SetCamera({kIdentity, kIdentity});
    renderer.PoseMesh(mesh, joints);
    renderer.Draw(Draw(mesh));
    renderer.EndTick();
}

} // namespace

int main() {
    TestWindow         window;
    noktus::VulkanHost host = window.Host();
    host.clear_color = {0, 0, 0, 1};
    {
        auto                            renderer = noktus::CreateVulkanRenderer(host);
        const Bar                       bar = MakeBar();
        const std::array<noktus::Mat4, 2> binds = {kIdentity, Translate(-0.25f, 0.0f)};
        const noktus::MeshId            mesh = renderer->CreateSkinnedMesh(bar.vertices, bar.indices, bar.weights, binds);
        if (mesh == noktus::MeshId::None) {
            std::puts("skinning: the mesh wasn't made");
            return 1;
        }

        // Refused: weights for another number of vertices, a joint it hasn't.
        std::vector<noktus::SkinWeights> stray = bar.weights;
        stray[0].joints[0] = 2;
        g_failures += renderer->CreateSkinnedMesh(bar.vertices, bar.indices, std::span(bar.weights).first(2), binds) == noktus::MeshId::None ? 0 : 1;
        g_failures += renderer->CreateSkinnedMesh(bar.vertices, bar.indices, stray, binds) == noktus::MeshId::None ? 0 : 1;

        // Until posed, at rest.
        renderer->BeginTick();
        renderer->SetCamera({kIdentity, kIdentity});
        renderer->Draw(Draw(mesh));
        renderer->EndTick();
        Expect(*renderer, "at rest, its end", 0.45f, 0.0f, true);

        // Its end turned up a quarter about joint 1: it stands at (0.25, 0.25), and nothing is left where it lay.
        const std::vector<noktus::Mat4> straight = {kIdentity, Translate(0.25f, 0.0f)};
        const std::vector<noktus::Mat4> bent = {kIdentity, Turn(kPi / 2, 0.25f, 0.0f)};
        Tick(*renderer, bent, mesh);
        Expect(*renderer, "bent, where its end lay", 0.45f, 0.0f, false);
        Expect(*renderer, "bent, its end turned up", 0.25f, 0.2f, true);
        Expect(*renderer, "bent, its start", 0.1f, 0.0f, true);

        // A pose with the wrong number of joints is ignored.
        renderer->BeginTick();
        renderer->SetCamera({kIdentity, kIdentity});
        renderer->PoseMesh(mesh, std::span(straight).first(1));
        renderer->Draw(Draw(mesh));
        renderer->EndTick();
        Expect(*renderer, "a pose of one joint ignored", 0.25f, 0.2f, true);

        // Posed twice in a tick, each draw shows the pose before it.
        renderer->BeginTick();
        renderer->SetCamera({kIdentity, kIdentity});
        renderer->PoseMesh(mesh, straight);
        renderer->Draw(Draw(mesh, -0.75f));
        renderer->PoseMesh(mesh, bent);
        renderer->Draw(Draw(mesh));
        renderer->EndTick();
        Expect(*renderer, "posed twice, the first lies flat", -0.3f, 0.0f, true);
        Expect(*renderer, "posed twice, the first isn't bent", -0.5f, 0.2f, false);
        Expect(*renderer, "posed twice, the second is bent", 0.25f, 0.2f, true);

        // Between a flat pose and a bent one, the end turns about joint 1, keeping its length: halfway it reaches 0.25 from the joint at 45
        // degrees, where its two places blended straight would reach only 0.18.
        Tick(*renderer, straight, mesh);
        Tick(*renderer, bent, mesh);
        renderer->DrawBetweenTicks(0.5f);
        const float half = kPi / 4;
        Expect(*renderer, "halfway, keeping its length", 0.25f + 0.22f * std::cos(half), 0.22f * std::sin(half), true);
        Expect(*renderer, "halfway, no longer", 0.25f + 0.29f * std::cos(half), 0.29f * std::sin(half), false);
        renderer->DrawBetweenTicks(1.0f);
        Expect(*renderer, "at the last tick", 0.25f, 0.2f, true);

        // Drawn after a frame between ticks posed it halfway, the next tick without a pose of its own finds the last tick's pose.
        renderer->DrawBetweenTicks(0.5f);
        renderer->BeginTick();
        renderer->SetCamera({kIdentity, kIdentity});
        noktus::MeshDraw unmatched = Draw(mesh);
        unmatched.key = noktus::ObjectKey::None;
        renderer->Draw(unmatched);
        renderer->EndTick();
        Expect(*renderer, "the next tick keeps the pose", 0.25f, 0.2f, true);
        Expect(*renderer, "and not the one halfway", 0.25f + 0.22f * std::cos(half), 0.22f * std::sin(half), false);

        // Posed twice in a tick, each draw keeps its own pose in the frames between ticks too.
        renderer->BeginTick();
        renderer->SetCamera({kIdentity, kIdentity});
        renderer->PoseMesh(mesh, straight);
        renderer->Draw(Draw(mesh, -0.75f));
        renderer->PoseMesh(mesh, bent);
        renderer->Draw(Draw(mesh));
        renderer->EndTick();
        renderer->DrawBetweenTicks(1.0f);
        Expect(*renderer, "between ticks, the first lies flat", -0.3f, 0.0f, true);
        Expect(*renderer, "between ticks, the second is bent", 0.25f, 0.2f, true);

        // Posed between ticks, at once: the next tick draws it so.
        const noktus::MeshId between = renderer->CreateSkinnedMesh(bar.vertices, bar.indices, bar.weights, binds);
        renderer->PoseMesh(between, bent);
        renderer->BeginTick();
        renderer->SetCamera({kIdentity, kIdentity});
        renderer->Draw(Draw(between));
        renderer->EndTick();
        Expect(*renderer, "posed between ticks", 0.25f, 0.2f, true);

        // A chain: joint 1 the child of joint 0. The whole bar swung a quarter turn about joint 0 swings rigidly between ticks: halfway its end
        // reaches 0.47 along 45 degrees, where joint 1 moved straight between its two places would leave it short, at 0.43.
        const std::array<std::int32_t, 2> parents = {-1, 0};
        const noktus::MeshId              chain = renderer->CreateSkinnedMesh(bar.vertices, bar.indices, bar.weights, binds, parents);
        const noktus::Mat4                swing = Turn(kPi / 2, 0.0f, 0.0f);
        Tick(*renderer, straight, chain);
        Tick(*renderer, {swing, Multiply(swing, Translate(0.25f, 0.0f))}, chain);
        renderer->DrawBetweenTicks(0.5f);
        Expect(*renderer, "a chain halfway, its end where it reaches", 0.47f * std::cos(half), 0.47f * std::sin(half), true);
        Expect(*renderer, "a chain halfway, no longer", 0.54f * std::cos(half), 0.54f * std::sin(half), false);
        const std::array<std::int32_t, 2> backwards = {1, -1};
        g_failures += renderer->CreateSkinnedMesh(bar.vertices, bar.indices, bar.weights, binds, backwards) == noktus::MeshId::None ? 0 : 1;

        // Half its end's weight on joint 1, the other half left at rest: joint 1 lifted by 0.4 lifts it by 0.2.
        const Bar            half_bar = MakeBar(0.5f);
        const noktus::MeshId halved = renderer->CreateSkinnedMesh(half_bar.vertices, half_bar.indices, half_bar.weights, binds);
        Tick(*renderer, {kIdentity, Translate(0.25f, 0.4f)}, halved);
        Expect(*renderer, "half weighted, lifted by half", 0.48f, 0.19f, true);
        Expect(*renderer, "half weighted, not lifted whole", 0.48f, 0.39f, false);

        // Morph targets (MorphMesh): a small square at the origin, all of it carried by one joint at rest, with two targets, one lifting it by
        // 0.4, one moving it right by 0.4.
        const noktus::Color              white = {1, 1, 1, 1};
        std::vector<noktus::Vertex3D>    square;
        std::vector<noktus::SkinWeights> whole;
        for (const float x : {-0.05f, 0.05f}) {
            for (const float y : {-0.05f, 0.05f}) {
                square.push_back({.position = {x, y, 0.5f}, .normal = {0, 0, -1}, .color = white});
                noktus::SkinWeights weights;
                weights.weights[0] = 1.0f;
                whole.push_back(weights);
            }
        }
        const std::vector<std::uint32_t> corners = {0, 2, 3, 0, 3, 1};
        const std::array<noktus::Mat4, 1> one = {kIdentity};
        const noktus::MeshId              morphed = renderer->CreateSkinnedMesh(square, corners, whole, one);
        std::vector<noktus::Vec3>         offsets;
        for (int target = 0; target < 2; target++) {
            for (std::size_t v = 0; v < square.size(); v++) {
                offsets.push_back(target == 0 ? noktus::Vec3{0.0f, 0.4f, 0.0f} : noktus::Vec3{0.4f, 0.0f, 0.0f});
            }
        }
        const auto pose = [&](std::vector<noktus::MorphWeight> morphs) {
            renderer->BeginTick();
            renderer->SetCamera({kIdentity, kIdentity});
            renderer->PoseMesh(morphed, one, morphs);
            noktus::MeshDraw draw = Draw(morphed);
            draw.index_count = 6;
            renderer->Draw(draw);
            renderer->EndTick();
        };
        renderer->MorphMesh(morphed, std::span(offsets).first(3), 2); // not a set a vertex for each target: ignored
        pose({{0, 1.0f}});
        Expect(*renderer, "targets refused, a pose naming one ignored", 0.0f, 0.0f, true);
        renderer->MorphMesh(morphed, offsets, 2);
        pose({{0, 1.0f}});
        Expect(*renderer, "a target taken whole, lifted", 0.0f, 0.4f, true);
        Expect(*renderer, "a target taken whole, not at rest", 0.0f, 0.0f, false);
        pose({{0, 0.5f}, {1, 0.5f}});
        Expect(*renderer, "two by halves, between them", 0.2f, 0.2f, true);
        pose({{2, 1.0f}});
        Expect(*renderer, "a target it hasn't, ignored", 0.2f, 0.2f, true);
        pose({});
        Expect(*renderer, "none weighed, at rest", 0.0f, 0.0f, true);
        // Between a tick lifting it and one moving it right, the weights blend: halfway, between the two.
        pose({{0, 1.0f}});
        pose({{1, 1.0f}});
        renderer->DrawBetweenTicks(0.5f);
        Expect(*renderer, "halfway between two targets, between them", 0.2f, 0.2f, true);
        Expect(*renderer, "halfway, not at the last", 0.4f, 0.0f, false);
        renderer->DrawBetweenTicks(1.0f);
        Expect(*renderer, "at the last tick, moved right", 0.4f, 0.0f, true);
    }
    std::puts(g_failures == 0 ? "skinning: passed" : "skinning: FAILED");
    return g_failures == 0 ? 0 : 1;
}
