#include "game/model_data.hpp"

#include <algorithm>
#include <cstring>
#include <format>

#include "data/model_meshes.hpp"
#include "data/mesh_records.hpp"

namespace dc::game {

namespace {

constexpr std::size_t Rounded(std::size_t bytes) {
    return (bytes + 15) & ~std::size_t{15};
}

std::uint32_t WordAt(const u_int *mdt, std::size_t offset) {
    std::uint32_t value = 0;
    std::memcpy(&value, reinterpret_cast<const std::uint8_t *>(mdt) + offset, 4);
    return value;
}

} // namespace

std::optional<ModelSource> ModelSourceOfMDT(const u_int *mdt) {
    if (mdt == nullptr) {
        return std::nullopt;
    }
    const auto        *header = reinterpret_cast<const MDT_HEADER *>(mdt);
    const std::size_t  size = header->size;
    const auto        *bytes = reinterpret_cast<const std::uint32_t *>(mdt);
    const auto         words = [&](std::size_t offset, std::size_t count) { return std::span(bytes + offset / 4, count); };
    // An offset the model uses that's negative, past the size or not on a word can't be read as the game reads it; one it doesn't use is
    // never read.
    const auto readable = [&](int offset) { return offset >= 0 && static_cast<std::size_t>(offset) <= size && offset % 4 == 0; };
    if (!readable(header->mesh_ofs)) {
        return std::nullopt;
    }
    ModelSource        source{};
    source.counts[0] = header->vertex_num;
    source.counts[1] = header->normal[0];
    source.counts[2] = header->colour_count;
    source.counts[3] = header->uv[0];
    source.counts[4] = std::max(header->uv[2], 0);
    source.has_uvs = header->uv[1] > 0;
    source.has_colours = header->colour_ofs > 0;
    // The strips as View (visualvu1.cpp) reads them: their count the mesh section's third word, the first at its fifth.
    const std::size_t mesh = static_cast<std::size_t>(header->mesh_ofs);
    if (mesh + 16 > size) {
        return std::nullopt;
    }
    source.strip_count = static_cast<int>(WordAt(mdt, mesh + 8));
    const std::size_t corner_words = source.has_colours ? 4 : 3;
    std::size_t       reach[4] = {static_cast<std::size_t>(std::max(source.counts[0], 0)), static_cast<std::size_t>(std::max(source.counts[1], 0)),
                                  static_cast<std::size_t>(std::max(source.has_uvs ? source.counts[3] : source.counts[0], 0)),
                                  static_cast<std::size_t>(std::max(source.counts[2], 0))};
    std::size_t       at = mesh + 16;
    for (int strip = 0; strip < source.strip_count; strip++) {
        if (at + 12 > size) {
            return std::nullopt;
        }
        const std::size_t corners = WordAt(mdt, at + 4);
        at += 12;
        if (corners > (size - at) / (corner_words * 4)) {
            return std::nullopt;
        }
        for (std::size_t corner = 0; corner < corners; corner++, at += corner_words * 4) {
            for (std::size_t s = 0; s < corner_words; s++) {
                // A position's entry stands in for a missing texture coordinate's.
                const std::size_t stream = s == 2 && !source.has_uvs ? 0 : s;
                reach[stream] = std::max(reach[stream], std::size_t{WordAt(mdt, at + s * 4)} + 1);
            }
        }
    }
    if (!source.has_uvs) {
        reach[2] = 0;
    }
    const std::size_t offsets[4] = {static_cast<std::size_t>(header->vertex_ofs), static_cast<std::size_t>(header->normal[1]),
                                    static_cast<std::size_t>(header->uv[1]), static_cast<std::size_t>(header->colour_ofs)};
    const int signed_offsets[4] = {header->vertex_ofs, header->normal[1], header->uv[1], header->colour_ofs};
    for (std::size_t s = 0; s < 4; s++) {
        if ((s == 2 && !source.has_uvs) || (s == 3 && !source.has_colours) || reach[s] == 0) {
            continue;
        }
        if (!readable(signed_offsets[s]) || offsets[s] + reach[s] * 16 > size) {
            return std::nullopt;
        }
    }
    source.vertex = words(offsets[0], reach[0] * 4);
    source.normal = words(offsets[1], reach[1] * 4);
    if (source.has_uvs) {
        source.uv = words(offsets[2], reach[2] * 4);
    }
    if (source.has_colours) {
        source.colour = words(offsets[3], reach[3] * 4);
    }
    const std::size_t materials = static_cast<std::size_t>(header->info_ofs);
    if (source.counts[4] > 0 && (!readable(header->info_ofs) || materials + std::size_t(source.counts[4]) * 96 > size)) {
        return std::nullopt;
    }
    source.materials = words(materials, std::size_t(source.counts[4]) * 24);
    source.strips = words(mesh + 16, (at - mesh - 16) / 4);
    source.key = data::model_meshes::KeyOf(mdt).value_or("");
    return source;
}

ModelSource ModelSourceOfRecords(const data::mesh_records::Records &records) {
    ModelSource source{};
    for (std::size_t i = 0; i < 5; i++) {
        source.counts[i] = static_cast<int>(records.counts[i]);
    }
    const auto flat = [](const std::vector<std::array<std::uint32_t, 4>> &entries) { return std::span(entries.data()->data(), entries.size() * 4); };
    source.vertex = records.positions.empty() ? std::span<const std::uint32_t>() : flat(records.positions);
    source.normal = records.normals.empty() ? std::span<const std::uint32_t>() : flat(records.normals);
    source.uv = records.uvs.empty() ? std::span<const std::uint32_t>() : flat(records.uvs);
    source.colour = records.colours.empty() ? std::span<const std::uint32_t>() : flat(records.colours);
    source.materials = records.materials;
    source.strips = records.strips;
    source.strip_count = static_cast<int>(records.strip_count);
    source.has_uvs = records.has_uvs;
    source.has_colours = records.has_colours;
    source.key = records.key;
    return source;
}

std::size_t ModelDataBytes(const ModelSource &source) {
    return Rounded(sizeof(ModelData)) + Rounded(source.vertex.size_bytes()) + Rounded(source.normal.size_bytes()) +
           Rounded(source.uv.size_bytes()) + Rounded(source.colour.size_bytes()) + Rounded(source.materials.size_bytes()) +
           Rounded(source.strips.size_bytes());
}

ModelData *PlaceModelData(void *memory, const ModelSource &source) {
    auto      *at = static_cast<std::uint8_t *>(memory);
    auto      *model = new (at) ModelData{};
    at += Rounded(sizeof(ModelData));
    const auto take = [&](std::span<const std::uint32_t> words) {
        std::uint8_t *place = at;
        if (!words.empty()) {
            std::memcpy(place, words.data(), words.size_bytes());
        }
        at += Rounded(words.size_bytes());
        return place;
    };
    model->vertex_num = source.counts[0];
    model->normal_num = source.counts[1];
    model->colour_count = source.counts[2];
    model->uv_num = source.counts[3];
    model->material_num = source.counts[4];
    model->vertex = reinterpret_cast<sceVu0FVECTOR *>(take(source.vertex));
    model->vertex_held = static_cast<int>(source.vertex.size() / 4);
    model->normal = reinterpret_cast<sceVu0FVECTOR *>(take(source.normal));
    model->normal_held = static_cast<int>(source.normal.size() / 4);
    model->uv = source.has_uvs ? reinterpret_cast<sceVu0FVECTOR *>(take(source.uv)) : model->vertex;
    model->uv_held = source.has_uvs ? static_cast<int>(source.uv.size() / 4) : model->vertex_held;
    model->colour = source.has_colours ? reinterpret_cast<sceVu0FVECTOR *>(take(source.colour)) : nullptr;
    model->colour_held = static_cast<int>(source.colour.size() / 4);
    model->materials = reinterpret_cast<MDT_MATERIAL *>(take(source.materials));
    model->strips = reinterpret_cast<u_int *>(take(source.strips));
    model->strip_count = source.strip_count;
    model->strip_words = static_cast<int>(source.strips.size());
    model->corner_words = source.has_colours ? 4 : 3;
    const std::size_t key = std::min(source.key.size(), sizeof(model->mesh_key) - 1);
    std::memcpy(model->mesh_key, source.key.data(), key);
    model->mesh_key[key] = '\0';
    return model;
}

std::string ModelDataDiffers(const ModelData &a, const ModelData &b) {
    if (a.vertex_num != b.vertex_num || a.normal_num != b.normal_num || a.colour_count != b.colour_count || a.uv_num != b.uv_num ||
        a.material_num != b.material_num) {
        return "counts";
    }
    const auto same = [](const void *x, const void *y, std::size_t bytes) { return bytes == 0 || std::memcmp(x, y, bytes) == 0; };
    if (a.vertex_held != b.vertex_held || !same(a.vertex, b.vertex, std::size_t(a.vertex_held) * 16)) {
        return "positions";
    }
    if (a.normal_held != b.normal_held || !same(a.normal, b.normal, std::size_t(a.normal_held) * 16)) {
        return "normals";
    }
    if ((a.uv == a.vertex) != (b.uv == b.vertex) || a.uv_held != b.uv_held || !same(a.uv, b.uv, std::size_t(a.uv_held) * 16)) {
        return "texture coordinates";
    }
    if ((a.colour == nullptr) != (b.colour == nullptr) || a.colour_held != b.colour_held || !same(a.colour, b.colour, std::size_t(a.colour_held) * 16)) {
        return "colours";
    }
    if (!same(a.materials, b.materials, std::size_t(a.material_num) * sizeof(MDT_MATERIAL))) {
        return "materials";
    }
    if (a.strip_count != b.strip_count || a.strip_words != b.strip_words || a.corner_words != b.corner_words ||
        !same(a.strips, b.strips, std::size_t(a.strip_words) * 4)) {
        return "strips";
    }
    if (std::strcmp(a.mesh_key, b.mesh_key) != 0) {
        return std::format("keys ({} and {})", a.mesh_key, b.mesh_key);
    }
    return {};
}

std::optional<CollisionSource> CollisionSourceOfMDT(const u_int *mdt) {
    if (mdt == nullptr) {
        return std::nullopt;
    }
    const auto        *header = reinterpret_cast<const MDT_HEADER *>(mdt);
    const std::size_t  size = header->size;
    const auto        *bytes = reinterpret_cast<const std::uint32_t *>(mdt);
    CollisionSource    source{};
    const auto         readable = [&](int offset) { return offset >= 0 && static_cast<std::size_t>(offset) <= size && offset % 4 == 0; };
    if (!readable(header->mesh_ofs) || (header->vertex_num > 0 && !readable(header->vertex_ofs)) || (header->info_ofs != 0 && !readable(header->info_ofs))) {
        return std::nullopt;
    }
    source.vertex_num = std::max(header->vertex_num, 0);
    const std::size_t vertices = static_cast<std::size_t>(header->vertex_ofs);
    // The triangles' set: two words, then five words a triangle, after the section's four.
    const std::size_t set = static_cast<std::size_t>(header->mesh_ofs) + 16;
    if (vertices + std::size_t(source.vertex_num) * 16 > size || set + 8 > size) {
        return std::nullopt;
    }
    const std::size_t polys = WordAt(mdt, set + 4);
    if (polys > (size - set - 8) / 20) {
        return std::nullopt;
    }
    source.vertex = std::span(bytes + vertices / 4, std::size_t(source.vertex_num) * 4);
    source.polys = std::span(bytes + (set + 8) / 4, polys * 5);
    source.has_info = header->info_ofs != 0;
    std::size_t info = 0;
    // A triangle naming a position the mesh doesn't hold is left out (PlaceCollisionData), the rest of the mesh kept: retail read whatever
    // lay there.
    for (std::size_t i = 0; i < polys; i++) {
        const std::uint32_t *poly = &source.polys[i * 5];
        if (poly[0] >= std::uint32_t(source.vertex_num) || poly[1] >= std::uint32_t(source.vertex_num) || poly[2] >= std::uint32_t(source.vertex_num)) {
            continue;
        }
        if (static_cast<std::int32_t>(poly[3]) >= 0) {
            info = std::max(info, std::size_t{poly[3]} + 1);
        }
    }
    if (source.has_info) {
        // As many as the MDT holds: a triangle naming one past its end has none (CreateCollisionMDT), where retail read past it.
        const auto at = static_cast<std::size_t>(header->info_ofs);
        info = at < size ? std::min(info, (size - at) / 16) : 0;
        source.info = std::span(bytes + at / 4, info * 4);
    }
    return source;
}

CollisionSource CollisionSourceOfRecords(const data::mesh_records::Records &records) {
    CollisionSource source{};
    source.vertex_num = static_cast<int>(records.vertex_count);
    source.vertex = records.positions.empty() ? std::span<const std::uint32_t>() : std::span(records.positions.data()->data(), records.positions.size() * 4);
    source.polys = records.polygons.empty() ? std::span<const std::uint32_t>() : std::span(records.polygons.data()->data(), records.polygons.size() * 5);
    source.info = records.info.empty() ? std::span<const std::uint32_t>() : std::span(records.info.data()->data(), records.info.size() * 4);
    source.has_info = records.has_info;
    return source;
}

std::size_t CollisionDataBytes(const CollisionSource &source) {
    return Rounded(sizeof(CollisionData)) + Rounded(source.vertex.size_bytes()) + Rounded(source.polys.size_bytes()) + Rounded(source.info.size_bytes());
}

CollisionData *PlaceCollisionData(void *memory, const CollisionSource &source) {
    auto      *at = static_cast<std::uint8_t *>(memory);
    auto      *collision = new (at) CollisionData{};
    at += Rounded(sizeof(CollisionData));
    const auto take = [&](std::span<const std::uint32_t> words) {
        std::uint8_t *place = at;
        if (!words.empty()) {
            std::memcpy(place, words.data(), words.size_bytes());
        }
        at += Rounded(words.size_bytes());
        return place;
    };
    collision->vertex_num = source.vertex_num;
    collision->vertex = reinterpret_cast<sceVu0FVECTOR *>(take(source.vertex));
    // Only the triangles whose positions it holds.
    collision->polys = reinterpret_cast<MDT_CPOLY *>(at);
    collision->poly_num = 0;
    for (std::size_t i = 0; i + 5 <= source.polys.size(); i += 5) {
        const std::uint32_t *poly = &source.polys[i];
        const auto           held = static_cast<std::uint32_t>(std::max(source.vertex_num, 0));
        if (poly[0] < held && poly[1] < held && poly[2] < held) {
            std::memcpy(&collision->polys[collision->poly_num++], poly, sizeof(MDT_CPOLY));
        }
    }
    at += Rounded(source.polys.size_bytes());
    collision->info_held = static_cast<int>(source.info.size() / 4);
    collision->info = source.has_info ? reinterpret_cast<u_long128 *>(take(source.info)) : nullptr;
    return collision;
}

std::string CollisionDataDiffers(const CollisionData &a, const CollisionData &b) {
    const auto same = [](const void *x, const void *y, std::size_t bytes) { return bytes == 0 || std::memcmp(x, y, bytes) == 0; };
    if (a.vertex_num != b.vertex_num || !same(a.vertex, b.vertex, std::size_t(a.vertex_num) * 16)) {
        return "positions";
    }
    if (a.poly_num != b.poly_num || !same(a.polys, b.polys, std::size_t(a.poly_num) * sizeof(MDT_CPOLY))) {
        return "triangles";
    }
    if ((a.info == nullptr) != (b.info == nullptr) || a.info_held != b.info_held || !same(a.info, b.info, std::size_t(a.info_held) * 16)) {
        return std::format("attribute records ({} and {} held, {} and {})", a.info_held, b.info_held, a.info != nullptr, b.info != nullptr);
    }
    return {};
}

} // namespace dc::game
