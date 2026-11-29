// nlohmann/json before the game headers, whose one-letter macros it cannot stand.
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <format>
#include <fstream>
#include <string>

#include "battlemenu.hpp"
#include "btitem.hpp"
#include "dun/gameloop.hpp"
#include "dungeon/rules.hpp"
#include "hitvalue.hpp"
#include "item/host.hpp"
#include "itembombeffect.hpp"
#include "itemdata.hpp"
#include "menu_dungeon.hpp"
#include "menu_inventory.hpp"
#include "menu_misc.hpp"
#include "menu_save.hpp"
#include "platform/datapacks.hpp"
#include "qol/features.hpp"
#include "savedata.hpp"
#include "tests/platform_fixture.hpp"
#include "userstatus.hpp"

namespace dc::test {

using namespace dc::game;
using namespace dc::platform;

namespace {

namespace fs = std::filesystem;

// The packs the game ships, as the repository holds them.
const fs::path kShipped = fs::path(__FILE__).parent_path().parent_path().parent_path() / "datapacks";

// A data folder with a datapacks folder beside it.
class QolFeatures : public ::testing::Test {
protected:
    fs::path directory = fs::canonical(fs::temp_directory_path()) / std::format("dc_qol_{}", ProcessId());
    fs::path data = directory / "data";

    void SetUp() override {
        fs::remove_all(directory);
        fs::create_directories(data);
    }

    void TearDown() override {
        datapacks::Clear();
        item::Load();
        qol::Load();
        dungeon::LoadRules();
        item::Clear();
        fs::remove_all(directory);
    }

    void Features(const std::string &pack, const nlohmann::json &document) const {
        const fs::path file = directory / "datapacks" / pack / "gameplay/qol/features.json";
        fs::create_directories(file.parent_path());
        std::ofstream(file) << document.dump();
    }

    void Order(const std::string &packs) const {
        fs::create_directories(directory / "datapacks");
        std::ofstream(directory / "datapacks/datapacks.json") << R"({"schema_version":1,"load_order":[)" + packs + "]}";
        datapacks::Load(data, kShipped);
        item::Load();
        qol::Load();
        dungeon::LoadRules();
    }
};

TEST_F(QolFeatures, WithoutThePackEveryChangeIsOffAsRetailPlays) {
    Order("");
    EXPECT_FALSE(qol::Get().party_pool_restoration);
    EXPECT_FALSE(qol::Get().inventory_auto_repair);
    EXPECT_FALSE(qol::Get().steady_favourite_food);
    EXPECT_EQ(GetItemData(ITEM_REPAIR_POWDER)->stack_kind, ITEM_STACK_NEVER);
    EXPECT_FALSE(dungeon::GetRules().key_item_filter);
    EXPECT_FALSE(dungeon::GetRules().auto_open_locked_doors);
}

TEST_F(QolFeatures, TheShippedPackTurnsEveryChangeOn) {
    Order(R"("qol")");
    EXPECT_TRUE(qol::Get().party_pool_restoration);
    EXPECT_TRUE(qol::Get().inventory_auto_repair);
    EXPECT_TRUE(qol::Get().steady_favourite_food);
    EXPECT_EQ(GetItemData(ITEM_REPAIR_POWDER)->stack_kind, ITEM_STACK_MULTI);
    EXPECT_TRUE(dungeon::GetRules().key_item_filter);
    EXPECT_TRUE(dungeon::GetRules().auto_open_locked_doors);
}

TEST_F(QolFeatures, APlayersCopyTurnsOneOff) {
    Features("qol", {
                        {"schema_version",         2             },
                        {"kind",                   "qol_features"},
                        {"party_pool_restoration", false         },
                        {"inventory_auto_repair",  true          },
    });
    Order(R"("qol")");
    EXPECT_FALSE(qol::Get().party_pool_restoration);
    EXPECT_TRUE(qol::Get().inventory_auto_repair);
}

TEST_F(QolFeatures, ADocumentThatCannotBeReadLeavesEveryChangeOff) {
    Features("broken", {
                           {"schema_version",         2             },
                           {"kind",                   "qol_features"},
                           {"party_pool_restoration", "yes"         },
    });
    Order(R"("broken")");
    EXPECT_FALSE(qol::Get().party_pool_restoration);
    EXPECT_FALSE(qol::Get().inventory_auto_repair);
}

// A party in a dungeon: Toan with his equipped weapon in slot 0.
class QolParty : public QolFeatures {
protected:
    alignas(64) static inline CSaveData save;
    WEAPON_HAVE  now_weapon{};
    CSaveData   *saved_data = nullptr;
    CUserStatus *saved_status = nullptr;
    WEAPON_HAVE *saved_weapon = nullptr;

    void SetUp() override {
        QolFeatures::SetUp();
        saved_data = SaveData;
        saved_status = UserStatus;
        saved_weapon = NowWeaponHave;
        save.Initialize();
        SaveData = &save;
        UserStatus = save.GetDngStatus();
        NowWeaponHave = &now_weapon;
        UserStatus->party_size = 1;
        UserStatus->cur_chara = 0;
        UserStatus->equipped_weapon_slot[0] = 0;
    }

    void TearDown() override {
        SaveData = saved_data;
        UserStatus = saved_status;
        NowWeaponHave = saved_weapon;
        QolFeatures::TearDown();
    }

    WEAPON_HAVE &Weapon() const { return UserStatus->chara_weapons[0][0]; }
};

TEST_F(QolParty, RepairPowderInAQuickSlotMendsAWornWeapon) {
    WepDataListToHaveCopy(ITEM_WEAPON_DAGGER, &Weapon());
    Weapon().durability_f = 5.0f;
    UserStatus->item_pack.quick_item_slot[0] = ITEM_REPAIR_POWDER;
    EXPECT_EQ(checkItemUsed(0), 1);
    RepairEquippedWeapon(UserStatus);
    EXPECT_EQ(Weapon().durability_f, static_cast<float>(Weapon().durability));
    // Whole, it would do nothing, so it is not spent.
    EXPECT_EQ(checkItemUsed(0), 0);
}

TEST_F(QolParty, RepairPowderBringsTheBrokenStartingWeaponBack) {
    const int broken = GetDefaultWeaponNo(0);
    WepDataListToHaveCopy(broken, &Weapon());
    Weapon().durability_f = 0.0f;
    RepairEquippedWeapon(UserStatus);
    EXPECT_EQ(Weapon().item_no, broken + 1);
}

TEST_F(QolParty, AnAutoRepairPowderInTheBagSavesABreakingWeaponOnlyWithThePack) {
    auto wear_out = [this] {
        WepDataListToHaveCopy(ITEM_WEAPON_DAGGER, &Weapon());
        Weapon().durability_f = 0.01f;
        now_weapon = Weapon();
        UserStatus->item_pack.item[0] = ITEM_AUTO_REPAIR_POWDER;
        UserStatus->item_pack.num = 1;
        BattleSubWeaponDmg(10.0f, 0);
    };

    Order("");
    wear_out();
    EXPECT_EQ(UserStatus->item_pack.item[0], ITEM_AUTO_REPAIR_POWDER);

    Order(R"("qol")");
    wear_out();
    EXPECT_EQ(UserStatus->item_pack.item[0], -1);
    EXPECT_EQ(Weapon().item_no, ITEM_WEAPON_DAGGER);
    EXPECT_EQ(Weapon().durability_f, static_cast<float>(Weapon().durability));
}

// A character a floor calls before they've joined (the debug floor select) has slot -1, which, read as a slot, is the last of the
// character before them. Hitting, repairing and the powder's check leave that weapon be.
TEST_F(QolParty, ACharacterWithNoWeaponEquippedWearsAndMendsNoOnesWeapon) {
    WEAPON_HAVE &before_theirs = UserStatus->chara_weapons[0][10]; // eleven slots a character
    WepDataListToHaveCopy(ITEM_WEAPON_DAGGER, &before_theirs);
    before_theirs.durability_f = 5.0f;
    UserStatus->cur_chara = 1;
    UserStatus->equipped_weapon_slot[1] = -1;
    UserStatus->item_pack.quick_item_slot[0] = ITEM_REPAIR_POWDER;

    EXPECT_EQ(EquippedWeapon(1), nullptr);
    EXPECT_EQ(checkItemUsed(0), 0);
    RepairEquippedWeapon(UserStatus);
    EXPECT_EQ(BattleSubWeaponDmg(10.0f, 0), 0);
    EXPECT_EQ(before_theirs.durability_f, 5.0f);
    EXPECT_EQ(before_theirs.item_no, ITEM_WEAPON_DAGGER);

    // They fight with their starting weapon, as they'd hold on joining, and it gains nothing.
    const int starting = GetDefaultWeaponNo(1) + 1;
    EXPECT_EQ(HeldWeaponNo(*UserStatus, 1), starting);
    WEAPON_HAVE fighting{};
    SetWeaponAttachStatus(&fighting);
    EXPECT_EQ(fighting.item_no, starting);
    EXPECT_EQ(static_cast<CDngStatusData *>(UserStatus)->CheckDefaultWeapon(1), 0);
}

TEST_F(QolParty, AFavouriteFoodGivesRangedFightersTheLeastAndMeleeTheMostOnlyWithThePack) {
    // Each character's own treat, from the Fluffy Doughnut on, adds 5 to 7 defense.
    auto eat = [](int chara) {
        UserStatus->defense[chara] = 10;
        EXPECT_EQ(ItemUseFunc(UserStatus, ITEM_FLUFFY_DOUGHNUT + chara, chara, ITEM_USE_ON_CHARA, nullptr), 1);
        return UserStatus->defense[chara] - 10;
    };
    UserStatus->party_size = 6;

    Order("");
    for (int chara = 0; chara < 6; chara++) {
        const int added = eat(chara);
        EXPECT_GE(added, 5);
        EXPECT_LE(added, 7);
    }

    Order(R"("qol")");
    EXPECT_EQ(eat(CHARA_TOAN), 7);
    EXPECT_EQ(eat(CHARA_XIAO), 5);
    EXPECT_EQ(eat(CHARA_GORO), 7);
    EXPECT_EQ(eat(CHARA_RUBY), 5);
    EXPECT_EQ(eat(CHARA_UNGAGA), 7);
    EXPECT_EQ(eat(CHARA_OSMOND), 5);
}

TEST_F(QolFeatures, TheExportIsEveryChangeOff) {
    ASSERT_TRUE(qol::Export(directory / "exported"));
    const auto document = nlohmann::json::parse(std::ifstream(directory / "exported/gameplay/qol/features.json"));
    EXPECT_EQ(document["kind"], "qol_features");
    EXPECT_EQ(document["party_pool_restoration"], false);
    EXPECT_EQ(document["inventory_auto_repair"], false);
    EXPECT_EQ(document["steady_favourite_food"], false);
}

} // namespace

} // namespace dc::test
