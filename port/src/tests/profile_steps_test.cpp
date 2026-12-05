#include <gtest/gtest.h>

#include <optional>
#include <string>

#include "chararead.hpp"
#include "clothread.hpp"
#include "data/model_index.hpp"
#include "data/profiles.hpp"
#include "textureanime.hpp"

namespace dc::test {

namespace {

std::string ConfigurationDiffers(const std::string &disc, const std::string &profile) {
    return game::ConfigurationDiffers(disc.data(), static_cast<int>(disc.size()), profile);
}

} // namespace

// Route C (C6): a profile rendered reads as the disc's text where the game's parser makes the same of both, whatever the spelling.
TEST(ProfileSteps, ConfigurationReadsAsTheParserReadsIt) {
    EXPECT_EQ(ConfigurationDiffers("MODEL\t\"c01d.mds\"\t// the model\r\nKEY\t10,\t20,\t0.05\t//stand 0\r\n", "MODEL \"c01d.mds\"\nKEY 10, 20, 0.05\n"),
              "");
    EXPECT_EQ(ConfigurationDiffers("KEY 10, 20, 0.05\n", "KEY 10, 21, 0.05\n"), "KEY's argument 1");
    EXPECT_EQ(ConfigurationDiffers("KEY 10, 20, 0.05\nMOTION_END\n", "KEY 10, 20, 0.05\n"), "command 1 (MOTION_END)");
}

// A space before a comma ends the word, so the comma reads as an empty word (0) and the line's last number is left over, passed over as
// a word that names no command: the profile holds what the game read, not what the line seems to say.
TEST(ProfileSteps, ConfigurationKeepsTheParsersQuirks) {
    EXPECT_EQ(ConfigurationDiffers("KEY\t1 , 2,  0.1   //\r\n", "KEY 1, 0, 2\n"), "");
    EXPECT_EQ(ConfigurationDiffers("KEY\t1 , 2,  0.1   //\r\n", "KEY 1, 2, 0.1\n"), "KEY's argument 1");
}

TEST(ProfileSteps, TextureAnimationReadsAsItsInterpreterReadsIt) {
    const std::string disc = "TEX_ANIME\t1,\t1\t// on\r\nTEX_ANIME_END\r\n";
    EXPECT_EQ(game::TexAnimeDiffers(disc.data(), static_cast<int>(disc.size()), "TEX_ANIME 1, 1\nTEX_ANIME_END\n"), "");
    EXPECT_EQ(game::TexAnimeDiffers(disc.data(), static_cast<int>(disc.size()), "TEX_ANIME 1, 0\nTEX_ANIME_END\n"), "TEX_ANIME's argument 1");
    EXPECT_EQ(game::TexAnimeDiffers(disc.data(), static_cast<int>(disc.size()), "TEX_ANIME 1, 1\n"), "tag 1 (TEX_ANIME_END)");
}

TEST(ProfileSteps, ClothReadsAsItsParserReadsIt) {
    const std::string disc = "SIZE\t16,\t16\r\nWINDEFFECT\t1.000000\r\nGRAVITY\t0.000000,\t-0.100000,\t0.000000\r\n";
    EXPECT_EQ(game::ClothDiffers(disc.data(), static_cast<int>(disc.size()), "SIZE 16, 16\nWINDEFFECT 1\nGRAVITY 0, -0.1, 0\n"), "");
    EXPECT_NE(game::ClothDiffers(disc.data(), static_cast<int>(disc.size()), "SIZE 16, 8\nWINDEFFECT 1\nGRAVITY 0, -0.1, 0\n"), "");
}

namespace {

data::model_index::Entry CharacterProfile() {
    data::model_index::Entry entry;
    entry.alias = "chara/c01d.chr/info.cfg";
    entry.bundle = "chara/c01d.gltf";
    entry.kind = "profile";
    entry.name = "info";
    return entry;
}

// A character's document holding one profile, `commands` its commands' JSON and `model` its first model's source.
std::string CharacterDocument(const std::string &commands, const std::string &model = "chara/c01d.chr/c01d.mds", const std::string &syntax = "1") {
    return R"({"models": [{"source": ")" + model + R"("}], "resources": {}, "profiles": {"info": {"syntax": )" + syntax + R"(, "commands": )" +
           commands + "}}}";
}

constexpr const char *kCommands = R"([
    {"command": "MODEL", "args": [{"type": "resource", "kind": "model", "index": 0, "game": "C01D.MDS"}]},
    {"command": "MOTION", "args": [{"type": "int", "value": 0}, {"type": "string", "value": ""}]},
    {"command": "KEY", "args": [{"type": "string", "value": "idle"}, {"type": "int", "value": 10}, {"type": "int", "value": 20},
                                {"type": "float", "value": 0.05}]},
    {"command": "BODY_SIZE", "args": [{"type": "float", "value": 1.0}, {"type": "float", "value": -12.5}, {"type": "invalid", "value": null}]}
])";

} // namespace

// The profile written in the script's syntax: the game's own spelling where the reference still names that file, KEY without its name,
// floats as their shortest text, a rejected argument as a word rejected again.
TEST(ProfileRender, WritesTheCommandsAsTheScriptWouldHaveThem) {
    EXPECT_EQ(data::profiles::RenderDocument(CharacterDocument(kCommands), CharacterProfile()),
              "MODEL \"C01D.MDS\"\nMOTION 0, \"\"\nKEY 10, 20, 0.05\nBODY_SIZE 1, -12.5, ?\n");
}

// A reference changed to another file of the pack names that file.
TEST(ProfileRender, NamesAFileTheReferenceNowNames) {
    const std::optional<std::string> text = data::profiles::RenderDocument(CharacterDocument(kCommands, "chara/c01d.chr/other.mds"), CharacterProfile());
    ASSERT_TRUE(text);
    EXPECT_TRUE(text->starts_with("MODEL \"other.mds\"\n")) << *text;
}

// What can't be written for the parser to read back, or what an older converter wrote, isn't rendered: the game reads the text.
TEST(ProfileRender, LeavesToTheTextWhatItCantWrite) {
    EXPECT_FALSE(data::profiles::RenderDocument(CharacterDocument(kCommands, "chara/c01d.chr/c01d.mds", "0"), CharacterProfile()));
    EXPECT_FALSE(data::profiles::RenderDocument(R"({"profiles": {"info": {"commands": []}}})", CharacterProfile()));
    for (const char *name : {"a b", "a,b", "a//b", "a/*b", "a\"b", "布"}) {
        const std::string commands = std::string(R"([{"command": "CLOTH", "args": [{"type": "string", "value": ")") +
                                     (std::string(name) == "a\"b" ? "a\\\"b" : name) + R"("}]}])";
        EXPECT_FALSE(data::profiles::RenderDocument(CharacterDocument(commands), CharacterProfile())) << name;
    }
    EXPECT_FALSE(data::profiles::RenderDocument(
        CharacterDocument(R"([{"command": "MODEL", "args": [{"type": "resource", "kind": "model", "index": 0}]}])", "dun/elsewhere.mds"),
        CharacterProfile()));
}

// A plain pack's configuration is a document of its own; a cloth is its character's resource.
TEST(ProfileRender, ReadsPlainProfilesAndCloths) {
    data::model_index::Entry plain;
    plain.alias = "opdat/chara/01c08c.chr/01c08c.cfg";
    plain.bundle = "opdat/chara/01c08c.chr/01c08c.cfg.profile.json";
    plain.kind = "profile";
    EXPECT_EQ(data::profiles::RenderDocument(R"({"kind": "profile", "syntax": 1, "commands": [{"command": "KEY_START", "args": [{"type": "int", "value": 0}]}]})", plain),
              "KEY_START 0\n");
    data::model_index::Entry cloth;
    cloth.alias = "chara/c01d.chr/c01d.clo";
    cloth.bundle = "chara/c01d.gltf";
    cloth.kind = "cloths";
    cloth.index = 1;
    EXPECT_EQ(data::profiles::RenderDocument(R"({"resources": {"cloths": [{"syntax": 1, "commands": []},
        {"syntax": 1, "commands": [{"command": "SIZE", "args": [{"type": "int", "value": 16}, {"type": "int", "value": 8}]}]}]}})", cloth),
              "SIZE 16, 8\n");
}

} // namespace dc::test
