#pragma once

// The arithmetic of the model stage: matrices, rotations and the game's motion keys sampled as its evaluator samples them.
//
// Every result here lands in a published buffer or is compared with a threshold that decides what's published. Each sum is taken in a
// fixed order and in single precision, so a disc converts to the same bytes on every machine: a sum starts from -0, which keeps a sum of
// negative zeros negative, and nothing may be contracted into a fused multiply-add (the build turns contraction off for this stage).

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace noktus::convert {

/** A 4x4 transform, column by column, as glTF and the game's MDS records keep it. */
using Matrix = std::array<float, 16>;
/** A 3x3 basis, row by row. */
using Basis = std::array<std::array<float, 3>, 3>;
/** A rotation as glTF says it: x, y, z, then w. */
using Quaternion = std::array<float, 4>;
using Vector3 = std::array<float, 3>;

/** One key of a motion or weight channel, as the game's MOT and WGT files keep it: a frame, three words no reader uses, four lanes. */
struct MotionKey {
    std::uint32_t                               frame = 0;
    std::array<std::uint32_t, 3>                reserved{};
    std::array<float, 4>                        value{}; /**< A lane that isn't a number reads 0. */
    std::optional<std::array<std::uint32_t, 4>> words;   /**< The lanes' words, when one of them isn't a number. */
};

/** A channel of a MOT or WGT file: which frame (node) it drives, its target, its kind, three spare words, its keys. */
struct MotionChannel {
    std::string                  alias; /**< The file it's from. */
    std::int32_t                 frame = 0;
    std::int32_t                 target = 0;
    std::int32_t                 type = 0; /**< 0 rotation, 1 scale, 2 translation, 12 a vertex, others the game's own. */
    std::array<std::uint32_t, 3> reserved{};
    std::vector<MotionKey>       keys;
};

Matrix Identity();
/** a times b. */
Matrix Multiply(const Matrix &a, const Matrix &b);
/** The inverse by Gauss-Jordan elimination with partial pivoting; none for a singular matrix. */
std::optional<Matrix> Inverse(const Matrix &m);
/**
 * The game's inverse of a rigid transform (sceVu0InversMatrix): the turn transposed, the move carried back through it, the last element
 * kept. For a matrix that isn't rigid it isn't the inverse, and the game still takes it.
 */
Matrix RigidInverse(const Matrix &m);

/** A transform split into translation, rotation and scale; a mirrored one takes its mirror on x. */
struct Decomposed {
    Vector3    translation{};
    Quaternion rotation{};
    Vector3    scale{};
};
Decomposed Decompose(const Matrix &m);

Basis RotationBasis(const Quaternion &q);
Basis BasisOf(const Matrix &m);
Basis Product(const Basis &a, const Basis &b);
Basis Diagonal(const Vector3 &s);
/** The largest element difference of two bases, relative to their largest element. */
float Difference(const Basis &a, const Basis &b);
/** How far a basis is from a rotation followed by a scale along its axes. */
float Shear(const Basis &m);
/** An unsheared basis as a rotation and a scale. */
std::pair<Quaternion, Vector3> RotationAndScale(const Basis &m);

/** The game's quaternion interpolation: it snaps when the two are nearly opposite and blends linearly when they're nearly equal. */
Quaternion RetailSlerp(const Quaternion &first, Quaternion second, float t);
/** A retail rotation (w first, conjugated) as a unit glTF rotation. */
Quaternion StandardRotation(const std::array<float, 4> &value);
/** A key's lanes as glTF says them: a unit rotation, or x, y, z. */
std::vector<float> KeyValue(const MotionKey &key, bool rotation);
/** Samples a transform channel's keys at a source frame, as the game's evaluator does. */
std::vector<float> SampleTransform(std::span<const MotionKey> keys, bool rotation, float frame);

/** The first index whose key fails `before`, by the same halving search the data's converter has always made, which matters only for keys out of order. */
template <class Before>
std::size_t PartitionPoint(std::size_t size, Before before) {
    if (size == 0) {
        return 0;
    }
    std::size_t base = 0;
    while (size > 1) {
        const std::size_t half = size / 2;
        const std::size_t middle = base + half;
        base = before(middle) ? middle : base;
        size -= half;
    }
    return base + (before(base) ? 1 : 0);
}

/** A total order on floats, which tells -0 from 0. */
bool TotalLess(float a, float b);

} // namespace noktus::convert
