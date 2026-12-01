#include "model_clips.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <map>
#include <set>

#include "bytes.hpp"
#include "model_motion.hpp"

namespace noktus::convert {

using Json = nlohmann::json;

namespace {

// The most frames a scaled frame's keys may span, or a baked action may last, where every frame is sampled; past it a crafted file would
// take hours. The PAL disc's longest are 419 and 150 (measured 2026-11-28).
constexpr std::uint64_t kLongestSampled = 16384;

using Keys = std::optional<std::span<const MotionKey>>;

// Each animated frame's rotation, scale and translation keys; a later channel of the same frame and kind replaces an earlier, an empty one
// leaving none.
std::map<std::size_t, std::array<Keys, 3>> TransformKeys(std::span<const MotionChannel> channels) {
    std::map<std::size_t, std::array<Keys, 3>> animated;
    for (const MotionChannel &channel : channels) {
        if (channel.frame < 0 || channel.type < 0 || channel.type > 2) {
            continue;
        }
        Keys &keys = animated[static_cast<std::size_t>(channel.frame)][channel.type];
        keys = channel.keys.empty() ? Keys() : Keys(channel.keys);
    }
    return animated;
}

Matrix NodeMatrix(const Json &node) {
    const auto found = node.find("matrix");
    if (found == node.end() || !found->is_array()) {
        return Identity();
    }
    Matrix m{};
    for (std::size_t i = 0; i < 16; i++) {
        m[i] = static_cast<float>((*found)[i].get<double>());
    }
    return m;
}

Json FloatList(std::span<const float> values) {
    Json list = Json::array();
    for (const float value : values) {
        list.push_back(double(value));
    }
    return list;
}

bool ScaledAway(const Json &scale) {
    if (!scale.is_array()) {
        return false;
    }
    return std::ranges::any_of(scale, [](const Json &v) { return std::fabs(v.get<double>() - 1.0) > 1e-5; });
}

Vector3 Three(const std::vector<float> &v) {
    return {v[0], v[1], v[2]};
}

Quaternion Four(const std::vector<float> &v) {
    return {v[0], v[1], v[2], v[3]};
}

// The game's pose of a frame: its scale keys applied after its rotation keys, or after its authored basis.
Basis RetailBasis(const Basis &authored, Keys rotation, std::span<const MotionKey> scale, float frame) {
    const Basis rotated = rotation ? RotationBasis(Four(SampleTransform(*rotation, true, frame))) : authored;
    return Product(Diagonal(Three(SampleTransform(scale, false, frame))), rotated);
}

enum class Plan { Plain, Baked, Helper };

struct FramePlan {
    Plan        plan = Plan::Plain;
    std::string reason;
};

FramePlan PlanFrame(const Matrix &matrix, Keys rotation, Keys scale) {
    if (!scale) {
        return {};
    }
    const Basis   authored = BasisOf(matrix);
    const Basis   rest = RotationBasis(RotationAndScale(authored).first);
    std::uint64_t first = UINT64_MAX;
    std::uint64_t last = 0;
    for (const MotionKey &key : *scale) {
        first = std::min<std::uint64_t>(first, key.frame);
        last = std::max<std::uint64_t>(last, key.frame);
    }
    if (rotation) {
        for (const MotionKey &key : *rotation) {
            first = std::min<std::uint64_t>(first, key.frame);
            last = std::max<std::uint64_t>(last, key.frame);
        }
    }
    if (last - first > kLongestSampled) {
        Fail("a scaled frame's keys span {} frames, past the {} this reads", last - first, kLongestSampled);
    }
    bool          plain = true;
    float         worst = 0;
    std::uint64_t worst_frame = first;
    for (std::uint64_t frame = first; frame <= last; frame++) {
        const float at = static_cast<float>(frame);
        const Basis retail = RetailBasis(authored, rotation, *scale, at);
        const Basis r = rotation ? RotationBasis(Four(SampleTransform(*rotation, true, at))) : rest;
        if (Difference(retail, Product(r, Diagonal(Three(SampleTransform(*scale, false, at))))) > 1e-5f) {
            plain = false;
        }
        if (const float amount = Shear(retail); amount > worst) {
            worst = amount;
            worst_frame = frame;
        }
    }
    // Shear under a thousandth of the scale is dropped by baking again; the logged pose error covers it.
    if (worst > 1e-3f) {
        return {Plan::Helper, std::format("shear {:.3f} at source frame {}", worst, worst_frame)};
    }
    return {plain ? Plan::Plain : Plan::Baked, {}};
}

void DecomposeNode(GltfBuilder &gltf, std::size_t node) {
    Json &json = gltf.doc["nodes"][node];
    if (!json.contains("matrix") || !json["matrix"].is_array()) {
        return;
    }
    const Matrix     matrix = NodeMatrix(json);
    const Decomposed parts = Decompose(matrix);
    json.erase("matrix");
    json["translation"] = FloatList(parts.translation);
    json["rotation"] = FloatList(parts.rotation);
    json["scale"] = FloatList(parts.scale);
    gltf.authored[node] = matrix;
}

// One linear channel; one that never changes within the action needs one key.
void AddChannel(GltfBuilder &gltf, Json &samplers, Json &targets, std::size_t node, const char *path, const LocalKeys &all) {
    const bool        still = std::ranges::all_of(all, [&](const auto &key) { return key.second == all[0].second; });
    const std::size_t count = still ? 1 : all.size();
    const std::size_t width = all[0].second.size();
    std::vector<float> times;
    std::vector<float> values;
    for (std::size_t i = 0; i < count; i++) {
        times.push_back(static_cast<float>(all[i].first) / 30.0f);
        values.insert(values.end(), all[i].second.begin(), all[i].second.end());
    }
    const std::size_t input = gltf.AnimationAccessor(times, 1, true);
    const std::size_t output = gltf.AnimationAccessor(values, width, false);
    samplers.push_back({{"input", input}, {"output", output}, {"interpolation", "LINEAR"}});
    targets.push_back({{"sampler", samplers.size() - 1}, {"target", {{"node", node}, {"path", path}}}});
}

// The game's pose baked as glTF rotation and scale keys at every frame of the action.
std::pair<LocalKeys, LocalKeys> BakedKeys(GltfBuilder &gltf, const Matrix &matrix, Keys rotation, std::span<const MotionKey> scale, std::uint64_t start,
                                          std::uint64_t end) {
    const Basis               authored = BasisOf(matrix);
    LocalKeys                 rotations;
    LocalKeys                 scales;
    std::optional<Quaternion> previous;
    if (end - start > kLongestSampled) {
        Fail("an action of {} frames, past the {} this bakes", end - start, kLongestSampled);
    }
    for (std::uint64_t frame = start; frame <= end; frame++) {
        const Basis retail = RetailBasis(authored, rotation, scale, static_cast<float>(frame));
        auto [q, s] = RotationAndScale(retail);
        gltf.stats.baked_error = std::max(gltf.stats.baked_error, Difference(retail, Product(RotationBasis(q), Diagonal(s))));
        if (previous) {
            const Quaternion &p = *previous;
            float             dot = -0.0f;
            for (int i = 0; i < 4; i++) {
                dot += p[i] * q[i];
            }
            if (dot < 0) {
                for (float &value : q) {
                    value = -value;
                }
            }
            // The pose between baked keys, against the game's there.
            const Basis        between = RetailBasis(authored, rotation, scale, static_cast<float>(frame) - 0.5f);
            const std::vector<float> &last_scale = scales.back().second;
            Quaternion         blended = RetailSlerp(p, q, 0.5f);
            float              norm = -0.0f;
            for (const float value : blended) {
                norm += value * value;
            }
            norm = std::sqrt(norm);
            for (float &value : blended) {
                value /= norm;
            }
            const Vector3 middle = {(last_scale[0] + s[0]) * 0.5f, (last_scale[1] + s[1]) * 0.5f, (last_scale[2] + s[2]) * 0.5f};
            gltf.stats.baked_error = std::max(gltf.stats.baked_error, Difference(between, Product(RotationBasis(blended), Diagonal(middle))));
        }
        previous = q;
        rotations.emplace_back(frame - start, std::vector<float>(q.begin(), q.end()));
        scales.emplace_back(frame - start, std::vector<float>(s.begin(), s.end()));
    }
    return {std::move(rotations), std::move(scales)};
}

// A vertex channel's lane at a frame, linearly between the keys around it.
float SampleVertex(std::span<const MotionKey> keys, std::uint64_t time, std::size_t axis) {
    const std::size_t next = PartitionPoint(keys.size(), [&](std::size_t i) { return keys[i].frame <= time; });
    const MotionKey  &a = keys[next == 0 ? 0 : next - 1];
    const MotionKey  &b = keys[std::min(next, keys.size() - 1)];
    float             t = 0;
    if (b.frame != a.frame) {
        t = static_cast<float>(time > a.frame ? time - a.frame : 0) / static_cast<float>(std::uint64_t(b.frame) - a.frame);
        t = t < 0 ? 0 : (t > 1 ? 1 : t);
    }
    const float x = a.value[axis];
    const float y = b.value[axis];
    return x + (y - x) * t;
}

} // namespace

bool CompatibleMotion(std::span<const MotionChannel> channels, std::size_t frames) {
    return std::ranges::all_of(channels, [&](const MotionChannel &c) {
        const bool transform = (c.type >= 0 && c.type <= 2) || c.type == 12;
        return !transform || (c.frame >= 0 && static_cast<std::size_t>(c.frame) < frames);
    });
}

void PrepareMorphs(GltfBuilder &gltf, const Json &meshes, std::span<const MotionChannel> channels) {
    for (const Json &mesh : meshes) {
        const std::size_t frame = mesh.at("frame").get<std::size_t>();
        const Json       &node = gltf.doc["nodes"][frame];
        if (!node.contains("mesh") || !node["mesh"].is_number_unsigned()) {
            continue;
        }
        const std::size_t       mesh_id = node["mesh"].get<std::size_t>();
        std::set<std::uint64_t> vertices;
        for (const MotionChannel &channel : channels) {
            if (channel.type == 12 && channel.frame >= 0 && static_cast<std::size_t>(channel.frame) == frame && channel.target >= 0) {
                vertices.insert(static_cast<std::uint64_t>(channel.target));
            }
        }
        if (vertices.empty()) {
            continue;
        }
        std::vector<std::pair<std::size_t, std::size_t>> targets;
        const std::size_t                                count = mesh.at("vertex_count").get<std::size_t>();
        for (const std::uint64_t vertex : vertices) {
            if (vertex == 0 || vertex > count) {
                Fail("a vertex motion moves a vertex outside its MDT");
            }
            for (std::size_t axis = 0; axis < 3; axis++) {
                targets.emplace_back(vertex - 1, axis);
            }
        }
        // A key moves a vertex along an axis of the mesh's own space; a skinned mesh's vertices are in the model's, where that axis is turned.
        Matrix to_model = Identity();
        if (mesh.contains("to_model")) {
            for (std::size_t i = 0; i < 16; i++) {
                to_model[i] = mesh["to_model"][i].get<float>();
            }
        }
        const Json &primitives = mesh.at("primitives");
        for (std::size_t p = 0; p < primitives.size(); p++) {
            const Json &source = primitives[p].at("source_vertices");
            Json        morphs = Json::array();
            for (const auto &[vertex, axis] : targets) {
                std::vector<std::uint32_t> indices;
                for (std::size_t i = 0; i < source.size(); i++) {
                    if (source[i].get<std::uint64_t>() == vertex) {
                        indices.push_back(static_cast<std::uint32_t>(i));
                    }
                }
                const Vector3     move = {to_model[axis * 4], to_model[axis * 4 + 1], to_model[axis * 4 + 2]};
                const std::size_t accessor = indices.empty() ? gltf.Accessor(std::vector<float>(source.size() * 3, 0.0f), 3, "VEC3", true)
                                                             : gltf.SparseMove(source.size(), indices, move);
                morphs.push_back({{"POSITION", accessor}});
            }
            gltf.doc["meshes"][mesh_id]["primitives"][p]["targets"] = std::move(morphs);
        }
        std::vector<GltfBuilder::MorphTarget> list;
        const Json                           &positions = mesh.at("streams").at("positions");
        for (const auto &[vertex, axis] : targets) {
            list.push_back({vertex, axis, static_cast<float>(positions.at(vertex).at(axis).get<double>())});
        }
        gltf.doc["meshes"][mesh_id]["weights"] = Json(std::vector<double>(targets.size(), 0.0));
        gltf.morph_targets[mesh_id] = std::move(list);
    }
}

void PrepareTransformNodes(GltfBuilder &gltf, const std::vector<std::span<const MotionChannel>> &motions) {
    struct Planned {
        FramePlan plan;
        bool      rotated = false;
    };
    std::map<std::size_t, Planned> plans;
    for (const std::span<const MotionChannel> channels : motions) {
        for (const auto &[frame, keys] : TransformKeys(channels)) {
            if (frame >= gltf.doc["nodes"].size()) {
                Fail("a motion animates a frame its model hasn't");
            }
            const FramePlan plan = PlanFrame(NodeMatrix(gltf.doc["nodes"][frame]), keys[0], keys[1]);
            Planned        &entry = plans[frame];
            entry.rotated = entry.rotated || keys[0].has_value();
            // A helper wins over baking, baking over plain.
            if (entry.plan.plan == Plan::Helper) {
                continue;
            }
            if (plan.plan == Plan::Helper || (plan.plan == Plan::Baked && entry.plan.plan == Plan::Plain)) {
                entry.plan = plan;
            }
        }
    }
    for (const auto &[frame, planned] : plans) {
        const Matrix matrix = NodeMatrix(gltf.doc["nodes"][frame]);
        if (planned.plan.plan == Plan::Plain) {
            gltf.stats.plain++;
            continue;
        }
        if (planned.plan.plan == Plan::Baked) {
            gltf.stats.baked++;
            gltf.baked.insert(frame);
            continue;
        }
        const bool        authored_scale = ScaledAway(FloatList(Decompose(matrix).scale));
        const std::size_t helper = gltf.doc["nodes"].size();
        Matrix            basis = matrix;
        basis[12] = basis[13] = basis[14] = 0;
        Json              child = {{"matrix", FloatList(basis)}};
        Json             &node = gltf.doc["nodes"][frame];
        const std::string name = node.contains("name") && node["name"].is_string() ? node["name"].get<std::string>() : "";
        gltf.stats.helpers.push_back(std::format("{} (frame {}): {}", name, frame, planned.plan.reason));
        if (!name.empty()) {
            child["name"] = name + ".rotation";
        }
        for (const char *key : {"mesh", "skin", "children", "weights"}) {
            if (node.contains(key)) {
                child[key] = std::move(node[key]);
                node.erase(key);
            }
        }
        node.erase("matrix");
        node["translation"] = FloatList(std::span(matrix).subspan(12, 3));
        node["children"] = Json::array({helper});
        gltf.doc["nodes"].push_back(std::move(child));
        gltf.rotation_nodes[frame] = helper;
        if (planned.rotated && authored_scale) {
            gltf.reset_rotation_scale.insert(frame);
        }
    }
    if (gltf.doc.contains("skins")) {
        for (Json &skin : gltf.doc["skins"]) {
            for (Json &joint : skin["joints"]) {
                if (const auto helper = gltf.rotation_nodes.find(joint.get<std::size_t>()); helper != gltf.rotation_nodes.end()) {
                    joint = helper->second;
                }
            }
        }
    }
}

std::optional<std::size_t> AnimationClip(GltfBuilder &gltf, const std::string &name, std::span<const MotionChannel> channels, std::uint64_t start,
                                         std::uint64_t end, std::size_t node_offset, bool morphs) {
    Json              samplers = Json::array();
    Json              targets = Json::array();
    const std::size_t node_count = gltf.doc["nodes"].size();
    for (const auto &[frame, keys] : TransformKeys(channels)) {
        const auto &[rotation, scale, translation] = keys;
        const std::size_t node = node_offset + frame;
        if (node >= node_count) {
            Fail("a motion animates frame {}, which {} hasn't", frame, name);
        }
        const auto                 found = gltf.rotation_nodes.find(node);
        const std::optional<std::size_t> helper = found == gltf.rotation_nodes.end() ? std::nullopt : std::optional(found->second);
        // The first clip splits the node; a frame without rotation keys keeps this matrix in every clip.
        DecomposeNode(gltf, node);
        const auto   authored = gltf.authored.find(node);
        const Matrix matrix = authored == gltf.authored.end() ? Identity() : authored->second;
        if (helper) {
            DecomposeNode(gltf, *helper);
        }
        std::size_t boundary = gltf.stats.boundary_keys;
        if (translation) {
            AddChannel(gltf, samplers, targets, node, "translation", SliceKeys(*translation, false, start, end, boundary));
        }
        if (scale && gltf.baked.contains(node)) {
            const auto [rotations, scales] = BakedKeys(gltf, matrix, rotation, *scale, start, end);
            AddChannel(gltf, samplers, targets, node, "rotation", rotations);
            AddChannel(gltf, samplers, targets, node, "scale", scales);
            gltf.stats.boundary_keys = boundary;
            continue;
        }
        if (scale) {
            AddChannel(gltf, samplers, targets, node, "scale", SliceKeys(*scale, false, start, end, boundary));
        }
        if (rotation) {
            const LocalKeys   sliced = SliceKeys(*rotation, true, start, end, boundary);
            const std::size_t rotated = helper.value_or(node);
            AddChannel(gltf, samplers, targets, rotated, "rotation", sliced);
            // A game rotation key replaces the authored matrix, scale and all.
            const Json &rotated_node = gltf.doc["nodes"][rotated];
            const bool  authored_scale = rotated_node.contains("scale") && ScaledAway(rotated_node["scale"]);
            const bool  reset = helper ? gltf.reset_rotation_scale.contains(node) : (!scale && authored_scale);
            if (reset) {
                LocalKeys ones;
                for (const auto &key : sliced) {
                    ones.emplace_back(key.first, std::vector<float>{1, 1, 1});
                }
                AddChannel(gltf, samplers, targets, rotated, "scale", ones);
            }
        }
        gltf.stats.boundary_keys = boundary;
    }
    if (morphs) {
        std::set<std::uint64_t> driven;
        for (const MotionChannel &channel : channels) {
            if (channel.type == 12 && channel.frame >= 0) {
                driven.insert(static_cast<std::uint64_t>(channel.frame));
            }
        }
        for (const std::uint64_t frame : driven) {
            std::size_t node = node_offset + frame;
            if (const auto helper = gltf.rotation_nodes.find(node); helper != gltf.rotation_nodes.end()) {
                node = helper->second;
            }
            const Json &json = gltf.doc["nodes"][node];
            if (!json.contains("mesh") || !json["mesh"].is_number_unsigned()) {
                continue;
            }
            const auto list = gltf.morph_targets.find(json["mesh"].get<std::size_t>());
            if (list == gltf.morph_targets.end()) {
                continue;
            }
            std::vector<const MotionChannel *> vertex_channels;
            for (const MotionChannel &channel : channels) {
                if (channel.type == 12 && channel.frame >= 0 && static_cast<std::uint64_t>(channel.frame) == frame && !channel.keys.empty()) {
                    vertex_channels.push_back(&channel);
                }
            }
            if (vertex_channels.empty()) {
                continue;
            }
            std::set<std::uint64_t> times = {start, end};
            for (const MotionChannel *channel : vertex_channels) {
                for (const MotionKey &key : channel->keys) {
                    if (key.frame >= start && key.frame <= end) {
                        times.insert(key.frame);
                    }
                }
            }
            std::vector<float> values;
            for (const std::uint64_t time : times) {
                for (const GltfBuilder::MorphTarget &morph : list->second) {
                    const std::uint64_t  vertex = morph.vertex + 1;
                    const MotionChannel *last = nullptr;
                    for (auto it = vertex_channels.rbegin(); it != vertex_channels.rend(); ++it) {
                        if ((*it)->target >= 0 && static_cast<std::uint64_t>((*it)->target) == vertex) {
                            last = *it;
                            break;
                        }
                    }
                    values.push_back(last == nullptr ? 0.0f : SampleVertex(last->keys, time, morph.axis) - morph.base);
                }
            }
            std::vector<float> seconds;
            for (const std::uint64_t time : times) {
                seconds.push_back(static_cast<float>(time - start) / 30.0f);
            }
            const std::size_t input = gltf.AnimationAccessor(seconds, 1, true);
            const std::size_t output = gltf.AnimationAccessor(values, 1, false);
            samplers.push_back({{"input", input}, {"output", output}, {"interpolation", "LINEAR"}});
            targets.push_back({{"sampler", samplers.size() - 1}, {"target", {{"node", node}, {"path", "weights"}}}});
        }
    }
    if (targets.empty()) {
        return std::nullopt;
    }
    gltf.doc["animations"].push_back({{"name", name}, {"samplers", std::move(samplers)}, {"channels", std::move(targets)}});
    return gltf.doc["animations"].size() - 1;
}

} // namespace noktus::convert
