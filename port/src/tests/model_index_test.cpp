#include <gtest/gtest.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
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

#include "data/data_read.hpp"
#include "data/model_index.hpp"
#include "data_fixture.hpp"
#include "dataread.hpp"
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

// Every source models.json indexes, loaded as the game loads it (its file, then each pack member in turn, an offset into the last), is
// named by the data layer as the index has it and holds the bytes the converter read; and every configuration in a character's pack is
// one of its document's profiles.
TEST(ModelIndex, EverySourceIsNamedAsTheGameLoadsIt) {
    const char *root = std::getenv("DC_MODEL_DATA");
    if (root == nullptr) {
        GTEST_SKIP() << "Set DC_MODEL_DATA to data that noktus-convert models has converted";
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
