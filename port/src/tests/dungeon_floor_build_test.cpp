#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <span>

#include "dun/gameloop.hpp"
#include "dungeonmap.hpp"

namespace dc::game {
// The labels the linked-room scan leaves behind; nothing clears them between floors.
extern s32 scanRoomInfoWork[256];
} // namespace dc::game

namespace dc::test {

using namespace dc::game;

namespace {

std::array<BuiltCell, 400> Build(unsigned int seed, int first_build) {
    srand(seed);
    return BuildFloorGrid(6, first_build);
}

bool Same(const std::array<BuiltCell, 400> &a, const std::array<BuiltCell, 400> &b) {
    return std::ranges::equal(a, b, [](const BuiltCell &x, const BuiltCell &y) {
        return x.part == y.part && x.direction == y.direction && x.content == y.content;
    });
}

// One number for the floors of seeds 0 to 299, first and back floors, built from a fresh start.
std::uint64_t FloorsDigest() {
    std::uint64_t digest = 14695981039346656037u;
    for (unsigned int seed = 0; seed < 300; seed++) {
        for (int first_build : {1, 0}) {
            for (const BuiltCell &cell : Build(seed, first_build)) {
                for (s32 value : {cell.part, cell.direction, cell.content}) {
                    digest = (digest ^ static_cast<std::uint32_t>(value)) * 1099511628211u;
                }
            }
        }
    }
    return digest;
}

} // namespace

// The floors the builder lays out, pinned. Against the builder before the fix for #5, from a fresh start, only floors with the back floor's
// entrance tried on the top row's first six columns differed: there the old builder read memory before the scan's labels.
TEST(DungeonFloorBuild, BuildsTheSameFloorsAsBefore) {
    std::ranges::fill(scanRoomInfoWork, 0);
    EXPECT_EQ(FloorsDigest(), 7101985030198853467u);
}

// A floor depends only on its seed: the same floor whether or not an earlier floor's linked-room scan left its labels behind (#5).
TEST(DungeonFloorBuild, SameSeedBuildsTheSameFloorWhateverCameBefore) {
    int differing = 0;
    for (unsigned int seed = 0; seed < 300; seed++) {
        for (int first_build : {1, 0}) {
            std::ranges::fill(scanRoomInfoWork, 0);
            const std::array<BuiltCell, 400> fresh = Build(seed, first_build);
            // As the scan leaves it: -1 everywhere it didn't reach, 0 and 1 on either side of the door, 9 at the door.
            std::ranges::fill(scanRoomInfoWork, -1);
            std::ranges::fill(std::span(scanRoomInfoWork).subspan(240, 8), 1);
            scanRoomInfoWork[250] = 9;
            const std::array<BuiltCell, 400> after_scan = Build(seed, first_build);
            if (!Same(fresh, after_scan)) {
                differing++;
                ADD_FAILURE() << "seed " << seed << ", first build " << first_build;
            }
        }
    }
    EXPECT_EQ(differing, 0);
    std::ranges::fill(scanRoomInfoWork, 0);
}

// Every floor has its stairs and its way to the back floor, each on a cell of the grid.
TEST(DungeonFloorBuild, PlacesStairsAndTheBackFloorsEntranceInTheGrid) {
    for (unsigned int seed = 0; seed < 300; seed++) {
        const std::array<BuiltCell, 400> grid = Build(seed, 1);
        const auto                       count = [&](s32 part) {
            return std::ranges::count_if(grid, [&](const BuiltCell &cell) { return cell.part == part; });
        };
        EXPECT_EQ(count(MAP_PARTS_STAIR_DOWN), 1) << "seed " << seed;
        EXPECT_EQ(count(MAP_PARTS_STAIR_UP), 1) << "seed " << seed;
        EXPECT_EQ(count(MAP_PARTS_URA_ENTRANCE_NORTH), 1) << "seed " << seed;
    }
}

// Moon Sea's decorative models lie on the grid's empty cells: a model may hang over the left or right edge, which wraps onto the next or
// last row as in the game, but a cell above or below the grid counts as taken.
TEST(DungeonFloorBuild, MoonSeaModelsLieOnEmptyCells) {
    CDungeonMap &map = MainDungeonMap;
    for (unsigned int seed = 0; seed < 200; seed++) {
        const std::array<BuiltCell, 400> grid = Build(seed, 1);
        for (std::size_t cell = 0; cell < grid.size(); cell++) {
            map.cells[cell].parts_no = grid[cell].part;
        }
        map.buildDummyModel();
        for (int d = 0; d < map.dummy_num; d++) {
            // A model's place is its footprint's middle: 80 units past its first cell's edge for each cell of its size.
            const int kind = map.dummy_model[d];
            const int size = kind == 2 ? 3 : 2;
            const int x = static_cast<int>((map.dummy_pos[d][0] - 80.0f * static_cast<float>(kind + 1)) / 160.0f);
            const int z = static_cast<int>((map.dummy_pos[d][2] - 80.0f * static_cast<float>(kind + 1)) / 160.0f);
            for (int j = 0; j < size; j++) {
                for (int i = 0; i < size; i++) {
                    const int index = x + i + (j + z) * 20;
                    ASSERT_TRUE(index >= 0 && index < 400) << "seed " << seed << ", model " << d;
                    EXPECT_EQ(map.cells[index].parts_no, MAP_PARTS_NONE) << "seed " << seed << ", model " << d;
                }
            }
        }
    }
}

} // namespace dc::test
