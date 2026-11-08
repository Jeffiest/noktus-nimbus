#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <vector>

#include "order.hpp"

// The order a tick is played in: the world's opaque meshes first within each stretch of the screen, nothing past a fence.
namespace {

using noktus::DrawClass;
using noktus::Tick;

int g_failures = 0;

void Check(const char *what, bool passed) {
    std::printf("%s %s\n", passed ? "ok    " : "FAILED", what);
    g_failures += passed ? 0 : 1;
}

void Mesh(Tick &tick, DrawClass draw_class, bool depth_write = true, bool writes_color = true, float nearness = 0.0f) {
    Tick::MeshRecord record;
    record.nearness = nearness;
    record.classed.draw_class = draw_class;
    record.draw.material.depth_write = depth_write;
    record.draw.material.writes_color = writes_color;
    tick.meshes.push_back(record);
    tick.Record(Tick::Mesh{static_cast<std::uint32_t>(tick.meshes.size() - 1)}, noktus::Pass::Ground);
}

void Flat(Tick &tick, DrawClass draw_class) {
    Tick::FlatRecord record;
    record.classed.draw_class = draw_class;
    tick.flats.push_back(record);
    tick.Record(Tick::Flat{static_cast<std::uint32_t>(tick.flats.size() - 1)}, noktus::Pass::Ground);
}

std::vector<std::uint32_t> Order(const Tick &tick) {
    noktus::OrderPlan plan;
    return plan.Plan(tick);
}

noktus::Mat4 Identity() {
    return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
}

bool Near(float a, float b) {
    return std::fabs(a - b) < 1e-4f;
}

} // namespace

int main() {
    {
        noktus::Bounds box;
        box.Add({1.0f, -1.0f, -1.0f});
        box.Add({2.0f, 1.0f, 1.0f});
        Check("a box beside the eye is as near as its nearest face", Near(noktus::Nearness(Identity(), box), 1.0f));
        noktus::Mat4 moved = Identity();
        moved[12] = -4.0f; // to x -3 to -2
        moved[13] = 3.0f;  // and y 2 to 4
        Check("placed by its matrix, from its nearest corner region", Near(noktus::Nearness(moved, box), std::sqrt(2.0f * 2.0f + 2.0f * 2.0f)));
        noktus::Mat4 turned = {0, 0, -1, 0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1}; // x to -z
        Check("turned, it's measured where it's turned to", Near(noktus::Nearness(turned, box), 1.0f));
        noktus::Bounds around;
        around.Add({-1.0f, -1.0f, -1.0f});
        around.Add({1.0f, 1.0f, 1.0f});
        Check("a box around the eye is as near as can be", noktus::Nearness(Identity(), around) == 0.0f);
        Check("nothing is never near", std::isinf(noktus::Nearness(Identity(), noktus::Bounds{})));
        noktus::Mat4 broken = Identity();
        broken[0] = std::numeric_limits<float>::quiet_NaN();
        Check("a broken matrix is never near, so sorting stays sound", std::isinf(noktus::Nearness(broken, box)));
        noktus::Mat4 flattening = Identity();
        flattening[11] = 1.0f; // w = z + 1: a point at z 1 halves
        noktus::Bounds far;
        far.Add({4.0f, -1.0f, 1.0f});
        far.Add({6.0f, 1.0f, 1.0f});
        Check("a projecting matrix divides by its w", Near(noktus::Nearness(flattening, far), std::sqrt(2.0f * 2.0f + 0.5f * 0.5f))); // x 2 to 3, z 0.5
        noktus::Bounds grown = far;
        noktus::Bounds more;
        more.Add({-9.0f, 0.0f, 0.0f});
        grown.Merge(more);
        grown.Merge(noktus::Bounds{});
        Check("a box grows to take in another, and an empty one changes nothing", grown.low.x == -9.0f && grown.high.x == 6.0f && grown.low.z == 0.0f && grown.high.z == 1.0f);
        std::vector<noktus::Vertex3D> points(2);
        points[0].position = {3.0f, 0.0f, 0.0f};
        points[1].position = {-1.0f, 5.0f, 2.0f};
        const noktus::Bounds of = noktus::BoundsOf(points);
        Check("a mesh's box holds its points", of.low.x == -1.0f && of.high.x == 3.0f && of.low.y == 0.0f && of.high.y == 5.0f && of.low.z == 0.0f && of.high.z == 2.0f);
    }
    {
        Tick tick;
        Mesh(tick, DrawClass::Opaque, true, true, 5.0f);      // 0
        Mesh(tick, DrawClass::Transparent, true, true, 0.0f); // 1
        Mesh(tick, DrawClass::Cutout, true, true, 1.0f);      // 2
        Mesh(tick, DrawClass::Opaque, true, true, 3.0f);      // 3
        Mesh(tick, DrawClass::Opaque, true, true, 3.0f);      // 4
        Check("the world's opaque meshes go nearest first, equals in the game's order, then its cutouts", Order(tick) == std::vector<std::uint32_t>{3, 4, 0, 2, 1});
    }
    {
        Tick tick;
        Mesh(tick, DrawClass::Cutout, true, true, 9.0f); // 0
        Mesh(tick, DrawClass::Opaque, true, true, 7.0f); // 1
        Mesh(tick, DrawClass::Cutout, true, true, 1.0f); // 2
        Mesh(tick, DrawClass::Opaque, true, true, std::numeric_limits<float>::infinity()); // 3
        Check("cutouts keep the game's order however near, after every opaque mesh, and one never near goes last", Order(tick) == std::vector<std::uint32_t>{1, 3, 0, 2});
    }
    {
        Tick tick;
        Mesh(tick, DrawClass::Transparent); // 0
        Mesh(tick, DrawClass::Opaque);      // 1
        Mesh(tick, DrawClass::Decal, false); // 2
        Mesh(tick, DrawClass::Cutout);      // 3
        Check("opaque and cutout meshes go first, in the game's order, then the rest in theirs", Order(tick) == std::vector<std::uint32_t>{1, 3, 0, 2});
    }
    {
        Tick tick;
        Mesh(tick, DrawClass::Transparent);  // 0
        Mesh(tick, DrawClass::ShadowVolume); // 1
        Mesh(tick, DrawClass::Opaque);       // 2
        Flat(tick, DrawClass::Screen);       // 3
        Mesh(tick, DrawClass::Opaque);       // 4
        Check("nothing moves past a shadow volume or a draw over the frame", Order(tick) == std::vector<std::uint32_t>{0, 1, 2, 3, 4});
    }
    {
        Tick tick;
        Mesh(tick, DrawClass::Effect);                   // 0
        tick.Record(Tick::GrabScreen{}, noktus::Pass::Water); // 1
        Mesh(tick, DrawClass::Opaque);                   // 2
        tick.Record(Tick::UpdateTexture{}, noktus::Pass::Water); // 3
        Mesh(tick, DrawClass::Effect);                   // 4
        Mesh(tick, DrawClass::Opaque);                   // 5
        Check("nor past a grab or an update", Order(tick) == std::vector<std::uint32_t>{0, 1, 2, 3, 5, 4});
    }
    {
        Tick tick;
        Mesh(tick, DrawClass::Transparent);                      // 0
        tick.Record(Tick::DrawTo{static_cast<noktus::TextureId>(7)}, noktus::Pass::DepthOfField); // 1
        Mesh(tick, DrawClass::Transparent);                      // 2
        Mesh(tick, DrawClass::Opaque);                           // 3
        Mesh(tick, DrawClass::Opaque, false);                    // 4
        Check("on a surface nothing moves, and an opaque mesh writing no depth never does", Order(tick) == std::vector<std::uint32_t>{0, 1, 2, 3, 4});
    }
    {
        Tick tick;
        Mesh(tick, DrawClass::Transparent, true, false); // 0: a mask, writing depth alone
        Mesh(tick, DrawClass::Opaque);                   // 1
        tick.Record(Tick::ReadDepth{}, noktus::Pass::LensFlare); // 2
        Mesh(tick, DrawClass::Opaque);                   // 3
        Flat(tick, DrawClass::Interface);                // 4
        Mesh(tick, DrawClass::Opaque);                   // 5
        tick.Record(Tick::Blit{}, noktus::Pass::Effects); // 6
        Mesh(tick, DrawClass::Opaque);                   // 7
        Check("nor past a mask, a depth read, the interface or a copy", Order(tick) == std::vector<std::uint32_t>{0, 1, 2, 3, 4, 5, 6, 7});
    }
    {
        Tick             tick;
        Tick::MeshRecord menu;
        menu.classed.draw_class = DrawClass::Opaque;
        menu.interface_target = true;
        Mesh(tick, DrawClass::Transparent); // 0
        tick.meshes.push_back(menu);
        tick.Record(Tick::Mesh{1}, noktus::Pass::Menu); // 1: the interface's own
        Mesh(tick, DrawClass::Opaque);      // 2
        tick.Record(Tick::Clear{}, noktus::Pass::Sky); // 3
        Mesh(tick, DrawClass::Transparent); // 4
        Mesh(tick, DrawClass::Opaque);      // 5 in the sky's pass below
        tick.passes.back() = noktus::Pass::Sky;
        Check("nor past the interface's own meshes, and the sky's own never move", Order(tick) == std::vector<std::uint32_t>{0, 1, 2, 3, 4, 5});
    }
    std::puts(g_failures == 0 ? "order: passed" : "order: FAILED");
    return g_failures == 0 ? 0 : 1;
}
