#include "order.hpp"

#include <variant>

namespace noktus {

namespace {

bool Fencing(const Classed &classed, const Material &material, bool interface_target, bool interface_depth) {
    const bool mask = !material.writes_color && material.depth_write;
    return classed.draw_class == DrawClass::ShadowVolume || classed.draw_class == DrawClass::Screen || classed.draw_class == DrawClass::Interface || interface_target ||
           interface_depth || mask;
}

bool Movable(const Tick::MeshRecord &record, bool on_screen) {
    const Material &material = record.draw.material;
    return on_screen && (record.classed.draw_class == DrawClass::Opaque || record.classed.draw_class == DrawClass::Cutout) && !record.interface_target &&
           !record.interface_depth && material.depth_test != DepthTest::Always && material.depth_test != DepthTest::Never && material.depth_write;
}

} // namespace

const std::vector<std::uint32_t> &OrderPlan::Plan(const Tick &tick) {
    std::vector<std::uint32_t> &order = order_;
    std::vector<std::uint32_t> &moved = moved_;
    std::vector<std::uint32_t> &rest = rest_;
    order.clear();
    moved.clear();
    rest.clear();
    order.reserve(tick.commands.size());
    const auto close = [&] {
        order.insert(order.end(), moved.begin(), moved.end());
        order.insert(order.end(), rest.begin(), rest.end());
        moved.clear();
        rest.clear();
    };
    bool on_screen = true; // a tick starts on the screen
    for (std::uint32_t i = 0; i < tick.commands.size(); i++) {
        const Tick::Command &command = tick.commands[i];
        bool                 fence = true;
        bool                 movable = false;
        // The sky stays first: a cutout's soft edge blends with what's behind it, which has to be there already.
        const bool sky = tick.passes[i] == Pass::Sky;
        if (const auto *mesh = std::get_if<Tick::Mesh>(&command)) {
            const Tick::MeshRecord &record = tick.meshes[mesh->index];
            movable = !sky && Movable(record, on_screen);
            fence = sky || (!movable && Fencing(record.classed, record.draw.material, record.interface_target, record.interface_depth));
        } else if (const auto *flat = std::get_if<Tick::Flat>(&command)) {
            const Tick::FlatRecord &record = tick.flats[flat->index];
            fence = sky || Fencing(record.classed, record.material, record.interface_target, record.interface_depth);
        } else if (const auto *draw_to = std::get_if<Tick::DrawTo>(&command)) {
            on_screen = draw_to->target == TextureId::None;
        }
        if (movable) {
            moved.push_back(i);
        } else if (fence) {
            close();
            order.push_back(i);
        } else {
            rest.push_back(i);
        }
    }
    close();
    return order;
}

} // namespace noktus
