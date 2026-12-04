#include "data/model_meshes.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

#include <fastgltf/core.hpp>
#include <simdjson.h>
#include <fastgltf/tools.hpp>
#include <nlohmann/json.hpp>

#include "data/data_read.hpp"
#include "dcdata.hpp"
#include "model_math.hpp"
#include "model_records.hpp"
#include "platform/load_work_profile.hpp"

namespace dc::data::model_meshes {

namespace {

using noktus::convert::Matrix;

// Where a drawn MDT's mesh is: its bundle, its mesh and the node holding it.
struct Place {
    std::uint32_t bundle = 0;
    std::uint32_t mesh = 0;
    std::uint32_t node = 0;
};

struct Index {
    std::vector<std::string>               bundles;
    std::unordered_map<std::string, Place> meshes;
};

// An accessor's bytes in its buffer: where they start, how many elements, of what.
struct Span {
    std::uint64_t          offset = 0;
    std::size_t            count = 0;
    std::size_t            components = 0;
    fastgltf::ComponentType type = fastgltf::ComponentType::Invalid;
    std::size_t            stride = 0;
    bool                   present = false;
};

struct PrimitiveTable {
    std::optional<std::uint32_t> material;
    std::optional<Look>          look;
    Span                         position;
    Span                         normal;
    Span                         uv;
    Span                         colour;
    Span                         source;
    Span                         indices;
    Span                         occlusion; // a world model's, from its shape (convert/vertex_occlusion.hpp)
};

struct BundleTable {
    std::string                              bin;      // the buffer's path in the data
    std::vector<std::vector<PrimitiveTable>> meshes;   // by mesh
    std::vector<Matrix>                      locals;   // by node, at rest
    std::vector<std::int64_t>                parents;  // by node, -1 for a root
    std::vector<bool>                        skinned;  // by node
};

std::mutex                                                   lock;
std::uint64_t                                                generation = ~0ull;
std::optional<Index>                                         index;
std::unordered_map<std::uint32_t, std::shared_ptr<BundleTable>> bundles;

std::size_t ComponentSize(fastgltf::ComponentType type) {
    switch (type) {
        case fastgltf::ComponentType::Byte:
        case fastgltf::ComponentType::UnsignedByte: return 1;
        case fastgltf::ComponentType::Short:
        case fastgltf::ComponentType::UnsignedShort: return 2;
        case fastgltf::ComponentType::UnsignedInt:
        case fastgltf::ComponentType::Float: return 4;
        default: return 0;
    }
}

// Where the data keeps a bundle's file: inside a pack's own folder for a pack member's (dcdata::PublishedPath).
std::string OnDisk(std::string_view path) {
    return dcdata::PublishedPath(path, [](std::string_view prefix) { return DataFileExists(prefix); });
}

bool LoadIndex() {
    std::vector<std::uint8_t> bytes;
    if (!DataReadReadFile("model_meshes.json", bytes)) {
        return false;
    }
    try {
        const nlohmann::json document = nlohmann::json::parse(bytes.begin(), bytes.end());
        Index                read;
        read.bundles = document.at("bundles").get<std::vector<std::string>>();
        for (const auto &[key, place] : document.at("meshes").items()) {
            read.meshes.emplace(key, Place{place.at(0).get<std::uint32_t>(), place.at(1).get<std::uint32_t>(), place.at(2).get<std::uint32_t>()});
        }
        index = std::move(read);
        return true;
    } catch (const nlohmann::json::exception &error) {
        std::println(stderr, "model_meshes.json can't be read: {}", error.what());
        return false;
    }
}

// What the converter writes in extras: each mesh's materials the game gives its primitives, and each material's frame codes.
struct Extras {
    std::map<std::size_t, std::vector<std::optional<std::uint32_t>>> materials; // by mesh
    std::map<std::size_t, std::string>                                codes;     // by glTF material
};

void ReadExtras(simdjson::dom::object *extras, std::size_t object, fastgltf::Category category, void *user) {
    auto &read = *static_cast<Extras *>(user);
    if (category == fastgltf::Category::Materials) {
        std::string_view codes;
        if ((*extras)["game_codes"].get_string().get(codes) == simdjson::SUCCESS) {
            read.codes[object] = std::string(codes);
        }
        return;
    }
    if (category != fastgltf::Category::Meshes) {
        return;
    }
    auto                                     &materials = read.materials;
    simdjson::dom::array                      list;
    if ((*extras)["game_materials"].get_array().get(list) != simdjson::SUCCESS) {
        return;
    }
    std::vector<std::optional<std::uint32_t>> out;
    for (const simdjson::dom::element value : list) {
        std::uint64_t number = 0;
        out.push_back(value.get_uint64().get(number) == simdjson::SUCCESS ? std::optional(static_cast<std::uint32_t>(number)) : std::nullopt);
    }
    materials[object] = std::move(out);
}

bool Variable(const char *name) {
    const char *value = std::getenv(name);
    return value != nullptr && std::string_view(value) == "1";
}

bool ReadLooks() {
    return LooksOn() || LooksChecking();
}

// A glTF material as a look: standard glTF, then the game's codes over it where the converter kept them.
Look LookOf(const fastgltf::Material &material, const std::string *codes) {
    const AlphaMode mode = material.alphaMode == fastgltf::AlphaMode::Opaque ? AlphaMode::Opaque
                           : material.alphaMode == fastgltf::AlphaMode::Mask ? AlphaMode::Mask
                                                                              : AlphaMode::Blend;
    const bool emissive = material.emissiveTexture.has_value() || material.emissiveFactor.x() > 0.0f || material.emissiveFactor.y() > 0.0f ||
                          material.emissiveFactor.z() > 0.0f;
    Look look = StandardLook(mode, material.alphaCutoff, material.doubleSided, material.unlit, emissive);
    if (codes != nullptr) {
        look = CodedLook(look, *codes);
    }
    // Every model the data holds is the game's own.
    look.coded = true;
    return look;
}

std::shared_ptr<BundleTable> LoadBundle(const std::string &bundle) {
    std::vector<std::uint8_t> bytes;
    const std::string         path = OnDisk(bundle);
    if (!DataReadReadFile(path, bytes)) {
        return nullptr;
    }
    auto input = fastgltf::GltfDataBuffer::FromBytes(reinterpret_cast<const std::byte *>(bytes.data()), bytes.size());
    if (input.error() != fastgltf::Error::None) {
        return nullptr;
    }
    Extras           extras;
    auto            &materials = extras.materials;
    fastgltf::Parser parser(fastgltf::Extensions::KHR_materials_unlit);
    parser.setExtrasParseCallback(ReadExtras);
    parser.setUserPointer(&extras);
    // A character's animations are most of its glTF, and none of what's drawn.
    // The materials only where models are drawn as they say (render/draw3d.hpp, Draw3DMaterialsOn and its check), so that otherwise nothing
    // about them can fail a bundle.
    constexpr auto drawn = fastgltf::Category::Buffers | fastgltf::Category::BufferViews | fastgltf::Category::Accessors |
                           fastgltf::Category::Meshes | fastgltf::Category::Nodes | fastgltf::Category::Skins;
    const auto categories = ReadLooks() ? drawn | fastgltf::Category::Materials | fastgltf::Category::Textures |
                                              fastgltf::Category::Images | fastgltf::Category::Samplers
                                        : drawn;
    auto parsed = parser.loadGltfJson(input.get(), {}, fastgltf::Options::None, categories);
    if (parsed.error() != fastgltf::Error::None) {
        std::println(stderr, "{} can't be read: {}", path, fastgltf::getErrorMessage(parsed.error()));
        return nullptr;
    }
    const fastgltf::Asset &asset = parsed.get();
    if (asset.buffers.size() != 1 || !std::holds_alternative<fastgltf::sources::URI>(asset.buffers[0].data)) {
        return nullptr;
    }
    auto table = std::make_shared<BundleTable>();
    const std::string folder = path.substr(0, path.rfind('/') + 1);
    table->bin = folder + std::string(std::get<fastgltf::sources::URI>(asset.buffers[0].data).uri.path());
    const auto span = [&](std::optional<std::size_t> accessor_index) {
        Span out;
        if (!accessor_index || *accessor_index >= asset.accessors.size()) {
            return out;
        }
        const fastgltf::Accessor &accessor = asset.accessors[*accessor_index];
        if (!accessor.bufferViewIndex || accessor.sparse) {
            return out;
        }
        const fastgltf::BufferView &view = asset.bufferViews.at(*accessor.bufferViewIndex);
        out.offset = view.byteOffset + accessor.byteOffset;
        out.count = accessor.count;
        out.components = fastgltf::getNumComponents(accessor.type);
        out.type = accessor.componentType;
        out.stride = view.byteStride ? *view.byteStride : out.components * ComponentSize(accessor.componentType);
        out.present = true;
        return out;
    };
    table->meshes.resize(asset.meshes.size());
    for (std::size_t m = 0; m < asset.meshes.size(); m++) {
        const auto found = materials.find(m);
        if (found == materials.end()) {
            continue;
        }
        for (std::size_t p = 0; p < asset.meshes[m].primitives.size(); p++) {
            const fastgltf::Primitive &primitive = asset.meshes[m].primitives[p];
            const auto                 attribute = [&](std::string_view name) {
                const auto at = primitive.findAttribute(name);
                return span(at != primitive.attributes.end() ? std::optional(at->accessorIndex) : std::nullopt);
            };
            PrimitiveTable entry;
            entry.material = p < found->second.size() ? found->second[p] : std::nullopt;
            if (primitive.materialIndex && *primitive.materialIndex < asset.materials.size()) {
                const auto codes = extras.codes.find(*primitive.materialIndex);
                entry.look = LookOf(asset.materials[*primitive.materialIndex], codes != extras.codes.end() ? &codes->second : nullptr);
            }
            entry.position = attribute("POSITION");
            entry.normal = attribute("NORMAL");
            entry.uv = attribute("TEXCOORD_0");
            entry.colour = attribute("COLOR_0");
            entry.source = attribute("_SOURCE");
            entry.occlusion = attribute("_OCCLUSION");
            entry.indices = span(primitive.indicesAccessor ? std::optional(*primitive.indicesAccessor) : std::nullopt);
            table->meshes[m].push_back(entry);
        }
    }
    table->locals.resize(asset.nodes.size());
    table->parents.assign(asset.nodes.size(), -1);
    table->skinned.assign(asset.nodes.size(), false);
    for (std::size_t n = 0; n < asset.nodes.size(); n++) {
        const fastgltf::math::fmat4x4 local = fastgltf::getLocalTransformMatrix(asset.nodes[n]);
        for (std::size_t c = 0; c < 4; c++) {
            for (std::size_t r = 0; r < 4; r++) {
                table->locals[n][c * 4 + r] = local[c][r];
            }
        }
        table->skinned[n] = asset.nodes[n].skinIndex.has_value();
        for (const std::size_t child : asset.nodes[n].children) {
            if (child < table->parents.size()) {
                table->parents[child] = static_cast<std::int64_t>(n);
            }
        }
    }
    return table;
}

Matrix World(const BundleTable &table, std::size_t node) {
    Matrix world = table.locals.at(node);
    for (std::int64_t parent = table.parents.at(node); parent >= 0; parent = table.parents.at(static_cast<std::size_t>(parent))) {
        world = noktus::convert::Multiply(table.locals.at(static_cast<std::size_t>(parent)), world);
    }
    return world;
}

template <class T, std::size_t N>
bool Decode(std::span<const std::uint8_t> bytes, std::uint64_t base, const Span &span, std::vector<std::array<T, N>> &out) {
    if (!span.present || span.components != N) {
        return false;
    }
    const std::size_t size = ComponentSize(span.type);
    out.resize(span.count);
    for (std::size_t i = 0; i < span.count; i++) {
        const std::uint64_t at = span.offset - base + i * span.stride;
        if (at + N * size > bytes.size()) {
            return false;
        }
        for (std::size_t c = 0; c < N; c++) {
            const std::uint8_t *p = bytes.data() + at + c * size;
            if (span.type == fastgltf::ComponentType::Float) {
                float value = 0;
                std::memcpy(&value, p, 4);
                out[i][c] = static_cast<T>(value);
            } else if (span.type == fastgltf::ComponentType::UnsignedInt) {
                std::uint32_t value = 0;
                std::memcpy(&value, p, 4);
                out[i][c] = static_cast<T>(value);
            } else if (span.type == fastgltf::ComponentType::UnsignedShort) {
                std::uint16_t value = 0;
                std::memcpy(&value, p, 2);
                out[i][c] = static_cast<T>(value);
            } else if (span.type == fastgltf::ComponentType::UnsignedByte) {
                out[i][c] = static_cast<T>(*p);
            } else {
                return false;
            }
        }
    }
    return true;
}

std::shared_ptr<const Mesh> Read(const BundleTable &table, const Place &place) {
    if (place.mesh >= table.meshes.size() || table.meshes[place.mesh].empty() || place.node >= table.locals.size()) {
        return nullptr;
    }
    const std::vector<PrimitiveTable> &primitives = table.meshes[place.mesh];
    // The mesh's accessors lie together in the buffer: one read takes them all.
    std::uint64_t low = ~0ull;
    std::uint64_t high = 0;
    for (const PrimitiveTable &primitive : primitives) {
        for (const Span *span : {&primitive.position, &primitive.normal, &primitive.uv, &primitive.colour, &primitive.source, &primitive.indices}) {
            if (span->present && span->count > 0) {
                low = std::min(low, span->offset);
                high = std::max(high, span->offset + (span->count - 1) * span->stride + span->components * ComponentSize(span->type));
            }
        }
    }
    // A drawn mesh's bytes are a few megabytes at most (the disc's largest, the opening's, is under 30); past that the glTF is wrong.
    constexpr std::uint64_t kMostBytes = 64ull << 20;
    if (low >= high || high - low > kMostBytes) {
        if (low < high) {
            std::println(stderr, "{} mesh {}: its accessors span {} bytes, past what a mesh holds", table.bin, place.mesh, high - low);
        }
        return nullptr;
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(high - low));
    if (!DataReadReadRange(table.bin, low, bytes)) {
        return nullptr;
    }
    auto mesh = std::make_shared<Mesh>();
    for (const PrimitiveTable &primitive : primitives) {
        std::vector<std::array<float, 3>>         positions;
        std::vector<std::array<float, 3>>         normals;
        std::vector<std::array<float, 2>>         uvs;
        std::vector<std::array<float, 4>>         colours;
        std::vector<std::array<std::uint16_t, 4>> sources;
        std::vector<std::array<std::uint32_t, 1>> indices;
        if (!Decode(bytes, low, primitive.position, positions) || !Decode(bytes, low, primitive.normal, normals) ||
            !Decode(bytes, low, primitive.uv, uvs) || !Decode(bytes, low, primitive.source, sources) ||
            !Decode(bytes, low, primitive.indices, indices) || (primitive.colour.present && !Decode(bytes, low, primitive.colour, colours))) {
            return nullptr;
        }
        const std::size_t count = positions.size();
        if (normals.size() != count || uvs.size() != count || sources.size() != count || (!colours.empty() && colours.size() != count) ||
            (!mesh->runs.empty() && colours.empty() != mesh->colours.empty())) {
            return nullptr;
        }
        Run run{.material = primitive.material, .look = primitive.look, .first_vertex = static_cast<std::uint32_t>(mesh->positions.size()),
                .vertex_count = static_cast<std::uint32_t>(count), .indices = {}};
        for (const auto &[index] : indices) {
            if (index >= count) {
                return nullptr;
            }
            run.indices.push_back(run.first_vertex + index);
        }
        mesh->positions.insert(mesh->positions.end(), positions.begin(), positions.end());
        mesh->normals.insert(mesh->normals.end(), normals.begin(), normals.end());
        mesh->uvs.insert(mesh->uvs.end(), uvs.begin(), uvs.end());
        mesh->colours.insert(mesh->colours.end(), colours.begin(), colours.end());
        mesh->sources.insert(mesh->sources.end(), sources.begin(), sources.end());
        mesh->runs.push_back(std::move(run));
    }
    // The occlusion from the model's shape lies in a buffer of its own, after the rest: a read of its own, where every primitive has it.
    if (std::ranges::all_of(primitives, [](const PrimitiveTable &p) {
            return p.occlusion.present && p.occlusion.components == 1 && p.occlusion.type == fastgltf::ComponentType::UnsignedByte;
        })) {
        std::uint64_t first = ~0ull;
        std::uint64_t last = 0;
        for (const PrimitiveTable &primitive : primitives) {
            first = std::min(first, primitive.occlusion.offset);
            last = std::max(last, primitive.occlusion.offset + primitive.occlusion.count * primitive.occlusion.stride);
        }
        std::vector<std::uint8_t> shade(static_cast<std::size_t>(last - first));
        bool                      whole = last > first && last - first <= kMostBytes && DataReadReadRange(table.bin, first, shade);
        std::vector<float>        occlusion;
        for (std::size_t p = 0; whole && p < primitives.size(); p++) {
            std::vector<std::array<float, 1>> values;
            whole = Decode(shade, first, primitives[p].occlusion, values) && values.size() == mesh->runs[p].vertex_count;
            for (const auto &[value] : values) {
                occlusion.push_back(value / 255.0f);
            }
        }
        if (whole) {
            mesh->occlusion = std::move(occlusion);
        }
    }
    // A skinned mesh's vertices are in its model's space, its node's world at rest: back into the MDT's own, where the game draws them.
    if (table.skinned[place.node]) {
        const Matrix                world = World(table, place.node);
        const std::optional<Matrix> inverse = noktus::convert::Inverse(world);
        if (!inverse) {
            return nullptr;
        }
        for (std::array<float, 3> &p : mesh->positions) {
            std::array<float, 3> out{};
            for (std::size_t r = 0; r < 3; r++) {
                out[r] = (*inverse)[r] * p[0] + (*inverse)[4 + r] * p[1] + (*inverse)[8 + r] * p[2] + (*inverse)[12 + r];
            }
            p = out;
        }
        // A normal was carried by the inverse transpose; back by the transpose.
        for (std::array<float, 3> &n : mesh->normals) {
            std::array<float, 3> out{};
            for (std::size_t r = 0; r < 3; r++) {
                out[r] = world[r * 4] * n[0] + world[r * 4 + 1] * n[1] + world[r * 4 + 2] * n[2];
            }
            const float length = std::sqrt(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
            n = length > 1e-20f ? std::array<float, 3>{out[0] / length, out[1] / length, out[2] / length} : std::array<float, 3>{0.0f, 1.0f, 0.0f};
        }
    }
    return mesh;
}

} // namespace

Look StandardLook(AlphaMode mode, float cutoff, bool double_sided, bool unlit, bool emissive) {
    Look look;
    look.blend = mode == AlphaMode::Blend ? Look::Blend::Alpha : Look::Blend::Opaque;
    if (mode == AlphaMode::Mask) {
        look.alpha_ref = static_cast<int>(std::lround(std::clamp(static_cast<double>(cutoff), 0.0, 1.0) * 128.0));
    }
    look.cull = !double_sided;
    look.self_lit = unlit;
    look.light = emissive;
    return look;
}

Look CodedLook(Look look, std::string_view codes) {
    // Everything the game does blends, testing too where the frame asks; the light was told from the frame's whole name.
    const noktus::convert::FrameCodes game = noktus::convert::ReadFrameCodes("x__" + std::string(codes));
    look.blend = game.blend > 0 ? Look::Blend::Add : game.blend < 0 ? Look::Blend::Subtract : Look::Blend::Alpha;
    look.alpha_ref = game.alpha_ref.value_or(-1);
    look.depth_write = game.depth_write;
    look.ignore_depth = game.ignore_depth;
    look.cull = game.one_sided;
    look.self_lit = game.self_lit;
    look.boosted = game.boosted;
    return look;
}

bool LooksOn() {
    // On unless DC_MODEL_MATERIALS=0, for comparing with the registers the frames set.
    static const bool on = [] {
        const char *value = std::getenv("DC_MODEL_MATERIALS");
        return value == nullptr || std::string_view(value) != "0";
    }();
    return on;
}

bool LooksChecking() {
    static const bool checking = Variable("DC_MODEL_MATERIALS_CHECK");
    return checking;
}

bool On() {
    static const bool on = [] {
        // On unless DC_GLTF_MODELS=0, for comparing with the models built from their MDTs.
        const char *value = std::getenv("DC_GLTF_MODELS");
        return value == nullptr || std::string_view(value) != "0";
    }();
    return on;
}

bool Checking() {
    static const bool checking = [] {
        const char *value = std::getenv("DC_GLTF_MODELS_CHECK");
        return On() && value != nullptr && std::string_view(value) == "1";
    }();
    return checking;
}

std::optional<std::string> KeyOf(const void *mdt) {
    std::uint32_t size = 0;
    std::memcpy(&size, static_cast<const std::uint8_t *>(mdt) + 8, 4);
    return noktus::convert::MeshKey(std::span(static_cast<const unsigned char *>(mdt), size));
}

std::shared_ptr<const Mesh> Find(const void *mdt) {
    const std::optional<std::string> key = KeyOf(mdt);
    return key ? FindByKey(*key) : nullptr;
}

std::shared_ptr<const Mesh> FindByKey(std::string_view key) {
    const platform::load_profile::Span profile(platform::load_profile::Kind::Mesh);
    if (key.empty()) {
        return nullptr;
    }
    std::shared_ptr<BundleTable> table;
    Place                        place;
    {
        std::scoped_lock guard(lock);
        if (generation != DataReadGeneration()) {
            index.reset();
            bundles.clear();
            if (!LoadIndex()) {
                index = Index{};
            }
            // After reading: reading the index may be what indexes the data.
            generation = DataReadGeneration();
        }
        const auto found = index->meshes.find(std::string(key));
        if (found == index->meshes.end()) {
            return nullptr;
        }
        place = found->second;
        auto &cached = bundles[place.bundle];
        if (!cached) {
            cached = place.bundle < index->bundles.size() ? LoadBundle(index->bundles[place.bundle]) : nullptr;
            // A bundle that can't be read is remembered as holding nothing, rather than parsed again for each of its models.
            if (!cached) {
                cached = std::make_shared<BundleTable>();
            }
        }
        table = cached;
    }
    return table ? Read(*table, place) : nullptr;
}

void Reset() {
    std::scoped_lock guard(lock);
    generation = ~0ull;
    index.reset();
    bundles.clear();
}

} // namespace dc::data::model_meshes
