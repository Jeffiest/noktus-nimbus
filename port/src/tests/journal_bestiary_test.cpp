#include <gtest/gtest.h>

#include "dun/gameloop.hpp"
#include "journal/bestiary.hpp"

namespace dc::test {

namespace {

namespace bestiary = journal::bestiary;

class JournalBestiary : public ::testing::Test {
protected:
    void SetUp() override {
        bestiary::LoadChunk(nullptr);
        saved_dungeon_ = game::selectMapNo;
        game::selectMapNo = 0;
        for (int slot = 0; slot < 9; slot++) {
            bestiary::NoteFloorKind(slot, -1);
        }
    }

    void TearDown() override {
        bestiary::LoadChunk(nullptr);
        game::selectMapNo = saved_dungeon_;
    }

    s32 saved_dungeon_ = 0;
};

TEST_F(JournalBestiary, AFloorsMonsterIsSeenAndDefeatedAsItsTableEntry) {
    bestiary::NoteFloorKind(2, 52); // a floor's third kind is the Cave Bat
    EXPECT_FALSE(bestiary::Of(52).seen);
    bestiary::NoteSeen(2);
    EXPECT_TRUE(bestiary::Of(52).seen);
    EXPECT_EQ(bestiary::Of(52).defeated, 0);
    bestiary::NoteDefeated(2);
    bestiary::NoteDefeated(2);
    EXPECT_EQ(bestiary::Of(52).defeated, 2);
    EXPECT_EQ(bestiary::Of(52).dungeons, 1);
    // A kind the floor hasn't set up, or out of range, notes nothing.
    bestiary::NoteSeen(3);
    bestiary::NoteDefeated(-1);
    bestiary::NoteSeen(9);
    EXPECT_FALSE(bestiary::Of(0).seen);
}

TEST_F(JournalBestiary, ADefeatSeesItAndEachDungeonIsKept) {
    bestiary::NoteFloorKind(0, 134); // the Cave Bat's Demon Shaft copy
    game::selectMapNo = 6;
    bestiary::NoteDefeated(0);
    game::selectMapNo = 1;
    bestiary::NoteSeen(0);
    EXPECT_TRUE(bestiary::Of(134).seen);
    EXPECT_EQ(bestiary::Of(134).dungeons, (1 << 6) | (1 << 1));
    EXPECT_FALSE(bestiary::Of(52).seen) << "the copy is its own entry";
}

TEST_F(JournalBestiary, TheSaveKeepsWhatWasMetAndANewGameForgetsIt) {
    EXPECT_FALSE(bestiary::SaveChunk().has_value());
    bestiary::NoteFloorKind(1, 0);
    bestiary::NoteFloorKind(4, 166);
    game::selectMapNo = 3;
    bestiary::NoteSeen(1);
    for (int i = 0; i < 300; i++) {
        bestiary::NoteDefeated(4);
    }
    const auto chunk = bestiary::SaveChunk();
    ASSERT_TRUE(chunk.has_value());

    bestiary::LoadChunk(nullptr);
    EXPECT_FALSE(bestiary::Of(0).seen);

    bestiary::LoadChunk(&*chunk);
    EXPECT_TRUE(bestiary::Of(0).seen);
    EXPECT_EQ(bestiary::Of(0).defeated, 0);
    EXPECT_EQ(bestiary::Of(0).dungeons, 1 << 3);
    EXPECT_EQ(bestiary::Of(166).defeated, 300);
    EXPECT_FALSE(bestiary::Of(1).seen);
}

TEST_F(JournalBestiary, AChunkThisVersionCannotReadMeetsNothingAndAShorterOneKeepsWhatItHas) {
    bestiary::NoteFloorKind(0, 0);
    bestiary::NoteFloorKind(1, 100);
    bestiary::NoteSeen(0);
    bestiary::NoteSeen(1);
    auto chunk = *bestiary::SaveChunk();

    auto later = chunk;
    later.version = 2;
    bestiary::LoadChunk(&later);
    EXPECT_FALSE(bestiary::Of(0).seen);

    auto ragged = chunk;
    ragged.payload.pop_back();
    bestiary::LoadChunk(&ragged);
    EXPECT_FALSE(bestiary::Of(0).seen);

    // A table that has grown since: the entries the save has are kept.
    auto shorter = chunk;
    shorter.payload.resize(50 * 4);
    bestiary::LoadChunk(&shorter);
    EXPECT_TRUE(bestiary::Of(0).seen);
    EXPECT_FALSE(bestiary::Of(100).seen);
}

} // namespace

} // namespace dc::test
