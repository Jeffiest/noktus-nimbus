// Standard motions (docs/STANDARD_MOTIONS.md): a motion's records written as glTF by the converter (convert/standard_motion.hpp) come back
// word for word in the game (data/standard_motions.hpp), on motions made here; what can't be read is refused, never read past.

#include <gtest/gtest.h>

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <print>
#include <string>
#include <vector>

#include <fastgltf/core.hpp>
#include <nlohmann/json.hpp>

#include "data/standard_motions.hpp"
#include "standard_motion.hpp"

namespace {

using dc::data::motion_records::Records;
using dc::data::standard_motions::Decode;
using noktus::convert::MotionGlb;
using Json = nlohmann::json;

std::uint32_t Word(float value) {
    return std::bit_cast<std::uint32_t>(value);
}

struct Channel {
    std::uint32_t                             frame;
    std::uint32_t                             target;
    std::uint32_t                             type;
    std::vector<std::array<std::uint32_t, 8>> keys;
};

std::array<std::uint32_t, 8> Key(std::uint32_t frame, std::array<float, 4> value, std::array<std::uint32_t, 3> words = {}) {
    return {frame, words[0], words[1], words[2], Word(value[0]), Word(value[1]), Word(value[2]), Word(value[3])};
}

// MotionRecords' words: every channel's row, then every key.
std::vector<std::uint32_t> Words(const std::vector<Channel> &channels) {
    std::vector<std::uint32_t> words;
    for (const Channel &channel : channels) {
        words.insert(words.end(), {channel.frame, channel.target, channel.type, static_cast<std::uint32_t>(channel.keys.size())});
    }
    for (const Channel &channel : channels) {
        for (const auto &key : channel.keys) {
            words.insert(words.end(), key.begin(), key.end());
        }
    }
    return words;
}

void ExpectSame(const std::vector<Channel> &channels, const Records &records) {
    ASSERT_EQ(records.channels.size(), channels.size());
    std::size_t key = 0;
    for (std::size_t c = 0; c < channels.size(); c++) {
        const std::array<std::uint32_t, 4> row{channels[c].frame, channels[c].target, channels[c].type,
                                               static_cast<std::uint32_t>(channels[c].keys.size())};
        EXPECT_EQ(records.channels[c], row) << "channel " << c;
        for (const auto &expected : channels[c].keys) {
            ASSERT_LT(key, records.keys.size());
            EXPECT_EQ(records.keys[key], expected) << "channel " << c << ", key " << key;
            key++;
        }
    }
    EXPECT_EQ(records.keys.size(), key);
}

std::vector<std::uint8_t> Glb(const std::vector<Channel> &channels) {
    const std::vector<std::uint32_t> words = Words(channels);
    const auto                       glb = MotionGlb(words, channels.size());
    return {glb.begin(), glb.end()};
}

std::uint32_t JsonSize(const std::vector<std::uint8_t> &glb) {
    std::uint32_t size = 0;
    std::memcpy(&size, glb.data() + 12, 4);
    return size;
}

Json DocumentOf(const std::vector<std::uint8_t> &glb) {
    return Json::parse(glb.begin() + 20, glb.begin() + 20 + JsonSize(glb));
}

// The same file with another JSON chunk.
std::vector<std::uint8_t> WithDocument(const std::vector<std::uint8_t> &glb, const Json &doc) {
    std::string text = doc.dump();
    while (text.size() % 4 != 0) {
        text.push_back(' ');
    }
    std::vector<std::uint8_t> out(glb.begin(), glb.begin() + 20);
    out.insert(out.end(), text.begin(), text.end());
    out.insert(out.end(), glb.begin() + 20 + JsonSize(glb), glb.end());
    const auto put = [&](std::size_t at, std::uint32_t value) { std::memcpy(out.data() + at, &value, 4); };
    put(8, static_cast<std::uint32_t>(out.size()));
    put(12, static_cast<std::uint32_t>(text.size()));
    return out;
}

// What a standard glTF reader (fastgltf, which the game reads models with) finds wrong with a file, loading all of it and checking it
// against the specification: nothing, where it's sound.
std::string GltfProblem(const std::vector<std::uint8_t> &glb, std::size_t *channels = nullptr) {
    auto input = fastgltf::GltfDataBuffer::FromBytes(reinterpret_cast<const std::byte *>(glb.data()), glb.size());
    if (input.error() != fastgltf::Error::None) {
        return std::string(fastgltf::getErrorMessage(input.error()));
    }
    fastgltf::Parser parser;
    auto             asset = parser.loadGltf(input.get(), {}, fastgltf::Options::None, fastgltf::Category::All);
    if (asset.error() != fastgltf::Error::None) {
        return std::string(fastgltf::getErrorMessage(asset.error()));
    }
    if (const fastgltf::Error error = fastgltf::validate(asset.get()); error != fastgltf::Error::None) {
        return std::string(fastgltf::getErrorMessage(error));
    }
    if (channels != nullptr) {
        *channels = asset->animations.empty() ? 0 : asset->animations[0].channels.size();
    }
    return {};
}

std::vector<std::uint8_t> ReadAll(const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

const float kHalf = std::sqrt(0.5f);

std::vector<Channel> Transforms() {
    return {
        {0, 0, 0, {Key(0, {1, 0, 0, 0}), Key(10, {kHalf, kHalf, 0, 0}, {7, 0, 0}), Key(25, {kHalf, 0, -kHalf, 0})}},
        {1, 0, 1, {Key(0, {1, 1, 1, 0}), Key(40, {2, 0.5f, 1, 1})}},
        {3, 0, 2, {Key(5, {0.25f, -3, 12.5f, 0}, {0, 0xDEADBEEF, 1})}},
    };
}

TEST(StandardMotions, TransformsComeBackWordForWord) {
    const auto  glb = Glb(Transforms());
    std::string why;
    const auto  records = Decode(glb, &why);
    ASSERT_TRUE(records) << why;
    ExpectSame(Transforms(), *records);
    const Json doc = DocumentOf(glb);
    ASSERT_EQ(doc["animations"][0]["channels"].size(), 3u) << "rotation, scale and translation are glTF's own channels";
    EXPECT_EQ(doc["animations"][0]["channels"][1]["target"]["path"], "scale");
    EXPECT_EQ(doc["animations"][0]["channels"][2]["target"]["node"], 3);
    EXPECT_EQ(doc["nodes"].size(), 4u);
}

TEST(StandardMotions, RotationsAreInGltfsOrder) {
    const auto  glb = Glb({{0, 0, 0, {Key(0, {kHalf, 0, kHalf, 0})}}});
    const Json  doc = DocumentOf(glb);
    const Json &accessor = doc["accessors"][doc["animations"][0]["samplers"][0]["output"].get<std::size_t>()];
    EXPECT_EQ(accessor["type"], "VEC4");
    // The game's (w, -x, -y, -z), (√½, 0, √½, 0), is glTF's (x, y, z, w), (-0, -√½, -0, √½).
    const std::size_t view = accessor["bufferView"].get<std::size_t>();
    const std::size_t at = 20 + JsonSize(glb) + 8 + doc["bufferViews"][view].value("byteOffset", std::size_t{0});
    std::array<float, 4> xyzw{};
    std::memcpy(xyzw.data(), glb.data() + at, 16);
    EXPECT_EQ(Word(xyzw[0]), Word(-0.0f));
    EXPECT_EQ(xyzw[1], -kHalf);
    EXPECT_EQ(Word(xyzw[2]), Word(-0.0f));
    EXPECT_EQ(xyzw[3], kHalf);
    const auto records = Decode(glb);
    ASSERT_TRUE(records);
    EXPECT_EQ(records->keys[0], Key(0, {kHalf, 0, kHalf, 0}));
}

TEST(StandardMotions, TimesHaveTheirRange) {
    const Json doc = DocumentOf(Glb(Transforms()));
    for (const Json &sampler : doc["animations"][0]["samplers"]) {
        const Json &input = doc["accessors"][sampler["input"].get<std::size_t>()];
        ASSERT_TRUE(input.contains("min") && input.contains("max")) << "glTF requires an animation input's min and max";
        EXPECT_LE(input["min"][0].get<double>(), input["max"][0].get<double>());
        EXPECT_EQ(sampler["interpolation"], "LINEAR");
    }
    EXPECT_FLOAT_EQ(doc["accessors"][doc["animations"][0]["samplers"][0]["input"].get<std::size_t>()]["max"][0].get<float>(), 25.0f / 30.0f);
}

TEST(StandardMotions, WhatGltfHasNoChannelForKeepsItsWords) {
    // A camera's position, a material's alpha, a visibility, a vertex and a .mot's weights.
    const std::vector<Channel> channels{
        {0, 0, 30, {Key(0, {1, 2, 3, 0}), Key(9, {4, 5, 6, 0})}},
        {2, 0, 40, {Key(0, {0.5f, 0, 0, 0})}},
        {2, 0, 50, {Key(3, {1, 0, 0, 0}, {1, 2, 3})}},
        {1, 17, 12, {Key(0, {0, 1, 0, 0}), Key(4, {0, 2, 0, 0})}},
        {0, 2, 20, {Key(311, {75, 0, 0, 0}), Key(312, {25, 0, 0, 0})}},
    };
    const auto  glb = Glb(channels);
    std::string why;
    const auto  records = Decode(glb, &why);
    ASSERT_TRUE(records) << why;
    ExpectSame(channels, *records);
    const Json doc = DocumentOf(glb);
    EXPECT_FALSE(doc.contains("animations")) << "no glTF channel where there is no rotation, scale or translation";
    EXPECT_EQ(doc["extras"]["dark_cloud_motion"]["other"].size(), 5u);
}

TEST(StandardMotions, ChannelsWithoutKeysKeepTheirRows) {
    const std::vector<Channel> channels{{0, 0, 0, {}}, {1, 0, 2, {Key(0, {1, 2, 3, 0})}}, {2, 0, 200, {}}};
    std::string                why;
    const auto                 records = Decode(Glb(channels), &why);
    ASSERT_TRUE(records) << why;
    ExpectSame(channels, *records);
}

TEST(StandardMotions, KeysGltfCantHoldExactlyKeepTheirWords) {
    const float                nan = std::numeric_limits<float>::quiet_NaN();
    const std::vector<Channel> channels{
        {0, 0, 0, {Key(0, {1, 0, 0, 0}), Key(0, {1, 0, 0, 0})}},  // a frame twice
        {1, 0, 2, {Key(4, {1, 2, 3, 0}), Key(2, {1, 2, 3, 0})}},  // frames falling
        {2, 0, 2, {Key(0, {nan, 0, 0, 0})}},                      // not a number
        {3, 0, 0, {Key(0, {0.9f, 0, 0, 0})}},                     // not a unit rotation
        {4, 0, 1, {Key(0x7FFFFFF1u, {1, 1, 1, 0})}},              // a frame no float time brings back
        {5, 0, 0, {Key(0, {1, 0, 0, 0}), Key(30, {0, 1, 0, 0})}}, // glTF's
    };
    const auto  glb = Glb(channels);
    std::string why;
    const auto  records = Decode(glb, &why);
    ASSERT_TRUE(records) << why;
    ExpectSame(channels, *records);
    const Json doc = DocumentOf(glb);
    EXPECT_EQ(doc["animations"][0]["channels"].size(), 1u);
    EXPECT_EQ(doc["extras"]["dark_cloud_motion"]["other"].size(), 5u);
}

TEST(StandardMotions, WhatIsntOneIsRefused) {
    const auto  glb = Glb(Transforms());
    std::string why;

    EXPECT_FALSE(Decode({}, &why));
    EXPECT_FALSE(why.empty());

    auto bad = glb;
    bad[0] = 'X';
    EXPECT_FALSE(Decode(bad, &why)) << "not glTF";

    bad = glb;
    bad.resize(glb.size() - 40);
    EXPECT_FALSE(Decode(bad, &why)) << "cut short";

    Json doc = DocumentOf(glb);
    doc["extras"]["dark_cloud_motion"]["version"] = 2;
    EXPECT_FALSE(Decode(WithDocument(glb, doc), &why)) << "a later version";

    doc = DocumentOf(glb);
    doc["bufferViews"][0]["byteLength"] = 1u << 30;
    EXPECT_FALSE(Decode(WithDocument(glb, doc), &why)) << "a view past its buffer";

    doc = DocumentOf(glb);
    doc["animations"][0]["channels"][0]["target"]["node"] = 9;
    EXPECT_FALSE(Decode(WithDocument(glb, doc), &why)) << "a glTF channel on another frame than its row's";
    EXPECT_NE(why.find("frame"), std::string::npos) << why;

    doc = DocumentOf(glb);
    doc["animations"][0]["channels"].erase(2);
    EXPECT_FALSE(Decode(WithDocument(glb, doc), &why)) << "a channel missing";

    doc = DocumentOf(glb);
    doc["accessors"][0]["count"] = 99;
    EXPECT_FALSE(Decode(WithDocument(glb, doc), &why)) << "times fewer than the row's keys";

    doc = DocumentOf(glb);
    doc["animations"][0]["samplers"][0]["interpolation"] = "STEP";
    EXPECT_FALSE(Decode(WithDocument(glb, doc), &why)) << "not played as the game plays it";

    // A row saying more keys than any buffer holds is refused before anything is made for them.
    auto              huge = Glb({{0, 0, 30, {Key(0, {1, 2, 3, 0})}}});
    const Json        one = DocumentOf(huge);
    const std::size_t rows = one["extras"]["dark_cloud_motion"]["rows"].get<std::size_t>();
    const std::size_t at = 20 + JsonSize(huge) + 8 + one["bufferViews"][rows].value("byteOffset", std::size_t{0});
    const std::uint32_t many = 0x40000000u;
    std::memcpy(huge.data() + at + 12, &many, 4);
    EXPECT_FALSE(Decode(huge, &why));
}

TEST(StandardMotions, StandardReadersTakeThem) {
    std::size_t channels = 0;
    EXPECT_EQ(GltfProblem(Glb(Transforms()), &channels), "");
    EXPECT_EQ(channels, 3u);
    EXPECT_EQ(GltfProblem(Glb({{0, 0, 30, {Key(0, {1, 2, 3, 0})}}, {1, 0, 0, {}}}), &channels), "") << "a motion with no glTF channel";
    EXPECT_EQ(channels, 0u);
}

// Every motion a setup converted, read by the game from its glTF, is its records in motion_records.bin, word for word, and a standard
// reader takes every file.
TEST(StandardMotions, EveryMotionInTheDataIsItsRecords) {
    const char *root = std::getenv("DC_MODEL_DATA");
    if (root == nullptr) {
        GTEST_SKIP() << "Set DC_MODEL_DATA to data the converter has set up";
    }
    const std::filesystem::path base(root);
    if (!std::filesystem::exists(base / "motions")) {
        GTEST_SKIP() << "DC_MODEL_DATA has no motions/: set it up again with this converter";
    }
    const Json                      index = Json::parse(ReadAll(base / "models.json"));
    const std::vector<std::uint8_t> store = ReadAll(base / "motion_records.bin");
    std::map<std::string, std::shared_ptr<const Records>> files;
    std::size_t                                           entries = 0;
    for (const auto &[alias, entry] : index.items()) {
        const std::string kind = entry.value("kind", "");
        if (!entry.contains("records") || entry["records"].contains("matrices") || (kind != "animations" && kind != "motion_channels")) {
            continue;
        }
        ASSERT_TRUE(entry.contains("motion")) << alias << " has records but no glTF";
        const std::string path = entry["motion"].get<std::string>();
        auto             &records = files[path];
        if (!records) {
            const std::vector<std::uint8_t> glb = ReadAll(base / path);
            std::string                     why;
            records = Decode(glb, &why);
            ASSERT_TRUE(records) << path << ": " << why;
            EXPECT_EQ(GltfProblem(glb), "") << path;
        }
        const Json         &place = entry["records"];
        const std::size_t   offset = place["offset"].get<std::size_t>();
        const std::size_t   rows = place["channels"].get<std::size_t>();
        const std::size_t   keys = place["keys"].get<std::size_t>();
        ASSERT_LE(offset + (rows * 4 + keys * 8) * 4, store.size()) << alias;
        Records expected;
        expected.channels.resize(rows);
        expected.keys.resize(keys);
        std::memcpy(expected.channels.data(), store.data() + offset, rows * 16);
        std::memcpy(expected.keys.data(), store.data() + offset + rows * 16, keys * 32);
        EXPECT_EQ(records->channels, expected.channels) << alias;
        EXPECT_EQ(records->keys, expected.keys) << alias;
        entries++;
    }
    EXPECT_GT(entries, 0u);
    std::println("{} motions read from {} files, each its records", entries, files.size());
}

TEST(StandardMotions, ChannelsThatWouldBeBadGltfKeepTheirWords) {
    const std::vector<Channel> channels{
        {5000, 0, 0, {Key(0, {1, 0, 0, 0})}},              // a frame past any model's: a node for every frame up to it
        {0xFFFFFFFFu, 0, 2, {Key(0, {1, 2, 3, 0})}},        // one whose node number would wrap
        {2, 0, 1, {Key(0, {1, 1, 1, 0})}},                  // glTF's
        {2, 1, 1, {Key(0, {2, 2, 2, 0})}},                  // the same frame's scale again: glTF allows one channel a node and path
    };
    const auto  glb = Glb(channels);
    std::string why;
    const auto  records = Decode(glb, &why);
    ASSERT_TRUE(records) << why;
    ExpectSame(channels, *records);
    const Json doc = DocumentOf(glb);
    EXPECT_EQ(doc["animations"][0]["channels"].size(), 1u);
    EXPECT_EQ(doc["nodes"].size(), 3u);
    EXPECT_EQ(GltfProblem(glb), "");
}

TEST(StandardMotions, OnlyTheConvertersNamesAreItsFiles) {
    const std::vector<std::uint32_t> words = Words(Transforms());
    EXPECT_TRUE(noktus::convert::IsMotionGlbPath(noktus::convert::MotionGlbPath(words)));
    EXPECT_FALSE(noktus::convert::IsMotionGlbPath("motions/walk.glb"));
    EXPECT_FALSE(noktus::convert::IsMotionGlbPath("motions/0123456789abcdef-.glb"));
    EXPECT_FALSE(noktus::convert::IsMotionGlbPath("motions/0123456789ABCDEF-12.glb"));
    EXPECT_FALSE(noktus::convert::IsMotionGlbPath("other/0123456789abcdef-12.glb"));
}

TEST(StandardMotions, MalformedPartsAreRefused) {
    const auto  glb = Glb(Transforms());
    std::string why;
    Json        doc = DocumentOf(glb);
    doc["extras"]["dark_cloud_motion"]["other"] = Json::array({Json::array({0, "views", 1})});
    EXPECT_FALSE(Decode(WithDocument(glb, doc), &why)) << "an other channel that isn't views";

    doc = DocumentOf(glb);
    doc["extras"]["dark_cloud_motion"]["fourths"] = doc["extras"]["dark_cloud_motion"]["rows"];
    EXPECT_FALSE(Decode(WithDocument(glb, doc), &why)) << "fourths of another count than the keys'";

    doc = DocumentOf(glb);
    doc["extras"]["dark_cloud_motion"]["version"] = "1";
    EXPECT_FALSE(Decode(WithDocument(glb, doc), &why)) << "a version that isn't a number";

    doc = DocumentOf(glb);
    doc["bufferViews"][0]["byteOffset"] = 2;
    EXPECT_FALSE(Decode(WithDocument(glb, doc), &why)) << "a view not on a word";
}

// A file cut short anywhere, or any byte of it changed, is refused or read, never read past (run under a sanitizer to be sure of it).
TEST(StandardMotions, DamageAnywhereIsSafe) {
    const auto glb = Glb(Transforms());
    for (std::size_t size = 0; size < glb.size(); size++) {
        const std::vector<std::uint8_t> cut(glb.begin(), glb.begin() + static_cast<std::ptrdiff_t>(size));
        EXPECT_FALSE(Decode(cut)) << "cut to " << size;
    }
    for (std::size_t at = 0; at < glb.size(); at++) {
        for (const std::uint8_t change : {std::uint8_t{0x01}, std::uint8_t{0x80}, std::uint8_t{0xFF}}) {
            auto bad = glb;
            bad[at] ^= change;
            const auto records = Decode(bad);
            if (records) {
                EXPECT_LE(records->keys.size(), bad.size() / 4) << at;
            }
        }
    }
}

} // namespace
