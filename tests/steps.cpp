#include <cstdint>
#include <cstdio>
#include <vector>

#include "steps.hpp"

// What a step reads and writes, found from its commands.
namespace {

using noktus::TextureId;
using noktus::Tick;

int g_failures = 0;

void Check(const char *what, bool passed) {
    std::printf("%s %s\n", passed ? "ok    " : "FAILED", what);
    g_failures += passed ? 0 : 1;
}

void Mesh(Tick &tick, TextureId albedo, noktus::DepthTest test, bool depth_write) {
    Tick::MeshRecord record;
    record.draw.material.albedo = albedo;
    record.draw.material.depth_test = test;
    record.draw.material.depth_write = depth_write;
    tick.meshes.push_back(record);
    tick.Record(Tick::Mesh{static_cast<std::uint32_t>(tick.meshes.size() - 1)}, noktus::Pass::Water);
}

std::vector<TextureId> Ids(std::initializer_list<std::uint32_t> ids) {
    std::vector<TextureId> out;
    for (const std::uint32_t id : ids) {
        out.push_back(TextureId{id});
    }
    return out;
}

} // namespace

int main() {
    const auto none_share = [](TextureId) { return false; };
    {
        // Water: the frame copied into its texture, the screen grabbed, a surface drawn from the grab, the water drawn back on the screen from that.
        Tick tick;
        tick.Record(Tick::Blit{TextureId::None, {}, TextureId{31}, {}}, noktus::Pass::Water);
        tick.Record(Tick::GrabScreen{TextureId{115}}, noktus::Pass::Water);
        tick.Record(Tick::DrawTo{TextureId{116}}, noktus::Pass::Water);
        tick.Record(Tick::Clear{{}, true, 0.0f, false, std::nullopt, false}, noktus::Pass::Water);
        Mesh(tick, TextureId{115}, noktus::DepthTest::Always, false);
        tick.Record(Tick::DrawTo{TextureId::None}, noktus::Pass::Water);
        Mesh(tick, TextureId{116}, noktus::DepthTest::NearerOrEqual, false);
        Tick::StepRecord step{.step = noktus::Step::Water, .first = 0, .end = static_cast<std::uint32_t>(tick.commands.size())};
        noktus::DeclareUses(tick, step, none_share);
        Check("water reads the screen, its depth and what it made", step.reads.screen && step.reads.screen_depth && step.reads.textures == Ids({115, 116}));
        Check("and writes its textures and the screen, not the screen's depth",
              step.writes.screen && !step.writes.screen_depth && step.writes.textures == Ids({31, 115, 116}));
    }
    {
        // Haze: a surface without depth of its own tests against the screen's.
        Tick tick;
        tick.Record(Tick::GrabScreen{TextureId{100}}, noktus::Pass::DepthOfField);
        tick.Record(Tick::DrawTo{TextureId{101}}, noktus::Pass::DepthOfField);
        Mesh(tick, TextureId{100}, noktus::DepthTest::NearerOrEqual, false);
        Tick::StepRecord step{.step = noktus::Step::Haze, .first = 0, .end = static_cast<std::uint32_t>(tick.commands.size())};
        noktus::DeclareUses(tick, step, [](TextureId id) { return id == TextureId{101}; });
        Check("depth tested on a surface sharing the screen's is the screen's", step.reads.screen_depth && step.writes.textures == Ids({100, 101}) && !step.writes.screen);
        noktus::DeclareUses(tick, step, none_share);
        Check("on a surface of its own, its own", !step.reads.screen_depth && step.reads.textures == Ids({100, 101}));
    }
    {
        // Depth reads, begun while drawing to a surface: only the screen's depth is read, and nothing written.
        Tick tick;
        tick.Record(Tick::ReadDepth{0, {}}, noktus::Pass::LensFlare);
        tick.Record(Tick::ReadDepth{1, {}}, noktus::Pass::LensFlare);
        Mesh(tick, TextureId::None, noktus::DepthTest::Always, false); // outside the step
        Tick::StepRecord step{.step = noktus::Step::DepthReads, .first = 0, .end = 2, .target = TextureId{5}};
        noktus::DeclareUses(tick, step, none_share);
        Check("depth reads read the screen's depth alone, and only the step's commands count",
              step.reads == Tick::StepUse{.screen = false, .screen_depth = true, .textures = {}} && step.writes == Tick::StepUse{});
    }
    {
        // Blending reads what it blends onto; a draw onto a surface sharing the screen's depth, with its clears and a shadow-volume clear there, touches the
        // screen's depth.
        Tick tick;
        tick.Record(Tick::DrawTo{TextureId{9}}, noktus::Pass::Effects);
        tick.Record(Tick::Clear{{}, true, 0.0f, true, std::nullopt, false}, noktus::Pass::Effects);
        tick.Record(Tick::ClearShadowVolumes{false}, noktus::Pass::Effects);
        Tick::MeshRecord glow;
        glow.draw.material.blend = noktus::Blend::Additive;
        glow.draw.material.depth_test = noktus::DepthTest::Always;
        tick.meshes.push_back(glow);
        tick.Record(Tick::Mesh{0}, noktus::Pass::Effects);
        Tick::StepRecord step{.step = noktus::Step::DepthOfField, .first = 0, .end = static_cast<std::uint32_t>(tick.commands.size())};
        noktus::DeclareUses(tick, step, [](TextureId id) { return id == TextureId{9}; });
        Check("a blend reads the surface it blends onto, and clears there write the screen's depth",
              step.reads.textures == Ids({9}) && !step.reads.screen && step.writes.screen_depth && step.writes.textures == Ids({9}));
    }
    {
        // Into the interface's own target, and against its own depth, neither the screen's colour nor depth is touched.
        Tick tick;
        Tick::MeshRecord menu;
        menu.interface_target = true;
        menu.draw.material.depth_test = noktus::DepthTest::NearerOrEqual;
        menu.draw.material.depth_write = true;
        tick.meshes.push_back(menu);
        tick.Record(Tick::Mesh{0}, noktus::Pass::Menu);
        tick.Record(Tick::ClearShadowVolumes{true}, noktus::Pass::Menu);
        Tick::StepRecord step{.step = noktus::Step::DepthOfField, .first = 0, .end = 2};
        noktus::DeclareUses(tick, step, none_share);
        Check("the interface's own target and depth aren't the screen's", step.reads == Tick::StepUse{} && step.writes == Tick::StepUse{});
    }
    std::printf("steps: %s\n", g_failures == 0 ? "passed" : "FAILED");
    return g_failures == 0 ? 0 : 1;
}
