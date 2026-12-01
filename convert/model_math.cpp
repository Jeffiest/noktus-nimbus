#include "model_math.hpp"

#include <bit>
#include <cmath>
#include <utility>

namespace noktus::convert {

namespace {

// Rust-style max and clamp as the data's converter used them: max ignores a NaN on either side, clamp keeps one.
float Max(float a, float b) {
    if (std::isnan(a)) {
        return b;
    }
    if (std::isnan(b)) {
        return a;
    }
    return a > b ? a : b;
}

float Clamp(float value, float low, float high) {
    if (value < low) {
        value = low;
    }
    if (value > high) {
        value = high;
    }
    return value;
}

// The index of the largest of `count` values, the last of equals, by the total order.
template <class Value>
std::size_t LastLargest(std::size_t count, Value value) {
    std::size_t best = 0;
    for (std::size_t i = 1; i < count; i++) {
        if (!TotalLess(value(i), value(best))) {
            best = i;
        }
    }
    return best;
}

float SquaredLength(const float *values, std::size_t count) {
    float sum = -0.0f;
    for (std::size_t i = 0; i < count; i++) {
        sum += values[i] * values[i];
    }
    return sum;
}

} // namespace

bool TotalLess(float a, float b) {
    auto key = [](float value) {
        const auto bits = std::bit_cast<std::int32_t>(value);
        return bits ^ static_cast<std::int32_t>(static_cast<std::uint32_t>(bits >> 31) >> 1);
    };
    return key(a) < key(b);
}

Matrix Identity() {
    return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
}

Matrix Multiply(const Matrix &a, const Matrix &b) {
    Matrix out{};
    for (int column = 0; column < 4; column++) {
        for (int row = 0; row < 4; row++) {
            for (int k = 0; k < 4; k++) {
                out[column * 4 + row] += a[k * 4 + row] * b[column * 4 + k];
            }
        }
    }
    return out;
}

std::optional<Matrix> Inverse(const Matrix &m) {
    std::array<std::array<float, 8>, 4> rows{};
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            rows[r][c] = m[c * 4 + r];
        }
        rows[r][r + 4] = 1;
    }
    for (int c = 0; c < 4; c++) {
        const std::size_t pivot = c + LastLargest(4 - c, [&](std::size_t i) { return std::fabs(rows[c + i][c]); });
        std::swap(rows[c], rows[pivot]);
        const float divisor = rows[c][c];
        if (std::fabs(divisor) < 1e-20f) {
            return std::nullopt;
        }
        for (float &value : rows[c]) {
            value /= divisor;
        }
        for (int r = 0; r < 4; r++) {
            if (r != c) {
                const float                 factor = rows[r][c];
                const std::array<float, 8> &pivot_row = rows[c];
                for (int k = 0; k < 8; k++) {
                    rows[r][k] -= factor * pivot_row[k];
                }
            }
        }
    }
    Matrix out{};
    for (int i = 0; i < 16; i++) {
        out[i] = rows[i % 4][4 + i / 4];
    }
    return out;
}

Matrix RigidInverse(const Matrix &m) {
    Matrix out{};
    for (int column = 0; column < 3; column++) {
        for (int row = 0; row < 3; row++) {
            out[column * 4 + row] = m[row * 4 + column];
        }
    }
    for (int row = 0; row < 3; row++) {
        out[12 + row] = -(out[row] * m[12] + out[4 + row] * m[13] + out[8 + row] * m[14]);
    }
    out[15] = m[15];
    return out;
}

Decomposed Decompose(const Matrix &m) {
    Decomposed out;
    for (int c = 0; c < 3; c++) {
        out.scale[c] = std::sqrt(m[c * 4] * m[c * 4] + m[c * 4 + 1] * m[c * 4 + 1] + m[c * 4 + 2] * m[c * 4 + 2]);
    }
    const float determinant =
        m[0] * (m[5] * m[10] - m[9] * m[6]) - m[4] * (m[1] * m[10] - m[9] * m[2]) + m[8] * (m[1] * m[6] - m[5] * m[2]);
    if (determinant < 0) {
        out.scale[0] = -out.scale[0];
    }
    std::array<float, 9> r{};
    for (int i = 0; i < 9; i++) {
        const float scale = out.scale[i / 3];
        r[i] = m[(i / 3) * 4 + i % 3] / (std::fabs(scale) > 1e-20f ? scale : 1.0f);
    }
    const float trace = r[0] + r[4] + r[8];
    Quaternion  q{};
    if (trace > 0) {
        const float s = std::sqrt(trace + 1) * 2;
        q = {(r[5] - r[7]) / s, (r[6] - r[2]) / s, (r[1] - r[3]) / s, s / 4};
    } else {
        const std::size_t i = LastLargest(3, [&](std::size_t a) { return r[a * 3 + a]; });
        const std::size_t j = (i + 1) % 3;
        const std::size_t k = (i + 2) % 3;
        const float       s = std::sqrt(Max(1 + r[i * 3 + i] - r[j * 3 + j] - r[k * 3 + k], 0)) * 2;
        q[i] = s / 4;
        q[j] = (r[i * 3 + j] + r[j * 3 + i]) / s;
        q[k] = (r[i * 3 + k] + r[k * 3 + i]) / s;
        q[3] = (r[j * 3 + k] - r[k * 3 + j]) / s;
    }
    const float norm = std::sqrt(SquaredLength(q.data(), 4));
    if (norm > 1e-20f) {
        for (float &value : q) {
            value /= norm;
        }
    } else {
        q = {0, 0, 0, 1};
    }
    out.rotation = q;
    out.translation = {m[12], m[13], m[14]};
    return out;
}

Basis RotationBasis(const Quaternion &q) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    return {{
        {1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y)},
        {2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x)},
        {2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)},
    }};
}

Basis BasisOf(const Matrix &m) {
    Basis out{};
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) {
            out[r][c] = m[c * 4 + r];
        }
    }
    return out;
}

Basis Product(const Basis &a, const Basis &b) {
    Basis out{};
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) {
            float sum = -0.0f;
            for (int k = 0; k < 3; k++) {
                sum += a[r][k] * b[k][c];
            }
            out[r][c] = sum;
        }
    }
    return out;
}

Basis Diagonal(const Vector3 &s) {
    Basis out{};
    for (int r = 0; r < 3; r++) {
        out[r][r] = s[r];
    }
    return out;
}

float Difference(const Basis &a, const Basis &b) {
    float size = 1;
    for (const auto &row : a) {
        for (float value : row) {
            size = Max(size, std::fabs(value));
        }
    }
    float worst = 0;
    for (int i = 0; i < 9; i++) {
        worst = Max(worst, std::fabs(a[i / 3][i % 3] - b[i / 3][i % 3]));
    }
    return worst / size;
}

float Shear(const Basis &m) {
    Basis g{};
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) {
            float sum = -0.0f;
            for (int k = 0; k < 3; k++) {
                sum += m[k][r] * m[k][c];
            }
            g[r][c] = sum;
        }
    }
    float worst = 0;
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) {
            const float scale = std::sqrt(g[r][r] * g[c][c]);
            if (r != c && scale > 1e-12f) {
                worst = Max(worst, std::fabs(g[r][c]) / scale);
            }
        }
    }
    return worst;
}

std::pair<Quaternion, Vector3> RotationAndScale(const Basis &m) {
    Matrix column{};
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) {
            column[c * 4 + r] = m[r][c];
        }
    }
    column[15] = 1;
    const Decomposed decomposed = Decompose(column);
    return {decomposed.rotation, decomposed.scale};
}

Quaternion RetailSlerp(const Quaternion &first, Quaternion second, float t) {
    float cosine = -0.0f;
    for (int i = 0; i < 4; i++) {
        cosine += first[i] * second[i];
    }
    if (cosine < 0) {
        cosine = -cosine;
        for (float &value : second) {
            value = -value;
        }
    }
    if (cosine < 0.01f) {
        return second;
    }
    float from = 1 - t;
    float to = t;
    if (1 - cosine > 0.01f) {
        const float angle = std::acos(Clamp(cosine, -1, 1));
        const float inverse = 1 / std::sin(angle);
        from = inverse * std::sin((1 - t) * angle);
        to = inverse * std::sin(t * angle);
    }
    Quaternion out{};
    for (int i = 0; i < 4; i++) {
        out[i] = from * first[i] + to * second[i];
    }
    return out;
}

Quaternion StandardRotation(const std::array<float, 4> &v) {
    Quaternion  q = {-v[1], -v[2], -v[3], v[0]};
    const float norm = std::sqrt(SquaredLength(q.data(), 4));
    if (norm > 1e-20f) {
        for (float &value : q) {
            value /= norm;
        }
        return q;
    }
    return {0, 0, 0, 1};
}

std::vector<float> KeyValue(const MotionKey &key, bool rotation) {
    if (rotation) {
        const Quaternion q = StandardRotation(key.value);
        return {q.begin(), q.end()};
    }
    return {key.value[0], key.value[1], key.value[2]};
}

std::vector<float> SampleTransform(std::span<const MotionKey> keys, bool rotation, float frame) {
    const std::size_t upper = PartitionPoint(keys.size(), [&](std::size_t i) { return static_cast<float>(keys[i].frame) <= frame; });
    if (upper == 0) {
        return KeyValue(keys[0], rotation);
    }
    if (upper == keys.size()) {
        return KeyValue(keys[upper - 1], rotation);
    }
    const MotionKey &a = keys[upper - 1];
    const MotionKey &b = keys[upper];
    const float      start = static_cast<float>(a.frame);
    const float      end = static_cast<float>(b.frame);
    const float      t = (frame - start) / (end - start);
    const std::vector<float> x = KeyValue(a, rotation);
    const std::vector<float> y = KeyValue(b, rotation);
    if (rotation) {
        if (t <= 0.001f) {
            return x;
        }
        if (t >= 0.999f) {
            return y;
        }
        Quaternion  q = RetailSlerp({x[0], x[1], x[2], x[3]}, {y[0], y[1], y[2], y[3]}, t);
        const float norm = std::sqrt(SquaredLength(q.data(), 4));
        for (float &value : q) {
            value /= norm;
        }
        return {q.begin(), q.end()};
    }
    return {x[0] * (1 - t) + y[0] * t, x[1] * (1 - t) + y[1] * t, x[2] * (1 - t) + y[2] * t};
}

} // namespace noktus::convert
