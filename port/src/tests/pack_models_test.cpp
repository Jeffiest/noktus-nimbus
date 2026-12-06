// Models from datapacks (data/pack_models.hpp): a pack's glTF read and checked against the frames of the model it replaces, on a small
// skinned model made here.

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>
#include <vector>

#include "data/pack_models.hpp"
#include "platform/datapacks.hpp"
#include "tests/platform_fixture.hpp"

namespace {

using dc::data::pack_models::Read;

// A quad bound to two joints ("root" and "head", its codes after "__" as the game's frames have them), its buffer beside it.
struct Fixture {
    std::vector<std::uint8_t> bin;
    std::string               gltf;

    template <class T>
    std::size_t Put(const std::vector<T> &values) {
        while (bin.size() % 4 != 0) {
            bin.push_back(0);
        }
        const std::size_t at = bin.size();
        bin.resize(at + values.size() * sizeof(T));
        std::memcpy(bin.data() + at, values.data(), values.size() * sizeof(T));
        return at;
    }

    explicit Fixture(std::string_view joint = "head__x", std::string_view picture_extras = R"({"game_texture": "c01d03"})", int mode = 4) {
        const std::size_t positions = Put(std::vector<float>{0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0});
        const std::size_t normals = Put(std::vector<float>{0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1});
        const std::size_t joints = Put(std::vector<std::uint16_t>{0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0});
        const std::size_t weights = Put(std::vector<float>{1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0});
        const std::size_t indices = Put(std::vector<std::uint16_t>{0, 1, 2, 0, 2, 3});
        const std::size_t binds = Put(std::vector<float>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -1, 0, 1});
        gltf = std::format(R"({{
  "asset": {{"version": "2.0"}},
  "buffers": [{{"uri": "model.bin", "byteLength": {}}}],
  "bufferViews": [
    {{"buffer": 0, "byteOffset": {}, "byteLength": 48}}, {{"buffer": 0, "byteOffset": {}, "byteLength": 48}},
    {{"buffer": 0, "byteOffset": {}, "byteLength": 32}}, {{"buffer": 0, "byteOffset": {}, "byteLength": 64}},
    {{"buffer": 0, "byteOffset": {}, "byteLength": 12}}, {{"buffer": 0, "byteOffset": {}, "byteLength": 128}}],
  "accessors": [
    {{"bufferView": 0, "componentType": 5126, "count": 4, "type": "VEC3", "min": [0, 0, 0], "max": [1, 1, 0]}},
    {{"bufferView": 1, "componentType": 5126, "count": 4, "type": "VEC3"}},
    {{"bufferView": 2, "componentType": 5123, "count": 4, "type": "VEC4"}},
    {{"bufferView": 3, "componentType": 5126, "count": 4, "type": "VEC4"}},
    {{"bufferView": 4, "componentType": 5123, "count": 6, "type": "SCALAR"}},
    {{"bufferView": 5, "componentType": 5126, "count": 2, "type": "MAT4"}}],
  "images": [{{"uri": "missing.png", "extras": {}}}],
  "textures": [{{"source": 0}}],
  "materials": [{{"pbrMetallicRoughness": {{"baseColorTexture": {{"index": 0}}}}, "alphaMode": "MASK", "extras": {{"game_codes": "v"}}}}],
  "meshes": [{{"primitives": [{{"attributes": {{"POSITION": 0, "NORMAL": 1, "JOINTS_0": 2, "WEIGHTS_0": 3}}, "indices": 4, "material": 0, "mode": {}}}]}}],
  "skins": [{{"joints": [1, 2], "inverseBindMatrices": 5}}],
  "nodes": [{{"name": "body", "mesh": 0, "skin": 0}}, {{"name": "root", "children": [2]}}, {{"name": "{}", "translation": [0, 1, 0]}}],
  "scenes": [{{"nodes": [0, 1]}}], "scene": 0
}})",
                           bin.size(), positions, normals, joints, weights, indices, binds, picture_extras, mode, joint);
    }

    std::shared_ptr<const dc::data::pack_models::Model> Read(std::string &why) const {
        const std::array<std::string, 3> frames = {"root", "HEAD__v", "hat"};
        const auto neighbour = [&](std::string_view path, std::vector<std::uint8_t> &bytes) {
            if (path != "chara/c01d/model.bin") {
                return false;
            }
            bytes = bin;
            return true;
        };
        const std::span<const std::uint8_t> file(reinterpret_cast<const std::uint8_t *>(gltf.data()), gltf.size());
        return dc::data::pack_models::Read(file, "chara/c01d/c01d.gltf", frames, neighbour, why);
    }
};

TEST(PackModels, AModelIsReadAgainstTheFrames) {
    std::string why;
    const auto  model = Fixture().Read(why);
    ASSERT_NE(model, nullptr) << why;
    ASSERT_EQ(model->nodes.size(), 3u);
    EXPECT_FALSE(model->nodes[0].frame.has_value()) << "a mesh's own node that no frame is";
    EXPECT_EQ(model->nodes[1].frame, 0u);
    EXPECT_EQ(model->nodes[2].frame, 1u) << "a frame by its name before __, case aside";
    EXPECT_EQ(model->nodes[2].parent, 1);
    EXPECT_FLOAT_EQ(model->nodes[2].local[13], 1.0f);
    ASSERT_EQ(model->skins.size(), 1u);
    EXPECT_EQ(model->skins[0].frames, (std::vector<std::size_t>{0, 1}));
    EXPECT_FLOAT_EQ(model->skins[0].inverse_binds[1][13], -1.0f);
    ASSERT_EQ(model->meshes.size(), 1u);
    EXPECT_EQ(model->meshes[0].skin, 0u);
    const auto &primitive = model->meshes[0].primitives.at(0);
    EXPECT_EQ(primitive.positions.size(), 4u);
    EXPECT_EQ(primitive.indices.size(), 6u);
    EXPECT_EQ(primitive.joints[2][0], 1u);
    EXPECT_FLOAT_EQ(primitive.weights[2][0], 1.0f);
    ASSERT_EQ(model->pictures.size(), 1u);
    EXPECT_EQ(model->pictures[0].game_texture, "c01d03") << "the game's texture, its pixels not read";
    ASSERT_EQ(model->materials.size(), 1u);
    EXPECT_EQ(model->materials[0].picture, 0u);
    EXPECT_FALSE(model->materials[0].look.coded);
}

// The converter's shear helper ("<frame>.rotation", which carries a frame's turn, mesh and skin under it) stands for its frame; a func_
// object, which the game never places, is no frame.
TEST(PackModels, AShearHelperIsItsFrame) {
    std::string why;
    const auto  model = Fixture("head.rotation").Read(why);
    ASSERT_NE(model, nullptr) << why;
    EXPECT_EQ(model->nodes[2].frame, 1u);
    EXPECT_EQ(model->skins[0].frames, (std::vector<std::size_t>{0, 1}));
}

TEST(PackModels, AJointNoFrameIsMakesItFallBack) {
    std::string why;
    EXPECT_EQ(Fixture("ponytail").Read(why), nullptr);
    EXPECT_NE(why.find("ponytail"), std::string::npos) << why;
}

TEST(PackModels, PicturesAndTrianglesAreChecked) {
    std::string why;
    EXPECT_EQ(Fixture("head", "{}").Read(why), nullptr) << "its own picture, which the pack hasn't";
    EXPECT_NE(why.find("picture"), std::string::npos) << why;
    EXPECT_EQ(Fixture("head", R"({"game_texture": "c01d03"})", 1).Read(why), nullptr) << "lines";
    EXPECT_NE(why.find("triangles"), std::string::npos) << why;
}

TEST(PackModels, WhatIsntGltfFallsBack) {
    std::string                     why;
    const std::array<std::string, 1> frames = {"root"};
    const std::string               junk = "not a model";
    const auto none = [](std::string_view, std::vector<std::uint8_t> &) { return false; };
    EXPECT_EQ(Read(std::span(reinterpret_cast<const std::uint8_t *>(junk.data()), junk.size()), "a.gltf", frames, none, why), nullptr);
    EXPECT_FALSE(why.empty());
}

// A custom item's model (data::pack_models::ItemModel) is read from the very file its document names, once for each model it is
// drawn on, as its nodes' frames are that model's.
TEST(PackModels, AnItemModelIsItsVeryFileReadForEachModelItSitsOn) {
    namespace fs = std::filesystem;
    const fs::path directory = fs::temp_directory_path() / std::format("dc_item_models_{}", dc::test::ProcessId());
    fs::remove_all(directory);
    fs::create_directories(directory / "data");
    const Fixture fixture;
    const fs::path models = directory / "datapacks/blades/models";
    fs::create_directories(models);
    std::ofstream(models / "frost.gltf") << fixture.gltf;
    std::ofstream(models / "model.bin", std::ios::binary).write(reinterpret_cast<const char *>(fixture.bin.data()),
                                                                static_cast<std::streamsize>(fixture.bin.size()));
    std::ofstream(directory / "datapacks/datapacks.json") << R"({"schema_version":1,"load_order":["blades"]})";
    dc::platform::datapacks::Load(directory / "data");
    dc::data::pack_models::Reset();
    // Forgotten whichever way the test ends, so no later test sees this pack.
    struct Cleanup {
        fs::path directory;
        ~Cleanup() {
            dc::platform::datapacks::Clear();
            dc::data::pack_models::Reset();
            fs::remove_all(directory);
        }
    } cleanup{directory};

    const std::array<std::string, 3> hand = {"root", "HEAD__v", "hat"};
    const std::array<std::string, 2> chest = {"root", "hat"};
    {
        const dc::data::pack_models::ItemModel scope("models/frost.gltf");
        const auto identity = dc::data::pack_models::ScopedItemModel();
        ASSERT_TRUE(identity);
        EXPECT_NE(dc::data::pack_models::Find(*identity, hand), nullptr);
        EXPECT_EQ(dc::data::pack_models::Find(*identity, chest), nullptr) << "read again against the chest's frames, which lack its joint";
        EXPECT_NE(dc::data::pack_models::Find(*identity, hand), nullptr);
    }
    {
        const dc::data::pack_models::ItemModel scope("models/frost.glb");
        EXPECT_EQ(dc::data::pack_models::Find(*dc::data::pack_models::ScopedItemModel(), hand), nullptr)
            << "the file named, not the .gltf beside its name";
    }
}

} // namespace
