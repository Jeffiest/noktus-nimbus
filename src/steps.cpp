#include "steps.hpp"

#include <algorithm>
#include <variant>

namespace noktus {

namespace {

void Add(Tick::StepUse &use, TextureId texture) {
    if (texture != TextureId::None) {
        use.textures.push_back(texture);
    }
}

void Tidy(Tick::StepUse &use) {
    std::ranges::sort(use.textures);
    const auto [first, last] = std::ranges::unique(use.textures);
    use.textures.erase(first, last);
}

} // namespace

void DeclareUses(const Tick &tick, Tick::StepRecord &step, const std::function<bool(TextureId)> &shares_screen_depth) {
    step.reads = {};
    step.writes = {};
    TextureId  target = step.target;
    const auto colour = [&](Tick::StepUse &use) {
        if (target == TextureId::None) {
            use.screen = true;
        } else {
            Add(use, target);
        }
    };
    // A target's depth: the screen's, or a surface's own, which is part of the surface.
    const auto depth = [&](Tick::StepUse &use) {
        if (target == TextureId::None || shares_screen_depth(target)) {
            use.screen_depth = true;
        } else {
            Add(use, target);
        }
    };
    // A draw into the interface's own target, or against the interface's own depth, touches neither the screen's colour nor its depth.
    const auto drawn = [&](const Material &material, bool interface_target, bool interface_depth) {
        Add(step.reads, material.albedo);
        const bool on_interface = interface_target && target == TextureId::None;
        const bool own_depth = (interface_target || interface_depth) && target == TextureId::None;
        if (material.depth_test != DepthTest::Always && !own_depth) {
            depth(step.reads);
        }
        if ((material.depth_write || material.shadow_volume != ShadowVolume::None) && !own_depth) {
            depth(step.writes);
        }
        if (material.writes_color && !on_interface) {
            colour(step.writes);
            if (material.blend != Blend::Opaque) {
                colour(step.reads); // blending mixes with what's there
            }
        }
    };
    for (std::uint32_t i = step.first; i < step.end && i < tick.commands.size(); i++) {
        const Tick::Command &command = tick.commands[i];
        if (const auto *draw_to = std::get_if<Tick::DrawTo>(&command)) {
            target = draw_to->target;
        } else if (const auto *clear = std::get_if<Tick::Clear>(&command)) {
            if (clear->clear_color) {
                colour(step.writes);
            }
            if (clear->clear_depth && !(clear->interface_depth && target == TextureId::None)) {
                depth(step.writes);
            }
        } else if (const auto *shadows = std::get_if<Tick::ClearShadowVolumes>(&command)) {
            if (!(shadows->interface_depth && target == TextureId::None)) {
                depth(step.writes);
            }
        } else if (const auto *mesh = std::get_if<Tick::Mesh>(&command)) {
            const Tick::MeshRecord &record = tick.meshes[mesh->index];
            if (!record.draw.shadow_only) { // never drawn on anything
                drawn(record.draw.material, record.interface_target, record.interface_depth);
            }
        } else if (const auto *flat = std::get_if<Tick::Flat>(&command)) {
            const Tick::FlatRecord &record = tick.flats[flat->index];
            drawn(record.material, record.interface_target, record.interface_depth);
        } else if (const auto *update = std::get_if<Tick::UpdateTexture>(&command)) {
            Add(step.writes, update->texture);
        } else if (const auto *blit = std::get_if<Tick::Blit>(&command)) {
            if (blit->from == TextureId::None) {
                step.reads.screen = true;
            }
            Add(step.reads, blit->from);
            if (blit->to == TextureId::None) {
                step.writes.screen = true;
            }
            Add(step.writes, blit->to);
        } else if (const auto *grab = std::get_if<Tick::GrabScreen>(&command)) {
            step.reads.screen = true;
            Add(step.writes, grab->surface);
        } else if (std::holds_alternative<Tick::CopySceneDepth>(command)) {
            step.reads.screen_depth = true;
            Add(step.writes, target);
        } else if (std::holds_alternative<Tick::ReadDepth>(command)) {
            step.reads.screen_depth = true;
        } else if (std::holds_alternative<Tick::ApplyFocus>(command) || std::holds_alternative<Tick::ApplyHeat>(command)) {
            // Only ever on the screen: what's drawn there so far, and its depth, laid back on it.
            step.reads.screen = step.reads.screen_depth = step.writes.screen = true;
        } else if (std::holds_alternative<Tick::DrawFires>(command)) {
            step.reads.screen_depth = step.writes.screen = true; // light added to the screen, hidden by its depth
        } else if (std::holds_alternative<Tick::DrawGlows>(command)) {
            step.reads.screen_depth = true; // into an image of their own, which bloom adds at the finish
        } else if (std::holds_alternative<Tick::EndLinear>(command)) {
            step.reads.screen = step.writes.screen = true; // finished in place
        }
    }
    Tidy(step.reads);
    Tidy(step.writes);
}

} // namespace noktus
