#include "memory_card_icon.hpp"

#include <cmath>
#include <cstdint>

#include "model_records.hpp"

namespace noktus::convert {

using Json = nlohmann::json;

namespace {

float Fixed(std::span<const unsigned char> data, std::size_t at) {
    if (at + 2 > data.size()) {
        Fail("a memory card icon ends early");
    }
    return static_cast<float>(static_cast<std::int16_t>(Half(data, at))) / 4096.0f;
}

std::uint16_t Colour(std::span<const unsigned char> data, std::size_t at) {
    if (at + 2 > data.size()) {
        Fail("a memory card icon's picture ends early");
    }
    return Half(data, at);
}

// The picture's 128x128 colours, read only to be sure the icon is whole.
void CheckPicture(std::span<const unsigned char> data, std::size_t at, bool compressed) {
    constexpr std::size_t kTexels = 128 * 128;
    std::size_t           texels = 0;
    if (compressed) {
        const std::size_t length = Word(data, at);
        at += 4;
        const std::size_t end = at + length;
        if (end > data.size()) {
            Fail("a memory card icon's picture reaches past its end");
        }
        while (at < end && texels < kTexels) {
            const std::uint16_t count = Colour(data, at);
            at += 2;
            if ((count & 0x8000) != 0) {
                const std::size_t literal = 0x10000 - count;
                for (std::size_t i = 0; i < literal; i++) {
                    Colour(data, at);
                    at += 2;
                    texels++;
                }
            } else {
                Colour(data, at);
                at += 2;
                texels += count;
            }
            if (at > end || texels > kTexels) {
                Fail("a memory card icon's picture has a wrong run");
            }
        }
        if (at != end) {
            Fail("a memory card icon's picture has runs after its end");
        }
    } else {
        for (; texels < kTexels; texels++) {
            Colour(data, at);
            at += 2;
        }
    }
    if (texels != kTexels) {
        Fail("a memory card icon's picture is short");
    }
}

} // namespace

GltfDocument MemoryCardIcon(std::span<const unsigned char> data, const std::string &image_uri) {
    const std::size_t shapes = Word(data, 4);
    const std::size_t count = Word(data, 16);
    if (Word(data, 0) != 0x10000 || shapes < 1 || shapes > 16 || count == 0 || count % 3 != 0 || count > 1'000'000) {
        Fail("not a memory card icon this can read");
    }
    const std::size_t stride = shapes * 8 + 16;
    if (20 + count * stride > data.size()) {
        Fail("a memory card icon's vertices reach past its end");
    }
    // The icon's y and z point the other way from glTF's.
    const auto sign = [](std::size_t component) { return component == 0 ? 1.0f : -1.0f; };
    std::vector<float>              positions;
    std::vector<std::vector<float>> targets(shapes - 1);
    std::vector<float>              normals;
    std::vector<float>              uvs;
    std::vector<float>              colours;
    for (std::size_t vertex = 0; vertex < count; vertex++) {
        const std::size_t at = 20 + vertex * stride;
        for (std::size_t c = 0; c < 3; c++) {
            positions.push_back(Fixed(data, at + c * 2) * sign(c));
        }
        for (std::size_t shape = 0; shape + 1 < shapes; shape++) {
            for (std::size_t c = 0; c < 3; c++) {
                const float value = Fixed(data, at + (shape + 1) * 8 + c * 2) * sign(c);
                targets[shape].push_back(value - positions[positions.size() - 3 + c]);
            }
        }
        const std::size_t    normal_at = at + shapes * 8;
        std::array<float, 3> normal{};
        for (std::size_t c = 0; c < 3; c++) {
            normal[c] = Fixed(data, normal_at + c * 2) * sign(c);
        }
        float squares = -0.0f;
        for (const float v : normal) {
            squares += v * v;
        }
        const float length = std::sqrt(squares);
        if (length > 1e-20f) {
            for (float &v : normal) {
                v /= length;
            }
        } else {
            normal = {0, 1, 0};
        }
        normals.insert(normals.end(), normal.begin(), normal.end());
        uvs.push_back(Fixed(data, normal_at + 8));
        uvs.push_back(Fixed(data, normal_at + 10));
        for (std::size_t c = 0; c < 4; c++) {
            colours.push_back(static_cast<float>(data[normal_at + 12 + c]) / 255.0f);
        }
    }
    std::size_t       at = 20 + count * stride;
    const std::size_t frames = Word(data, at + 16);
    Json              animation_header = {{"frame_length", Word(data, at + 4)}, {"speed", double(Floats(data, at + 8, 1)[0])}, {"offset", Word(data, at + 12)}};
    at += 20;
    if (frames > 1024) {
        Fail("a memory card icon with too many animation frames");
    }
    Json animation = Json::array();
    for (std::size_t f = 0; f < frames; f++) {
        const std::size_t shape = Word(data, at);
        const std::size_t keys = Word(data, at + 4);
        at += 8;
        if (shape >= shapes || keys > 1024) {
            Fail("a memory card icon animates a shape it hasn't");
        }
        Json list = Json::array();
        for (std::size_t k = 0; k < keys; k++) {
            const std::vector<float> key = Floats(data, at, 2);
            if (shapes == 1 && key[1] != 1.0f) {
                Fail("a memory card icon whose one shape's weight changes");
            }
            list.push_back({double(key[0]), double(key[1])});
            at += 8;
        }
        animation.push_back({{"shape", shape}, {"keys", std::move(list)}});
    }
    CheckPicture(data, at, (Word(data, 8) & 8) != 0);

    GltfBuilder       gltf;
    const std::size_t position = gltf.Accessor(positions, 3, "VEC3", true);
    const std::size_t normal = gltf.Accessor(normals, 3, "VEC3", false);
    const std::size_t uv = gltf.Accessor(uvs, 2, "VEC2", false);
    const std::size_t colour = gltf.Accessor(colours, 4, "VEC4", false);
    gltf.doc["images"] = Json::array({{{"uri", image_uri}}});
    gltf.doc["textures"] = Json::array({{{"source", 0}}});
    gltf.doc["materials"] =
        Json::array({{{"pbrMetallicRoughness", {{"baseColorTexture", {{"index", 0}}}, {"metallicFactor", 0}, {"roughnessFactor", 1}}}, {"doubleSided", true}}});
    Json primitive = {{"attributes", {{"POSITION", position}, {"NORMAL", normal}, {"TEXCOORD_0", uv}, {"COLOR_0", colour}}}, {"mode", 4}, {"material", 0}};
    Json mesh = {{"primitives", Json::array()}};
    if (shapes > 1) {
        Json morphs = Json::array();
        for (const std::vector<float> &target : targets) {
            morphs.push_back({{"POSITION", gltf.Accessor(target, 3, "VEC3", true)}});
        }
        primitive["targets"] = std::move(morphs);
        mesh["weights"] = Json(std::vector<double>(shapes - 1, 0.0));
        animation_header["frames"] = std::move(animation);
        mesh["extras"] = {{"icon_animation", std::move(animation_header)}};
    }
    mesh["primitives"].push_back(std::move(primitive));
    gltf.doc["meshes"] = Json::array({std::move(mesh)});
    gltf.doc["nodes"] = Json::array({{{"name", "memory_card_icon"}, {"mesh", 0}}});
    gltf.doc["scenes"][0]["nodes"] = Json::array({0});
    GltfDocument document = gltf.Finish();
    Embed(document);
    return document;
}

} // namespace noktus::convert
