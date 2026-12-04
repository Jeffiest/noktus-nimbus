#include "data/mesh_records.hpp"

#include <algorithm>
#include <cstring>
#include <mutex>
#include <print>
#include <string>
#include <string_view>
#include <unordered_map>

#include <simdjson.h>

#include "data/data_read.hpp"
#include "dcdata.hpp"

namespace dc::data::mesh_records {

namespace {

struct View {
    std::uint64_t offset = 0;
    std::uint64_t length = 0;
    std::uint64_t buffer = 0;
};

// A bundle's buffer and its views, as its glTF says.
struct Bundle {
    std::string       bin;
    std::vector<View> views;
};

std::mutex                                                lock;
simdjson::ondemand::parser                                parser; // under lock
std::uint64_t                                             generation = ~0ull;
std::unordered_map<std::string, std::shared_ptr<Bundle>> bundles; // null where the glTF can't be read

std::string OnDisk(std::string_view path) {
    return dcdata::PublishedPath(path, [](std::string_view prefix) { return DataFileExists(prefix); });
}

// A URI's %XX escapes, as glTF's relative URIs may have them.
std::string Decoded(std::string_view uri) {
    std::string out;
    for (std::size_t i = 0; i < uri.size(); i++) {
        const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
        if (uri[i] == '%' && i + 2 < uri.size() && digit(uri[i + 1]) >= 0 && digit(uri[i + 2]) >= 0) {
            out.push_back(static_cast<char>(digit(uri[i + 1]) * 16 + digit(uri[i + 2])));
            i += 2;
        } else {
            out.push_back(uri[i]);
        }
    }
    return out;
}

// Only the first buffer's name and the views: the rest of the glTF (a character's animations are most of it) is passed over. Records lie
// in the first buffer, the one the converter's bundles have.
std::shared_ptr<Bundle> ReadBundle(const std::string &bundle) {
    const std::string         path = OnDisk(bundle);
    std::vector<std::uint8_t> bytes;
    if (!DataReadReadFile(path, bytes)) {
        return nullptr;
    }
    const std::size_t size = bytes.size();
    bytes.resize(size + simdjson::SIMDJSON_PADDING);
    // A character's glTF grows the reader's index (about 4 bytes a byte read): given back rather than kept, as model_scenes does.
    struct Shrink {
        ~Shrink() {
            if (parser.capacity() > (std::size_t{4} << 20)) {
                parser = simdjson::ondemand::parser();
            }
        }
    } shrink;
    auto out = std::make_shared<Bundle>();
    try {
        simdjson::ondemand::document document = parser.iterate(simdjson::padded_string_view(bytes.data(), size, bytes.size()));
        std::string                  uri;
        for (auto field : document.get_object()) {
            const std::string_view key = field.unescaped_key();
            if (key == "buffers") {
                for (auto buffer : field.value().get_array()) {
                    if (uri.empty()) {
                        uri = std::string(std::string_view(buffer["uri"].get_string()));
                    }
                }
            } else if (key == "bufferViews") {
                for (auto item : field.value().get_array()) {
                    View view;
                    for (auto part : item.get_object()) {
                        const std::string_view name = part.unescaped_key();
                        if (name == "byteOffset") {
                            view.offset = part.value().get_uint64();
                        } else if (name == "byteLength") {
                            view.length = part.value().get_uint64();
                        } else if (name == "buffer") {
                            view.buffer = part.value().get_uint64();
                        }
                    }
                    out->views.push_back(view);
                }
            }
        }
        if (!document.at_end() || uri.empty()) {
            return nullptr;
        }
        out->bin = path.substr(0, path.rfind('/') + 1) + Decoded(uri);
    } catch (const simdjson::simdjson_error &error) {
        std::println(stderr, "{} can't be read: {}", path, error.what());
        return nullptr;
    }
    return out;
}

std::shared_ptr<Bundle> FindBundle(const std::string &bundle) {
    if (const std::uint64_t now = DataReadGeneration(); generation != now) {
        bundles.clear();
        generation = now;
    }
    const auto found = bundles.find(bundle);
    if (found != bundles.end()) {
        return found->second;
    }
    return bundles[bundle] = ReadBundle(bundle);
}

// Whether the strips' words are whole and every corner names entries the streams hold, so a reader can index them unchecked.
bool StripsFit(const Records &records) {
    const std::size_t corner_words = records.has_colours ? 4 : 3;
    const std::size_t uvs = records.has_uvs ? records.uvs.size() : records.positions.size();
    std::size_t       at = 0;
    for (std::uint32_t strip = 0; strip < records.strip_count; strip++) {
        if (at + 3 > records.strips.size()) {
            return false;
        }
        const std::uint32_t corners = records.strips[at + 1];
        const std::uint32_t material = records.strips[at + 2];
        if (material != ~0u && material >= records.counts[4]) {
            return false;
        }
        at += 3;
        if (corners > (records.strips.size() - at) / corner_words) {
            return false;
        }
        for (std::uint32_t corner = 0; corner < corners; corner++, at += corner_words) {
            const std::uint32_t *ids = &records.strips[at];
            if (ids[0] >= records.positions.size() || ids[1] >= records.normals.size() || ids[2] >= uvs ||
                (records.has_colours && ids[3] >= records.colours.size())) {
                return false;
            }
        }
    }
    return at == records.strips.size();
}

// Whether every triangle names positions held and an attribute record held (or none, negative), so a query can index them unchecked.
bool CollisionFits(const Records &records) {
    for (const std::array<std::uint32_t, 5> &polygon : records.polygons) {
        if (polygon[0] >= records.positions.size() || polygon[1] >= records.positions.size() || polygon[2] >= records.positions.size()) {
            return false;
        }
        const auto info = static_cast<std::int32_t>(polygon[3]);
        if (records.has_info && info >= 0 && static_cast<std::size_t>(info) >= records.info.size()) {
            return false;
        }
    }
    return true;
}

} // namespace

std::shared_ptr<const Records> Read(const model_scenes::Scene &scene, std::uint32_t mesh) {
    if (mesh >= scene.meshes.size() || !scene.meshes[mesh]) {
        return nullptr;
    }
    const model_scenes::RecordViews &views = *scene.meshes[mesh];
    std::shared_ptr<Bundle>          bundle;
    {
        std::lock_guard guard(lock);
        bundle = FindBundle(scene.bundle);
    }
    if (!bundle) {
        return nullptr;
    }
    auto records = std::make_shared<Records>();
    // A mesh's views lie together (the converter writes them one after another): read as one range of the buffer.
    std::uint64_t low = ~0ull;
    std::uint64_t high = 0;
    for (const std::optional<std::uint32_t> index :
         {views.positions, views.normals, views.uvs, views.colours, views.materials, views.strips, views.polygons, views.info}) {
        if (!index) {
            continue;
        }
        if (*index >= bundle->views.size() || bundle->views[*index].buffer != 0) {
            return nullptr;
        }
        low = std::min(low, bundle->views[*index].offset);
        high = std::max(high, bundle->views[*index].offset + bundle->views[*index].length);
    }
    if (low > high) {
        return nullptr;
    }
    std::vector<std::uint8_t> range(high - low);
    if (!range.empty() && !DataReadReadRange(bundle->bin, low, range)) {
        return nullptr;
    }
    const auto read = [&](std::optional<std::uint32_t> index, std::size_t unit, auto &out) {
        if (!index) {
            return true;
        }
        const View &view = bundle->views[*index];
        if (view.length % unit != 0) {
            return false;
        }
        out.resize(view.length / sizeof(out[0]));
        if (view.length != 0) {
            std::memcpy(out.data(), range.data() + (view.offset - low), view.length);
        }
        return true;
    };
    if (views.collision) {
        records->collision = true;
        records->vertex_count = views.vertex_count;
        records->has_info = views.info.has_value();
        if (!read(views.positions, 16, records->positions) || !read(views.polygons, 20, records->polygons) || !read(views.info, 16, records->info) ||
            records->positions.size() != views.vertex_count || records->polygons.size() != views.polygon_count || !CollisionFits(*records)) {
            return nullptr;
        }
        return records;
    }
    records->counts = views.counts;
    records->strip_count = views.strip_count;
    records->has_uvs = views.uvs.has_value();
    records->has_colours = views.colours.has_value();
    records->key = views.key;
    if (!read(views.positions, 16, records->positions) || !read(views.normals, 16, records->normals) || !read(views.uvs, 16, records->uvs) ||
        !read(views.colours, 16, records->colours) || !read(views.materials, 96, records->materials) || !read(views.strips, 4, records->strips) ||
        records->materials.size() != std::size_t{records->counts[4]} * 24 || !StripsFit(*records)) {
        return nullptr;
    }
    return records;
}

void Reset() {
    std::lock_guard guard(lock);
    bundles.clear();
}

} // namespace dc::data::mesh_records
