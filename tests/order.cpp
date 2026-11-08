#include <cstdint>
#include <cstdio>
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

void Mesh(Tick &tick, DrawClass draw_class, bool depth_write = true, bool writes_color = true) {
    Tick::MeshRecord record;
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

} // namespace

int main() {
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
