#include <gtest/gtest.h>

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <print>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

#include "chararead.hpp"
#include "clothread.hpp"
#include "data/data_read.hpp"
#include "data/mesh_records.hpp"
#include "data/model_index.hpp"
#include "data/model_scenes.hpp"
#include "data/motion_records.hpp"
#include "data/pack_models.hpp"
#include "model_handles.hpp"
#include "data/profiles.hpp"
#include "data_fixture.hpp"
#include "dataread.hpp"
#include "game/model_data.hpp"
#include "textureanime.hpp"
#include "dcdata.hpp"
#include "platform/paths.hpp"
#include "platform_fixture.hpp"

namespace dc::test {

using namespace dc::data;
using namespace dc::game;
using namespace datafix;

namespace {

// Bytes the game loads into, 64-byte aligned as its buffers are.
struct Buffer {
    explicit Buffer(std::size_t size)
        : quads(std::make_unique<u_long128[]>(size / 16 + 2048 / 16 + 1)) {}
    u_int *Words() { return reinterpret_cast<u_int *>(quads.get()); }
    std::unique_ptr<u_long128[]> quads;
};

struct Mutable {
    std::string text;
    explicit Mutable(std::string_view source)
        : text(source) {}
    operator char *() { return text.data(); }
};

std::string Lower(std::string_view text) {
    std::string out(text);
    for (char &c : out) {
        c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    }
    return out;
}

} // namespace

// The game's loaded bytes named as the converter names them: a pack member nested three deep, a name repeated in its pack by its place, a
// model found inside a file by its offset (at a file's start, by its file's name too), and a configuration by its character's profile.
TEST(ModelIndex, NamesLoadedBytesAsTheConverterDoes) {
    fs::path dir = TempDir("model_index_names");
    Disc     disc = StandardDisc();
    WriteBytes(dir / "disc.iso", MakeIso("DATA.DAT;1", disc.dat, "DATA.HD2;1", disc.hd2));
    dcdata::Extract(dcdata::OpenArchive(dir / "disc.iso"), dir / "data", nullptr);

    const Bytes info = Pattern(37, 31);
    const Bytes model = Pattern(300, 32);
    const Bytes outer = MakePack({
        {"maindat.pac", MakePack({{"trap01.chr", MakePack({{"info.cfg", info}, {"trap01.mds", model}, {"twin.mot", Pattern(48, 34)},
                                                           {"twin.mot", Pattern(48, 35)}})}})}
    });
    WriteBytes(dir / "data/nested.pac", outer);
    Bytes scene = Pattern(64, 33);
    scene.insert(scene.end(), model.begin(), model.end());
    WriteBytes(dir / "data/scene.scn", scene);
    WriteBytes(dir / "data/leftover.mds_", model);
    const nlohmann::json index = {
        {"nested.pac/maindat.pac/trap01.chr/trap01.mds",
         {{"bundle", "dun/trap01.gltf"}, {"kind", "model"}, {"index", 0}, {"crc32", model_index::Crc32(model)}, {"size", model.size()}}},
        {"scene.scn#offset:64", {{"bundle", "scene.gltf"}, {"kind", "model"}}},
        {"nested.pac/maindat.pac/trap01.chr/twin.mot#entry:3", {{"bundle", "dun/trap01.gltf"}, {"kind", "animations"}, {"index", 1}}},
        {"leftover.mds_#offset:0", {{"bundle", "leftover.mds_.offset_0.gltf"}, {"kind", "model"}}},
    };
    const std::string text = index.dump();
    WriteBytes(dir / "data/models.json", Bytes(text.begin(), text.end()));
    const std::string character = nlohmann::json{{"kind", "character"}, {"profiles", {{"info", {{"commands", nlohmann::json::array()}}}}}}.dump();
    WriteBytes(dir / "data/dun/trap01.game.json", Bytes(character.begin(), character.end()));
    PathsSetDataRoot(dir / "data");
    PathsSetSaveRoot(dir / "save");
    DataReadReset();
    InitCDFile();

    Buffer buffer(outer.size());
    int    size = 0;
    ASSERT_EQ(LoadFile2(Mutable("nested.pac"), buffer.Words(), &size, 0), 1);
    u_int *middle = GetPackFile(buffer.Words(), Mutable("maindat.pac"), &size);
    ASSERT_NE(middle, nullptr);
    u_int *chr = GetPackFile(middle, Mutable("trap01.chr"), &size);
    ASSERT_NE(chr, nullptr);
    u_int *mds = GetPackFile(chr, Mutable("trap01.mds"), &size);
    ASSERT_NE(mds, nullptr);
    EXPECT_EQ(model_index::AliasOf(mds), "nested.pac/maindat.pac/trap01.chr/trap01.mds");
    const std::optional<model_index::Entry> entry = model_index::Find("NESTED.PAC/maindat.pac/trap01.chr/trap01.mds");
    ASSERT_TRUE(entry);
    EXPECT_EQ(entry->bundle, "dun/trap01.gltf");
    EXPECT_EQ(entry->kind, "model");
    EXPECT_EQ(entry->crc32, model_index::Crc32(std::span(reinterpret_cast<const std::uint8_t *>(mds), model.size())));

    char  *twin_name = nullptr;
    u_int *twin = GetPackFile(chr, 3, &twin_name, &size);
    ASSERT_NE(twin, nullptr);
    EXPECT_EQ(model_index::AliasOf(twin), "nested.pac/maindat.pac/trap01.chr/twin.mot#entry:3");
    EXPECT_EQ(model_index::Find(*model_index::AliasOf(twin))->kind, "animations");

    u_int *cfg = GetPackFile(chr, Mutable("info.cfg"), &size);
    ASSERT_NE(cfg, nullptr);
    const std::optional<model_index::Profile> profile = model_index::FindProfile(*model_index::AliasOf(cfg));
    ASSERT_TRUE(profile);
    EXPECT_EQ(profile->document, "dun/trap01.game.json");
    EXPECT_EQ(profile->name, "info");
    EXPECT_FALSE(model_index::FindProfile("nested.pac/maindat.pac/trap01.chr/other.cfg"));

    Buffer scene_buffer(scene.size());
    ASSERT_EQ(LoadFile2(Mutable("scene.scn"), scene_buffer.Words(), &size, 0), 1);
    const auto *embedded = reinterpret_cast<const std::uint8_t *>(scene_buffer.Words()) + 64;
    EXPECT_EQ(model_index::AliasOf(embedded), "scene.scn#offset:64");
    EXPECT_TRUE(model_index::Find("scene.scn#offset:64"));
    EXPECT_EQ(model_index::AliasOf(scene_buffer.Words()), "scene.scn");
    EXPECT_FALSE(model_index::Find("scene.scn"));

    Buffer leftover(model.size());
    ASSERT_EQ(LoadFile2(Mutable("leftover.mds_"), leftover.Words(), &size, 0), 1);
    const std::optional<model_index::Entry> whole = model_index::Find(*model_index::AliasOf(leftover.Words()));
    ASSERT_TRUE(whole);
    EXPECT_EQ(whole->alias, "leftover.mds_#offset:0");

    DataReadReset();
    fs::remove_all(dir);
}

// A scene's frames from its document (route C, C2): read whole where they're as a scene file could hold them, refused otherwise, so the
// game reads the file.
TEST(ModelScenes, ReadsWholeScenesAndRefusesWhatTheGameCant) {
    fs::path dir = TempDir("model_scenes_read");
    Disc     disc = StandardDisc();
    WriteBytes(dir / "disc.iso", MakeIso("DATA.DAT;1", disc.dat, "DATA.HD2;1", disc.hd2));
    dcdata::Extract(dcdata::OpenArchive(dir / "disc.iso"), dir / "data", nullptr);

    const nlohmann::json identity = nlohmann::json::array({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1});
    const nlohmann::json box = {{"min", {-1.0, -2.0, -0.0}}, {"max", {1.0, 2.0, 3.5}}};
    const auto frame = [&](std::string name, int parent, bool mesh) {
        nlohmann::json json = {{"name", std::move(name)}, {"parent", parent}, {"local_matrix", identity}, {"mdt", nullptr}};
        if (mesh) {
            json["mdt"] = 0;
            json["bounds"] = box;
        }
        return json;
    };
    std::map<std::string, nlohmann::json> scenes = {
        {"good",       nlohmann::json::array({frame("root", -1, false), frame("arm%41__m", 0, true)})},
        {"long_name",  nlohmann::json::array({frame(std::string(32, 'n'), -1, false)})},
        {"late_parent", nlohmann::json::array({frame("a", 1, false), frame("b", -1, false)})},
        {"no_box",     nlohmann::json::array({frame("a", -1, false)})},
        {"null_value", nlohmann::json::array({frame("a", -1, false)})},
        {"old",        nlohmann::json::array({{{"parent", -1}, {"local_matrix", identity}, {"mdt", nullptr}}})},
    };
    scenes["no_box"][0]["mdt"] = 0;
    scenes["null_value"][0]["local_matrix"][5] = nullptr;
    nlohmann::json index = nlohmann::json::object();
    for (const auto &[name, frames] : scenes) {
        index[name + ".mds"] = {{"bundle", name + ".gltf"}, {"kind", "model"}};
        const std::string document = nlohmann::json{{"kind", "model"}, {"source", name + ".mds"}, {"frames", frames}}.dump();
        WriteBytes(dir / "data" / (name + ".game.json"), Bytes(document.begin(), document.end()));
    }
    // Written as text: a character's document (its kind after its models, as a datapack may order them), and documents the reader gives up
    // on partway, each refused whole even where frames before the fault were read.
    const std::string matrix = identity.dump();
    const std::string one = R"({"source":"one.mds","frames":[{"parent":-1,"name":"one","local_matrix":)" + matrix + R"(}]})";
    const std::string two = R"({"frames":[{"mdt":0,"bounds":{"max":[1,1,1],"min":[0,0,0]},"parent":-1,"name":"two","local_matrix":)" + matrix +
                            R"(}],"source":"two.mds"})";
    const std::map<std::string, std::string> texts = {
        {"chara", R"({"models":[)" + one + "," + two + R"(],"resources":{"animations":[[1,2,3]]},"kind":"character"})"},
        {"cut", R"({"kind":"model","source":"cut.mds","frames":[{"name":"a","parent":-1,"local_matrix":)" + matrix + R"(,"mdt":null},{"name":"b","par)"},
        {"comma", R"({"kind":"character","models":[{"source":"comma.mds","frames":[{"name":"a","parent":-1,"local_matrix":)" + matrix +
                      R"(}]},{"source":"comma_two.mds","frames":[{"name":"b" "parent":-1,"local_matrix":)" + matrix + R"(}]}]})"},
        {"stray", R"({"kind":"model","source":"stray.mds","frames":[{"name":"a","parent":-1,"local_matrix":)" + matrix + R"(,"mdt":null}],]})"},
    };
    for (const auto &[name, document] : texts) {
        WriteBytes(dir / "data" / (name + ".game.json"), Bytes(document.begin(), document.end()));
    }
    index["one.mds"] = {{"bundle", "chara.gltf"}, {"kind", "model"}};
    index["two.mds"] = {{"bundle", "chara.gltf"}, {"kind", "model"}};
    index["cut.mds"] = {{"bundle", "cut.gltf"}, {"kind", "model"}};
    index["comma.mds"] = {{"bundle", "comma.gltf"}, {"kind", "model"}}; // read whole before the fault in the model after it
    index["comma_two.mds"] = {{"bundle", "comma.gltf"}, {"kind", "model"}};
    index["stray.mds"] = {{"bundle", "stray.gltf"}, {"kind", "model"}};
    const std::string text = index.dump();
    WriteBytes(dir / "data/models.json", Bytes(text.begin(), text.end()));
    PathsSetDataRoot(dir / "data");
    PathsSetSaveRoot(dir / "save");
    DataReadReset();
    InitCDFile();
    model_scenes::Reset();

    const auto good = model_scenes::FindByName("good.mds");
    ASSERT_TRUE(good);
    ASSERT_EQ(good->frames.size(), 2u);
    EXPECT_EQ(good->frames[1].name, "armA__m");
    EXPECT_EQ(good->frames[1].parent, 0);
    EXPECT_FALSE(good->frames[0].bounds);
    ASSERT_TRUE(good->frames[1].bounds);
    EXPECT_TRUE(std::signbit((*good->frames[1].bounds)[0][2])); // -0 kept
    EXPECT_EQ((*good->frames[1].bounds)[1][2], 3.5f);
    EXPECT_EQ(good->frames[1].matrix[15], 1.0f);
    const auto first = model_scenes::FindByName("one.mds");
    const auto second = model_scenes::FindByName("two.mds");
    ASSERT_TRUE(first && second);
    EXPECT_EQ(first->frames[0].name, "one");
    EXPECT_FALSE(first->frames[0].bounds);
    ASSERT_TRUE(second->frames[0].bounds); // its box before its mesh
    EXPECT_EQ((*second->frames[0].bounds)[1][0], 1.0f);
    EXPECT_EQ(second->alias, "two.mds");
    for (const char *refused : {"long_name.mds", "late_parent.mds", "no_box.mds", "null_value.mds", "old.mds", "absent.mds", "cut.mds", "comma.mds", "comma_two.mds", "stray.mds"}) {
        EXPECT_FALSE(model_scenes::FindByName(refused)) << refused;
    }

    model_scenes::Reset();
    DataReadReset();
    fs::remove_all(dir);
}

// Route C, C3 and C4: a mesh's records read from its bundle's buffer, whole, or refused where the game couldn't index them unchecked.
TEST(MeshRecords, ReadsWholeRecordsAndRefusesWhatTheGameCant) {
    fs::path dir = TempDir("mesh_records_read");
    Disc     disc = StandardDisc();
    WriteBytes(dir / "disc.iso", MakeIso("DATA.DAT;1", disc.dat, "DATA.HD2;1", disc.hd2));
    dcdata::Extract(dcdata::OpenArchive(dir / "disc.iso"), dir / "data", nullptr);

    // The buffer: each part a view of its own, as the converter writes them.
    Bytes          bin;
    nlohmann::json views = nlohmann::json::array();
    const auto     view = [&](const std::vector<std::uint32_t> &words, int buffer = 0) {
        views.push_back({{"buffer", buffer}, {"byteOffset", bin.size()}, {"byteLength", words.size() * 4}});
        for (const std::uint32_t word : words) {
            for (int b = 0; b < 4; b++) {
                bin.push_back(static_cast<unsigned char>(word >> (8 * b)));
            }
        }
        return views.size() - 1;
    };
    const auto floats = [](std::initializer_list<float> values) {
        std::vector<std::uint32_t> words;
        for (const float value : values) {
            words.push_back(std::bit_cast<std::uint32_t>(value));
        }
        return words;
    };
    const std::size_t positions = view(floats({0, 0, 0, 1, 1, 0, 0, 1, 0, 1, 0, 1}));
    const std::size_t normals = view(floats({0, 1, 0, 0}));
    const std::size_t uvs = view(floats({0.5f, 0.5f, 0, 0}));
    const std::size_t materials = view(std::vector<std::uint32_t>(24, 0));
    const auto strip = [&](std::uint32_t material, std::uint32_t corner) {
        return view({4, 3, material, 0, 0, 0, 1, 0, 0, corner, 0, 0});
    };
    const auto drawn = [&](std::size_t strips, nlohmann::json change = nlohmann::json::object()) {
        nlohmann::json records = {{"counts", {3, 1, 0, 1, 1}}, {"positions", positions}, {"normals", normals}, {"uvs", uvs},
                                  {"colours", nullptr}, {"materials", materials}, {"strips", strips}, {"strip_count", 1}, {"key", "k-1"}};
        records.update(change);
        return nlohmann::json{{"records", records}};
    };
    const std::size_t odd = view({1, 2, 3}); // not whole positions
    const std::size_t elsewhere = view(floats({0, 0, 0, 1}), 1);
    nlohmann::json    meshes = nlohmann::json::array({
        drawn(strip(0, 2)),                                     // 0: whole
        drawn(strip(~0u, 2)),                                   // 1: no material, the one before's
        drawn(strip(1, 2)),                                     // 2: a material past the count
        drawn(strip(0, 3)),                                     // 3: a corner past the positions
        drawn(strip(0, 2), {{"positions", 99}}),                // 4: no such view
        drawn(strip(0, 2), {{"positions", odd}}),               // 5: not whole entries
        drawn(strip(0, 2), {{"positions", elsewhere}}),         // 6: in another buffer
        drawn(strip(0, 2), {{"strip_count", 2}}),               // 7: fewer strips than said
        {{"records", {{"vertex_count", 3}, {"polygon_count", 1}, {"positions", positions}, {"polygons", view({0, 1, 2, ~0u, 0})},
                      {"info", nullptr}}}},                       // 8: a collision mesh
        {{"records", {{"vertex_count", 3}, {"polygon_count", 1}, {"positions", positions}, {"polygons", view({0, 1, 2, 0, 0})},
                      {"info", nullptr}}}},                       // 9: no attribute table, a triangle's -1 or none: whole
        {{"records", {{"vertex_count", 3}, {"polygon_count", 1}, {"positions", positions}, {"polygons", view({0, 1, 2, 4, 0})},
                      {"info", view({1, 2, 3, 4})}}}},            // 10: an attribute record past the table
    });
    const nlohmann::json gltf = {{"asset", {{"version", "2.0"}}}, {"buffers", {{{"uri", "m%2Ebin"}, {"byteLength", bin.size()}}}}, {"bufferViews", views}};
    const nlohmann::json identity = nlohmann::json::array({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1});
    const nlohmann::json document = {{"kind", "model"},
                                     {"source", "m.mds"},
                                     {"frames", {{{"name", "root"}, {"parent", -1}, {"local_matrix", identity}, {"mdt", nullptr}}}},
                                     {"meshes", meshes}};
    const nlohmann::json index = {{"m.mds", {{"bundle", "m.gltf"}, {"kind", "model"}}}};
    for (const auto &[name, text] : {std::pair{"m.gltf", gltf.dump()}, std::pair{"m.game.json", document.dump()}, std::pair{"models.json", index.dump()}}) {
        WriteBytes(dir / "data" / name, Bytes(text.begin(), text.end()));
    }
    WriteBytes(dir / "data/m.bin", bin);
    PathsSetDataRoot(dir / "data");
    PathsSetSaveRoot(dir / "save");
    DataReadReset();
    InitCDFile();
    model_scenes::Reset();
    mesh_records::Reset();

    const auto scene = model_scenes::FindByName("m.mds");
    ASSERT_TRUE(scene);
    ASSERT_EQ(scene->meshes.size(), meshes.size());
    const auto whole = mesh_records::Read(*scene, 0);
    ASSERT_TRUE(whole);
    EXPECT_EQ(whole->positions.size(), 3u);
    EXPECT_EQ(std::bit_cast<float>(whole->positions[1][0]), 1.0f);
    EXPECT_EQ(whole->strips.size(), 12u);
    EXPECT_EQ(whole->key, "k-1");
    EXPECT_FALSE(whole->has_colours);
    EXPECT_TRUE(mesh_records::Read(*scene, 1));
    EXPECT_TRUE(mesh_records::Read(*scene, 10)); // an attribute record past the table reads as none, as from the MDT
    for (const std::uint32_t refused : {2u, 3u, 4u, 5u, 6u, 7u}) {
        EXPECT_FALSE(mesh_records::Read(*scene, refused)) << "mesh " << refused;
    }
    const auto collision = mesh_records::Read(*scene, 8);
    ASSERT_TRUE(collision);
    EXPECT_TRUE(collision->collision);
    EXPECT_EQ(collision->polygons.size(), 1u);
    EXPECT_FALSE(collision->has_info);
    EXPECT_TRUE(mesh_records::Read(*scene, 9)); // without a table the game reads no record, whatever the index
    EXPECT_FALSE(mesh_records::Read(*scene, 11));

    model_scenes::Reset();
    mesh_records::Reset();
    DataReadReset();
    fs::remove_all(dir);
}

// Route C, C5: records against the file CreateAnimeDataEX would read, its chain ended where the file's `more` words say.
TEST(MotionRecords, DifferAsCreateAnimeDataEXReadsTheFile) {
    // Two channels: a 32-byte header each (frame, target, type, spare, key count, more, spare, spare), then 32-byte keys.
    std::vector<std::uint32_t> file = {3, 1, 0, 0, 1, 1, 0, 0, /* key */ 0, 0, 0, 0, 1, 2, 3, 4,
                                       4, 2, 12, 0, 0, 0, 0, 0};
    motion_records::Records records;
    records.channels = {{3, 1, 0, 1}, {4, 2, 12, 0}};
    records.keys = {{0, 0, 0, 0, 1, 2, 3, 4}};
    EXPECT_EQ(motion_records::Differ(records, file.data(), file.size() * 4), "");
    records.keys[0][7] = 5;
    EXPECT_EQ(motion_records::Differ(records, file.data(), file.size() * 4), "channel 0's keys");
    records.keys[0][7] = 4;
    file[5] = 0; // the file's chain ends after its first channel
    EXPECT_EQ(motion_records::Differ(records, file.data(), file.size() * 4), "the file's channels end otherwise than at 1");
    file[5] = 1;
    EXPECT_EQ(motion_records::Differ(records, file.data(), 32), "channel 0's keys");

    motion_records::Records bind;
    bind.bind = true;
    bind.matrices.assign(16, 0);
    std::vector<std::uint32_t> matrix(16, 0);
    EXPECT_EQ(motion_records::Differ(bind, matrix.data(), 64), "");
    EXPECT_EQ(motion_records::Differ(bind, matrix.data(), 32), "bind matrices");
}

// Route C, C4: a collision mesh keeps every triangle but one naming a position it doesn't hold.
TEST(CollisionData, LeavesOutOnlyTrianglesPastThePositions) {
    alignas(16) std::array<u_int, 48> data{};
    auto *header = reinterpret_cast<MDT_HEADER *>(data.data());
    header->size = sizeof(data);
    header->vertex_num = 3;
    header->vertex_ofs = 64;
    header->mesh_ofs = 112;
    MDT_CPOLY_SET &set = reinterpret_cast<MDT_COLLISION *>(data.data() + 28)->set;
    set.num = 2;
    set.poly[0] = {{0, 1, 2}, -1, 0};
    set.poly[1] = {{0, 1, 7}, -1, 0};
    const std::optional<CollisionSource> source = CollisionSourceOfMDT(data.data());
    ASSERT_TRUE(source);
    std::vector<std::uint8_t> bytes(CollisionDataBytes(*source) + 16);
    auto *placed = PlaceCollisionData(reinterpret_cast<void *>((reinterpret_cast<std::uintptr_t>(bytes.data()) + 15) & ~std::uintptr_t{15}), *source);
    ASSERT_EQ(placed->poly_num, 1);
    EXPECT_EQ(placed->polys[0].vertex[2], 2);
}

// Where a mesh's records differ from its MDT, as the game's host data built from each: or nothing.
std::string RecordsDiffer(const data::mesh_records::Records &records, const std::uint8_t *mdt) {
    if (records.collision) {
        const std::optional<CollisionSource> from_mdt = CollisionSourceOfMDT(reinterpret_cast<const u_int *>(mdt));
        if (!from_mdt) {
            return "the MDT's triangles run past it";
        }
        const CollisionSource     from_records = CollisionSourceOfRecords(records);
        std::vector<std::uint8_t> a(CollisionDataBytes(*from_mdt) + 16);
        std::vector<std::uint8_t> b(CollisionDataBytes(from_records) + 16);
        const auto aligned = [](std::vector<std::uint8_t> &bytes) {
            return reinterpret_cast<void *>((reinterpret_cast<std::uintptr_t>(bytes.data()) + 15) & ~std::uintptr_t{15});
        };
        return CollisionDataDiffers(*PlaceCollisionData(aligned(a), *from_mdt), *PlaceCollisionData(aligned(b), from_records));
    }
    const std::optional<ModelSource> from_mdt = ModelSourceOfMDT(reinterpret_cast<const u_int *>(mdt));
    if (!from_mdt) {
        return "the MDT's strips run past it";
    }
    const ModelSource          from_records = ModelSourceOfRecords(records);
    std::vector<std::uint8_t> a(ModelDataBytes(*from_mdt) + 16);
    std::vector<std::uint8_t> b(ModelDataBytes(from_records) + 16);
    const auto aligned = [](std::vector<std::uint8_t> &bytes) {
        return reinterpret_cast<void *>((reinterpret_cast<std::uintptr_t>(bytes.data()) + 15) & ~std::uintptr_t{15});
    };
    return ModelDataDiffers(*PlaceModelData(aligned(a), *from_mdt), *PlaceModelData(aligned(b), from_records));
}

// Every source models.json indexes, loaded as the game loads it (its file, then each pack member in turn, an offset into the last), is
// named by the data layer as the index has it and holds the bytes the converter read; every configuration in a character's pack is one
// of its document's profiles; and where the documents hold scenes' frames (route C, C2), every one is its file's, bit for bit.
TEST(ModelIndex, EverySourceIsNamedAsTheGameLoadsIt) {
    const char *root = std::getenv("DC_MODEL_DATA");
    if (root == nullptr) {
        GTEST_SKIP() << "Set DC_MODEL_DATA to data that noktus-convert models has converted";
    }
    // It compares the documents with the disc's own model files, which a finished setup has replaced with handles (C8.2).
    if (std::filesystem::exists(std::filesystem::path(root) / noktus::convert::kModelHandlesName)) {
        GTEST_SKIP() << "DC_MODEL_DATA's model files are handles: give it data converted by noktus-convert models alone";
    }
    const dc::test::EnvSnapshot environment = dc::test::SaveEnv("DC_DATA");
    dc::test::SetEnv("DC_DATA", root, 1);
    PathsReset();
    PathsConfigure({.app_dir = "chronicle", .env_data = "DC_DATA", .env_save = "DC_SAVE"});
    DataReadReset();
    InitCDFile();

    std::vector<std::uint8_t> bytes;
    ASSERT_TRUE(DataReadReadFile("models.json", bytes));
    const nlohmann::json index = nlohmann::json::parse(bytes.begin(), bytes.end());
    bytes = {};

    // Each source's file: the longest leading part of its name that's a file of the data.
    std::map<std::string, std::vector<std::string>> by_file;
    std::size_t                                     no_file = 0;
    for (const auto &[alias, entry] : index.items()) {
        std::string file;
        for (std::size_t slash = 0; slash != std::string::npos;) {
            slash = alias.find('/', slash + 1);
            std::string candidate = alias.substr(0, slash);
            candidate = candidate.substr(0, candidate.find('#'));
            std::vector<std::uint8_t> probe;
            if (by_file.contains(candidate) || DataReadReadFile(candidate, probe)) {
                file = candidate;
                break;
            }
        }
        if (file.empty()) {
            no_file++;
            ADD_FAILURE() << alias << ": no file of the data holds it";
            continue;
        }
        by_file[file].push_back(alias);
    }

    std::size_t named = 0;
    std::size_t wrong = 0;
    std::size_t profiles = 0;
    std::size_t profiles_missing = 0;
    std::size_t scenes = 0;
    std::size_t scenes_differing = 0;
    std::vector<std::string> scenes_refused;
    std::size_t              identities_same = 0;
    std::size_t              identities_differing = 0;
    std::size_t              meshes_recorded = 0;
    std::size_t              collision_recorded = 0;
    std::size_t              both_recorded = 0;
    std::size_t              motions_recorded = 0;
    std::size_t              profiles_read = 0;
    std::size_t              profiles_differing = 0;
    std::vector<std::string> profiles_unrendered;
    std::size_t              motions_differing = 0;
    std::vector<std::string> motions_without_records;
    std::int64_t             most_grown = 0;
    std::size_t              total_was = 0;
    std::size_t              total_now = 0;
    std::vector<std::string> meshes_without_records; // data converted with frames' names: none, where any scene is read
    for (const auto &[file, aliases] : by_file) {
        std::vector<std::uint8_t> whole;
        ASSERT_TRUE(DataReadReadFile(file, whole)) << file;
        Buffer loaded(whole.size());
        int    size = 0;
        ASSERT_EQ(LoadFile2(Mutable(file), loaded.Words(), &size, 0), 1) << file;
        std::set<u_int *> character_packs;
        for (const std::string &alias : aliases) {
            // The members after the file, each found in the one before by name, or by place where the name repeats.
            u_int      *at = loaded.Words();
            std::string rest = alias.substr(file.size());
            std::size_t offset = 0;
            bool        found = true;
            while (!rest.empty() && found) {
                if (rest.starts_with("#offset:")) {
                    offset = std::stoull(rest.substr(8));
                    break;
                }
                rest.erase(0, 1); // the "/"
                const std::size_t next = rest.find('/');
                std::string       part = rest.substr(0, next);
                rest = next == std::string::npos ? std::string() : rest.substr(next);
                std::size_t mark = part.find("#offset:");
                if (mark != std::string::npos) {
                    rest = part.substr(mark) + rest;
                    part.resize(mark);
                }
                if (const std::size_t entry = part.find("#entry:"); entry != std::string::npos) {
                    char *name = nullptr;
                    at = GetPackFile(at, std::stoi(part.substr(entry + 7)), &name, &size);
                } else {
                    at = GetPackFile(at, Mutable(part), &size);
                }
                found = at != nullptr;
            }
            if (!found) {
                wrong++;
                ADD_FAILURE() << alias << ": the game's lookups don't reach it";
                continue;
            }
            const auto                      *start = reinterpret_cast<const std::uint8_t *>(at) + offset;
            const std::optional<std::string> name = model_index::AliasOf(start);
            const nlohmann::json            &entry = index.at(alias);
            const std::optional<model_index::Entry> indexed = name ? model_index::Find(*name) : std::nullopt;
            bool                                    same = indexed && Lower(indexed->alias) == Lower(alias);
            if (same && entry.contains("crc32") && entry.contains("size")) {
                same = model_index::Crc32(std::span(start, entry["size"].get<std::size_t>())) == entry["crc32"].get<std::uint32_t>();
            }
            if (!same) {
                wrong++;
                ADD_FAILURE() << alias << ": named " << name.value_or("?") << (!indexed ? "" : Lower(indexed->alias) == Lower(alias) ? ", other bytes" : ", found as " + indexed->alias);
                continue;
            }
            named++;
            // Route C, C6: a configuration's profile, rendered, reads as its text through ReadInfo's parser.
            if (const std::string kind = entry.value("kind", ""); kind == "cloths" || (kind == "profile" && alias.ends_with(".clo"))) {
                const std::optional<std::string> rendered = profiles::Render(start);
                if (!rendered) {
                    profiles_unrendered.push_back(alias);
                } else if (const std::string differs = ClothDiffers(reinterpret_cast<const char *>(start), entry.value("size", 0), *rendered);
                           !differs.empty()) {
                    profiles_differing++;
                    ADD_FAILURE() << alias << ": its cloth profile reads otherwise than its text: " << differs;
                } else {
                    profiles_read++;
                }
            }
            if (entry.value("kind", "") == "profile" && !alias.ends_with(".clo")) {
                const std::optional<std::string> rendered = profiles::Render(start);
                if (!rendered) {
                    profiles_unrendered.push_back(alias);
                } else if (std::string differs = ConfigurationDiffers(reinterpret_cast<const char *>(start), entry.value("size", 0), *rendered);
                           !differs.empty() || !(differs = TexAnimeDiffers(reinterpret_cast<const char *>(start), entry.value("size", 0), *rendered)).empty()) {
                    profiles_differing++;
                    ADD_FAILURE() << alias << ": its profile reads otherwise than its text: " << differs;
                } else {
                    profiles_read++;
                }
            }
            // Route C, C5: a motion's, weights' or bind pose's records are the file's words, as CreateAnimeDataEX reads them.
            if (const std::string kind = entry.value("kind", "");
                kind == "animations" || kind == "motion_channels" || kind == "weights" || kind == "bind_poses") {
                const auto records = motion_records::Find(start);
                if (!records) {
                    motions_without_records.push_back(alias);
                } else if (const std::string differs = motion_records::Differ(*records, start, entry.value("size", std::size_t{0})); !differs.empty()) {
                    motions_differing++;
                    ADD_FAILURE() << alias << ": its records differ from the file: " << differs;
                } else {
                    motions_recorded++;
                }
            }
            // Route C, C2: a scene's frames as its document holds them, where the data's documents do, are the file's, bit for bit.
            if (entry.value("kind", "") == "model" && std::memcmp(start, "MDS", 4) == 0) {
                if (const auto scene = model_scenes::FindByName(alias)) {
                    std::uint32_t count = 0;
                    std::memcpy(&count, start + 8, 4);
                    std::string problem = scene->frames.size() == count ? "" : "frame count";
                    for (std::uint32_t f = 0; problem.empty() && f < count; f++) {
                        // MDS_OBJECT: two words, a 32-byte name, the mesh's offset, the parent, the matrix.
                        const std::uint8_t *record = start + 16 + f * 112;
                        const model_scenes::Frame &frame = scene->frames[f];
                        std::int32_t mesh = 0;
                        std::int32_t parent = 0;
                        std::memcpy(&mesh, record + 40, 4);
                        std::memcpy(&parent, record + 44, 4);
                        const std::string_view record_name(reinterpret_cast<const char *>(record + 8), strnlen(reinterpret_cast<const char *>(record + 8), 32));
                        if (record_name != frame.name || parent != frame.parent || std::memcmp(record + 48, frame.matrix.data(), 64) != 0 ||
                            (mesh != 0) != frame.bounds.has_value()) {
                            problem = std::format("frame {}", f);
                        } else if (frame.bounds) {
                            const std::uint8_t *mdt = start + mesh;
                            std::uint32_t       vertices = 0;
                            std::uint32_t       at_vertex = 0;
                            std::memcpy(&vertices, mdt + 12, 4);
                            std::memcpy(&at_vertex, mdt + 16, 4);
                            std::array<std::array<float, 3>, 2> box{};
                            std::memcpy(box[0].data(), mdt + at_vertex, 12);
                            box[1] = box[0];
                            for (std::uint32_t v = 0; v < vertices; v++) {
                                float vertex[3];
                                std::memcpy(vertex, mdt + at_vertex + v * 16, 12);
                                for (int axis = 0; axis < 3; axis++) {
                                    box[0][axis] = std::min(box[0][axis], vertex[axis]);
                                    box[1][axis] = std::max(box[1][axis], vertex[axis]);
                                }
                            }
                            if (std::memcmp(box.data(), frame.bounds->data(), sizeof(box)) != 0) {
                                problem = std::format("frame {}'s box", f);
                            }
                            // Route C, C3: the mesh's records are the MDT's words, bit for bit.
                            const auto records = frame.mesh ? mesh_records::Read(*scene, *frame.mesh) : nullptr;
                            if (!records) {
                                meshes_without_records.push_back(std::format("{} frame {}", alias, f));
                            } else if (const std::string differs = RecordsDiffer(*records, mdt); !differs.empty()) {
                                problem = std::format("frame {}'s records: {}", f, differs);
                            } else {
                                // A drawn mesh that reads as a collision set too carries its collision records beside, for a collision loader.
                                // Compared where the game reads the MDT as a collision set too; a section only seeming one is never a collision loader's.
                                if (frame.mesh && *frame.mesh < scene->collision_meshes.size() && scene->collision_meshes[*frame.mesh] &&
                                    CollisionSourceOfMDT(reinterpret_cast<const u_int *>(mdt))) {
                                    const auto collision = mesh_records::ReadCollision(*scene, *frame.mesh);
                                    const std::string differs = collision ? RecordsDiffer(*collision, mdt) : "unreadable";
                                    if (!differs.empty()) {
                                        problem = std::format("frame {}'s collision records: {}", f, differs);
                                    }
                                    both_recorded++;
                                }
                                meshes_recorded++;
                                collision_recorded += records->collision ? 1 : 0;
                                // What a kept model's host data takes of its arena, against the MDT's copy it replaced ((size >> 4) + 1 quads).
                                std::uint32_t size = 0;
                                std::memcpy(&size, mdt + 8, 4);
                                const std::size_t was = (std::size_t{size >> 4} + 1) * 16;
                                const std::size_t now = records->collision ? CollisionDataBytes(CollisionSourceOfRecords(*records))
                                                                           : ModelDataBytes(ModelSourceOfRecords(*records));
                                most_grown = std::max(most_grown, static_cast<std::int64_t>(now) - static_cast<std::int64_t>(was));
                                total_was += was;
                                total_now += now;
                            }
                        }
                    }
                    // Route C, C8: the pack model known by the scene's name is the one its bytes give.
                    const auto named_model = pack_models::IdentifyNamed(alias, true);
                    const auto bytes_model = pack_models::Identify(start, entry.value("size", std::size_t{0}), true);
                    if (named_model.has_value() != bytes_model.has_value() ||
                        (named_model && (named_model->path != bytes_model->path || named_model->paths != bytes_model->paths))) {
                        identities_differing++;
                        ADD_FAILURE() << alias << ": its pack model by name is " << (named_model ? named_model->path : "none") << ", by its bytes "
                                      << (bytes_model ? bytes_model->path : "none");
                    } else {
                        identities_same += named_model ? 1 : 0;
                    }
                    scenes++;
                    if (!problem.empty()) {
                        scenes_differing++;
                        ADD_FAILURE() << alias << ": its document's frames differ from the file's: " << problem;
                    }
                } else {
                    scenes_refused.push_back(alias);
                }
            }
            // A character's pack, whose configurations are profiles: the parent of a model the converter made a character of.
            if (entry.value("kind", "") == "model" && alias.substr(0, alias.rfind('/')).ends_with(".chr") && offset == 0) {
                const std::string parent = alias.substr(0, alias.rfind('/'));
                u_int            *pack = loaded.Words();
                if (parent != file) {
                    // The character pack is the member the model lies in: walk to it again.
                    std::string walk = parent.substr(file.size());
                    while (!walk.empty() && pack != nullptr) {
                        walk.erase(0, 1);
                        const std::size_t next = walk.find('/');
                        std::string       part = walk.substr(0, next);
                        walk = next == std::string::npos ? std::string() : walk.substr(next);
                        part = part.substr(0, part.find('#'));
                        pack = GetPackFile(pack, Mutable(part), &size);
                    }
                }
                if (pack == nullptr || !character_packs.insert(pack).second) {
                    continue;
                }
                for (int member = 0;; member++) {
                    char  *member_name = nullptr;
                    u_int *data = GetPackFile(pack, member, &member_name, &size);
                    if (data == nullptr) {
                        break;
                    }
                    if (!Lower(member_name).ends_with(".cfg")) {
                        continue;
                    }
                    const std::optional<std::string> cfg = model_index::AliasOf(data);
                    if (cfg && model_index::FindProfile(*cfg)) {
                        profiles++;
                    } else {
                        profiles_missing++;
                        ADD_FAILURE() << cfg.value_or(member_name) << ": no profile";
                    }
                }
            }
        }
    }
    std::println("{} scenes' frames read from their documents, {} differing from their files, {} refused", scenes, scenes_differing,
                 scenes_refused.size());
    std::println("{} meshes' records their MDTs' words ({} of them collision meshes), {} meshes without records{}{}", meshes_recorded,
                 collision_recorded, meshes_without_records.size(),
                 meshes_without_records.empty() ? "" : ", the first ", meshes_without_records.empty() ? "" : meshes_without_records.front());
    std::println("{} drawn meshes carry collision records beside", both_recorded);
    std::println("{} scenes' pack models known by name as by their bytes, {} otherwise", identities_same, identities_differing);
    std::println("host data {} bytes where the MDTs' copies took {}; one model's most grown by {} bytes", total_now, total_was, most_grown);
    std::println("{} configurations' profiles read as their text, {} otherwise, {} not rendered{}{}", profiles_read, profiles_differing,
                 profiles_unrendered.size(), profiles_unrendered.empty() ? "" : ", the first ", profiles_unrendered.empty() ? "" : profiles_unrendered.front());
    std::println("{} motions', weights' and bind poses' records their files' words, {} differing, {} without records{}{}", motions_recorded,
                 motions_differing, motions_without_records.size(), motions_without_records.empty() ? "" : ", the first ",
                 motions_without_records.empty() ? "" : motions_without_records.front());
    if (motions_recorded > 0) {
        EXPECT_TRUE(motions_without_records.empty());
    }
    if (meshes_recorded > 0) {
        EXPECT_TRUE(meshes_without_records.empty()) << meshes_without_records.size() << " meshes without records, the first " << meshes_without_records.front();
    }
    if (scenes > 0) {
        EXPECT_TRUE(scenes_refused.empty()) << scenes_refused.size() << " scenes refused, the first " << scenes_refused.front();
    }
    std::println("{} sources named as indexed in {} files, {} not; {} configurations their characters' profiles, {} not", named,
                 by_file.size(), wrong + no_file, profiles, profiles_missing);
    EXPECT_GT(named, 10000u);
    EXPECT_GT(profiles, 500u);

    dc::test::RestoreEnv(environment);
    PathsReset();
    PathsConfigure({.app_dir = "chronicle", .env_data = "DC_DATA", .env_save = "DC_SAVE"});
    DataReadReset();
}

} // namespace dc::test
