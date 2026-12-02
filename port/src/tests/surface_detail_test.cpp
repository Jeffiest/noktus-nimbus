// Surface detail's maps (convert/surface_detail.hpp): the world rule, normal and occlusion maps from a picture's own height, and their BC4 and
// BC5 blocks through KTX2, on pictures made here; and occlusion from a model's shape (convert/vertex_occlusion.hpp), on shapes made here.

#include <gtest/gtest.h>

#include <cstdlib>
#include <vector>

#include "ktx2.hpp"
#include "surface_detail.hpp"
#include "vertex_occlusion.hpp"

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

// A floor 100 across with a wall 40 high standing on it along x = 0: a point on the floor at the wall's foot is half closed in, one far
// out in the open sees all the sky, one under a roof over the floor sees little.
noktus::convert::Occluders FloorAndWall(bool roof) {
    noktus::convert::Occluders shape;
    const auto quad = [&](std::array<float, 3> a, std::array<float, 3> b, std::array<float, 3> c, std::array<float, 3> d) {
        const auto first = static_cast<std::uint32_t>(shape.positions.size());
        shape.positions.insert(shape.positions.end(), {a, b, c, d});
        shape.indices.insert(shape.indices.end(), {first, first + 1, first + 2, first, first + 2, first + 3});
    };
    quad({-50, 0, -50}, {50, 0, -50}, {50, 0, 50}, {-50, 0, 50});
    quad({0, 0, -50}, {0, 40, -50}, {0, 40, 50}, {0, 0, 50});
    if (roof) {
        quad({-50, 4, -50}, {50, 4, -50}, {50, 4, 50}, {-50, 4, 50});
    }
    return shape;
}

TEST(VertexOcclusion, CornersCloseInAndTheOpenDoesNot) {
    const std::array<std::array<float, 3>, 3> points = {{{1, 0, 0}, {40, 0, 0}, {-1, 0, 0}}};
    const std::array<std::array<float, 3>, 3> normals = {{{0, 1, 0}, {0, 1, 0}, {0, 1, 0}}};
    const std::vector<float> open = noktus::convert::VertexOcclusion(FloorAndWall(false), points, normals, 32.0f);
    EXPECT_LT(open[0], 0.8f) << "at the wall's foot";
    EXPECT_GT(open[0], 0.4f);
    EXPECT_EQ(open[1], 1.0f) << "beyond the rays' reach of the wall";
    EXPECT_NEAR(open[2], open[0], 0.05f) << "either side of the wall alike";
    const std::vector<float> roofed = noktus::convert::VertexOcclusion(FloorAndWall(true), points, normals, 32.0f);
    EXPECT_LT(roofed[1], 0.5f) << "a low roof closes it in";
}

// A model's glTF gains the occlusion of its vertices, placed by their node, as an attribute; a skinned mesh's are left alone.
TEST(VertexOcclusion, AModelsPrimitivesGainIt) {
    noktus::convert::GltfBuilder gltf;
    const std::vector<float> positions = {-50, 0, -50, 50, 0, -50, 50, 0, 50, -50, 0, 50, 0, 0, -50, 0, 40, -50, 0, 40, 50, 0, 0, 50};
    const std::vector<float> normals = {0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0};
    const std::vector<std::uint32_t> indices = {0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7};
    nlohmann::json attributes = {{"POSITION", gltf.Accessor(positions, 3, "VEC3", true)}, {"NORMAL", gltf.Accessor(normals, 3, "VEC3", false)}};
    gltf.doc["meshes"] = nlohmann::json::array({{{"primitives", {{{"attributes", attributes}, {"indices", gltf.Indices(indices)}, {"mode", 4}}}}}});
    gltf.doc["nodes"] = nlohmann::json::array({{{"mesh", 0}, {"translation", {0, 10, 0}}}});
    gltf.doc["scenes"] = nlohmann::json::array({{{"nodes", {0}}}});
    noktus::convert::GltfDocument document = gltf.Finish();
    ASSERT_EQ(noktus::convert::BakeVertexOcclusion(document), 8u);
    const nlohmann::json &baked = document.doc["meshes"][0]["primitives"][0]["attributes"];
    ASSERT_TRUE(baked.contains("_OCCLUSION"));
    const nlohmann::json &accessor = document.doc["accessors"][baked["_OCCLUSION"].get<std::size_t>()];
    EXPECT_EQ(accessor["componentType"], 5121);
    EXPECT_EQ(accessor["count"], 8);
    ASSERT_EQ(document.buffers.size(), 2u);
    const auto &bytes = document.buffers[1];
    EXPECT_EQ(bytes[0], 255) << "the floor's far corner";
    EXPECT_LT(bytes[4], 255) << "the wall's foot faces the floor";
}


// A floor 20 across and, over it, a roof 2 above: as one model's two scenes (a body and its shadow model) they stay apart; as one scene,
// or with the roof a skinned mesh bound flat on the floor and carried 2 up by its joint at rest, the roof closes the floor in.
struct FloorAndRoof {
    noktus::convert::GltfBuilder gltf;
    std::size_t                  Quad(float y) {
        const std::vector<float>         positions = {-10, y, -10, 10, y, -10, 10, y, 10, -10, y, 10};
        const std::vector<float>         normals = {0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0};
        const std::vector<std::uint32_t> indices = {0, 1, 2, 0, 2, 3};
        nlohmann::json attributes = {{"POSITION", gltf.Accessor(positions, 3, "VEC3", true)}, {"NORMAL", gltf.Accessor(normals, 3, "VEC3", false)}};
        gltf.doc["meshes"].push_back({{"primitives", {{{"attributes", attributes}, {"indices", gltf.Indices(indices)}, {"mode", 4}}}}});
        return gltf.doc["meshes"].size() - 1;
    }
};

std::uint8_t FloorMiddle(noktus::convert::GltfDocument &document) {
    // The floor's corner: a quarter of its sky the roof's.
    const std::size_t accessor = document.doc["meshes"][0]["primitives"][0]["attributes"]["_OCCLUSION"].get<std::size_t>();
    const auto       &view = document.doc["bufferViews"][document.doc["accessors"][accessor]["bufferView"].get<std::size_t>()];
    return document.buffers.back()[view.value("byteOffset", std::size_t{0})];
}

TEST(VertexOcclusion, ScenesStayApart) {
    FloorAndRoof model;
    model.gltf.doc["meshes"] = nlohmann::json::array();
    model.Quad(0);
    model.Quad(2);
    model.gltf.doc["nodes"] = nlohmann::json::array({{{"mesh", 0}}, {{"mesh", 1}}});
    model.gltf.doc["scenes"] = nlohmann::json::array({{{"nodes", {0}}}, {{"nodes", {1}}}});
    noktus::convert::GltfDocument apart = model.gltf.Finish();
    ASSERT_GT(noktus::convert::BakeVertexOcclusion(apart, 0.5f), 0u);
    EXPECT_EQ(FloorMiddle(apart), 255) << "a shadow model's scene doesn't close its body in";

    FloorAndRoof together;
    together.gltf.doc["meshes"] = nlohmann::json::array();
    together.Quad(0);
    together.Quad(2);
    together.gltf.doc["nodes"] = nlohmann::json::array({{{"mesh", 0}}, {{"mesh", 1}}});
    together.gltf.doc["scenes"] = nlohmann::json::array({{{"nodes", {0, 1}}}});
    noktus::convert::GltfDocument one = together.gltf.Finish();
    noktus::convert::BakeVertexOcclusion(one, 0.5f);
    EXPECT_LT(FloorMiddle(one), 240);
}

TEST(VertexOcclusion, SkinsArePosedAtRest) {
    FloorAndRoof model;
    model.gltf.doc["meshes"] = nlohmann::json::array();
    model.Quad(0);
    const std::size_t roof = model.Quad(0); // bound flat on the floor
    auto             &attributes = model.gltf.doc["meshes"][roof]["primitives"][0]["attributes"];
    attributes["JOINTS_0"] = model.gltf.Joints(std::vector<std::uint16_t>(16, 0));
    attributes["WEIGHTS_0"] = model.gltf.Accessor(std::vector<float>{1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0}, 4, "VEC4", false);
    const std::vector<float> bind = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    model.gltf.doc["skins"] = nlohmann::json::array({{{"joints", {2}}, {"inverseBindMatrices", model.gltf.Accessor(bind, 16, "MAT4", false)}}});
    model.gltf.doc["nodes"] = nlohmann::json::array({{{"mesh", 0}}, {{"mesh", roof}, {"skin", 0}}, {{"name", "joint"}, {"translation", {0, 2, 0}}}});
    model.gltf.doc["scenes"] = nlohmann::json::array({{{"nodes", {0, 1, 2}}}});
    noktus::convert::GltfDocument document = model.gltf.Finish();
    ASSERT_GT(noktus::convert::BakeVertexOcclusion(document, 0.5f), 0u);
    EXPECT_LT(FloorMiddle(document), 240) << "the roof carried up by its joint closes the floor in";
}

// Vertices at one place, split among strips with normals of their own, are baked once, facing as they face together.
TEST(VertexOcclusion, ACornerSplitAmongStripsSharesOneAnswer) {
    noktus::convert::GltfBuilder gltf;
    const std::vector<float> positions = {0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 1};
    const std::vector<float> normals = {0, 1, 0, 0, 1, 0, 0, 1, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0};
    const std::vector<std::uint32_t> indices = {0, 1, 2, 3, 4, 5};
    nlohmann::json attributes = {{"POSITION", gltf.Accessor(positions, 3, "VEC3", true)}, {"NORMAL", gltf.Accessor(normals, 3, "VEC3", false)}};
    gltf.doc["meshes"] = nlohmann::json::array({{{"primitives", {{{"attributes", attributes}, {"indices", gltf.Indices(indices)}, {"mode", 4}}}}}});
    gltf.doc["nodes"] = nlohmann::json::array({{{"mesh", 0}}});
    gltf.doc["scenes"] = nlohmann::json::array({{{"nodes", {0}}}});
    noktus::convert::GltfDocument document = gltf.Finish();
    ASSERT_EQ(noktus::convert::BakeVertexOcclusion(document), 6u);
    const auto &bytes = document.buffers.back();
    EXPECT_EQ(bytes[0], bytes[3]) << "the corner where both pieces meet";
    EXPECT_EQ(bytes[2], bytes[5]);
}

// A card's two sides at one place stay apart: welded, their normals would cancel and leave each facing nowhere it faces. Baked once more
// (a bundle published again), nothing is added.
TEST(VertexOcclusion, ACardsSidesStayApart) {
    noktus::convert::GltfBuilder gltf;
    // A floor, and over it a card: up and down faces at the same place, 0.3 above (the reach is 1.5, 15% of the model's 10).
    const std::vector<float> positions = {-5, 0, -5, 5, 0, -5, 5, 0, 5, -5, 0, 5, 0, 0.3f, 0, 1, 0.3f, 0, 0, 0.3f, 1, 0, 0.3f, 0, 0, 0.3f, 1, 1, 0.3f, 0};
    const std::vector<float> normals = {0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, -1, 0, 0, -1, 0, 0, -1, 0};
    const std::vector<std::uint32_t> indices = {0, 1, 2, 0, 2, 3, 4, 5, 6, 7, 8, 9};
    nlohmann::json attributes = {{"POSITION", gltf.Accessor(positions, 3, "VEC3", true)}, {"NORMAL", gltf.Accessor(normals, 3, "VEC3", false)}};
    gltf.doc["meshes"] = nlohmann::json::array({{{"primitives", {{{"attributes", attributes}, {"indices", gltf.Indices(indices)}, {"mode", 4}}}}}});
    gltf.doc["nodes"] = nlohmann::json::array({{{"mesh", 0}}});
    gltf.doc["scenes"] = nlohmann::json::array({{{"nodes", {0}}}});
    noktus::convert::GltfDocument document = gltf.Finish();
    ASSERT_EQ(noktus::convert::BakeVertexOcclusion(document), 10u);
    const auto &bytes = document.buffers.back();
    EXPECT_EQ(bytes[4], 255) << "the card's upper side sees the sky";
    EXPECT_LT(bytes[7], 200) << "its lower side faces the floor";
    EXPECT_EQ(noktus::convert::BakeVertexOcclusion(document), 0u);
}

TEST(VertexOcclusion, CharactersMonstersAndTownspeopleAreBaked) {
    using noktus::convert::AnimatedModel;
    EXPECT_TRUE(AnimatedModel("chara/c01d.gltf"));
    EXPECT_TRUE(AnimatedModel("gedit/e01/chara/e01p01.gltf"));
    EXPECT_TRUE(AnimatedModel("dun/monstor/c13a.gltf"));
    EXPECT_TRUE(AnimatedModel("dun/mainchara/c01d_dun.gltf"));
    EXPECT_TRUE(AnimatedModel("commenu/shopchara/s01.gltf"));
    EXPECT_FALSE(AnimatedModel("gedit/e01/scene.scn.offset_105488.gltf"));
    EXPECT_FALSE(AnimatedModel("dun/mpd_pack/d01main_a.mpd.entry_0.gltf"));
    EXPECT_FALSE(AnimatedModel("dun/item/main_data/sword.gltf"));
}

} // namespace
