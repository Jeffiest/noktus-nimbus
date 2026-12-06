#include "data/standard_motions.hpp"

#include <array>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <format>
#include <map>
#include <mutex>
#include <optional>
#include <print>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "data/data_read.hpp"
#include "data/model_index.hpp"

namespace dc::data::standard_motions {

namespace {

using Json = nlohmann::json;
using Records = motion_records::Records;
using Bytes = std::span<const std::uint8_t>;

constexpr std::uint32_t kRotation = 0;
constexpr std::uint32_t kScale = 1;
constexpr std::uint32_t kTranslation = 2;

constexpr std::uint32_t kGlbMagic = 0x46546C67u;  // "glTF"
constexpr std::uint32_t kJsonChunk = 0x4E4F534Au; // "JSON"
constexpr std::uint32_t kBinChunk = 0x004E4942u;  // "BIN\0"

bool Flag(const char *name) {
    const char *value = std::getenv(name);
    return value != nullptr && std::string_view(value) == "1";
}

std::uint32_t WordAt(Bytes bytes, std::size_t at) {
    std::uint32_t value = 0;
    std::memcpy(&value, bytes.data() + at, 4);
    return value;
}

// A key's frame from its glTF time, as the converter checked it comes back (convert/standard_motion.cpp, TimeHolds).
std::uint32_t FrameOf(float seconds) {
    return static_cast<std::uint32_t>(std::llround(static_cast<double>(seconds) * 30.0));
}

const Json kNull;
const Json kArray = Json::array();
const Json kObject = Json::object();

// An object's member, or `none` where it has no such member (or isn't an object): read in place, never copied.
const Json &Member(const Json &object, const char *key, const Json &none) {
    if (!object.is_object()) {
        return none;
    }
    const auto found = object.find(key);
    return found == object.end() ? none : *found;
}

// A whole unsigned number, or `otherwise`.
std::size_t Unsigned(const Json &value, std::size_t otherwise) {
    return value.is_number_unsigned() ? value.get<std::size_t>() : otherwise;
}

struct Glb {
    Json  doc;
    Bytes bin;
};

// What's wrong with a file, for the caller to say.
struct Refused {
    std::string what;
};

Glb ReadGlb(Bytes glb) {
    if (glb.size() < 20 || WordAt(glb, 0) != kGlbMagic || WordAt(glb, 4) != 2 || WordAt(glb, 8) > glb.size() || WordAt(glb, 8) < 20) {
        throw Refused{"not a glTF binary"};
    }
    const std::size_t total = WordAt(glb, 8);
    const std::size_t json_size = WordAt(glb, 12);
    if (WordAt(glb, 16) != kJsonChunk || json_size > total - 20) {
        throw Refused{"no JSON chunk"};
    }
    Glb out;
    out.doc = Json::parse(glb.begin() + 20, glb.begin() + 20 + static_cast<std::ptrdiff_t>(json_size), nullptr, false);
    if (out.doc.is_discarded() || !out.doc.is_object()) {
        throw Refused{"its JSON can't be read"};
    }
    const std::size_t at = 20 + json_size;
    if (total - at >= 8) {
        const std::size_t bin_size = WordAt(glb, at);
        if (WordAt(glb, at + 4) != kBinChunk || bin_size > total - at - 8) {
            throw Refused{"its binary chunk runs past the file"};
        }
        out.bin = glb.subspan(at + 8, bin_size);
    }
    return out;
}

// A buffer view's bytes, a whole number of `stride`-byte items: `count` of them, or as many as it holds where count is none. Every index
// and range is checked, so a crafted file is refused, never read past.
Bytes View(const Glb &glb, const Json &index, std::size_t stride, std::optional<std::size_t> count = std::nullopt) {
    const Json &views = Member(glb.doc, "bufferViews", kArray);
    if (!index.is_number_unsigned() || !views.is_array() || index.get<std::size_t>() >= views.size()) {
        throw Refused{"a buffer view it names isn't there"};
    }
    const Json       &view = views[index.get<std::size_t>()];
    const std::size_t offset = Unsigned(Member(view, "byteOffset", kNull), 0);
    const std::size_t length = Unsigned(Member(view, "byteLength", kNull), ~std::size_t{0});
    if (Unsigned(Member(view, "buffer", kNull), 1) != 0 || offset > glb.bin.size() || length > glb.bin.size() - offset || offset % 4 != 0 ||
        length % stride != 0 || (count && length / stride != *count)) {
        throw Refused{"a buffer view runs past its buffer or doesn't hold what it should"};
    }
    return glb.bin.subspan(offset, length);
}

// A float accessor's bytes, tightly packed as the converter writes them.
Bytes Accessor(const Glb &glb, const Json &index, const char *type, std::size_t lanes, std::size_t count) {
    const Json &accessors = Member(glb.doc, "accessors", kArray);
    if (!index.is_number_unsigned() || !accessors.is_array() || index.get<std::size_t>() >= accessors.size()) {
        throw Refused{"an accessor it names isn't there"};
    }
    const Json &accessor = accessors[index.get<std::size_t>()];
    if (Member(accessor, "componentType", kNull) != 5126 || Member(accessor, "type", kNull) != type ||
        Unsigned(Member(accessor, "count", kNull), 0) != count || Unsigned(Member(accessor, "byteOffset", kNull), 0) != 0 ||
        accessor.contains("sparse") || Member(accessor, "normalized", kNull) == true) {
        throw Refused{"an accessor isn't the floats it should be"};
    }
    return View(glb, Member(accessor, "bufferView", kNull), lanes * 4, count);
}

std::shared_ptr<Records> Read(Bytes file) {
    const Glb   glb = ReadGlb(file);
    const Json &motion = Member(Member(glb.doc, "extras", kObject), "dark_cloud_motion", kNull);
    if (!motion.is_object()) {
        throw Refused{"no dark_cloud_motion in its extras"};
    }
    if (Member(motion, "version", kNull) != 1 || !Member(motion, "other", kNull).is_array()) {
        throw Refused{"a dark_cloud_motion this game doesn't read"};
    }
    const Bytes rows = View(glb, Member(motion, "rows", kNull), 16);
    if (rows.empty()) {
        throw Refused{"no channels"};
    }
    auto records = std::make_shared<Records>();
    records->channels.resize(rows.size() / 16);
    std::size_t total = 0;
    for (std::size_t c = 0; c < records->channels.size(); c++) {
        for (std::size_t i = 0; i < 4; i++) {
            records->channels[c][i] = WordAt(rows, c * 16 + i * 4);
        }
        // Within what the file could hold: a count no buffer could carry is refused before anything is made for it.
        total += records->channels[c][3];
        if (total > glb.bin.size() / 4) {
            throw Refused{"more keys than the file could hold"};
        }
    }
    std::optional<Bytes> key_words;
    if (motion.contains("key_words")) {
        key_words = View(glb, motion["key_words"], 12, total);
    }
    // The other channels' frames and values, by their row.
    std::map<std::size_t, std::pair<Bytes, Bytes>> other;
    for (const Json &entry : motion["other"]) {
        if (!entry.is_array() || entry.size() != 3 || Unsigned(entry[0], records->channels.size()) >= records->channels.size()) {
            throw Refused{"an other channel isn't a row, frames and values"};
        }
        const std::size_t row = entry[0].get<std::size_t>();
        const std::size_t count = records->channels[row][3];
        const Bytes       frames = View(glb, entry[1], 4, count);
        const Bytes       values = View(glb, entry[2], 16, count);
        if (count == 0 || !other.emplace(row, std::pair(frames, values)).second) {
            throw Refused{"an other channel twice, or without keys"};
        }
    }
    // A standard scale's or translation's fourth word, key by key, where any isn't zero.
    std::optional<Bytes> fourths;
    if (motion.contains("fourths")) {
        std::size_t fourth_count = 0;
        for (std::size_t c = 0; c < records->channels.size(); c++) {
            const std::uint32_t type = records->channels[c][2];
            if (!other.contains(c) && (type == kScale || type == kTranslation)) {
                fourth_count += records->channels[c][3];
            }
        }
        fourths = View(glb, motion["fourths"], 4, fourth_count);
    }
    const Json &animations = Member(glb.doc, "animations", kArray);
    const Json &animation = animations.is_array() && !animations.empty() ? animations[0] : kObject;
    const Json &channels = Member(animation, "channels", kArray);
    const Json &samplers = Member(animation, "samplers", kArray);
    if (!channels.is_array() || !samplers.is_array()) {
        throw Refused{"its animation isn't channels and samplers"};
    }

    records->keys.reserve(total);
    std::size_t standard = 0;
    std::size_t key = 0;
    std::size_t fourth = 0;
    for (std::size_t c = 0; c < records->channels.size(); c++) {
        const auto         &row = records->channels[c];
        const std::uint32_t type = row[2];
        const std::size_t   count = row[3];
        if (count == 0) {
            continue;
        }
        // A key's three words after its frame, where the motion has any.
        const auto words = [&](std::size_t k, std::array<std::uint32_t, 8> &out) {
            for (std::size_t i = 0; i < 3; i++) {
                out[1 + i] = key_words ? WordAt(*key_words, (key + k) * 12 + i * 4) : 0;
            }
        };
        if (const auto found = other.find(c); found != other.end()) {
            for (std::size_t k = 0; k < count; k++) {
                std::array<std::uint32_t, 8> out{};
                out[0] = WordAt(found->second.first, k * 4);
                words(k, out);
                for (std::size_t i = 0; i < 4; i++) {
                    out[4 + i] = WordAt(found->second.second, k * 16 + i * 4);
                }
                records->keys.push_back(out);
            }
            key += count;
            continue;
        }
        // glTF's own channel, the next in the animation: on this row's frame, with this row's kind of key, played as the game plays it.
        if (type != kRotation && type != kScale && type != kTranslation) {
            throw Refused{std::format("channel {} has keys but is neither glTF's nor an other channel", c)};
        }
        if (standard >= channels.size()) {
            throw Refused{"fewer glTF channels than its rows say"};
        }
        const Json       &channel = channels[standard++];
        const Json       &target = Member(channel, "target", kObject);
        const char       *path = type == kRotation ? "rotation" : (type == kScale ? "scale" : "translation");
        const std::size_t sampler = Unsigned(Member(channel, "sampler", kNull), samplers.size());
        if (Unsigned(Member(target, "node", kNull), ~std::size_t{0}) != row[0] || Member(target, "path", kNull) != path ||
            sampler >= samplers.size() || Member(samplers[sampler], "interpolation", Json("LINEAR")) != "LINEAR") {
            throw Refused{std::format("glTF channel {} isn't row {}'s frame and kind, played as the game plays it", standard - 1, c)};
        }
        const bool  rotation = type == kRotation;
        const Bytes times = Accessor(glb, Member(samplers[sampler], "input", kNull), "SCALAR", 1, count);
        const Bytes values = Accessor(glb, Member(samplers[sampler], "output", kNull), rotation ? "VEC4" : "VEC3", rotation ? 4 : 3, count);
        for (std::size_t k = 0; k < count; k++) {
            std::array<std::uint32_t, 8> out{};
            out[0] = FrameOf(std::bit_cast<float>(WordAt(times, k * 4)));
            words(k, out);
            if (rotation) {
                // glTF's (x, y, z, w) back to the game's (w, -x, -y, -z): sign flips, exact.
                out[4] = WordAt(values, k * 16 + 12);
                out[5] = WordAt(values, k * 16) ^ 0x80000000u;
                out[6] = WordAt(values, k * 16 + 4) ^ 0x80000000u;
                out[7] = WordAt(values, k * 16 + 8) ^ 0x80000000u;
            } else {
                for (std::size_t i = 0; i < 3; i++) {
                    out[4 + i] = WordAt(values, k * 12 + i * 4);
                }
                out[7] = fourths ? WordAt(*fourths, (fourth + k) * 4) : 0;
            }
            records->keys.push_back(out);
        }
        if (!rotation) {
            fourth += count;
        }
        key += count;
    }
    if (standard != channels.size()) {
        throw Refused{"more glTF channels than its rows say"};
    }
    return records;
}

std::shared_ptr<Records> ReadOrSay(Bytes glb, std::string *why) {
    try {
        return Read(glb);
    } catch (const Refused &refused) {
        if (why != nullptr) {
            *why = refused.what;
        }
    } catch (const nlohmann::json::exception &error) {
        if (why != nullptr) {
            *why = error.what();
        }
    }
    return nullptr;
}

struct Tally {
    std::mutex            lock;
    std::size_t           same = 0;
    std::size_t           different = 0;
    std::size_t           missing = 0;
    std::set<std::string> said;
};

Tally &Counted() {
    static Tally tally;
    return tally;
}

} // namespace

bool Playing() {
    static const bool playing = Flag("DC_GLTF_MOTIONS");
    return playing;
}

bool Checking() {
    static const bool checking = Flag("DC_GLTF_MOTIONS_CHECK");
    return checking;
}

std::shared_ptr<const Records> Decode(std::span<const std::uint8_t> glb, std::string *why) {
    return ReadOrSay(glb, why);
}

std::shared_ptr<const Records> Find(const void *bytes) {
    const std::optional<std::string> alias = model_index::AliasOf(bytes);
    if (!alias) {
        return nullptr;
    }
    const std::optional<model_index::Entry> entry = model_index::Find(*alias);
    if (!entry || entry->motion.empty()) {
        return nullptr;
    }
    model_index::ByName(bytes, *entry);
    std::vector<std::uint8_t> glb;
    std::string               why = "the data has no such file";
    std::shared_ptr<Records>  records = DataReadReadFile(entry->motion, glb) ? ReadOrSay(glb, &why) : nullptr;
    if (!records) {
        static std::mutex            lock;
        static std::set<std::string> said;
        std::lock_guard              guard(lock);
        if (said.insert(entry->motion).second) {
            std::println(stderr, "standard motions: {} ({}): {}; its records are played", entry->motion, entry->alias, why);
        }
        return nullptr;
    }
    records->alias = entry->alias;
    return records;
}

void Check(const void *bytes) {
    const std::optional<std::string>        alias = model_index::AliasOf(bytes);
    const std::optional<model_index::Entry> entry = alias ? model_index::Find(*alias) : std::nullopt;
    // Motions only: weights and bind poses stay records.
    if (!entry || !entry->records || entry->records->bind || (entry->kind != "animations" && entry->kind != "motion_channels")) {
        return;
    }
    // The tally made before the summary is registered, so it's destroyed after the summary has run.
    static const bool summed = [] {
        Counted();
        return std::atexit([] {
            Tally          &tally = Counted();
            std::lock_guard guard(tally.lock);
            std::println(stderr, "standard motions check: {} loads the same as their records, {} different, {} without a glTF read", tally.same,
                         tally.different, tally.missing);
        }) == 0;
    }();
    (void)summed;
    const auto from_records = motion_records::Find(bytes);
    if (!from_records) {
        return; // nothing to compare with, which MotionRecordsOf says
    }
    const auto      from_gltf = Find(bytes);
    Tally          &tally = Counted();
    std::lock_guard guard(tally.lock);
    std::string     problem;
    if (!from_gltf) {
        tally.missing++;
        problem = entry->motion.empty() ? "no glTF in the data for it" : "its glTF can't be read";
    } else if (from_gltf->channels != from_records->channels) {
        tally.different++;
        problem = "channels differ";
    } else if (from_gltf->keys != from_records->keys) {
        tally.different++;
        problem = "keys differ";
    } else {
        tally.same++;
        return;
    }
    if (tally.said.insert(entry->alias).second) {
        std::println(stderr, "standard motions check: {}: {}", entry->alias, problem);
    }
}

} // namespace dc::data::standard_motions
