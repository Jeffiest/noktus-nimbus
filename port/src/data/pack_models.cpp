#include "data/pack_models.hpp"

#include <cstdint>
#include <cstring>
#include <format>
#include <variant>
#include <mutex>
#include <print>
#include <span>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include <algorithm>
#include <filesystem>
#include <map>
#include <set>

#include <fastgltf/core.hpp>
#include <fastgltf/tools.hpp>
#include <nlohmann/json.hpp>
#include <simdjson.h>

#include "data/data_read.hpp"
#include "dcdata.hpp"
#include "model_math.hpp"
#include "model_records.hpp"
#include "platform/datapacks.hpp"
#include "platform/png_image.hpp"
#include "platform/vfs.hpp"

namespace dc::data::pack_models {

namespace {

struct Known {
    std::string bundle;
    std::size_t scene = 0;
    std::string path; // where export-model writes it
};

struct State {
    std::uint64_t                                         data = ~0ull; // the generations read at
    std::uint64_t                                         packs = ~0ull;
    bool                                                  any = false;  // whether any pack holds a model
    bool                                                  indexed = false;
    std::unordered_map<std::string, std::vector<Known>>   models;       // by ModelKey: every model of those bytes, models.json's order
    std::unordered_map<std::string, std::string>          keys;         // by source, its path folded: its ModelKey
    std::map<std::string, std::shared_ptr<const Model>>   read;         // each pack model by its path and the frames it was read against
                                                                        // (one file may sit on different models), null for none or failing
};

std::mutex lock;
State      state;

// What the game has in memory may run past the MDS's own bytes; SceneExtent reads only as far as its frames and meshes say. A model whose
// last mesh's size word claims more than its file holds (the converter clamps such a key to the file) reads on past it here, and goes
// unknown: a pack's model for it is never found.
constexpr std::size_t kMostBytes = 64u << 20;

void Fresh() {
    const std::uint64_t data = DataReadGeneration();
    const std::uint64_t packs = platform::datapacks::Generation();
    if (state.data == data && state.packs == packs) {
        return;
    }
    state = State{};
    state.data = data;
    state.packs = packs;
    state.any = platform::datapacks::HoldsAny(".glb") || platform::datapacks::HoldsAny(".gltf");
}

void ReadIndex() {
    state.indexed = true;
    std::vector<std::uint8_t> bytes;
    if (!DataReadReadFile("models.json", bytes)) {
        return;
    }
    try {
        const nlohmann::json index = nlohmann::json::parse(bytes.begin(), bytes.end());
        for (const auto &[source, entry] : index.items()) {
            if (entry.is_object() && entry.value("kind", "") == "model" && entry.contains("model_key") && entry.contains("bundle") &&
                entry.contains("export")) {
                state.keys[dcdata::FoldPath(source)] = entry["model_key"].get<std::string>();
                state.models[entry["model_key"].get<std::string>()].push_back(
                    Known{entry["bundle"].get<std::string>(), entry.value("index", std::size_t{0}), entry["export"].get<std::string>()});
            }
        }
    } catch (const nlohmann::json::exception &error) {
        std::println(stderr, "pack models: models.json can't be read: {}", error.what());
    }
}

// A pack model's limits: a model the game draws a hundred of a frame can't be a film's.
constexpr std::size_t   kMostVertices = 1'000'000;
constexpr std::uint32_t kMostSide = 4096;

// A node's frame name: before any "__" codes, ASCII case aside. The converter's shear helper, which carries a frame's turn (and its mesh,
// skin and children) under the frame's node, is "<frame>.rotation" (model_clips.cpp): it stands for its frame.
std::string Stem(std::string_view name) {
    if (name.ends_with(".rotation")) {
        name.remove_suffix(std::string_view(".rotation").size());
    }
    std::string stem(name.substr(0, std::min(name.find("__"), name.size())));
    std::ranges::transform(stem, stem.begin(), [](unsigned char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c); });
    return stem;
}

// What export-model writes in extras that a pack keeps: a material's frame codes, a picture's game texture.
struct Extras {
    std::map<std::size_t, std::string> codes;    // by material
    std::map<std::size_t, std::string> textures; // by image
};

void ReadExtras(simdjson::dom::object *extras, std::size_t object, fastgltf::Category category, void *user) {
    auto            &read = *static_cast<Extras *>(user);
    std::string_view value;
    if (category == fastgltf::Category::Materials && (*extras)["game_codes"].get_string().get(value) == simdjson::SUCCESS) {
        read.codes[object] = std::string(value);
    } else if (category == fastgltf::Category::Images && (*extras)["game_texture"].get_string().get(value) == simdjson::SUCCESS) {
        read.textures[object] = std::string(value);
    }
}

Matrix Columns(const fastgltf::math::fmat4x4 &m) {
    Matrix out{};
    for (std::size_t c = 0; c < 4; c++) {
        for (std::size_t r = 0; r < 4; r++) {
            out[c * 4 + r] = m[c][r];
        }
    }
    return out;
}

// An accessor's elements, if it holds what's asked: `components` of them a vertex.
template <class Element>
bool Elements(const fastgltf::Asset &asset, std::size_t accessor, fastgltf::AccessorType type, std::vector<Element> &out) {
    if (accessor >= asset.accessors.size() || asset.accessors[accessor].type != type) {
        return false;
    }
    out.resize(asset.accessors[accessor].count);
    fastgltf::iterateAccessorWithIndex<Element>(asset, asset.accessors[accessor], [&](Element value, std::size_t i) { out[i] = value; });
    return true;
}

std::optional<std::size_t> Attribute(const fastgltf::Primitive &primitive, std::string_view name) {
    const auto found = primitive.findAttribute(name);
    return found != primitive.attributes.end() ? std::optional(found->accessorIndex) : std::nullopt;
}

} // namespace

std::shared_ptr<const Model> Read(std::span<const std::uint8_t> file, std::string_view path, std::span<const std::string> frames,
                                  const Neighbour &neighbour, std::string &why) {
    auto input = fastgltf::GltfDataBuffer::FromBytes(reinterpret_cast<const std::byte *>(file.data()), file.size());
    if (input.error() != fastgltf::Error::None) {
        why = "it can't be read";
        return nullptr;
    }
    Extras           extras;
    fastgltf::Parser parser(fastgltf::Extensions::KHR_materials_unlit);
    parser.setExtrasParseCallback(ReadExtras);
    parser.setUserPointer(&extras);
    auto parsed = parser.loadGltf(input.get(), {}, fastgltf::Options::LoadGLBBuffers, fastgltf::Category::All & ~fastgltf::Category::Animations);
    if (parsed.error() != fastgltf::Error::None) {
        why = std::string("it isn't glTF it can read: ") + std::string(fastgltf::getErrorMessage(parsed.error()));
        return nullptr;
    }
    fastgltf::Asset &asset = parsed.get();
    const std::string folder(path.substr(0, path.rfind('/') + 1));
    const auto        beside = [&](const fastgltf::URI &uri, std::vector<std::uint8_t> &bytes) {
        if (!uri.isLocalPath()) {
            return false;
        }
        const std::string at = std::filesystem::path(folder + std::string(uri.path())).lexically_normal().generic_string();
        return !at.starts_with("..") && neighbour(at, bytes);
    };
    // A .gltf's buffers lie beside it in the pack.
    for (fastgltf::Buffer &buffer : asset.buffers) {
        if (const auto *uri = std::get_if<fastgltf::sources::URI>(&buffer.data)) {
            std::vector<std::uint8_t> bytes;
            if (!beside(uri->uri, bytes) || bytes.size() < uri->fileByteOffset + buffer.byteLength) {
                why = std::format("its buffer {} can't be read", std::string(uri->uri.path()));
                return nullptr;
            }
            fastgltf::sources::Vector loaded;
            loaded.bytes.resize(buffer.byteLength);
            std::memcpy(loaded.bytes.data(), bytes.data() + uri->fileByteOffset, buffer.byteLength);
            buffer.data = std::move(loaded);
        }
        if (!std::holds_alternative<fastgltf::sources::Array>(buffer.data) && !std::holds_alternative<fastgltf::sources::Vector>(buffer.data) &&
            !std::holds_alternative<fastgltf::sources::ByteView>(buffer.data)) {
            why = "a buffer has no data";
            return nullptr;
        }
    }
    if (const fastgltf::Error invalid = fastgltf::validate(asset); invalid != fastgltf::Error::None) {
        why = std::string("it isn't valid glTF: ") + std::string(fastgltf::getErrorMessage(invalid));
        return nullptr;
    }

    auto model = std::make_shared<Model>();
    model->file = std::string(path);
    std::map<std::string, std::size_t> frame_of;
    for (std::size_t f = 0; f < frames.size(); f++) {
        // The game never places a func_ object (LoadMDSFile skips it): no mesh can stand there.
        if (!std::string_view(frames[f]).starts_with("func_")) {
            frame_of.try_emplace(Stem(frames[f]), f);
        }
    }
    model->nodes.resize(asset.nodes.size());
    for (std::size_t n = 0; n < asset.nodes.size(); n++) {
        Node &node = model->nodes[n];
        node.name = Stem(std::string_view(asset.nodes[n].name));
        node.local = Columns(fastgltf::getLocalTransformMatrix(asset.nodes[n]));
        if (const auto frame = frame_of.find(node.name); frame != frame_of.end()) {
            node.frame = frame->second;
        }
        for (const std::size_t child : asset.nodes[n].children) {
            if (child < model->nodes.size()) {
                model->nodes[child].parent = static_cast<int>(n);
            }
        }
    }
    for (const fastgltf::Skin &skin : asset.skins) {
        Skin read;
        for (const std::size_t joint : skin.joints) {
            if (!model->nodes[joint].frame) {
                why = std::format("its joint {} is no frame of the model", std::string_view(asset.nodes[joint].name));
                return nullptr;
            }
            read.frames.push_back(*model->nodes[joint].frame);
        }
        std::vector<fastgltf::math::fmat4x4> binds;
        if (skin.inverseBindMatrices && !Elements(asset, *skin.inverseBindMatrices, fastgltf::AccessorType::Mat4, binds)) {
            why = "a skin's inverse binds can't be read";
            return nullptr;
        }
        binds.resize(skin.joints.size(), fastgltf::math::fmat4x4());
        for (const auto &bind : binds) {
            read.inverse_binds.push_back(Columns(bind));
        }
        model->skins.push_back(std::move(read));
    }

    std::size_t vertices = 0;
    for (std::size_t n = 0; n < asset.nodes.size(); n++) {
        if (!asset.nodes[n].meshIndex) {
            continue;
        }
        Mesh mesh{.node = n, .skin = asset.nodes[n].skinIndex ? std::optional<std::size_t>(*asset.nodes[n].skinIndex) : std::nullopt, .primitives = {}};
        for (const fastgltf::Primitive &primitive : asset.meshes[*asset.nodes[n].meshIndex].primitives) {
            if (primitive.type != fastgltf::PrimitiveType::Triangles) {
                why = "a primitive isn't triangles";
                return nullptr;
            }
            Primitive read;
            std::vector<fastgltf::math::fvec3> positions;
            std::vector<fastgltf::math::fvec3> normals;
            const auto position = Attribute(primitive, "POSITION");
            const auto normal = Attribute(primitive, "NORMAL");
            if (!position || !Elements(asset, *position, fastgltf::AccessorType::Vec3, positions)) {
                why = "a primitive has no positions";
                return nullptr;
            }
            if (!normal || !Elements(asset, *normal, fastgltf::AccessorType::Vec3, normals) || normals.size() != positions.size()) {
                why = "a primitive has no normals";
                return nullptr;
            }
            const std::size_t count = positions.size();
            vertices += count;
            if (vertices > kMostVertices) {
                why = std::format("it has more than {} vertices", kMostVertices);
                return nullptr;
            }
            for (std::size_t v = 0; v < count; v++) {
                read.positions.push_back({positions[v][0], positions[v][1], positions[v][2]});
                read.normals.push_back({normals[v][0], normals[v][1], normals[v][2]});
            }
            std::vector<fastgltf::math::fvec2> uvs;
            if (const auto uv = Attribute(primitive, "TEXCOORD_0"); uv && Elements(asset, *uv, fastgltf::AccessorType::Vec2, uvs) && uvs.size() == count) {
                for (const auto &t : uvs) {
                    read.uvs.push_back({t[0], t[1]});
                }
            } else {
                read.uvs.assign(count, {0.0f, 0.0f});
            }
            if (const auto colour = Attribute(primitive, "COLOR_0")) {
                std::vector<fastgltf::math::fvec4> rgba;
                std::vector<fastgltf::math::fvec3> rgb;
                if (Elements(asset, *colour, fastgltf::AccessorType::Vec4, rgba) && rgba.size() == count) {
                    for (const auto &c : rgba) {
                        read.colours.push_back({c[0], c[1], c[2], c[3]});
                    }
                } else if (Elements(asset, *colour, fastgltf::AccessorType::Vec3, rgb) && rgb.size() == count) {
                    for (const auto &c : rgb) {
                        read.colours.push_back({c[0], c[1], c[2], 1.0f});
                    }
                }
            }
            if (const auto occlusion = Attribute(primitive, "_OCCLUSION")) {
                std::vector<float> values;
                if (Elements(asset, *occlusion, fastgltf::AccessorType::Scalar, values) && values.size() == count) {
                    read.occlusion = std::move(values);
                }
            }
            if (mesh.skin) {
                read.joints.assign(count, {});
                read.weights.assign(count, {});
                for (std::size_t set = 0; set < 2; set++) {
                    const auto joints = Attribute(primitive, std::format("JOINTS_{}", set));
                    const auto weights = Attribute(primitive, std::format("WEIGHTS_{}", set));
                    if (!joints || !weights) {
                        continue;
                    }
                    std::vector<fastgltf::math::vec<std::uint16_t, 4>> j;
                    std::vector<fastgltf::math::fvec4>                 w;
                    if (!Elements(asset, *joints, fastgltf::AccessorType::Vec4, j) || !Elements(asset, *weights, fastgltf::AccessorType::Vec4, w) ||
                        j.size() != count || w.size() != count) {
                        why = "a primitive's joints or weights can't be read";
                        return nullptr;
                    }
                    for (std::size_t v = 0; v < count; v++) {
                        for (std::size_t k = 0; k < 4; k++) {
                            if (w[v][k] > 0.0f && j[v][k] >= model->skins[*mesh.skin].frames.size()) {
                                why = "a vertex names a joint its skin hasn't";
                                return nullptr;
                            }
                            read.joints[v][set * 4 + k] = j[v][k];
                            read.weights[v][set * 4 + k] = w[v][k];
                        }
                    }
                }
                if (Attribute(primitive, "JOINTS_2")) {
                    why = "a vertex has more than 8 joints";
                    return nullptr;
                }
            }
            if (primitive.indicesAccessor) {
                std::vector<std::uint32_t> indices;
                if (!Elements(asset, *primitive.indicesAccessor, fastgltf::AccessorType::Scalar, indices)) {
                    why = "a primitive's triangles can't be read";
                    return nullptr;
                }
                read.indices = std::move(indices);
            } else {
                read.indices.resize(count);
                for (std::size_t v = 0; v < count; v++) {
                    read.indices[v] = static_cast<std::uint32_t>(v);
                }
            }
            if (read.indices.size() % 3 != 0 || std::ranges::any_of(read.indices, [&](std::uint32_t i) { return i >= count; })) {
                why = "a primitive's triangles name vertices it hasn't";
                return nullptr;
            }
            read.material = primitive.materialIndex ? std::optional<std::size_t>(*primitive.materialIndex) : std::nullopt;
            mesh.primitives.push_back(std::move(read));
        }
        model->meshes.push_back(std::move(mesh));
    }

    for (std::size_t i = 0; i < asset.images.size(); i++) {
        Picture picture;
        if (const auto game = extras.textures.find(i); game != extras.textures.end()) {
            picture.game_texture = game->second;
            model->pictures.push_back(std::move(picture));
            continue;
        }
        std::vector<std::uint8_t> bytes;
        const bool                found = std::visit(fastgltf::visitor{
                                          [&](const fastgltf::sources::BufferView &view) {
                                              const auto data = fastgltf::DefaultBufferDataAdapter{}(asset, view.bufferViewIndex);
                                              bytes.assign(reinterpret_cast<const std::uint8_t *>(data.data()),
                                                           reinterpret_cast<const std::uint8_t *>(data.data()) + data.size());
                                              return true;
                                          },
                                          [&](const fastgltf::sources::URI &uri) { return beside(uri.uri, bytes); },
                                          [&](const fastgltf::sources::Array &array) {
                                              bytes.assign(reinterpret_cast<const std::uint8_t *>(array.bytes.data()),
                                                           reinterpret_cast<const std::uint8_t *>(array.bytes.data()) + array.bytes.size());
                                              return true;
                                          },
                                          [&](const fastgltf::sources::Vector &vector) {
                                              bytes.assign(reinterpret_cast<const std::uint8_t *>(vector.bytes.data()),
                                                           reinterpret_cast<const std::uint8_t *>(vector.bytes.data()) + vector.bytes.size());
                                              return true;
                                          },
                                          [](const auto &) { return false; },
                                      },
                                                     asset.images[i].data);
        int width = 0;
        int height = 0;
        if (!found || !platform::PngDecodeRgba(bytes, width, height, picture.rgba) || width <= 0 || height <= 0) {
            why = std::format("its picture {} can't be read (PNG only)", i);
            return nullptr;
        }
        if (static_cast<std::uint32_t>(width) > kMostSide || static_cast<std::uint32_t>(height) > kMostSide) {
            why = std::format("its picture {} is larger than {} a side", i, kMostSide);
            return nullptr;
        }
        picture.width = static_cast<std::uint32_t>(width);
        picture.height = static_cast<std::uint32_t>(height);
        model->pictures.push_back(std::move(picture));
    }

    for (std::size_t m = 0; m < asset.materials.size(); m++) {
        const fastgltf::Material &material = asset.materials[m];
        const model_meshes::AlphaMode mode = material.alphaMode == fastgltf::AlphaMode::Opaque ? model_meshes::AlphaMode::Opaque
                                             : material.alphaMode == fastgltf::AlphaMode::Mask ? model_meshes::AlphaMode::Mask
                                                                                               : model_meshes::AlphaMode::Blend;
        const bool emissive = material.emissiveTexture.has_value() || material.emissiveFactor.x() > 0.0f || material.emissiveFactor.y() > 0.0f ||
                              material.emissiveFactor.z() > 0.0f;
        Material read;
        read.look = model_meshes::StandardLook(mode, material.alphaCutoff, material.doubleSided, material.unlit, emissive);
        if (const auto codes = extras.codes.find(m); codes != extras.codes.end()) {
            read.look = model_meshes::CodedLook(read.look, codes->second);
        }
        read.look.coded = false; // a pack's model is drawn as its own materials say
        const auto &factor = material.pbrData.baseColorFactor;
        read.colour = {factor[0], factor[1], factor[2], factor[3]};
        if (material.pbrData.baseColorTexture && material.pbrData.baseColorTexture->textureIndex < asset.textures.size()) {
            const fastgltf::Texture &texture = asset.textures[material.pbrData.baseColorTexture->textureIndex];
            if (texture.imageIndex && *texture.imageIndex < model->pictures.size()) {
                read.picture = *texture.imageIndex;
            }
        }
        model->materials.push_back(std::move(read));
    }
    return model;
}

namespace {

std::shared_ptr<const Model> FindUnlocked(const Identity &identity, std::span<const std::string> frames) {
    // Its nodes' frames are indices into these frames: the same file read against another model's frames is another entry.
    std::string key = identity.file.empty() ? identity.path : identity.file;
    for (const std::string &frame : frames) {
        key += '\n';
        key += frame;
    }
    if (const auto known = state.read.find(key); known != state.read.end()) {
        return known->second;
    }
    std::vector<std::string> alternatives;
    if (!identity.file.empty()) {
        alternatives.push_back(identity.file);
    }
    for (const std::string &path : identity.paths) {
        if (!identity.file.empty()) {
            break;
        }
        alternatives.push_back(path + ".glb");
        alternatives.push_back(path + ".gltf");
    }
    std::shared_ptr<const Model> model;
    if (const vfs::Ref ref = platform::datapacks::FindFirst(alternatives)) {
        std::vector<std::uint8_t> bytes;
        std::string               why;
        const std::string         name = ref.Name();
        // A .gltf's buffers and pictures from its own pack, never another's at the same path.
        const Neighbour neighbour = [&ref](std::string_view at, std::vector<std::uint8_t> &out) {
            for (const vfs::Ref &file : platform::datapacks::Find(at)) {
                if (file.mount() == ref.mount()) {
                    return vfs::Read(file, out);
                }
            }
            return false;
        };
        if (!vfs::Read(ref, bytes)) {
            why = "it can't be read";
        } else {
            model = Read(bytes, name, frames, neighbour, why);
        }
        if (!model) {
            std::println(stderr, "datapacks: {}: a model the game can't use, so it draws its own: {}", ref.Display(), why);
        }
    }
    return state.read[key] = model;
}

} // namespace

std::shared_ptr<const Model> Find(const Identity &identity, std::span<const std::string> frames) {
    const std::scoped_lock guard(lock);
    Fresh();
    if (!state.any) {
        return nullptr;
    }
    return FindUnlocked(identity, frames);
}

Matrix Multiply(const Matrix &a, const Matrix &b) {
    return noktus::convert::Multiply(a, b);
}

std::optional<Matrix> Inverse(const Matrix &m) {
    return noktus::convert::Inverse(m);
}

namespace {

// Every model of a key's bytes, the first models.json lists as its own. The lock held.
std::optional<Identity> IdentityOf(const std::string &key) {
    const auto known = state.models.find(key);
    if (known == state.models.end()) {
        return std::nullopt;
    }
    const Known &first = known->second.front();
    Identity     identity{first.bundle, first.scene, first.path, {}};
    for (const Known &model : known->second) {
        identity.paths.push_back(model.path);
    }
    return identity;
}

} // namespace

std::optional<Identity> Identify(const void *mds, std::size_t size, bool always) {
    if (mds == nullptr) {
        return std::nullopt;
    }
    const std::scoped_lock guard(lock);
    Fresh();
    if (!state.any && !always) {
        return std::nullopt;
    }
    if (!state.indexed) {
        ReadIndex();
    }
    const std::optional<std::string> key = noktus::convert::ModelKey(std::span(static_cast<const unsigned char *>(mds), size != 0 ? size : kMostBytes));
    return key ? IdentityOf(*key) : std::nullopt;
}

std::optional<Identity> IdentifyNamed(std::string_view alias, bool always) {
    const std::scoped_lock guard(lock);
    Fresh();
    if (!state.any && !always) {
        return std::nullopt;
    }
    if (!state.indexed) {
        ReadIndex();
    }
    const auto key = state.keys.find(dcdata::FoldPath(alias));
    return key != state.keys.end() ? IdentityOf(key->second) : std::nullopt;
}

void Reset() {
    const std::scoped_lock guard(lock);
    state = State{};
}

namespace {

// The custom item model the loads in progress take (ItemModel), on this thread: the game loads on one.
thread_local std::vector<std::string> item_models;

} // namespace

ItemModel::ItemModel(std::string path) {
    item_models.push_back(std::move(path));
}

ItemModel::~ItemModel() {
    item_models.pop_back();
}

std::optional<Identity> ScopedItemModel() {
    if (item_models.empty() || item_models.back().empty()) {
        return std::nullopt;
    }
    std::string path = item_models.back();
    for (const std::string_view extension : {".glb", ".gltf"}) {
        if (vfs::FoldKey(path).ends_with(extension)) {
            path.resize(path.size() - extension.size());
        }
    }
    return Identity{.path = path, .paths = {path}, .file = item_models.back()};
}

} // namespace dc::data::pack_models
