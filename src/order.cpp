#include "order.hpp"

#include <algorithm>
#include <cmath>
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

void Bounds::Add(const Vec3 &point) {
    low = {std::min(low.x, point.x), std::min(low.y, point.y), std::min(low.z, point.z)};
    high = {std::max(high.x, point.x), std::max(high.y, point.y), std::max(high.z, point.z)};
}

void Bounds::Merge(const Bounds &other) {
    if (!other.Empty()) {
        Add(other.low);
        Add(other.high);
    }
}

Bounds BoundsOf(std::span<const Vertex3D> vertices) {
    Bounds bounds;
    for (const Vertex3D &vertex : vertices) {
        bounds.Add(vertex.position);
    }
    return bounds;
}

float Nearness(const Mat4 &eye_from_object, const Bounds &bounds) {
    if (bounds.Empty()) {
        return std::numeric_limits<float>::infinity();
    }
    Bounds eye;
    for (int corner = 0; corner < 8; corner++) {
        const float x = (corner & 1) != 0 ? bounds.high.x : bounds.low.x;
        const float y = (corner & 2) != 0 ? bounds.high.y : bounds.low.y;
        const float z = (corner & 4) != 0 ? bounds.high.z : bounds.low.z;
        const Mat4 &m = eye_from_object;
        const float w = m[3] * x + m[7] * y + m[11] * z + m[15];
        if (!(w > 0.0f)) {
            return 0.0f; // a projection that takes a corner past the eye: as near as can be
        }
        eye.Add({(m[0] * x + m[4] * y + m[8] * z + m[12]) / w, (m[1] * x + m[5] * y + m[9] * z + m[13]) / w, (m[2] * x + m[6] * y + m[10] * z + m[14]) / w});
    }
    const auto gap = [](float low, float high) { return std::max({low, -high, 0.0f}); };
    const float dx = gap(eye.low.x, eye.high.x);
    const float dy = gap(eye.low.y, eye.high.y);
    const float dz = gap(eye.low.z, eye.high.z);
    const float nearness = std::sqrt(dx * dx + dy * dy + dz * dz);
    return std::isnan(nearness) ? std::numeric_limits<float>::infinity() : nearness; // sorting needs every value comparable
}

const std::vector<std::uint32_t> &OrderPlan::Plan(const Tick &tick) {
    std::vector<std::uint32_t> &order = order_;
    std::vector<std::uint32_t> &moved = moved_;
    std::vector<std::uint32_t> &rest = rest_;
    order.clear();
    moved.clear();
    rest.clear();
    order.reserve(tick.commands.size());
    const auto close = [&] {
        // The opaque nearest first, so that what's behind is tested against depth already there rather than drawn and then covered; then the cutouts, in the game's
        // order, each soft edge blending with the finished solid world behind it. Equals keep the game's order.
        std::ranges::sort(moved, [&](std::uint32_t a, std::uint32_t b) {
            const Tick::MeshRecord &first = tick.meshes[std::get<Tick::Mesh>(tick.commands[a]).index];
            const Tick::MeshRecord &second = tick.meshes[std::get<Tick::Mesh>(tick.commands[b]).index];
            const bool              first_cutout = first.classed.draw_class == DrawClass::Cutout;
            const bool              second_cutout = second.classed.draw_class == DrawClass::Cutout;
            if (first_cutout != second_cutout) {
                return second_cutout;
            }
            if (first_cutout || first.nearness == second.nearness) {
                return a < b;
            }
            return first.nearness < second.nearness;
        });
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
