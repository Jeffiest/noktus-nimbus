// nlohmann/json before the game headers, whose one-letter macros it cannot stand.
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <format>
#include <fstream>
#include <set>
#include <string>
#include <vector>

#include "enemies/floors.hpp"
#include "enemies/species.hpp"
#include "monstorunit.hpp"
#include "platform/datapacks.hpp"
#include "platform/native_config.hpp"
#include "tests/platform_fixture.hpp"

namespace dc::test {

using namespace dc::platform;

namespace {

namespace fs = std::filesystem;

std::vector<int> Retail(int dungeon, int floor, bool back) {
    const game::BT_ENEMY_FLOOR &lists = (back ? game::BtUraEnemyLayoutList : game::BtEnemyLayoutList)[dungeon][floor];
    std::vector<int>            out;
    for (const game::BT_ENEMY_LAYOUT &entry : lists.monster) {
        if (entry.monster_no == -1) {
            break;
        }
        out.push_back(entry.monster_no);
    }
    return out;
}

std::vector<int> Loaded(int dungeon, int floor, bool back) {
    const std::span<const int> species = enemies::FloorSpecies(dungeon, floor, back);
    return {species.begin(), species.end()};
}

nlohmann::json Patch(const nlohmann::json &rows) {
    return {
        {"schema_version", platform::native_config::kSchemaVersion},
        {"kind",           "enemy_floors_patch"},
        {"dungeons",       rows                }
    };
}

class EnemyFloors : public ::testing::Test {
protected:
    fs::path directory = fs::canonical(fs::temp_directory_path()) / std::format("dc_enemy_floors_{}", ProcessId());
    fs::path data = directory / "data";

    void SetUp() override {
        fs::remove_all(directory);
        fs::create_directories(data);
    }

    void TearDown() override {
        datapacks::Clear();
        enemies::LoadFloors();
        fs::remove_all(directory);
    }

    void Pack(const std::string &pack, const std::string &path, const nlohmann::json &document) const {
        const fs::path file = directory / "datapacks" / pack / "gameplay" / path;
        fs::create_directories(file.parent_path());
        std::ofstream(file) << document.dump();
    }

    void Order(const std::string &packs) const {
        fs::create_directories(directory / "datapacks");
        std::ofstream(directory / "datapacks/datapacks.json") << R"({"schema_version":1,"load_order":[)" + packs + "]}";
        datapacks::Load(data);
        enemies::LoadFloors();
    }
};

TEST(EnemySpecies, EveryEntryHasItsOwnIdAndTheIdNamesItBack) {
    std::set<std::string> seen;
    for (int entry = 0; std::cmp_less(entry, std::size(game::MonstorTable)); entry++) {
        const std::string id = enemies::SpeciesId(entry);
        EXPECT_TRUE(id.starts_with("vanilla:")) << entry;
        EXPECT_TRUE(seen.insert(id).second) << id << " twice";
        EXPECT_EQ(enemies::SpeciesEntry(id), entry) << id;
    }
    EXPECT_EQ(enemies::SpeciesId(52), "vanilla:cave_bat");
    EXPECT_EQ(enemies::SpeciesId(134), "vanilla:cave_bat_enhanced");
    EXPECT_EQ(enemies::SpeciesId(-1), "");
    EXPECT_EQ(enemies::SpeciesId(167), "");
    EXPECT_EQ(enemies::SpeciesEntry("cave_bat"), -1);
    EXPECT_EQ(enemies::SpeciesEntry("vanilla:nobody"), -1);
}

TEST_F(EnemyFloors, TheCompiledListsAreRetails) {
    Order("");
    for (int dungeon = 0; dungeon < 7; dungeon++) {
        ASSERT_GT(enemies::FloorCount(dungeon), 0);
        for (int floor = 0; floor < enemies::FloorCount(dungeon); floor++) {
            EXPECT_EQ(Loaded(dungeon, floor, false), Retail(dungeon, floor, false)) << dungeon << " floor " << floor;
            EXPECT_EQ(Loaded(dungeon, floor, true), Retail(dungeon, floor, true)) << dungeon << " back floor " << floor;
        }
    }
    EXPECT_EQ(Loaded(0, 14, false), std::vector<int>{78}) << "Dran on the cave's last floor";
    EXPECT_TRUE(Loaded(0, 7, false).empty()) << "a story floor lays out none";
    EXPECT_TRUE(Loaded(0, 99, false).empty());
    EXPECT_TRUE(Loaded(7, 0, false).empty());
}

TEST_F(EnemyFloors, TheExportLoadsBackAsCompiled) {
    ASSERT_TRUE(enemies::ExportFloors(directory / "datapacks/exported"));
    Order(R"("exported")");
    for (int dungeon = 0; dungeon < 7; dungeon++) {
        for (int floor = 0; floor < enemies::FloorCount(dungeon); floor++) {
            EXPECT_EQ(Loaded(dungeon, floor, false), Retail(dungeon, floor, false)) << dungeon << " floor " << floor;
            EXPECT_EQ(Loaded(dungeon, floor, true), Retail(dungeon, floor, true)) << dungeon << " back floor " << floor;
        }
    }
}

TEST_F(EnemyFloors, TheTrackedDocumentIsTheExport) {
    ASSERT_TRUE(enemies::ExportFloors(directory / "exported"));
    const fs::path tracked = fs::path(__FILE__).parent_path().parent_path().parent_path() / "gameplay/enemies/floors.json";
    EXPECT_EQ(nlohmann::json::parse(std::ifstream(tracked)), nlohmann::json::parse(std::ifstream(directory / "exported/gameplay/enemies/floors.json")));
}

TEST_F(EnemyFloors, APatchReplacesTheFloorsItNamesAndPacksCombine) {
    Pack("bats", "enemies/floors.patch.json",
         Patch({
             {{"dungeon", 0}, {"floors", {{"1", {"vanilla:cave_bat"}}, {"3", {"vanilla:werewolf", "vanilla:cave_bat"}}}}}
    }));
    Pack("back", "enemies/floors.patch.json",
         Patch({
             {{"dungeon", 0}, {"floors", {{"3", {"vanilla:dasher"}}}}, {"back_floors", {{"8", nlohmann::json::array()}}}}
    }));
    Order(R"("bats","back")");
    EXPECT_EQ(Loaded(0, 0, false), std::vector<int>{52});
    EXPECT_EQ(Loaded(0, 2, false), std::vector<int>{3}) << "the later pack's list wins";
    EXPECT_EQ(Loaded(0, 1, false), Retail(0, 1, false)) << "a floor no patch names is as it was";
    EXPECT_TRUE(Loaded(0, 7, true).empty());
    EXPECT_EQ(Loaded(1, 0, false), Retail(1, 0, false));
}

TEST_F(EnemyFloors, AnUnknownSpeciesIsLeftOutAndABadPatchIsRefusedWhole) {
    Pack("ghost", "enemies/floors.patch.json",
         Patch({
             {{"dungeon", 1}, {"floors", {{"2", {"vanilla:cave_bat", "nobody:ghost"}}}}}
    }));
    Pack("crowded", "enemies/floors.patch.json",
         Patch({
             {{"dungeon", 2}, {"floors", {{"1", {"vanilla:cave_bat"}}}}},
             {{"dungeon", 3},
              {"floors",
               {{"1", {"vanilla:cave_bat", "vanilla:dasher", "vanilla:statue", "vanilla:werewolf", "vanilla:flifli", "vanilla:hornet",
                       "vanilla:halloween", "vanilla:gunny", "vanilla:gyon", "vanilla:mummy"}}}}}
    }));
    Pack("deep", "enemies/floors.patch.json",
         Patch({
             {{"dungeon", 4}, {"floors", {{"16", {"vanilla:cave_bat"}}}}}
    }));
    Order(R"("ghost","crowded","deep")");
    EXPECT_EQ(Loaded(1, 1, false), std::vector<int>{52});
    EXPECT_EQ(Loaded(2, 0, false), Retail(2, 0, false)) << "ten species on a floor refuses the patch whole";
    EXPECT_EQ(Loaded(3, 0, false), Retail(3, 0, false));
    EXPECT_EQ(Loaded(4, 14, false), Retail(4, 14, false)) << "a floor past the dungeon's";
}

} // namespace

} // namespace dc::test
