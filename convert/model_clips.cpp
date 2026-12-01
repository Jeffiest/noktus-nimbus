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

} // namespace

bool CompatibleMotion(std::span<const MotionChannel> channels, std::size_t frames) {
    return std::ranges::all_of(channels, [&](const MotionChannel &c) {
        const bool transform = (c.type >= 0 && c.type <= 2) || c.type == 12;
        return !transform || (c.frame >= 0 && static_cast<std::size_t>(c.frame) < frames);
    });
}

void PrepareMorphs(GltfBuilder &gltf, const Json &meshes, std::span<const MorphMotion> motions) {
    for (const Json &mesh : meshes) {
        const std::size_t frame = mesh.at("frame").get<std::size_t>();
        const Json       &node = gltf.doc["nodes"][frame];
        if (!node.contains("mesh") || !node["mesh"].is_number_unsigned()) {
            continue;
        }
        const std::size_t mesh_id = node["mesh"].get<std::size_t>();
        const std::size_t count = mesh.at("vertex_count").get<std::size_t>();
        // Each motion's vertex channels of this mesh, in their order: MotionProc (port/src/game/gameutil.cpp) finds its keys and how far between
        // them from the first, and moves every vertex by the keys of the same number in its own channel, a later channel's over an earlier's.
        std::vector<const MotionChannel *>                          first(motions.size(), nullptr);
        std::vector<std::map<std::uint64_t, const MotionChannel *>> moving(motions.size());
        std::set<std::uint64_t>                                     vertices;
        for (std::size_t m = 0; m < motions.size(); m++) {
            // MotionProc reads a frame's vertex channels from the first, on through the channels after it while they're of the same frame:
            // a second such run takes its own first's keys, and a channel of another kind inside one is read as a vertex. Reported with the
            // channels keyed unlike their first.
            std::size_t runs = 0;
            bool        mixed = false;
            const auto &list = motions[m].channels;
            for (std::size_t c = 0; c < list.size();) {
                if (list[c].type != 12 || list[c].frame < 0 || static_cast<std::size_t>(list[c].frame) != frame) {
                    c++;
                    continue;
                }
                runs++;
                std::size_t d = c + 1;
                for (; d < list.size() && list[d].frame == list[c].frame; d++) {
                    mixed = mixed || list[d].type != 12;
                }
                c = d;
            }
            if (runs > 1 || mixed) {
                gltf.stats.morph_unlike++;
                if (gltf.stats.morph_unlike_names.size() < 8) {
                    gltf.stats.morph_unlike_names.push_back(std::format("{} frame {}: its vertex channels in {} runs{}", motions[m].name, frame, runs,
                                                                        mixed ? ", another kind among them" : ""));
                }
            }
            for (const MotionChannel &channel : motions[m].channels) {
                if (channel.type != 12 || channel.frame < 0 || static_cast<std::size_t>(channel.frame) != frame || channel.target < 0) {
                    continue;
                }
                const auto vertex = static_cast<std::uint64_t>(channel.target);
                if (vertex == 0 || vertex > count) {
                    Fail("a vertex motion moves a vertex outside its MDT");
                }
                if (!channel.keys.empty()) {
                    if (first[m] == nullptr) {
                        first[m] = &channel;
                    }
                    moving[m][vertex] = &channel;
                    vertices.insert(vertex);
                }
            }
        }
        if (vertices.empty()) {
            continue;
        }
        // One target for each pose: the vertices at one key, the same pose once. Between two keys the game blends the two poses.
        const std::vector<std::uint64_t> moved(vertices.begin(), vertices.end());
        const Json                      &positions = mesh.at("streams").at("positions");
        std::vector<float>               rest;
        for (const std::uint64_t vertex : moved) {
            for (std::size_t axis = 0; axis < 3; axis++) {
                rest.push_back(static_cast<float>(positions.at(vertex - 1).at(axis).get<double>()));
            }
        }
        std::map<std::vector<float>, std::size_t> found;
        std::vector<const std::vector<float> *>   poses;
        Json                                      names = Json::array();
        for (std::size_t m = 0; m < motions.size(); m++) {
            if (first[m] == nullptr) {
                continue;
            }
            const std::vector<MotionKey> &keys = first[m]->keys;
            for (const auto &[vertex, channel] : moving[m]) {
                const bool like = channel->keys.size() == keys.size() &&
                                  std::ranges::equal(channel->keys, keys, [](const MotionKey &a, const MotionKey &b) { return a.frame == b.frame; });
                if (!like) {
                    gltf.stats.morph_unlike++;
                    if (gltf.stats.morph_unlike_names.size() < 8) {
                        gltf.stats.morph_unlike_names.push_back(std::format("{} frame {} vertex {}", motions[m].name, frame, vertex));
                    }
                }
            }
            GltfBuilder::MorphPoses entry;
            for (std::size_t key = 0; key < keys.size(); key++) {
                std::vector<float> pose(moved.size() * 3, 0.0f);
                bool               still = true;
                for (std::size_t k = 0; k < moved.size(); k++) {
                    const auto channel = moving[m].find(moved[k]);
                    if (channel == moving[m].end()) {
                        continue;
                    }
                    // A channel with fewer keys than the first would have the game read past them; it holds its last here.
                    const std::vector<MotionKey> &own = channel->second->keys;
                    const MotionKey              &at = own[std::min(key, own.size() - 1)];
                    for (std::size_t axis = 0; axis < 3; axis++) {
                        pose[k * 3 + axis] = at.value[axis] - rest[k * 3 + axis];
                        still = still && pose[k * 3 + axis] == 0.0f;
                    }
                }
                entry.frames.push_back(keys[key].frame);
                if (still) {
                    entry.targets.emplace_back();
                    continue;
                }
                const auto [at, added] = found.try_emplace(std::move(pose), poses.size());
                if (added) {
                    poses.push_back(&at->first);
                    names.push_back(std::format("{}_{}", motions[m].name, keys[key].frame));
                }
                entry.targets.push_back(at->second);
            }
            gltf.morph_poses[{mesh_id, motions[m].channels.data()}] = std::move(entry);
        }
        if (poses.empty()) {
            continue;
        }
        // A key moves a vertex along the axes of the mesh's own space; a skinned mesh's vertices are in the model's, where those are turned.
        Matrix to_model = Identity();
        if (mesh.contains("to_model")) {
            for (std::size_t i = 0; i < 16; i++) {
                to_model[i] = mesh["to_model"][i].get<float>();
            }
        }
        const Json &primitives = mesh.at("primitives");
        for (std::size_t p = 0; p < primitives.size(); p++) {
            const Json                                     &source = primitives[p].at("source_vertices");
            std::vector<std::pair<std::uint32_t, std::size_t>> carried;
            for (std::size_t i = 0; i < source.size(); i++) {
                const auto at = std::ranges::lower_bound(moved, source[i].get<std::uint64_t>() + 1);
                if (at != moved.end() && *at == source[i].get<std::uint64_t>() + 1) {
                    carried.emplace_back(static_cast<std::uint32_t>(i), static_cast<std::size_t>(at - moved.begin()));
                }
            }
            std::optional<std::size_t> still;
            Json                       morphs = Json::array();
            for (const std::vector<float> *pose : poses) {
                std::vector<std::uint32_t> indices;
                std::vector<float>         moves;
                for (const auto &[vertex, k] : carried) {
                    const float *d = pose->data() + k * 3;
                    if (d[0] == 0.0f && d[1] == 0.0f && d[2] == 0.0f) {
                        continue;
                    }
                    indices.push_back(vertex);
                    for (std::size_t axis = 0; axis < 3; axis++) {
                        moves.push_back(d[0] * to_model[axis] + d[1] * to_model[4 + axis] + d[2] * to_model[8 + axis]);
                    }
                }
                if (indices.empty()) {
                    if (!still) {
                        still = gltf.Accessor(std::vector<float>(source.size() * 3, 0.0f), 3, "VEC3", true);
                    }
                    morphs.push_back({{"POSITION", *still}});
                } else {
                    morphs.push_back({{"POSITION", gltf.SparseMoves(source.size(), indices, moves)}});
                }
            }
            gltf.doc["meshes"][mesh_id]["primitives"][p]["targets"] = std::move(morphs);
        }
        Json &published = gltf.doc["meshes"][mesh_id];
        published["weights"] = Json(std::vector<double>(poses.size(), 0.0));
        // Named for the motion and frame each pose first comes at, as Blender's shape keys show them.
        published["extras"]["targetNames"] = std::move(names);
        gltf.morph_targets[mesh_id] = poses.size();
        gltf.stats.morphed++;
        gltf.stats.morph_targets += poses.size();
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
            const std::size_t mesh_id = json["mesh"].get<std::size_t>();
            const auto        count = gltf.morph_targets.find(mesh_id);
            const auto        found = gltf.morph_poses.find({mesh_id, channels.data()});
            if (count == gltf.morph_targets.end() || found == gltf.morph_poses.end() || found->second.frames.empty()) {
                continue;
            }
            const GltfBuilder::MorphPoses &poses = found->second;
            std::set<std::uint64_t>        times = {start, end};
            for (const std::uint64_t time : poses.frames) {
                if (time >= start && time <= end) {
                    times.insert(time);
                }
            }
            std::vector<float> values;
            for (const std::uint64_t time : times) {
                std::vector<float> weights(count->second, 0.0f);
                const auto         add = [&](std::size_t pose, float weight) {
                    if (poses.targets[pose] && weight != 0.0f) {
                        weights[*poses.targets[pose]] += weight;
                    }
                };
                const std::size_t next = static_cast<std::size_t>(std::ranges::upper_bound(poses.frames, time) - poses.frames.begin());
                if (next == 0) {
                    add(0, 1.0f);
                } else if (next == poses.frames.size() || poses.frames[next - 1] == time) {
                    add(next - 1, 1.0f);
                } else {
                    const float s = static_cast<float>(time - poses.frames[next - 1]) / static_cast<float>(poses.frames[next] - poses.frames[next - 1]);
                    add(next - 1, 1.0f - s);
                    add(next, s);
                }
                values.insert(values.end(), weights.begin(), weights.end());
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
