// Surface detail's maps (convert/surface_detail.hpp): the world rule, normal and occlusion maps from a picture's own height, and their BC4 and
// BC5 blocks through KTX2, on pictures made here.

#include <gtest/gtest.h>

#include <cstdlib>
#include <vector>

#include "ktx2.hpp"
#include "surface_detail.hpp"

namespace {

using noktus::convert::Rgba8;

Rgba8 Picture(std::uint32_t width, std::uint32_t height, unsigned char grey) {
    Rgba8 picture{width, height, noktus::convert::Bytes(std::size_t(width) * height * 4, grey)};
    for (std::size_t i = 3; i < picture.rgba.size(); i += 4) {
        picture.rgba[i] = 255;
    }
    return picture;
}

TEST(SurfaceDetail, TheWorldIsTownsDungeonsAndTheirParts) {
    using noktus::convert::WorldModel;
    EXPECT_TRUE(WorldModel("gedit/e01/scene.scn#offset:105488"));
    EXPECT_TRUE(WorldModel("gedit/e01/mds.pak#entry:3"));
    EXPECT_TRUE(WorldModel("dun/mpd_pack/d01main_a.mpd#entry:0"));
    EXPECT_TRUE(WorldModel("dun/d01/anime/d01o02.mds"));
    EXPECT_FALSE(WorldModel("gedit/e01/chara/e01p01.mds"));
    EXPECT_FALSE(WorldModel("chara/c01d.chr/c01d.mds"));
    EXPECT_FALSE(WorldModel("dun/monstor/c13a.chr/c13a.mds"));
    EXPECT_FALSE(WorldModel("dun/d06/effect/d06e01.mds"));
    EXPECT_FALSE(WorldModel("dun/item/main_data/sword.mds"));
    EXPECT_FALSE(WorldModel("opdat/norn2/majinb.pak#entry:1"));
    EXPECT_FALSE(WorldModel("commenu/savetex.pak#entry:0"));
}

TEST(SurfaceDetail, AFlatPictureIsFlat) {
    const Rgba8 flat = Picture(16, 8, 100);
    const Rgba8 normal = noktus::convert::NormalMap(flat);
    for (std::size_t i = 0; i < normal.rgba.size(); i += 4) {
        EXPECT_NEAR(normal.rgba[i], 128, 1);
        EXPECT_NEAR(normal.rgba[i + 1], 128, 1);
        EXPECT_EQ(normal.rgba[i + 2], 255);
    }
    for (const unsigned char value : noktus::convert::OcclusionMap(flat).values) {
        EXPECT_EQ(value, 255);
    }
}

// A dark groove down the middle reads as a crease: occluded, and its sides sloping down into it, so each faces it: the left one towards +x,
// the right towards -x. Far from it, all but unoccluded (the wide blur that takes the painted shading away reaches a little).
TEST(SurfaceDetail, AGrooveIsACrease) {
    Rgba8 picture = Picture(32, 16, 160);
    for (std::uint32_t y = 0; y < 16; y++) {
        for (std::uint32_t x = 15; x <= 16; x++) {
            for (std::size_t c = 0; c < 3; c++) {
                picture.rgba[(std::size_t(y) * 32 + x) * 4 + c] = 40;
            }
        }
    }
    const noktus::convert::Plane occlusion = noktus::convert::OcclusionMap(picture);
    EXPECT_LT(occlusion.values[8 * 32 + 15], 200);
    EXPECT_GE(occlusion.values[8 * 32 + 2], 250);
    const Rgba8 normal = noktus::convert::NormalMap(picture);
    EXPECT_GT(normal.rgba[(8 * 32 + 14) * 4], 128) << "the groove's left side faces into it";
    EXPECT_LT(normal.rgba[(8 * 32 + 17) * 4], 128) << "and its right side too";
}

TEST(SurfaceDetail, LevelsGoDownToOneTexel) {
    const std::vector<Rgba8> normal = noktus::convert::NormalLevels(noktus::convert::NormalMap(Picture(32, 8, 90)));
    ASSERT_EQ(normal.size(), 6u);
    EXPECT_EQ(normal.back().width, 1u);
    EXPECT_EQ(normal.back().height, 1u);
    const std::vector<noktus::convert::Plane> occlusion = noktus::convert::OcclusionLevels(noktus::convert::OcclusionMap(Picture(32, 8, 90)));
    EXPECT_EQ(occlusion.size(), 6u);
}

// BC4 keeps each value within a step of the block's range, and a KTX2 of blocks reads back as the game's maps do: BC4 grey, BC5 a normal
// map with its blue worked out. Sizes that aren't whole blocks keep their edges.
TEST(SurfaceDetail, BlocksReadBackThroughKtx2) {
    noktus::convert::Plane plane{6, 5, std::vector<unsigned char>(30)};
    for (std::size_t i = 0; i < plane.values.size(); i++) {
        plane.values[i] = static_cast<unsigned char>(60 + i * 5);
    }
    const Rgba8 grey = noktus::convert::ReadKtx2(noktus::convert::Ktx2Blocks(6, 5, noktus::convert::EncodeBc4(plane), false, 9));
    ASSERT_EQ(grey.width, 6u);
    ASSERT_EQ(grey.height, 5u);
    for (std::size_t i = 0; i < plane.values.size(); i++) {
        EXPECT_NEAR(grey.rgba[i * 4], plane.values[i], 12) << i;
        EXPECT_EQ(grey.rgba[i * 4 + 1], grey.rgba[i * 4]);
    }

    Rgba8 normal = Picture(8, 4, 0);
    for (std::size_t i = 0; i < 32; i++) {
        normal.rgba[i * 4] = static_cast<unsigned char>(100 + i);     // x a little to -x
        normal.rgba[i * 4 + 1] = static_cast<unsigned char>(150 - i); // y a little to +y
    }
    const Rgba8 read = noktus::convert::ReadKtx2(noktus::convert::Ktx2Blocks(8, 4, noktus::convert::EncodeBc5(normal), true, 9));
    for (std::size_t i = 0; i < 32; i++) {
        EXPECT_NEAR(read.rgba[i * 4], normal.rgba[i * 4], 3);
        EXPECT_NEAR(read.rgba[i * 4 + 1], normal.rgba[i * 4 + 1], 3);
        EXPECT_GT(read.rgba[i * 4 + 2], 240) << "a gentle tilt's blue is nearly whole";
        EXPECT_EQ(read.rgba[i * 4 + 3], 255);
    }
}

} // namespace
