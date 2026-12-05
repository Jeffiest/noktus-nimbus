// Route C, C8.2: the setup's last step, the disc's model files replaced by handles naming them (convert/model_handles.hpp), on a data folder
// made here.

#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "containers.hpp"
#include "model_handles.hpp"
#include "raw.hpp"

namespace {

namespace fs = std::filesystem;
using noktus::convert::Bytes;
using noktus::convert::Member;

Bytes Filled(std::size_t size, unsigned char value) {
    return Bytes(size, value);
}

Bytes TextBytes(std::string_view text) {
    return Bytes(text.begin(), text.end());
}

void Put(const fs::path &path, const Bytes &bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

Bytes Get(const fs::path &path) {
    std::ifstream stream(path, std::ios::binary);
    return Bytes(std::istreambuf_iterator<char>(stream), {});
}

std::string NameIn(const Bytes &bytes) {
    return std::string(noktus::convert::ModelHandleName(bytes.data()).value_or("(no handle)"));
}

TEST(ModelHandles, NameTheirModel) {
    const Bytes handle = noktus::convert::ModelHandle("chara/c01d.chr/c01d.mds");
    EXPECT_EQ(handle.size() % 16, 0u);
    EXPECT_EQ(NameIn(handle), "chara/c01d.chr/c01d.mds");
    Bytes model = Filled(64, 0x4D);
    EXPECT_FALSE(noktus::convert::ModelHandleName(model.data()));
    // A short text is read no further than its first byte unlike a handle's.
    const Bytes text = TextBytes("NO");
    EXPECT_FALSE(noktus::convert::ModelHandleName(text.data()));
    // A handle whose name runs on without its end isn't one.
    Bytes broken = handle;
    broken[16 + std::strlen("chara/c01d.chr/c01d.mds")] = 'x';
    EXPECT_FALSE(noktus::convert::ModelHandleName(broken.data()));
}

class ModelHandlesData : public ::testing::Test {
protected:
    fs::path data = fs::temp_directory_path() /
                    std::format("dc_model_handles_{}", ::testing::UnitTest::GetInstance()->current_test_info()->name());

    void SetUp() override { fs::remove_all(data); }
    void TearDown() override { fs::remove_all(data); }
};

TEST_F(ModelHandlesData, ReplaceEveryWholeModelAndNothingElse) {
    const Bytes inner = noktus::convert::WritePack({{"y.mds", Filled(96, 1)}, {"y.mds", Filled(80, 2)}, {"y.tm2", Filled(48, 3)}});
    const Bytes pack = noktus::convert::WritePack(
        {{"x.mds", Filled(160, 4)}, {"info.cfg", TextBytes("MODEL \"x.mds\"\n")}, {"x.mot", Filled(64, 5)}, {"inner.chr", inner}});
    Put(data / "chara/x.chr", pack);
    Put(data / "dun/loose.mds", Filled(128, 6));
    Put(data / "gedit/s.scn", Filled(256, 7));
    const nlohmann::json index = {
        {"chara/x.chr/x.mds", {{"kind", "model"}}},
        {"chara/x.chr/x.mot", {{"kind", "animations"}}},
        {"chara/x.chr/info.cfg", {{"kind", "profile"}}},
        {"chara/x.chr/inner.chr", {{"kind", "children"}}},
        {"chara/x.chr/inner.chr/y.mds", {{"kind", "model"}}},
        {"chara/x.chr/inner.chr/y.mds#entry:1", {{"kind", "model"}}},
        {"dun/loose.mds", {{"kind", "model"}}},
        {"gedit/s.scn#offset:16", {{"kind", "model"}}},
    };
    const std::string text = index.dump();
    Put(data / "models.json", TextBytes(text));

    const noktus::convert::ModelHandlesSummary summary = noktus::convert::ReplaceModelsWithHandles(data, {});
    EXPECT_EQ(summary.files, 2u);
    EXPECT_EQ(summary.handles, 5u);

    const std::vector<Member> members = noktus::convert::ReadPack(Get(data / "chara/x.chr"));
    ASSERT_EQ(members.size(), 4u);
    EXPECT_EQ(NameIn(members[0].bytes), "chara/x.chr/x.mds");
    EXPECT_EQ(members[1].bytes, TextBytes("MODEL \"x.mds\"\n")) << "a configuration's text stays: the game reads it";
    EXPECT_EQ(NameIn(members[2].bytes), "chara/x.chr/x.mot");
    const std::vector<Member> nested = noktus::convert::ReadPack(members[3].bytes);
    ASSERT_EQ(nested.size(), 3u);
    EXPECT_EQ(NameIn(nested[0].bytes), "chara/x.chr/inner.chr/y.mds");
    EXPECT_EQ(NameIn(nested[1].bytes), "chara/x.chr/inner.chr/y.mds#entry:1") << "a name repeated is the member at its place";
    EXPECT_EQ(nested[2].bytes, Filled(48, 3));
    EXPECT_EQ(NameIn(Get(data / "dun/loose.mds")), "dun/loose.mds");
    EXPECT_EQ(Get(data / "gedit/s.scn"), Filled(256, 7)) << "a model inside a file the game reads for the rest stays";

    const Bytes          listed_bytes = Get(data / noktus::convert::kModelHandlesName);
    const nlohmann::json listed = nlohmann::json::parse(listed_bytes.begin(), listed_bytes.end());
    ASSERT_TRUE(listed["files"].contains("chara/x.chr"));
    EXPECT_EQ(listed["files"]["chara/x.chr"]["disc_size"].get<std::uint64_t>(), pack.size());
    EXPECT_EQ(listed["files"]["chara/x.chr"]["size"].get<std::uint64_t>(), fs::file_size(data / "chara/x.chr"));
    EXPECT_EQ(listed["files"]["dun/loose.mds"]["disc_size"].get<std::uint64_t>(), 128u);
    EXPECT_FALSE(listed["files"].contains("gedit/s.scn"));
    EXPECT_GT(summary.saved, 0u);

    // Again: nothing changes, and the list keeps the disc's sizes.
    const Bytes                                after = Get(data / "chara/x.chr");
    const noktus::convert::ModelHandlesSummary again = noktus::convert::ReplaceModelsWithHandles(data, {});
    EXPECT_EQ(again.files, 0u);
    EXPECT_EQ(again.handles, 5u);
    EXPECT_EQ(again.saved, summary.saved);
    EXPECT_EQ(Get(data / "chara/x.chr"), after);
}

TEST_F(ModelHandlesData, TakeTheMemberTheModelStageNamed) {
    // An empty member claims no name (model_records.cpp): the first "z.mds" with bytes is the plain name's.
    const Bytes pack = noktus::convert::WritePack({{"z.mds", {}}, {"z.mds", Filled(96, 1)}, {"Z.MDS", Filled(64, 2)}});
    Put(data / "x.chr", pack);
    const nlohmann::json index = {{"x.chr/z.mds", {{"kind", "model"}}}};
    Put(data / "models.json", TextBytes(index.dump()));

    const noktus::convert::ModelHandlesSummary summary = noktus::convert::ReplaceModelsWithHandles(data, {});
    EXPECT_EQ(summary.handles, 1u);
    const std::vector<Member> members = noktus::convert::ReadPack(Get(data / "x.chr"));
    ASSERT_EQ(members.size(), 3u);
    EXPECT_TRUE(members[0].bytes.empty());
    EXPECT_EQ(NameIn(members[1].bytes), "x.chr/z.mds");
    EXPECT_EQ(members[2].bytes, Filled(64, 2)) << "names match as the model stage wrote them, case and all";
    EXPECT_FALSE(fs::exists(data / "x.chr.part"));
    EXPECT_FALSE(fs::exists(data / (std::string(noktus::convert::kModelHandlesName) + ".part")));
}

TEST_F(ModelHandlesData, SayWhereTheListLostAFile) {
    Put(data / "dun/loose.mds", Filled(128, 6));
    const nlohmann::json index = {{"dun/loose.mds", {{"kind", "model"}}}};
    Put(data / "models.json", TextBytes(index.dump()));
    noktus::convert::ReplaceModelsWithHandles(data, {});
    fs::remove(data / noktus::convert::kModelHandlesName);

    std::vector<std::string> said;
    noktus::convert::Report  report;
    report.say = [&said](std::string_view line) { said.emplace_back(line); };
    noktus::convert::ReplaceModelsWithHandles(data, report);
    EXPECT_TRUE(std::ranges::any_of(said, [](const std::string &line) { return line.contains("dun/loose.mds held handles the list doesn't name"); }));
}

} // namespace
