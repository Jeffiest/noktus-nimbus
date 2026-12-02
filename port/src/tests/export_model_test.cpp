// export-model on the real disc (convert/export_model.hpp): every model the converter published is written as a .glb a glTF reader
// takes whole, its pictures in it, and the document beside it names its clips as the .glb does.

#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <system_error>

#include <fastgltf/core.hpp>
#include <nlohmann/json.hpp>

#include "export_model.hpp"

namespace {

namespace fs = std::filesystem;

// Data the model stage made from the disc (DC_MODEL_DATA, as the other model tests take it). Exported into a folder of its own beside the
// tests (2.6 GB from the PAL disc, which a /tmp in memory would hold in RAM), taken away after.
// A pack model binds the game's texture by the name export-model gives each of the model's own pictures; animation frames and palette
// variants aren't textures of their own.
TEST(ExportModel, PicturesNameTheirGameTexture) {
    EXPECT_EQ(noktus::convert::GameTexture("chara/c01d.chr/c01d01.img/c01d03"), "c01d03");
    EXPECT_EQ(noktus::convert::GameTexture("chara/c01d.chr/c01d01.img:c01d03_2"), std::nullopt);
    EXPECT_EQ(noktus::convert::GameTexture("c01d_5.png"), std::nullopt);
    EXPECT_EQ(noktus::convert::GameTexture("chara/c01d.chr/c01d01.img/"), std::nullopt);
}

TEST(ExportModel, EveryModelLoadsWhole) {
    const char *data = std::getenv("DC_MODEL_DATA");
    if (data == nullptr) {
        GTEST_SKIP() << "Set DC_MODEL_DATA to data that noktus-convert models has converted";
    }
    const fs::path out = fs::current_path() / "export_model_test";
    std::error_code ignored;
    fs::remove_all(out, ignored);
    fs::remove_all(fs::path(out) += ".part", ignored); // from a run cut short
    struct Cleanup {
        fs::path path;
        ~Cleanup() {
            std::error_code error;
            fs::remove_all(path, error);
        }
    } cleanup{out};

    // Four threads: the test runs beside others.
    const noktus::convert::ModelExportSummary summary = noktus::convert::ExportModels(data, out, {}, 4);
    EXPECT_GT(summary.models, 0u);
    std::size_t models = 0;
    std::size_t unlit = 0;
    std::size_t failures = 0;
    for (const fs::directory_entry &entry : fs::recursive_directory_iterator(out)) {
        if (entry.path().extension() != ".glb") {
            continue;
        }
        models++;
        auto bytes = fastgltf::GltfDataBuffer::FromPath(entry.path());
        ASSERT_EQ(bytes.error(), fastgltf::Error::None) << entry.path();
        fastgltf::Parser parser(fastgltf::Extensions::KHR_materials_unlit);
        auto             asset = parser.loadGltfBinary(bytes.get(), entry.path().parent_path());
        if (asset.error() != fastgltf::Error::None) {
            ADD_FAILURE() << entry.path() << ": " << fastgltf::getErrorMessage(asset.error());
            if (++failures > 10) {
                return;
            }
            continue;
        }
        if (const fastgltf::Error error = fastgltf::validate(asset.get()); error != fastgltf::Error::None) {
            ADD_FAILURE() << entry.path() << " isn't valid: " << fastgltf::getErrorMessage(error);
            if (++failures > 10) {
                return;
            }
            continue;
        }
        std::set<std::string> clips;
        for (const fastgltf::Animation &animation : asset->animations) {
            clips.emplace(animation.name);
        }
        for (const fastgltf::Material &material : asset->materials) {
            unlit += material.unlit ? 1 : 0;
        }
        // Every picture is in the file.
        for (const fastgltf::Image &image : asset->images) {
            EXPECT_TRUE(std::holds_alternative<fastgltf::sources::BufferView>(image.data)) << entry.path();
        }
        fs::path document_path = entry.path();
        document_path.replace_extension(".json");
        std::ifstream        stream(document_path);
        const nlohmann::json document = nlohmann::json::parse(stream, nullptr, false);
        ASSERT_TRUE(document.is_object()) << document_path;
        EXPECT_EQ(document.value("kind", ""), "model_export");
        for (const nlohmann::json &action : document.value("actions", nlohmann::json::array())) {
            EXPECT_TRUE(clips.contains(action.value("name", ""))) << document_path << " names a clip the model hasn't: " << action;
        }
    }
    EXPECT_EQ(models, summary.models);
    EXPECT_GT(unlit, 0u) << "self-lit frames' materials are unlit";
}

} // namespace
