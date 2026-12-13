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
           !record.interface_depth && material.depth_test != DepthTest::Always && material.depth_test != DepthTest::Never && material.depth_write &&
           !record.draw.refracts; // water drawn from what's behind it reads the screen, so it stays where the game drew it
}

// A path's ground laid onto the ground under it (MeshDraw::path_map): it reads the depth there to find that ground.
bool LaidOnGround(const Tick &tick, std::uint32_t index) {
    const auto *mesh = std::get_if<Tick::Mesh>(&tick.commands[index]);
    return mesh != nullptr && tick.meshes[mesh->index].draw.path_map != TextureId::None;
}

// The ground pass's own solid draws (the world's ground and the parts placed on it, not its grass): what a path's ground is laid onto.
bool OwnGround(const Tick &tick, std::uint32_t index) {
    return tick.passes[index] == Pass::Ground && !tick.meshes[std::get<Tick::Mesh>(tick.commands[index]).index].grass;
}

DrawClass ClassOf(const Tick &tick, std::uint32_t index) {
    const Tick::Command &command = tick.commands[index];
    if (const auto *mesh = std::get_if<Tick::Mesh>(&command)) {
        return tick.meshes[mesh->index].classed.draw_class;
    }
    if (const auto *flat = std::get_if<Tick::Flat>(&command)) {
        return tick.flats[flat->index].classed.draw_class;
    }
    return DrawClass::Count;
}

// The passes whose blended draws are things in the world, sorted back to front. The world's own layers (its ground, sky and water, laid one over another on purpose)
// and the title's, opening's and attract's pictures keep the order they were made in.
bool SortedPass(const std::optional<Pass> &pass) {
    return pass == Pass::Characters || pass == Pass::MovingParts || pass == Pass::Effects || pass == Pass::Fishing;
}

// NaN reads as far: sorting needs every key comparable, whatever a record holds.
float DepthKey(const Tick &tick, std::uint32_t index) {
    const Tick::Command &command = tick.commands[index];
    float                key = 0.0f;
    if (const auto *mesh = std::get_if<Tick::Mesh>(&command)) {
        key = tick.meshes[mesh->index].depth_key;
    } else if (const auto *flat = std::get_if<Tick::Flat>(&command)) {
        key = tick.flats[flat->index].depth_key;
    }
    return std::isnan(key) ? 0.0f : key;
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

float CentreDepth(const Mat4 &m, const Bounds &bounds) {
    if (bounds.Empty()) {
        return 0.0f;
    }
    const float x = (bounds.low.x + bounds.high.x) * 0.5f;
    const float y = (bounds.low.y + bounds.high.y) * 0.5f;
    const float z = (bounds.low.z + bounds.high.z) * 0.5f;
    const float w = m[3] * x + m[7] * y + m[11] * z + m[15];
    if (!(w > 0.0f)) {
        return std::isnan(w) ? 0.0f : 1.0f;
    }
    const float depth = (m[2] * x + m[6] * y + m[10] * z + m[14]) / w;
    return std::isnan(depth) ? 0.0f : depth;
}

bool OutsideView(const Mat4 &m, const Bounds &bounds, float margin) {
    if (bounds.Empty() || !std::isfinite(margin)) {
        return false;
    }
    // Each corner's place against the clip volume's four sides and the eye's plane: a side it's past sets its bit; outside only where every corner shares one.
    unsigned shared = 0x1Fu;
    for (int corner = 0; corner < 8; corner++) {
        const float x = (corner & 1) != 0 ? bounds.high.x + margin : bounds.low.x - margin;
        const float y = (corner & 2) != 0 ? bounds.high.y + margin : bounds.low.y - margin;
        const float z = (corner & 4) != 0 ? bounds.high.z + margin : bounds.low.z - margin;
        const float cx = m[0] * x + m[4] * y + m[8] * z + m[12];
        const float cy = m[1] * x + m[5] * y + m[9] * z + m[13];
        const float cw = m[3] * x + m[7] * y + m[11] * z + m[15];
        if (!std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(cw)) {
            return false;
        }
        const unsigned past = (cx < -cw ? 1u : 0u) | (cx > cw ? 2u : 0u) | (cy < -cw ? 4u : 0u) | (cy > cw ? 8u : 0u) | (cw <= 0.0f ? 16u : 0u);
        shared &= past;
        if (shared == 0u) {
            return false;
        }
    }
    return shared != 0u;
}

const std::vector<std::uint32_t> &OrderPlan::Plan(const Tick &tick) {
    std::vector<std::uint32_t> &order = order_;
    std::vector<std::uint32_t> &moved = moved_;
    std::vector<std::uint32_t> &rest = rest_;
    std::vector<std::uint32_t> &blended = blended_;
    order.clear();
    moved.clear();
    rest.clear();
    order.reserve(tick.commands.size());
    bool       stretch_on_screen = true; // whether the stretch being gathered draws on the screen: a tick starts there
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
        // A path's ground finds the ground under it in the depth, laid onto whatever's there: drawn after the ground pass's solid draws, before the grass,
        // characters and all else that stands on it, so it isn't laid onto them. A stretch with none plays as it did.
        const bool laying = stretch_on_screen && std::ranges::any_of(rest, [&](std::uint32_t index) { return LaidOnGround(tick, index); });
        if (laying) {
            const auto others = std::ranges::stable_partition(moved, [&](std::uint32_t index) { return OwnGround(tick, index); });
            order.insert(order.end(), moved.begin(), others.begin());
            for (const std::uint32_t index : rest) {
                if (LaidOnGround(tick, index)) {
                    order.push_back(index);
                }
            }
            order.insert(order.end(), others.begin(), others.end());
            std::erase_if(rest, [&](std::uint32_t index) { return LaidOnGround(tick, index); });
        } else {
            order.insert(order.end(), moved.begin(), moved.end());
        }
        if (!stretch_on_screen) {
            order.insert(order.end(), rest.begin(), rest.end());
        } else {
            // Decals and the world's own layers, in the game's order, then what blends in the world back to front, effects among the rest, so a glow behind a
            // see-through surface is seen through it.
            blended.clear();
            for (const std::uint32_t index : rest) {
                const DrawClass draw_class = ClassOf(tick, index);
                if (SortedPass(tick.passes[index]) && (draw_class == DrawClass::Transparent || draw_class == DrawClass::Effect)) {
                    blended.push_back(index);
                } else {
                    order.push_back(index);
                }
            }
            std::ranges::sort(blended, [&](std::uint32_t a, std::uint32_t b) {
                const float depth_a = DepthKey(tick, a);
                const float depth_b = DepthKey(tick, b);
                return depth_a != depth_b ? depth_a < depth_b : a < b; // far first, equals in the game's order
            });
            order.insert(order.end(), blended.begin(), blended.end());
        }
        moved.clear();
        rest.clear();
    };
    bool        on_screen = true; // a tick starts on the screen
    std::size_t next_step = 0;    // the first step not yet behind the command
    for (std::uint32_t i = 0; i < tick.commands.size(); i++) {
        const Tick::Command &command = tick.commands[i];
        bool                 fence = true;
        bool                 movable = false;
        // The sky stays first: a cutout's soft edge blends with what's behind it, which has to be there already.
        const bool sky = tick.passes[i] == Pass::Sky;
        if (const auto *mesh = std::get_if<Tick::Mesh>(&command)) {
            const Tick::MeshRecord &record = tick.meshes[mesh->index];
            movable = !sky && Movable(record, on_screen);
            fence = sky || record.draw.refracts || (!movable && Fencing(record.classed, record.draw.material, record.interface_target, record.interface_depth));
        } else if (const auto *flat = std::get_if<Tick::Flat>(&command)) {
            const Tick::FlatRecord &record = tick.flats[flat->index];
            fence = sky || Fencing(record.classed, record.material, record.interface_target, record.interface_depth);
        } else if (const auto *draw_to = std::get_if<Tick::DrawTo>(&command)) {
            on_screen = draw_to->target == TextureId::None;
        }
        // A step is played as the game gave it, as one: nothing moves into it, out of it or within it.
        while (next_step < tick.steps.size() && tick.steps[next_step].end <= i) {
            next_step++;
        }
        if (next_step < tick.steps.size() && tick.steps[next_step].first <= i && i < tick.steps[next_step].end) {
            movable = false;
            fence = true;
        }
        if (movable) {
            moved.push_back(i);
        } else if (fence) {
            close();
            order.push_back(i);
            stretch_on_screen = on_screen; // a stretch starts after a fence, where a change of target is one
        } else {
            rest.push_back(i);
        }
    }
    close();
    return order;
}

} // namespace noktus
