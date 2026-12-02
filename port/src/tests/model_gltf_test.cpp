#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <span>
#include <string>
#include <print>
#include <vector>

#include "data/data_read.hpp"
#include "data/model_meshes.hpp"
#include "data/pack_models.hpp"
#include "dcdata.hpp"
#include "model_math.hpp"
#include "model_records.hpp"
#include "platform/paths.hpp"
#include "platform_fixture.hpp"

// The models' glTF against the disc's own records (docs/MODEL_FRAMEWORK.md, "Drawn as the game draws"): every mesh's triangles as the game
// draws them, and every skinned mesh posed where MotionProc2 puts it. Both need data that noktus-convert models has converted, in
// DC_MODEL_DATA; DC_MODEL_PART=k/parts splits the bundles across processes run side by side, DC_MODEL_ONLY=<bundle> checks one.
namespace dc::test {

using namespace dc::data;
using noktus::convert::Matrix;

namespace {

// The bytes a source alias names in the raw tree: a file, the pack members inside it, or a scene
// at an offset of either ("gedit/s26/scene.scn#offset:4016").
std::vector<std::uint8_t> Original(const std::filesystem::path &raw, const std::string &alias) {
    std::vector<std::string> parts;
    for (std::size_t start = 0;;) {
        const std::size_t slash = alias.find('/', start);
        parts.push_back(alias.substr(start, slash - start));
        if (slash == std::string::npos) {
            break;
        }
        start = slash + 1;
    }
    std::filesystem::path file = raw;
    std::size_t           next = 0;
    for (; next < parts.size(); next++) {
        file /= parts[next].substr(0, parts[next].find('#'));
        if (std::filesystem::is_regular_file(file)) {
            break;
        }
    }
    std::ifstream             stream(file, std::ios::binary);
    std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    for (std::size_t part = next; part < parts.size(); part++) {
        const std::string &name = parts[part];
        const std::size_t  marker = name.find('#');
        if (part > next) {
            const auto        members = dcdata::ReadPack(bytes);
            const std::string base = name.substr(0, marker);
            std::size_t       wanted = members.size();
            if (marker != std::string::npos && name.compare(marker, 7, "#entry:") == 0) {
                wanted = std::stoul(name.substr(marker + 7));
            } else {
                for (std::size_t m = 0; m < members.size(); m++) {
                    if (members[m].name == base) {
                        wanted = m;
                        break;
                    }
                }
            }
            if (wanted >= members.size()) {
                return {};
            }
            bytes.assign(members[wanted].data.begin(), members[wanted].data.end());
        }
        if (marker != std::string::npos && name.compare(marker, 8, "#offset:") == 0) {
            bytes.erase(bytes.begin(), bytes.begin() + std::stoul(name.substr(marker + 8)));
        }
    }
    return bytes;
}

bool InPart(const std::string &bundle) {
    if (const char *only = std::getenv("DC_MODEL_ONLY")) {
        return bundle == only;
    }
    const std::size_t n = std::hash<std::string>{}(bundle);
    const char       *part = std::getenv("DC_MODEL_PART");
    unsigned          k = 0;
    unsigned          parts = 1;
    if (part == nullptr || std::sscanf(part, "%u/%u", &k, &parts) != 2 || parts == 0) {
        return true;
    }
    return n % parts == k;
}

// A bundle's glTF and its buffer, read through the data.
struct GltfFile {
    nlohmann::json            doc;
    std::vector<std::uint8_t> bin;
};

// Where a bundle's file sits in the data, as the runtime finds it: inside a pack's own folder for a pack member's.
std::string OnDisk(std::string_view path) {
    return dcdata::PublishedPath(path, [](std::string_view prefix) { return DataFileExists(prefix); });
}

std::optional<GltfFile> ReadGltf(const std::string &bundle) {
    std::vector<std::uint8_t> bytes;
    const std::string         path = OnDisk(bundle);
    if (!DataReadReadFile(path, bytes)) {
        return std::nullopt;
    }
    GltfFile file{.doc = nlohmann::json::parse(bytes.begin(), bytes.end()), .bin = {}};
    // A model with nothing drawn has no buffer.
    const std::string folder = path.substr(0, path.rfind('/') + 1);
    if (file.doc.contains("buffers") && !DataReadReadFile(folder + file.doc["buffers"].at(0).at("uri").get<std::string>(), file.bin)) {
        return std::nullopt;
    }
    return file;
}

std::size_t Width(const std::string &type) {
    return type == "SCALAR" ? 1 : type == "VEC2" ? 2 : type == "VEC3" ? 3 : type == "VEC4" ? 4 : 16;
}

// An accessor's values as floats, whatever its components are (the converter never strides them).
std::vector<float> Values(const GltfFile &file, std::size_t accessor) {
    const nlohmann::json &a = file.doc.at("accessors").at(accessor);
    const nlohmann::json &view = file.doc.at("bufferViews").at(a.at("bufferView").get<std::size_t>());
    const std::size_t     at = view.value("byteOffset", std::size_t{0}) + a.value("byteOffset", std::size_t{0});
    const std::size_t     count = a.at("count").get<std::size_t>() * Width(a.at("type").get<std::string>());
    const int             component = a.at("componentType").get<int>();
    const std::size_t     size = component == 5126 || component == 5125 ? 4 : component == 5123 ? 2 : 1;
    std::vector<float>    out(count);
    if (at > file.bin.size() || count * size > file.bin.size() - at) {
        ADD_FAILURE() << "an accessor runs past its buffer";
        return {};
    }
    for (std::size_t i = 0; i < count; i++) {
        const std::uint8_t *p = file.bin.data() + at + i * size;
        if (component == 5126) {
            std::memcpy(&out[i], p, 4);
        } else if (component == 5125) {
            std::uint32_t value = 0;
            std::memcpy(&value, p, 4);
            out[i] = static_cast<float>(value);
        } else if (component == 5123) {
            std::uint16_t value = 0;
            std::memcpy(&value, p, 2);
            out[i] = static_cast<float>(value);
        } else {
            out[i] = static_cast<float>(*p);
        }
    }
    return out;
}

Matrix MatrixOf(const nlohmann::json &values) {
    Matrix m{};
    for (std::size_t i = 0; i < 16; i++) {
        m[i] = values.at(i).get<float>();
    }
    return m;
}

std::array<float, 3> Apply(const Matrix &m, const std::array<float, 3> &v) {
    std::array<float, 3> out{};
    for (std::size_t r = 0; r < 3; r++) {
        out[r] = m[r] * v[0] + m[4 + r] * v[1] + m[8 + r] * v[2] + m[12 + r];
    }
    return out;
}

std::uint32_t Word(std::span<const std::uint8_t> bytes, std::size_t at) {
    std::uint32_t value = 0;
    if (at + 4 <= bytes.size()) {
        std::memcpy(&value, bytes.data() + at, 4);
    }
    return value;
}

std::array<float, 4> Lanes(std::span<const std::uint8_t> bytes, std::size_t at) {
    std::array<float, 4> value{};
    if (at + 16 <= bytes.size()) {
        std::memcpy(value.data(), bytes.data() + at, 16);
    }
    return value;
}

std::string Stem(const std::string &alias) {
    const std::string name = alias.substr(alias.rfind('/') + 1);
    return name.substr(0, name.rfind('.'));
}

// A model's frames as the disc has them: each one's parent, local matrix and mesh (where it starts in the model's bytes); a lone MDT is one
// frame, its mesh the whole.
struct SourceFrame {
    std::int32_t               parent = -1;
    Matrix                     local{};
    std::optional<std::size_t> mdt;
};

std::vector<SourceFrame> SourceFrames(std::span<const std::uint8_t> bytes) {
    std::vector<SourceFrame> frames;
    if (bytes.size() >= 4 && std::memcmp(bytes.data(), "MDT\0", 4) == 0) {
        frames.push_back({.parent = -1, .local = noktus::convert::Identity(), .mdt = 0});
        return frames;
    }
    std::size_t at = Word(bytes, 12);
    for (std::size_t id = 0; id < Word(bytes, 8) && at + 112 <= bytes.size(); id++) {
        SourceFrame frame;
        if (const std::size_t mdt = Word(bytes, at + 40); mdt > 0) {
            frame.mdt = mdt;
        }
        frame.parent = static_cast<std::int32_t>(Word(bytes, at + 44));
        std::memcpy(frame.local.data(), bytes.data() + at + 48, 64);
        frames.push_back(frame);
        at += Word(bytes, at + 4);
    }
    return frames;
}

std::vector<Matrix> Worlds(const std::vector<SourceFrame> &frames, const std::vector<Matrix> &locals) {
    std::vector<Matrix> world(frames.size());
    for (std::size_t f = 0; f < frames.size(); f++) {
        world[f] = frames[f].parent >= 0 ? noktus::convert::Multiply(world[static_cast<std::size_t>(frames[f].parent)], locals[f]) : locals[f];
    }
    return world;
}

// The game's triangles of a drawn MDT (CreateVUdataFromMDT, port/src/game/visualvu1.cpp), each corner its four stream entries (0xFFFF for
// no colour), in runs of a material: a strip naming none (-1) is drawn with the one before it. Triangles of no area are left out.
using Corner = std::array<std::uint32_t, 4>;
struct GameRun {
    std::optional<std::size_t>         material;
    std::vector<std::array<Corner, 3>> triangles;
};

std::vector<GameRun> GameRuns(std::span<const std::uint8_t> mdt) {
    const bool                 colours = static_cast<std::int32_t>(Word(mdt, 32)) > 0;
    const std::size_t          face = Word(mdt, 40);
    std::size_t                at = face + Word(mdt, face + 4);
    std::vector<GameRun>       runs;
    std::optional<std::size_t> material;
    for (std::size_t strip = 0; strip < Word(mdt, face + 8); strip++) {
        const std::uint32_t kind = Word(mdt, at);
        const std::uint32_t count = Word(mdt, at + 4);
        if (const std::uint32_t named = Word(mdt, at + 8); named != 0xFFFFFFFFu) {
            material = named;
        }
        at += 12;
        // A count past the record's own bytes isn't a strip's.
        const std::size_t stride = colours ? 16 : 12;
        if (at > mdt.size() || count > (mdt.size() - at) / stride) {
            ADD_FAILURE() << "a strip runs past its MDT";
            return {};
        }
        std::vector<Corner> corners;
        for (std::uint32_t i = 0; i < count; i++) {
            corners.push_back({Word(mdt, at), Word(mdt, at + 4), Word(mdt, at + 8), colours ? Word(mdt, at + 12) : 0xFFFFu});
            at += colours ? 16 : 12;
        }
        if (runs.empty() || runs.back().material != material) {
            runs.push_back({.material = material, .triangles = {}});
        }
        const auto add = [&](const Corner &a, const Corner &b, const Corner &c) {
            if (a != b && b != c && a != c) {
                runs.back().triangles.push_back({a, b, c});
            }
        };
        if (kind == 4) {
            for (std::size_t k = 0; k + 2 < corners.size(); k++) {
                if ((k & 1) != 0) {
                    add(corners[k + 1], corners[k], corners[k + 2]);
                } else {
                    add(corners[k], corners[k + 1], corners[k + 2]);
                }
            }
        } else {
            for (std::size_t k = 0; k + 2 < corners.size(); k += 3) {
                add(corners[k], corners[k + 1], corners[k + 2]);
            }
        }
    }
    std::erase_if(runs, [](const GameRun &run) { return run.triangles.empty(); });
    return runs;
}

// A published model: its source's bytes, its bundle's glTF, and the sidecar with its own part of it.
struct Published {
    std::string               alias;
    std::vector<std::uint8_t> bytes;
    const GltfFile           *gltf = nullptr;
    const nlohmann::json     *sidecar = nullptr;
    const nlohmann::json     *model = nullptr;
};

class ModelData {
public:
    ModelData() = default;
    ModelData(const ModelData &) = delete;
    ModelData &operator=(const ModelData &) = delete;

    bool Open() {
        const char *data = std::getenv("DC_MODEL_DATA");
        if (data == nullptr) {
            return false;
        }
        root_ = data;
        environment_ = dc::test::SaveEnv("DC_DATA");
        dc::test::SetEnv("DC_DATA", data, 1);
        Configure();
        return true;
    }

    const std::filesystem::path &Root() const { return root_; }

    ~ModelData() {
        if (!root_.empty()) {
            dc::test::RestoreEnv(environment_);
            Configure();
        }
    }

    // Calls `visit` for each model the index names in this process's part, a bundle at a time: only one bundle's glTF and sidecar are
    // held at once, as every bundle's together come to gigabytes. Without `bundles`, neither is read, for a test that needs only the
    // models' own bytes.
    void ForEach(const std::function<void(const Published &)> &visit, bool bundles = true) {
        std::vector<std::uint8_t> bytes;
        ASSERT_TRUE(DataReadReadFile("models.json", bytes));
        std::map<std::string, std::vector<std::pair<std::string, std::optional<std::size_t>>>> by_bundle;
        {
            const nlohmann::json index = nlohmann::json::parse(bytes.begin(), bytes.end());
            for (const auto &[alias, entry] : index.items()) {
                const std::string bundle = entry.at("bundle").get<std::string>();
                if (entry.at("kind") == "model" && InPart(bundle)) {
                    by_bundle[bundle].emplace_back(alias, entry.contains("index") ? std::optional(entry.at("index").get<std::size_t>()) : std::nullopt);
                }
            }
        }
        for (const auto &[bundle, models] : by_bundle) {
            std::optional<GltfFile>   gltf = bundles ? ReadGltf(bundle) : GltfFile{};
            std::vector<std::uint8_t> side;
            ASSERT_TRUE(gltf.has_value()) << bundle;
            ASSERT_TRUE(!bundles || DataReadReadFile(OnDisk(bundle.substr(0, bundle.size() - 5) + ".game.json"), side)) << bundle;
            const nlohmann::json sidecar = bundles ? nlohmann::json::parse(side.begin(), side.end()) : nlohmann::json::object();
            side = {};
            for (const auto &[alias, index] : models) {
                Published model{.alias = alias, .bytes = Original(root_, alias), .gltf = &*gltf, .sidecar = &sidecar, .model = &sidecar};
                if (sidecar.value("kind", "") == "character") {
                    model.model = &sidecar.at("models").at(index.value_or(0));
                }
                visit(model);
            }
        }
    }

private:
    static void Configure() {
        PathsReset();
        PathsConfigure({.app_dir = "chronicle", .env_data = "DC_DATA", .env_save = "DC_SAVE"});
        DataReadReset();
    }

    std::filesystem::path root_;
    dc::test::EnvSnapshot environment_;
};

// The glTF node a frame's mesh hangs on: its own, or the helper a sheared frame keeps its basis in.
std::size_t MeshNode(const Published &model, std::size_t frame) {
    const nlohmann::json &frames = model.model->at("frames");
    return frames.at(frame).value("rotation_node", model.model->value("node_offset", std::size_t{0}) + frame);
}

} // namespace

// Every drawn mesh's primitives are the game's triangles, in its order, a primitive to each run of a material, each vertex made from the
// stream entries it says (_SOURCE): its position, normal, texture coordinate and colour. An unskinned mesh's are in its frame's space, a
// skinned mesh's carried into its model's by its holder's world and its own local matrix.
TEST(ModelGltf, EveryMeshDrawsTheGamesTriangles) {
    ModelData data;
    if (!data.Open()) {
        GTEST_SKIP() << "Set DC_MODEL_DATA to data that noktus-convert models has converted";
    }
    int   meshes = 0;
    int   failures = 0;
    float largest = 0.0f;
    data.ForEach([&](const Published &model) {
        const std::vector<SourceFrame> frames = SourceFrames(model.bytes);
        std::vector<Matrix>            locals;
        for (const SourceFrame &frame : frames) {
            locals.push_back(frame.local);
        }
        const std::vector<Matrix> world = Worlds(frames, locals);
        for (std::size_t f = 0; f < frames.size(); f++) {
            if (!frames[f].mdt) {
                continue;
            }
            const std::span<const std::uint8_t> mdt = std::span<const std::uint8_t>(model.bytes).subspan(*frames[f].mdt);
            if (noktus::convert::CollisionPolygons(mdt)) {
                continue;
            }
            const std::vector<GameRun> runs = GameRuns(mdt);
            const nlohmann::json      &node = model.gltf->doc.at("nodes").at(MeshNode(model, f));
            const std::string          where = model.alias + " frame " + std::to_string(f);
            if (!node.contains("mesh")) {
                if (!runs.empty() && failures++ < 10) {
                    ADD_FAILURE() << where << ": drawn by the game, but no mesh";
                }
                continue;
            }
            meshes++;
            const nlohmann::json &primitives = model.gltf->doc.at("meshes").at(node.at("mesh").get<std::size_t>()).at("primitives");
            if (primitives.size() != runs.size()) {
                if (failures++ < 10) {
                    ADD_FAILURE() << where << ": " << primitives.size() << " primitives for the game's " << runs.size() << " runs of a material";
                }
                continue;
            }
            const Matrix                to_model = node.contains("skin") ? world[f] : noktus::convert::Identity();
            const std::optional<Matrix> from_model = noktus::convert::Inverse(to_model);
            const bool                  no_uvs = static_cast<std::int32_t>(Word(mdt, 48)) <= 0;
            const bool                  colours = static_cast<std::int32_t>(Word(mdt, 32)) > 0;
            const nlohmann::json &mesh_extras = model.gltf->doc.at("meshes").at(node.at("mesh").get<std::size_t>()).at("extras");
            for (std::size_t p = 0; p < runs.size(); p++) {
                const nlohmann::json            &primitive = primitives[p];
                const nlohmann::json            &named = mesh_extras.at("game_materials").at(p);
                const std::optional<std::size_t> material = named.is_null() ? std::nullopt : std::optional(named.get<std::size_t>());
                const nlohmann::json              &attributes = primitive.at("attributes");
                const std::vector<float>           sources = Values(*model.gltf, attributes.at("_SOURCE").get<std::size_t>());
                const std::vector<float>           indices = Values(*model.gltf, primitive.at("indices").get<std::size_t>());
                const std::vector<float>           positions = Values(*model.gltf, attributes.at("POSITION").get<std::size_t>());
                const std::vector<float>           uvs = Values(*model.gltf, attributes.at("TEXCOORD_0").get<std::size_t>());
                const std::vector<float>           normals = Values(*model.gltf, attributes.at("NORMAL").get<std::size_t>());
                const std::vector<float>           tints =
                    colours ? Values(*model.gltf, attributes.at("COLOR_0").get<std::size_t>()) : std::vector<float>();
                std::vector<std::array<Corner, 3>> triangles;
                for (std::size_t t = 0; t + 2 < indices.size(); t += 3) {
                    std::array<Corner, 3> triangle{};
                    for (std::size_t k = 0; k < 3; k++) {
                        const auto vertex = static_cast<std::size_t>(indices[t + k]);
                        for (std::size_t s = 0; s < 4; s++) {
                            triangle[k][s] = static_cast<std::uint32_t>(sources.at(vertex * 4 + s));
                        }
                    }
                    triangles.push_back(triangle);
                }
                if (material != runs[p].material || triangles != runs[p].triangles) {
                    if (failures++ < 10) {
                        ADD_FAILURE() << where << " primitive " << p << ": " << triangles.size() << " triangles of material "
                                      << (material ? static_cast<int>(*material) : -1) << ", the game's " << runs[p].triangles.size() << " of "
                                      << (runs[p].material ? static_cast<int>(*runs[p].material) : -1);
                    }
                    continue;
                }
                // Each vertex where its stream entries put it.
                for (std::size_t v = 0; v < sources.size() / 4; v++) {
                    const auto                 position = static_cast<std::size_t>(sources[v * 4]);
                    const auto                 uv = static_cast<std::size_t>(sources[v * 4 + 2]);
                    const std::array<float, 4> stream = Lanes(mdt, Word(mdt, 16) + position * 16);
                    const std::array<float, 3> expected = Apply(to_model, {stream[0], stream[1], stream[2]});
                    for (std::size_t r = 0; r < 3; r++) {
                        largest = std::max(largest, std::fabs(positions[v * 3 + r] - expected[r]) / std::max(1.0f, std::fabs(expected[r])));
                    }
                    const std::array<float, 4> texel = Lanes(mdt, (no_uvs ? Word(mdt, 16) : Word(mdt, 48)) + uv * 16);
                    // Its normal turned by the inverse transpose and made unit, one of no length pointing up; its colour within 0 to 1.
                    const std::array<float, 4> facing = Lanes(mdt, Word(mdt, 24) + static_cast<std::size_t>(sources[v * 4 + 1]) * 16);
                    std::array<float, 3>       normal{};
                    float                      length = 0.0f;
                    for (std::size_t r = 0; r < 3; r++) {
                        for (std::size_t c = 0; c < 3; c++) {
                            normal[r] += (*from_model)[r * 4 + c] * facing[c];
                        }
                    }
                    for (const float x : normal) {
                        length += x * x;
                    }
                    length = std::sqrt(length);
                    bool turned = true;
                    for (std::size_t r = 0; r < 3; r++) {
                        const float expected_normal = length > 1e-20f ? normal[r] / length : (r == 1 ? 1.0f : 0.0f);
                        turned = turned && std::fabs(normals[v * 3 + r] - expected_normal) < 1e-4f;
                    }
                    bool tinted = true;
                    if (colours) {
                        const std::array<float, 4> colour = Lanes(mdt, Word(mdt, 32) + static_cast<std::size_t>(sources[v * 4 + 3]) * 16);
                        for (std::size_t c = 0; c < 4; c++) {
                            tinted = tinted && tints[v * 4 + c] == std::clamp(colour[c], 0.0f, 1.0f);
                        }
                    }
                    if (uvs[v * 2] != texel[0] || uvs[v * 2 + 1] != texel[1] || !turned || !tinted) {
                        if (failures++ < 10) {
                            ADD_FAILURE() << where << " vertex " << v << ": its " << (!turned ? "normal" : !tinted ? "colour" : "texture coordinate")
                                          << " isn't its stream's";
                        }
                        break;
                    }
                }
            }
        }
    });
    std::printf("%d drawn meshes, positions within %g of the game's\n", meshes, static_cast<double>(largest));
    EXPECT_GT(meshes, 0);
    EXPECT_EQ(failures, 0);
    EXPECT_LT(largest, 1e-5f);
}

namespace {

// A turn about an axis, as a matrix.
Matrix Turn(std::array<float, 3> axis, float angle) {
    const float length = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
    for (float &x : axis) {
        x /= length;
    }
    const float c = std::cos(angle);
    const float s = std::sin(angle);
    const float t = 1.0f - c;
    const auto [x, y, z] = axis;
    return {t * x * x + c,     t * x * y + s * z, t * x * z - s * y, 0, t * x * y - s * z, t * y * y + c, t * y * z + s * x, 0,
            t * x * z + s * y, t * y * z - s * x, t * z * z + c,     0, 0,                 0,             0,                 1};
}

// A node's local matrix at rest: its matrix, or its translation, rotation and scale.
Matrix NodeLocal(const nlohmann::json &node) {
    if (node.contains("matrix")) {
        return MatrixOf(node.at("matrix"));
    }
    const auto lane = [&](const char *key, std::size_t i, float otherwise) { return node.contains(key) ? node[key].at(i).get<float>() : otherwise; };
    const float x = lane("rotation", 0, 0.0f);
    const float y = lane("rotation", 1, 0.0f);
    const float z = lane("rotation", 2, 0.0f);
    const float w = lane("rotation", 3, 1.0f);
    const std::array<float, 3> scale = {lane("scale", 0, 1.0f), lane("scale", 1, 1.0f), lane("scale", 2, 1.0f)};
    Matrix m = {1 - 2 * (y * y + z * z), 2 * (x * y + z * w),     2 * (x * z - y * w),     0,
                2 * (x * y - z * w),     1 - 2 * (x * x + z * z), 2 * (y * z + x * w),     0,
                2 * (x * z + y * w),     2 * (y * z - x * w),     1 - 2 * (x * x + y * y), 0,
                lane("translation", 0, 0.0f), lane("translation", 1, 0.0f), lane("translation", 2, 0.0f), 1};
    for (std::size_t c = 0; c < 3; c++) {
        for (std::size_t r = 0; r < 3; r++) {
            m[c * 4 + r] *= scale[c];
        }
    }
    return m;
}

// Each node's parent, from the nodes' children.
std::map<std::size_t, std::size_t> NodeParents(const nlohmann::json &doc) {
    std::map<std::size_t, std::size_t> parents;
    const nlohmann::json              &nodes = doc.at("nodes");
    for (std::size_t n = 0; n < nodes.size(); n++) {
        for (const nlohmann::json &child : nodes[n].value("children", nlohmann::json::array())) {
            parents[child.get<std::size_t>()] = n;
        }
    }
    return parents;
}

// A node's world: its local matrix (as posed, if `posed` has it) under its parents'.
Matrix NodeWorld(const nlohmann::json &doc, const std::map<std::size_t, std::size_t> &parents, const std::map<std::size_t, Matrix> &posed,
                 std::size_t node) {
    const auto found = posed.find(node);
    const Matrix local = found != posed.end() ? found->second : NodeLocal(doc.at("nodes").at(node));
    const auto parent = parents.find(node);
    return parent == parents.end() ? local : noktus::convert::Multiply(NodeWorld(doc, parents, posed, parent->second), local);
}

} // namespace

// Every skinned mesh, posed, is drawn where MotionProc2 puts it (port/src/game/gameutil.cpp): each frame turned and moved at random, the game's
// skinning worked from the disc's frames and vertices with the published weights and bind pose, and glTF's as a viewer poses it, from its own
// nodes, joints, inverse binds and weights.
TEST(ModelGltf, EverySkinPosesAsTheGameDoes) {
    ModelData data;
    if (!data.Open()) {
        GTEST_SKIP() << "Set DC_MODEL_DATA to data that noktus-convert models has converted";
    }
    int   skins = 0;
    int   differing = 0;
    int   unmatched = 0;
    int   failures = 0;
    float largest = 0.0f;
    data.ForEach([&](const Published &model) {
        const std::vector<SourceFrame> frames = SourceFrames(model.bytes);
        const bool                     character = model.sidecar->value("kind", "") == "character";
        const nlohmann::json          &resources = character ? model.sidecar->at("resources") : *model.sidecar;
        const nlohmann::json           weights = resources.value("weights", nlohmann::json::array());
        const nlohmann::json           poses = resources.value("bind_poses", nlohmann::json::array());
        const std::size_t              offset = model.model->value("node_offset", std::size_t{0});
        const nlohmann::json          &frame_list = model.model->at("frames");
        // A joint is a frame's node, or the helper a sheared frame keeps its basis in.
        std::map<std::size_t, std::size_t> frame_of;
        for (std::size_t f = 0; f < frame_list.size(); f++) {
            frame_of[offset + f] = f;
            if (frame_list[f].contains("rotation_node")) {
                frame_of[frame_list[f].at("rotation_node").get<std::size_t>()] = f;
            }
        }
        const std::map<std::size_t, std::size_t> parents = NodeParents(model.gltf->doc);
        for (std::size_t f = 0; f < frames.size(); f++) {
            const nlohmann::json &node = model.gltf->doc.at("nodes").at(MeshNode(model, f));
            if (!frames[f].mdt || !node.contains("skin")) {
                continue;
            }
            skins++;
            // One the game poses otherwise than glTF can is drawn from the game's own pass, and marked so.
            const nlohmann::json &mesh = model.model->at("meshes").at(frame_list.at(f).at("mdt").get<std::size_t>());
            if (mesh.contains("skin_differs")) {
                differing++;
                continue;
            }
            const std::string                   where = model.alias + " frame " + std::to_string(f);
            const std::span<const std::uint8_t> mdt = std::span<const std::uint8_t>(model.bytes).subspan(*frames[f].mdt);
            const nlohmann::json               &skin = model.gltf->doc.at("skins").at(node.at("skin").get<std::size_t>());
            const std::vector<float>            bind_values = Values(*model.gltf, skin.at("inverseBindMatrices").get<std::size_t>());
            std::vector<std::size_t>            joint_frames;
            for (const nlohmann::json &joint : skin.at("joints")) {
                joint_frames.push_back(frame_of.at(joint.get<std::size_t>()));
            }
            const auto holder = static_cast<std::size_t>(frames[f].parent);
            if (joint_frames.empty() || joint_frames.back() != holder || bind_values.size() != joint_frames.size() * 16) {
                if (failures++ < 10) {
                    ADD_FAILURE() << where << ": the holder isn't the skin's last joint, or the inverse binds aren't one a joint";
                }
                continue;
            }
            const std::set<std::size_t> bones(joint_frames.begin(), joint_frames.end() - 1);

            // A pose: every frame but the mesh's own turned and moved at random, the same each run, on the disc's frames and on the glTF's
            // nodes alike. A sheared frame's node holds its move and its helper its basis, so the helper takes the turn.
            std::mt19937                          random(static_cast<std::uint32_t>(std::hash<std::string>{}(where)));
            std::uniform_real_distribution<float> spread(-1.0f, 1.0f);
            std::vector<Matrix>                   locals;
            std::map<std::size_t, Matrix>         node_locals;
            for (std::size_t g = 0; g < frames.size(); g++) {
                Matrix local = frames[g].local;
                if (g != f) {
                    const std::array<float, 3> axis = {spread(random), spread(random), spread(random) + 2.0f};
                    const Matrix               turn = Turn(axis, 0.6f * spread(random));
                    const std::array<float, 3> move = {0.1f * spread(random), 0.1f * spread(random), 0.1f * spread(random)};
                    local = noktus::convert::Multiply(local, turn);
                    const std::size_t frame_node = offset + g;
                    const std::size_t turned_node = frame_list.at(g).value("rotation_node", frame_node);
                    node_locals[turned_node] = noktus::convert::Multiply(NodeLocal(model.gltf->doc.at("nodes").at(turned_node)), turn);
                    if (!node_locals.contains(frame_node)) {
                        node_locals[frame_node] = NodeLocal(model.gltf->doc.at("nodes").at(frame_node));
                    }
                    for (std::size_t r = 0; r < 3; r++) {
                        local[12 + r] += move[r];
                        node_locals[frame_node][12 + r] += move[r];
                    }
                }
                locals.push_back(local);
            }
            const std::vector<Matrix> world = Worlds(frames, locals);

            // The weights and bind pose the game skins this mesh with: a character may hold more than one set with the same bones, so the
            // model's own first (as its configuration names them), then any whose bones are the skin's.
            const auto named = [](const nlohmann::json &entry) { return Stem(entry.value("source", entry.value("alias", std::string()))); };
            std::vector<const nlohmann::json *> candidates;
            for (const nlohmann::json &weight : weights) {
                candidates.push_back(&weight);
            }
            std::ranges::stable_partition(candidates, [&](const nlohmann::json *weight) { return named(*weight) == Stem(model.alias); });
            const nlohmann::json *channels = nullptr;
            const nlohmann::json *pose = nullptr;
            for (const nlohmann::json *candidate : candidates) {
                const nlohmann::json &weight = *candidate;
                std::set<std::size_t> weighted;
                for (const nlohmann::json &channel : weight.at("channels")) {
                    const std::int32_t target = channel.at("target").get<std::int32_t>();
                    if (channel.at("frame").get<std::size_t>() != f || target < 0 || static_cast<std::size_t>(target) == holder) {
                        continue;
                    }
                    if (std::ranges::any_of(channel.at("keys"), [](const nlohmann::json &key) { return key.at("value").at(0).get<float>() != 0.0f; })) {
                        weighted.insert(static_cast<std::size_t>(target));
                    }
                }
                const auto found = std::ranges::find_if(poses, [&](const nlohmann::json &p) { return named(p) == named(weight); });
                if (weighted == bones && found != poses.end()) {
                    channels = &weight.at("channels");
                    pose = &*found;
                    break;
                }
            }
            if (channels == nullptr) {
                if (unmatched++ < 10) {
                    std::printf("no weights and bind pose for %s\n", where.c_str());
                }
                continue;
            }

            // MotionProc2: the chain from the holder, as the identity, through the frames this mesh's channels list, each frame's bind and
            // this pose's bone; each vertex a key names moved from the mesh's local matrix and back by its rigid inverse.
            std::map<std::size_t, Matrix> binds;
            std::map<std::size_t, Matrix> chain;
            binds[holder] = chain[holder] = noktus::convert::Identity();
            std::map<std::uint32_t, std::vector<std::pair<std::size_t, float>>> keys;
            for (const nlohmann::json &channel : *channels) {
                const std::int32_t target = channel.at("target").get<std::int32_t>();
                if (channel.at("frame").get<std::size_t>() != f || target < 0) {
                    continue;
                }
                const auto t = static_cast<std::size_t>(target);
                if (t != holder) {
                    const std::int32_t above = frames[t].parent;
                    if (above < 0 || !binds.contains(static_cast<std::size_t>(above))) {
                        continue;
                    }
                    binds[t] = noktus::convert::Multiply(binds[static_cast<std::size_t>(above)], MatrixOf(pose->at("matrices").at(t)));
                    chain[t] = noktus::convert::Multiply(chain[static_cast<std::size_t>(above)], locals[t]);
                }
                for (const nlohmann::json &key : channel.at("keys")) {
                    keys[key.at("frame").get<std::uint32_t>()].emplace_back(t, 0.01f * key.at("value").at(0).get<float>());
                }
            }
            const Matrix      local = frames[f].local;
            const Matrix      back = noktus::convert::RigidInverse(local);
            const std::size_t vertex_count = Word(mdt, 12);

            // glTF's: each joint node's world from the glTF's own hierarchy, as a viewer poses it.
            std::vector<Matrix> steps;
            for (std::size_t j = 0; j < joint_frames.size(); j++) {
                Matrix bind{};
                std::copy_n(bind_values.begin() + static_cast<std::ptrdiff_t>(j * 16), 16, bind.begin());
                const std::size_t joint = skin.at("joints").at(j).get<std::size_t>();
                steps.push_back(noktus::convert::Multiply(NodeWorld(model.gltf->doc, parents, node_locals, joint), bind));
            }
            const nlohmann::json &primitives = model.gltf->doc.at("meshes").at(node.at("mesh").get<std::size_t>()).at("primitives");
            for (const nlohmann::json &primitive : primitives) {
                const nlohmann::json           &attributes = primitive.at("attributes");
                const std::vector<float>        sources = Values(*model.gltf, attributes.at("_SOURCE").get<std::size_t>());
                const std::vector<float>        positions = Values(*model.gltf, attributes.at("POSITION").get<std::size_t>());
                std::vector<std::vector<float>> joints;
                std::vector<std::vector<float>> joint_weights;
                for (std::size_t group = 0; attributes.contains("JOINTS_" + std::to_string(group)); group++) {
                    joints.push_back(Values(*model.gltf, attributes.at("JOINTS_" + std::to_string(group)).get<std::size_t>()));
                    joint_weights.push_back(Values(*model.gltf, attributes.at("WEIGHTS_" + std::to_string(group)).get<std::size_t>()));
                }
                for (std::size_t v = 0; v < sources.size() / 4; v++) {
                    const auto                 source = static_cast<std::uint32_t>(sources[v * 4]);
                    const std::array<float, 4> stream = Lanes(mdt, Word(mdt, 16) + source * 16);
                    const std::array<float, 3> rest = {stream[0], stream[1], stream[2]};
                    std::array<float, 3>       skinned = rest;
                    if (const auto found = keys.find(source); found != keys.end() && source < vertex_count) {
                        const std::array<float, 3> start = Apply(local, rest);
                        std::array<float, 3>       sum = start;
                        for (const auto &[t, weight] : found->second) {
                            if (!binds.contains(t)) {
                                continue;
                            }
                            const std::array<float, 3> moved = Apply(noktus::convert::Multiply(chain[t], noktus::convert::RigidInverse(binds[t])), start);
                            for (std::size_t r = 0; r < 3; r++) {
                                sum[r] += weight * (moved[r] - start[r]);
                            }
                        }
                        skinned = Apply(back, sum);
                    }
                    const std::array<float, 3> game = Apply(world[f], skinned);
                    const std::array<float, 3> u = {positions[v * 3], positions[v * 3 + 1], positions[v * 3 + 2]};
                    std::array<float, 3>       drawn{};
                    for (std::size_t group = 0; group < joints.size(); group++) {
                        for (std::size_t k = 0; k < 4; k++) {
                            const float weight = joint_weights[group][v * 4 + k];
                            if (weight == 0.0f) {
                                continue;
                            }
                            const std::array<float, 3> at = Apply(steps.at(static_cast<std::size_t>(joints[group][v * 4 + k])), u);
                            for (std::size_t r = 0; r < 3; r++) {
                                drawn[r] += weight * at[r];
                            }
                        }
                    }
                    float gap = 0.0f;
                    for (std::size_t r = 0; r < 3; r++) {
                        gap = std::max(gap, std::fabs(drawn[r] - game[r]) / std::max(1.0f, std::fabs(game[r])));
                    }
                    largest = std::max(largest, gap);
                    if (gap > 1e-3f) {
                        if (failures++ < 10) {
                            ADD_FAILURE() << where << " vertex " << v << " (the disc's " << source << ") is off by " << gap;
                        }
                        break;
                    }
                }
            }
        }
    });
    std::printf("%d skins (%d the game poses otherwise, marked), %d not matched to their weights and bind pose, posed within %g of the game\n", skins,
                differing, unmatched, static_cast<double>(largest));
    EXPECT_GT(skins, 0);
    EXPECT_EQ(failures, 0);
    EXPECT_EQ(unmatched, 0);
    EXPECT_LT(largest, 1e-4f);
}

// The game's reader (data/model_meshes.hpp) finds every drawn MDT on the disc by its bytes and reads its mesh as the game draws it: the
// game's triangles in its order, each run's material, and each vertex where its MDT entries put it in the MDT's own space, a skinned
// mesh's brought back from its model's, its colour as the MDT has it (a mesh whose colours glTF clamps isn't indexed).
TEST(ModelGltf, TheGameReadsEveryDrawnMesh) {
    ModelData data;
    if (!data.Open()) {
        GTEST_SKIP() << "Set DC_MODEL_DATA to data that noktus-convert models has converted";
    }
    data::model_meshes::Reset();
    int    meshes = 0;
    int    missing = 0;
    int    failures = 0;
    float  largest = 0.0f;
    double seconds = 0.0;
    data.ForEach([&](const Published &model) {
        const std::vector<SourceFrame> frames = SourceFrames(model.bytes);
        for (std::size_t f = 0; f < frames.size(); f++) {
            if (!frames[f].mdt) {
                continue;
            }
            const std::span<const std::uint8_t> mdt = std::span<const std::uint8_t>(model.bytes).subspan(*frames[f].mdt);
            // A collision mesh's triangles aren't strips.
            if (noktus::convert::CollisionPolygons(mdt)) {
                continue;
            }
            const std::vector<GameRun> runs = GameRuns(mdt);
            if (runs.empty()) {
                continue;
            }
            // One whose colours glTF clamps is drawn from its MDT, and isn't indexed.
            bool clamped = false;
            if (static_cast<std::int32_t>(Word(mdt, 32)) > 0) {
                for (const GameRun &run : runs) {
                    for (const std::array<Corner, 3> &triangle : run.triangles) {
                        for (const Corner &corner : triangle) {
                            for (const float lane : Lanes(mdt, Word(mdt, 32) + std::size_t{corner[3]} * 16)) {
                                clamped = clamped || lane < 0.0f || lane > 1.0f;
                            }
                        }
                    }
                }
            }
            if (clamped) {
                continue;
            }
            meshes++;
            const std::string where = model.alias + " frame " + std::to_string(f);
            const auto        started = std::chrono::steady_clock::now();
            const std::shared_ptr<const data::model_meshes::Mesh> mesh = data::model_meshes::Find(mdt.data());
            seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
            if (!mesh) {
                if (missing++ < 10) {
                    ADD_FAILURE() << where << ": not found";
                }
                continue;
            }
            bool same = mesh->runs.size() == runs.size();
            for (std::size_t r = 0; same && r < runs.size(); r++) {
                const data::model_meshes::Run &run = mesh->runs[r];
                std::vector<std::array<Corner, 3>> triangles;
                for (std::size_t t = 0; t + 2 < run.indices.size(); t += 3) {
                    std::array<Corner, 3> triangle{};
                    for (std::size_t k = 0; k < 3; k++) {
                        for (std::size_t c = 0; c < 4; c++) {
                            triangle[k][c] = mesh->sources[run.indices[t + k]][c];
                        }
                    }
                    triangles.push_back(triangle);
                }
                same = run.material == runs[r].material && triangles == runs[r].triangles;
            }
            if (!same) {
                if (failures++ < 10) {
                    ADD_FAILURE() << where << ": its runs aren't the game's";
                }
                continue;
            }
            const bool no_uvs = static_cast<std::int32_t>(Word(mdt, 48)) <= 0;
            for (std::size_t v = 0; v < mesh->positions.size(); v++) {
                const std::array<std::uint16_t, 4> &source = mesh->sources[v];
                const std::array<float, 4>          position = Lanes(mdt, Word(mdt, 16) + std::size_t{source[0]} * 16);
                const std::array<float, 4>          facing = Lanes(mdt, Word(mdt, 24) + std::size_t{source[1]} * 16);
                const std::array<float, 4>          texel = Lanes(mdt, (no_uvs ? Word(mdt, 16) : Word(mdt, 48)) + std::size_t{source[2]} * 16);
                const float                         length = std::sqrt(facing[0] * facing[0] + facing[1] * facing[1] + facing[2] * facing[2]);
                bool                                turned = true;
                for (std::size_t r = 0; r < 3; r++) {
                    largest = std::max(largest, std::fabs(mesh->positions[v][r] - position[r]) / std::max(1.0f, std::fabs(position[r])));
                    if (length > 1e-6f) {
                        turned = turned && std::fabs(mesh->normals[v][r] - facing[r] / length) < 1e-3f;
                    }
                }
                bool tinted = mesh->colours.empty() == (static_cast<std::int32_t>(Word(mdt, 32)) <= 0);
                if (tinted && !mesh->colours.empty()) {
                    const std::array<float, 4> colour = Lanes(mdt, Word(mdt, 32) + std::size_t{source[3]} * 16);
                    for (std::size_t c = 0; c < 4; c++) {
                        tinted = tinted && mesh->colours[v][c] == colour[c];
                    }
                }
                if (!turned || !tinted || mesh->uvs[v][0] != texel[0] || mesh->uvs[v][1] != texel[1]) {
                    if (failures++ < 10) {
                        ADD_FAILURE() << where << " vertex " << v << ": its " << (!turned ? "normal" : !tinted ? "colour" : "texture coordinate")
                                      << " isn't the MDT's";
                    }
                    break;
                }
            }
        }
    }, false);
    std::printf("%d drawn meshes read in %.2f s, %d not found, positions within %g of the MDT's\n", meshes, seconds, missing,
                static_cast<double>(largest));
    data::model_meshes::Reset();
    EXPECT_GT(meshes, 0);
    EXPECT_EQ(missing, 0);
    EXPECT_EQ(failures, 0);
    EXPECT_LT(largest, 1e-4f);
}


// Phase 5's first step: the game knows each model it loads from its bytes (models.json's model_key), and from that the path export-model
// writes it at, where a pack's model for it lies. Models whose bytes are another's exactly are that one.
TEST(ModelGltf, EveryModelIsKnownByItsBytes) {
    ModelData data;
    if (!data.Open()) {
        GTEST_SKIP() << "Set DC_MODEL_DATA to data that noktus-convert models has converted";
    }
    std::vector<std::uint8_t> bytes;
    ASSERT_TRUE(DataReadReadFile("models.json", bytes));
    const nlohmann::json index = nlohmann::json::parse(bytes.begin(), bytes.end());
    std::size_t          known = 0;
    std::size_t          same_bytes = 0;
    std::size_t          failures = 0;
    for (const auto &[alias, entry] : index.items()) {
        if (entry.value("kind", "") != "model" || !entry.contains("model_key")) {
            continue;
        }
        const std::vector<std::uint8_t> mds = Original(data.Root(), alias);
        const auto identity = dc::data::pack_models::Identify(mds.data(), mds.size(), true);
        if (!identity) {
            failures++;
            ADD_FAILURE() << alias << " isn't known by its bytes";
            continue;
        }
        if (identity->bundle != entry["bundle"].get<std::string>() || identity->scene != entry.value("index", std::size_t{0})) {
            same_bytes++; // the index keeps the first of models with the same bytes
            continue;
        }
        known++;
    }
    std::println("{} models known by their bytes, {} the same bytes as another", known, same_bytes);
    EXPECT_EQ(failures, 0u);
    EXPECT_GT(known, 1000u);
    const std::vector<std::uint8_t> toan = Original(data.Root(), "chara/c01d.chr/c01d.mds");
    const auto                      identity = dc::data::pack_models::Identify(toan.data(), toan.size(), true);
    ASSERT_TRUE(identity.has_value());
    EXPECT_EQ(identity->path, "chara/c01d/c01d");
    EXPECT_EQ(identity->paths.front(), "chara/c01d/c01d");
    // And without its size, as the game has it in memory: as far as its frames and meshes say.
    EXPECT_EQ(dc::data::pack_models::Identify(toan.data(), 0, true)->path, "chara/c01d/c01d");
}

} // namespace dc::test
