#include "data/model_scenes.hpp"

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <print>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <simdjson.h>

#include "data/data_read.hpp"
#include "data/model_index.hpp"
#include "dcdata.hpp"
#include "platform/load_work_profile.hpp"

namespace dc::data::model_scenes {

namespace {

struct State {
    std::uint64_t                                                 generation = ~0ull;
    std::unordered_map<std::string, std::shared_ptr<const Scene>> scenes;  // by folded name; null where the documents can't say
    std::unordered_map<std::string, bool>                         bundles; // read already
};

std::mutex lock;
State      state;

// A record's name as the converter wrote it (model_records.cpp, RecordName): bytes outside ASCII's printable range as %XX.
std::string Unescaped(std::string_view name) {
    std::string out;
    for (std::size_t i = 0; i < name.size(); i++) {
        if (name[i] == '%' && i + 2 < name.size()) {
            const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
            const int high = digit(name[i + 1]);
            const int low = digit(name[i + 2]);
            if (high >= 0 && low >= 0) {
                out.push_back(static_cast<char>(high * 16 + low));
                i += 2;
                continue;
            }
        }
        out.push_back(name[i]);
    }
    return out;
}

// Numbers into `out`, if the value is a list of exactly `count`. The whole list is read either way, so the document's reading goes on.
bool Floats(simdjson::ondemand::value value, std::size_t count, float *out) {
    simdjson::ondemand::array list;
    if (value.get_array().get(list) != simdjson::SUCCESS) {
        return false;
    }
    std::size_t taken = 0;
    bool        good = true;
    for (auto item : list) {
        double number = 0.0;
        if (item.get_double().get(number) != simdjson::SUCCESS || taken >= count) {
            good = false;
        } else {
            out[taken] = static_cast<float>(number);
        }
        taken++;
    }
    return good && taken == count;
}

// A model's frames, if the document kept each one's name and its mesh's box. What the game can't take is refused, as a scene file can't
// hold it (a document may come from a datapack): a name its frames' 32 bytes can't hold with its end, a parent that isn't a frame before.
constexpr std::size_t kNameBytes = 32;

struct Reading {
    std::string                             source;
    std::shared_ptr<Scene>                  scene; // null where there are no frames or one couldn't be taken
    std::vector<std::optional<RecordViews>> meshes;
    std::vector<std::optional<RecordViews>> collision_meshes;
};

bool ReadFrame(simdjson::ondemand::object json, Frame &frame, std::size_t before) {
    bool named = false;
    bool parented = false;
    bool placed = false;
    bool meshed = false;
    bool boxed = false;
    for (auto field : json) {
        std::string_view key;
        if (field.unescaped_key().get(key) != simdjson::SUCCESS) {
            return false;
        }
        simdjson::ondemand::value value = field.value();
        if (key == "name") {
            std::string_view name;
            named = value.get_string().get(name) == simdjson::SUCCESS;
            frame.name = named ? Unescaped(name) : std::string();
        } else if (key == "parent") {
            std::int64_t parent = 0;
            parented = value.get_int64().get(parent) == simdjson::SUCCESS && parent >= INT32_MIN && parent <= INT32_MAX;
            frame.parent = static_cast<int>(parent);
        } else if (key == "local_matrix") {
            placed = Floats(value, 16, frame.matrix.data());
        } else if (key == "mdt") {
            meshed = !value.is_null();
            std::uint64_t mesh = 0;
            if (meshed && value.get_uint64().get(mesh) == simdjson::SUCCESS && mesh <= UINT32_MAX) {
                frame.mesh = static_cast<std::uint32_t>(mesh);
            }
        } else if (key == "bounds") {
            simdjson::ondemand::object bounds;
            std::array<std::array<float, 3>, 2> box{};
            bool min = false;
            bool max = false;
            if (value.get_object().get(bounds) == simdjson::SUCCESS) {
                for (auto corner : bounds) {
                    std::string_view which;
                    if (corner.unescaped_key().get(which) != simdjson::SUCCESS) {
                        return false;
                    }
                    if (which == "min") {
                        min = Floats(corner.value(), 3, box[0].data());
                    } else if (which == "max") {
                        max = Floats(corner.value(), 3, box[1].data());
                    }
                }
            }
            boxed = min && max;
            if (boxed) {
                frame.bounds = box;
            }
        }
    }
    if (!meshed) {
        frame.bounds.reset();
        frame.mesh.reset();
    }
    return (!meshed || boxed) && named && parented && placed && frame.name.size() < kNameBytes && frame.name.find('\0') == std::string::npos &&
           (frame.parent < 0 || static_cast<std::size_t>(frame.parent) < before);
}

// A model's frames into `reading`: its scene, or none if a frame can't be taken (the list is still read through).
void ReadFrames(simdjson::ondemand::value value, Reading &reading) {
    simdjson::ondemand::array frames;
    if (value.get_array().get(frames) != simdjson::SUCCESS) {
        return;
    }
    reading.scene = std::make_shared<Scene>();
    for (auto item : frames) {
        simdjson::ondemand::object json;
        Frame                      frame;
        if (item.get_object().get(json) != simdjson::SUCCESS || !ReadFrame(json, frame, reading.scene ? reading.scene->frames.size() : 0)) {
            reading.scene = nullptr;
        }
        if (reading.scene) {
            reading.scene->frames.push_back(std::move(frame));
        }
    }
}

// A mesh's records' views, where the converter wrote them whole.
std::optional<RecordViews> ReadRecordViews(simdjson::ondemand::value value) {
    simdjson::ondemand::object records;
    if (value.get_object().get(records) != simdjson::SUCCESS) {
        return std::nullopt;
    }
    RecordViews views;
    bool        counted = false;
    bool        good = true;
    for (auto field : records) {
        std::string_view key;
        if (field.unescaped_key().get(key) != simdjson::SUCCESS) {
            return std::nullopt;
        }
        simdjson::ondemand::value item = field.value();
        if (key == "counts") {
            simdjson::ondemand::array counts;
            std::size_t               taken = 0;
            counted = item.get_array().get(counts) == simdjson::SUCCESS;
            if (counted) {
                for (auto count : counts) {
                    std::uint64_t number = 0;
                    if (count.get_uint64().get(number) != simdjson::SUCCESS || number > UINT32_MAX || taken >= views.counts.size()) {
                        counted = false;
                    } else {
                        views.counts[taken] = static_cast<std::uint32_t>(number);
                    }
                    taken++;
                }
            }
            counted = counted && taken == views.counts.size();
        } else if (key == "key") {
            std::string_view text;
            if (item.get_string().get(text) == simdjson::SUCCESS) {
                views.key = text;
            }
        } else if (key == "strip_count" || key == "vertex_count" || key == "polygon_count") {
            std::uint64_t count = 0;
            good = good && item.get_uint64().get(count) == simdjson::SUCCESS && count <= UINT32_MAX;
            (key == "strip_count" ? views.strip_count : key == "vertex_count" ? views.vertex_count : views.polygon_count) = static_cast<std::uint32_t>(count);
        } else {
            std::optional<std::uint32_t> *slot = key == "positions"   ? &views.positions
                                                 : key == "normals"   ? &views.normals
                                                 : key == "uvs"       ? &views.uvs
                                                 : key == "colours"   ? &views.colours
                                                 : key == "materials" ? &views.materials
                                                 : key == "strips"    ? &views.strips
                                                 : key == "polygons"  ? &views.polygons
                                                 : key == "info"      ? &views.info
                                                                      : nullptr;
            if (slot == nullptr || item.is_null()) {
                continue;
            }
            std::uint64_t view = 0;
            if (item.get_uint64().get(view) != simdjson::SUCCESS || view > UINT32_MAX) {
                good = false;
                continue;
            }
            *slot = static_cast<std::uint32_t>(view);
        }
    }
    views.collision = views.polygons.has_value();
    if (!good || !views.positions || (views.collision ? false : !counted || !views.normals || !views.materials || !views.strips)) {
        return std::nullopt;
    }
    return views;
}

// A model's meshes' records, in order.
void ReadMeshes(simdjson::ondemand::value value, std::vector<std::optional<RecordViews>> &meshes,
                std::vector<std::optional<RecordViews>> &collision_meshes) {
    simdjson::ondemand::array list;
    if (value.get_array().get(list) != simdjson::SUCCESS) {
        return;
    }
    for (auto item : list) {
        std::optional<RecordViews> views;
        std::optional<RecordViews> collision;
        simdjson::ondemand::object mesh;
        if (item.get_object().get(mesh) == simdjson::SUCCESS) {
            for (auto field : mesh) {
                std::string_view key;
                if (field.unescaped_key().get(key) != simdjson::SUCCESS) {
                    break;
                }
                if (key == "records") {
                    views = ReadRecordViews(field.value());
                } else if (key == "collision_records") {
                    collision = ReadRecordViews(field.value());
                }
            }
        }
        meshes.push_back(views);
        collision_meshes.push_back(collision && collision->collision ? collision : std::nullopt);
    }
}

// A model document's source, frames and meshes' records; everything else in it is passed over.
Reading ReadModel(simdjson::ondemand::object model) {
    Reading reading;
    for (auto field : model) {
        std::string_view key;
        if (field.unescaped_key().get(key) != simdjson::SUCCESS) {
            break;
        }
        if (key == "source") {
            std::string_view source;
            if (field.value().get_string().get(source) == simdjson::SUCCESS) {
                reading.source = source;
            }
        } else if (key == "frames") {
            ReadFrames(field.value(), reading);
        } else if (key == "meshes") {
            ReadMeshes(field.value(), reading.meshes, reading.collision_meshes);
        }
    }
    if (reading.scene) {
        reading.scene->alias = reading.source;
    }
    return reading;
}

// One reader for every document (under `lock`), so small documents reuse its index of their structure; one grown past this by a
// character's document (about 4 bytes of index a byte read, some 60 MB for the largest) is given back rather than kept for the game's life.
simdjson::ondemand::parser parser;
constexpr std::size_t      kParserKept = std::size_t{4} << 20;

// What reading documents has cost, said at exit with DC_ROUTE_C_CHECK=1.
struct Cost {
    std::size_t documents = 0;
    double      milliseconds = 0.0;
};
Cost cost;

// Every scene a bundle's document holds, by their sources' names. A character's document is mostly its animations; the on-demand reader
// passes over them without building them.
void ReadBundle(const std::string &bundle) {
    const platform::load_profile::Span profile(platform::load_profile::Kind::Metadata);
    const auto                         started = std::chrono::steady_clock::now();
    struct Timed {
        std::chrono::steady_clock::time_point started;
        ~Timed() {
            cost.documents++;
            cost.milliseconds += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
        }
    } timed{started};
    if (model_index::Checking()) {
        static const bool said = [] {
            return std::atexit([] { std::println(stderr, "route C check: {} scene documents read in {:.1f} ms", cost.documents, cost.milliseconds); }) == 0;
        }();
        (void)said;
    }
    state.bundles[bundle] = true;
    if (!bundle.ends_with(".gltf")) {
        return;
    }
    const std::string logical = bundle.substr(0, bundle.size() - 5) + ".game.json";
    const std::string path = dcdata::PublishedPath(logical, [](std::string_view prefix) { return DataFileExists(prefix); });
    std::vector<std::uint8_t> bytes;
    if (!DataReadReadFile(path, bytes)) {
        return;
    }
    const std::size_t size = bytes.size();
    bytes.resize(size + simdjson::SIMDJSON_PADDING);
    struct Shrink {
        ~Shrink() {
            if (parser.capacity() > kParserKept) {
                parser = simdjson::ondemand::parser();
            }
        }
    } shrink;
    const auto take = [&](const Reading &reading) {
        if (reading.scene) {
            reading.scene->bundle = bundle;
            reading.scene->meshes = reading.meshes;
            reading.scene->collision_meshes = reading.collision_meshes;
        }
        if (!reading.source.empty()) {
            state.scenes[dcdata::FoldPath(reading.source)] = reading.scene;
        }
    };
    try {
        simdjson::ondemand::document document = parser.iterate(simdjson::padded_string_view(bytes.data(), size, bytes.size()));
        simdjson::ondemand::object   top = document.get_object();
        std::string                  kind;
        std::vector<Reading>         models;
        Reading                      whole; // a model's own document: its source and frames at the top
        for (auto field : top) {
            const std::string_view key = field.unescaped_key();
            if (key == "kind") {
                std::string_view value;
                if (field.value().get_string().get(value) == simdjson::SUCCESS) {
                    kind = value;
                }
            } else if (key == "models") {
                simdjson::ondemand::array list;
                if (field.value().get_array().get(list) == simdjson::SUCCESS) {
                    for (auto item : list) {
                        simdjson::ondemand::object model;
                        if (item.get_object().get(model) == simdjson::SUCCESS) {
                            models.push_back(ReadModel(model));
                        }
                    }
                }
            } else if (key == "source") {
                std::string_view value;
                if (field.value().get_string().get(value) == simdjson::SUCCESS) {
                    whole.source = value;
                }
            } else if (key == "frames") {
                ReadFrames(field.value(), whole);
            } else if (key == "meshes") {
                ReadMeshes(field.value(), whole.meshes, whole.collision_meshes);
            }
        }
        // A malformed document ends every loop quietly where the reader gave up (simdjson abandons the document): taken whole or not at all.
        if (!document.is_alive() || !document.at_end()) {
            std::println(stderr, "{} can't be read: malformed", path);
            return;
        }
        if (kind == "character") {
            for (const Reading &model : models) {
                take(model);
            }
        } else {
            if (whole.scene) {
                whole.scene->alias = whole.source;
            }
            take(whole);
        }
    } catch (const simdjson::simdjson_error &error) {
        std::println(stderr, "{} can't be read: {}", path, error.what());
    }
}

} // namespace

bool On() {
    static const bool on = [] {
        const char *value = std::getenv("DC_ROUTE_C");
        return value == nullptr || std::string_view(value) != "0";
    }();
    return on;
}

std::shared_ptr<const Scene> Find(const void *mds) {
    const std::optional<std::string> alias = model_index::AliasOf(mds);
    if (!alias) {
        return nullptr;
    }
    // Only for the very bytes converted: a datapack's own file for the scene is the game's to read.
    const std::optional<model_index::Entry> entry = model_index::Find(*alias);
    if (!entry || !model_index::Converted(mds, *entry)) {
        return nullptr;
    }
    return FindByName(*alias);
}

std::shared_ptr<const Scene> FindByName(std::string_view alias) {
    const std::optional<model_index::Entry> entry = model_index::Find(alias);
    if (!entry || entry->kind != "model") {
        return nullptr;
    }
    std::lock_guard guard(lock);
    if (const std::uint64_t generation = DataReadGeneration(); state.generation != generation) {
        state = State{};
        state.generation = generation;
    }
    const std::string key = dcdata::FoldPath(entry->alias);
    if (const auto found = state.scenes.find(key); found != state.scenes.end()) {
        return found->second;
    }
    if (!state.bundles.contains(entry->bundle)) {
        ReadBundle(entry->bundle);
    }
    const auto found = state.scenes.find(key);
    if (found == state.scenes.end()) {
        state.scenes[key] = nullptr;
        return nullptr;
    }
    return found->second;
}

void Reset() {
    std::lock_guard guard(lock);
    state = State{};
}

} // namespace dc::data::model_scenes
