#pragma once

/**
 * @file
 * Skinned models posed on the GPU (docs/MODEL_FRAMEWORK.md, "Skinning"): what MotionProc2 skins on the CPU, learnt as it does it, so a model's mesh
 * is drawn posed by Noktus from the game's own bones rather than rewritten each tick. DC_GPU_SKINNING=0 skins them on the CPU, for comparing.
 */

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "render/types.hpp"

namespace dc::game::skin_draw {

/** What a model's skin is, learnt from MotionProc2's first pass over it, and its bones as the last pass left them. */
struct Skin {
    int                    frame = -1;    /**< The skinned mesh's frame. */
    int                    holder = -1;   /**< Its parent, where the game's chain starts as the identity. */
    render::Matrix4        local{};       /**< The mesh's local matrix as it was made, which the game skins from and back to. */
    std::vector<int>       frames;        /**< Per joint: the frame it is. */
    std::vector<std::int32_t> parents;    /**< Per joint: its parent among the joints, -1 for the holder. */
    std::vector<render::Matrix4> binds;   /**< Per joint: the bind pose chained from the holder. */
    std::vector<render::Matrix4> bones;   /**< Per joint: this pass's pose chained from the holder. */
    std::vector<std::vector<std::pair<std::uint16_t, float>>> influences; /**< Per vertex of the model: its joints and weights. */
    std::vector<std::uint8_t> named;      /**< Per vertex of the model: whether a key names it, the holder's included, so the pass moves it at all. */
    std::vector<std::array<float, 3>> rest; /**< Per vertex of the model: where it rests, the base MotionProc2 skins from. */
    std::vector<std::vector<std::pair<std::uint16_t, float>>> carried; /**< Per vertex of the model: Influences, kept once the skin is posed. */
    std::size_t cursor = 0;               /**< Joints this pass has reached. */
    bool        learning = true;          /**< Its first pass is still being learnt. */
    bool        broken = false;           /**< A pass didn't go as the first did: it isn't posed on the GPU. */
};

/** Whether skinned models are posed on the GPU: unless DC_GPU_SKINNING=0. */
bool On();

/** Whether each GPU pose is checked against the CPU's skinning, the largest difference reported (DC_GPU_SKINNING_CHECK=1). */
bool Checking();

/** While building a model that may be skinned (CreateVisual): its visuals keep their indices. */
class KeepIndices {
public:
    explicit KeepIndices(bool keep);
    ~KeepIndices();
    KeepIndices(const KeepIndices &) = delete;
    KeepIndices &operator=(const KeepIndices &) = delete;

private:
    bool before_;
};

/** Whether the visual being built keeps its indices. */
bool KeepingIndices();

/** Whether MotionProc2 skins the visual at all, posed or not: a morph on the GPU would show it unskinned. */
bool Known(const void *visual);

/** A visual made at this address: whatever was learnt of one before it is forgotten. */
void Forget(const void *visual);

/** MotionProc2, at the start of a mesh's pass: the mesh's frame, its parent, its local matrix as it was made, and its `count` vertices at rest. */
void Begin(const void *visual, int frame, int holder, const float local[4][4], const float (*base)[4] = nullptr, int count = 0);

/** MotionProc2, for each frame the pass chains through after the holder: its parent frame, this pass's bone, and the bind pose chained. */
void Bone(const void *visual, int frame, int parent, const float bone[4][4], const float bind[4][4]);

/** MotionProc2, while the first pass is learnt: a weight of the last bone given, on a vertex of the model. */
void Weight(const void *visual, std::uint32_t vertex, float weight);

/** MotionProc2, while the first pass is learnt: a vertex a key on the holder names, which the pass rewrites though no bone moves it. */
void Named(const void *visual, std::uint32_t vertex);

/** Whether the first pass is being learnt, so weights are wanted. */
bool Learning(const void *visual);

/** At the remake: the visual's skin, if a whole pass has been made over it and it can be posed on the GPU; learning ends here. */
const Skin *Posed(const void *visual);

/**
 * Whether the skin's weights left below 1 need a joint of their own. MotionProc2 puts what's left of a vertex at rigid-inverse(local) x local x
 * its place, which is its place only while the mesh's local matrix is rigid.
 */
bool RestJoint(const Skin &skin);

/**
 * Noktus's joints for this pass, whose product with InverseBinds is MotionProc2's own step: per joint rigid-inverse(local) x its bone, the rigid
 * inverse being sceVu0InversMatrix's (the turn transposed); with RestJoint, last, rigid-inverse(local) x local.
 */
std::vector<render::Matrix4> Joints(const Skin &skin);

/** Each joint's inverse bind: rigid-inverse(its bind) x local; with RestJoint, the identity. */
std::vector<render::Matrix4> InverseBinds(const Skin &skin);

/** Each joint's parent among them; with RestJoint, -1. */
std::vector<std::int32_t> Parents(const Skin &skin);

/**
 * A vertex of the model's joints and weights for Noktus: a joint keyed twice once, its weights added as MotionProc2 adds them; with RestJoint, for a
 * vertex a key names, what's left below 1 on it (one no key names the pass never touches, so it stays at rest); past eight, the heaviest eight,
 * *folded set.
 */
render::SkinWeights VertexWeights(const Skin &skin, std::uint32_t vertex, bool *folded);

/** A vertex of the model's joints and weights, every one, a joint keyed twice summed and the rest joint's share added: VertexWeights's before it keeps
 * eight. */
std::vector<std::pair<std::uint16_t, float>> Influences(const Skin &skin, std::uint32_t vertex);

/** A joint as skin.comp poses with it (Noktus's WritePalette): Joints x InverseBinds, and the inverse transpose of its turn for normals, by column. */
struct PaletteJoint {
    render::Matrix4                     skin{};
    std::array<std::array<float, 3>, 3> normal{};
};

/** This pass's palette. */
std::vector<PaletteJoint> Palette(const Skin &skin);

/**
 * Route C (C3.3): a vertex of the model posed on the CPU as skin.comp poses it on the GPU, for a model that can't be posed there (a corner past eight
 * joints, a mesh rewritten before its skin was whole): from where it rests, by every joint that carries it, what its weights leave below 1 staying at
 * rest; its normal `rest_normal` turned with them and made unit length again. False, nothing written, for a vertex the skin has no rest for.
 */
bool PoseVertex(const Skin &skin, const std::vector<PaletteJoint> &palette, std::uint32_t vertex, const float rest_normal[3], float position[3],
                float normal[3]);

} // namespace dc::game::skin_draw
