// Written for Noktus Nimbus, closely following Kazarov's src/cpp/gfx/displaylist.cpp, so that motion looks as it does today: the maths of taking matrices apart, and the rules for
// which draw continues which. Copyright (c) 2026 TheMoonPeople, MIT License: see CREDITS.md.

#include "motion.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>
#include <unordered_map>
#include <vector>

namespace noktus {

namespace {

// How far one place of an object drawn in several may move in a tick and still be the same place.
constexpr float kInstanceStep = 25.0f;
// A place whose motion is known from the tick before may stray this far from where it was heading, and must be nearer to it than half the next
// place that might be it, both ways, to be taken for the same place.
constexpr float kOffHeading = 8.0f;
constexpr float kClearlyNearest = 0.5f;

struct Quat {
    float x, y, z, w;
};

using Mat3 = std::array<float, 9>; // three columns

float Dot(const Vec3 &a, const Vec3 &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3  Cross(const Vec3 &a, const Vec3 &b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Vec3  Scale(const Vec3 &a, float s) { return {a.x * s, a.y * s, a.z * s}; }
Vec3  Sub(const Vec3 &a, const Vec3 &b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3  Column(const Mat4 &m, int c) { return {m[c * 4 + 0], m[c * 4 + 1], m[c * 4 + 2]}; }
float At(const Mat3 &m, int r, int c) { return m[c * 3 + r]; }

bool Normalize(Vec3 *v) {
    const float length = std::sqrt(Dot(*v, *v));
    if (!(length > 1e-20f)) {
        return false;
    }
    *v = Scale(*v, 1.0f / length);
    return true;
}

Quat QuatFromRotation(const Mat3 &m) {
    const float trace = At(m, 0, 0) + At(m, 1, 1) + At(m, 2, 2);
    if (trace > 0.0f) {
        const float s = std::sqrt(trace + 1.0f) * 2.0f;
        return {(At(m, 2, 1) - At(m, 1, 2)) / s, (At(m, 0, 2) - At(m, 2, 0)) / s, (At(m, 1, 0) - At(m, 0, 1)) / s, 0.25f * s};
    }
    if (At(m, 0, 0) > At(m, 1, 1) && At(m, 0, 0) > At(m, 2, 2)) {
        const float s = std::sqrt(1.0f + At(m, 0, 0) - At(m, 1, 1) - At(m, 2, 2)) * 2.0f;
        return {0.25f * s, (At(m, 0, 1) + At(m, 1, 0)) / s, (At(m, 0, 2) + At(m, 2, 0)) / s, (At(m, 2, 1) - At(m, 1, 2)) / s};
    }
    if (At(m, 1, 1) > At(m, 2, 2)) {
        const float s = std::sqrt(1.0f + At(m, 1, 1) - At(m, 0, 0) - At(m, 2, 2)) * 2.0f;
        return {(At(m, 0, 1) + At(m, 1, 0)) / s, 0.25f * s, (At(m, 1, 2) + At(m, 2, 1)) / s, (At(m, 0, 2) - At(m, 2, 0)) / s};
    }
    const float s = std::sqrt(1.0f + At(m, 2, 2) - At(m, 0, 0) - At(m, 1, 1)) * 2.0f;
    return {(At(m, 0, 2) + At(m, 2, 0)) / s, (At(m, 1, 2) + At(m, 2, 1)) / s, 0.25f * s, (At(m, 1, 0) - At(m, 0, 1)) / s};
}

Mat3 RotationFromQuat(const Quat &q) {
    const float x = q.x, y = q.y, z = q.z, w = q.w;
    return {1 - 2 * (y * y + z * z), 2 * (x * y + w * z),     2 * (x * z - w * y),
            2 * (x * y - w * z),     1 - 2 * (x * x + z * z), 2 * (y * z + w * x),
            2 * (x * z + w * y),     2 * (y * z - w * x),     1 - 2 * (x * x + y * y)};
}

Quat Slerp(const Quat &a, Quat b, float t) {
    float dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (dot < 0.0f) {
        b = {-b.x, -b.y, -b.z, -b.w};
        dot = -dot;
    }
    float from = 1.0f - t;
    float to = t;
    if (dot <= 0.9995f) {
        const float theta = std::acos(std::min(dot, 1.0f));
        const float sine = std::sin(theta);
        from = std::sin((1.0f - t) * theta) / sine;
        to = std::sin(t * theta) / sine;
    }
    const Quat  q = {a.x * from + b.x * to, a.y * from + b.y * to, a.z * from + b.z * to, a.w * from + b.w * to};
    const float length = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    return {q.x / length, q.y / length, q.z / length, q.w / length};
}

// A matrix's 3x3 as a rotation times the rest: its scale and shear.
struct TakenApart {
    Vec3  translation;
    Quat  rotation;
    Mat3  rest;
    float determinant = 0.0f;
};

bool TakeApart(const Mat4 &m, TakenApart *out) {
    if (m[3] != 0.0f || m[7] != 0.0f || m[11] != 0.0f || m[15] != 1.0f) {
        return false;
    }
    const std::array<Vec3, 3> columns = {Column(m, 0), Column(m, 1), Column(m, 2)};
    out->determinant = Dot(columns[0], Cross(columns[1], columns[2]));
    if (!(std::fabs(out->determinant) > 1e-12f)) {
        return false;
    }
    Vec3 first = columns[0];
    Vec3 second = Sub(columns[1], Scale(first, Dot(columns[1], first) / Dot(first, first)));
    if (!Normalize(&first) || !Normalize(&second)) {
        return false;
    }
    const Vec3 third = Cross(first, second);
    out->rotation = QuatFromRotation({first.x, first.y, first.z, second.x, second.y, second.z, third.x, third.y, third.z});
    // Measured against the rotation that will be rebuilt, so that a matrix put back together comes out as it went in.
    const Mat3 exact = RotationFromQuat(out->rotation);
    for (int c = 0; c < 3; c++) {
        for (int r = 0; r < 3; r++) {
            const Vec3 axis = {exact[static_cast<std::size_t>(r) * 3], exact[static_cast<std::size_t>(r) * 3 + 1], exact[static_cast<std::size_t>(r) * 3 + 2]};
            out->rest[static_cast<std::size_t>(c) * 3 + static_cast<std::size_t>(r)] = Dot(axis, columns[static_cast<std::size_t>(c)]);
        }
    }
    out->translation = Column(m, 3);
    return true;
}

Mat4 PutTogether(const Vec3 &translation, const Mat3 &rotation, const Mat3 &rest) {
    Mat4 m = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    for (std::size_t c = 0; c < 3; c++) {
        for (std::size_t r = 0; r < 3; r++) {
            const int row = static_cast<int>(r);
            m[c * 4 + r] = At(rotation, row, 0) * rest[c * 3] + At(rotation, row, 1) * rest[c * 3 + 1] + At(rotation, row, 2) * rest[c * 3 + 2];
        }
    }
    m[12] = translation.x;
    m[13] = translation.y;
    m[14] = translation.z;
    return m;
}

float Moved(const Mat4 &before, const Mat4 &after) {
    const float dx = after[12] - before[12];
    const float dy = after[13] - before[13];
    const float dz = after[14] - before[14];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

bool SameHandedness(const Mat4 &a, const Mat4 &b) {
    const float sign_a = Dot(Column(a, 0), Cross(Column(a, 1), Column(a, 2)));
    const float sign_b = Dot(Column(b, 0), Cross(Column(b, 1), Column(b, 2)));
    return (sign_a < 0.0f) == (sign_b < 0.0f);
}

bool SameSurface(const MeshDraw &a, const MeshDraw &b) {
    return a.material.albedo == b.material.albedo && a.material.filter == b.material.filter && a.material.wrap_u == b.material.wrap_u && a.material.wrap_v == b.material.wrap_v &&
           a.material.ignore_texture_alpha == b.material.ignore_texture_alpha && a.material.shadow_volume == b.material.shadow_volume && ((a.rebuilt && b.rebuilt) || (a.first_index == b.first_index && a.index_count == b.index_count));
}

// The draws of each tracked object, in order. A draw's place in its object's list is its occurrence.
struct KeyDraws {
    std::vector<std::int32_t> records;
    bool                      instanced = false; // drawn with more than one transform: one model placed several times
};

struct TickKeys {
    std::unordered_map<std::uint64_t, KeyDraws> keys;
    std::vector<std::uint32_t>                  occurrence;
};

TickKeys Keys(const Tick &tick) {
    TickKeys out;
    out.occurrence.assign(tick.meshes.size(), 0);
    for (std::size_t i = 0; i < tick.meshes.size(); i++) {
        const MeshDraw &draw = tick.meshes[i].draw;
        if (draw.key == ObjectKey::None) {
            continue;
        }
        KeyDraws &draws = out.keys[static_cast<std::uint64_t>(draw.key)];
        draws.instanced = draws.instanced || (!draws.records.empty() && tick.meshes[static_cast<std::size_t>(draws.records.front())].draw.transform != draw.transform);
        out.occurrence[i] = static_cast<std::uint32_t>(draws.records.size());
        draws.records.push_back(static_cast<std::int32_t>(i));
    }
    return out;
}

struct Linking {
    const Tick     &before;
    const Tick     &now;
    const TickKeys &before_keys;
    const TickKeys &now_keys;
    const std::vector<std::optional<Vec3>> *headings = nullptr; // per mesh record of before, how it moved into that tick, where known
    std::vector<std::optional<Vec3>>       *changed_speed = nullptr; // per mesh record of now: one turned down only for changing speed, its step

    bool SameGeometry(std::size_t index, std::size_t candidate) const {
        const Tick::MeshRecord &a = now.meshes[index];
        const Tick::MeshRecord &b = before.meshes[candidate];
        if (a.draw.mesh != b.draw.mesh || a.immediate != b.immediate) {
            return false;
        }
        if (!a.immediate) {
            return true;
        }
        // Nothing to compare: only its place in the object says it's the same part.
        if (a.draw.rebuilt && b.draw.rebuilt) {
            return now_keys.occurrence[index] == before_keys.occurrence[candidate];
        }
        const auto a_indices = now.Indices(a);
        const auto b_indices = before.Indices(b);
        if (a.vertex_count != b.vertex_count || !std::ranges::equal(a_indices, b_indices)) {
            return false;
        }
        const auto a_vertices = now.Vertices(a.first_vertex, a.vertex_count);
        const auto b_vertices = before.Vertices(b.first_vertex, b.vertex_count);
        if (a.vertex_count == 0 || std::memcmp(a_vertices.data(), b_vertices.data(), a_vertices.size_bytes()) == 0) {
            return true;
        }
        // Moving vertices are only the same points if they say so, and at the same place in the object: another of its parts won't do.
        if (!a.draw.vertices_move || !b.draw.vertices_move || now_keys.occurrence[index] != before_keys.occurrence[candidate]) {
            return false;
        }
        for (std::size_t i = 0; i < a_vertices.size(); i++) {
            const Vertex3D &p = a_vertices[i];
            const Vertex3D &q = b_vertices[i];
            if (p.u != q.u || p.v != q.v || p.color.r != q.color.r || p.color.g != q.color.g || p.color.b != q.color.b || p.color.a != q.color.a) {
                return false;
            }
        }
        return true;
    }

    bool SameFace(std::size_t index, std::size_t candidate) const {
        const MeshDraw &a = now.meshes[index].draw;
        const MeshDraw &b = before.meshes[candidate].draw;
        return SameHandedness(a.transform, b.transform) && SameSurface(a, b) && SameGeometry(index, candidate);
    }

    bool VerticesBlend(std::size_t index, std::size_t candidate) const {
        const Tick::MeshRecord &a = before.meshes[candidate];
        const Tick::MeshRecord &b = now.meshes[index];
        if (!a.immediate || !b.immediate || a.vertex_count != b.vertex_count) {
            return false;
        }
        const auto old_vertices = before.Vertices(a.first_vertex, a.vertex_count);
        const auto new_vertices = now.Vertices(b.first_vertex, b.vertex_count);
        bool       moved = false;
        for (std::size_t i = 0; i < new_vertices.size(); i++) {
            const Vertex3D &p = old_vertices[i];
            const Vertex3D &q = new_vertices[i];
            const Vec3      step = Sub(q.position, p.position);
            if (std::sqrt(Dot(step, step)) > b.draw.jump_distance) {
                return false;
            }
            moved = moved || step.x != 0.0f || step.y != 0.0f || step.z != 0.0f || p.normal.x != q.normal.x || p.normal.y != q.normal.y || p.normal.z != q.normal.z;
        }
        return moved;
    }

    // Each place with the previous draw that stood exactly there, then what's left with the nearest previous place nothing stood at, within a step.
    void MatchInstanced(const KeyDraws &draws, const KeyDraws &earlier, std::vector<std::int32_t> *match) const {
        std::vector<bool> taken(earlier.records.size(), false);
        for (const std::int32_t index : draws.records) {
            const auto      i = static_cast<std::size_t>(index);
            const MeshDraw &draw = now.meshes[i].draw;
            if (draw.still) {
                continue;
            }
            for (std::size_t e = 0; e < earlier.records.size(); e++) {
                const auto candidate = static_cast<std::size_t>(earlier.records[e]);
                if (!taken[e] && before.meshes[candidate].draw.transform == draw.transform && SameFace(i, candidate)) {
                    taken[e] = true;
                    (*match)[i] = earlier.records[e];
                    break;
                }
            }
        }
        // Then the nearest within a step, the closest pairs first. A place whose motion into the tick before is known is judged by how far it is
        // from where it was heading, and taken only where that's clearly nearest both ways: so a crowd moving together keeps its places, and a
        // copy coming into view where another just left isn't drawn flying from there for a frame (the opening's worshippers' claws). A copy with
        // no clear predecessor is drawn where its tick puts it; after a cut, with nothing known of the tick before, each takes the nearest, as
        // it always has, so a crowd already moving picks up its headings.
        constexpr float                   kNone = std::numeric_limits<float>::infinity();
        std::vector<std::array<float, 2>> now_best(draws.records.size(), {kNone, kNone});
        std::vector<std::array<float, 2>> earlier_best(earlier.records.size(), {kNone, kNone});
        const auto keep = [](std::array<float, 2> &best, float off) {
            if (off < best[0]) {
                best = {off, best[0]};
            } else if (off < best[1]) {
                best[1] = off;
            }
        };
        // What's known of the earlier place's motion: nothing of its tick's (after a cut, or a link skipped), so it goes by the old rule; its
        // heading; or that it had none, being new to that tick or turned down then, so it has to be clearly the nearest.
        enum class Known { NothingOfItsTick, Heading, NoHeading };
        struct Pair {
            float       off;     // from where the earlier place was heading, or from where it stood
            std::size_t now;     // in draws.records
            std::size_t earlier; // in earlier.records
            Known       known;
        };
        std::vector<Pair> pairs;
        for (std::size_t n = 0; n < draws.records.size(); n++) {
            const auto      i = static_cast<std::size_t>(draws.records[n]);
            const MeshDraw &draw = now.meshes[i].draw;
            if (draw.still || (*match)[i] >= 0) {
                continue;
            }
            const float step = std::min(kInstanceStep, draw.jump_distance);
            for (std::size_t e = 0; e < earlier.records.size(); e++) {
                if (taken[e]) {
                    continue;
                }
                const auto  candidate = static_cast<std::size_t>(earlier.records[e]);
                const Mat4 &old = before.meshes[candidate].draw.transform;
                const float moved = Moved(old, draw.transform);
                // Too far to be it or to stand in its way: spared the geometry's comparison, which for a part drawn as it is reads every vertex.
                if (moved >= 2.0f * kInstanceStep || !SameFace(i, candidate)) {
                    continue;
                }
                const std::optional<Vec3> heading = Heading(candidate);
                const Known               known = headings == nullptr ? Known::NothingOfItsTick : heading ? Known::Heading : Known::NoHeading;
                float                     off = moved;
                if (heading) {
                    const float dx = draw.transform[12] - (old[12] + heading->x);
                    const float dy = draw.transform[13] - (old[13] + heading->y);
                    const float dz = draw.transform[14] - (old[14] + heading->z);
                    off = std::sqrt(dx * dx + dy * dy + dz * dz);
                }
                keep(now_best[n], off);
                keep(earlier_best[e], off);
                if (moved <= step) {
                    pairs.push_back({off, n, e, known});
                }
            }
        }
        std::ranges::sort(pairs, {}, &Pair::off);
        std::vector<bool> turned_down(draws.records.size(), false); // its nearest wasn't clearly it: nothing farther is either
        for (const Pair &pair : pairs) {
            const auto i = static_cast<std::size_t>(draws.records[pair.now]);
            if (taken[pair.earlier] || (*match)[i] >= 0 || turned_down[pair.now]) {
                continue;
            }
            const std::array<float, 2> &mine = now_best[pair.now];
            const std::array<float, 2> &theirs = earlier_best[pair.earlier];
            // Strictly nearer: two that can't be told apart are neither.
            const bool clearest = pair.off < kClearlyNearest * mine[1] && pair.off < kClearlyNearest * theirs[1];
            const bool take = pair.known == Known::NothingOfItsTick || (pair.known == Known::Heading && pair.off <= kOffHeading && clearest) ||
                              (pair.known == Known::NoHeading && clearest);
            if (take) {
                taken[pair.earlier] = true;
                (*match)[i] = earlier.records[pair.earlier];
            } else {
                turned_down[pair.now] = true;
                // Clearly its own, only quicker or slower than it was heading: drawn where its tick puts it this once, its step kept as its
                // heading, so it's linked again by the next tick rather than judged a newcomer from then on.
                if (pair.known == Known::Heading && clearest && changed_speed != nullptr) {
                    const Mat4 &old = before.meshes[static_cast<std::size_t>(earlier.records[pair.earlier])].draw.transform;
                    const Mat4 &place = now.meshes[i].draw.transform;
                    (*changed_speed)[i] = Vec3{place[12] - old[12], place[13] - old[13], place[14] - old[14]};
                }
            }
        }
    }

    std::optional<Vec3> Heading(std::size_t candidate) const {
        if (headings == nullptr || candidate >= headings->size()) {
            return std::nullopt;
        }
        return (*headings)[candidate];
    }

    // Pairs draws within each surface, not across the whole object: a part culled or added mustn't move every later part off its own predecessor.
    void MatchSingle(const KeyDraws &draws, const KeyDraws &earlier, TickLink *link) const {
        std::vector<bool> taken(earlier.records.size(), false);
        for (const std::int32_t index : draws.records) {
            const auto      i = static_cast<std::size_t>(index);
            const MeshDraw &draw = now.meshes[i].draw;
            for (std::size_t e = 0; e < earlier.records.size(); e++) {
                const auto candidate = static_cast<std::size_t>(earlier.records[e]);
                if (taken[e] || !SameFace(i, candidate)) {
                    continue;
                }
                taken[e] = true;
                const MeshDraw &old = before.meshes[candidate].draw;
                if (!draw.still && !(Moved(old.transform, draw.transform) > draw.jump_distance)) {
                    link->meshes[i] = earlier.records[e];
                    link->blend[i] = draw.vertices_move && old.vertices_move && !draw.rebuilt && !old.rebuilt && VerticesBlend(i, candidate);
                }
                break;
            }
        }
    }
};

// For each mesh record, the update of its mesh that its draw saw, or -1.
std::vector<std::int32_t> PosesSeen(const Tick &tick) {
    std::vector<std::int32_t>                 poses(tick.meshes.size(), -1);
    std::unordered_map<std::uint32_t, std::int32_t> latest;
    for (const Tick::Command &command : tick.commands) {
        if (const auto *update = std::get_if<Tick::UpdateMesh>(&command)) {
            latest[static_cast<std::uint32_t>(tick.mesh_updates[update->index].mesh)] = static_cast<std::int32_t>(update->index);
        } else if (const auto *mesh = std::get_if<Tick::Mesh>(&command)) {
            const auto pose = latest.find(static_cast<std::uint32_t>(tick.meshes[mesh->index].draw.mesh));
            if (pose != latest.end()) {
                poses[mesh->index] = pose->second;
            }
        }
    }
    return poses;
}

void LinkPoses(const Tick &before, const Tick &now, TickLink *link) {
    const std::vector<std::int32_t> poses = PosesSeen(now);
    const std::vector<std::int32_t> earlier = PosesSeen(before);
    for (std::size_t i = 0; i < now.meshes.size(); i++) {
        const std::int32_t match = link->meshes[i];
        const std::int32_t pose = poses[i];
        if (match < 0 || pose < 0 || link->poses[static_cast<std::size_t>(pose)] >= 0) {
            continue;
        }
        const std::int32_t old = earlier[static_cast<std::size_t>(match)];
        if (old < 0) {
            continue;
        }
        const Tick::MeshUpdateRecord &a = before.mesh_updates[static_cast<std::size_t>(old)];
        const Tick::MeshUpdateRecord &b = now.mesh_updates[static_cast<std::size_t>(pose)];
        if (a.first != b.first || a.vertex_count != b.vertex_count || a.joint_count != b.joint_count) {
            continue;
        }
        if (b.Posed()) {
            // A skinned mesh's joints move as its vertices would: a joint's place stepping further than the jump is a jump.
            const auto old_joints = before.Joints(a);
            const auto new_joints = now.Joints(b);
            // Its morph targets weighed otherwise move it too.
            const auto old_morphs = before.Morphs(a);
            const auto new_morphs = now.Morphs(b);
            bool       same = old_morphs.size() == new_morphs.size() &&
                        std::ranges::equal(old_morphs, new_morphs, [](const MorphWeight &x, const MorphWeight &y) { return x.target == y.target && x.weight == y.weight; });
            bool       jumped = false;
            for (std::size_t j = 0; j < new_joints.size() && !jumped; j++) {
                same = same && new_joints[j] == old_joints[j];
                const Vec3 step = {new_joints[j][12] - old_joints[j][12], new_joints[j][13] - old_joints[j][13], new_joints[j][14] - old_joints[j][14]};
                jumped = std::sqrt(Dot(step, step)) > now.meshes[i].draw.jump_distance;
            }
            if (!same && !jumped) {
                link->poses[static_cast<std::size_t>(pose)] = old;
            }
            continue;
        }
        const auto old_vertices = before.Vertices(a.first_vertex, a.vertex_count);
        const auto new_vertices = now.Vertices(b.first_vertex, b.vertex_count);
        bool       same = true;
        bool       jumped = false;
        for (std::size_t v = 0; v < new_vertices.size() && !jumped; v++) {
            const Vec3 step = Sub(new_vertices[v].position, old_vertices[v].position);
            same = same && step.x == 0.0f && step.y == 0.0f && step.z == 0.0f;
            jumped = std::sqrt(Dot(step, step)) > now.meshes[i].draw.jump_distance;
        }
        if (!same && !jumped) {
            link->poses[static_cast<std::size_t>(pose)] = old;
        }
    }
}

// Each of a tick's keyed things (point lights, contact shadows) continues the one with its key in the tick before, where only one has it in each: those
// given no key, or sharing one, are drawn where their tick put them.
template <typename Record, typename KeyOf>
void LinkKeyed(const std::vector<Record> &before, const std::vector<Record> &now, KeyOf key_of, std::vector<std::int32_t> *out) {
    out->assign(now.size(), -1);
    const auto keyed = [&](const std::vector<Record> &records) {
        std::unordered_map<std::uint64_t, std::int32_t> found;
        for (std::size_t i = 0; i < records.size(); i++) {
            const auto key = static_cast<std::uint64_t>(key_of(records[i]));
            if (key != 0) {
                const auto [at, added] = found.try_emplace(key, static_cast<std::int32_t>(i));
                if (!added) {
                    at->second = -1;
                }
            }
        }
        return found;
    };
    const auto earlier = keyed(before);
    for (const auto &[key, index] : keyed(now)) {
        const auto match = earlier.find(key);
        if (index >= 0 && match != earlier.end() && match->second >= 0) {
            (*out)[static_cast<std::size_t>(index)] = match->second;
        }
    }
}

void LinkLights(const Tick &before, const Tick &now, TickLink *link) {
    LinkKeyed(before.point_lights, now.point_lights, [](const Tick::PointLightRecord &record) { return record.light.key; }, &link->lights);
    LinkKeyed(before.contacts, now.contacts, [](const Tick::ContactRecord &record) { return record.shadow.key; }, &link->contacts);
}

} // namespace

TickRewrites FindRewrites(const Tick &tick) {
    TickRewrites out;
    out.repeated.assign(tick.mesh_updates.size(), 0);
    out.last.assign(tick.mesh_updates.size(), 0);
    std::unordered_map<std::uint64_t, std::size_t> last;
    for (std::size_t i = 0; i < tick.mesh_updates.size(); i++) {
        const Tick::MeshUpdateRecord &update = tick.mesh_updates[i];
        const std::uint64_t           range = (static_cast<std::uint64_t>(update.mesh) << 32) | update.first;
        const auto [found, added] = last.try_emplace(range, i);
        if (!added) {
            out.repeated[found->second] = 1;
            out.repeated[i] = 1;
            out.last[found->second] = 0;
            found->second = i;
        }
        out.last[i] = 1;
    }
    return out;
}

Mat4 Multiply(const Mat4 &a, const Mat4 &b) {
    Mat4 out{};
    for (std::size_t column = 0; column < 4; column++) {
        for (std::size_t row = 0; row < 4; row++) {
            float sum = 0.0f;
            for (std::size_t i = 0; i < 4; i++) {
                sum += a[i * 4 + row] * b[column * 4 + i];
            }
            out[column * 4 + row] = sum;
        }
    }
    return out;
}

bool Invert(const Mat4 &matrix, Mat4 *out) {
    std::array<std::array<double, 8>, 4> rows{};
    for (std::size_t r = 0; r < 4; r++) {
        for (std::size_t c = 0; c < 4; c++) {
            rows[r][c] = matrix[c * 4 + r];
        }
        rows[r][4 + r] = 1.0;
    }
    for (std::size_t c = 0; c < 4; c++) {
        std::size_t pivot = c;
        for (std::size_t r = c + 1; r < 4; r++) {
            if (std::fabs(rows[r][c]) > std::fabs(rows[pivot][c])) {
                pivot = r;
            }
        }
        if (!(std::fabs(rows[pivot][c]) > 1e-30)) {
            return false;
        }
        std::swap(rows[c], rows[pivot]);
        const double scale = 1.0 / rows[c][c];
        for (double &value : rows[c]) {
            value *= scale;
        }
        for (std::size_t r = 0; r < 4; r++) {
            const double factor = rows[r][c];
            if (r != c && factor != 0.0) {
                for (std::size_t k = 0; k < 8; k++) {
                    rows[r][k] -= factor * rows[c][k];
                }
            }
        }
    }
    for (std::size_t r = 0; r < 4; r++) {
        for (std::size_t c = 0; c < 4; c++) {
            (*out)[c * 4 + r] = static_cast<float>(rows[r][4 + c]);
        }
    }
    return true;
}

bool Interpolate(const Mat4 &a, const Mat4 &b, float moment, Mat4 *out) {
    TakenApart from;
    TakenApart to;
    if (!TakeApart(a, &from) || !TakeApart(b, &to) || (from.determinant < 0.0f) != (to.determinant < 0.0f)) {
        *out = b;
        return false;
    }
    const Vec3 translation = {from.translation.x + (to.translation.x - from.translation.x) * moment, from.translation.y + (to.translation.y - from.translation.y) * moment,
                              from.translation.z + (to.translation.z - from.translation.z) * moment};
    Mat3       rest;
    for (std::size_t i = 0; i < rest.size(); i++) {
        rest[i] = from.rest[i] + (to.rest[i] - from.rest[i]) * moment;
    }
    *out = PutTogether(translation, RotationFromQuat(Slerp(from.rotation, to.rotation, moment)), rest);
    return true;
}

bool InterpolateView(const Mat4 &a, const Mat4 &b, float moment, Mat4 *out) {
    Mat4 place_a;
    Mat4 place_b;
    Mat4 place;
    if (!Invert(a, &place_a) || !Invert(b, &place_b) || !Interpolate(place_a, place_b, moment, &place) || !Invert(place, out)) {
        *out = b;
        return false;
    }
    return true;
}

Mat4 InterpolatePlace(const Mat4 &a, const Mat4 &b, float moment) {
    Mat4 out = b;
    for (std::size_t i = 12; i < 15; i++) {
        out[i] = a[i] + (b[i] - a[i]) * moment;
    }
    return out;
}

void BlendVertices(std::span<const Vertex3D> a, std::span<const Vertex3D> b, float moment, std::vector<Vertex3D> *out) {
    out->assign(b.begin(), b.end());
    for (std::size_t i = 0; i < out->size(); i++) {
        const Vec3 position = Sub(b[i].position, a[i].position);
        (*out)[i].position = {a[i].position.x + position.x * moment, a[i].position.y + position.y * moment, a[i].position.z + position.z * moment};
        const Vec3 turn = Sub(b[i].normal, a[i].normal);
        Vec3       normal = {a[i].normal.x + turn.x * moment, a[i].normal.y + turn.y * moment, a[i].normal.z + turn.z * moment};
        if (Normalize(&normal)) {
            (*out)[i].normal = normal;
        }
    }
}

bool CarrySprite(std::span<Vertex2D> vertices, const ClipMapping &mapping, const Mat4 &carry) {
    std::vector<Vertex2D> moved(vertices.begin(), vertices.end());
    for (Vertex2D &vertex : moved) {
        const std::array<float, 4> in = {vertex.x * mapping.scale_x + mapping.offset_x, vertex.y * mapping.scale_y + mapping.offset_y, vertex.depth, 1.0f};
        std::array<float, 4>       clip{};
        for (std::size_t r = 0; r < 4; r++) {
            clip[r] = carry[r] * in[0] + carry[4 + r] * in[1] + carry[8 + r] * in[2] + carry[12 + r] * in[3];
        }
        if (!(clip[3] > 1e-6f) || !std::isfinite(clip[0]) || !std::isfinite(clip[1]) || !std::isfinite(clip[2])) {
            return false;
        }
        vertex.x = (clip[0] / clip[3] - mapping.offset_x) / mapping.scale_x;
        vertex.y = (clip[1] / clip[3] - mapping.offset_y) / mapping.scale_y;
        vertex.depth = clip[2] / clip[3];
    }
    std::ranges::copy(moved, vertices.begin());
    return true;
}

TickLink MotionTracker::Link(const Tick &before, const Tick &now) {
    TickLink link;
    link.meshes.assign(now.meshes.size(), -1);
    link.blend.assign(now.meshes.size(), 0);
    link.views.assign(now.views.size(), -1);
    link.poses.assign(now.mesh_updates.size(), -1);

    const TickKeys before_keys = Keys(before);
    const TickKeys now_keys = Keys(now);
    for (const TickKeys *keys : {&before_keys, &now_keys}) {
        for (const auto &[key, draws] : keys->keys) {
            if (draws.instanced) {
                instanced_.insert(key);
            }
        }
    }
    const std::vector<std::optional<Vec3>> *headings = nullptr;
    for (const Headings &kept : headings_) {
        if (kept.serial == before.serial && kept.known) {
            headings = &kept.moved;
        }
    }
    std::vector<std::optional<Vec3>> changed_speed(now.meshes.size());
    const Linking                    linking = {before, now, before_keys, now_keys, headings, &changed_speed};
    for (const auto &[key, draws] : now_keys.keys) {
        const auto earlier = before_keys.keys.find(key);
        if (earlier == before_keys.keys.end()) {
            continue;
        }
        // Rebuilt draws can be parts of one shape, which only stays whole if they all move together.
        if (now.meshes[static_cast<std::size_t>(draws.records.front())].draw.rebuilt && draws.records.size() != earlier->second.records.size()) {
            continue;
        }
        if (instanced_.contains(key)) {
            linking.MatchInstanced(draws, earlier->second, &link.meshes);
        } else {
            linking.MatchSingle(draws, earlier->second, &link);
        }
    }
    if (!now.camera_cut) {
        for (std::size_t i = 0; i < now.views.size() && i < before.views.size(); i++) {
            link.views[i] = static_cast<std::int32_t>(i);
        }
    }
    LinkPoses(before, now, &link);
    LinkLights(before, now, &link);
    // How each of this tick's places moved into it, for the next: kept beside the tick before's, which a second linking of the same two needs.
    Headings &into = headings_[headings_[0].known && headings_[0].serial == before.serial ? 1 : 0];
    into.serial = now.serial;
    into.known = true;
    into.moved.assign(now.meshes.size(), std::nullopt);
    for (std::size_t i = 0; i < now.meshes.size(); i++) {
        if (const std::int32_t from = link.meshes[i]; from >= 0) {
            const Mat4 &a = before.meshes[static_cast<std::size_t>(from)].draw.transform;
            const Mat4 &b = now.meshes[i].draw.transform;
            into.moved[i] = Vec3{b[12] - a[12], b[13] - a[13], b[14] - a[14]};
        } else {
            into.moved[i] = changed_speed[i];
        }
    }
    return link;
}

} // namespace noktus
