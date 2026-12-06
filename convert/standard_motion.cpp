#include "standard_motion.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <format>
#include <set>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "gltf_builder.hpp"

namespace noktus::convert {

using Json = nlohmann::json;

namespace {

constexpr std::uint32_t kRotation = 0;
constexpr std::uint32_t kScale = 1;
constexpr std::uint32_t kTranslation = 2;

// A rotation key further from unit length than this keeps the game's words: glTF wants unit quaternions.
constexpr double kUnitSlack = 5e-5;

// A transform channel on a frame past this keeps the game's words: each frame up to the highest is a node, and the PAL disc's motions move
// frames up to 299.
constexpr std::uint32_t kMostFrames = 4096;

float AsFloat(std::uint32_t word) {
    return std::bit_cast<float>(word);
}

// The key's time in glTF: its frame / 30 s, kept only where the frame comes back from it (port/src/data/standard_motions.cpp, FrameOf).
bool TimeHolds(std::uint32_t frame) {
    const float seconds = static_cast<float>(frame) / 30.0f;
    return std::llround(static_cast<double>(seconds) * 30.0) == static_cast<long long>(frame);
}

struct Writer {
    Bytes bin;
    Json  views = Json::array();
    Json  accessors = Json::array();

    std::size_t View(std::span<const std::uint32_t> words) {
        while (bin.size() % 4 != 0) {
            bin.push_back(0);
        }
        const std::size_t at = bin.size();
        bin.resize(at + words.size() * 4);
        for (std::size_t i = 0; i < words.size(); i++) {
            PutWord(bin, at + i * 4, words[i]);
        }
        views.push_back({{"buffer", 0}, {"byteOffset", at}, {"byteLength", words.size() * 4}});
        return views.size() - 1;
    }

    std::size_t Floats(std::span<const std::uint32_t> words, std::size_t count, const char *type) {
        accessors.push_back({{"bufferView", View(words)}, {"componentType", 5126}, {"count", count}, {"type", type}});
        return accessors.size() - 1;
    }
};

} // namespace

Bytes MotionGlb(std::span<const std::uint32_t> words, std::size_t channels) {
    if (channels == 0 || words.size() < channels * 4) {
        Fail("a motion of {} words can't hold {} channels", words.size(), channels);
    }
    std::size_t total_keys = 0;
    for (std::size_t c = 0; c < channels; c++) {
        total_keys += words[c * 4 + 3];
    }
    if (words.size() != channels * 4 + total_keys * 8) {
        Fail("a motion of {} words doesn't hold its {} channels' {} keys", words.size(), channels, total_keys);
    }
    const std::span<const std::uint32_t> rows = words.first(channels * 4);
    const std::span<const std::uint32_t> keys = words.subspan(channels * 4);

    Writer                     writer;
    Json                       samplers = Json::array();
    Json                       targets = Json::array();
    Json                       other = Json::array();
    std::vector<std::uint32_t> key_words;
    std::vector<std::uint32_t> fourths; // a standard scale's or translation's fourth word, key by key
    bool                       any_key_word = false;
    bool                       any_fourth = false;
    std::uint32_t              nodes = 0;
    std::size_t                first = 0;
    std::set<std::pair<std::uint32_t, std::uint32_t>> targeted; // a frame's rotation, scale or translation: one glTF channel each
    for (std::size_t c = 0; c < channels; c++) {
        const std::uint32_t frame = rows[c * 4];
        const std::uint32_t type = rows[c * 4 + 2];
        const std::size_t   count = rows[c * 4 + 3];
        const std::span     own = keys.subspan(first * 8, count * 8);
        first += count;
        for (std::size_t k = 0; k < count; k++) {
            key_words.insert(key_words.end(), {own[k * 8 + 1], own[k * 8 + 2], own[k * 8 + 3]});
            any_key_word = any_key_word || own[k * 8 + 1] != 0 || own[k * 8 + 2] != 0 || own[k * 8 + 3] != 0;
        }
        if (count == 0) {
            continue; // glTF has no channel without keys: its row says it all
        }
        // glTF's own channel where it holds every key exactly: times rising and coming back as frames, values finite, rotations unit.
        bool standard = (type == kRotation || type == kScale || type == kTranslation) && frame < kMostFrames && !targeted.contains({frame, type});
        for (std::size_t k = 0; standard && k < count; k++) {
            const std::uint32_t key_frame = own[k * 8];
            standard = TimeHolds(key_frame) && (k == 0 || key_frame > own[(k - 1) * 8]);
            const std::size_t lanes = type == kRotation ? 4 : 3;
            double            length = 0;
            for (std::size_t lane = 0; standard && lane < lanes; lane++) {
                const float value = AsFloat(own[k * 8 + 4 + lane]);
                standard = std::isfinite(value);
                length += static_cast<double>(value) * value;
            }
            if (standard && type == kRotation) {
                standard = std::abs(std::sqrt(length) - 1.0) <= kUnitSlack;
            }
        }
        if (!standard) {
            std::vector<std::uint32_t> frames;
            std::vector<std::uint32_t> values;
            for (std::size_t k = 0; k < count; k++) {
                frames.push_back(own[k * 8]);
                values.insert(values.end(), own.begin() + static_cast<std::ptrdiff_t>(k * 8 + 4), own.begin() + static_cast<std::ptrdiff_t>(k * 8 + 8));
            }
            other.push_back(Json::array({c, writer.View(frames), writer.View(values)}));
            continue;
        }
        targeted.insert({frame, type});
        std::vector<std::uint32_t> times;
        std::vector<std::uint32_t> values;
        float                      low = 0;
        float                      high = 0;
        for (std::size_t k = 0; k < count; k++) {
            const float seconds = static_cast<float>(own[k * 8]) / 30.0f;
            low = k == 0 ? seconds : std::min(low, seconds);
            high = k == 0 ? seconds : std::max(high, seconds);
            times.push_back(std::bit_cast<std::uint32_t>(seconds));
            const std::uint32_t *v = &own[k * 8 + 4];
            if (type == kRotation) {
                // glTF's (x, y, z, w) is the game's (-v1, -v2, -v3, v0) (convert/model_math.cpp, StandardRotation); a sign flip is exact.
                values.insert(values.end(), {v[1] ^ 0x80000000u, v[2] ^ 0x80000000u, v[3] ^ 0x80000000u, v[0]});
            } else {
                values.insert(values.end(), {v[0], v[1], v[2]});
                fourths.push_back(v[3]);
                any_fourth = any_fourth || v[3] != 0;
            }
        }
        const std::size_t input = writer.Floats(times, count, "SCALAR");
        writer.accessors[input]["min"] = Json::array({double(low)});
        writer.accessors[input]["max"] = Json::array({double(high)});
        const std::size_t output = writer.Floats(values, count, type == kRotation ? "VEC4" : "VEC3");
        samplers.push_back({{"input", input}, {"output", output}, {"interpolation", "LINEAR"}});
        const char *path = type == kRotation ? "rotation" : (type == kScale ? "scale" : "translation");
        targets.push_back({{"sampler", samplers.size() - 1}, {"target", {{"node", frame}, {"path", path}}}});
        nodes = std::max(nodes, frame + 1);
    }

    Json motion = {{"version", 1}, {"rows", writer.View(rows)}, {"other", std::move(other)}};
    if (any_key_word) {
        motion["key_words"] = writer.View(key_words);
    }
    if (any_fourth) {
        motion["fourths"] = writer.View(fourths);
    }
    Json doc = {{"asset", {{"version", "2.0"}, {"generator", kGenerator}}}};
    if (!targets.empty()) {
        Json list = Json::array();
        for (std::uint32_t n = 0; n < nodes; n++) {
            list.push_back({{"name", std::format("frame_{}", n)}});
        }
        doc["nodes"] = std::move(list);
        doc["animations"] = Json::array({{{"samplers", std::move(samplers)}, {"channels", std::move(targets)}}});
    }
    doc["buffers"] = Json::array({{{"byteLength", writer.bin.size()}}});
    doc["bufferViews"] = std::move(writer.views);
    if (!writer.accessors.empty()) {
        doc["accessors"] = std::move(writer.accessors);
    }
    doc["extras"] = {{"dark_cloud_motion", std::move(motion)}};
    return Glb(doc, writer.bin);
}

bool IsMotionGlbPath(std::string_view path) {
    // "motions/", sixteen hex digits, "-", a count, ".glb".
    constexpr std::string_view folder = "motions/";
    if (!path.starts_with(folder) || !path.ends_with(".glb") || path.size() < folder.size() + 16 + 1 + 1 + 4) {
        return false;
    }
    const std::string_view name = path.substr(folder.size(), path.size() - folder.size() - 4);
    const auto             hex = [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); };
    const auto             digit = [](char c) { return c >= '0' && c <= '9'; };
    return std::all_of(name.begin(), name.begin() + 16, hex) && name[16] == '-' && std::all_of(name.begin() + 17, name.end(), digit);
}

std::string MotionGlbPath(std::span<const std::uint32_t> words) {
    Bytes bytes(words.size() * 4);
    for (std::size_t i = 0; i < words.size(); i++) {
        PutWord(bytes, i * 4, words[i]);
    }
    return std::format("motions/{:016x}-{}.glb", Fnv1a(bytes), words.size());
}

} // namespace noktus::convert
