#include <gtest/gtest.h>

#include <filesystem>
#include <stop_token>
#include <vector>

#include "data_fixture.hpp"
#include "disc_search.hpp"

namespace dc::test {

using namespace datafix;

namespace {

namespace fs = std::filesystem;

void WriteImage(const fs::path &path, const Disc &disc) {
    WriteBytes(path, MakeIso("DATA.DAT;1", disc.dat, "DATA.HD2;1", disc.hd2));
}

void WriteFolder(const fs::path &folder, const Disc &disc) {
    WriteBytes(folder / "DATA.DAT", disc.dat);
    WriteBytes(folder / "DATA.HD2", disc.hd2);
}

// NTSC's town system pack, without PAL's shared one: the converter knows the NTSC release by it, and refuses it.
Disc NtscDisc() {
    return MakeDisc({{"gedit\\system\\esys.pak", Pattern(64, 20)}, {"img\\Title.img", Pattern(2048, 21)}});
}

std::vector<fs::path> Find(const fs::path &folder, int depth) {
    return noktus::convert::FindDiscs(std::vector<fs::path>{folder}, depth);
}

} // namespace

// An image beside the game, whatever its name, and a copy of the disc's files in a folder there.
TEST(DiscSearch, FindsImagesAndDiscFolders) {
    const fs::path dir = TempDir("disc_search_found");
    WriteImage(dir / "Dark Cloud (Europe).ISO", StandardDisc());
    WriteFolder(dir / "copy", StandardDisc());
    WriteBytes(dir / "notes.txt", Pattern(10, 1));
    const std::vector<fs::path> found = Find(dir, 1);
    ASSERT_EQ(found.size(), 2U);
    EXPECT_TRUE(fs::equivalent(found[0], dir / "Dark Cloud (Europe).ISO") || fs::equivalent(found[1], dir / "Dark Cloud (Europe).ISO"));
    EXPECT_TRUE(fs::equivalent(found[0], dir / "copy") || fs::equivalent(found[1], dir / "copy"));
    fs::remove_all(dir);
}

// A mounted disc is a folder holding the disc's files at its top: found when given itself, as a drive's root is.
TEST(DiscSearch, FindsTheFolderItIsGiven) {
    const fs::path dir = TempDir("disc_search_root");
    WriteFolder(dir, StandardDisc());
    const std::vector<fs::path> found = Find(dir, 0);
    ASSERT_EQ(found.size(), 1U);
    EXPECT_TRUE(fs::equivalent(found[0], dir));
    fs::remove_all(dir);
}

// Only a disc the game can be set up from: not NTSC's, not another image, not a disc cut short.
TEST(DiscSearch, PassesOverWhatItCantSetUpFrom) {
    const fs::path dir = TempDir("disc_search_refused");
    WriteImage(dir / "ntsc.iso", NtscDisc());
    WriteFolder(dir / "ntsc", NtscDisc());
    WriteBytes(dir / "other.iso", Bytes(40 * dcdata::kSector, 0x55));
    Bytes cut = MakeIso("DATA.DAT;1", StandardDisc().dat, "DATA.HD2;1", StandardDisc().hd2);
    cut.resize(cut.size() - dcdata::kSector);
    WriteBytes(dir / "cut.iso", cut);
    EXPECT_TRUE(Find(dir, 1).empty());
    EXPECT_FALSE(noktus::convert::IsSupportedDisc(dir / "ntsc.iso"));
    EXPECT_FALSE(noktus::convert::IsSupportedDisc(dir / "missing.iso"));
    fs::remove_all(dir);
}

// It looks only as deep as it's told, and each disc once, however it's reached.
TEST(DiscSearch, KeepsToItsDepthAndFindsEachDiscOnce) {
    const fs::path dir = TempDir("disc_search_depth");
    WriteImage(dir / "a" / "b" / "disc.iso", StandardDisc());
    EXPECT_TRUE(Find(dir, 1).empty());
    EXPECT_EQ(Find(dir, 2).size(), 1U);
    const std::vector<fs::path> twice = noktus::convert::FindDiscs(std::vector<fs::path>{dir / "a", dir / "a" / "b", dir / "nowhere"}, 1);
    EXPECT_EQ(twice.size(), 1U);
    fs::remove_all(dir);
}

// The game's own folders aren't a disc, even an unfinished setup's holding the disc's files it copied, nor looked into.
TEST(DiscSearch, LeavesOutTheGamesOwnFolders) {
    const fs::path dir = TempDir("disc_search_own");
    WriteFolder(dir / "data.partial", StandardDisc());
    WriteImage(dir / "data.partial" / "inside.iso", StandardDisc());
    WriteImage(dir / "disc.iso", StandardDisc());
    const std::vector<fs::path> leave_out = {dir / "data", dir / "data.partial"};
    const std::vector<fs::path> found = noktus::convert::FindDiscs(std::vector<fs::path>{dir}, 1, leave_out);
    ASSERT_EQ(found.size(), 1U);
    EXPECT_TRUE(fs::equivalent(found[0], dir / "disc.iso"));
    EXPECT_TRUE(noktus::convert::FindDiscs(std::vector<fs::path>{dir / "data.partial"}, 1, leave_out).empty());
    fs::remove_all(dir);
}

// Asked to stop, as when the launcher closes, it looks no further.
TEST(DiscSearch, StopsWhenAsked) {
    const fs::path dir = TempDir("disc_search_stop");
    WriteImage(dir / "disc.iso", StandardDisc());
    std::stop_source stop;
    stop.request_stop();
    EXPECT_TRUE(noktus::convert::FindDiscs(std::vector<fs::path>{dir}, 1, {}, stop.get_token()).empty());
    fs::remove_all(dir);
}

} // namespace dc::test
