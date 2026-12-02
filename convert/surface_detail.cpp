#include "surface_detail.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

#include "model_records.hpp"

namespace noktus::convert {

namespace {

// A separable Gaussian blur, the edges held.
std::vector<float> Blur(const std::vector<float> &in, std::size_t width, std::size_t height, float sigma) {
    const int          radius = static_cast<int>(sigma * 3.0f) + 1;
    std::vector<float> kernel;
    float              sum = 0.0f;
    for (int i = -radius; i <= radius; i++) {
        kernel.push_back(std::exp(-static_cast<float>(i * i) / (2.0f * sigma * sigma)));
        sum += kernel.back();
    }
    for (float &value : kernel) {
        value /= sum;
    }
    const auto clamp = [](std::ptrdiff_t at, std::size_t size) { return static_cast<std::size_t>(std::clamp<std::ptrdiff_t>(at, 0, static_cast<std::ptrdiff_t>(size) - 1)); };
    std::vector<float> across(in.size());
    for (std::size_t y = 0; y < height; y++) {
        for (std::size_t x = 0; x < width; x++) {
            float value = 0.0f;
            for (int i = -radius; i <= radius; i++) {
                value += kernel[i + radius] * in[y * width + clamp(static_cast<std::ptrdiff_t>(x) + i, width)];
            }
            across[y * width + x] = value;
        }
    }
    std::vector<float> out(in.size());
    for (std::size_t y = 0; y < height; y++) {
        for (std::size_t x = 0; x < width; x++) {
            float value = 0.0f;
            for (int i = -radius; i <= radius; i++) {
                value += kernel[i + radius] * across[clamp(static_cast<std::ptrdiff_t>(y) + i, height) * width + x];
            }
            out[y * width + x] = value;
        }
    }
    return out;
}

unsigned char Encode(float component) {
    return static_cast<unsigned char>(std::clamp(std::lround((component + 1.0f) * 127.5f), 0L, 255L));
}

// A picture's height as surface detail reads it: the brightness less a wide blur of it (the painted light and shadow), blurred narrowly.
std::vector<float> Height(const Rgba8 &picture) {
    const std::size_t  width = picture.width;
    const std::size_t  height = picture.height;
    std::vector<float> brightness(width * height);
    for (std::size_t i = 0; i < brightness.size(); i++) {
        brightness[i] = (0.299f * picture.rgba[i * 4] + 0.587f * picture.rgba[i * 4 + 1] + 0.114f * picture.rgba[i * 4 + 2]) / 255.0f;
    }
    const std::vector<float> broad = Blur(brightness, width, height, 6.0f);
    for (std::size_t i = 0; i < brightness.size(); i++) {
        brightness[i] -= broad[i];
    }
    return Blur(brightness, width, height, 0.6f);
}

// The block's sixteen values in BC4: the least and most as its ends, in the eight-step mode, each texel the nearest step.
void Bc4Block(const std::array<unsigned char, 16> &values, unsigned char *out) {
    const auto [least, most] = std::ranges::minmax(values);
    out[0] = most;
    out[1] = least;
    std::array<int, 8> steps = {most, least};
    for (int i = 1; i < 7; i++) {
        steps[i + 1] = ((7 - i) * most + i * least + 3) / 7;
    }
    std::uint64_t picks = 0;
    for (int t = 0; t < 16; t++) {
        int best = 0;
        for (int i = 1; i < 8; i++) {
            if (std::abs(steps[i] - values[t]) < std::abs(steps[best] - values[t])) {
                best = i;
            }
        }
        picks |= static_cast<std::uint64_t>(best) << (3 * t);
    }
    for (int i = 0; i < 6; i++) {
        out[2 + i] = static_cast<unsigned char>(picks >> (8 * i));
    }
}

// The block at (bx, by) of a channel, its texels past the edge repeating the edge's.
template <typename At> std::array<unsigned char, 16> Gather(std::uint32_t width, std::uint32_t height, std::uint32_t bx, std::uint32_t by, At at) {
    std::array<unsigned char, 16> values{};
    for (std::uint32_t i = 0; i < 16; i++) {
        values[i] = at(std::min(bx * 4 + i % 4, width - 1), std::min(by * 4 + i / 4, height - 1));
    }
    return values;
}

} // namespace

Plane OcclusionMap(const Rgba8 &picture) {
    const std::vector<float> lifted = Height(picture);
    const std::vector<float> around = Blur(lifted, picture.width, picture.height, 2.0f);
    Plane                    out{picture.width, picture.height, std::vector<unsigned char>(lifted.size())};
    for (std::size_t i = 0; i < lifted.size(); i++) {
        // Only creases: what lies a little below its surroundings is the texture's own grain, which the normal map already shades.
        const float depth = std::max(around[i] - lifted[i] - 0.02f, 0.0f);
        out.values[i] = static_cast<unsigned char>(std::lround(std::max(1.0f - depth * 4.0f, 0.4f) * 255.0f));
    }
    return out;
}

std::vector<Plane> OcclusionLevels(Plane top) {
    std::vector<Plane> levels;
    levels.push_back(std::move(top));
    while (levels.back().width > 1 || levels.back().height > 1) {
        const Plane        &above = levels.back();
        const std::uint32_t width = std::max(above.width / 2, 1u);
        const std::uint32_t height = std::max(above.height / 2, 1u);
        Plane               below{width, height, std::vector<unsigned char>(std::size_t(width) * height)};
        for (std::uint32_t y = 0; y < height; y++) {
            for (std::uint32_t x = 0; x < width; x++) {
                unsigned sum = 0;
                for (std::uint32_t d = 0; d < 4; d++) {
                    sum += above.values[std::size_t(std::min(y * 2 + d / 2, above.height - 1)) * above.width + std::min(x * 2 + d % 2, above.width - 1)];
                }
                below.values[std::size_t(y) * width + x] = static_cast<unsigned char>((sum + 2) / 4);
            }
        }
        levels.push_back(std::move(below));
    }
    return levels;
}

Bytes EncodeBc4(const Plane &plane) {
    const std::uint32_t across = (plane.width + 3) / 4;
    const std::uint32_t down = (plane.height + 3) / 4;
    Bytes               out(std::size_t(across) * down * 8);
    for (std::uint32_t by = 0; by < down; by++) {
        for (std::uint32_t bx = 0; bx < across; bx++) {
            Bc4Block(Gather(plane.width, plane.height, bx, by, [&](std::uint32_t x, std::uint32_t y) { return plane.values[std::size_t(y) * plane.width + x]; }),
                     &out[(std::size_t(by) * across + bx) * 8]);
        }
    }
    return out;
}

Bytes EncodeBc5(const Rgba8 &normal) {
    const std::uint32_t across = (normal.width + 3) / 4;
    const std::uint32_t down = (normal.height + 3) / 4;
    Bytes               out(std::size_t(across) * down * 16);
    for (std::uint32_t by = 0; by < down; by++) {
        for (std::uint32_t bx = 0; bx < across; bx++) {
            for (std::size_t c = 0; c < 2; c++) {
                Bc4Block(Gather(normal.width, normal.height, bx, by,
                                [&](std::uint32_t x, std::uint32_t y) { return normal.rgba[(std::size_t(y) * normal.width + x) * 4 + c]; }),
                         &out[(std::size_t(by) * across + bx) * 16 + c * 8]);
            }
        }
    }
    return out;
}

Rgba8 NormalMap(const Rgba8 &picture) {
    const std::size_t        width = picture.width;
    const std::size_t        height = picture.height;
    const std::vector<float> lifted = Height(picture);
    // Slopes as the prototype took them: the difference across a texel's neighbours, one-sided at the edges, nothing across a single texel.
    const auto slope = [&](std::size_t x, std::size_t y, bool down) {
        const std::size_t size = down ? height : width;
        const std::size_t at = down ? y : x;
        if (size < 2) {
            return 0.0f;
        }
        const auto value = [&](std::size_t i) { return down ? lifted[i * width + x] : lifted[y * width + i]; };
        if (at == 0) {
            return value(1) - value(0);
        }
        if (at == size - 1) {
            return value(size - 1) - value(size - 2);
        }
        return (value(at + 1) - value(at - 1)) * 0.5f;
    };
    constexpr float kSteep = 6.0f;
    Rgba8           out{static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), Bytes(width * height * 4)};
    for (std::size_t y = 0; y < height; y++) {
        for (std::size_t x = 0; x < width; x++) {
            std::array<float, 3> normal = {-slope(x, y, false) * kSteep, -slope(x, y, true) * kSteep, 1.0f};
            const float          length = std::sqrt(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
            unsigned char       *texel = &out.rgba[(y * width + x) * 4];
            for (std::size_t c = 0; c < 3; c++) {
                texel[c] = Encode(normal[c] / length);
            }
            texel[3] = 255;
        }
    }
    return out;
}

std::vector<Rgba8> NormalLevels(Rgba8 top) {
    std::vector<Rgba8> levels;
    levels.push_back(std::move(top));
    while (levels.back().width > 1 || levels.back().height > 1) {
        const Rgba8        &above = levels.back();
        const std::uint32_t width = std::max(above.width / 2, 1u);
        const std::uint32_t height = std::max(above.height / 2, 1u);
        Rgba8               below{width, height, Bytes(std::size_t(width) * height * 4)};
        for (std::uint32_t y = 0; y < height; y++) {
            for (std::uint32_t x = 0; x < width; x++) {
                std::array<float, 3> sum = {0.0f, 0.0f, 0.0f};
                for (std::uint32_t dy = 0; dy < 2; dy++) {
                    for (std::uint32_t dx = 0; dx < 2; dx++) {
                        const std::uint32_t sx = std::min(x * 2 + dx, above.width - 1);
                        const std::uint32_t sy = std::min(y * 2 + dy, above.height - 1);
                        for (std::size_t c = 0; c < 3; c++) {
                            sum[c] += above.rgba[(std::size_t(sy) * above.width + sx) * 4 + c] / 127.5f - 1.0f;
                        }
                    }
                }
                const float    length = std::sqrt(sum[0] * sum[0] + sum[1] * sum[1] + sum[2] * sum[2]);
                unsigned char *texel = &below.rgba[(std::size_t(y) * width + x) * 4];
                for (std::size_t c = 0; c < 3; c++) {
                    texel[c] = Encode(length > 1e-6f ? sum[c] / length : (c == 2 ? 1.0f : 0.0f));
                }
                texel[3] = 255;
            }
        }
        levels.push_back(std::move(below));
    }
    return levels;
}

bool WorldModel(std::string_view alias) {
    const std::string lower = LowerAscii(alias);
    if (IsCharacter(lower) || CharacterParent(lower)) {
        return false;
    }
    for (const std::string_view part : {"/chara/", "/effect", "esys", "cursor"}) {
        if (lower.find(part) != std::string::npos) {
            return false;
        }
    }
    if (lower.starts_with("gedit/") || lower.starts_with("dun/mpd_pack/")) {
        return true;
    }
    // A dungeon's own folder (dun/d01/...), not the shared ones beside them.
    return lower.size() > 6 && lower.starts_with("dun/d") && lower[5] >= '0' && lower[5] <= '9' && lower[6] >= '0' && lower[6] <= '9';
}

} // namespace noktus::convert
