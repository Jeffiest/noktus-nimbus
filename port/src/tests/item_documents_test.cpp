// nlohmann/json before the game headers, whose one-letter macros it cannot stand.
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "battlemenu.hpp"
#include "btitem.hpp"
#include "btmisc.hpp"
#include "clsmes.hpp"
#include "data/data_read.hpp"
#include "data/pack_models.hpp"
#include "data_fixture.hpp"
#include "dngstatusdata.hpp"
#include "fishing.hpp"
#include "item/buildup.hpp"
#include "item/framework.hpp"
#include "item/host.hpp"
#include "itemdata.hpp"
#include "menu_inventory.hpp"
#include "mainselect.hpp"
#include "menu_draw.hpp"
#include "menu_dungeon.hpp"
#include "menu_misc.hpp"
#include "platform/datapacks.hpp"
#include "platform/paths.hpp"
#include "save/extension.hpp"
#include "save/save_slots.hpp"
#include "savedata.hpp"
#include "shop.hpp"
#include "stockitem.hpp"
#include "tests/platform_fixture.hpp"
#include "text/gametext.hpp"
#include "weapon_buildup.hpp"

namespace dc::test {

using namespace dc::game;
using namespace dc::platform;

namespace {

namespace fs = std::filesystem;

template <class T>
void Append(std::vector<unsigned char> &bytes, std::span<const T> table) {
    const auto *begin = reinterpret_cast<const unsigned char *>(table.data());
    bytes.insert(bytes.end(), begin, begin + table.size_bytes());
}

// Every table the documents fill, as bytes.
std::vector<unsigned char> Tables() {
    std::vector<unsigned char> bytes;
    Append<COM_ITEM_INFO>(bytes, ComItemInfo);
    Append<const char *>(bytes, ITEM_NAME_TBL_NEW);
    Append<ITEM_DATA>(bytes, ITEM_LIST);
    Append<ATTACH_DATA>(bytes, AttachList);
    Append<WEAPON_DATA>(bytes, WeaponList);
    Append<EsaInfo>(bytes, esa_info);
    Append<ITEM_MONEY_ENTRY>(bytes, PriceList);
    return bytes;
}

nlohmann::json &Row(nlohmann::json &document, const char *rows, int item) {
    for (auto &row : document[rows]) {
        if (row["item_no"] == item) {
            return row;
        }
    }
    throw std::runtime_error("no such row");
}

// The weapons a weapon builds up into, in the chart's order.
std::vector<int> Targets(int from) {
    std::vector<int> targets;
    for (const item::BuildUpLink &link : item::BuildUpLinks(from)) {
        targets.push_back(link.into);
    }
    return targets;
}

// A build-up patch document of these links.
nlohmann::json Links(const nlohmann::json &links) {
    return {{"schema_version", 2}, {"kind", "weapon_buildup_patch"}, {"links", links}};
}

// A custom weapon's document: Toan's, from the Dagger.
nlohmann::json FrostDagger(const std::string &id = "blades:frost_dagger") {
    return {
        {"schema_version", 2},
        {"kind", "weapon"},
        {"id", id},
        {"base", "vanilla:weapon_dagger"},
        {"stats", {{"attack", 14}, {"speed", 50}}},
        {"max", {{"attack", 70}}},
        {"holes", {1, 1, 1, 2}},
        {"elements", {{"ice", 20}}},
        {"families", {{"marine", 10}}},
        {"exp", {{"base", 30}, {"per_level", 2}}},
        {"text", {{"en_gb", {{"name", "Frost Dagger"}, {"description", "Cold to the touch."}}}}},
    };
}

// A custom attachment's document: an Ice Shard from the Ice attachment.
nlohmann::json IceShard(const std::string &id = "gems:ice_shard") {
    return {
        {"schema_version", 2},
        {"kind", "attachment"},
        {"id", id},
        {"base", "vanilla:attach_ice"},
        {"stats", {{"attack", 2}}},
        {"elements", {{"ice", 6}}},
        {"families", {{"marine", 4}}},
        {"roll", "speed"},
        {"abilities", {"durable"}},
        {"text", {{"en_gb", {{"name", "Ice Shard"}, {"description", "Cold."}}}}},
    };
}

// A data folder with a datapacks folder beside it, and the exported documents to start packs from.
class ItemDocuments : public ::testing::Test {
protected:
    fs::path                   directory = fs::canonical(fs::temp_directory_path()) / std::format("dc_items_{}", ProcessId());
    fs::path                   data = directory / "data";
    std::vector<unsigned char> compiled = Tables();

    void SetUp() override {
        fs::remove_all(directory);
        fs::create_directories(data);
        ASSERT_TRUE(item::Export(directory / "exported"));
    }

    void TearDown() override {
        datapacks::Clear();
        item::Load();
        item::Clear();
        fs::remove_all(directory);
    }

    // The exported document at a path under gameplay/items/, to change and put in a pack.
    nlohmann::json Document(const std::string &path) const {
        return nlohmann::json::parse(std::ifstream(directory / "exported/gameplay/items" / path));
    }

    void Pack(const std::string &pack, const std::string &path, const nlohmann::json &document) const {
        const fs::path file = directory / "datapacks" / pack / "gameplay/items" / path;
        fs::create_directories(file.parent_path());
        std::ofstream(file) << document.dump();
    }

    void Order(const std::string &packs) const {
        fs::create_directories(directory / "datapacks");
        std::ofstream(directory / "datapacks/datapacks.json") << R"({"schema_version":1,"load_order":[)" + packs + "]}";
        datapacks::Load(data);
        item::Load();
    }
};

TEST_F(ItemDocuments, TheExportHasEveryRowOfEveryTable) {
    EXPECT_EQ(Document("items.json")["items"].size(), 124u);
    EXPECT_EQ(Document("attachments.json")["attachments"].size(), 50u);
    EXPECT_EQ(Document("weapons.json")["weapons"].size(), 120u);
    EXPECT_EQ(Document("bait.json")["bait"].size(), esa_info.size());
    EXPECT_EQ(Document("item_common.json")["records"].size(), std::size(ComItemInfo));
    EXPECT_EQ(Document("prices.json")["prices"].size(), std::size(PriceList));
}

TEST_F(ItemDocuments, TheExportLoadsBackByteForByte) {
    fs::create_directories(directory / "datapacks");
    fs::rename(directory / "exported", directory / "datapacks/exported");
    Order(R"("exported")");
    EXPECT_EQ(Tables(), compiled);
}

TEST_F(ItemDocuments, APacksChangeReachesTheTableAndLeavesWithIt) {
    auto prices = Document("prices.json");
    Row(prices, "prices", ITEM_PRICKLY)["buy_price"] = 1234;
    auto bait = Document("bait.json");
    Row(bait, "bait", ITEM_PRICKLY)["radius"] = 37.5;
    auto common = Document("item_common.json");
    Row(common, "records", ITEM_PRICKLY)["model"] = "atfire";
    Pack("lures", "prices.json", prices);
    Pack("lures", "bait.json", bait);
    Pack("lures", "item_common.json", common);
    Order(R"("lures")");
    EXPECT_EQ(PriceList[ITEM_PRICKLY - ITEM_ATTACH_START].buy_price, 1234);
    EXPECT_STREQ(ITEM_NAME_TBL_NEW[ITEM_PRICKLY - ITEM_ATTACH_START], "atfire");
    const auto prickly = std::ranges::find(esa_info, static_cast<int>(ITEM_PRICKLY), &EsaInfo::item_no);
    ASSERT_NE(prickly, esa_info.end());
    EXPECT_EQ(prickly->radius, 37.5f);

    Order("");
    EXPECT_EQ(Tables(), compiled);
}

TEST_F(ItemDocuments, ADocumentRetailCannotReadIsRefusedWhole) {
    auto weapons = Document("weapons.json");
    Row(weapons, "weapons", ITEM_WEAPON_START)["owner"] = 3; // decides whose weapon list holds a copy
    Pack("owner", "weapons.json", weapons);
    auto common = Document("item_common.json");
    Row(common, "records", ITEM_PRICKLY)["index"] = 52;
    Pack("index", "item_common.json", common);
    auto prices = Document("prices.json");
    Row(prices, "prices", ITEM_PRICKLY)["sell_price"] = 1;
    Row(prices, "prices", ITEM_PRICKLY + 1)["buy_price"] = 40000; // past an s16
    Pack("range", "prices.json", prices);
    auto items = Document("items.json");
    items["items"].erase(items["items"].begin());
    Pack("missing", "items.json", items);
    auto attachments = Document("attachments.json");
    attachments["attachments"].push_back({
        {"item_no", ITEM_WEAPON_START}
    });
    Pack("extra", "attachments.json", attachments);
    auto bait = Document("bait.json");
    bait["schema_version"] = 3;
    Row(bait, "bait", ITEM_PRICKLY)["radius"] = 1.0;
    Pack("newer", "bait.json", bait);
    auto model = Document("item_common.json");
    Row(model, "records", ITEM_PRICKLY)["model"] = "../escape";
    Pack("model", "item_common.json", model);
    Order(R"("owner","index","range","missing","extra","newer","model")");
    EXPECT_EQ(Tables(), compiled);
}

TEST_F(ItemDocuments, AnUnknownFieldIsReportedButNotRefused) {
    auto items = Document("items.json");
    Row(items, "items", ITEM_PRICKLY)["vol"] = 7;
    Row(items, "items", ITEM_PRICKLY)["sparkle"] = true;
    Pack("newer field", "items.json", items);
    Order(R"("newer field")");
    EXPECT_EQ(GetItemData(ITEM_PRICKLY)->vol, 7);
}

TEST_F(ItemDocuments, PatchesFromSeveralPacksCombineAndTheLaterPackWins) {
    // Each pack changes only the fields it names; both change the Repair Powder's volume.
    Pack("quick", "items.patch.json", {
                                          {"schema_version", 2                                                                 },
                                          {"kind",           "items_patch"                                                     },
                                          {"items",          {{{"item_no", ITEM_REPAIR_POWDER}, {"stack_kind", 0}, {"vol", 3}}}}
    });
    Pack("bigger", "items.patch.json", {
                                           {"schema_version", 2                                                                                       },
                                           {"kind",           "items_patch"                                                                           },
                                           {"items",          {{{"item_no", ITEM_REPAIR_POWDER}, {"vol", 5}}, {{"item_no", ITEM_PRICKLY}, {"vol", 9}}}}
    });
    Pack("bigger", "prices.patch.json", {
                                            {"schema_version", 2                                               },
                                            {"kind",           "prices_patch"                                  },
                                            {"prices",         {{{"item_no", ITEM_PRICKLY}, {"buy_price", 77}}}}
    });
    Pack("bigger", "item_common.patch.json", {
                                                 {"schema_version", 2                                                 },
                                                 {"kind",           "item_common_patch"                               },
                                                 {"records",        {{{"item_no", ITEM_PRICKLY}, {"model", "atfire"}}}}
    });
    const ITEM_DATA before = *GetItemData(ITEM_REPAIR_POWDER);
    Order(R"("quick","bigger")");
    EXPECT_EQ(GetItemData(ITEM_REPAIR_POWDER)->stack_kind, 0);
    EXPECT_EQ(GetItemData(ITEM_REPAIR_POWDER)->vol, 5);
    EXPECT_EQ(GetItemData(ITEM_REPAIR_POWDER)->use_flags, before.use_flags);
    EXPECT_EQ(GetItemData(ITEM_PRICKLY)->vol, 9);
    EXPECT_EQ(PriceList[ITEM_PRICKLY - ITEM_ATTACH_START].buy_price, 77);
    EXPECT_STREQ(ITEM_NAME_TBL_NEW[ITEM_PRICKLY - ITEM_ATTACH_START], "atfire");

    Order(R"("bigger","quick")");
    EXPECT_EQ(GetItemData(ITEM_REPAIR_POWDER)->vol, 3);

    Order("");
    EXPECT_EQ(Tables(), compiled);
}

TEST_F(ItemDocuments, APatchGoesOverAReplacedTable) {
    auto items = Document("items.json");
    Row(items, "items", ITEM_REPAIR_POWDER)["vol"] = 8;
    Pack("table", "items.json", items);
    Pack("patch", "items.patch.json", {
                                          {"schema_version", 2                                                     },
                                          {"kind",           "items_patch"                                         },
                                          {"items",          {{{"item_no", ITEM_REPAIR_POWDER}, {"stack_kind", 1}}}}
    });
    Order(R"("table","patch")");
    EXPECT_EQ(GetItemData(ITEM_REPAIR_POWDER)->vol, 8);
    EXPECT_EQ(GetItemData(ITEM_REPAIR_POWDER)->stack_kind, 1);
}

TEST_F(ItemDocuments, AWeaponsOwnerAndModelAreItsPlaceInRetailsRuns) {
    constexpr std::array kBroken = {ITEM_WEAPON_DAGGER_BROKEN,    ITEM_WEAPON_WOODENSLINGSHOT_BROKEN, ITEM_WEAPON_MALLET_BROKEN,
                                    ITEM_WEAPON_GOLD_RING_BROKEN, ITEM_WEAPON_FIGHTING_STICK_BROKEN,  ITEM_WEAPON_MACHINE_GUN_BROKEN};
    for (int number = ITEM_WEAPON_START; number < ITEM_WEAPON_END; number++) {
        int owner = 5;
        while (number < kBroken[owner]) {
            owner--;
        }
        EXPECT_EQ(item::WeaponOwner(number), owner) << number;
        EXPECT_EQ(item::WeaponModelIndex(number), number - kBroken[owner]) << number;
    }
    for (const int none : {ITEM_WEAPON_START - 1, static_cast<int>(ITEM_WEAPON_END), item::kCustomFirst, -1}) {
        EXPECT_EQ(item::WeaponOwner(none), -1) << none;
        EXPECT_EQ(item::WeaponModelIndex(none), -1) << none;
    }
}

TEST_F(ItemDocuments, AWeaponsHolesCanChangeKindButNotPlaceAndItsMasksNameAnyNumberOfTargets) {
    // The Dagger: a hole may become the sphere's kind, but holes moved go back as compiled; four targets stand.
    const WEAPON_DATA retail = *GetWeaponData(ITEM_WEAPON_DAGGER);
    const auto        first = std::ranges::find_if(retail.hole, [](s8 hole) { return hole != 0; }) - std::begin(retail.hole);
    const auto        empty = std::ranges::find(retail.hole, 0) - std::begin(retail.hole);
    ASSERT_LT(first, 6);
    ASSERT_LT(empty, 6);
    nlohmann::json kinded = nlohmann::json(std::vector<int>(std::begin(retail.hole), std::end(retail.hole)));
    kinded[first] = 2;
    nlohmann::json moved = kinded;
    moved[first] = 0;
    moved[empty] = 1;
    Pack("kind", "weapons.patch.json", {{"schema_version", 2}, {"kind", "weapons_patch"}, {"weapons", {{{"item_no", ITEM_WEAPON_DAGGER}, {"hole", kinded}}}}});
    Order(R"("kind")");
    EXPECT_EQ(GetWeaponData(ITEM_WEAPON_DAGGER)->hole[first], 2);

    Pack("moved", "weapons.patch.json", {{"schema_version", 2}, {"kind", "weapons_patch"}, {"weapons", {{{"item_no", ITEM_WEAPON_DAGGER}, {"hole", moved}}}}});
    // Positions 2 to 5 of Toan's run: four targets.
    Pack("branches", "weapons.patch.json",
         {{"schema_version", 2}, {"kind", "weapons_patch"}, {"weapons", {{{"item_no", ITEM_WEAPON_DAGGER}, {"buildup_mask0", 0x3C}, {"buildup_mask1", 0}}}}});
    Order(R"("moved","branches")");
    EXPECT_TRUE(std::ranges::equal(GetWeaponData(ITEM_WEAPON_DAGGER)->hole, retail.hole));
    EXPECT_EQ(GetWeaponData(ITEM_WEAPON_DAGGER)->buildup_mask0, 0x3Cu);
    EXPECT_EQ(Targets(ITEM_WEAPON_DAGGER), (std::vector<int>{ITEM_WEAPON_DAGGER_BROKEN + 2, ITEM_WEAPON_DAGGER_BROKEN + 3,
                                                               ITEM_WEAPON_DAGGER_BROKEN + 4, ITEM_WEAPON_DAGGER_BROKEN + 5}));
}

TEST_F(ItemDocuments, TheVanillaChartIsRetailsMasksInRetailsOrder) {
    Order("");
    for (std::size_t index = 0; index < std::size(WeaponList); index++) {
        const int          from = ITEM_WEAPON_START + static_cast<int>(index);
        const WEAPON_DATA &weapon = WeaponList[index];
        std::vector<int>   expected;
        if (from == ITEM_WEAPON_MARDAN_EINS || from == ITEM_WEAPON_MARDAN_TWEI) {
            expected = {from + 1};
        } else if (weapon.owner >= 0 && weapon.owner < 6) {
            for (int position = 2; position <= MenuCharaWeaponMax[weapon.owner]; position++) {
                const bool low = position > 20 || (weapon.buildup_mask0 & (1U << position)) != 0;
                const bool high = position <= 20 || (weapon.buildup_mask1 & (1U << (position - 20))) != 0;
                if (low && high) {
                    expected.push_back(MenuDefaultWeaponNo[weapon.owner] + position);
                }
            }
        }
        EXPECT_EQ(Targets(from), expected) << from;
        // Retail offers build-up for a weapon whose masks name anything.
        EXPECT_EQ(IsNotBuildUpWeapon(from) == 0, weapon.buildup_mask0 != 0 || weapon.buildup_mask1 != 0) << from;
        for (const item::BuildUpLink &link : item::BuildUpLinks(from)) {
            const bool mardan = from == ITEM_WEAPON_MARDAN_EINS || from == ITEM_WEAPON_MARDAN_TWEI;
            EXPECT_EQ(link.needs.from_target, !mardan) << from;
            EXPECT_EQ(link.needs.mardan_caught.has_value(), mardan) << from;
            EXPECT_FALSE(link.needs.attack || link.needs.magic) << from;
        }
    }
    EXPECT_EQ(item::BuildUpLinks(ITEM_WEAPON_MARDAN_EINS).at(0).needs.mardan_caught, 5);
    EXPECT_EQ(item::BuildUpLinks(ITEM_WEAPON_MARDAN_TWEI).at(0).needs.mardan_caught, 15);
}

TEST_F(ItemDocuments, PacksBuildingFromTheSameWeaponAllKeepTheirLinks) {
    Order("");
    const std::vector<int> vanilla = Targets(ITEM_WEAPON_DAGGER);
    // Two packs each add two of Toan's weapons to the Dagger: five targets or more, none lost.
    Pack("frost", "buildup.patch.json",
         Links({{{"from", "vanilla:weapon_dagger"}, {"into", "vanilla:weapon_crysknife"}, {"needs", {{"attack", 30}, {"ice", 15}}}},
                {{"from", "vanilla:weapon_dagger"}, {"into", "vanilla:weapon_antique_sword"}}}));
    Pack("flame", "buildup.patch.json",
         Links({{{"from", "vanilla:weapon_dagger"}, {"into", "vanilla:weapon_buster_sword"}},
                {{"from", "vanilla:weapon_dagger"}, {"into", "vanilla:weapon_wise_owl_sword"}}}));
    Order(R"("frost","flame")");
    std::vector<int> expected = vanilla;
    expected.insert(expected.end(), {ITEM_WEAPON_CRYSKNIFE, ITEM_WEAPON_ANTIQUE_SWORD, ITEM_WEAPON_BUSTER_SWORD, ITEM_WEAPON_WISE_OWL_SWORD});
    EXPECT_EQ(Targets(ITEM_WEAPON_DAGGER), expected);
    const item::BuildUpLink &crysknife = item::BuildUpLinks(ITEM_WEAPON_DAGGER)[vanilla.size()];
    EXPECT_EQ(crysknife.needs.attack, 30);
    EXPECT_EQ(crysknife.needs.elements[1], 15);
    EXPECT_FALSE(crysknife.needs.magic);
    EXPECT_TRUE(crysknife.needs.from_target);
    // Many into one: a second weapon builds into the Crysknife too.
    Pack("flame", "buildup.patch.json", Links({{{"from", "vanilla:weapon_gladius"}, {"into", "vanilla:weapon_crysknife"}}}));
    Order(R"("frost","flame")");
    EXPECT_EQ(Targets(ITEM_WEAPON_GLADIUS).back(), ITEM_WEAPON_CRYSKNIFE);
    EXPECT_EQ(Targets(ITEM_WEAPON_DAGGER).at(vanilla.size()), ITEM_WEAPON_CRYSKNIFE);
}

TEST_F(ItemDocuments, ALaterPackChangesALinksFieldsItNamesAndIsTold) {
    Pack("first", "buildup.patch.json",
         Links({{{"from", "vanilla:weapon_dagger"}, {"into", "vanilla:weapon_crysknife"}, {"needs", {{"attack", 10}, {"fire", 5}}}}}));
    Pack("second", "buildup.patch.json",
         Links({{{"from", "vanilla:weapon_dagger"}, {"into", "vanilla:weapon_crysknife"}, {"needs", {{"attack", 20}, {"unstated", "none"}}}}}));
    testing::internal::CaptureStderr();
    Order(R"("first","second")");
    const std::string said = testing::internal::GetCapturedStderr();
    const item::BuildUpLink &link = item::BuildUpLinks(ITEM_WEAPON_DAGGER).back();
    EXPECT_EQ(link.into, ITEM_WEAPON_CRYSKNIFE);
    EXPECT_EQ(link.needs.attack, 20);
    EXPECT_EQ(link.needs.elements[0], 5);
    EXPECT_FALSE(link.needs.from_target);
    EXPECT_TRUE(said.contains("vanilla:weapon_dagger into vanilla:weapon_crysknife: changes what")) << said;
    EXPECT_TRUE(said.contains("first")) << said;

    // A pack stating a link as it already stands changes nothing and says nothing.
    Order("");
    const std::string vanilla = item::Find(Targets(ITEM_WEAPON_BASELARD).at(0))->id;
    Pack("same", "buildup.patch.json", Links({{{"from", "vanilla:weapon_baselard"}, {"into", vanilla}}}));
    testing::internal::CaptureStderr();
    Order(R"("same")");
    EXPECT_FALSE(testing::internal::GetCapturedStderr().contains("changes what"));
}

TEST_F(ItemDocuments, APackRemovesALinkAndALaterOneBringsItBack) {
    Order("");
    const std::vector<int> vanilla = Targets(ITEM_WEAPON_BASELARD);
    ASSERT_FALSE(vanilla.empty());
    const std::string into = item::Find(vanilla.front())->id;
    Pack("prune", "buildup.patch.json", Links({{{"from", "vanilla:weapon_baselard"}, {"into", into}, {"remove", true}}}));
    Order(R"("prune")");
    EXPECT_EQ(Targets(ITEM_WEAPON_BASELARD), std::vector<int>(vanilla.begin() + 1, vanilla.end()));
    if (vanilla.size() == 1) {
        EXPECT_NE(IsNotBuildUpWeapon(ITEM_WEAPON_BASELARD), 0);
    }
    Pack("graft", "buildup.patch.json", Links({{{"from", "vanilla:weapon_baselard"}, {"into", into}, {"needs", {{"magic", 9}}}}}));
    Order(R"("prune","graft")");
    EXPECT_EQ(Targets(ITEM_WEAPON_BASELARD), vanilla) << "it comes back at its place";
    EXPECT_EQ(item::BuildUpLinks(ITEM_WEAPON_BASELARD).front().needs.magic, 9);
}

TEST_F(ItemDocuments, ALinkThatWouldCloseALoopIsLeftOutAndTold) {
    Order("");
    const std::vector<int> vanilla = Targets(ITEM_WEAPON_BASELARD);
    ASSERT_FALSE(vanilla.empty());
    const int         next = vanilla.front();
    const std::string next_id = item::Find(next)->id;
    // Baselard into next is vanilla's; next into the Crysknife and the Crysknife into the Baselard close a loop of three.
    Pack("loop", "buildup.patch.json",
         Links({{{"from", next_id}, {"into", "vanilla:weapon_crysknife"}}, {{"from", "vanilla:weapon_crysknife"}, {"into", "vanilla:weapon_baselard"}}}));
    testing::internal::CaptureStderr();
    Order(R"("loop")");
    const std::string said = testing::internal::GetCapturedStderr();
    if (next != ITEM_WEAPON_CRYSKNIFE) {
        EXPECT_EQ(Targets(next).back(), ITEM_WEAPON_CRYSKNIFE);
    }
    EXPECT_FALSE(std::ranges::contains(Targets(ITEM_WEAPON_CRYSKNIFE), static_cast<int>(ITEM_WEAPON_BASELARD)));
    EXPECT_TRUE(said.contains("vanilla:weapon_crysknife into vanilla:weapon_baselard left out: it would close a loop")) << said;
}

TEST_F(ItemDocuments, LinksThatCannotStandAreLeftOutAndTheRestKept) {
    Pack("odd", "buildup.patch.json",
         Links({{{"from", "vanilla:weapon_dagger"}, {"into", "vanilla:weapon_wooden_slingshot"}},
                {{"from", "vanilla:weapon_dagger"}, {"into", "vanilla:weapon_dagger"}},
                {{"from", "vanilla:weapon_baselard"}, {"into", "vanilla:weapon_dagger_broken"}},
                {{"from", "vanilla:weapon_dagger"}, {"into", "nopack:weapon_gone"}},
                {{"from", "vanilla:weapon_dagger"}, {"into", "vanilla:weapon_crysknife"}, {"glow", 1}}}));
    testing::internal::CaptureStderr();
    Order(R"("odd")");
    const std::string said = testing::internal::GetCapturedStderr();
    EXPECT_EQ(Targets(ITEM_WEAPON_DAGGER).back(), ITEM_WEAPON_CRYSKNIFE);
    for (const int number : Targets(ITEM_WEAPON_DAGGER)) {
        EXPECT_EQ(item::WeaponOwner(number), 0) << number;
    }
    EXPECT_TRUE(said.contains("is another character's weapon")) << said;
    EXPECT_TRUE(said.contains("a weapon can't build up into itself")) << said;
    EXPECT_TRUE(said.contains("is a broken or starting weapon")) << said;
    EXPECT_TRUE(said.contains("no loaded weapon is nopack:weapon_gone")) << said;
    EXPECT_TRUE(said.contains("fields this version does not read: glow")) << said;
}

TEST_F(ItemDocuments, ABuildUpPatchThatCannotBeReadIsRefusedWhole) {
    Order("");
    const std::vector<int> vanilla = Targets(ITEM_WEAPON_DAGGER);
    Pack("twice", "buildup.patch.json",
         Links({{{"from", "vanilla:weapon_dagger"}, {"into", "vanilla:weapon_crysknife"}},
                {{"from", "vanilla:weapon_dagger"}, {"into", "vanilla:weapon_crysknife"}}}));
    Pack("loud", "buildup.patch.json",
         Links({{{"from", "vanilla:weapon_dagger"}, {"into", "vanilla:weapon_gladius"}, {"needs", {{"fire", 200}}}}}));
    testing::internal::CaptureStderr();
    Order(R"("twice","loud")");
    const std::string said = testing::internal::GetCapturedStderr();
    EXPECT_EQ(Targets(ITEM_WEAPON_DAGGER), vanilla);
    EXPECT_TRUE(said.contains("is listed twice")) << said;
    EXPECT_TRUE(said.contains("fire is 200, outside -127 to 127")) << said;
}

TEST_F(ItemDocuments, AHeldWeaponMeetsALinksNeedsAsRetailComparesThem) {
    alignas(64) static CSaveData save;
    CSaveData *const             saved = SaveData;
    save.Initialize();
    SaveData = &save;
    Pack("needs", "buildup.patch.json",
         Links({{{"from", "vanilla:weapon_dagger"}, {"into", "vanilla:weapon_crysknife"}, {"needs", {{"attack", 20}, {"magic", -5}, {"unstated", "none"}}}},
                {{"from", "vanilla:weapon_dagger"}, {"into", "vanilla:weapon_gladius"}}}));
    Order(R"("needs")");
    WEAPON_HAVE dagger{};
    WepDataListToHaveCopy(ITEM_WEAPON_DAGGER, &dagger);
    const auto enabled = [](WEAPON_HAVE &weapon, int into) {
        for (const WEP_BUILDUP_INFO &choice : BuildUpChoices(&weapon)) {
            if (choice.weapon_no == into) {
                return static_cast<int>(choice.enabled);
            }
        }
        return -1;
    };

    // Stated alone: at least 20 attack, at most 5 magic.
    dagger.attack = 20;
    dagger.magic = 5;
    EXPECT_EQ(enabled(dagger, ITEM_WEAPON_CRYSKNIFE), 1);
    dagger.attack = 19;
    EXPECT_EQ(enabled(dagger, ITEM_WEAPON_CRYSKNIFE), 0);
    dagger.attack = 20;
    dagger.magic = 6;
    EXPECT_EQ(enabled(dagger, ITEM_WEAPON_CRYSKNIFE), 0);

    // Nothing stated: the Gladius's own values, retail's rule (attack 10, magic 6, holy 5, undead 15).
    WEAPON_HAVE gladius{};
    WepDataListToHaveCopy(ITEM_WEAPON_GLADIUS, &gladius);
    dagger.attack = gladius.attack;
    dagger.magic = gladius.magic;
    std::ranges::copy(gladius.elem, dagger.elem);
    std::ranges::copy(gladius.vs_monster, dagger.vs_monster);
    EXPECT_EQ(enabled(dagger, ITEM_WEAPON_GLADIUS), 1);
    dagger.elem[4] = static_cast<s8>(gladius.elem[4] - 1);
    EXPECT_EQ(enabled(dagger, ITEM_WEAPON_GLADIUS), 0);

    // Mardan Eins: the fish caught, its stats not asked.
    WEAPON_HAVE eins{};
    WepDataListToHaveCopy(ITEM_WEAPON_MARDAN_EINS, &eins);
    eins.attack = 0;
    SetFishMardanGarayanNum(4);
    EXPECT_EQ(enabled(eins, ITEM_WEAPON_MARDAN_TWEI), 0);
    SetFishMardanGarayanNum(1);
    EXPECT_EQ(enabled(eins, ITEM_WEAPON_MARDAN_TWEI), 1);
    SaveData = saved;
}

TEST_F(ItemDocuments, ACustomWeaponIsItsBasesRowWithWhatItsDocumentStates) {
    Pack("blades", "weapons/blades.frost_dagger.json", FrostDagger());
    Order(R"("blades")");
    const item::Def *def = item::Find("blades:frost_dagger");
    ASSERT_NE(def, nullptr);
    const int          number = def->number;
    const WEAPON_DATA &dagger = WeaponList[ITEM_WEAPON_DAGGER - ITEM_WEAPON_START];
    EXPECT_GE(number, item::kCustomFirst);
    EXPECT_EQ(item::KindOf(number), item::Kind::Weapon);
    EXPECT_EQ(item::WeaponBase(number), ITEM_WEAPON_DAGGER);
    EXPECT_EQ(item::WeaponOwner(number), 0);
    EXPECT_EQ(item::WeaponModelIndex(number), item::WeaponModelIndex(ITEM_WEAPON_DAGGER)) << "it wears the Dagger's model";
    EXPECT_EQ(GetItemData(number), nullptr);
    const WEAPON_DATA *row = GetWeaponData(number);
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->attack, 14);
    EXPECT_EQ(row->speed, 50);
    EXPECT_EQ(row->endurance, dagger.endurance) << "an unstated stat is the base's";
    EXPECT_EQ(row->attack_max, 70);
    EXPECT_EQ(row->magic_max, dagger.magic_max);
    EXPECT_EQ(row->hole_num, 4);
    EXPECT_EQ(row->hole[3], 2);
    EXPECT_EQ(row->hole[4], 0);
    EXPECT_EQ(row->elem[1], 20);
    EXPECT_EQ(row->vs_monster[2], 10);
    EXPECT_EQ(row->exp_base, 30);
    EXPECT_EQ(row->owner, dagger.owner);
    EXPECT_EQ(row->buildup_mask0, 0U);
    const COM_ITEM_INFO *info = GetCommonItemInfo(number);
    ASSERT_NE(info, nullptr);
    EXPECT_EQ(info->kind, ITEMKIND_WEAPON);
    EXPECT_EQ(info->icon_index, GetCommonItemInfo(ITEM_WEAPON_DAGGER)->icon_index);
    ASSERT_NE(def->Get<item::Weapon>(), nullptr);
    EXPECT_EQ(def->Get<item::Weapon>()->attack, 14);
    EXPECT_EQ(item::CustomText(number, "en_gb")->name, "Frost Dagger");
    EXPECT_EQ(WhoIsWeaponEquip(number), 0) << "the storage and shop boards ask whose it is";
}

TEST_F(ItemDocuments, ACustomWeaponBuildsFromAndIntoWhatItsDocumentNames) {
    nlohmann::json weapon = FrostDagger();
    weapon["builds_from"] = {{{"weapon", "vanilla:weapon_dagger"}, {"needs", {{"attack", 20}, {"unstated", "none"}}}}};
    weapon["builds_into"] = {{{"weapon", "vanilla:weapon_crysknife"}}};
    Pack("blades", "weapons/blades.frost_dagger.json", weapon);
    Order(R"("blades")");
    const int number = item::Find("blades:frost_dagger")->number;
    EXPECT_EQ(Targets(ITEM_WEAPON_DAGGER).back(), number) << "a custom weapon is a target even when its base starts a run";
    EXPECT_EQ(item::BuildUpLinks(ITEM_WEAPON_DAGGER).back().needs.attack, 20);
    EXPECT_EQ(Targets(number), std::vector<int>{ITEM_WEAPON_CRYSKNIFE});
    // A patch may change a weapon's own links: it comes after them.
    Pack("blades", "buildup.patch.json",
         Links({{{"from", "blades:frost_dagger"}, {"into", "vanilla:weapon_crysknife"}, {"remove", true}}}));
    Order(R"("blades")");
    EXPECT_TRUE(Targets(item::Find("blades:frost_dagger")->number).empty());

    // A link that can't be read leaves out every link the document gives, as reported.
    weapon["builds_into"] = {{{"weapon", "vanilla:weapon_crysknife"}}, 7};
    Pack("blades", "weapons/blades.frost_dagger.json", weapon);
    std::filesystem::remove(directory / "datapacks/blades/gameplay/items/buildup.patch.json");
    testing::internal::CaptureStderr();
    Order(R"("blades")");
    const std::string said = testing::internal::GetCapturedStderr();
    EXPECT_TRUE(said.contains("the weapon's links are left out")) << said;
    EXPECT_FALSE(std::ranges::contains(Targets(ITEM_WEAPON_DAGGER), item::Find("blades:frost_dagger")->number));
}

TEST_F(ItemDocuments, ACustomWeaponThatCannotBeReadIsLeftOutAndTold) {
    nlohmann::json no_base = FrostDagger("blades:no_base");
    no_base["base"] = "vanilla:bread";
    nlohmann::json broken = FrostDagger("blades:broken");
    broken["base"] = "vanilla:weapon_dagger_broken";
    nlohmann::json holes = FrostDagger("blades:holes");
    holes["holes"] = {1, 3};
    nlohmann::json glow = FrostDagger("blades:glow");
    glow["glow"] = true;
    glow["stats"]["luck"] = 3;
    Pack("blades", "weapons/blades.no_base.json", no_base);
    Pack("blades", "weapons/blades.broken.json", broken);
    Pack("blades", "weapons/blades.holes.json", holes);
    Pack("blades", "weapons/blades.glow.json", glow);
    Pack("blades", "custom/blades.both.json",
         {{"schema_version", 2},
          {"kind", "item"},
          {"id", "blades:both"},
          {"text", {{"en_gb", {{"name", "Both"}, {"description", "An item first."}}}}}});
    Pack("blades", "weapons/blades.both.json", FrostDagger("blades:both"));
    testing::internal::CaptureStderr();
    Order(R"("blades")");
    const std::string said = testing::internal::GetCapturedStderr();
    EXPECT_EQ(item::Find("blades:no_base"), nullptr);
    EXPECT_EQ(item::Find("blades:broken"), nullptr);
    EXPECT_EQ(item::Find("blades:holes"), nullptr);
    ASSERT_NE(item::Find("blades:glow"), nullptr);
    ASSERT_NE(item::Find("blades:both"), nullptr);
    EXPECT_EQ(item::KindOf(item::Find("blades:both")->number), item::Kind::Item);
    EXPECT_TRUE(said.contains("is not a vanilla weapon")) << said;
    EXPECT_TRUE(said.contains("is a broken weapon")) << said;
    EXPECT_TRUE(said.contains("a hole's kind is 1 or 2")) << said;
    EXPECT_TRUE(said.contains("fields this version does not read: glow, stats.luck")) << said;
    EXPECT_TRUE(said.contains("is a custom item too")) << said;
}

TEST_F(ItemDocuments, ASaveHoldsACustomWeaponAsItsBaseAndGetsItBack) {
    alignas(64) static CSaveData save;
    alignas(64) static CSaveData image;
    CSaveData *const             saved = SaveData;
    const fs::path               root = directory / "save";
    fs::create_directories(root);
    const fs::path previous_root = PathsSaveRoot();
    PathsSetSaveRoot(root);
    // The game makes the slot's folder as it publishes a save.
    fs::create_directories(save::SaveSlotDirectory(1));
    Pack("blades", "weapons/blades.frost_dagger.json", FrostDagger());
    Order(R"("blades")");
    int number = item::Find("blades:frost_dagger")->number;

    save.Initialize();
    SaveData = &save;
    save.GetDngStatus()->chara_weapons[0][3].item_no = static_cast<s16>(number);
    save.GetDngStatus()->chara_weapons[0][3].attack = 33;
    save.GetStockItem()->weapons[5].item_no = static_cast<s16>(number);
    std::memcpy(static_cast<void *>(&image), &save, sizeof(CSaveData));
    save::ExtensionPrepare(image);
    EXPECT_EQ(image.GetDngStatus()->chara_weapons[0][3].item_no, ITEM_WEAPON_DAGGER) << "save.dat holds the base";
    EXPECT_EQ(image.GetDngStatus()->chara_weapons[0][3].attack, 33) << "with the weapon's own values";
    EXPECT_EQ(image.GetStockItem()->weapons[5].item_no, ITEM_WEAPON_DAGGER);
    const std::span<const char> bytes(reinterpret_cast<const char *>(&image), sizeof(CSaveData));
    save::ExtensionSeal(bytes);
    ASSERT_TRUE(save::ExtensionSave(1, bytes, [] { return true; }));

    // Loaded with the pack: the custom weapon again.
    const auto load = [&] {
        std::memcpy(static_cast<void *>(&save), &image, sizeof(CSaveData));
        save::ExtensionLoad(1, bytes);
    };
    load();
    EXPECT_EQ(save.GetDngStatus()->chara_weapons[0][3].item_no, number);
    EXPECT_EQ(save.GetStockItem()->weapons[5].item_no, number);
    EXPECT_FALSE(save::ExtensionMissing(1, bytes));

    // Without it: its base under its own id, saved again as itself.
    Order("");
    EXPECT_TRUE(save::ExtensionMissing(1, bytes));
    load();
    const int orphan = save.GetDngStatus()->chara_weapons[0][3].item_no;
    EXPECT_GE(orphan, item::kCustomFirst);
    EXPECT_EQ(save.GetStockItem()->weapons[5].item_no, orphan) << "two copies of one id share its orphan";
    EXPECT_TRUE(item::IsOrphan(orphan));
    EXPECT_EQ(item::Find(orphan)->id, "blades:frost_dagger");
    EXPECT_EQ(GetWeaponData(orphan)->attack, WeaponList[ITEM_WEAPON_DAGGER - ITEM_WEAPON_START].attack);
    EXPECT_EQ(GetCommonItemInfo(orphan)->msg, GetCommonItemInfo(ITEM_WEAPON_DAGGER)->msg) << "it shows the Dagger's name";
    std::memcpy(static_cast<void *>(&image), &save, sizeof(CSaveData));
    save::ExtensionPrepare(image);
    save::ExtensionSeal(bytes);
    ASSERT_TRUE(save::ExtensionSave(1, bytes, [] { return true; }));

    // The pack back: the custom weapon again.
    Order(R"("blades")");
    number = item::Find("blades:frost_dagger")->number;
    load();
    EXPECT_EQ(save.GetDngStatus()->chara_weapons[0][3].item_no, number);
    EXPECT_EQ(save.GetDngStatus()->chara_weapons[0][3].attack, 33);

    // A pack that gives it another character's base: in Toan's slot it stays the Dagger; in storage it is itself.
    nlohmann::json moved = FrostDagger();
    moved["base"] = "vanilla:weapon_wooden_slingshot";
    Pack("blades", "weapons/blades.frost_dagger.json", moved);
    Order(R"("blades")");
    number = item::Find("blades:frost_dagger")->number;
    load();
    EXPECT_EQ(save.GetDngStatus()->chara_weapons[0][3].item_no, ITEM_WEAPON_DAGGER);
    EXPECT_EQ(save.GetStockItem()->weapons[5].item_no, number);

    SaveData = saved;
    PathsSetSaveRoot(previous_root);
}

TEST_F(ItemDocuments, EveryVanillaWeaponHasRetailsTraits) {
    Order("");
    const std::set<int> guns_needing_element = {ITEM_WEAPON_BLESSING_GUN, ITEM_WEAPON_SKUNK, ITEM_WEAPON_HEXA_BLASTER, ITEM_WEAPON_SUPERNOVA};
    const std::set<int> last_forms = {ITEM_WEAPON_ARISE_MARDAN,    ITEM_WEAPON_7THHEAVEN,      ITEM_WEAPON_SWORD_OF_ZEUS,
                                      ITEM_WEAPON_CHRONICLE_SWORD, ITEM_WEAPON_SUPER_STEVE,    ITEM_WEAPON_ANGE_GEAR,
                                      ITEM_WEAPON_TALL_HAMMER,     ITEM_WEAPON_INFERNO,        ITEM_WEAPON_MOBIUS_RING,
                                      ITEM_WEAPON_SECRET_ARMLET,   ITEM_WEAPON_HERCULES_WRATH, ITEM_WEAPON_BABEL_S_SPEAR,
                                      ITEM_WEAPON_STAR_BREAKER,    ITEM_WEAPON_SUPERNOVA};
    for (int number = ITEM_WEAPON_START; number < ITEM_WEAPON_END; number++) {
        const item::WeaponTraits &traits = item::TraitsOf(number);
        const bool needs_element = WhoIsWeaponEquip(number) == CHARA_RUBY || guns_needing_element.contains(number);
        EXPECT_EQ(traits.needs_element, needs_element) << number;
        EXPECT_EQ(traits.talks, number == ITEM_WEAPON_STEVE || number == ITEM_WEAPON_SUPER_STEVE) << number;
        EXPECT_EQ(traits.unique_instead, number == ITEM_WEAPON_STEVE ? ITEM_WEAPON_BONE_SLINGSHOT : -1) << number;
        EXPECT_EQ(traits.last_stand, number == ITEM_WEAPON_LAMB_S_SWORD) << number;
        EXPECT_EQ(traits.sealed_until_flag, number == ITEM_WEAPON_SERPENT_SWORD ? 0x30 : -1) << number;
        EXPECT_EQ(traits.clears_mardan_count, number == ITEM_WEAPON_MARDAN_EINS || number == ITEM_WEAPON_MARDAN_TWEI) << number;
        EXPECT_EQ(traits.last_form, last_forms.contains(number)) << number;
        EXPECT_EQ(IsLastWeapon(number) != 0, last_forms.contains(number)) << number;
    }
    // Get_Main_EffectPtr's guns: firing and effect.
    for (const auto &[gun, fire, effect] : std::initializer_list<std::tuple<int, int, int>>{
             {ITEM_WEAPON_JACKAL, 0, 3},   {ITEM_WEAPON_BLESSING_GUN, 2, 0}, {ITEM_WEAPON_SKUNK, 2, 0},     {ITEM_WEAPON_G_CRUSHER, 0, 4},
             {ITEM_WEAPON_HEXA_BLASTER, 1, 1}, {ITEM_WEAPON_STAR_BREAKER, 0, 5}, {ITEM_WEAPON_SUPERNOVA, 1, 2}, {ITEM_WEAPON_SNAIL, 1, 2},
             {ITEM_WEAPON_MACHINE_GUN, 0, 0}}) {
        EXPECT_EQ(item::TraitsOf(gun).gun_fire, fire) << gun;
        EXPECT_EQ(item::TraitsOf(gun).gun_effect, effect) << gun;
    }
    EXPECT_EQ(item::TraitsOf(ITEM_BREAD), item::WeaponTraits{});
}

TEST_F(ItemDocuments, ACustomWeaponHasItsBasesTraitsAndAbilitiesUnlessItStatesItsOwn) {
    nlohmann::json own = FrostDagger("blades:own");
    own["base"] = "vanilla:weapon_steve";
    own["abilities"] = {"drain", "critical"};
    own["traits"] = {{"talks", false}, {"last_stand", true}, {"sealed_until_flag", 100}, {"gun", {{"fire", "charged"}, {"effect", 4}}}};
    nlohmann::json inherits = FrostDagger("blades:inherits");
    inherits["base"] = "vanilla:weapon_steve";
    Pack("blades", "weapons/blades.own.json", own);
    Pack("blades", "weapons/blades.inherits.json", inherits);
    Order(R"("blades")");
    const int inheriting = item::Find("blades:inherits")->number;
    EXPECT_EQ(item::TraitsOf(inheriting), item::TraitsOf(ITEM_WEAPON_STEVE));
    EXPECT_EQ(GetWeaponData(inheriting)->flags, GetWeaponData(ITEM_WEAPON_STEVE)->flags);
    const int owning = item::Find("blades:own")->number;
    const item::WeaponTraits &traits = item::TraitsOf(owning);
    EXPECT_FALSE(traits.talks);
    EXPECT_EQ(traits.unique_instead, ITEM_WEAPON_BONE_SLINGSHOT) << "what it doesn't state stays the base's";
    EXPECT_TRUE(traits.last_stand);
    EXPECT_EQ(traits.sealed_until_flag, 100);
    EXPECT_EQ(traits.gun_fire, 1);
    EXPECT_EQ(traits.gun_effect, 4);
    EXPECT_EQ(GetWeaponData(owning)->flags, WEAPONFLAG_DRAIN | WEAPONFLAG_CRITICAL);
}

TEST_F(ItemDocuments, AWeaponDocumentsAbilitiesAndTraitsAreChecked) {
    nlohmann::json pair = FrostDagger("blades:pair");
    pair["abilities"] = {"drain", "heal"};
    nlohmann::json unknown = FrostDagger("blades:unknown");
    unknown["abilities"] = {"flight"};
    nlohmann::json fire = FrostDagger("blades:fire");
    fire["traits"] = {{"gun", {{"fire", "burst"}}}};
    nlohmann::json odd = FrostDagger("blades:odd");
    odd["traits"] = {{"glows", true}};
    Pack("blades", "weapons/blades.pair.json", pair);
    Pack("blades", "weapons/blades.unknown.json", unknown);
    Pack("blades", "weapons/blades.fire.json", fire);
    Pack("blades", "weapons/blades.odd.json", odd);
    nlohmann::json elsewhere = FrostDagger("blades:elsewhere");
    elsewhere["traits"] = {{"unique", {{"instead", "vanilla:weapon_wooden_slingshot"}}}};
    Pack("blades", "weapons/blades.elsewhere.json", elsewhere);
    testing::internal::CaptureStderr();
    Order(R"("blades")");
    const std::string said = testing::internal::GetCapturedStderr();
    EXPECT_EQ(item::Find("blades:pair"), nullptr);
    EXPECT_EQ(item::Find("blades:unknown"), nullptr);
    EXPECT_EQ(item::Find("blades:fire"), nullptr);
    EXPECT_NE(item::Find("blades:odd"), nullptr);
    EXPECT_EQ(item::Find("blades:elsewhere"), nullptr);
    EXPECT_TRUE(said.contains("must be a vanilla weapon of the same character's")) << said;
    EXPECT_TRUE(said.contains("an opposed pair")) << said;
    EXPECT_TRUE(said.contains(R"("flight" is not an ability)")) << said;
    EXPECT_TRUE(said.contains("traits.gun.fire")) << said;
    EXPECT_TRUE(said.contains("fields this version does not read: traits.glows")) << said;
}

TEST_F(ItemDocuments, ASealedWeaponIsSealedUntilItsFlagIsSet) {
    alignas(64) static CSaveData save;
    CSaveData *const             saved = SaveData;
    save.Initialize();
    SaveData = &save;
    Order("");
    EXPECT_TRUE(WeaponSealed(ITEM_WEAPON_SERPENT_SWORD));
    EXPECT_FALSE(WeaponSealed(ITEM_WEAPON_DAGGER));
    save.SetGameFlag(0x30, 1);
    EXPECT_FALSE(WeaponSealed(ITEM_WEAPON_SERPENT_SWORD));
    SaveData = saved;
}

TEST_F(ItemDocuments, ACustomAttachmentIsItsBasesRowWithWhatItsDocumentStates) {
    Pack("gems", "attachments/gems.ice_shard.json", IceShard());
    Order(R"("gems")");
    const item::Def *def = item::Find("gems:ice_shard");
    ASSERT_NE(def, nullptr);
    const int number = def->number;
    EXPECT_EQ(item::KindOf(number), item::Kind::Attachment);
    EXPECT_EQ(item::AttachmentBase(number), ITEM_ATTACH_ICE);
    EXPECT_EQ(item::AttachmentRoll(number), 2) << "speed";
    EXPECT_EQ(item::AttachmentRoll(ITEM_ATTACH_ENDURANCE), 1) << "retail's stat attachments roll into their own stat";
    EXPECT_EQ(item::AttachmentRoll(ITEM_ATTACH_FIRE), -1);
    const ATTACH_DATA *row = GetAttachData(number);
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->attack, 2);
    EXPECT_EQ(row->elem[1], 6);
    EXPECT_EQ(row->vs_monster[2], 4);
    EXPECT_EQ(row->sphere_flags, WEAPONFLAG_DURABLE);
    EXPECT_EQ(GetItemData(number), nullptr);
    EXPECT_EQ(GetWeaponData(number), nullptr);
    const COM_ITEM_INFO *info = GetCommonItemInfo(number);
    ASSERT_NE(info, nullptr);
    EXPECT_EQ(info->kind, ITEMKIND_ATTACH);
    EXPECT_EQ(info->icon_index, GetCommonItemInfo(ITEM_ATTACH_ICE)->icon_index);
    EXPECT_EQ(info->msg, number) << "its own name and description";
    EXPECT_EQ(GetAttachKind(number), GetAttachKind(ITEM_ATTACH_ICE));
    ASSERT_NE(item::ModelName(number), nullptr) << "a chest would put it aside for a Peridot";
    EXPECT_STREQ(item::ModelName(number), item::ModelName(ITEM_ATTACH_ICE));
    ASSERT_NE(def->Get<item::Attachment>(), nullptr);
    EXPECT_EQ(def->Get<item::Attachment>()->attack, 2);

    // Its abilities count while attached, as a sphere's do; a vanilla attachment carries none.
    ATTACH_LIST held{};
    std::memcpy(&held, row, sizeof(held));
    EXPECT_EQ(AttachmentAbilities(held), WEAPONFLAG_DURABLE);
    ATTACH_LIST gem{};
    std::memcpy(&gem, GetAttachData(ITEM_ATTACH_GARNET), sizeof(gem));
    EXPECT_EQ(AttachmentAbilities(gem), 0);
    ATTACH_LIST sphere{.item_no = ITEM_ATTACH_SYNTHESIS_SPHERE, .sphere_flags = WEAPONFLAG_STEAL};
    EXPECT_EQ(AttachmentAbilities(sphere), WEAPONFLAG_STEAL);
}

TEST_F(ItemDocuments, ACustomAttachmentPickedUpRollsIntoItsStat) {
    alignas(64) static CSaveData save;
    CSaveData *const             saved = SaveData;
    save.Initialize();
    SaveData = &save;
    Pack("gems", "attachments/gems.ice_shard.json", IceShard());
    Order(R"("gems")");
    const int number = item::Find("gems:ice_shard")->number;
    save.GetDngStatus()->GetItem(number, 3);
    const auto *carried = reinterpret_cast<ATTACH_LIST *>(save.GetDngStatus()->consumable_items);
    const auto  held = std::ranges::find(carried, carried + 43, number, &ATTACH_LIST::item_no);
    ASSERT_NE(held, carried + 43);
    EXPECT_EQ(held->status[2], 3) << "its roll's stat, speed";
    EXPECT_EQ(held->status[0], 2) << "its own attack";
    EXPECT_EQ(GetAttachVolumeForMsg(const_cast<ATTACH_LIST *>(held)), 3);
    SaveData = saved;
}

TEST_F(ItemDocuments, ACustomAttachmentThatCannotBeReadIsLeftOutAndTold) {
    nlohmann::json sphere = IceShard("gems:sphere");
    sphere["base"] = "vanilla:attach_synthesis_sphere";
    nlohmann::json roll = IceShard("gems:roll");
    roll["roll"] = "luck";
    nlohmann::json pair = IceShard("gems:pair");
    pair["abilities"] = {"fragile", "durable"};
    nlohmann::json glow = IceShard("gems:glow");
    glow["glow"] = 1;
    nlohmann::json both = IceShard("gems:both");
    both["stats"]["speed"] = 5;
    Pack("gems", "attachments/gems.both.json", both);
    nlohmann::json garnet_roll = IceShard("gems:garnet_roll");
    garnet_roll["base"] = "vanilla:attach_garnet";
    garnet_roll["roll"] = "attack";
    garnet_roll.erase("stats");
    Pack("gems", "attachments/gems.garnet_roll.json", garnet_roll);
    Pack("gems", "attachments/gems.sphere.json", sphere);
    Pack("gems", "attachments/gems.roll.json", roll);
    Pack("gems", "attachments/gems.pair.json", pair);
    Pack("gems", "attachments/gems.glow.json", glow);
    testing::internal::CaptureStderr();
    Order(R"("gems")");
    const std::string said = testing::internal::GetCapturedStderr();
    EXPECT_EQ(item::Find("gems:sphere"), nullptr);
    EXPECT_EQ(item::Find("gems:roll"), nullptr);
    EXPECT_EQ(item::Find("gems:pair"), nullptr);
    EXPECT_NE(item::Find("gems:glow"), nullptr);
    EXPECT_TRUE(said.contains("nor the synthesis sphere")) << said;
    EXPECT_TRUE(said.contains("roll is not")) << said;
    EXPECT_TRUE(said.contains("an opposed pair")) << said;
    EXPECT_TRUE(said.contains("fields this version does not read: glow")) << said;
    EXPECT_EQ(item::Find("gems:both"), nullptr);
    // A gem's own attack under an attack roll: left out, not refused.
    const item::Def *garnet = item::Find("gems:garnet_roll");
    ASSERT_NE(garnet, nullptr);
    EXPECT_EQ(GetAttachData(garnet->number)->attack, 0);
    EXPECT_TRUE(said.contains("a stat it rolls into can't have a stated value too")) << said;
}

TEST_F(ItemDocuments, ASaveHoldsACustomAttachmentAsItsBaseAndGetsItBack) {
    alignas(64) static CSaveData save;
    alignas(64) static CSaveData image;
    CSaveData *const             saved = SaveData;
    const fs::path               root = directory / "save";
    fs::create_directories(root);
    const fs::path previous_root = PathsSaveRoot();
    PathsSetSaveRoot(root);
    fs::create_directories(save::SaveSlotDirectory(1));
    Pack("gems", "attachments/gems.ice_shard.json", IceShard());
    Pack("gems", "weapons/blades.frost_dagger.json", FrostDagger());
    Order(R"("gems")");
    int shard = item::Find("gems:ice_shard")->number;
    int dagger = item::Find("blades:frost_dagger")->number;

    save.Initialize();
    SaveData = &save;
    auto *carried = reinterpret_cast<ATTACH_LIST *>(save.GetDngStatus()->consumable_items);
    carried[2].item_no = static_cast<s16>(shard);
    carried[2].status[2] = 3;
    save.GetStockItem()->attachments[4].item_no = static_cast<s16>(shard);
    save.GetDngStatus()->chara_weapons[0][1].attach[2].item_no = static_cast<s16>(shard);
    // A sphere made from the custom weapon.
    carried[5] = {.item_no = ITEM_ATTACH_SYNTHESIS_SPHERE, .sphere_weapon_no = static_cast<s16>(dagger)};
    std::memcpy(static_cast<void *>(&image), &save, sizeof(CSaveData));
    save::ExtensionPrepare(image);
    const auto *written = reinterpret_cast<ATTACH_LIST *>(image.GetDngStatus()->consumable_items);
    EXPECT_EQ(written[2].item_no, ITEM_ATTACH_ICE) << "save.dat holds the base";
    EXPECT_EQ(written[2].status[2], 3) << "with its own values";
    EXPECT_EQ(image.GetStockItem()->attachments[4].item_no, ITEM_ATTACH_ICE);
    EXPECT_EQ(image.GetDngStatus()->chara_weapons[0][1].attach[2].item_no, ITEM_ATTACH_ICE);
    EXPECT_EQ(written[5].sphere_weapon_no, ITEM_WEAPON_DAGGER) << "a sphere of a custom weapon, as of its base";
    const std::span<const char> bytes(reinterpret_cast<const char *>(&image), sizeof(CSaveData));
    save::ExtensionSeal(bytes);
    ASSERT_TRUE(save::ExtensionSave(1, bytes, [] { return true; }));
    const auto load = [&] {
        std::memcpy(static_cast<void *>(&save), &image, sizeof(CSaveData));
        save::ExtensionLoad(1, bytes);
    };
    load();
    EXPECT_EQ(carried[2].item_no, shard);
    EXPECT_EQ(save.GetStockItem()->attachments[4].item_no, shard);
    EXPECT_EQ(save.GetDngStatus()->chara_weapons[0][1].attach[2].item_no, shard);
    EXPECT_EQ(carried[5].sphere_weapon_no, dagger);

    // Without the pack: orphans that play as their bases, saved again under their ids, and themselves when it returns.
    Order("");
    EXPECT_TRUE(save::ExtensionMissing(1, bytes));
    load();
    const int orphan = carried[2].item_no;
    EXPECT_TRUE(item::IsOrphan(orphan));
    EXPECT_EQ(item::KindOf(orphan), item::Kind::Attachment);
    const int ice_msg = GetCommonItemInfo(ITEM_ATTACH_ICE)->msg;
    EXPECT_EQ(item::OrphanBaseMessage(orphan + 100, true), ice_msg + 100) << "named as its base by its number too";
    EXPECT_EQ(item::OrphanBaseMessage(orphan + 500, false), ice_msg + 500);
    EXPECT_EQ(item::OrphanBaseMessage(ITEM_ATTACH_ICE + 100, true), -1);
    EXPECT_EQ(save.GetStockItem()->attachments[4].item_no, orphan);
    EXPECT_EQ(GetCommonItemInfo(orphan)->msg, GetCommonItemInfo(ITEM_ATTACH_ICE)->msg) << "the base's name";
    EXPECT_TRUE(item::IsOrphan(carried[5].sphere_weapon_no));
    std::memcpy(static_cast<void *>(&image), &save, sizeof(CSaveData));
    save::ExtensionPrepare(image);
    save::ExtensionSeal(bytes);
    ASSERT_TRUE(save::ExtensionSave(1, bytes, [] { return true; }));
    Order(R"("gems")");
    shard = item::Find("gems:ice_shard")->number;
    dagger = item::Find("blades:frost_dagger")->number;
    load();
    EXPECT_EQ(carried[2].item_no, shard);
    EXPECT_EQ(carried[2].status[2], 3);
    EXPECT_EQ(carried[5].sphere_weapon_no, dagger);

    SaveData = saved;
    PathsSetSaveRoot(previous_root);
}

TEST_F(ItemDocuments, AnIconPictureIsAPathThePacksHold) {
    nlohmann::json shard = IceShard();
    shard["icon"] = "icons/ice_shard.png";
    nlohmann::json dagger = FrostDagger();
    dagger["icon"] = "icons/frost_dagger.ktx2";
    nlohmann::json missing = IceShard("gems:missing");
    missing["icon"] = "icons/nowhere.png";
    nlohmann::json jpeg = IceShard("gems:jpeg");
    jpeg["icon"] = "icons/ice_shard.jpg";
    Pack("gems", "attachments/gems.ice_shard.json", shard);
    Pack("gems", "weapons/blades.frost_dagger.json", dagger);
    Pack("gems", "attachments/gems.missing.json", missing);
    Pack("gems", "attachments/gems.jpeg.json", jpeg);
    for (const char *picture : {"icons/ice_shard.png", "icons/frost_dagger.ktx2", "icons/ice_shard.jpg"}) {
        const fs::path file = directory / "datapacks/gems" / picture;
        fs::create_directories(file.parent_path());
        std::ofstream(file) << "picture";
    }
    testing::internal::CaptureStderr();
    Order(R"("gems")");
    const std::string said = testing::internal::GetCapturedStderr();
    EXPECT_EQ(item::CustomIconPicture(item::Find("gems:ice_shard")->number), "icons/ice_shard.png");
    EXPECT_EQ(item::CustomIconPicture(item::Find("blades:frost_dagger")->number), "icons/frost_dagger.ktx2");
    EXPECT_EQ(item::CustomIconPicture(ITEM_ATTACH_ICE), "");
    EXPECT_EQ(item::Find("gems:missing"), nullptr);
    EXPECT_EQ(item::Find("gems:jpeg"), nullptr);
    EXPECT_TRUE(said.contains("icon icons/nowhere.png is in no pack")) << said;
    EXPECT_TRUE(said.contains("is not a .png or .ktx2 picture")) << said;
    // A bag item's picture draws where its cell would: a cell number of 0 or more.
    nlohmann::json bread = {{"schema_version", 2}, {"kind", "item"}, {"id", "gems:bread"}, {"icon", "icons/ice_shard.png"},
                            {"text", {{"en_gb", {{"name", "Bread"}, {"description", "Bread."}}}}}};
    Pack("gems", "custom/gems.bread.json", bread);
    Order(R"("gems")");
    EXPECT_GE(GetCommonItemInfo(item::Find("gems:bread")->number)->icon_index, 0);
}

TEST_F(ItemDocuments, AWeaponsOwnModelIsAPackGlTFForEveryPlaceOrEach) {
    nlohmann::json every = FrostDagger();
    every["model"] = "models/frost.glb";
    nlohmann::json each = FrostDagger("blades:each");
    each["model"] = {{"held", "models/frost.glb"}, {"pickup", "models/frost_lying.gltf"}, {"worn", "models/frost.glb"}};
    nlohmann::json missing = FrostDagger("blades:missing");
    missing["model"] = "models/nowhere.glb";
    nlohmann::json mds = FrostDagger("blades:mds");
    mds["model"] = "models/frost.mds";
    nlohmann::json shard = IceShard();
    shard["model"] = {{"pickup", "models/frost.glb"}, {"held", "models/frost.glb"}};
    Pack("blades", "weapons/blades.frost_dagger.json", every);
    Pack("blades", "weapons/blades.each.json", each);
    Pack("blades", "weapons/blades.missing.json", missing);
    Pack("blades", "weapons/blades.mds.json", mds);
    Pack("blades", "attachments/gems.ice_shard.json", shard);
    for (const char *file : {"models/frost.glb", "models/frost_lying.gltf", "models/frost.mds"}) {
        const fs::path at = directory / "datapacks/blades" / file;
        fs::create_directories(at.parent_path());
        std::ofstream(at) << "model";
    }
    testing::internal::CaptureStderr();
    Order(R"("blades")");
    const std::string said = testing::internal::GetCapturedStderr();
    const int frost = item::Find("blades:frost_dagger")->number;
    for (const item::ModelUse use : {item::ModelUse::Held, item::ModelUse::Menu, item::ModelUse::Pickup}) {
        EXPECT_EQ(item::PackModelOf(frost, use), "models/frost.glb");
    }
    const int split = item::Find("blades:each")->number;
    EXPECT_EQ(item::PackModelOf(split, item::ModelUse::Held), "models/frost.glb");
    EXPECT_EQ(item::PackModelOf(split, item::ModelUse::Menu), "") << "a place it doesn't name keeps its base's";
    EXPECT_EQ(item::PackModelOf(split, item::ModelUse::Pickup), "models/frost_lying.gltf");
    EXPECT_TRUE(said.contains("model.worn")) << said;
    EXPECT_EQ(item::Find("blades:missing"), nullptr);
    EXPECT_EQ(item::Find("blades:mds"), nullptr);
    EXPECT_TRUE(said.contains("model models/nowhere.glb is in no pack")) << said;
    EXPECT_TRUE(said.contains("is not a .glb or .gltf")) << said;
    const int gem = item::Find("gems:ice_shard")->number;
    EXPECT_EQ(item::PackModelOf(gem, item::ModelUse::Pickup), "models/frost.glb");
    EXPECT_EQ(item::PackModelOf(gem, item::ModelUse::Held), "") << "an attachment is only ever seen in a chest";
    EXPECT_TRUE(said.contains("model.held")) << said;
    EXPECT_EQ(item::PackModelOf(ITEM_WEAPON_DAGGER, item::ModelUse::Held), "");
}

TEST(PackItemModels, AScopeNamesTheModelTheLoadsInItTake) {
    EXPECT_FALSE(data::pack_models::ScopedItemModel());
    {
        const data::pack_models::ItemModel outer("models/frost.GLB");
        ASSERT_TRUE(data::pack_models::ScopedItemModel());
        EXPECT_EQ(data::pack_models::ScopedItemModel()->path, "models/frost") << "found as .glb or .gltf, as a pack's model is";
        {
            const data::pack_models::ItemModel none("");
            EXPECT_FALSE(data::pack_models::ScopedItemModel()) << "an empty one is the game's own model";
        }
        EXPECT_EQ(data::pack_models::ScopedItemModel()->path, "models/frost");
    }
    EXPECT_FALSE(data::pack_models::ScopedItemModel());
}

TEST_F(ItemDocuments, APatchRetailCannotReadIsRefusedWhole) {
    Pack("fixed", "item_common.patch.json", {
                                                {"schema_version", 2                                                                                                 },
                                                {"kind",           "item_common_patch"                                                                               },
                                                {"records",        {{{"item_no", ITEM_PRICKLY}, {"icon_index", 3}}, {{"item_no", ITEM_REPAIR_POWDER}, {"index", 52}}}}
    });
    Pack("range", "prices.patch.json", {
                                           {"schema_version", 2                                                                                                        },
                                           {"kind",           "prices_patch"                                                                                           },
                                           {"prices",         {{{"item_no", ITEM_PRICKLY}, {"sell_price", 1}}, {{"item_no", ITEM_REPAIR_POWDER}, {"buy_price", 40000}}}}
    });
    Pack("twice", "items.patch.json", {
                                          {"schema_version", 2                                                                                 },
                                          {"kind",           "items_patch"                                                                     },
                                          {"items",          {{{"item_no", ITEM_PRICKLY}, {"vol", 2}}, {{"item_no", ITEM_PRICKLY}, {"vol", 3}}}}
    });
    Pack("stranger", "attachments.patch.json", {
                                                   {"schema_version", 2                                                },
                                                   {"kind",           "attachments_patch"                              },
                                                   {"attachments",    {{{"item_no", ITEM_WEAPON_START}, {"attack", 1}}}}
    });
    Order(R"("fixed","range","twice","stranger")");
    EXPECT_EQ(Tables(), compiled);
}

TEST_F(ItemDocuments, EveryVanillaItemIsRegisteredWithTheTraitsItsRowsGive) {
    Order("");
    const auto all = item::All();
    ASSERT_EQ(all.size(), std::size(ComItemInfo));
    std::set<std::string> ids;
    for (const item::Def *def : all) {
        EXPECT_TRUE(item::ValidId(def->id)) << def->id;
        EXPECT_TRUE(ids.insert(def->id).second) << def->id;
        const COM_ITEM_INFO    &info = ComItemInfo[def->number - ITEM_ATTACH_START];
        const ITEM_MONEY_ENTRY &price = PriceList[def->number - ITEM_ATTACH_START];
        ASSERT_NE(def->Get<item::Sellable>(), nullptr);
        EXPECT_EQ(def->Get<item::Sellable>()->buy, price.buy_price);
        EXPECT_EQ(def->Get<item::Sellable>()->sell, price.sell_price);
        if (info.kind == ITEMKIND_ITEM && info.index >= 0 && std::cmp_less(info.index, std::size(ITEM_LIST))) {
            const ITEM_DATA &row = ITEM_LIST[info.index];
            EXPECT_EQ(def->Has<item::Consumable>(), (row.kind_flags & ITEMKINDF_CONSUMABLE) != 0) << def->id;
            EXPECT_EQ(def->Has<item::Throwable>(), (row.kind_flags & ITEMKINDF_THROWABLE) != 0) << def->id;
            EXPECT_EQ(def->Has<item::QuickSlot>(), row.stack_kind != ITEM_STACK_NEVER) << def->id;
            EXPECT_EQ(def->Has<item::Fish>(), row.sort_key == ITEM_SORT_FISH) << def->id;
            EXPECT_EQ(def->Has<item::KeyItem>(), row.sort_key == ITEM_SORT_KEY_ITEM) << def->id;
            EXPECT_EQ(def->Has<item::QuestItem>(), row.sort_key == ITEM_SORT_QUEST) << def->id;
        } else if (info.kind == ITEMKIND_WEAPON && info.index >= 0 && std::cmp_less(info.index, std::size(WeaponList))) {
            ASSERT_NE(def->Get<item::Weapon>(), nullptr) << def->id;
            EXPECT_EQ(def->Get<item::Weapon>()->owner, WeaponList[info.index].owner);
            EXPECT_EQ(def->Get<item::Weapon>()->attack, WeaponList[info.index].attack);
        } else if (info.kind == ITEMKIND_ATTACH && info.index >= 0 && std::cmp_less(info.index, std::size(AttachList))) {
            ASSERT_NE(def->Get<item::Attachment>(), nullptr) << def->id;
            EXPECT_EQ(def->Get<item::Attachment>()->attack, AttachList[info.index].attack);
        }
    }
    EXPECT_EQ(item::With<item::Bait>().size(), esa_info.size());
    EXPECT_EQ(item::Find("vanilla:bread")->number, ITEM_BREAD);
    EXPECT_EQ(item::Find("vanilla:weapon_bone_slingshot")->number, ITEM_WEAPON_BONE_SLINGSHOT);
    EXPECT_EQ(item::Find("vanilla:attach_fire")->number, ITEM_ATTACH_FIRE);
    EXPECT_TRUE(item::Find("vanilla:prickly")->Has<item::Bait>());
    // A number the decomp has not named.
    EXPECT_EQ(item::Find(86)->id, "vanilla:item_86");
}

TEST_F(ItemDocuments, APacksChangesReachTheRegistryAndLeaveWithThem) {
    auto items = Document("items.json");
    Row(items, "items", ITEM_PRICKLY)["stack_kind"] = ITEM_STACK_MULTI; // never, in retail
    auto prices = Document("prices.json");
    Row(prices, "prices", ITEM_BREAD)["buy_price"] = 1;
    Pack("bakery", "items.json", items);
    Pack("bakery", "prices.json", prices);
    Order(R"("bakery")");
    EXPECT_EQ(item::Find("vanilla:bread")->Get<item::Sellable>()->buy, 1);
    EXPECT_TRUE(item::Find("vanilla:prickly")->Has<item::QuickSlot>());

    Order("");
    EXPECT_EQ(item::Find("vanilla:bread")->Get<item::Sellable>()->buy, PriceList[ITEM_BREAD - ITEM_ATTACH_START].buy_price);
    EXPECT_FALSE(item::Find("vanilla:prickly")->Has<item::QuickSlot>());
    EXPECT_EQ(Tables(), compiled);
}

TEST_F(ItemDocuments, TheTrackedDocumentsHoldTheCompiledTables) {
    // port/gameplay/items, which the build puts in assets/gameplay and the launcher's setup writes into the data.
    const fs::path        tracked = fs::path(__FILE__).parent_path().parent_path().parent_path() / "gameplay/items";
    std::set<std::string> exported;
    for (const fs::directory_entry &entry : fs::directory_iterator(directory / "exported/gameplay/items")) {
        exported.insert(entry.path().filename().string());
    }
    std::set<std::string> files;
    for (const fs::directory_entry &entry : fs::directory_iterator(tracked)) {
        files.insert(entry.path().filename().string());
    }
    EXPECT_EQ(files, exported);
    for (const std::string &name : exported) {
        EXPECT_EQ(nlohmann::json::parse(std::ifstream(tracked / name)), Document(name)) << name;
    }
}

TEST_F(ItemDocuments, TheDatasOwnDocumentIsReadUnderThePacks) {
    const datafix::Disc disc = datafix::MakeDisc({
        {"dun/pack/maindat.pac", datafix::Pattern(64, 1)}
    });
    datafix::WriteBytes(data / "data.hd2", disc.hd2);
    datafix::WriteBytes(data / "dun/pack/maindat.pac", disc.files[0].data);
    auto prices = Document("prices.json");
    Row(prices, "prices", ITEM_PRICKLY)["buy_price"] = 20;
    fs::create_directories(data / "gameplay/items");
    std::ofstream(data / "gameplay/items/prices.json") << prices.dump();
    PathsSetDataRoot(data);
    PathsSetSaveRoot(directory / "save");
    data::DataReadIndex();
    Order("");
    EXPECT_EQ(PriceList[ITEM_PRICKLY - ITEM_ATTACH_START].buy_price, 20);

    Row(prices, "prices", ITEM_PRICKLY)["buy_price"] = 30;
    Pack("bakery", "prices.json", prices);
    Order(R"("bakery")");
    EXPECT_EQ(PriceList[ITEM_PRICKLY - ITEM_ATTACH_START].buy_price, 30);
    data::DataReadReset();
}

// A custom bag item's document, as a pack ships it.
nlohmann::json CustomItem(const std::string &id) {
    return {
        {"schema_version", 2                                                                                                                       },
        {"kind",           "item"                                                                                                                  },
        {"id",             id                                                                                                                      },
        {"sort_key",       ITEM_SORT_GOODS                                                                                                         },
        {"stack_kind",     ITEM_STACK_SINGLE                                                                                                       },
        {"buy_price",      120                                                                                                                     },
        {"sell_price",     60                                                                                                                      },
        {"icon",           56                                                                                                                      },
        {"model",          "turisao"                                                                                                               },
        {"text",           {{"en_gb", {{"name", "Rod"}, {"description", "A rod."}}}, {"fr_fr", {{"name", "Canne"}, {"description", "Une canne."}}}}}
    };
}

TEST_F(ItemDocuments, ACustomItemGetsANumberAboveRetailsAndRowsOfItsOwn) {
    Pack("rods", "custom/chronicle.rod_2.json", CustomItem("chronicle:rod_2"));
    Order(R"("rods")");
    const item::Def *rod = item::Find("chronicle:rod_2");
    ASSERT_NE(rod, nullptr);
    EXPECT_EQ(rod->number, item::kCustomFirst);
    EXPECT_EQ(item::Find(item::kCustomFirst), rod);
    ASSERT_NE(rod->Get<item::Sellable>(), nullptr);
    EXPECT_EQ(rod->Get<item::Sellable>()->buy, 120);
    ASSERT_NE(rod->Get<item::QuickSlot>(), nullptr);

    const COM_ITEM_INFO *info = GetCommonItemInfo(rod->number);
    ASSERT_NE(info, nullptr);
    EXPECT_EQ(info->kind, ITEMKIND_ITEM);
    EXPECT_EQ(info->icon_index, 56);
    EXPECT_EQ(info->msg, rod->number);
    ASSERT_NE(GetItemData(rod->number), nullptr);
    EXPECT_EQ(GetItemData(rod->number)->sort_key, ITEM_SORT_GOODS);
    EXPECT_STREQ(item::CustomModel(rod->number), "turisao");
    EXPECT_EQ(item::CustomText(rod->number, "fr_fr")->name, "Canne");
    EXPECT_EQ(item::CustomText(rod->number, "de_de")->name, "Rod");
    EXPECT_EQ(GetCommonItemInfo(rod->number + 1), nullptr);

    Order("");
    EXPECT_EQ(item::Find("chronicle:rod_2"), nullptr);
    EXPECT_EQ(GetCommonItemInfo(item::kCustomFirst), nullptr);
    EXPECT_EQ(Tables(), compiled);
}

TEST_F(ItemDocuments, ACustomItemsNameAndDescriptionAnswerTheGamesLookups) {
    Pack("rods", "custom/chronicle.rod_2.json", CustomItem("chronicle:rod_2"));
    Order(R"("rods")");
    const int number = item::kCustomFirst;
    const int language = LanguageCode;
    LanguageCode = 3; // fr_fr

    // Names come from the system messages, descriptions from the menus' own; the files' own messages win.
    text::GameTextFile system;
    system.Set(1, "System");
    text::GameTextFile menu;
    menu.Set(number + 500, "Retail's");
    ClsMes mes;
    mes.SetBuff(menu.Data());
    mes.SetBuff_system(system.Data());
    EXPECT_EQ(text::GameTextDecode(mes.GetTextLineDataTop_system(number + 100)), "Canne");
    EXPECT_EQ(text::GameTextDecode(mes.GetTextLineDataTop(number + 500)), "Retail's");
    menu.Set(1, "Menu");
    mes.SetBuff(menu.Data());
    EXPECT_EQ(mes.GetTextLineDataTop(number + 500 + 1), nullptr);
    EXPECT_EQ(text::GameTextDecode(item::CustomMessage(number + 500, false)), "Une canne.");
    LanguageCode = 4; // de_de, which the item has no text for
    EXPECT_EQ(text::GameTextDecode(mes.GetTextLineDataTop_system(number + 100)), "Rod");
    EXPECT_EQ(mes.GetTextLineDataTop_system(number + 101), nullptr);
    LanguageCode = language;

    char model[64] = {};
    char texture[64] = {};
    BtGetItemNamePath(model, texture, number);
    EXPECT_STREQ(model, "dun/item/main_data/turisao.mds");
    EXPECT_STREQ(item::ModelName(ITEM_PRICKLY), ITEM_NAME_TBL_NEW[ITEM_PRICKLY - ITEM_ATTACH_START]);
    EXPECT_EQ(item::ModelName(ITEM_WEAPON_START + 1), nullptr);
}

alignas(64) CSaveData g_custom_save;

TEST_F(ItemDocuments, ACustomItemIsABagItemWhereRetailTellsKindsByNumber) {
    Pack("rods", "custom/chronicle.rod_2.json", CustomItem("chronicle:rod_2"));
    Order(R"("rods")");
    const int number = item::kCustomFirst;
    EXPECT_EQ(item::KindOf(number), item::Kind::Item);
    EXPECT_EQ(item::KindOf(number + 1), item::Kind::None);
    EXPECT_EQ(item::KindOf(0), item::Kind::None);
    EXPECT_EQ(item::KindOf(ITEM_ATTACH_PERIDOT), item::Kind::Attachment);
    EXPECT_EQ(item::KindOf(ITEM_PRICKLY), item::Kind::Item);
    EXPECT_EQ(item::KindOf(ITEM_WEAPON_START), item::Kind::Weapon);
    // Retail takes anything from ITEM_WEAPON_START up for a weapon; below the custom numbers it still does.
    EXPECT_EQ(item::KindOf(ITEM_WEAPON_END), item::Kind::Weapon);

    // Picked up in a dungeon, it goes into the bag; retail took it for a weapon and read past WeaponList.
    g_custom_save.Initialize();
    CDngStatusData &status = *g_custom_save.GetDngStatus();
    const int       slot = status.GetItem(number, 0);
    ASSERT_GE(slot, 0);
    EXPECT_EQ(status.item_pack.item[slot], number);
    EXPECT_EQ(status.SearchItemIndexNo(number), slot);
}

nlohmann::json KeptFish(const std::string &id) {
    nlohmann::json fish = CustomItem(id);
    fish["state"] = {
        {"size", 31.5}
    };
    fish["state_version"] = 1;
    return fish;
}

TEST_F(ItemDocuments, ACopyWithStateTravelsUnderAHandleThatAnswersAsItsItem) {
    item::ClearCopies();
    Pack("fish", "custom/chronicle.rod_2.json", CustomItem("chronicle:rod_2"));
    Pack("fish", "custom/chronicle.bass.json", KeptFish("chronicle:bass"));
    Order(R"("fish")");
    const item::Def *bass = item::Find("chronicle:bass");
    const item::Def *rod = item::Find("chronicle:rod_2");
    ASSERT_NE(bass, nullptr);
    ASSERT_NE(rod, nullptr);
    EXPECT_EQ(bass->state_version, 1);
    EXPECT_EQ(item::NewCopy(*rod), -1);

    const int first = item::NewCopy(*bass);
    const int second = item::NewCopy(*bass);
    EXPECT_EQ(first, item::kHandleFirst);
    EXPECT_EQ(second, item::kHandleFirst + 1);
    ASSERT_NE(item::FindCopy(first), nullptr);
    EXPECT_EQ(item::FindCopy(first)->state.at("size"), 31.5);
    EXPECT_NE(item::FindCopy(first)->instance, item::FindCopy(second)->instance);
    item::FindCopy(second)->state["size"] = 40.0;
    EXPECT_EQ(item::FindCopy(first)->state.at("size"), 31.5);

    // Retail's lookups see the item behind the handle.
    EXPECT_EQ(item::Definition(first), bass->number);
    EXPECT_EQ(item::KindOf(first), item::Kind::Item);
    EXPECT_EQ(GetCommonItemInfo(first), GetCommonItemInfo(bass->number));
    EXPECT_EQ(GetItemData(first), GetItemData(bass->number));
    EXPECT_EQ(text::GameTextDecode(item::CustomMessage(first + 100, true)), "Rod");
    EXPECT_EQ(item::Definition(first + 2), -1);
    EXPECT_EQ(item::KindOf(first + 2), item::Kind::None);

    // A copy that left every slot gives its handle back, to be used again.
    g_custom_save.Initialize();
    SaveData = &g_custom_save;
    CDngStatusData &status = *g_custom_save.GetDngStatus();
    ASSERT_GE(status.GetItem(second, 0), 0);
    item::ReclaimHeldCopies();
    EXPECT_EQ(item::FindCopy(first), nullptr);
    ASSERT_NE(item::FindCopy(second), nullptr);
    EXPECT_EQ(item::NewCopy(*bass), first);
    EXPECT_EQ(item::CopyCount(), 2);

    // A copy whose item is gone keeps its ID and state, and is nothing to retail's code.
    Order("");
    EXPECT_EQ(item::Definition(second), -1);
    EXPECT_EQ(item::KindOf(second), item::Kind::None);
    EXPECT_EQ(GetCommonItemInfo(second), nullptr);
    EXPECT_EQ(item::FindCopy(second)->id, "chronicle:bass");
    Order(R"("fish")");
    EXPECT_EQ(item::Definition(second), item::Find("chronicle:bass")->number);
    EXPECT_EQ(item::FindCopy(second)->state.at("size"), 40.0);
    SaveData = nullptr;
}

TEST_F(ItemDocuments, ACopyKeptInASaveComesBackUnderAFreeHandle) {
    item::ClearCopies(7);
    const int handle = item::RestoreCopy("chronicle:bass", 3, {
                                                                  {"size", 12.0}
    },
                                         1);
    EXPECT_EQ(handle, item::kHandleFirst);
    EXPECT_EQ(item::FindCopy(handle)->instance, 3U);
    EXPECT_EQ(item::FindCopy(handle)->number, -1);
    EXPECT_EQ(item::NextInstance(), 7U);
    Pack("fish", "custom/chronicle.bass.json", KeptFish("chronicle:bass"));
    Order(R"("fish")");
    EXPECT_EQ(item::Definition(handle), item::Find("chronicle:bass")->number);
    const int made = item::NewCopy(*item::Find("chronicle:bass"));
    EXPECT_EQ(item::FindCopy(made)->instance, 7U);
    EXPECT_EQ(item::NextInstance(), 8U);
}

TEST_F(ItemDocuments, StateThatIsNotNumbersIsRefused) {
    nlohmann::json fish = KeptFish("chronicle:bass");
    fish["state"] = {
        {"species", "bass"}
    };
    Pack("fish", "custom/chronicle.bass.json", fish);
    Order(R"("fish")");
    EXPECT_EQ(item::Find("chronicle:bass"), nullptr);
}

TEST_F(ItemDocuments, CustomItemsFromEveryPackAreHeardAndNumberedByID) {
    Pack("first", "custom/chronicle.rod_3.json", CustomItem("chronicle:rod_3"));
    Pack("second", "custom/chronicle.rod_2.json", CustomItem("chronicle:rod_2"));
    auto changed = CustomItem("chronicle:rod_3");
    changed["buy_price"] = 999;
    Pack("second", "custom/chronicle.rod_3.json", changed);
    Order(R"("first", "second")");
    ASSERT_NE(item::Find("chronicle:rod_2"), nullptr);
    ASSERT_NE(item::Find("chronicle:rod_3"), nullptr);
    EXPECT_EQ(item::Find("chronicle:rod_2")->number, item::kCustomFirst);
    EXPECT_EQ(item::Find("chronicle:rod_3")->number, item::kCustomFirst + 1);
    EXPECT_EQ(item::Find("chronicle:rod_3")->Get<item::Sellable>()->buy, 999);
}

TEST_F(ItemDocuments, ACustomItemThatCannotBeReadIsLeftOutAndTold) {
    Pack("bad", "custom/chronicle.wrong_name.json", CustomItem("chronicle:rod_2"));
    Pack("bad", "custom/vanilla.bread.json", CustomItem("vanilla:bread"));
    auto price = CustomItem("chronicle:pricey");
    price["buy_price"] = 1 << 20;
    Pack("bad", "custom/chronicle.pricey.json", price);
    testing::internal::CaptureStderr();
    Order(R"("bad")");
    const std::string told = testing::internal::GetCapturedStderr();
    EXPECT_EQ(item::Find("chronicle:rod_2"), nullptr);
    EXPECT_EQ(item::Find("chronicle:pricey"), nullptr);
    EXPECT_EQ(item::Find("vanilla:bread")->number, ITEM_BREAD);
    EXPECT_NE(told.find("chronicle.wrong_name.json"), std::string::npos) << told;
    EXPECT_NE(told.find("vanilla namespace"), std::string::npos) << told;
    EXPECT_NE(told.find("buy_price"), std::string::npos) << told;
}

TEST_F(ItemDocuments, ACustomItemsBaitAndFieldsItDoesNotReadAreTold) {
    auto lure = CustomItem("chronicle:lure");
    lure["bait"] = {
        {"radius",           40.0},
        {"lure",             true},
        {"default_affinity", 0.5 },
        {"uses",             0   }
    };
    lure["colour"] = "red";
    lure["rod"] = {
        {"spring", 77.0},
        {"lure",   20.0},
        {"reach",  3.0 }
    };
    Pack("lures", "custom/chronicle.lure.json", lure);
    testing::internal::CaptureStderr();
    Order(R"("lures")");
    const std::string told = testing::internal::GetCapturedStderr();
    const item::Bait *bait = item::Find("chronicle:lure")->Get<item::Bait>();
    ASSERT_NE(bait, nullptr);
    EXPECT_TRUE(bait->lure);
    EXPECT_EQ(bait->default_affinity, 0.5f);
    const item::Rod *rod = item::Find("chronicle:lure")->Get<item::Rod>();
    ASSERT_NE(rod, nullptr);
    EXPECT_EQ(rod->spring, 77.0f);
    EXPECT_EQ(rod->lure, 20.0f);
    EXPECT_EQ(rod->heft, item::Rod{}.heft); // left out: retail's
    EXPECT_NE(told.find("fields this version does not read: bait.uses, colour, rod.reach"), std::string::npos) << told;
}

TEST_F(ItemDocuments, ACustomItemInTheDataIsReadUnderThePacks) {
    const datafix::Disc disc = datafix::MakeDisc({
        {"dun/pack/maindat.pac", datafix::Pattern(64, 1)}
    });
    datafix::WriteBytes(data / "data.hd2", disc.hd2);
    datafix::WriteBytes(data / "dun/pack/maindat.pac", disc.files[0].data);
    fs::create_directories(data / "gameplay/items/custom");
    std::ofstream(data / "gameplay/items/custom/chronicle.rod_2.json") << CustomItem("chronicle:rod_2").dump();
    PathsSetDataRoot(data);
    PathsSetSaveRoot(directory / "save");
    data::DataReadIndex();
    Order("");
    ASSERT_NE(item::Find("chronicle:rod_2"), nullptr);
    EXPECT_EQ(item::Find("chronicle:rod_2")->Get<item::Sellable>()->buy, 120);

    auto changed = CustomItem("chronicle:rod_2");
    changed["buy_price"] = 7;
    Pack("cheap", "custom/chronicle.rod_2.json", changed);
    Order(R"("cheap")");
    EXPECT_EQ(item::Find("chronicle:rod_2")->Get<item::Sellable>()->buy, 7);
    data::DataReadReset();
}

} // namespace

} // namespace dc::test
