#pragma once

/**
 * @file
 * Shape keys posed on the GPU (docs/MODEL_FRAMEWORK.md, "Shape keys on the GPU"; M2): where MotionProc's vertex channels move a model's
 * vertices (MOTION_KEY_VERTEX), the frame's key, next key and how far between are noted here instead of the vertices being rewritten, and the
 * visual's remake poses its mesh by morph targets built from the motion's keys (game/visualvu1.cpp). DC_GPU_MORPHS=0 moves them on the CPU,
 * for comparing.
 */

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace dc::game {

struct Mot_List;

namespace morph_draw {

/** Whether vertex channels pose meshes on the GPU: unless DC_GPU_MORPHS=0. */
bool On();

/** A frame's vertex channels at a moment of their motion: the first of them, and its key and next key with how far between (MotionProc's). */
struct Pending {
    const Mot_List *first = nullptr;
    int             key = 0;
    int             next = 0;
    float           t = 0.0f;
};

/** Whether a visual's vertex channels go to the GPU: on, and its remake hasn't turned them away (Refuse). */
bool Wants(const void *visual);

/** Notes what MotionProc met for a visual this tick, for its remake. */
void Note(const void *visual, const Pending &pending);

/** What was noted for a visual since its last remake, taken. */
std::optional<Pending> Take(const void *visual);

/** A visual whose mesh can't be morphed on the GPU: its vertex channels are rewritten on the CPU from now on. */
void Refuse(const void *visual);

/** A visual's morph targets so far: where each motion's begin (by its first vertex channel), and every target's offset for each of its corners. */
struct Targets {
    struct Motion {
        std::uint32_t first = 0; /**< Its first target. */
        std::uint64_t print = 0; /**< Its first channel's keys, hashed. */
    };
    std::map<const Mot_List *, Motion> first;
    std::vector<std::array<float, 3>>  offsets;
    std::size_t                        count = 0;
    std::vector<std::uint32_t>         moved; /**< The MDT vertices its motions move, every one the same. */
};
Targets &TargetsOf(const void *visual);

/** DC_GPU_MORPHS_CHECK=1: each visual first morphed on the GPU, or turned to the CPU, said with the running counts. */
bool Checking();
void Counted(bool on_gpu);

/** Forgets a visual, made again. */
void Forget(const void *visual);

} // namespace morph_draw

} // namespace dc::game
