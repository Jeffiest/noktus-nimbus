#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <optional>
#include <random>
#include <vector>

#include "cloth.hpp"

namespace dc::test {

using dc::game::cloth_pack::MatchGrid;

namespace {

// A cloth's grid as a mesh: points row by row, each square split along one diagonal or the other.
struct GridMesh {
    std::vector<std::array<float, 3>> positions;
    std::vector<std::array<float, 2>> uvs;
    std::vector<std::uint32_t>        indices;
};

GridMesh MakeGrid(int rows, int columns, unsigned diagonals_seed = 0) {
    GridMesh     mesh;
    std::mt19937 random(diagonals_seed);
    for (int i = 0; i < rows; i++) {
        for (int j = 0; j < columns; j++) {
            mesh.positions.push_back({static_cast<float>(j) * 2.0f, -static_cast<float>(i) * 3.0f, 0.1f * static_cast<float>(i * j)});
            mesh.uvs.push_back({static_cast<float>(j) / static_cast<float>(columns - 1), static_cast<float>(i) / static_cast<float>(rows - 1)});
        }
    }
    for (int i = 0; i + 1 < rows; i++) {
        for (int j = 0; j + 1 < columns; j++) {
            const auto a = static_cast<std::uint32_t>(i * columns + j);
            const auto b = a + 1;
            const auto d = static_cast<std::uint32_t>((i + 1) * columns + j);
            const auto e = d + 1;
            if (diagonals_seed != 0 && (random() & 1) != 0) {
                mesh.indices.insert(mesh.indices.end(), {a, d, b, b, d, e});
            } else {
                mesh.indices.insert(mesh.indices.end(), {a, d, e, a, e, b});
            }
        }
    }
    return mesh;
}

// The mesh's vertices in another order, and which new vertex each old one became.
std::vector<std::uint32_t> Shuffle(GridMesh &mesh, unsigned seed) {
    std::vector<std::uint32_t> order(mesh.positions.size());
    std::iota(order.begin(), order.end(), 0u);
    std::shuffle(order.begin(), order.end(), std::mt19937(seed));
    std::vector<std::uint32_t> became(order.size());
    GridMesh                   shuffled;
    for (std::size_t n = 0; n < order.size(); n++) {
        became[order[n]] = static_cast<std::uint32_t>(n);
        shuffled.positions.push_back(mesh.positions[order[n]]);
        shuffled.uvs.push_back(mesh.uvs[order[n]]);
    }
    for (const std::uint32_t index : mesh.indices) {
        shuffled.indices.push_back(became[index]);
    }
    mesh = std::move(shuffled);
    return became;
}

std::optional<std::vector<std::uint32_t>> Match(const GridMesh &mesh, int rows, int columns, const std::vector<std::array<float, 3>> &home) {
    return MatchGrid(mesh.positions, mesh.uvs, mesh.indices, rows, columns, home);
}

} // namespace

TEST(ClothPack, GridMatchesItself) {
    const GridMesh mesh = MakeGrid(4, 5);
    const auto     matched = Match(mesh, 4, 5, mesh.positions);
    ASSERT_TRUE(matched);
    for (std::uint32_t g = 0; g < 20; g++) {
        EXPECT_EQ((*matched)[g], g);
    }
}

TEST(ClothPack, ReshapedShuffledRetriangulatedGridFindsItsPoints) {
    const GridMesh game = MakeGrid(7, 9);
    GridMesh       pack = MakeGrid(7, 9, 12345);
    for (auto &position : pack.positions) {
        position[1] *= 1.6f; // longer
        position[2] += std::sin(position[0]);
    }
    const std::vector<std::uint32_t> became = Shuffle(pack, 99);
    const auto                       matched = Match(pack, 7, 9, game.positions);
    ASSERT_TRUE(matched);
    for (std::uint32_t g = 0; g < 63; g++) {
        EXPECT_EQ((*matched)[g], became[g]) << g;
    }
}

TEST(ClothPack, PointsSplitByNormalsAreWelded) {
    const GridMesh game = MakeGrid(3, 3);
    GridMesh       pack = game;
    // Every triangle's corners made their own vertices, as an exporter does for flat shading.
    GridMesh split;
    for (const std::uint32_t index : pack.indices) {
        split.indices.push_back(static_cast<std::uint32_t>(split.positions.size()));
        split.positions.push_back(pack.positions[index]);
        split.uvs.push_back(pack.uvs[index]);
    }
    const auto matched = Match(split, 3, 3, game.positions);
    ASSERT_TRUE(matched);
    for (std::uint32_t g = 0; g < 9; g++) {
        EXPECT_EQ(split.positions[(*matched)[g]], game.positions[g]);
    }
}

TEST(ClothPack, SquareGridTakesTheTurnNearestItsRest) {
    const GridMesh game = MakeGrid(4, 4);
    GridMesh       pack = game;
    // The pack's grid mirrored across its diagonal in its order, its places kept: the match follows the places.
    GridMesh transposed;
    std::vector<std::uint32_t> became(16);
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            became[static_cast<std::size_t>(j * 4 + i)] = static_cast<std::uint32_t>(transposed.positions.size());
            transposed.positions.push_back(pack.positions[static_cast<std::size_t>(j * 4 + i)]);
            transposed.uvs.push_back(pack.uvs[static_cast<std::size_t>(j * 4 + i)]);
        }
    }
    for (const std::uint32_t index : pack.indices) {
        transposed.indices.push_back(became[index]);
    }
    const auto matched = Match(transposed, 4, 4, game.positions);
    ASSERT_TRUE(matched);
    for (std::uint32_t g = 0; g < 16; g++) {
        EXPECT_EQ(transposed.positions[(*matched)[g]], game.positions[g]);
    }
}

TEST(ClothPack, OtherMeshesAreNotGrids) {
    const GridMesh game = MakeGrid(4, 5);
    EXPECT_TRUE(Match(game, 5, 4, MakeGrid(5, 4).positions));       // turned a quarter, it's still the grid
    EXPECT_FALSE(Match(MakeGrid(4, 6), 4, 5, game.positions));      // a column more
    GridMesh extra = game;
    extra.indices.insert(extra.indices.end(), {0, 6, 1});           // a triangle over another
    EXPECT_FALSE(Match(extra, 4, 5, game.positions));
    GridMesh seam = game;
    seam.uvs[7] = {0.9f, 0.9f};                                     // a point split by its texture coordinate
    seam.positions.push_back(seam.positions[7]);
    seam.uvs.push_back({0.1f, 0.1f});
    seam.indices[0] = 20;
    EXPECT_FALSE(Match(seam, 4, 5, game.positions));
    GridMesh flat = game;
    flat.positions[3] = {NAN, 0.0f, 0.0f};
    EXPECT_FALSE(Match(flat, 4, 5, game.positions));
}

} // namespace dc::test
