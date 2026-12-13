// nlohmann/json before the game headers, whose one-letter macros it cannot stand.
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <format>
#include <fstream>
#include <string>

#include "crowns.hpp"
#include "platform/datapacks.hpp"
#include "platform/native_config.hpp"
#include "tests/platform_fixture.hpp"
#include "world/vegetation.hpp"

// The vegetation document (world/vegetation.hpp): its crowns' rules handed to game::crowns, a bad document refused whole.
namespace dc::test {

using namespace dc::platform;
namespace vegetation = dc::world::vegetation;
namespace crowns = dc::game::crowns;

namespace {

namespace fs = std::filesystem;

class WorldVegetation : public ::testing::Test {
protected:
    fs::path directory = fs::canonical(fs::temp_directory_path()) / std::format("dc_world_vegetation_{}", ProcessId());
    fs::path data = directory / "data";

    void SetUp() override {
        fs::remove_all(directory);
        fs::create_directories(data);
    }

    void TearDown() override {
        datapacks::Clear();
        vegetation::Load();
        fs::remove_all(directory);
    }

    void Use(const nlohmann::json &crown_rows) const {
        const fs::path file = directory / "datapacks/test/gameplay/visuals/vegetation.json";
        fs::create_directories(file.parent_path());
        const nlohmann::json document = {
            {"schema_version", native_config::kBaseVersion},
            {"kind",           "vegetation"               },
            {"crowns",         crown_rows                 }
        };
        std::ofstream(file) << document.dump();
        std::ofstream(directory / "datapacks/datapacks.json") << R"({"schema_version":1,"load_order":["test"]})";
        datapacks::Load(data, {});
        vegetation::Load();
    }
};

nlohmann::json Crown(const std::string &picture, const nlohmann::json &region) {
    return {{"picture", picture}, {"region", region}, {"model", "vegetation/broadleaf/crown.gltf"}};
}

} // namespace

TEST_F(WorldVegetation, WithoutADocumentTheCrownsAreTheGames) {
    datapacks::Clear();
    vegetation::Load();
    EXPECT_TRUE(crowns::Rules().empty());
}

TEST_F(WorldVegetation, ADocumentNamesCrowns) {
    Use(nlohmann::json::array({Crown("textures/atlas", {0.5, 0.0, 1.0, 0.5}), Crown("textures/atlas", {0.0, 0.5, 0.5, 1.0})}));
    const auto rules = crowns::Rules();
    ASSERT_EQ(rules.size(), 2u);
    EXPECT_EQ(rules[0].picture, "textures/atlas");
    EXPECT_FLOAT_EQ(rules[0].region[0], 0.5f);
    EXPECT_FLOAT_EQ(rules[1].region[3], 1.0f);
    EXPECT_EQ(rules[1].model, "vegetation/broadleaf/crown.gltf");
}

// A strand's rule: each of its cards a plant of its own (each_card), false where left out; anything but true or false refused.
TEST_F(WorldVegetation, ARuleMayLayItsModelAlongEachCard) {
    nlohmann::json strand = Crown("textures/atlas", {0.5, 0.0, 1.0, 0.5});
    strand["each_card"] = true;
    Use(nlohmann::json::array({strand, Crown("textures/atlas", {0.0, 0.5, 0.5, 1.0})}));
    auto rules = crowns::Rules();
    ASSERT_EQ(rules.size(), 2u);
    EXPECT_TRUE(rules[0].each_card);
    EXPECT_FALSE(rules[1].each_card) << "false where left out";
    strand["each_card"] = "yes";
    Use(nlohmann::json::array({strand}));
    EXPECT_TRUE(crowns::Rules().empty()) << "not true or false";
}

// A fence's rule: each of its parts a pole (poles), false where left out; not with each_card.
TEST_F(WorldVegetation, ARuleMayLayItsModelAlongEachPart) {
    nlohmann::json fence = Crown("textures/atlas", {0.5, 0.0, 1.0, 0.5});
    fence["poles"] = true;
    Use(nlohmann::json::array({fence, Crown("textures/atlas", {0.0, 0.5, 0.5, 1.0})}));
    auto rules = crowns::Rules();
    ASSERT_EQ(rules.size(), 2u);
    EXPECT_TRUE(rules[0].poles);
    EXPECT_FALSE(rules[1].poles) << "false where left out";
    fence["each_card"] = true;
    Use(nlohmann::json::array({fence}));
    EXPECT_TRUE(crowns::Rules().empty()) << "each_card or poles, not both";
}

// A tree's bark's rule: each of its parts a round trunk (trunk), false where left out; not with poles or each_card.
TEST_F(WorldVegetation, ARuleMayRoundEachPartIntoATrunk) {
    nlohmann::json bark = Crown("textures/atlas", {0.5, 0.0, 1.0, 0.5});
    bark["trunk"] = true;
    Use(nlohmann::json::array({bark, Crown("textures/atlas", {0.0, 0.5, 0.5, 1.0})}));
    auto rules = crowns::Rules();
    ASSERT_EQ(rules.size(), 2u);
    EXPECT_TRUE(rules[0].trunk);
    EXPECT_FALSE(rules[1].trunk) << "false where left out";
    bark["poles"] = true;
    Use(nlohmann::json::array({bark}));
    EXPECT_TRUE(crowns::Rules().empty()) << "trunk or poles, not both";
    bark.erase("poles");
    bark["each_card"] = true;
    Use(nlohmann::json::array({bark}));
    EXPECT_TRUE(crowns::Rules().empty()) << "trunk or each_card, not both";
}

// A pile's rule: each of its parts a finer rock (rock), false where left out; one kind of rule only.
TEST_F(WorldVegetation, ARuleMayMakeEachPartAFinerRock) {
    nlohmann::json pile = Crown("textures/atlas", {0.0, 0.0, 0.5, 0.5});
    pile["rock"] = true;
    Use(nlohmann::json::array({pile, Crown("textures/atlas", {0.5, 0.5, 1.0, 1.0})}));
    auto rules = crowns::Rules();
    ASSERT_EQ(rules.size(), 2u);
    EXPECT_TRUE(rules[0].rock);
    EXPECT_FALSE(rules[1].rock) << "false where left out";
    pile["trunk"] = true;
    Use(nlohmann::json::array({pile}));
    EXPECT_TRUE(crowns::Rules().empty()) << "rock or trunk, not both";
}

TEST_F(WorldVegetation, ABarkRuleMayNameWhereItsMossIs) {
    nlohmann::json trunks = Crown("textures/atlas", {0.0, 0.0, 0.5, 0.5});
    trunks["bark"] = true;
    trunks["moss"] = {{"way", "u"}, {"thick", 0.25}, {"edge", 0.4}};
    nlohmann::json bare = Crown("textures/atlas", {0.5, 0.5, 1.0, 1.0});
    bare["bark"] = true;
    Use(nlohmann::json::array({trunks, bare}));
    auto rules = crowns::Rules();
    ASSERT_EQ(rules.size(), 2u);
    EXPECT_TRUE(rules[0].bark);
    ASSERT_TRUE(rules[0].moss.has_value());
    EXPECT_TRUE(rules[0].moss->way_u);
    EXPECT_FLOAT_EQ(rules[0].moss->thick, 0.25f);
    EXPECT_FLOAT_EQ(rules[0].moss->edge, 0.4f);
    EXPECT_TRUE(rules[1].bark);
    EXPECT_FALSE(rules[1].moss.has_value()) << "none where left out";
    nlohmann::json rock = trunks;
    rock["rock"] = true;
    Use(nlohmann::json::array({rock}));
    EXPECT_TRUE(crowns::Rules().empty()) << "bark or rock, not both";
    nlohmann::json not_bark = Crown("textures/atlas", {0.0, 0.0, 0.5, 0.5});
    not_bark["moss"] = trunks["moss"];
    Use(nlohmann::json::array({not_bark}));
    EXPECT_TRUE(crowns::Rules().empty()) << "moss is a bark rule's";
    nlohmann::json same = trunks;
    same["moss"]["edge"] = 0.25;
    Use(nlohmann::json::array({same}));
    EXPECT_TRUE(crowns::Rules().empty()) << "thick and edge apart";
    nlohmann::json sideways = trunks;
    sideways["moss"]["way"] = "w";
    Use(nlohmann::json::array({sideways}));
    EXPECT_TRUE(crowns::Rules().empty()) << "its way u or v";
}

TEST_F(WorldVegetation, AnOvergrownRuleKeepsTheGamesPartsAndLaysMossOnThem) {
    nlohmann::json sign = Crown("textures/atlas", {0.0, 0.0, 0.5, 0.5});
    sign["overgrown"] = true;
    Use(nlohmann::json::array({sign, Crown("textures/atlas", {0.5, 0.5, 1.0, 1.0})}));
    auto rules = crowns::Rules();
    ASSERT_EQ(rules.size(), 2u);
    EXPECT_TRUE(rules[0].overgrown);
    EXPECT_FALSE(rules[1].overgrown) << "false where left out";
    sign["each_card"] = true;
    Use(nlohmann::json::array({sign}));
    EXPECT_TRUE(crowns::Rules().empty()) << "overgrown or each_card, not both";
}

TEST_F(WorldVegetation, AMatRuleIsItsOwnKind) {
    nlohmann::json mats = Crown("textures/atlas", {0.0, 0.0, 0.5, 0.5});
    mats["mat"] = true;
    Use(nlohmann::json::array({mats, Crown("textures/atlas", {0.5, 0.5, 1.0, 1.0})}));
    auto rules = crowns::Rules();
    ASSERT_EQ(rules.size(), 2u);
    EXPECT_TRUE(rules[0].mat);
    EXPECT_FALSE(rules[1].mat) << "false where left out";
    mats["overgrown"] = true;
    Use(nlohmann::json::array({mats}));
    EXPECT_TRUE(crowns::Rules().empty()) << "mat or overgrown, not both";
}

// A palm's crown rule may group its plants by their corners (by_corners), false where left out; a crown's, not with only_joining nor another
// kind.
TEST_F(WorldVegetation, ACrownRuleMayGroupItsPlantsByTheirCorners) {
    nlohmann::json palm = Crown("textures/atlas", {0.0, 0.0, 0.5, 0.5});
    palm["by_corners"] = true;
    Use(nlohmann::json::array({palm, Crown("textures/atlas", {0.5, 0.5, 1.0, 1.0})}));
    auto rules = crowns::Rules();
    ASSERT_EQ(rules.size(), 2u);
    EXPECT_TRUE(rules[0].by_corners);
    EXPECT_FALSE(rules[1].by_corners) << "false where left out";
    for (const char *other : {"only_joining", "trunk", "each_card"}) {
        nlohmann::json both = palm;
        both[other] = true;
        Use(nlohmann::json::array({both}));
        EXPECT_TRUE(crowns::Rules().empty()) << "by_corners and " << other;
    }
}

TEST_F(WorldVegetation, AFringeRuleIsItsOwnKind) {
    nlohmann::json grass = Crown("textures/atlas", {0.0, 0.5, 1.0, 1.0});
    grass["fringe"] = true;
    Use(nlohmann::json::array({grass, Crown("textures/atlas", {0.0, 0.0, 0.5, 0.5})}));
    auto rules = crowns::Rules();
    ASSERT_EQ(rules.size(), 2u);
    EXPECT_TRUE(rules[0].fringe);
    EXPECT_FALSE(rules[1].fringe) << "false where left out";
    grass["mat"] = true;
    Use(nlohmann::json::array({grass}));
    EXPECT_TRUE(crowns::Rules().empty()) << "fringe or mat, not both";
}

TEST_F(WorldVegetation, ABadRegionOrOverlappingRegionsAreRefusedWhole) {
    Use(nlohmann::json::array({Crown("textures/atlas", {0.5, 0.0, 0.4, 0.5})}));
    EXPECT_TRUE(crowns::Rules().empty()) << "its corners out of order";
    Use(nlohmann::json::array({Crown("textures/atlas", {0.5, 0.0, 1.2, 0.5})}));
    EXPECT_TRUE(crowns::Rules().empty()) << "past the picture";
    Use(nlohmann::json::array({Crown("textures/atlas", {0.5, 0.0, 1.0, 0.5}), Crown("textures/atlas", {0.6, 0.1, 0.9, 0.4})}));
    EXPECT_TRUE(crowns::Rules().empty()) << "two crowns' regions overlap";
    Use(nlohmann::json::array({Crown("textures/atlas", {0.5, 0.0, 1.0}), Crown("textures/other", {0.0, 0.0, 1.0, 1.0})}));
    EXPECT_TRUE(crowns::Rules().empty()) << "three numbers";
}

} // namespace dc::test
