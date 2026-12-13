#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "platform/datapacks.hpp"
#include "platform/mod_report.hpp"
#include "platform/native_config.hpp"
#include "tests/platform_fixture.hpp"

namespace dc::test {

using namespace dc::platform;

namespace {

namespace fs = std::filesystem;

std::string Text(const vfs::Ref &file) {
    std::vector<std::uint8_t> bytes;
    EXPECT_TRUE(vfs::Read(file, bytes));
    return {bytes.begin(), bytes.end()};
}

// A data folder with a datapacks folder beside it.
class Datapacks : public ::testing::Test {
protected:
    fs::path directory = fs::canonical(fs::temp_directory_path()) / std::format("dc_datapacks_{}", ProcessId());
    fs::path data = directory / "data";

    void SetUp() override {
        fs::remove_all(directory);
        fs::create_directories(data);
    }

    void TearDown() override {
        datapacks::Clear();
        fs::remove_all(directory);
    }

    void Write(const std::string &pack, const std::string &relative, std::string_view text) const {
        const fs::path path = directory / "datapacks" / fs::path(std::u8string(pack.begin(), pack.end())) / relative;
        fs::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary) << text;
    }

    void Config(std::string_view text) const {
        fs::create_directories(directory / "datapacks");
        std::ofstream(directory / "datapacks/datapacks.json") << text;
        datapacks::Load(data, {});
    }

    static std::vector<std::string> Texts(std::string_view relative) {
        std::vector<std::string> texts;
        for (const vfs::Ref &file : datapacks::Find(relative)) {
            texts.push_back(Text(file));
        }
        return texts;
    }
};

TEST_F(Datapacks, AListedPackComesFromTheGamesOwnWhenThePlayerHasNone) {
    const fs::path shipped = directory / "shipped";
    fs::create_directories(shipped / "fishing/gameplay");
    std::ofstream(shipped / "fishing/gameplay/places.json", std::ios::binary) << "shipped";
    fs::create_directories(shipped / "unlisted/gameplay");
    std::ofstream(shipped / "unlisted/gameplay/places.json", std::ios::binary) << "unlisted";
    fs::create_directories(directory / "datapacks");
    std::ofstream(directory / "datapacks/datapacks.json") << R"({"schema_version":1,"load_order":["fishing"]})";

    datapacks::Load(data, shipped);
    EXPECT_EQ(Texts("gameplay/places.json"), (std::vector<std::string>{"shipped"}));

    // The player's own copy wins.
    Write("fishing", "gameplay/places.json", "player's");
    datapacks::Load(data, shipped);
    EXPECT_EQ(Texts("gameplay/places.json"), (std::vector<std::string>{"player's"}));
}

TEST_F(Datapacks, WithoutAConfigurationNoPackServes) {
    Write("unlisted", "Chara/Hero.dat", "unlisted");
    datapacks::Load(data, {});
    EXPECT_TRUE(datapacks::Find("Chara/Hero.dat").empty());
}

TEST_F(Datapacks, TheGamesOwnListTurnsPacksOnUntilThePlayerChooses) {
    const fs::path shipped = directory / "shipped";
    for (const char *pack : {"qol", "fishing"}) {
        fs::create_directories(shipped / pack / "gameplay");
        std::ofstream(shipped / pack / "gameplay/rules.json", std::ios::binary) << pack;
    }
    std::ofstream(shipped / "datapacks.json") << R"({"schema_version":1,"load_order":["qol"]})";

    // No list of the player's: the game's own turns qol on, and fishing stays off.
    datapacks::Load(data, shipped);
    EXPECT_EQ(Texts("gameplay/rules.json"), (std::vector<std::string>{"qol"}));

    // A player's copy of a pack on by default is the one loaded, as for any listed pack.
    Write("qol", "gameplay/rules.json", "player's qol");
    datapacks::Load(data, shipped);
    EXPECT_EQ(Texts("gameplay/rules.json"), (std::vector<std::string>{"player's qol"}));

    // Once the player has a list, it alone counts: an empty one turns every pack off.
    Config(R"({"schema_version":1,"load_order":[]})");
    datapacks::Load(data, shipped);
    EXPECT_TRUE(datapacks::Find("gameplay/rules.json").empty());
    Config(R"({"schema_version":1,"load_order":["fishing"]})");
    datapacks::Load(data, shipped);
    EXPECT_EQ(Texts("gameplay/rules.json"), (std::vector<std::string>{"fishing"}));
}

TEST_F(Datapacks, ANewDefaultIsTurnedOnOnceForAPlayersList) {
    const fs::path shipped = directory / "shipped";
    for (const char *pack : {"qol", "meshes", "fishing"}) {
        fs::create_directories(shipped / pack / "gameplay");
        std::ofstream(shipped / pack / "gameplay/rules.json", std::ios::binary) << pack;
    }
    std::ofstream(shipped / "datapacks.json")
        << R"({"schema_version":1,"load_order":["qol","meshes"],"defaults_seen_by_older_lists":["qol"]})";

    // A list saved before meshes was on by default: meshes joins before its own, which still wins, and qol, which the player left
    // off, stays off.
    Config(R"({"schema_version":1,"load_order":["fishing"]})");
    datapacks::Load(data, shipped);
    EXPECT_EQ(Texts("gameplay/rules.json"), (std::vector<std::string>{"fishing", "meshes"}));

    // Saved since, with meshes turned off: it stays off.
    Config(R"({"schema_version":1,"load_order":["fishing"],"defaults_seen":["qol","meshes"]})");
    datapacks::Load(data, shipped);
    EXPECT_EQ(Texts("gameplay/rules.json"), (std::vector<std::string>{"fishing"}));
}

TEST_F(Datapacks, ARenamedPackLoadsUnderItsNewNameWhereTheOldStood) {
    const fs::path shipped = directory / "shipped";
    for (const char *pack : {"qol", "meshes"}) {
        fs::create_directories(shipped / pack / "gameplay");
        std::ofstream(shipped / pack / "gameplay/rules.json", std::ios::binary) << pack;
    }
    std::ofstream(shipped / "datapacks.json")
        << R"({"schema_version":1,"load_order":["qol","meshes"],"defaults_seen_by_older_lists":["qol"],"renamed":{"plants":"meshes"}})";
    Write("fishing", "gameplay/rules.json", "fishing");
    Write("lures", "gameplay/rules.json", "lures");
    Config(R"({"schema_version":1,"load_order":["fishing","plants","lures"]})");
    mod_report::Clear(); // Config's own load, without the game's list, finds no plants
    datapacks::Load(data, shipped);
    EXPECT_EQ(Texts("gameplay/rules.json"), (std::vector<std::string>{"lures", "meshes", "fishing"}));
    for (const mod_report::Entry &entry : mod_report::Entries()) {
        EXPECT_NE(entry.kind, mod_report::Kind::Problem) << entry.source << ": " << entry.message << " (no missing pack)";
    }

    // The player's own folder by the old name (a copy for trying changes) is the one loaded, not the game's under the new name, which,
    // a default the list hasn't seen, still comes on first.
    Write("plants", "gameplay/rules.json", "player's plants");
    datapacks::Load(data, shipped);
    EXPECT_EQ(Texts("gameplay/rules.json"), (std::vector<std::string>{"lures", "player's plants", "fishing", "meshes"}));
}

TEST_F(Datapacks, LaterPacksWinAndReorderingChangesTheWinner) {
    Write("First pack", "gameplay/items/items.json", "first");
    Write("日本語 pack", "gameplay/items/items.json", "second");
    Config(R"({"schema_version":1,"load_order":["First pack","日本語 pack"]})");
    EXPECT_EQ(Texts("gameplay/items/items.json"), (std::vector<std::string>{"second", "first"}));

    Config(R"({"schema_version":1,"load_order":["日本語 pack","First pack"]})");
    EXPECT_EQ(Texts("gameplay/items/items.json"), (std::vector<std::string>{"first", "second"}));
}

TEST_F(Datapacks, AnInvalidConfigurationDisablesEveryPack) {
    Write("valid", "Chara/Hero.dat", "replacement");
    for (const char *config : {R"({"schema_version":2,"load_order":["valid"]})",
                               R"({"schema_version":1.0,"load_order":["valid"]})",
                               R"({"schema_version":1,"load_order":["valid","../escape"]})",
                               R"({"schema_version":1,"load_order":["valid","a/b"]})",
                               R"({"schema_version":1,"load_order":["valid","C:escape"]})",
                               R"({"schema_version":1,"load_order":["valid",""]})",
                               R"({"schema_version":1,"load_order":["valid",false]})", "invalid JSON"}) {
        Config(R"({"schema_version":1,"load_order":["valid"]})");
        EXPECT_EQ(Texts("chara/hero.dat"), std::vector<std::string>{"replacement"});
        Config(config);
        EXPECT_TRUE(datapacks::Find("chara/hero.dat").empty()) << config;
    }
}

TEST_F(Datapacks, FilesAreFoundIgnoringCaseButNotByTraversal) {
    Write("files", "Chara/Hero.dat", "replacement");
    Config(R"({"schema_version":1,"load_order":["files"]})");
    EXPECT_EQ(Texts("chara/hero.DAT"), std::vector<std::string>{"replacement"});
    EXPECT_TRUE(datapacks::Find("../Chara/Hero.dat").empty());
    EXPECT_TRUE(datapacks::Find("/Chara/Hero.dat").empty());
    EXPECT_TRUE(datapacks::Find("C:Chara/Hero.dat").empty());
    datapacks::Clear();
    EXPECT_TRUE(datapacks::Find("chara/hero.dat").empty());
}

TEST_F(Datapacks, UnlistedMissingAndZipPacksAreSkipped) {
    Write("unlisted", "Chara/Hero.dat", "unlisted");
    Write("listed", "Chara/Hero.dat", "listed");
    std::ofstream(directory / "datapacks/zipped.zip") << "PK";
    Config(R"({"schema_version":1,"load_order":["missing","zipped","listed"]})");
    EXPECT_EQ(Texts("chara/hero.dat"), std::vector<std::string>{"listed"});
}

// A pack is read as it was when it loaded: a file added later isn't looked for on disk, since every lookup a pack can't answer would
// cost a check per pack.
TEST_F(Datapacks, OnlyFilesPresentAtLoadAreFound) {
    Write("files", "Chara/Hero.dat", "replacement");
    Config(R"({"schema_version":1,"load_order":["files"]})");
    Write("files", "Chara/Later.dat", "later");
    EXPECT_TRUE(datapacks::Find("chara/later.dat").empty());
    datapacks::Load(data, {});
    EXPECT_EQ(Texts("chara/later.dat"), std::vector<std::string>{"later"});
}

// A pack's copies.json has one file found at other paths too (a picture's copies in other areas' folders), not over a file the pack
// holds there itself; what it can't use is skipped.
TEST_F(Datapacks, APacksCopiesFindOneFileAtOtherPaths) {
    Write("art", "textures/a/bark.png", "bark");
    Write("art", "textures/b/own.png", "own");
    Write("art", "copies.json", R"({"schema_version": 1, "kind": "copies", "copies": {
        "textures/a/bark.png": ["textures/b/bark_copy.png", "TEXTURES/C/Other.png", "textures/b/own.png", "../outside.png"],
        "textures/a/missing.png": ["textures/d/x.png"]}})");
    Config(R"({"schema_version": 1, "load_order": ["art"]})");
    ASSERT_EQ(datapacks::Find("textures/b/bark_copy.png").size(), 1u);
    EXPECT_EQ(Text(datapacks::Find("textures/b/bark_copy.png").front()), "bark");
    EXPECT_EQ(Text(datapacks::Find("textures/c/other.png").front()), "bark") << "ignoring case";
    EXPECT_EQ(Text(datapacks::Find("textures/b/own.png").front()), "own") << "the pack's own file wins over a copy";
    EXPECT_TRUE(datapacks::Find("textures/d/x.png").empty()) << "a missing file's copies skipped";
    EXPECT_TRUE(datapacks::Find("outside.png").empty());
}

// A higher pack's file wins over a lower pack's copy at the same path, as over its file.
TEST_F(Datapacks, AHigherPacksFileWinsOverALowerPacksCopy) {
    Write("low", "textures/a/bark.png", "low bark");
    Write("low", "copies.json", R"({"schema_version": 1, "kind": "copies", "copies": {"textures/a/bark.png": ["textures/b/bark.png"]}})");
    Write("high", "textures/b/bark.png", "high bark");
    Config(R"({"schema_version": 1, "load_order": ["low", "high"]})");
    EXPECT_EQ(Text(datapacks::Find("textures/b/bark.png").front()), "high bark");
    EXPECT_EQ(Text(datapacks::Find("textures/a/bark.png").front()), "low bark");
}

// A mistyped copies.json is said and skipped, never thrown at loading; a folder's members list a copy by its own name.
TEST_F(Datapacks, AMistypedCopiesFileIsSkippedAndCopiesListByTheirOwnNames) {
    Write("art", "textures/a/bark.png", "bark");
    Write("art", "copies.json", R"({"schema_version": "1", "kind": 5, "copies": {}})");
    EXPECT_NO_THROW(Config(R"({"schema_version": 1, "load_order": ["art"]})"));
    EXPECT_EQ(datapacks::Find("textures/a/bark.png").size(), 1u) << "the pack still loads";
    Write("art", "copies.json", R"({"schema_version": 1, "kind": "copies", "copies": {"textures/a/bark.png": ["gameplay/things/A_Much_Longer_Name.json"]}})");
    Config(R"({"schema_version": 1, "load_order": ["art"]})");
    EXPECT_EQ(datapacks::Members("gameplay/things"), std::vector<std::string>{"A_Much_Longer_Name.json"});
}

// A folder's files across every pack, each name once, in the lowest pack's spelling; not its folders, nor files further down.
TEST_F(Datapacks, MembersListAFoldersFilesAcrossPacks) {
    Write("first", "gameplay/Fishing/species/Bobo.json", "first");
    Write("first", "gameplay/fishing/species/deep/Gobbler.json", "deeper");
    Write("second", "gameplay/fishing/Species/BOBO.json", "second");
    Write("second", "gameplay/fishing/species/Nonky.json", "second");
    Config(R"({"schema_version":1,"load_order":["first","second"]})");
    EXPECT_EQ(datapacks::Members("gameplay/fishing/species"), (std::vector<std::string>{"Bobo.json", "Nonky.json"}));
    EXPECT_TRUE(datapacks::Members("gameplay/fishing/none").empty());
    EXPECT_TRUE(datapacks::Members("../gameplay").empty());
}

// A document is taken from the highest-priority pack whose schema, kind and contents are valid.
TEST_F(Datapacks, AGameplayDocumentFallsBackPastBadOnes) {
    Write("good", "gameplay/items/prices.json", R"({"schema_version":2,"kind":"prices","value":2})");
    Write("newer", "gameplay/items/prices.json", R"({"schema_version":3,"kind":"prices","value":5})");
    Write("other kind", "gameplay/items/prices.json", R"({"schema_version":2,"kind":"items","value":4})");
    Write("bad field", "gameplay/items/prices.json", R"({"schema_version":2,"kind":"prices","value":"3"})");
    Write("out of range", "gameplay/items/prices.json", R"({"schema_version":2,"kind":"prices","value":10})");
    Write("not json", "gameplay/items/prices.json", "{");
    int        value = 0;
    const auto read = [&value] {
        return native_config::Read("items/prices.json", {.name = "prices"}, [&value](const native_config::Json &document) {
            const int number = native_config::Int(document, "value");
            if (number > 9) {
                throw std::runtime_error("value is past 9");
            }
            value = number;
        });
    };
    Config(R"({"schema_version":1,"load_order":["good","newer","other kind","bad field","out of range","not json"]})");
    EXPECT_TRUE(read());
    EXPECT_EQ(value, 2);
    Config(R"({"schema_version":1,"load_order":["newer","other kind","bad field","out of range","not json"]})");
    EXPECT_FALSE(read());
    EXPECT_FALSE(native_config::Read("items/missing.json", {.name = "prices"}, [](const native_config::Json &) {}));
}

// An older document is brought up to the kind's version through its upgrades; one older than they reach, or made for a
// later version, is refused with why.
TEST_F(Datapacks, OlderDocumentsAreUpgradedAndOthersRefusedWithWhy) {
    static constexpr native_config::Upgrade kUpgrades[] = {
        // 2 to 3: "old" was renamed "value".
        [](native_config::Json &document) {
            document["value"] = document["old"];
            document.erase("old");
        },
        // 3 to 4: values were halved.
        [](native_config::Json &document) { document["value"] = document["value"].get<int>() / 2; },
    };
    static constexpr native_config::Kind kKind{.name = "prices", .version = 4, .upgrades = kUpgrades};
    static_assert(kKind.Oldest() == 2);
    Write("two", "gameplay/items/prices.json", R"({"schema_version":2,"kind":"prices","old":8})");
    Write("three", "gameplay/items/prices.json", R"({"schema_version":3,"kind":"prices","value":8})");
    Write("one", "gameplay/items/prices.json", R"({"schema_version":1,"kind":"prices","value":8})");
    Write("five", "gameplay/items/prices.json", R"({"schema_version":5,"kind":"prices","value":8})");
    int  value = 0;
    int  version = 0;
    auto read = [&] {
        return native_config::Read("items/prices.json", kKind, [&](const native_config::Json &document) {
            value = native_config::Int(document, "value");
            version = native_config::Int(document, "schema_version");
        });
    };
    Config(R"({"schema_version":1,"load_order":["two"]})");
    EXPECT_TRUE(read());
    EXPECT_EQ(value, 4);
    EXPECT_EQ(version, 4);
    Config(R"({"schema_version":1,"load_order":["three"]})");
    EXPECT_TRUE(read());
    EXPECT_EQ(value, 4);
    Config(R"({"schema_version":1,"load_order":["one","five"]})");
    testing::internal::CaptureStderr();
    EXPECT_FALSE(read());
    const std::string said = testing::internal::GetCapturedStderr();
    EXPECT_TRUE(said.contains("schema_version 1 is older than this version reads (2 to 4)")) << said;
    EXPECT_TRUE(said.contains("schema_version 5 is for a later version of the game (this one reads 2 to 4)")) << said;
}

// The fields a reader notes it does not read are reported once, naming the pack's own file; a document refused reports
// only why.
TEST_F(Datapacks, UnreadFieldsAreReportedWithThePacksFile) {
    Write("refused", "gameplay/items/prices.json", R"({"schema_version":2,"kind":"prices","value":10,"colour":1})");
    Write("used", "gameplay/items/prices.json", R"({"schema_version":2,"kind":"prices","value":3,"size":1,"colour":2})");
    Config(R"({"schema_version":1,"load_order":["used","refused"]})");
    std::string source;
    testing::internal::CaptureStderr();
    EXPECT_TRUE(native_config::Read("items/prices.json", {.name = "prices"}, [&](const native_config::Json &document) {
        native_config::NoteUnknown(document, {"schema_version", "kind", "value"});
        source = native_config::Current();
        if (native_config::Int(document, "value") > 9) {
            throw std::runtime_error("value is past 9");
        }
    }));
    const std::string said = testing::internal::GetCapturedStderr();
    EXPECT_TRUE(source.ends_with("used/gameplay/items/prices.json")) << source;
    EXPECT_TRUE(said.contains("refused/gameplay/items/prices.json: value is past 9")) << said;
    EXPECT_TRUE(said.contains("used/gameplay/items/prices.json: fields this version does not read: colour, size")) << said;
    EXPECT_FALSE(said.contains("refused/gameplay/items/prices.json: fields")) << said;
    EXPECT_TRUE(native_config::Current().empty());
}

// A file two packs hold, which the game reads from the later alone, is a conflict in the mod report; patches and strings,
// which it reads from every pack, aren't. A pack not loaded for a dependency is reported as refused, and the report's order
// is the packs switched on and found.
TEST_F(Datapacks, TheModReportHoldsSharedFilesAndRefusedPacks) {
    Write("first", "icons/blade.png", "a");
    Write("first", "gameplay/items/items.patch.json", "{}");
    Write("first", "lang/en_US.json", "{}");
    Write("second", "icons/blade.png", "b");
    Write("second", "gameplay/items/items.patch.json", "{}");
    Write("second", "lang/en_US.json", "{}");
    Write("needy", "modpack.json", R"({"schema_version": 2, "kind": "datapack", "dependencies": [{"id": "stoves"}]})");
    Write("needy", "icons/blade.png", "c");
    // A pack's own files at its root, and notes, which the game never reads.
    for (const char *pack : {"first", "second"}) {
        Write(pack, "README.md", pack);
        Write(pack, "LICENSE", pack);
        Write(pack, "icons/notes.txt", pack);
    }
    mod_report::Clear();
    Config(R"({"schema_version":1,"load_order":["first","second","needy"]})");
    std::vector<mod_report::Entry> conflicts;
    std::vector<mod_report::Entry> refused;
    for (const mod_report::Entry &entry : mod_report::Entries()) {
        (entry.kind == mod_report::Kind::Conflict ? conflicts : refused).push_back(entry);
    }
    ASSERT_EQ(conflicts.size(), 1u);
    EXPECT_EQ(conflicts[0].part, "icons/blade.png");
    EXPECT_TRUE(conflicts[0].values[0].source.contains("first")) << conflicts[0].values[0].source;
    EXPECT_TRUE(conflicts[0].values[1].source.contains("second")) << conflicts[0].values[1].source;
    ASSERT_EQ(refused.size(), 1u);
    EXPECT_EQ(refused[0].kind, mod_report::Kind::Refused);
    EXPECT_TRUE(refused[0].message.contains("needs stoves"));
    EXPECT_EQ(Texts("icons/blade.png"), (std::vector<std::string>{"b", "a"})) << "the refused pack's file isn't read";
    // A file's pack, by its path as the log names it, with either slash: Windows displays a folder's path with backslashes.
    const std::string blade = datapacks::Find("icons/blade.png").front().Display();
    std::string       backslashed = blade;
    std::ranges::replace(backslashed, '/', '\\');
    EXPECT_FALSE(datapacks::PackOf(blade).empty());
    EXPECT_EQ(datapacks::PackOf(backslashed), datapacks::PackOf(blade));
    EXPECT_TRUE(datapacks::PackOf("gameplay/items/items.json").empty()) << "the data's own";
    EXPECT_TRUE(datapacks::PackOf(blade.substr(0, blade.find("/icons")) + "2/icons/blade.png").empty()) << "a folder whose name runs on";
    const fs::path file = directory / "report.json";
    ASSERT_TRUE(mod_report::Write(file));
    const nlohmann::json written = nlohmann::json::parse(std::ifstream(file));
    EXPECT_EQ(written["order"], nlohmann::json({"first", "second", "needy"}));
    EXPECT_EQ(written["entries"].size(), 2u);
}

// A part of a document parsed after it was read reports as that document; one left unfinished reports nothing.
TEST(NativeConfig, AParsingScopeNamesItsSourceAndReportsOnlyWhenFinished) {
    testing::internal::CaptureStderr();
    {
        native_config::Parsing parsing("gameplay/items/weapons/test.blade.json");
        EXPECT_EQ(native_config::Current(), "gameplay/items/weapons/test.blade.json");
        const native_config::Json links = native_config::Json::parse(R"({"needs": 1, "links": 2})");
        native_config::NoteUnknown(links, {"links"});
        parsing.Finish();
        EXPECT_TRUE(native_config::Current().empty());
    }
    {
        native_config::Parsing parsing("gameplay/items/weapons/test.broken.json");
        native_config::NoteUnknown("glow");
    }
    native_config::NoteUnknown("outside");
    const std::string said = testing::internal::GetCapturedStderr();
    EXPECT_EQ(said, "config: gameplay/items/weapons/test.blade.json: fields this version does not read: needs\n");
}

} // namespace

} // namespace dc::test
