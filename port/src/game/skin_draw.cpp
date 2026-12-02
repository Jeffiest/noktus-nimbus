#include "skin_draw.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <unordered_map>

#include <libvu0.h>

#include "mathutil.hpp"

namespace dc::game::skin_draw {

namespace {

bool Flag(const char *name) {
    const char *value = std::getenv(name);
    return value != nullptr && std::string_view(value) == "1";
}

// On unless the variable says 0: for comparing with the CPU's skinning.
bool Unless(const char *name) {
    const char *value = std::getenv(name);
    return value == nullptr || std::string_view(value) != "0";
}

std::unordered_map<const void *, Skin> &Skins() {
    static std::unordered_map<const void *, Skin> skins;
    return skins;
}

thread_local bool keeping = false;

render::Matrix4 Copied(const float matrix[4][4]) {
    render::Matrix4 out{};
    std::memcpy(out.data(), matrix, sizeof(float) * 16);
    return out;
}

} // namespace

bool On() {
    static const bool on = Unless("DC_GPU_SKINNING");
    return on;
}

bool Checking() {
    static const bool checking = On() && Flag("DC_GPU_SKINNING_CHECK");
    return checking;
}

KeepIndices::KeepIndices(bool keep) : before_(keeping) {
    keeping = keep;
}

KeepIndices::~KeepIndices() {
    keeping = before_;
}

bool KeepingIndices() {
    return keeping;
}

void Forget(const void *visual) {
    Skins().erase(visual);
}

void Begin(const void *visual, int frame, int holder, const float local[4][4]) {
    Skin &skin = Skins()[visual];
    // A second pass begun before a remake ended the first learns no more: the first was whole.
    if (skin.learning && !skin.frames.empty()) {
        skin.learning = false;
    }
    if (skin.frame >= 0 && (skin.frame != frame || skin.holder != holder)) {
        skin.broken = true;
    }
    skin.frame = frame;
    skin.holder = holder;
    if (skin.learning) {
        skin.local = Copied(local);
    }
    skin.cursor = 0;
}

void Bone(const void *visual, int frame, int parent, const float bone[4][4], const float bind[4][4]) {
    const auto found = Skins().find(visual);
    if (found == Skins().end() || found->second.broken) {
        return;
    }
    Skin &skin = found->second;
    if (skin.learning) {
        std::int32_t joint_parent = -1;
        if (parent != skin.holder) {
            const auto at = std::ranges::find(skin.frames, parent);
            if (at == skin.frames.end()) {
                skin.broken = true; // chained through a frame the pass hasn't posed: the game reads what that frame last held
                return;
            }
            joint_parent = static_cast<std::int32_t>(at - skin.frames.begin());
        }
        skin.frames.push_back(frame);
        skin.parents.push_back(joint_parent);
        skin.binds.push_back(Copied(bind));
        skin.bones.push_back(Copied(bone));
        skin.cursor = skin.frames.size();
        return;
    }
    if (skin.cursor >= skin.frames.size() || skin.frames[skin.cursor] != frame) {
        skin.broken = true;
        return;
    }
    skin.bones[skin.cursor++] = Copied(bone);
}

void Weight(const void *visual, std::uint32_t vertex, float weight) {
    const auto found = Skins().find(visual);
    if (found == Skins().end() || !found->second.learning || found->second.frames.empty()) {
        return;
    }
    Skin &skin = found->second;
    if (vertex >= skin.influences.size()) {
        skin.influences.resize(vertex + 1);
        skin.named.resize(vertex + 1);
    }
    // A key of no weight moves nothing, but the pass still rewrites the vertex it names.
    skin.named[vertex] = 1;
    if (weight != 0.0f) {
        skin.influences[vertex].emplace_back(static_cast<std::uint16_t>(skin.frames.size() - 1), weight);
    }
}

void Named(const void *visual, std::uint32_t vertex) {
    const auto found = Skins().find(visual);
    if (found == Skins().end() || !found->second.learning) {
        return;
    }
    Skin &skin = found->second;
    if (vertex >= skin.named.size()) {
        skin.influences.resize(vertex + 1);
        skin.named.resize(vertex + 1);
    }
    skin.named[vertex] = 1;
}

bool Learning(const void *visual) {
    const auto found = Skins().find(visual);
    return found != Skins().end() && found->second.learning;
}

const Skin *Posed(const void *visual) {
    const auto found = Skins().find(visual);
    if (found == Skins().end()) {
        return nullptr;
    }
    Skin &skin = found->second;
    skin.learning = false;
    // Noktus numbers joints in 16 bits, a rest joint perhaps among them.
    if (skin.broken || skin.frames.empty() || skin.cursor != skin.frames.size() || skin.frames.size() >= 0xFFFF) {
        return nullptr;
    }
    return &skin;
}

namespace {

render::Matrix4 RigidInverse(const render::Matrix4 &matrix) {
    sceVu0FMATRIX in;
    sceVu0FMATRIX out;
    std::memcpy(in, matrix.data(), sizeof(in));
    sceVu0InversMatrix(out, in);
    render::Matrix4 inverse{};
    std::memcpy(inverse.data(), out, sizeof(out));
    return inverse;
}

render::Matrix4 Product(const render::Matrix4 &a, const render::Matrix4 &b) {
    sceVu0FMATRIX left;
    sceVu0FMATRIX right;
    sceVu0FMATRIX out;
    std::memcpy(left, a.data(), sizeof(left));
    std::memcpy(right, b.data(), sizeof(right));
    MulMatrix(out, left, right);
    render::Matrix4 product{};
    std::memcpy(product.data(), out, sizeof(out));
    return product;
}

constexpr render::Matrix4 kIdentity = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

render::Matrix4 RestStep(const Skin &skin) {
    return Product(RigidInverse(skin.local), skin.local);
}

} // namespace

bool RestJoint(const Skin &skin) {
    const render::Matrix4 step = RestStep(skin);
    for (std::size_t i = 0; i < 16; i++) {
        if (std::fabs(step[i] - kIdentity[i]) > 1e-5f) {
            return true;
        }
    }
    return false;
}

std::vector<render::Matrix4> Joints(const Skin &skin) {
    const render::Matrix4        back = RigidInverse(skin.local);
    std::vector<render::Matrix4> joints;
    joints.reserve(skin.bones.size() + 1);
    for (const render::Matrix4 &bone : skin.bones) {
        joints.push_back(Product(back, bone));
    }
    if (RestJoint(skin)) {
        joints.push_back(RestStep(skin));
    }
    return joints;
}

std::vector<render::Matrix4> InverseBinds(const Skin &skin) {
    std::vector<render::Matrix4> binds;
    binds.reserve(skin.binds.size() + 1);
    for (const render::Matrix4 &bind : skin.binds) {
        binds.push_back(Product(RigidInverse(bind), skin.local));
    }
    if (RestJoint(skin)) {
        binds.push_back(kIdentity);
    }
    return binds;
}

std::vector<std::int32_t> Parents(const Skin &skin) {
    std::vector<std::int32_t> parents = skin.parents;
    if (RestJoint(skin)) {
        parents.push_back(-1);
    }
    return parents;
}

render::SkinWeights VertexWeights(const Skin &skin, std::uint32_t vertex, bool *folded) {
    std::vector<std::pair<std::uint16_t, float>> summed;
    if (vertex < skin.influences.size()) {
        for (const auto &[joint, weight] : skin.influences[vertex]) {
            const auto same = std::ranges::find(summed, joint, &std::pair<std::uint16_t, float>::first);
            if (same != summed.end()) {
                same->second += weight;
            } else {
                summed.emplace_back(joint, weight);
            }
        }
    }
    if (RestJoint(skin) && vertex < skin.named.size() && skin.named[vertex] != 0) {
        float left = 1.0f;
        for (const auto &[joint, weight] : summed) {
            left -= weight;
        }
        if (std::fabs(left) > 1e-6f) {
            summed.emplace_back(static_cast<std::uint16_t>(skin.frames.size()), left);
        }
    }
    if (summed.size() > 8) {
        std::ranges::sort(summed, [](const auto &a, const auto &b) { return std::fabs(a.second) > std::fabs(b.second); });
        summed.resize(8);
        *folded = true;
    }
    render::SkinWeights out;
    for (std::size_t k = 0; k < summed.size(); k++) {
        out.joints[k] = summed[k].first;
        out.weights[k] = summed[k].second;
    }
    return out;
}

} // namespace dc::game::skin_draw
