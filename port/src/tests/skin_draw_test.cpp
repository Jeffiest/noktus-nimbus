#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstring>
#include <vector>

#include <libvu0.h>

#include "mathutil.hpp"
#include "skin_draw.hpp"

namespace dc::test {

using namespace dc::game;

namespace {

// A matrix moved along x, as MotionProc2's bones and binds are.
struct Moved {
    float m[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};

    explicit Moved(float x) { m[3][0] = x; }
};

const int kVisualTag = 0;
const void *const kVisual = &kVisualTag;

// One pass over a mesh on frame 5, its parent frame 4 holding the chain, through frame 6 (a child of the holder) and frame 7 (a child of 6).
void Pass(float shift, bool learn_weights) {
    const Moved local(0.0f);
    skin_draw::Begin(kVisual, 5, 4, local.m);
    if (learn_weights && skin_draw::Learning(kVisual)) {
        skin_draw::Named(kVisual, 3); // a key on the holder
    }
    const Moved bind6(1.0f);
    const Moved bone6(1.0f + shift);
    skin_draw::Bone(kVisual, 6, 4, bone6.m, bind6.m);
    if (learn_weights && skin_draw::Learning(kVisual)) {
        skin_draw::Weight(kVisual, 0, 1.0f);
        skin_draw::Weight(kVisual, 1, 0.25f);
    }
    const Moved bind7(2.0f);
    const Moved bone7(2.0f + shift);
    skin_draw::Bone(kVisual, 7, 6, bone7.m, bind7.m);
    if (learn_weights && skin_draw::Learning(kVisual)) {
        skin_draw::Weight(kVisual, 1, 0.5f);
        skin_draw::Weight(kVisual, 4, 0.0f); // a key of no weight
    }
}

} // namespace

// The first pass teaches the skin: each frame a joint, its parent among the joints (-1 for the holder), its bind, and each vertex's weights; a
// later pass gives only this pass's bones.
TEST(SkinDraw, LearnsTheFirstPassThenTakesBones) {
    skin_draw::Forget(kVisual);
    Pass(0.0f, true);
    const skin_draw::Skin *skin = skin_draw::Posed(kVisual);
    ASSERT_NE(skin, nullptr);
    EXPECT_EQ(skin->frame, 5);
    EXPECT_EQ(skin->holder, 4);
    EXPECT_EQ(skin->frames, (std::vector<int>{6, 7}));
    EXPECT_EQ(skin->parents, (std::vector<std::int32_t>{-1, 0}));
    EXPECT_FLOAT_EQ(skin->binds[1][12], 2.0f);
    ASSERT_EQ(skin->influences.size(), 5U);
    EXPECT_EQ(skin->influences[0], (std::vector<std::pair<std::uint16_t, float>>{{0, 1.0f}}));
    EXPECT_EQ(skin->influences[1], (std::vector<std::pair<std::uint16_t, float>>{{0, 0.25f}, {1, 0.5f}}));
    // Named by the holder's key and by a key of no weight, the pass rewrites them though no bone moves them; vertex 2 no key names.
    EXPECT_EQ(skin->named, (std::vector<std::uint8_t>{1, 1, 0, 1, 1}));
    EXPECT_TRUE(skin->influences[3].empty() && skin->influences[4].empty());
    Pass(0.5f, true);
    skin = skin_draw::Posed(kVisual);
    ASSERT_NE(skin, nullptr);
    EXPECT_FLOAT_EQ(skin->bones[1][12], 2.5f);
    EXPECT_EQ(skin->influences[1].size(), 2U); // weights aren't learnt again
    skin_draw::Forget(kVisual);
}

// Two passes without a remake between them: the first was whole, and the second takes its bones.
TEST(SkinDraw, ASecondPassBeforeTheRemakeEndsLearning) {
    skin_draw::Forget(kVisual);
    Pass(0.0f, true);
    Pass(0.25f, true);
    const skin_draw::Skin *skin = skin_draw::Posed(kVisual);
    ASSERT_NE(skin, nullptr);
    EXPECT_EQ(skin->frames.size(), 2U);
    EXPECT_FLOAT_EQ(skin->bones[0][12], 1.25f);
    skin_draw::Forget(kVisual);
}

// A pass that goes otherwise than the first, or chains through a frame it hasn't posed, can't be posed on the GPU; a pass cut short isn't posed.
TEST(SkinDraw, AnUnexpectedPassIsNotPosed) {
    const Moved m(0.0f);
    skin_draw::Forget(kVisual);
    Pass(0.0f, true);
    ASSERT_NE(skin_draw::Posed(kVisual), nullptr);
    skin_draw::Begin(kVisual, 5, 4, m.m);
    skin_draw::Bone(kVisual, 7, 6, m.m, m.m);
    EXPECT_EQ(skin_draw::Posed(kVisual), nullptr);

    skin_draw::Forget(kVisual);
    skin_draw::Begin(kVisual, 5, 4, m.m);
    skin_draw::Bone(kVisual, 7, 6, m.m, m.m);
    EXPECT_EQ(skin_draw::Posed(kVisual), nullptr);

    skin_draw::Forget(kVisual);
    Pass(0.0f, true);
    ASSERT_NE(skin_draw::Posed(kVisual), nullptr);
    skin_draw::Begin(kVisual, 5, 4, m.m);
    skin_draw::Bone(kVisual, 6, 4, m.m, m.m);
    EXPECT_EQ(skin_draw::Posed(kVisual), nullptr);
    skin_draw::Forget(kVisual);
    EXPECT_EQ(skin_draw::Posed(kVisual), nullptr);
}

namespace {

render::Matrix4 Of(const float m[4][4]) {
    render::Matrix4 out{};
    std::memcpy(out.data(), m, sizeof(out));
    return out;
}

// Turned about z, scaled, then moved: as sceVu0FMATRIX holds it, by columns.
render::Matrix4 Placed(float angle, float scale, float x, float y, float z) {
    return {scale * std::cos(angle), scale * std::sin(angle), 0, 0, -scale * std::sin(angle), scale * std::cos(angle), 0, 0, 0, 0, scale, 0, x, y, z, 1};
}

std::array<float, 3> Apply(const render::Matrix4 &m, const std::array<float, 3> &v) {
    std::array<float, 3> out{};
    for (int r = 0; r < 3; r++) {
        out[r] = m[r] * v[0] + m[4 + r] * v[1] + m[8 + r] * v[2] + m[12 + r];
    }
    return out;
}

// MotionProc2 and SkinVertex as the game runs them (port/src/game/gameutil.cpp): the vertex carried into the holder's space by the mesh's local
// matrix, each weighted bone adding its move, out of the bind by its turn transposed about its own place, and back by the local matrix's rigid
// inverse.
std::array<float, 3> GameSkinned(const skin_draw::Skin &skin, std::uint32_t vertex, const std::array<float, 3> &rest) {
    // A vertex no key names, the holder's included, is never written: it stays as it is.
    if (vertex >= skin.named.size() || skin.named[vertex] == 0) {
        return rest;
    }
    sceVu0FMATRIX local;
    sceVu0FMATRIX back;
    std::memcpy(local, skin.local.data(), sizeof(local));
    sceVu0InversMatrix(back, local);
    const std::array<float, 3> source = Apply(Of(local), rest);
    std::array<float, 3>       deformed = source;
    for (const auto &[joint, weight] : skin.influences[vertex]) {
        sceVu0FMATRIX base;
        std::memcpy(base, skin.binds[joint].data(), sizeof(base));
        const std::array<float, 3> translation = {base[3][0], base[3][1], base[3][2]};
        sceVu0InversMatrix(base, base);
        base[3][0] = translation[0];
        base[3][1] = translation[1];
        base[3][2] = translation[2];
        std::array<float, 3> moved = {source[0] - translation[0], source[1] - translation[1], source[2] - translation[2]};
        moved = Apply(Of(base), moved);
        for (int r = 0; r < 3; r++) {
            moved[r] -= translation[r];
        }
        moved = Apply(skin.bones[joint], moved);
        for (int r = 0; r < 3; r++) {
            deformed[r] += (moved[r] - source[r]) * weight;
        }
    }
    return Apply(Of(back), deformed);
}

// What Noktus draws: each weight's joint times its inverse bind, and what's left below 1 at rest.
std::array<float, 3> PaletteSkinned(const skin_draw::Skin &skin, std::uint32_t vertex, const std::array<float, 3> &rest) {
    const std::vector<render::Matrix4> joints = skin_draw::Joints(skin);
    const std::vector<render::Matrix4> binds = skin_draw::InverseBinds(skin);
    bool                               folded = false;
    const render::SkinWeights          weights = skin_draw::VertexWeights(skin, vertex, &folded);
    std::array<float, 3>               out{};
    float                              still = 1.0f;
    for (std::size_t k = 0; k < 8; k++) {
        if (weights.weights[k] == 0.0f) {
            continue;
        }
        const std::array<float, 3> at = Apply(joints[weights.joints[k]], Apply(binds[weights.joints[k]], rest));
        for (int r = 0; r < 3; r++) {
            out[r] += weights.weights[k] * at[r];
        }
        still -= weights.weights[k];
    }
    for (int r = 0; r < 3; r++) {
        out[r] += still * rest[r];
    }
    return out;
}

skin_draw::Skin TwoBones(const render::Matrix4 &local) {
    skin_draw::Skin skin;
    skin.local = local;
    skin.frames = {6, 7};
    skin.parents = {-1, 0};
    skin.binds = {Placed(0.3f, 1.0f, 1, 0, 0), Placed(0.5f, 1.0f, 2, 1, 0)};
    skin.bones = {Placed(0.9f, 1.0f, 1, 0.5f, 0), Placed(1.4f, 1.1f, 2.5f, 1, 0.2f)};
    // Wholly on one bone; two summing to 0.6; two to 1.3; named on the holder alone; one bone keyed twice; named by no key at all.
    skin.influences = {{{0, 1.0f}}, {{0, 0.3f}, {1, 0.3f}}, {{0, 0.8f}, {1, 0.5f}}, {}, {{1, 0.5f}, {1, 0.25f}}, {}};
    skin.named = {1, 1, 1, 1, 1, 0};
    return skin;
}

} // namespace

// The palette Noktus is given poses every vertex where MotionProc2 does: weights summing to 1 or not, none, a bone keyed twice; with the mesh's
// local matrix rigid, and scaled, where what's left of a vertex needs a joint of its own.
TEST(SkinDraw, ThePalettePosesAsMotionProc2Does) {
    const std::array<float, 3> rest = {0.4f, -0.7f, 0.25f};
    for (const render::Matrix4 &local : {Placed(0.7f, 1.0f, 0.5f, 2, -1), Placed(0.7f, 1.5f, 0.5f, 2, -1)}) {
        const skin_draw::Skin skin = TwoBones(local);
        for (std::uint32_t vertex = 0; vertex < skin.influences.size(); vertex++) {
            const std::array<float, 3> game = GameSkinned(skin, vertex, rest);
            const std::array<float, 3> gpu = PaletteSkinned(skin, vertex, rest);
            for (int r = 0; r < 3; r++) {
                EXPECT_NEAR(gpu[r], game[r], 1e-4f) << "vertex " << vertex << " scale " << local[0] / std::cos(0.7f);
            }
        }
    }
    EXPECT_FALSE(skin_draw::RestJoint(TwoBones(Placed(0.7f, 1.0f, 0.5f, 2, -1))));
    EXPECT_TRUE(skin_draw::RestJoint(TwoBones(Placed(0.7f, 1.5f, 0.5f, 2, -1))));
}

// Route C (C3.3): a vertex posed on the CPU as skin.comp poses it: from where it rests, by its weights, what they leave below 1 at rest.
TEST(SkinDraw, PosesAVertexOnTheCpuAsTheGpuDoes) {
    skin_draw::Forget(kVisual);
    const float base[5][4] = {{0, 0, 0, 1}, {3, 1, 2, 1}, {0, 0, 0, 1}, {0, 0, 0, 1}, {0, 0, 0, 1}};
    const Moved local(0.0f);
    skin_draw::Begin(kVisual, 5, 4, local.m, base, 5);
    skin_draw::Forget(kVisual);
    // Learnt from a first pass that gives the base, then posed after a pass moving both bones 0.5 along x.
    skin_draw::Begin(kVisual, 5, 4, local.m, base, 5);
    const Moved bind6(1.0f);
    skin_draw::Bone(kVisual, 6, 4, bind6.m, bind6.m);
    skin_draw::Weight(kVisual, 1, 0.25f);
    const Moved bind7(2.0f);
    skin_draw::Bone(kVisual, 7, 6, bind7.m, bind7.m);
    skin_draw::Weight(kVisual, 1, 0.5f);
    ASSERT_NE(skin_draw::Posed(kVisual), nullptr);
    skin_draw::Begin(kVisual, 5, 4, local.m, base, 5);
    const Moved bone6(1.5f);
    skin_draw::Bone(kVisual, 6, 4, bone6.m, bind6.m);
    const Moved bone7(2.5f);
    skin_draw::Bone(kVisual, 7, 6, bone7.m, bind7.m);
    const skin_draw::Skin *skin = skin_draw::Posed(kVisual);
    ASSERT_NE(skin, nullptr);
    const std::vector<skin_draw::PaletteJoint> palette = skin_draw::Palette(*skin);
    const float rest_normal[3] = {0.0f, 0.0f, 1.0f};
    float       position[3];
    float       normal[3];
    ASSERT_TRUE(skin_draw::PoseVertex(*skin, palette, 1, rest_normal, position, normal));
    // Three quarters of it moved 0.5, a quarter left at rest; a move turns no normal.
    EXPECT_NEAR(position[0], 3.375f, 1e-6f);
    EXPECT_NEAR(position[1], 1.0f, 1e-6f);
    EXPECT_NEAR(position[2], 2.0f, 1e-6f);
    EXPECT_NEAR(normal[2], 1.0f, 1e-6f);
    // A vertex the skin has no rest for isn't posed.
    EXPECT_FALSE(skin_draw::PoseVertex(*skin, palette, 9, rest_normal, position, normal));
    skin_draw::Forget(kVisual);
}

// A turned joint turns a normal as it turns the points around it, unit length.
TEST(SkinDraw, TurnsNormalsWithTheirPoints) {
    skin_draw::Forget(kVisual);
    const float base[2][4] = {{0, 0, 0, 1}, {1, 0, 0, 1}};
    const Moved local(0.0f);
    const Moved bind(0.0f);
    const float turn[4][4] = {{0, 1, 0, 0}, {-1, 0, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    skin_draw::Begin(kVisual, 5, 4, local.m, base, 2);
    skin_draw::Bone(kVisual, 6, 4, turn, bind.m);
    skin_draw::Weight(kVisual, 0, 1.0f);
    skin_draw::Weight(kVisual, 1, 1.0f);
    const skin_draw::Skin *skin = skin_draw::Posed(kVisual);
    ASSERT_NE(skin, nullptr);
    const std::vector<skin_draw::PaletteJoint> palette = skin_draw::Palette(*skin);
    const float rest_normal[3] = {2.0f, 0.0f, 0.0f};
    float       origin[3];
    float       tip[3];
    float       normal[3];
    float       unused[3];
    ASSERT_TRUE(skin_draw::PoseVertex(*skin, palette, 0, rest_normal, origin, normal));
    ASSERT_TRUE(skin_draw::PoseVertex(*skin, palette, 1, rest_normal, tip, unused));
    for (int r = 0; r < 3; r++) {
        EXPECT_NEAR(normal[r], tip[r] - origin[r], 1e-6f) << r;
    }
    EXPECT_NEAR(std::fabs(normal[0]) + std::fabs(normal[1]), 1.0f, 1e-6f); // turned off x, not left on it
    skin_draw::Forget(kVisual);
}

// The CPU poses by every joint that carries a vertex, where the GPU's eight would leave some out.
TEST(SkinDraw, PosesByEveryJointOnTheCpu) {
    skin_draw::Forget(kVisual);
    const float base[1][4] = {{3, 1, 2, 1}};
    const Moved local(0.0f);
    skin_draw::Begin(kVisual, 5, 4, local.m, base, 1);
    // Ten joints, each a tenth of the vertex, the k-th moving it k tenths along x.
    for (int k = 1; k <= 10; k++) {
        const Moved bind(static_cast<float>(k));
        const Moved bone(static_cast<float>(k) + 0.1f * static_cast<float>(k));
        skin_draw::Bone(kVisual, 5 + k, k == 1 ? 4 : 4 + k, bone.m, bind.m);
        skin_draw::Weight(kVisual, 0, 0.1f);
    }
    const skin_draw::Skin *skin = skin_draw::Posed(kVisual);
    ASSERT_NE(skin, nullptr);
    const float rest_normal[3] = {0.0f, 1.0f, 0.0f};
    float       position[3];
    float       normal[3];
    ASSERT_TRUE(skin_draw::PoseVertex(*skin, skin_draw::Palette(*skin), 0, rest_normal, position, normal));
    EXPECT_NEAR(position[0], 3.55f, 1e-5f);
    EXPECT_NEAR(position[1], 1.0f, 1e-5f);
    EXPECT_NEAR(position[2], 2.0f, 1e-5f);
    skin_draw::Forget(kVisual);
}

// A joint flattened to nothing along z turns normals by its own columns, as Noktus's palette does: what's left of one made unit length, one
// flattened wholly left as it rests.
TEST(SkinDraw, AFlattenedJointKeepsNormalsReadable) {
    skin_draw::Forget(kVisual);
    const float base[1][4] = {{0, 0, 0, 1}};
    const Moved local(0.0f);
    const Moved bind(0.0f);
    const float flat[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 1}};
    skin_draw::Begin(kVisual, 5, 4, local.m, base, 1);
    skin_draw::Bone(kVisual, 6, 4, flat, bind.m);
    skin_draw::Weight(kVisual, 0, 1.0f);
    const skin_draw::Skin *skin = skin_draw::Posed(kVisual);
    ASSERT_NE(skin, nullptr);
    const std::vector<skin_draw::PaletteJoint> palette = skin_draw::Palette(*skin);
    float       position[3];
    float       normal[3];
    const float slanted[3] = {1.0f, 0.0f, 1.0f};
    ASSERT_TRUE(skin_draw::PoseVertex(*skin, palette, 0, slanted, position, normal));
    EXPECT_NEAR(normal[0], 1.0f, 1e-6f);
    EXPECT_NEAR(normal[2], 0.0f, 1e-6f);
    const float upward[3] = {0.0f, 0.0f, 1.0f};
    ASSERT_TRUE(skin_draw::PoseVertex(*skin, palette, 0, upward, position, normal));
    EXPECT_NEAR(normal[2], 1.0f, 1e-6f);
    skin_draw::Forget(kVisual);
}

} // namespace dc::test
