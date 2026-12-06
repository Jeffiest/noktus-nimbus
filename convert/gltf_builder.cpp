#include "gltf_builder.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <format>
#include <set>

namespace noktus::convert {

using Json = nlohmann::json;

namespace {

// Bounds as Rust's min and max made them, which ignore nothing here: every value is a number.
Json Bounds(std::span<const float> values, std::size_t width, bool maximum) {
    std::vector<float> out(width, maximum ? -INFINITY : INFINITY);
    for (std::size_t at = 0; at + width <= values.size(); at += width) {
        for (std::size_t i = 0; i < width; i++) {
            const float v = values[at + i];
            out[i] = maximum ? (out[i] < v ? v : out[i]) : (v < out[i] ? v : out[i]);
        }
    }
    Json list = Json::array();
    for (const float v : out) {
        list.push_back(double(v));
    }
    return list;
}

void PutFloats(Bytes &into, std::span<const float> values) {
    const std::size_t at = into.size();
    into.resize(at + values.size() * 4);
    for (std::size_t i = 0; i < values.size(); i++) {
        PutWord(into, at + i * 4, std::bit_cast<std::uint32_t>(values[i]));
    }
}

void Shift(Json &value, std::size_t offset) {
    if (value.is_number_unsigned() || (value.is_number_integer() && value.get<std::int64_t>() >= 0)) {
        value = value.get<std::uint64_t>() + offset;
    }
}

void ShiftField(Json &object, const char *key, std::size_t offset) {
    if (object.is_object() && object.contains(key)) {
        Shift(object[key], offset);
    }
}

std::string EncodeSegment(std::string_view segment) {
    std::string out;
    for (const char c : segment) {
        const auto byte = static_cast<unsigned char>(c);
        const bool kept = (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || (byte >= '0' && byte <= '9') || byte == '-' ||
                          byte == '.' || byte == '_' || byte == '~';
        out += kept ? std::string(1, c) : std::format("%{:02X}", byte);
    }
    return out;
}

std::vector<std::string_view> Parts(std::string_view path) {
    std::vector<std::string_view> parts;
    for (std::size_t at = 0;;) {
        const std::size_t slash = path.find('/', at);
        parts.push_back(path.substr(at, slash == std::string_view::npos ? std::string_view::npos : slash - at));
        if (slash == std::string_view::npos) {
            return parts;
        }
        at = slash + 1;
    }
}

std::string Base64(std::span<const unsigned char> bytes) {
    constexpr char kDigits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string    out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    for (std::size_t at = 0; at < bytes.size(); at += 3) {
        const std::size_t   left = bytes.size() - at;
        const std::uint32_t group = bytes[at] << 16 | (left > 1 ? bytes[at + 1] << 8 : 0) | (left > 2 ? bytes[at + 2] : 0);
        out += kDigits[group >> 18];
        out += kDigits[group >> 12 & 63];
        out += left > 1 ? kDigits[group >> 6 & 63] : '=';
        out += left > 2 ? kDigits[group & 63] : '=';
    }
    return out;
}

} // namespace

void TransformStats::Add(const TransformStats &other) {
    plain += other.plain;
    baked += other.baked;
    baked_error = std::max(baked_error, other.baked_error);
    helpers.insert(helpers.end(), other.helpers.begin(), other.helpers.end());
    boundary_keys += other.boundary_keys;
    morphed += other.morphed;
    morph_targets += other.morph_targets;
    morph_unlike += other.morph_unlike;
    for (const std::string &name : other.morph_unlike_names) {
        if (morph_unlike_names.size() < 8) {
            morph_unlike_names.push_back(name);
        }
    }
}

GltfBuilder::GltfBuilder() {
    doc = {{"asset", {{"version", "2.0"}, {"generator", kGenerator}}},
           {"scene", 0},
           {"scenes", Json::array({{{"nodes", Json::array()}}})},
           {"nodes", Json::array()},
           {"meshes", Json::array()},
           {"materials", Json::array()},
           {"accessors", Json::array()},
           {"bufferViews", Json::array()},
           {"animations", Json::array()}};
}

void GltfBuilder::Align() {
    while (buffer_.size() % 4 != 0) {
        buffer_.push_back(0);
    }
}

std::size_t GltfBuilder::Accessor(std::span<const float> values, std::size_t width, const char *type, bool bounds) {
    Align();
    const std::size_t offset = buffer_.size();
    PutFloats(buffer_, values);
    Json &views = doc["bufferViews"];
    views.push_back({{"buffer", 0}, {"byteOffset", offset}, {"byteLength", values.size() * 4}});
    Json accessor = {{"bufferView", views.size() - 1}, {"componentType", 5126}, {"count", values.size() / width}, {"type", type}};
    if (bounds && !values.empty()) {
        accessor["min"] = Bounds(values, width, false);
        accessor["max"] = Bounds(values, width, true);
    }
    doc["accessors"].push_back(std::move(accessor));
    return doc["accessors"].size() - 1;
}

std::size_t GltfBuilder::AnimationAccessor(std::span<const float> values, std::size_t width, bool bounds) {
    std::vector<std::uint32_t> bits(values.size());
    for (std::size_t i = 0; i < values.size(); i++) {
        bits[i] = std::bit_cast<std::uint32_t>(values[i]);
    }
    auto key = std::tuple(std::move(bits), width, bounds);
    if (const auto found = shared_.find(key); found != shared_.end()) {
        return found->second;
    }
    const std::size_t offset = animation_bytes_.size();
    PutFloats(animation_bytes_, values);
    Json accessor = {{"bufferView", nullptr},
                     {"byteOffset", offset},
                     {"componentType", 5126},
                     {"count", values.size() / width},
                     {"type", width == 1 ? "SCALAR" : (width == 3 ? "VEC3" : "VEC4")}};
    if (bounds && !values.empty()) {
        accessor["min"] = Bounds(values, width, false);
        accessor["max"] = Bounds(values, width, true);
    }
    doc["accessors"].push_back(std::move(accessor));
    const std::size_t id = doc["accessors"].size() - 1;
    animation_accessors_.push_back(id);
    shared_.emplace(std::move(key), id);
    return id;
}

std::size_t GltfBuilder::Joints(std::span<const std::uint16_t> values) {
    Align();
    const std::size_t offset = buffer_.size();
    for (const std::uint16_t value : values) {
        buffer_.push_back(static_cast<unsigned char>(value));
        buffer_.push_back(static_cast<unsigned char>(value >> 8));
    }
    Json &views = doc["bufferViews"];
    views.push_back({{"buffer", 0}, {"byteOffset", offset}, {"byteLength", values.size() * 2}});
    doc["accessors"].push_back({{"bufferView", views.size() - 1}, {"componentType", 5123}, {"count", values.size() / 4}, {"type", "VEC4"}});
    return doc["accessors"].size() - 1;
}

std::size_t GltfBuilder::Words(std::span<const std::uint32_t> values) {
    Align();
    const std::size_t offset = buffer_.size();
    buffer_.resize(offset + values.size() * 4);
    for (std::size_t i = 0; i < values.size(); i++) {
        PutWord(buffer_, offset + i * 4, values[i]);
    }
    Json &views = doc["bufferViews"];
    views.push_back({{"buffer", 0}, {"byteOffset", offset}, {"byteLength", values.size() * 4}});
    return views.size() - 1;
}

std::size_t GltfBuilder::Indices(std::span<const std::uint32_t> values) {
    Align();
    // An index buffer may not hold its type's largest value, which restarts a strip.
    const bool        narrow = std::ranges::all_of(values, [](std::uint32_t value) { return value < 0xFFFF; });
    const std::size_t offset = buffer_.size();
    for (const std::uint32_t value : values) {
        const std::size_t at = buffer_.size();
        if (narrow) {
            buffer_.push_back(static_cast<unsigned char>(value));
            buffer_.push_back(static_cast<unsigned char>(value >> 8));
        } else {
            buffer_.resize(at + 4);
            PutWord(buffer_, at, value);
        }
    }
    Json &views = doc["bufferViews"];
    views.push_back({{"buffer", 0}, {"byteOffset", offset}, {"byteLength", buffer_.size() - offset}, {"target", 34963}});
    doc["accessors"].push_back({{"bufferView", views.size() - 1}, {"componentType", narrow ? 5123 : 5125}, {"count", values.size()}, {"type", "SCALAR"}});
    return doc["accessors"].size() - 1;
}

std::size_t GltfBuilder::SparseMoves(std::size_t count, std::span<const std::uint32_t> indices, std::span<const float> moves) {
    if (indices.empty() || moves.size() != indices.size() * 3) {
        Fail("a morph target moves no vertex, or its moves don't match its vertices");
    }
    Align();
    const std::size_t index_offset = buffer_.size();
    for (const std::uint32_t index : indices) {
        const std::size_t at = buffer_.size();
        buffer_.resize(at + 4);
        PutWord(buffer_, at, index);
    }
    Json &views = doc["bufferViews"];
    views.push_back({{"buffer", 0}, {"byteOffset", index_offset}, {"byteLength", indices.size() * 4}});
    const std::size_t index_view = views.size() - 1;
    const std::size_t value_offset = buffer_.size();
    PutFloats(buffer_, moves);
    views.push_back({{"buffer", 0}, {"byteOffset", value_offset}, {"byteLength", moves.size() * 4}});
    const std::size_t value_view = views.size() - 1;
    // The vertices it doesn't list stay still, at 0.
    std::array<float, 3> least = {0, 0, 0};
    std::array<float, 3> most = {0, 0, 0};
    for (std::size_t i = 0; i < moves.size(); i++) {
        least[i % 3] = std::min(least[i % 3], moves[i]);
        most[i % 3] = std::max(most[i % 3], moves[i]);
    }
    Json minimum = Json::array();
    Json maximum = Json::array();
    for (std::size_t i = 0; i < 3; i++) {
        minimum.push_back(double(least[i]));
        maximum.push_back(double(most[i]));
    }
    doc["accessors"].push_back({{"componentType", 5126},
                                {"count", count},
                                {"type", "VEC3"},
                                {"min", std::move(minimum)},
                                {"max", std::move(maximum)},
                                {"sparse",
                                 {{"count", indices.size()},
                                  {"indices", {{"bufferView", index_view}, {"componentType", 5125}}},
                                  {"values", {{"bufferView", value_view}}}}}});
    return doc["accessors"].size() - 1;
}

void NameExtensions(Json &doc) {
    std::set<std::string> used;
    if (const auto materials = doc.find("materials"); materials != doc.end() && materials->is_array()) {
        for (const Json &material : *materials) {
            if (const auto extensions = material.find("extensions"); extensions != material.end() && extensions->is_object()) {
                for (const auto &[name, value] : extensions->items()) {
                    used.insert(name);
                }
            }
        }
    }
    if (used.empty()) {
        doc.erase("extensionsUsed");
    } else {
        doc["extensionsUsed"] = used;
    }
}

GltfDocument GltfBuilder::Finish() {
    GltfDocument out;
    if (!animation_bytes_.empty()) {
        Align();
        Json &views = doc["bufferViews"];
        views.push_back({{"buffer", 0}, {"byteOffset", buffer_.size()}, {"byteLength", animation_bytes_.size()}});
        buffer_.insert(buffer_.end(), animation_bytes_.begin(), animation_bytes_.end());
        for (const std::size_t accessor : animation_accessors_) {
            doc["accessors"][accessor]["bufferView"] = views.size() - 1;
        }
    }
    if (!buffer_.empty()) {
        doc["buffers"] = Json::array({{{"byteLength", buffer_.size()}}});
        out.buffers.push_back(std::move(buffer_));
    }
    NameExtensions(doc);
    for (const char *key : {"meshes", "materials", "accessors", "bufferViews", "animations", "skins", "images", "textures", "samplers"}) {
        if (const auto found = doc.find(key); found != doc.end() && found->is_array() && found->empty()) {
            doc.erase(found);
        }
    }
    if (doc["nodes"].is_array() && doc["nodes"].empty()) {
        doc.erase("nodes");
        doc.erase("scenes");
        doc.erase("scene");
    }
    out.doc = std::move(doc);
    return out;
}

GltfDocument EmptyGltf() {
    return {{{"asset", {{"version", "2.0"}, {"generator", kGenerator}}}}, {}};
}

std::map<std::string, std::size_t> MergeGltf(GltfDocument &target, const GltfDocument &source) {
    static constexpr std::array<const char *, 12> kLists = {"buffers", "bufferViews", "accessors", "images", "samplers", "textures",
                                                           "materials", "meshes", "skins", "nodes", "scenes", "animations"};
    std::map<std::string, std::size_t> offsets;
    for (const char *key : kLists) {
        const auto found = target.doc.find(key);
        offsets[key] = found != target.doc.end() && found->is_array() ? found->size() : 0;
    }
    for (const char *key : kLists) {
        const auto list = source.doc.find(key);
        if (list == source.doc.end() || !list->is_array()) {
            continue;
        }
        const std::string_view name = key;
        for (const Json &item : *list) {
            Json value = item;
            if (name == "bufferViews") {
                ShiftField(value, "buffer", offsets["buffers"]);
            } else if (name == "accessors") {
                ShiftField(value, "bufferView", offsets["bufferViews"]);
                if (value.contains("sparse") && value["sparse"].is_object()) {
                    Shift(value["sparse"]["indices"]["bufferView"], offsets["bufferViews"]);
                    Shift(value["sparse"]["values"]["bufferView"], offsets["bufferViews"]);
                }
            } else if (name == "textures") {
                ShiftField(value, "source", offsets["images"]);
                ShiftField(value, "sampler", offsets["samplers"]);
            } else if (name == "materials") {
                if (value.contains("pbrMetallicRoughness")) {
                    for (const char *texture : {"baseColorTexture", "metallicRoughnessTexture"}) {
                        if (value["pbrMetallicRoughness"].contains(texture) && value["pbrMetallicRoughness"][texture].is_object()) {
                            Shift(value["pbrMetallicRoughness"][texture]["index"], offsets["textures"]);
                        }
                    }
                }
                for (const char *texture : {"normalTexture", "occlusionTexture", "emissiveTexture"}) {
                    if (value.contains(texture) && value[texture].is_object()) {
                        Shift(value[texture]["index"], offsets["textures"]);
                    }
                }
            } else if (name == "meshes") {
                for (Json &primitive : value["primitives"]) {
                    for (auto &[attribute, accessor] : primitive["attributes"].items()) {
                        Shift(accessor, offsets["accessors"]);
                    }
                    ShiftField(primitive, "indices", offsets["accessors"]);
                    ShiftField(primitive, "material", offsets["materials"]);
                    if (primitive.contains("targets") && primitive["targets"].is_array()) {
                        for (Json &morph : primitive["targets"]) {
                            for (auto &[attribute, accessor] : morph.items()) {
                                Shift(accessor, offsets["accessors"]);
                            }
                        }
                    }
                }
            } else if (name == "skins") {
                for (Json &joint : value["joints"]) {
                    Shift(joint, offsets["nodes"]);
                }
                ShiftField(value, "skeleton", offsets["nodes"]);
                ShiftField(value, "inverseBindMatrices", offsets["accessors"]);
            } else if (name == "nodes") {
                ShiftField(value, "mesh", offsets["meshes"]);
                ShiftField(value, "skin", offsets["skins"]);
                if (value.contains("children") && value["children"].is_array()) {
                    for (Json &child : value["children"]) {
                        Shift(child, offsets["nodes"]);
                    }
                }
            } else if (name == "scenes") {
                if (value.contains("nodes") && value["nodes"].is_array()) {
                    for (Json &node : value["nodes"]) {
                        Shift(node, offsets["nodes"]);
                    }
                }
            } else if (name == "animations") {
                for (Json &sampler : value["samplers"]) {
                    Shift(sampler["input"], offsets["accessors"]);
                    Shift(sampler["output"], offsets["accessors"]);
                }
                for (Json &channel : value["channels"]) {
                    Shift(channel["target"]["node"], offsets["nodes"]);
                }
            }
            if (!target.doc.contains(key) || !target.doc[key].is_array()) {
                target.doc[key] = Json::array();
            }
            target.doc[key].push_back(std::move(value));
        }
    }
    target.buffers.insert(target.buffers.end(), source.buffers.begin(), source.buffers.end());
    NameExtensions(target.doc);
    if (target.doc.contains("scenes") && target.doc["scenes"].is_array() && !target.doc["scenes"].empty()) {
        target.doc["scene"] = 0;
    }
    return offsets;
}

std::optional<Bytes> Externalize(GltfDocument &document, const std::string &path) {
    if (document.buffers.empty()) {
        return std::nullopt;
    }
    Bytes                    merged;
    std::vector<std::size_t> starts;
    for (const Bytes &buffer : document.buffers) {
        while (merged.size() % 4 != 0) {
            merged.push_back(0);
        }
        starts.push_back(merged.size());
        merged.insert(merged.end(), buffer.begin(), buffer.end());
    }
    if (document.doc.contains("bufferViews")) {
        for (Json &view : document.doc["bufferViews"]) {
            const std::size_t buffer = view.at("buffer").get<std::size_t>();
            if (buffer >= starts.size()) {
                Fail("a buffer view of {} names a buffer it hasn't", path);
            }
            const std::size_t offset = view.value("byteOffset", std::size_t{0}) + starts[buffer];
            view["buffer"] = 0;
            if (offset == 0) {
                view.erase("byteOffset");
            } else {
                view["byteOffset"] = offset;
            }
        }
    }
    document.doc["buffers"] = Json::array({{{"byteLength", merged.size()}, {"uri", RelativeUri(path, path + ".bin")}}});
    document.buffers = {merged};
    return merged;
}

void Embed(GltfDocument &document) {
    for (std::size_t i = 0; i < document.buffers.size(); i++) {
        document.doc["buffers"][i]["uri"] = "data:application/octet-stream;base64," + Base64(document.buffers[i]);
    }
}

std::string RelativeUri(std::string_view document, std::string_view target) {
    std::vector<std::string_view> base = Parts(document);
    base.pop_back();
    const std::vector<std::string_view> parts = Parts(target);
    std::size_t                         common = 0;
    while (common < base.size() && common + 1 < parts.size() && base[common] == parts[common]) {
        common++;
    }
    std::string out;
    for (std::size_t i = common; i < base.size(); i++) {
        out += out.empty() ? ".." : "/..";
    }
    for (std::size_t i = common; i < parts.size(); i++) {
        out += out.empty() ? "" : "/";
        out += EncodeSegment(parts[i]);
    }
    return out;
}

std::string DataPath(std::string_view path) {
    const std::string full = "/data/" + std::string(path);
    const std::size_t last = full.rfind("/data/");
    std::vector<std::string_view> kept;
    for (const std::string_view part : Parts(std::string_view(full).substr(last + 6))) {
        if (part.empty() || part == ".") {
            continue;
        }
        if (part == "..") {
            if (!kept.empty()) {
                kept.pop_back();
            }
            continue;
        }
        kept.push_back(part);
    }
    std::string out;
    for (const std::string_view part : kept) {
        out += out.empty() ? "" : "/";
        out += part;
    }
    return out;
}

Bytes Glb(const nlohmann::json &doc, const Bytes &bin) {
    std::string text = doc.dump();
    while (text.size() % 4 != 0) {
        text.push_back(' ');
    }
    std::size_t padded = bin.size();
    while (padded % 4 != 0) {
        padded++;
    }
    const std::size_t total = 12 + 8 + text.size() + (bin.empty() ? 0 : 8 + padded);
    if (total > 0xFFFFFFFFu) {
        Fail("a model is too large for a .glb");
    }
    Bytes out;
    out.reserve(total);
    const auto word = [&out](std::uint32_t value) {
        for (int i = 0; i < 4; i++) {
            out.push_back(static_cast<unsigned char>(value >> (i * 8)));
        }
    };
    word(0x46546C67); // "glTF"
    word(2);
    word(static_cast<std::uint32_t>(total));
    word(static_cast<std::uint32_t>(text.size()));
    word(0x4E4F534A); // "JSON"
    out.insert(out.end(), text.begin(), text.end());
    if (!bin.empty()) {
        word(static_cast<std::uint32_t>(padded));
        word(0x004E4942); // "BIN"
        out.insert(out.end(), bin.begin(), bin.end());
        out.resize(total, 0);
    }
    return out;
}

} // namespace noktus::convert
