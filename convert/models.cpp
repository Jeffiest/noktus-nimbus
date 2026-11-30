#include "models.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cmath>
#include <exception>
#include <format>
#include <map>
#include <mutex>
#include <new>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "bytes.hpp"
#include "gltf_builder.hpp"
#include "memory_card_icon.hpp"
#include "model_clips.hpp"
#include "model_math.hpp"
#include "model_motion.hpp"
#include "model_records.hpp"
#include "model_scripts.hpp"
#include "texture_names.hpp"
#include "texture_plan.hpp"

namespace noktus::convert {

namespace fs = std::filesystem;
using Json = nlohmann::json;

namespace {

// Files past this hold no models (the movies and the sound archive).
constexpr std::uintmax_t kLargest = 128u << 20;
// Files analysed together, then published together: enough to keep every thread busy, few enough to hold in memory.
constexpr std::size_t kChunk = 64;
// The most frames a skeleton may have, as an MDS may (Kazarov's own bound): a lone weight or bind pose file is given a node for each.
// The PAL disc's most is 131 (2026-11-28).
constexpr std::size_t kMostFrames = 16384;
// The most bones weighting one vertex: every corner of a skinned mesh carries a joint and a weight for each, in fours. The PAL disc's
// most is 10 (2026-11-28).
constexpr std::size_t kMostInfluences = 64;

fs::path PathOf(const fs::path &data, std::string_view key) {
    return data / fs::path(std::u8string(reinterpret_cast<const char8_t *>(key.data()), key.size()));
}

std::string Dump(const Json &json) {
    return json.dump(-1, ' ', false, Json::error_handler_t::replace);
}

Json FloatList(std::span<const float> values) {
    Json list = Json::array();
    for (const float value : values) {
        list.push_back(double(value));
    }
    return list;
}

Json MatrixJson(const Matrix &m) {
    return FloatList(m);
}

std::string WithExtension(std::string_view path, std::string_view extension) {
    const std::size_t slash = path.rfind('/');
    const std::size_t start = slash == std::string_view::npos ? 0 : slash + 1;
    const std::size_t dot = path.rfind('.');
    if (dot == std::string_view::npos || dot <= start) {
        return std::format("{}.{}", path, extension);
    }
    return std::format("{}.{}", path.substr(0, dot), extension);
}

std::string Slashed(std::string_view value) {
    std::string out(value);
    std::ranges::replace(out, '\\', '/');
    return out;
}

std::string ClipName(const std::string &name, std::size_t model, const std::string &scene) {
    return model == 0 ? name : std::format("{}@{}", name, scene);
}

std::optional<std::uint64_t> Unsigned(const Json &value) {
    if (value.is_number_unsigned()) {
        return value.get<std::uint64_t>();
    }
    if (value.is_number_integer() && value.get<std::int64_t>() >= 0) {
        return static_cast<std::uint64_t>(value.get<std::int64_t>());
    }
    return std::nullopt;
}

std::optional<std::string> StringField(const Json &object, const char *key) {
    if (!object.is_object()) {
        return std::nullopt;
    }
    const auto found = object.find(key);
    if (found == object.end() || !found->is_string()) {
        return std::nullopt;
    }
    return found->get<std::string>();
}

// ---- The files ----

struct File {
    std::string    key;
    fs::path       path;
    std::uintmax_t size = 0;
};

// Every file of the data but what a conversion published into it: its textures, models and their index.
std::vector<File> ModelFiles(const fs::path &data) {
    std::vector<File> files;
    std::error_code   error;
    for (fs::recursive_directory_iterator it(data, error), end; !error && it != end; it.increment(error)) {
        const std::string name = LowerAscii(Text(it->path().filename()));
        std::error_code   kind;
        if (it->is_directory(kind)) {
            if ((it.depth() == 0 && name == "textures") || name.ends_with(".assets")) {
                it.disable_recursion_pending();
            }
            continue;
        }
        if (!it->is_regular_file(kind)) {
            continue;
        }
        if (name.ends_with(".gltf") || name.ends_with(".gltf.bin") || name.ends_with(".game.json") ||
            (it.depth() == 0 && (name == "models.json" || name == "models.stripped"))) {
            continue;
        }
        files.push_back({Text(it->path().lexically_relative(data)), it->path(), it->file_size(kind)});
    }
    if (error) {
        Fail("can't list {}: {}", Text(data), error.message());
    }
    std::ranges::sort(files, {}, &File::key);
    return files;
}

// ---- Textures ----

/** A named picture of a texture document, which a material can name. */
struct ModelTexture {
    std::string source;
    std::string name;
    bool        canvas = false; // a size alone, which the game draws into: bound by name, nothing embedded
    Json        sampler;
    std::string png;            // its first level, as the data names it
    Json        pictures;
    std::string folder;         // its document's folder
};

struct Textures {
    std::vector<TextureDocument>                    documents;
    std::vector<ModelTexture>                       entries;
    std::map<std::string, std::vector<std::size_t>> by_name; // lower case
    std::set<std::string>                           pictures;
};

std::string Folder(std::string_view path) {
    const std::size_t slash = path.rfind('/');
    return std::string(slash == std::string_view::npos ? std::string_view() : path.substr(0, slash));
}

// The glTF name the pictures as the data always has: a level's KTX2 was first published as a PNG of the same name.
void PngLevels(Json &levels) {
    if (!levels.is_array()) {
        return;
    }
    for (Json &level : levels) {
        if (level.is_string() && level.get<std::string>().ends_with(".ktx2")) {
            const std::string name = level.get<std::string>();
            level = name.substr(0, name.size() - 5) + ".png";
        }
    }
}

std::string Picture(std::string_view folder, std::string_view level) {
    return DataPath(std::format("{}/{}", folder, level));
}

Textures LoadTextures(std::vector<TextureDocument> documents) {
    Textures textures;
    for (TextureDocument &document : documents) {
        const std::string folder = Folder(document.path);
        for (Json &entry : document.document["entries"]) {
            if (!entry.contains("pictures")) {
                continue;
            }
            for (Json &picture : entry["pictures"]) {
                if (picture.contains("levels")) {
                    PngLevels(picture["levels"]);
                    for (const Json &level : picture["levels"]) {
                        textures.pictures.insert(Picture(folder, level.get<std::string>()));
                    }
                }
                if (picture.contains("variants")) {
                    for (Json &variant : picture["variants"]) {
                        PngLevels(variant["levels"]);
                        for (const Json &level : variant["levels"]) {
                            textures.pictures.insert(Picture(folder, level.get<std::string>()));
                        }
                    }
                }
            }
        }
        for (const Json &entry : document.document["entries"]) {
            const auto first_level = [&]() -> std::optional<std::string> {
                if (entry.contains("pictures") && entry["pictures"].is_array() && !entry["pictures"].empty()) {
                    const Json &picture = entry["pictures"][0];
                    if (picture.contains("levels") && picture["levels"].is_array() && !picture["levels"].empty() && picture["levels"][0].is_string()) {
                        return picture["levels"][0].get<std::string>();
                    }
                }
                return std::nullopt;
            }();
            const std::string name = entry.value("name", "");
            if (first_level) {
                ModelTexture texture{document.source, name, false, entry["pictures"][0].value("sampler", Json()), Picture(folder, *first_level),
                                     entry["pictures"], folder};
                textures.by_name[LowerAscii(name)].push_back(textures.entries.size());
                textures.entries.push_back(std::move(texture));
            } else if (entry.contains("pictures") && entry["pictures"].is_array() && !entry["pictures"].empty() &&
                       entry["pictures"][0].contains("canvas")) {
                // A canvas claims its name for nearby models, so that a farther document's picture of that name isn't embedded in its place.
                textures.by_name[LowerAscii(name)].push_back(textures.entries.size());
                textures.entries.push_back({document.source, name, true, {}, {}, {}, folder});
            }
        }
    }
    textures.documents = std::move(documents);
    return textures;
}

// The picture a material names: of those so named, the one whose source shares the longest start with the model's folder, the first of equals.
const ModelTexture *ResolveTexture(const Textures &textures, std::string_view alias, const std::string &name) {
    if (name.empty()) {
        return nullptr;
    }
    const auto found = textures.by_name.find(LowerAscii(name));
    if (found == textures.by_name.end()) {
        return nullptr;
    }
    const std::string_view parent = AliasParent(alias);
    const ModelTexture    *best = nullptr;
    std::size_t            score = 0;
    for (const std::size_t index : found->second) {
        const ModelTexture &texture = textures.entries[index];
        std::size_t         common = 0;
        while (common < texture.source.size() && common < parent.size() && texture.source[common] == parent[common]) {
            common++;
        }
        if (best == nullptr || common > score) {
            best = &texture;
            score = common;
        }
    }
    return best;
}

// ---- What the stage keeps across files ----

struct ExternalMotion {
    std::string                                                     key;     // shared by the resource that refers and the entries placed
    std::optional<std::string>                                      sidecar; // the referring character's sidecar, if any
    std::size_t                                                     resource = 0;
    std::vector<MotionChannel>                                      channels;
    std::vector<std::tuple<std::string, std::uint64_t, std::uint64_t>> actions; // English name, first and last frame
    std::string                                                     source;
};

/** A character bundle's model that motions of other packs can drive. */
struct Rig {
    std::string                        path;
    std::size_t                        model = 0;
    std::size_t                        node_offset = 0;
    std::vector<std::string>           names;
    std::vector<Vector3>               translations;
    std::map<std::size_t, std::size_t> helpers;
    std::set<std::uint64_t>            rebaked;
};

struct Artifact {
    GltfDocument gltf;
    Json         metadata;
    Json         animations = Json::array(); // [{"alias", "clips":[{"game","start","end","index"}]}]
};

struct ModelOutput {
    std::string              alias;
    Artifact                 artifact;
    std::vector<std::string> catalog; // the motions, poses and weights it took in
    TransformStats           stats;
};

enum class Step { Skip, Done, Invalid, Motion, Standalone };

struct Standalone {
    Step                          step = Step::Skip;
    std::optional<ExternalMotion> external;
    Artifact                      artifact;
};

struct Analysis {
    std::string                                                 alias;
    std::vector<Resource>                                       icons;
    std::vector<std::pair<std::string, ActorLoad>>              loads;
    std::vector<std::pair<std::string, std::set<std::string>>>  literals;
    std::vector<ModelOutput>                                    models;
    std::vector<std::pair<std::string, Standalone>>             standalone;
    std::vector<Resource>                                       resources;
};

struct Job {
    std::vector<Resource>                resources;
    std::map<std::string, Artifact>      artifacts;
    std::vector<ExternalMotion>          externals;
};

/** What publishing a job adds to the stage's record. */
struct Published {
    std::vector<std::string>    files;
    std::vector<ExternalMotion> externals;
    std::vector<Rig>            rigs;
};

class Stage {
public:
    Stage(const fs::path &data, const Report &report, unsigned threads, const fs::path &motion_names)
        : data_(data), report_(report), threads_(threads), names_(motion_names.empty() ? MotionNames() : MotionNames(motion_names)) {}

    std::size_t Run();

private:
    // ---- Analysing one file ----
    Analysis AnalyzeFile(const File &file, std::vector<std::tuple<std::string, std::uint32_t, std::size_t>> &checksums) const;
    Json     Mesh(GltfBuilder &gltf, View b, std::size_t frame, const std::string &alias, const std::vector<MotionChannel> &weights,
                  const std::vector<Matrix> &bind_world, const Matrix &mesh_bind) const;
    Json     Material(GltfBuilder &gltf, View b, std::size_t at, const std::string &alias) const;

    // ---- Publishing ----
    Published PublishNative(const Job &job);
    void      PublishPair(const std::string &path, GltfDocument &gltf, Json &metadata, std::vector<std::string> &files);
    Json      EmbedTextureSet(GltfDocument &gltf, const TextureDocument &document) const;
    void      PublishExternal();
    void      PlaceInto(const std::string &path, const std::vector<std::pair<std::size_t, std::size_t>> &list,
                        const std::vector<std::set<std::uint64_t>> &rebaked);
    void      WriteIndex();

    // ---- Writing ----
    std::string OnDisk(const std::string &path);
    void        Write(const std::string &path, std::span<const unsigned char> bytes);
    void        WriteJson(const std::string &path, const Json &json);
    Json        ReadJson(const std::string &path);
    void        Indexed(const std::string &sidecar, const Json &metadata);

    // ---- Progress ----
    /** Runs work(i) for each index on the stage's threads, `weight(i)` of progress each, reporting from this thread meanwhile. */
    template <class Work, class Weight>
    void Parallel(std::size_t count, Work work, Weight weight);
    /** Reports the progress from this thread; a Failure if the report says stop. */
    void Advance(std::uint64_t bytes);

    const fs::path &data_;
    const Report   &report_;
    RawProgress                     progress_;
    unsigned        threads_;
    MotionNames     names_;
    Textures        textures_;
    std::set<std::string> keys_;

    // The record, as files are committed in order.
    std::set<std::string>                          converted_;
    std::set<std::string>                          catalog_;
    std::vector<Resource>                          icons_;
    std::vector<std::pair<std::string, ActorLoad>> loads_;
    std::map<std::string, std::set<std::string>>   literals_;
    std::vector<Rig>                               rigs_;
    std::vector<ExternalMotion>                    externals_;
    std::vector<std::string>                       files_;
    TransformStats                                 stats_;
    std::map<std::string, std::pair<std::uint32_t, std::size_t>> checksums_;

    std::mutex                                                     lock_; // over what follows, which publishing threads share
    std::map<std::string, std::string>                             on_disk_;
    std::map<std::string, std::vector<std::pair<std::string, Json>>> index_; // each sidecar's sources, in its order
    std::set<std::string>                                          written_;

    // Where the bar stands when what follows the last file begins, and how far that takes it.
    std::uint64_t finish_from_ = 0;
    std::uint64_t finish_span_ = 0;
};

template <class Work, class Weight>
void Stage::Parallel(std::size_t count, Work work, Weight weight) {
    std::atomic<std::size_t>   next = 0;
    std::atomic<std::size_t>   done = 0;
    std::atomic<std::uint64_t> moved = 0;
    std::atomic<bool>          stop = false;
    std::exception_ptr         failure;
    std::mutex                 lock;
    std::condition_variable    finished;
    const std::uint64_t        base = progress_.bytes;
    bool                       stopped = false;
    {
        std::vector<std::jthread> workers;
        const unsigned            used = std::max(1u, std::min<unsigned>(threads_, static_cast<unsigned>(count)));
        for (unsigned t = 0; t < used; t++) {
            workers.emplace_back([&] {
                for (std::size_t i; !stop && (i = next.fetch_add(1)) < count;) {
                    try {
                        work(i);
                    } catch (...) {
                        std::lock_guard guard(lock);
                        if (!failure) {
                            failure = std::current_exception();
                        }
                        stop = true;
                    }
                    moved += weight(i);
                    std::lock_guard guard(lock);
                    done++;
                    finished.notify_all();
                }
            });
        }
        // Progress from this thread, so the caller's callback never runs on a worker; a stop lets what's begun finish.
        std::unique_lock guard(lock);
        while (done < count && !stop) {
            finished.wait_for(guard, std::chrono::milliseconds(100));
            guard.unlock();
            progress_.bytes = base + moved;
            if (!report_.progress(progress_)) {
                stopped = true;
                stop = true;
            }
            guard.lock();
        }
    }
    progress_.bytes = base + moved;
    if (failure) {
        std::rethrow_exception(failure);
    }
    if (stopped) {
        Fail("stopped while converting the models");
    }
}

void Stage::Advance(std::uint64_t bytes) {
    progress_.bytes = std::max(progress_.bytes, bytes);
    if (!report_.progress(progress_)) {
        Fail("stopped while converting the models");
    }
}

// What an exception says, as a Failure's words: the converter's own, or what else went wrong.
std::string Why(const std::exception_ptr &error) {
    try {
        std::rethrow_exception(error);
    } catch (const Failure &failure) {
        return failure.what();
    } catch (const std::bad_alloc &) {
        return "it ran out of memory";
    } catch (const std::exception &other) {
        return std::format("it can't be read ({})", other.what());
    } catch (...) {
        return "it can't be read";
    }
}

// ---- Writing ----

// Where a bundle's file sits: the data keeps a pack under the name a bundle's folder would have, so that folder takes ".assets".
std::string Stage::OnDisk(const std::string &path) {
    std::lock_guard guard(lock_);
    std::string     out;
    std::size_t     start = 0;
    for (std::size_t slash = path.find('/'); slash != std::string::npos; slash = path.find('/', start)) {
        out += path.substr(start, slash - start);
        const auto known = on_disk_.find(out);
        bool       file = false;
        if (known != on_disk_.end()) {
            file = known->second == "file";
        } else {
            std::error_code error;
            const fs::path  where = PathOf(data_, out);
            file = fs::exists(where, error) && !fs::is_directory(where, error);
            on_disk_.emplace(out, file ? "file" : "folder");
        }
        if (file) {
            out += ".assets";
        }
        out += '/';
        start = slash + 1;
    }
    return out + path.substr(start);
}

void Stage::Write(const std::string &path, std::span<const unsigned char> bytes) {
    WriteWhole(PathOf(data_, OnDisk(path)), bytes);
    std::lock_guard guard(lock_);
    written_.insert(path);
}

void Stage::WriteJson(const std::string &path, const Json &json) {
    const std::string text = Dump(json);
    Write(path, std::span(reinterpret_cast<const unsigned char *>(text.data()), text.size()));
}

Json Stage::ReadJson(const std::string &path) {
    const Bytes bytes = ReadWhole(PathOf(data_, OnDisk(path)));
    return Json::parse(bytes.begin(), bytes.end());
}

// The sources a sidecar rebuilds, as models.json indexes them.
void Stage::Indexed(const std::string &sidecar, const Json &metadata) {
    const std::string                         bundle = sidecar.substr(0, sidecar.size() - std::string_view(".game.json").size()) + ".gltf";
    std::vector<std::pair<std::string, Json>> entries;
    const auto add = [&](const Json &object, Json entry) {
        if (const auto alias = StringField(object, "alias"); alias) {
            entries.emplace_back(*alias, std::move(entry));
        }
    };
    const auto add_source = [&](const Json &object, Json entry) {
        if (const auto source = StringField(object, "source"); source) {
            entries.emplace_back(*source, std::move(entry));
        }
    };
    if (metadata.value("kind", "") == "character") {
        if (metadata.contains("models")) {
            for (std::size_t i = 0; i < metadata["models"].size(); i++) {
                add_source(metadata["models"][i], {{"bundle", bundle}, {"kind", "model"}, {"index", i}});
            }
        }
        if (metadata.contains("resources") && metadata["resources"].is_object()) {
            for (const auto &[key, list] : metadata["resources"].items()) {
                for (std::size_t i = 0; list.is_array() && i < list.size(); i++) {
                    add_source(list[i], {{"bundle", bundle}, {"kind", key}, {"index", i}});
                }
            }
        }
    } else {
        if (metadata.contains("record_u32")) {
            add_source(metadata, {{"bundle", bundle}, {"kind", "model"}});
        }
        for (const char *key : {"motion_channels", "weights"}) {
            if (metadata.contains(key) && metadata[key].is_array()) {
                for (const Json &channel : metadata[key]) {
                    add(channel, {{"bundle", bundle}, {"kind", key}});
                }
            }
        }
        if (metadata.contains("bind_poses") && metadata["bind_poses"].is_array()) {
            for (const Json &pose : metadata["bind_poses"]) {
                add(pose, {{"bundle", bundle}, {"kind", "bind_poses"}});
            }
        }
    }
    std::lock_guard guard(lock_);
    index_[sidecar] = std::move(entries);
}

// ---- Analysing a file ----

// The models each configuration names with the motions, bind poses and weights named after them.
std::map<std::string, std::set<std::string>> ScriptLinks(const std::vector<Resource> &resources) {
    std::map<std::string, std::set<std::string>> links;
    for (const Resource &r : resources) {
        const std::string_view extension = AliasExtension(r.alias);
        if (extension != "cfg" && extension != "clo") {
            continue;
        }
        const std::optional<Json> document = ReadProfile(r.alias, r.data);
        if (!document) {
            continue;
        }
        const std::string parent(AliasParent(r.alias));
        std::string       model;
        std::string       shadow;
        for (const Json &statement : (*document)["commands"]) {
            const std::string        command = statement.value("command", "");
            std::vector<std::string> values;
            for (const Json &argument : statement["args"]) {
                if (argument.value("type", "") == "string" && argument.contains("value") && argument["value"].is_string()) {
                    values.push_back(argument["value"].get<std::string>());
                }
            }
            if (command == "MODEL" || command == "SHADOW_MODEL") {
                if (!values.empty()) {
                    (command == "MODEL" ? model : shadow) = std::format("{}/{}", parent, Slashed(values[0]));
                }
                continue;
            }
            const std::string *target = command == "MOTION" ? &model : (command == "SHADOW_MOTION" ? &shadow : nullptr);
            if (target == nullptr || target->empty()) {
                continue;
            }
            for (const std::string &value : values) {
                if (!value.empty()) {
                    links[*target].insert(std::format("{}/{}", parent, Slashed(value)));
                }
            }
        }
    }
    return links;
}

Json Stage::Material(GltfBuilder &gltf, View b, std::size_t at, const std::string &alias) const {
    const std::vector<float> diffuse = Floats(b, at, 4);
    const std::vector<float> ambient = Floats(b, at + 16, 4);
    const std::vector<float> specular = Floats(b, at + 32, 4);
    const float              power = Floats(b, at + 48, 1)[0];
    if (at + 84 > b.size()) {
        Fail("a material of {} reaches past its end", alias);
    }
    const std::string texture = RecordName(b.subspan(at + 52, 32));
    Json              clamped = Json::array();
    for (const float value : diffuse) {
        clamped.push_back(double(value < 0 ? 0.0f : (value > 1 ? 1.0f : value)));
    }
    Json                pbr = {{"baseColorFactor", std::move(clamped)}, {"metallicFactor", 0}, {"roughnessFactor", 1}};
    const ModelTexture *selected = ResolveTexture(textures_, alias, texture);
    if (selected != nullptr && selected->canvas) {
        selected = nullptr;
    }
    Json embedded;
    if (selected != nullptr) {
        Json &images = gltf.doc["images"];
        if (!images.is_array()) {
            images = Json::array();
        }
        const auto add_image = [&](const std::string &png, const std::string &name) {
            for (std::size_t i = 0; i < images.size(); i++) {
                if (images[i]["name"] == name) {
                    return i;
                }
            }
            images.push_back({{"name", name}, {"extras", {{"chronicle_two", {{"png", png}}}}}});
            return images.size() - 1;
        };
        const std::size_t image = add_image(selected->png, selected->source + "/" + selected->name);
        Json             &textures = gltf.doc["textures"];
        if (!textures.is_array()) {
            textures = Json::array();
        }
        const std::size_t id = textures.size();
        Json             &samplers = gltf.doc["samplers"];
        if (!samplers.is_array()) {
            samplers = Json::array();
        }
        const auto wrap = [&](const char *axis) {
            return selected->sampler.is_object() && selected->sampler.value(axis, "") == "clamp" ? 33071 : 10497;
        };
        samplers.push_back({{"wrapS", wrap("wrap_u")}, {"wrapT", wrap("wrap_v")}});
        textures.push_back({{"source", image}, {"sampler", samplers.size() - 1}});
        pbr["baseColorTexture"] = {{"index", id}};
        Json pictures = selected->pictures;
        for (std::size_t p = 0; p < pictures.size(); p++) {
            Json &picture = pictures[p];
            if (picture.contains("levels") && picture["levels"].is_array()) {
                for (std::size_t l = 0; l < picture["levels"].size(); l++) {
                    Json &level = picture["levels"][l];
                    if (!level.is_string()) {
                        Fail("a texture level of {} isn't a name", selected->source);
                    }
                    const std::string reference = level.get<std::string>();
                    level = p == 0 && l == 0 ? image : add_image(Picture(selected->folder, reference), std::format("{}:{}", selected->source, reference));
                }
            }
            if (picture.contains("variants") && picture["variants"].is_array()) {
                for (Json &variant : picture["variants"]) {
                    if (!variant.contains("levels") || !variant["levels"].is_array()) {
                        Fail("a texture variant of {} has no levels", selected->source);
                    }
                    for (Json &level : variant["levels"]) {
                        if (!level.is_string()) {
                            Fail("a texture variant level of {} isn't a name", selected->source);
                        }
                        const std::string reference = level.get<std::string>();
                        level = add_image(Picture(selected->folder, reference), std::format("{}:{}", selected->source, reference));
                    }
                }
            }
        }
        embedded = std::move(pictures);
    }
    gltf.doc["materials"].push_back({{"name", texture}, {"pbrMetallicRoughness", std::move(pbr)}, {"doubleSided", true}, {"alphaMode", "BLEND"}});
    std::vector<std::uint32_t> record;
    for (std::size_t k = 0; k < 24; k++) {
        record.push_back(Word(b, at + k * 4));
    }
    return {{"texture", texture},
            {"texture_source", selected != nullptr ? Json(selected->source) : Json()},
            {"texture_path", selected != nullptr ? Json(selected->png) : Json()},
            {"texture_images", embedded},
            {"diffuse", FloatList(diffuse)},
            {"ambient", FloatList(ambient)},
            {"specular", FloatList(specular)},
            {"power", double(power)},
            {"flags", Word(b, at + 84)},
            {"extra", FloatList(Floats(b, at + 88, 2))},
            {"record_u32", record}};
}

// A collision MDT: its triangles as one mesh, each triangle's attribute record and the records themselves in the sidecar.
Json CollisionMesh(GltfBuilder &gltf, View b, std::size_t frame, const std::vector<std::array<std::uint32_t, 5>> &polygons) {
    const std::size_t               vertex_count = Word(b, 12);
    const std::size_t               vertex_offset = Word(b, 16);
    std::vector<std::vector<float>> vertices;
    for (std::size_t i = 0; i < vertex_count; i++) {
        vertices.push_back(Floats(b, vertex_offset + i * 16, 4));
    }
    std::vector<float> positions;
    for (const auto &polygon : polygons) {
        for (std::size_t v = 0; v < 3; v++) {
            positions.insert(positions.end(), vertices[polygon[v]].begin(), vertices[polygon[v]].begin() + 3);
        }
    }
    const std::size_t info_offset = Word(b, 56);
    std::size_t       info_count = 0;
    if (info_offset != 0) {
        for (const auto &polygon : polygons) {
            if (static_cast<std::int32_t>(polygon[3]) >= 0) {
                info_count = std::max<std::size_t>(info_count, std::size_t{polygon[3]} + 1);
            }
        }
    }
    Json info = Json::array();
    for (std::size_t i = 0; i < info_count; i++) {
        info.push_back({Word(b, info_offset + i * 16), Word(b, info_offset + i * 16 + 4), Word(b, info_offset + i * 16 + 8),
                        Word(b, info_offset + i * 16 + 12)});
    }
    if (!polygons.empty()) {
        const std::size_t accessor = gltf.Accessor(positions, 3, "VEC3", true);
        gltf.doc["meshes"].push_back({{"primitives", Json::array({{{"attributes", {{"POSITION", accessor}}}, {"mode", 4}}})}, {"extras", {{"collision", true}}}});
        gltf.doc["nodes"][frame]["mesh"] = gltf.doc["meshes"].size() - 1;
    }
    const std::size_t face = Word(b, 40);
    Json              streams = Json::array();
    for (const auto &vertex : vertices) {
        streams.push_back(FloatList(vertex));
    }
    Json padding = Json::array();
    for (const auto &word : PaddingWords(b, Word(b, 8),
                                         {{0, 64},
                                          {vertex_offset, vertex_offset + vertex_count * 16},
                                          {face, face + 24 + polygons.size() * 20},
                                          {info_offset, info_offset + info_count * 16}})) {
        padding.push_back(word);
    }
    return {{"frame", frame},
            {"kind", "collision"},
            {"vertex_count", vertex_count},
            {"primitives", Json::array()},
            {"materials", Json::array()},
            {"polygons", polygons},
            {"info", std::move(info)},
            {"reserved_u32", {Word(b, 8), Word(b, 60)}},
            {"face_reserved_u32", {Word(b, face), Word(b, face + 12), Word(b, face + 16)}},
            {"record_u32", HeaderWords(b, face)},
            {"padding_u32", std::move(padding)},
            {"streams", {{"positions", std::move(streams)}}}};
}

// A drawn MDT: one primitive for each strip, its corners' stream values as glTF, which stream entries they were in the sidecar. Every
// corner indexes a position, a normal and a texture coordinate, and a colour when the mesh has colours (Dark Cloud's fixed layout).
Json Stage::Mesh(GltfBuilder &gltf, View b, std::size_t frame, const std::string &alias, const std::vector<MotionChannel> &weights,
                 const std::vector<Matrix> &bind_world, const Matrix &mesh_bind) const {
    if (const auto polygons = CollisionPolygons(b)) {
        return CollisionMesh(gltf, b, frame, *polygons);
    }
    MeshExtent(b);
    std::array<std::size_t, 4>       counts = {Word(b, 12), Word(b, 20), Word(b, 44), Word(b, 28)};
    std::array<std::size_t, 4>       offsets = {Word(b, 16), Word(b, 24), Word(b, 48), Word(b, 32)};
    const std::array<std::size_t, 4> header_counts = counts;
    const std::array<std::size_t, 4> header_offsets = offsets;
    const bool                       has_colours = static_cast<std::int32_t>(Word(b, 32)) > 0;
    // A mesh without texture coordinates indexes its positions in their place.
    if (static_cast<std::int32_t>(Word(b, 48)) <= 0) {
        counts[2] = counts[0];
        offsets[2] = offsets[0];
    }
    const std::size_t size = Word(b, 8);
    const std::size_t material_base = gltf.doc["materials"].size();
    Json              materials = Json::array();
    const std::size_t material_count = Word(b, 52);
    for (std::size_t i = 0; i < material_count; i++) {
        materials.push_back(Material(gltf, b, Word(b, 56) + i * 96, alias));
    }

    // The skin: each vertex's bones and weights, from the weight channels of this frame.
    std::vector<std::vector<std::pair<std::uint16_t, float>>> influences(counts[0]);
    std::size_t                                               dropped = 0;
    std::vector<std::size_t>                                  bones;
    for (const MotionChannel &channel : weights) {
        if (channel.frame < 0 || static_cast<std::size_t>(channel.frame) != frame || channel.keys.empty()) {
            continue;
        }
        if (channel.target < 0) {
            Fail("a skin's bone is negative in {}", alias);
        }
        const std::size_t bone = static_cast<std::size_t>(channel.target);
        if (bone >= bind_world.size()) {
            Fail("a skin's bone is outside the skeleton of {}", alias);
        }
        auto slot_at = std::ranges::find(bones, bone);
        if (slot_at == bones.end()) {
            bones.push_back(bone);
            slot_at = bones.end() - 1;
        }
        const auto slot = static_cast<std::uint16_t>(slot_at - bones.begin());
        for (const MotionKey &key : channel.keys) {
            const std::size_t vertex = key.frame;
            if (vertex >= influences.size()) {
                // Like the strips, a skin may weight a vertex past the stream's count that the mesh still holds. Weights past all of it
                // (a character given another's weight file) would land outside the mesh, and are dropped.
                // The mesh's bytes, not its size word, bound what it can hold.
                if (offsets[0] + (vertex + 1) * 16 > std::min(size, b.size())) {
                    dropped++;
                    continue;
                }
                influences.resize(vertex + 1);
            }
            influences[vertex].emplace_back(slot, key.value[0] / 100.0f);
        }
    }
    if (!bones.empty()) {
        std::vector<float> matrices;
        for (const std::size_t bone : bones) {
            const std::optional<Matrix> inverse = Inverse(bind_world[bone]);
            if (!inverse) {
                Fail("a bind matrix of {} can't be inverted", alias);
            }
            // The vertices stay in the mesh's own space, which the game starts them from by the mesh's local matrix.
            const Matrix bind = Multiply(*inverse, mesh_bind);
            matrices.insert(matrices.end(), bind.begin(), bind.end());
        }
        const std::size_t accessor = gltf.Accessor(matrices, 16, "MAT4", false);
        if (!gltf.doc.contains("skins")) {
            gltf.doc["skins"] = Json::array();
        }
        gltf.doc["skins"].push_back({{"joints", bones}, {"inverseBindMatrices", accessor}});
        gltf.doc["nodes"][frame]["skin"] = gltf.doc["skins"].size() - 1;
    }

    const std::size_t face = Word(b, 40);
    std::size_t       at = face + Word(b, face + 4);
    const std::size_t strips = Word(b, face + 8);
    std::size_t       most = 0;
    for (const auto &influence : influences) {
        most = std::max(most, influence.size());
    }
    if (most > kMostInfluences) {
        Fail("a vertex of {} is weighted by {} bones, past the {} this reads", alias, most, kMostInfluences);
    }
    const std::size_t groups = (std::max<std::size_t>(most, 1) + 3) / 4;
    Json              primitives = Json::array();
    Json              metadata = Json::array();
    Json              empty_strips = Json::array();
    const std::array<bool, 4> enabled = {true, true, true, has_colours};
    for (std::size_t strip = 0; strip < strips; strip++) {
        const std::uint32_t kind = Word(b, at);
        const std::size_t   corners = Word(b, at + 4);
        const std::size_t   material = Word(b, at + 8);
        at += 12;
        std::array<std::vector<float>, 4>                                   streams;
        std::array<std::vector<std::size_t>, 4>                             ids;
        std::vector<std::vector<std::uint16_t>>                             joints(groups);
        std::vector<std::vector<float>>                                     joint_weights(groups);
        for (std::size_t corner = 0; corner < corners; corner++) {
            for (std::size_t s = 0; s < 4; s++) {
                if (!enabled[s]) {
                    continue;
                }
                const std::size_t id = Word(b, at);
                at += 4;
                // The game reads an index past a stream's count from the bytes after it; a few of the disc's meshes rely on that.
                if (id >= counts[s] && offsets[s] + (id + 1) * 16 > size) {
                    Fail("stream {} index {} outside {} ({})", s, id, counts[s], alias);
                }
                ids[s].push_back(id);
                std::vector<float> v = Floats(b, offsets[s] + id * 16, s == 2 ? 2 : (s == 3 ? 4 : 3));
                if (s == 1) {
                    float squares = -0.0f;
                    for (const float x : v) {
                        squares += x * x;
                    }
                    const float length = std::sqrt(squares);
                    if (length > 1e-20f) {
                        for (float &x : v) {
                            x /= length;
                        }
                    } else {
                        v[1] = 1;
                    }
                }
                if (s == 3) {
                    for (float &x : v) {
                        x = x < 0 ? 0.0f : (x > 1 ? 1.0f : x);
                    }
                }
                streams[s].insert(streams[s].end(), v.begin(), v.end());
                if (s == 0 && !bones.empty()) {
                    if (id >= influences.size()) {
                        Fail("a skinned corner of {} indexes a vertex past its weights", alias);
                    }
                    const auto &influence = influences[id];
                    float       total = -0.0f;
                    for (const auto &[slot, weight] : influence) {
                        total += weight;
                    }
                    for (std::size_t group = 0; group < groups; group++) {
                        for (std::size_t component = 0; component < 4; component++) {
                            const std::size_t k = group * 4 + component;
                            joints[group].push_back(k < influence.size() ? influence[k].first : 0);
                            joint_weights[group].push_back(k < influence.size() ? influence[k].second / (total > 0 ? total : 1.0f)
                                                                                : (total == 0 && k == 0 ? 1.0f : 0.0f));
                        }
                    }
                }
            }
        }
        if (corners == 0) {
            empty_strips.push_back({{"index", strip}, {"type", kind}, {"material", material}});
            continue;
        }
        Json attributes = Json::object();
        static constexpr std::array<const char *, 4> kAttributes = {"POSITION", "NORMAL", "TEXCOORD_0", "COLOR_0"};
        for (std::size_t s = 0; s < 4; s++) {
            if (!enabled[s]) {
                continue;
            }
            const std::size_t width = s == 2 ? 2 : (s == 3 ? 4 : 3);
            attributes[kAttributes[s]] = gltf.Accessor(streams[s], width, width == 2 ? "VEC2" : (width == 4 ? "VEC4" : "VEC3"), s == 0);
        }
        if (!bones.empty()) {
            for (std::size_t group = 0; group < groups; group++) {
                attributes[std::format("JOINTS_{}", group)] = gltf.Joints(joints[group]);
                attributes[std::format("WEIGHTS_{}", group)] = gltf.Accessor(joint_weights[group], 4, "VEC4", false);
            }
        }
        // Dark Cloud's strip word says only how corners join: 4 a strip, anything else a list.
        Json primitive = {{"attributes", std::move(attributes)}, {"mode", kind == 4 ? 5 : 4}};
        if (material < materials.size()) {
            primitive["material"] = material_base + material;
        }
        primitives.push_back(std::move(primitive));
        metadata.push_back({{"type", kind},
                            {"material", material},
                            {"source_vertices", ids[0]},
                            {"source_normals", ids[1]},
                            {"source_uvs", ids[2]},
                            {"source_colours", ids[3]}});
    }
    if (!primitives.empty()) {
        gltf.doc["meshes"].push_back({{"primitives", std::move(primitives)}});
        gltf.doc["nodes"][frame]["mesh"] = gltf.doc["meshes"].size() - 1;
    }
    Json originals = Json::object();
    static constexpr std::array<const char *, 4> kStreams = {"positions", "normals", "uvs", "colours"};
    for (std::size_t s = 0; s < 4; s++) {
        Json values = Json::array();
        for (std::size_t i = 0; i < header_counts[s]; i++) {
            values.push_back(FloatList(Floats(b, header_offsets[s] + i * 16, 4)));
        }
        originals[kStreams[s]] = std::move(values);
    }
    Json out = {{"frame", frame},
                {"vertex_count", header_counts[0]},
                {"normal_count", header_counts[1]},
                {"uv_count", header_counts[2]},
                {"colour_count", header_counts[3]},
                {"primitives", std::move(metadata)},
                {"materials", std::move(materials)},
                {"reserved_u32", {Word(b, 8), Word(b, 60)}},
                {"face_reserved_u32", {Word(b, face), Word(b, face + 12)}},
                {"streams", std::move(originals)}};
    if (dropped > 0) {
        out["dropped_weights"] = dropped;
    }
    if (!empty_strips.empty()) {
        out["empty_strips"] = std::move(empty_strips);
    }
    out["record_u32"] = HeaderWords(b, face);
    std::vector<std::pair<std::size_t, std::size_t>> covered = {{0, 64}, {face, at}};
    for (std::size_t s = 0; s < 4; s++) {
        if (static_cast<std::int32_t>(header_offsets[s]) > 0) {
            covered.emplace_back(header_offsets[s], header_offsets[s] + header_counts[s] * 16);
        }
    }
    const std::size_t material_offset = Word(b, 56);
    covered.emplace_back(material_offset, material_offset + material_count * 96);
    const auto padding = PaddingWords(b, size, covered);
    if (!padding.empty()) {
        out["padding_u32"] = padding;
    }
    return out;
}

Json BindPoseJson(const std::string &alias, const std::vector<Matrix> &matrices) {
    Json list = Json::array();
    for (const Matrix &m : matrices) {
        list.push_back(MatrixJson(m));
    }
    return {{"alias", alias}, {"matrices", std::move(list)}};
}

Json ChannelsJson(std::span<const MotionChannel> channels) {
    Json list = Json::array();
    for (const MotionChannel &channel : channels) {
        list.push_back(ChannelJson(channel));
    }
    return list;
}

Analysis Stage::AnalyzeFile(const File &file, std::vector<std::tuple<std::string, std::uint32_t, std::size_t>> &checksums) const {
    Analysis analysis;
    analysis.alias = file.key;
    std::vector<Resource> &resources = analysis.resources;
    Discover(ReadWhole(file.path), file.key, resources);
    for (const Resource &r : resources) {
        checksums.emplace_back(r.alias, Crc32(r.data), r.data.size());
    }
    for (const Resource &r : resources) {
        if (LowerAscii(AliasExtension(r.alias)) == "ico") {
            analysis.icons.push_back(r);
        }
    }
    // A loose model's motion, weights and bind pose beside it, which are its.
    if (const std::string_view extension = AliasExtension(file.key); extension == "mds" || extension == "mdt") {
        for (const char *sibling_extension : {"mot", "wgt", "bbp"}) {
            const std::string sibling = WithExtension(file.key, sibling_extension);
            if (keys_.contains(sibling)) {
                Discover(ReadWhole(PathOf(data_, sibling)), sibling, resources);
            }
        }
    }
    for (const Resource &r : resources) {
        if (LowerAscii(AliasExtension(r.alias)) == "stb" && IsCompiledScript(r.data)) {
            for (ActorLoad &load : ActorLoads(r.data)) {
                analysis.loads.emplace_back(r.alias, std::move(load));
            }
            analysis.literals.emplace_back(r.alias, StringLiterals(r.data));
        }
    }
    const auto links = ScriptLinks(resources);
    const auto linked_to = [&](const std::string &model, const std::string &alias) {
        const auto found = links.find(model);
        return found != links.end() && found->second.contains(alias);
    };
    std::vector<std::pair<std::string, Json>> profiles;
    for (const Resource &r : resources) {
        if (AliasExtension(r.alias) == "cfg" && CharacterParent(r.alias)) {
            if (std::optional<Json> profile = ReadProfile(r.alias, r.data)) {
                profiles.emplace_back(r.alias, std::move(*profile));
            }
        }
    }
    const ProfileActions keyed = KeyActions(profiles);
    std::map<std::string, std::vector<MotionChannel>> parsed;
    std::map<std::string, std::vector<Matrix>>        poses;
    for (const Resource &r : resources) {
        const std::string extension = LowerAscii(AliasExtension(r.alias));
        if (extension == "mot" || extension == "wgt") {
            parsed[r.alias] = ReadChannels(r);
        } else if (extension == "bbp") {
            poses[r.alias] = ReadBindPose(r);
        }
    }

    for (const Resource &r : resources) {
        const View b = r.data;
        const bool scene = b.size() >= 4 && std::memcmp(b.data(), "MDS\0", 4) == 0;
        const bool mesh = b.size() >= 4 && std::memcmp(b.data(), "MDT\0", 4) == 0;
        if (!scene && !mesh) {
            continue;
        }
        GltfBuilder                              gltf;
        Json                                     frames = Json::array();
        std::vector<Matrix>                      locals;
        std::vector<std::int64_t>                parents;
        std::vector<std::pair<std::size_t, std::size_t>> mdts;
        if (scene) {
            SceneExtent(b);
            std::size_t       at = Word(b, 12);
            const std::size_t count = Word(b, 8);
            for (std::size_t id = 0; id < count; id++) {
                const std::vector<float> values = Floats(b, at + 48, 16);
                Matrix                   matrix{};
                std::copy(values.begin(), values.end(), matrix.begin());
                const std::size_t  mdt = Word(b, at + 40);
                const std::int32_t parent = static_cast<std::int32_t>(Word(b, at + 44));
                frames.push_back({{"id", id},
                                  {"name", RecordName(b.subspan(at + 8, 32))},
                                  {"parent", parent},
                                  {"local_matrix", MatrixJson(matrix)},
                                  {"mdt", mdt > 0 ? Json(mdts.size()) : Json()},
                                  {"reserved_u32", {Word(b, at)}},
                                  {"record_u32", {Word(b, at + 4), static_cast<std::uint32_t>(mdt)}}});
                locals.push_back(matrix);
                parents.push_back(parent);
                if (mdt > 0) {
                    mdts.emplace_back(id, mdt);
                }
                at += Word(b, at + 4);
            }
        } else {
            frames.push_back({{"id", 0}, {"name", r.alias}, {"parent", -1}, {"local_matrix", MatrixJson(Identity())}, {"mdt", 0}, {"reserved_u32", {0}}});
            locals.push_back(Identity());
            parents.push_back(-1);
            mdts.emplace_back(0, 0);
        }
        for (std::size_t f = 0; f < frames.size(); f++) {
            gltf.doc["nodes"].push_back({{"matrix", MatrixJson(locals[f])}, {"name", frames[f]["name"]}});
        }
        std::vector<Matrix> world(frames.size(), Identity());
        Json                roots = Json::array();
        for (std::size_t i = 0; i < frames.size(); i++) {
            if (parents[i] < 0) {
                roots.push_back(i);
                world[i] = locals[i];
                continue;
            }
            const auto parent = static_cast<std::size_t>(parents[i]);
            if (parent >= i) {
                Fail("a frame of {} has a parent after it", r.alias);
            }
            world[i] = Multiply(world[parent], locals[i]);
            Json &node = gltf.doc["nodes"][parent];
            if (!node.contains("children")) {
                node["children"] = Json::array();
            }
            node["children"].push_back(i);
        }
        gltf.doc["scenes"][0]["nodes"] = std::move(roots);

        const std::string stem(AliasStem(r.alias));
        std::string       weights_alias = stem + ".wgt";
        // A configuration names a model's weights beside its motion.
        if (!parsed.contains(weights_alias)) {
            if (const auto found = links.find(r.alias); found != links.end()) {
                for (const std::string &alias : found->second) {
                    if (AliasExtension(alias) == "wgt" && parsed.contains(alias)) {
                        weights_alias = alias;
                        break;
                    }
                }
            }
        }
        const auto                       weights_found = parsed.find(weights_alias);
        const std::vector<MotionChannel> no_channels;
        const std::vector<MotionChannel> &weight_channels = weights_found == parsed.end() ? no_channels : weights_found->second;
        const std::string                 pose_alias = stem + ".bbp";
        const std::vector<Matrix>        *pose = nullptr;
        if (const auto found = poses.find(pose_alias); found != poses.end()) {
            pose = &found->second;
        } else {
            for (const auto &[alias, matrices] : poses) {
                if (linked_to(r.alias, alias)) {
                    pose = &matrices;
                    break;
                }
            }
        }
        if (pose != nullptr && !weight_channels.empty()) {
            for (const MotionChannel &channel : weight_channels) {
                if (channel.keys.empty()) {
                    continue;
                }
                if (channel.frame < 0 || static_cast<std::size_t>(channel.frame) >= pose->size() || channel.target < 0 ||
                    static_cast<std::size_t>(channel.target) >= pose->size()) {
                    Fail("a skin of {} names a bind matrix it hasn't", r.alias);
                }
            }
        }
        Json meshes = Json::array();
        for (const auto &[frame, at] : mdts) {
            // Without a bind pose, a mesh binds as the frames stand.
            std::vector<Matrix> bind_world = world;
            Matrix              mesh_bind = world[frame];
            if (pose != nullptr && !weight_channels.empty()) {
                // The game chains the bind pose's matrices as local matrices, from the mesh's parent down through the frames the mesh's
                // weight channels list, and starts each vertex from the mesh's own local matrix (MotionProc2, port/src/game/gameutil.cpp).
                // The pose's other matrices aren't read, and may be empty.
                const std::int32_t    holder = parents[frame];
                std::set<std::size_t> listed;
                for (const MotionChannel &channel : weight_channels) {
                    if (channel.frame == static_cast<std::int32_t>(frame) && channel.target >= 0 && channel.target != holder &&
                        static_cast<std::size_t>(channel.target) < frames.size() && static_cast<std::size_t>(channel.target) < pose->size()) {
                        listed.insert(static_cast<std::size_t>(channel.target));
                    }
                }
                // A parent's index is below its children's, so in index order each frame's parent is chained before it.
                std::vector<std::optional<Matrix>> chained(frames.size());
                for (const std::size_t target : listed) {
                    const std::int32_t above = parents[target];
                    const std::optional<Matrix> base = above == holder ? std::optional<Matrix>(Identity())
                                                       : above >= 0    ? chained[static_cast<std::size_t>(above)]
                                                                       : std::nullopt;
                    if (base) {
                        chained[target] = Multiply(*base, (*pose)[target]);
                    }
                }
                // A weighted bone the chain doesn't reach would be read from whatever the game last left there.
                for (const MotionChannel &channel : weight_channels) {
                    if (channel.frame == static_cast<std::int32_t>(frame) && !channel.keys.empty() && channel.target != holder &&
                        (channel.target < 0 || static_cast<std::size_t>(channel.target) >= frames.size() ||
                         !chained[static_cast<std::size_t>(channel.target)])) {
                        Fail("a skin of {} weights frame {}, which its bind pose doesn't chain to", r.alias, channel.target);
                    }
                }
                for (std::size_t i = 0; i < frames.size(); i++) {
                    bind_world[i] = chained[i].value_or(Identity());
                }
                mesh_bind = locals[frame];
            }
            meshes.push_back(Mesh(gltf, b.subspan(at), frame, r.alias, weight_channels, bind_world, mesh_bind));
        }
        std::vector<std::pair<const std::string *, const std::vector<MotionChannel> *>> linked;
        for (const auto &[alias, channels] : parsed) {
            if (AliasExtension(alias) == "mot" && CompatibleMotion(channels, frames.size()) && (AliasStem(alias) == stem || linked_to(r.alias, alias))) {
                linked.emplace_back(&alias, &channels);
            }
        }
        std::vector<MotionChannel> motion_channels;
        for (const auto &[alias, channels] : linked) {
            motion_channels.insert(motion_channels.end(), channels->begin(), channels->end());
        }
        PrepareMorphs(gltf, meshes, motion_channels);
        std::vector<std::span<const MotionChannel>> motions;
        for (const auto &[alias, channels] : linked) {
            motions.emplace_back(*channels);
        }
        PrepareTransformNodes(gltf, motions);
        for (const auto &[frame, helper] : gltf.rotation_nodes) {
            frames[frame]["rotation_node"] = helper;
        }
        for (const std::size_t node : gltf.baked) {
            if (node < frames.size()) {
                frames[node]["rebaked"] = true;
            }
        }
        Json animations = Json::array();
        for (const auto &[alias, channels] : linked) {
            std::vector<KeyAction> list;
            if (const auto found = keyed.motions.find(*alias); found != keyed.motions.end()) {
                list = found->second;
            } else {
                list.push_back({Json(), 0, MotionExtent(*channels)});
            }
            Json clips = Json::array();
            for (const KeyAction &action : list) {
                const std::string                name = std::format("{}#{}", LeafStem(*alias), clips.size());
                const std::optional<std::size_t> id = AnimationClip(gltf, name, *channels, action.start, action.end, 0, true);
                clips.push_back({{"game", action.game}, {"start", action.start}, {"end", action.end}, {"index", id ? Json(*id) : Json()}});
            }
            animations.push_back({{"alias", *alias}, {"clips", std::move(clips)}});
        }
        Json bind_poses = Json::array();
        for (const auto &[alias, matrices] : poses) {
            if (alias == pose_alias || linked_to(r.alias, alias)) {
                bind_poses.push_back(BindPoseJson(alias, matrices));
            }
        }
        Json weights = Json::array();
        if (!weight_channels.empty()) {
            weights.push_back({{"alias", weights_alias}, {"channels", ChannelsJson(weight_channels)}});
        }
        Json metadata = {{"schema_version", 1},
                         {"source", r.alias},
                         {"frames", std::move(frames)},
                         {"meshes", std::move(meshes)},
                         {"motion_channels", ChannelsJson(motion_channels)},
                         {"bind_poses", bind_poses},
                         {"weights", std::move(weights)},
                         {"frames_per_second", 30}};
        if (scene) {
            metadata["record_u32"] = {Word(b, 0), Word(b, 4), Word(b, 8), Word(b, 12)};
            std::vector<std::pair<std::size_t, std::size_t>> covered = {{0, 16}};
            std::size_t                                      at = Word(b, 12);
            for (std::size_t i = 0; i < Word(b, 8); i++) {
                const std::size_t step = Word(b, at + 4);
                const std::size_t mdt = Word(b, at + 40);
                covered.emplace_back(at, at + step);
                if (mdt > 0) {
                    covered.emplace_back(mdt, mdt + Word(b, mdt + 8));
                }
                at += step;
            }
            const auto padding = PaddingWords(b, b.size(), covered);
            if (!padding.empty()) {
                metadata["padding_u32"] = padding;
            }
            metadata["size"] = b.size();
        }
        const TransformStats stats = gltf.stats;
        ModelOutput          output{r.alias, {gltf.Finish(), std::move(metadata), std::move(animations)}, {}, stats};
        for (const auto &[alias, channels] : linked) {
            output.catalog.push_back(*alias);
        }
        for (const Json &pose_json : bind_poses) {
            output.catalog.push_back(pose_json["alias"].get<std::string>());
        }
        if (parsed.contains(weights_alias)) {
            output.catalog.push_back(weights_alias);
        }
        analysis.models.push_back(std::move(output));
    }

    std::set<std::string> known;
    for (const ModelOutput &model : analysis.models) {
        known.insert(model.catalog.begin(), model.catalog.end());
    }
    for (const Resource &r : resources) {
        const std::string_view extension = AliasExtension(r.alias);
        Standalone             step;
        static const std::set<std::string_view> kSkipped = {"cfg", "clo", "chr", "chr_", "img", "tm2", "stb"};
        if (kSkipped.contains(extension)) {
            step.step = Step::Skip;
        } else if (extension != "mot" && extension != "wgt" && extension != "bbp") {
            step.step = Step::Invalid;
        } else if (known.contains(r.alias)) {
            step.step = Step::Done;
        } else if (extension == "mot") {
            step.step = Step::Motion;
            // A motion outside any character is published only into the models it drives.
            if (!CharacterParent(r.alias)) {
                const auto                &channels = parsed.at(r.alias);
                ExternalMotion             motion;
                motion.key = NativePath(r.alias, "gltf") + "#0";
                motion.actions.emplace_back(StemName(LeafStem(r.alias)), 0, MotionExtent(channels));
                motion.channels = channels;
                motion.source = r.alias;
                step.external = std::move(motion);
            }
        } else {
            step.step = Step::Standalone;
            GltfBuilder gltf;
            const auto  channels = parsed.find(r.alias);
            const auto  pose = poses.find(r.alias);
            std::size_t count = 0;
            bool        any_frame = false;
            if (channels != parsed.end()) {
                for (const MotionChannel &channel : channels->second) {
                    if (channel.frame >= 0) {
                        count = std::max<std::size_t>(count, static_cast<std::size_t>(channel.frame) + 1);
                        any_frame = true;
                    }
                }
            }
            if (!any_frame) {
                count = pose != poses.end() ? pose->second.size() : 0;
            }
            if (count > kMostFrames) {
                Fail("{} drives {} frames, past the {} a skeleton has", r.alias, count, kMostFrames);
            }
            for (std::size_t i = 0; i < count; i++) {
                Json node = {{"name", std::format("frame_{}", i)}};
                if (pose != poses.end()) {
                    node["matrix"] = i < pose->second.size() ? MatrixJson(pose->second[i]) : Json();
                }
                gltf.doc["nodes"].push_back(std::move(node));
            }
            Json scene_nodes = Json::array();
            for (std::size_t i = 0; i < count; i++) {
                scene_nodes.push_back(i);
            }
            gltf.doc["scenes"][0]["nodes"] = std::move(scene_nodes);
            Json weights = Json::array();
            if (extension == "wgt") {
                weights.push_back({{"alias", r.alias}, {"channels", channels != parsed.end() ? ChannelsJson(channels->second) : Json::array()}});
            }
            Json bind_poses = Json::array();
            if (pose != poses.end()) {
                bind_poses.push_back(BindPoseJson(r.alias, pose->second));
            }
            step.artifact = {gltf.Finish(),
                             {{"schema_version", 1},
                              {"source", r.alias},
                              {"frames", Json::array()},
                              {"meshes", Json::array()},
                              {"motion_channels", Json::array()},
                              {"weights", std::move(weights)},
                              {"bind_poses", std::move(bind_poses)},
                              {"frames_per_second", 30}},
                             Json::array()};
        }
        analysis.standalone.emplace_back(r.alias, std::move(step));
    }
    return analysis;
}

// ---- Publishing ----

MotionChannel ChannelFromJson(const Json &json) {
    MotionChannel channel;
    channel.alias = json.value("alias", "");
    channel.frame = json.at("frame").get<std::int32_t>();
    channel.target = json.at("target").get<std::int32_t>();
    channel.type = json.at("type").get<std::int32_t>();
    for (std::size_t i = 0; i < 3; i++) {
        channel.reserved[i] = json.at("reserved_u32")[i].get<std::uint32_t>();
    }
    for (const Json &key_json : json.at("keys")) {
        MotionKey key;
        key.frame = key_json.at("frame").get<std::uint32_t>();
        for (std::size_t i = 0; i < 3; i++) {
            key.reserved[i] = key_json.at("reserved_u32")[i].get<std::uint32_t>();
        }
        for (std::size_t i = 0; i < 4; i++) {
            key.value[i] = static_cast<float>(key_json.at("value")[i].get<double>());
        }
        if (key_json.contains("value_u32")) {
            std::array<std::uint32_t, 4> words{};
            for (std::size_t i = 0; i < 4; i++) {
                words[i] = key_json["value_u32"][i].get<std::uint32_t>();
            }
            key.words = words;
        }
        channel.keys.push_back(std::move(key));
    }
    return channel;
}

std::set<std::uint64_t> RebakedFrames(const Json &frames) {
    std::set<std::uint64_t> rebaked;
    if (frames.is_array()) {
        for (std::size_t f = 0; f < frames.size(); f++) {
            if (frames[f].value("rebaked", false)) {
                rebaked.insert(f);
            }
        }
    }
    return rebaked;
}

// What standard glTF can't say, and the game's rebuild needs: the stream values glTF changes (normalized normals, clamped colours, the
// values no corner uses) become overrides; nothing else of the records is dropped.
void Prune(Json &value) {
    if (value.is_array()) {
        for (Json &child : value) {
            Prune(child);
        }
        return;
    }
    if (!value.is_object()) {
        return;
    }
    value.erase("frames_per_second");
    if (const auto streams_at = value.find("streams"); streams_at != value.end()) {
        const Json streams = std::move(*streams_at);
        value.erase(streams_at);
        Json overrides = Json::object();
        struct Stream {
            const char *name;
            const char *map;
            std::size_t width;
            float       w;
        };
        for (const Stream &stream : {Stream{"positions", "source_vertices", 3, 1.0f}, Stream{"normals", "source_normals", 3, 0.0f},
                                     Stream{"uvs", "source_uvs", 2, 0.0f}, Stream{"colours", "source_colours", 4, 0.0f}}) {
            std::set<std::uint64_t> used;
            if (value.contains("primitives")) {
                for (const Json &primitive : value["primitives"]) {
                    if (primitive.contains(stream.map) && primitive[stream.map].is_array()) {
                        for (const Json &index : primitive[stream.map]) {
                            if (const auto i = Unsigned(index)) {
                                used.insert(*i);
                            }
                        }
                    }
                }
            }
            Json retained = Json::array();
            if (streams.contains(stream.name) && streams[stream.name].is_array()) {
                const Json &list = streams[stream.name];
                for (std::size_t index = 0; index < list.size(); index++) {
                    std::array<float, 4> original{};
                    for (std::size_t c = 0; c < 4; c++) {
                        original[c] = static_cast<float>(list[index][c].get<double>());
                    }
                    const float length = std::sqrt(-0.0f + original[0] * original[0] + original[1] * original[1] + original[2] * original[2]);
                    for (std::size_t component = 0; component < 4; component++) {
                        float standard = 0;
                        if (!used.contains(index)) {
                            standard = 0;
                        } else if (component >= stream.width) {
                            standard = component == 3 ? stream.w : 0.0f;
                        } else if (std::string_view(stream.name) == "normals") {
                            standard = length > 1e-20f ? original[component] / length : (component == 1 ? 1.0f : 0.0f);
                        } else if (std::string_view(stream.name) == "colours") {
                            const float c = original[component];
                            standard = c < 0 ? 0.0f : (c > 1 ? 1.0f : c);
                        } else {
                            standard = original[component];
                        }
                        if (std::bit_cast<std::uint32_t>(original[component]) != std::bit_cast<std::uint32_t>(standard)) {
                            retained.push_back({index, component, double(original[component])});
                        }
                    }
                }
            }
            if (!retained.empty()) {
                overrides[stream.name] = std::move(retained);
            }
        }
        if (!overrides.empty()) {
            value["stream_overrides"] = std::move(overrides);
        }
    }
    if (value.contains("id") && value.contains("mdt")) {
        value.erase("name");
    }
    for (auto &[key, child] : value.items()) {
        Prune(child);
    }
}

void Stage::PublishPair(const std::string &path, GltfDocument &gltf, Json &metadata, std::vector<std::string> &files) {
    if (metadata.value("kind", "") == "character") {
        for (Json &model : metadata["models"]) {
            for (const char *key : {"name", "motion_channels", "bind_poses", "weights", "schema_version"}) {
                model.erase(key);
            }
        }
        for (auto &[key, resources] : metadata["resources"].items()) {
            for (Json &resource : resources) {
                resource.erase("name");
            }
        }
    } else if (gltf.doc.contains("animations") && gltf.doc["animations"].is_array() && !gltf.doc["animations"].empty()) {
        // Each scene motion's clip covers it from frame 0 to its last key; the rest of it is kept here.
        std::vector<MotionChannel> channels;
        for (const Json &channel : metadata["motion_channels"]) {
            channels.push_back(ChannelFromJson(channel));
        }
        std::set<std::string> aliases;
        for (const MotionChannel &channel : channels) {
            aliases.insert(channel.alias);
        }
        const std::set<std::uint64_t> rebaked = RebakedFrames(metadata["frames"]);
        Json                          residue = Json::array();
        for (const std::string &alias : aliases) {
            std::vector<MotionChannel> own;
            for (const MotionChannel &channel : channels) {
                if (channel.alias == alias) {
                    own.push_back(channel);
                }
            }
            const std::pair<std::uint64_t, std::uint64_t> whole{0, MotionExtent(own)};
            for (Json &kept : RetailResidue(own, std::span(&whole, 1), rebaked)) {
                residue.push_back(std::move(kept));
            }
        }
        metadata["motion_channels"] = std::move(residue);
    }
    const auto minimal = [](Json &model) {
        if (model.contains("frames") && model["frames"].is_array()) {
            for (Json &frame : model["frames"]) {
                frame.erase("id");
                frame.erase("name");
            }
        }
        if (model.contains("meshes") && model["meshes"].is_array()) {
            for (Json &mesh : model["meshes"]) {
                mesh.erase("frame");
            }
        }
    };
    if (metadata.contains("models") && metadata["models"].is_array()) {
        for (Json &model : metadata["models"]) {
            minimal(model);
        }
    } else {
        minimal(metadata);
    }
    // Every picture by its path from the glTF, and in the sidecar by its path in the data.
    Json images = Json::array();
    if (gltf.doc.contains("images")) {
        for (std::size_t i = 0; i < gltf.doc["images"].size(); i++) {
            Json             &image = gltf.doc["images"][i];
            const std::string png = image.at("extras").at("chronicle_two").at("png").get<std::string>();
            if (!textures_.pictures.contains(png)) {
                Fail("{} names a picture the textures don't have: {}", path, png);
            }
            image["uri"] = RelativeUri(path, png);
            images.push_back({{"image", i}, {"png", png}});
            image.erase("extras");
        }
    }
    if (!images.empty()) {
        metadata["images"] = std::move(images);
    }
    if (gltf.doc.contains("meshes")) {
        for (Json &mesh : gltf.doc["meshes"]) {
            mesh.erase("extras");
        }
    }
    gltf.doc.erase("extras");
    Prune(metadata);
    const std::string sidecar = WithExtension(path, "game.json");
    if (std::optional<Bytes> buffer = Externalize(gltf, path)) {
        Write(path + ".bin", *buffer);
        files.push_back(path + ".bin");
    }
    WriteJson(path, gltf.doc);
    WriteJson(sidecar, metadata);
    Indexed(sidecar, metadata);
    files.push_back(path);
    files.push_back(sidecar);
}

Json Stage::EmbedTextureSet(GltfDocument &gltf, const TextureDocument &source) const {
    Json              document = source.document;
    const std::string folder = Folder(source.path);
    const auto        levels = [&](Json &list) {
        if (!list.is_array()) {
            return;
        }
        Json &images = gltf.doc["images"];
        if (!images.is_array()) {
            images = Json::array();
        }
        for (Json &level : list) {
            if (!level.is_string()) {
                Fail("a texture level of {} isn't a name", source.source);
            }
            const std::string name = level.get<std::string>();
            const std::string png = Picture(folder, name);
            std::size_t       image = images.size();
            for (std::size_t i = 0; i < images.size(); i++) {
                if (images[i].contains("extras") && images[i]["extras"]["chronicle_two"]["png"] == png) {
                    image = i;
                    break;
                }
            }
            if (image == images.size()) {
                images.push_back({{"name", name}, {"extras", {{"chronicle_two", {{"png", png}}}}}});
            }
            level = std::format("#/images/{}", image);
        }
    };
    for (Json &entry : document["entries"]) {
        if (!entry.contains("pictures") || !entry["pictures"].is_array()) {
            if (entry.contains("script") && entry["script"].is_array()) {
                continue;
            }
            Fail("a texture entry of {} has no pictures", source.source);
        }
        for (Json &picture : entry["pictures"]) {
            if (picture.contains("levels")) {
                levels(picture["levels"]);
            }
            if (picture.contains("variants") && picture["variants"].is_array()) {
                for (Json &variant : picture["variants"]) {
                    if (!variant.contains("levels")) {
                        Fail("a texture variant of {} has no levels", source.source);
                    }
                    levels(variant["levels"]);
                }
            }
        }
    }
    return {{"name", LeafStem(source.source)}, {"document", std::move(document)}};
}

std::optional<std::string> ResourceOperand(const std::string &command, std::size_t argument) {
    if ((command == "MODEL" || command == "SHADOW_MODEL") && argument == 0) {
        return "model";
    }
    if (command == "IMG" && argument == 1) {
        return "texture_set";
    }
    if (command == "MOTION") {
        switch (argument) {
            case 1: return "animation";
            case 2: return "bind_pose";
            case 3: return "weights";
            default: return std::nullopt;
        }
    }
    if (command == "SHADOW_MOTION") {
        switch (argument) {
            case 0: return "animation";
            case 1: return "bind_pose";
            case 2: return "weights";
            default: return std::nullopt;
        }
    }
    if (command == "LOD_MODEL") {
        switch (argument) {
            case 1: return "model";
            case 2: return "weights";
            case 3: return "bind_pose";
            default: return std::nullopt;
        }
    }
    if (command == "CLOTH") {
        return "cloth";
    }
    if (command == "EFFECT_START" && argument == 0) {
        return "character";
    }
    if (command == "EFFECT" && argument == 0) {
        return "script";
    }
    return std::nullopt;
}

using References = std::map<std::pair<std::string, std::string>, std::size_t>;

// A configuration for the bundle: resources by kind and index, KEY lines by their English names with their source frames, and sound
// frames as shares of their action.
Json RewriteProfile(Json document, const std::string &profile, const std::string &container, const References &references, NameBook &book,
                    const std::map<std::string, std::size_t> &unbound) {
    Json                                                          &commands = document.at("commands");
    std::map<std::string, std::pair<std::uint64_t, std::uint64_t>> intervals;
    for (const Json &statement : commands) {
        if (statement.value("command", "") == "KEY") {
            const Json &args = statement["args"];
            if (args.size() >= 3 && args[0].contains("value") && args[0]["value"].is_string()) {
                const auto start = args[1].contains("value") ? Unsigned(args[1]["value"]) : std::nullopt;
                const auto end = args[2].contains("value") ? Unsigned(args[2]["value"]) : std::nullopt;
                if (start && end) {
                    intervals.try_emplace(args[0]["value"].get<std::string>(), *start, *end);
                }
            }
        }
    }
    std::string effect_container = container;
    std::string motion;
    for (std::size_t index = 0; index < commands.size(); index++) {
        Json             &statement = commands[index];
        const std::string command = statement.value("command", "");
        Json             &args = statement["args"];
        if (!args.is_array()) {
            Fail("a command of {} has no arguments", profile);
        }
        const auto value_of = [](const Json &argument) -> std::optional<std::uint64_t> {
            return argument.is_object() && argument.contains("value") ? Unsigned(argument["value"]) : std::nullopt;
        };
        if (command == "MOTION") {
            const std::string id = UnboundMotion(profile, index);
            if (args.size() > 1 && args[1].contains("value") && args[1]["value"].is_string() && !args[1]["value"].get<std::string>().empty()) {
                motion = std::format("{}/{}", container, Slashed(args[1]["value"].get<std::string>()));
            } else {
                motion = id;
            }
            if (const auto found = unbound.find(motion); found != unbound.end()) {
                args[1] = {{"type", "resource"}, {"kind", "animation"}, {"index", found->second}};
            }
        } else if (command == "KEY") {
            const std::uint64_t start = args.size() > 1 ? value_of(args[1]).value_or(0) : 0;
            const std::uint64_t end = std::max(args.size() > 2 ? value_of(args[2]).value_or(0) : 0, start);
            const KeyAction     action{args.size() > 0 && args[0].value("type", "") == "string" ? args[0] : Json(), start, end};
            const std::string   name = book.Action(motion, action, "");
            if (args.size() < 4) {
                Fail("a KEY without its step in {}", profile);
            }
            Json step = args[3];
            args = Json::array({{{"type", "string"}, {"value", name}}, {{"type", "int"}, {"value", start}}, {{"type", "int"}, {"value", end}}, std::move(step)});
            continue;
        } else if (command == "SE" || command == "SELP") {
            if (args.empty()) {
                Fail("{} without its motion in {}", command, profile);
            }
            const Json        game = args[0];
            const std::string text = game.value("value", "");
            for (const std::size_t at : command == "SE" ? std::vector<std::size_t>{3} : std::vector<std::size_t>{3, 4}) {
                if (at >= args.size() || !args[at].contains("value") || !args[at]["value"].is_number()) {
                    continue;
                }
                const double frame = args[at]["value"].get<double>();
                if (frame > 1) {
                    const auto found = intervals.find(text);
                    if (found == intervals.end()) {
                        Fail("a sound's frame names no KEY: {}", text);
                    }
                    args[at] = Ratio(frame, found->second.first, found->second.second);
                }
            }
            args[0] = {{"type", "string"}, {"value", book.Reference(game)}};
            continue;
        } else if (command == "SEQ_START" || command == "SEQ") {
            if (!args.empty() && args[0].value("type", "") == "string") {
                args[0] = {{"type", "string"}, {"value", book.Reference(args[0])}};
            }
            continue;
        }
        for (std::size_t a = 0; a < args.size(); a++) {
            const std::optional<std::string> kind = ResourceOperand(command, a);
            if (!kind || !args[a].contains("value") || !args[a]["value"].is_string()) {
                continue;
            }
            const std::string value = args[a]["value"].get<std::string>();
            if (value.empty()) {
                continue;
            }
            const std::string alias = std::format("{}/{}", command == "EFFECT" ? effect_container : container, Slashed(value));
            const auto        reference = references.find({*kind, alias});
            args[a] = {{"type", "resource"}, {"kind", *kind}, {"index", reference == references.end() ? Json() : Json(reference->second)}};
            if (command == "EFFECT_START") {
                effect_container = alias;
            }
        }
    }
    return {{"commands", std::move(commands)}};
}

Published Stage::PublishNative(const Job &job) {
    Published                     out;
    const std::vector<Resource>  &resources = job.resources;
    std::vector<const Resource *> characters;
    for (const Resource &r : resources) {
        if (IsCharacter(r.alias)) {
            characters.push_back(&r);
        }
    }
    const auto in_character = [](std::string_view alias, std::string_view character) {
        const auto parent = CharacterParent(alias);
        return parent && *parent == character;
    };
    std::set<std::string> emitted;
    // A loose model published where its own character goes must be that character's model again, and nothing more.
    for (const auto &[source, artifact] : job.artifacts) {
        const std::string output = NativePath(source, "gltf");
        const auto character = std::ranges::find_if(characters, [&](const Resource *c) { return NativePath(c->alias, "gltf") == output; });
        if (character == characters.end()) {
            continue;
        }
        const Resource &original = *std::ranges::find_if(resources, [&](const Resource &r) { return r.alias == source; });
        const bool      duplicated = std::ranges::any_of(resources, [&](const Resource &r) {
            const std::string_view extension = AliasExtension(r.alias);
            return in_character(r.alias, (*character)->alias) && (extension == "mds" || extension == "mdt") && r.data == original.data;
        });
        bool auxiliary = !artifact.animations.empty();
        for (const char *key : {"motion_channels", "weights", "bind_poses"}) {
            auxiliary = auxiliary || (artifact.metadata.contains(key) && !artifact.metadata[key].empty());
        }
        if (!duplicated || auxiliary) {
            Fail("{} and {} would both be published as {}", (*character)->alias, source, output);
        }
        emitted.insert(source);
    }
    for (const Resource *character : characters) {
        const std::string &alias = character->alias;
        const std::string  path = NativePath(alias, "gltf");
        const std::string  sidecar = WithExtension(path, "game.json");
        std::vector<std::pair<std::string, Json>> profiles;
        for (const Resource &r : resources) {
            if (AliasExtension(r.alias) == "cfg" && in_character(r.alias, alias)) {
                if (std::optional<Json> document = ReadProfile(r.alias, r.data)) {
                    profiles.emplace_back(r.alias, std::move(*document));
                }
            }
        }
        const ProfileActions keyed = KeyActions(profiles);
        NameBook             book(names_);
        for (const auto &[motion, action] : keyed.order) {
            book.Action(motion, action, LeafStem(motion));
        }
        GltfDocument                       gltf = EmptyGltf();
        Json                               models = Json::array();
        References                         references;
        std::map<std::string, Json>        variants_of;
        std::set<std::string>              selected_textures;
        for (const auto &[source, artifact] : job.artifacts) {
            if (!in_character(source, alias)) {
                continue;
            }
            const auto                 offsets = MergeGltf(gltf, artifact.gltf);
            std::optional<std::size_t> model_id;
            if (artifact.metadata.contains("frames") && !artifact.metadata["frames"].empty()) {
                const std::size_t id = models.size();
                Json              metadata = artifact.metadata;
                metadata["name"] = LeafStem(source);
                metadata["scene"] = offsets.at("scenes");
                metadata["node_offset"] = offsets.at("nodes");
                for (Json &frame : metadata["frames"]) {
                    if (frame.contains("rotation_node")) {
                        frame["rotation_node"] = frame["rotation_node"].get<std::size_t>() + offsets.at("nodes");
                    }
                }
                for (Json &mesh : metadata["meshes"]) {
                    for (Json &material : mesh["materials"]) {
                        if (const auto texture_source = StringField(material, "texture_source")) {
                            selected_textures.insert(*texture_source);
                        }
                        if (material.contains("texture_images") && material["texture_images"].is_array()) {
                            for (Json &picture : material["texture_images"]) {
                                if (picture.contains("levels") && picture["levels"].is_array()) {
                                    for (Json &image : picture["levels"]) {
                                        image = image.get<std::size_t>() + offsets.at("images");
                                    }
                                }
                                if (picture.contains("variants") && picture["variants"].is_array()) {
                                    for (Json &variant : picture["variants"]) {
                                        if (variant.contains("levels") && variant["levels"].is_array()) {
                                            for (Json &image : variant["levels"]) {
                                                image = image.get<std::size_t>() + offsets.at("images");
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
                if (gltf.doc.contains("scenes") && offsets.at("scenes") < gltf.doc["scenes"].size()) {
                    gltf.doc["scenes"][offsets.at("scenes")]["name"] = LeafStem(source);
                }
                references[{"model", source}] = id;
                Rig rig{path, id, offsets.at("nodes"), {}, {}, {}, RebakedFrames(metadata["frames"])};
                const Json &frames = metadata["frames"];
                for (std::size_t f = 0; f < frames.size(); f++) {
                    const Json &node = gltf.doc["nodes"][offsets.at("nodes") + f];
                    rig.names.push_back(node.value("name", ""));
                    Vector3 translation{};
                    if (node.contains("matrix") && node["matrix"].is_array()) {
                        for (std::size_t i = 0; i < 3; i++) {
                            translation[i] = static_cast<float>(node["matrix"][12 + i].get<double>());
                        }
                    } else if (node.contains("translation")) {
                        for (std::size_t i = 0; i < 3; i++) {
                            translation[i] = static_cast<float>(node["translation"][i].get<double>());
                        }
                    }
                    rig.translations.push_back(translation);
                    if (frames[f].contains("rotation_node")) {
                        rig.helpers.emplace(f, frames[f]["rotation_node"].get<std::size_t>());
                    }
                }
                out.rigs.push_back(std::move(rig));
                models.push_back(std::move(metadata));
                model_id = id;
            }
            for (const Json &animation : artifact.animations) {
                const auto motion = StringField(animation, "alias");
                if (!motion || !model_id) {
                    continue;
                }
                Json             &variants = variants_of[*motion];
                const std::size_t previous = variants.is_array() ? variants.size() : 0;
                Json              clips = Json::array();
                for (const Json &clip : animation["clips"]) {
                    const KeyAction   action{clip["game"], clip["start"].get<std::uint64_t>(), clip["end"].get<std::uint64_t>()};
                    const std::string name = book.Action(*motion, action, LeafStem(*motion));
                    if (const auto index = Unsigned(clip["index"])) {
                        const std::size_t at = *index + offsets.at("animations");
                        gltf.doc["animations"][at]["name"] = ClipName(name, previous, LeafStem(source));
                        clips.push_back(at);
                    } else {
                        clips.push_back(nullptr);
                    }
                }
                if (!variants.is_array()) {
                    variants = Json::array();
                }
                variants.push_back({{"model", *model_id}, {"node_offset", offsets.at("nodes")}, {"animations", std::move(clips)}});
            }
            emitted.insert(source);
        }
        Json native = {{"schema_version", 1},
                       {"kind", "character"},
                       {"models", std::move(models)},
                       {"profiles", Json::object()},
                       {"resources",
                        {{"animations", Json::array()},
                         {"bind_poses", Json::array()},
                         {"weights", Json::array()},
                         {"cloths", Json::array()},
                         {"scripts", Json::array()},
                         {"children", Json::array()},
                         {"texture_sets", Json::array()}}}};
        for (const Resource &resource : resources) {
            if (!in_character(resource.alias, alias)) {
                continue;
            }
            const std::string_view extension = AliasExtension(resource.alias);
            std::string            kind;
            std::string            key;
            if (extension == "mot") {
                kind = "animation", key = "animations";
            } else if (extension == "bbp") {
                kind = "bind_pose", key = "bind_poses";
            } else if (extension == "wgt") {
                kind = "weights", key = "weights";
            } else if (extension == "clo") {
                kind = "cloth", key = "cloths";
            } else if (extension == "stb") {
                kind = "script", key = "scripts";
            } else if (extension == "chr" || extension == "chr_") {
                kind = "character", key = "children";
            } else {
                continue;
            }
            const std::size_t index = native["resources"][key].size();
            Json              value = Json::object();
            if (kind == "animation") {
                const std::vector<MotionChannel> channels = ReadChannels(resource);
                std::vector<KeyAction>           list;
                if (const auto found = keyed.motions.find(resource.alias); found != keyed.motions.end()) {
                    list = found->second;
                } else {
                    list.push_back({Json(), 0, MotionExtent(channels)});
                }
                Json                                                               actions = Json::array();
                std::vector<std::tuple<std::string, std::uint64_t, std::uint64_t>> named;
                for (const KeyAction &action : list) {
                    const std::string name = book.Action(resource.alias, action, LeafStem(resource.alias));
                    Json              auxiliary = Json::array();
                    for (const MotionChannel &channel : channels) {
                        if (channel.type > 2) {
                            auxiliary.push_back(SliceAuxiliary(channel, action.start, action.end));
                        }
                    }
                    actions.push_back({{"name", name},
                                       {"duration", action.end - action.start},
                                       {"channels", std::move(auxiliary)},
                                       {"start", action.start},
                                       {"end", action.end}});
                    named.emplace_back(name, action.start, action.end);
                }
                Json variants = Json::array();
                if (const auto found = variants_of.find(resource.alias); found != variants_of.end()) {
                    variants = std::move(found->second);
                    variants_of.erase(found);
                }
                const bool transforms = std::ranges::any_of(channels, [](const MotionChannel &c) { return (c.type >= 0 && c.type <= 2) || c.type == 12; });
                if (variants.empty() && transforms) {
                    // A motion of another pack's skeleton: placed into those models once every pack is known.
                    const std::string external = std::format("{}#{}", path, index);
                    for (Json &action : actions) {
                        action.erase("channels");
                    }
                    value = {{"external", external}, {"actions", std::move(actions)}, {"targets", Json::array()}};
                    out.externals.push_back({external, sidecar, index, channels, std::move(named), resource.alias});
                } else {
                    value = {{"actions", std::move(actions)}, {"variants", std::move(variants)}};
                }
                std::vector<std::pair<std::uint64_t, std::uint64_t>> spans;
                for (const KeyAction &action : list) {
                    spans.emplace_back(action.start, action.end);
                }
                std::set<std::uint64_t> rebaked;
                if (value.contains("variants")) {
                    for (const Json &variant : value["variants"]) {
                        if (const auto model = Unsigned(variant["model"]); model && *model < native["models"].size()) {
                            const std::set<std::uint64_t> frames = RebakedFrames(native["models"][*model]["frames"]);
                            rebaked.insert(frames.begin(), frames.end());
                        }
                    }
                }
                value["retail_channels"] = RetailResidue(channels, spans, rebaked);
            } else if (kind == "bind_pose") {
                value["matrices"] = BindPoseJson(resource.alias, ReadBindPose(resource))["matrices"];
            } else if (kind == "weights") {
                value["channels"] = ChannelsJson(ReadChannels(resource));
            } else if (kind == "cloth") {
                if (std::optional<Json> document = ReadProfile(resource.alias, resource.data)) {
                    value["commands"] = std::move((*document)["commands"]);
                }
            } else if (kind == "script") {
                // The script itself isn't the model stage's to publish.
                const std::string script = NativePath(resource.alias, "stb");
                value["path"] = script;
                value["texture_sets"] = Json::array();
                out.files.push_back(script);
            } else if (kind == "character") {
                value["path"] = NativePath(resource.alias, "gltf");
            }
            value["source"] = resource.alias;
            native["resources"][key].push_back(std::move(value));
            references[{kind, resource.alias}] = index;
        }
        // The actions of a MOTION naming no file, or a file the bundle hasn't, are kept without clips.
        std::map<std::string, std::size_t>                                   unbound;
        std::vector<std::pair<std::string, const std::vector<KeyAction> *>> missing;
        for (const auto &[motion, list] : keyed.motions) {
            if (!references.contains({"animation", motion})) {
                missing.emplace_back(motion, &list);
            }
        }
        for (const auto &[key, list] : keyed.unbound) {
            missing.emplace_back(UnboundMotion(key.first, key.second), &list);
        }
        for (const auto &[id, list] : missing) {
            Json actions = Json::array();
            for (const KeyAction &action : *list) {
                actions.push_back({{"name", book.Action(id, action, "")}, {"duration", action.end - action.start}, {"start", action.start}, {"end", action.end}});
            }
            const std::size_t index = native["resources"]["animations"].size();
            native["resources"]["animations"].push_back({{"actions", std::move(actions)}, {"variants", Json::array()}});
            unbound[id] = index;
        }
        for (const TextureDocument &document : textures_.documents) {
            if (!in_character(document.source, alias) && !selected_textures.contains(document.source)) {
                continue;
            }
            const std::size_t index = native["resources"]["texture_sets"].size();
            native["resources"]["texture_sets"].push_back(EmbedTextureSet(gltf, document));
            references[{"texture_set", document.source}] = index;
        }
        const std::size_t texture_count = native["resources"]["texture_sets"].size();
        for (Json &model : native["models"]) {
            std::set<std::size_t> dependencies;
            for (const Json &mesh : model["meshes"]) {
                for (const Json &material : mesh["materials"]) {
                    if (const auto texture_source = StringField(material, "texture_source")) {
                        if (const auto found = references.find({"texture_set", *texture_source}); found != references.end()) {
                            dependencies.insert(found->second);
                        }
                    }
                }
            }
            if (!dependencies.empty()) {
                model["texture_sets"] = dependencies;
            }
        }
        for (Json &script : native["resources"]["scripts"]) {
            Json sets = Json::array();
            for (std::size_t i = 0; i < texture_count; i++) {
                sets.push_back(i);
            }
            script["texture_sets"] = std::move(sets);
        }
        // Effect scripts are files of their own even when their effect character is a child pack.
        for (const Resource &resource : resources) {
            if (AliasExtension(resource.alias) != "stb" || !resource.alias.starts_with(alias + "/")) {
                continue;
            }
            if (references.contains({"script", resource.alias})) {
                continue;
            }
            const std::size_t index = native["resources"]["scripts"].size();
            native["resources"]["scripts"].push_back({{"name", LeafStem(resource.alias)},
                                                      {"path", NativePath(resource.alias, "stb")},
                                                      {"character", NativePath(*CharacterParent(resource.alias), "gltf")}});
            references[{"script", resource.alias}] = index;
        }
        for (auto &[profile, document] : profiles) {
            const std::string name = LeafStem(profile);
            if (!native.contains("default_profile")) {
                native["default_profile"] = name;
            }
            native["profiles"][name] = RewriteProfile(std::move(document), profile, alias, references, book, unbound);
        }
        Json game_names = Json::object();
        for (const auto &[name, game] : book.Names()) {
            if (!game.is_null()) {
                game_names[name] = game;
            }
        }
        if (!game_names.empty()) {
            native["game_names"] = std::move(game_names);
        }
        PublishPair(path, gltf, native, out.files);
    }
    std::map<std::string, std::vector<std::pair<const std::string *, const Artifact *>>> standalone;
    for (const auto &[alias, artifact] : job.artifacts) {
        if (!emitted.contains(alias)) {
            standalone[NativePath(alias, "gltf")].emplace_back(&alias, &artifact);
        }
    }
    for (auto &[path, entries] : standalone) {
        std::ranges::stable_sort(entries, {}, [](const auto &entry) {
            const Json &metadata = entry.second->metadata;
            return !metadata.contains("frames") || metadata["frames"].empty();
        });
        GltfDocument          gltf = EmptyGltf();
        Json                  metadata = entries[0].second->metadata;
        std::set<std::string> selected_textures;
        for (std::size_t i = 0; i < entries.size(); i++) {
            const Artifact &artifact = *entries[i].second;
            const auto      offsets = MergeGltf(gltf, artifact.gltf);
            if (i == 0) {
                for (Json &mesh : metadata["meshes"]) {
                    for (Json &material : mesh["materials"]) {
                        if (const auto texture_source = StringField(material, "texture_source")) {
                            selected_textures.insert(*texture_source);
                        }
                        if (material.contains("texture_images") && material["texture_images"].is_array()) {
                            for (Json &picture : material["texture_images"]) {
                                for (Json *levels : {picture.contains("levels") ? &picture["levels"] : nullptr}) {
                                    if (levels != nullptr && levels->is_array()) {
                                        for (Json &image : *levels) {
                                            image = image.get<std::size_t>() + offsets.at("images");
                                        }
                                    }
                                }
                                if (picture.contains("variants") && picture["variants"].is_array()) {
                                    for (Json &variant : picture["variants"]) {
                                        if (variant.contains("levels") && variant["levels"].is_array()) {
                                            for (Json &image : variant["levels"]) {
                                                image = image.get<std::size_t>() + offsets.at("images");
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            } else {
                for (const char *key : {"motion_channels", "weights", "bind_poses"}) {
                    for (const Json &item : artifact.metadata[key]) {
                        metadata[key].push_back(item);
                    }
                }
            }
        }
        metadata["kind"] = metadata.contains("frames") && !metadata["frames"].empty() ? "model" : "animation";
        if (!selected_textures.empty()) {
            Json sets = Json::array();
            for (const TextureDocument &document : textures_.documents) {
                if (selected_textures.contains(document.source)) {
                    sets.push_back(EmbedTextureSet(gltf, document));
                }
            }
            metadata["texture_sets"] = std::move(sets);
        }
        PublishPair(path, gltf, metadata, out.files);
    }
    return out;
}

// ---- Placing motions of other packs ----

/** Each family of skeletons (models with the same frame names) the motion could drive, and how well the motion's first translation keys
 * fit its rest pose: the best member's share of matching keys. */
std::vector<std::pair<float, std::vector<std::size_t>>> FamilyScores(const ExternalMotion &motion, const std::vector<const Rig *> &rigs) {
    std::map<std::size_t, std::optional<std::span<const MotionKey>>> translations_by_frame;
    for (const MotionChannel &channel : motion.channels) {
        if (channel.frame < 0 || channel.type < 0 || channel.type > 2) {
            continue;
        }
        auto &entry = translations_by_frame[static_cast<std::size_t>(channel.frame)];
        if (channel.type == 2) {
            entry = channel.keys.empty() ? std::nullopt : std::optional<std::span<const MotionKey>>(channel.keys);
        }
    }
    const std::size_t needed = translations_by_frame.empty() ? 0 : translations_by_frame.rbegin()->first + 1;
    std::vector<std::pair<std::size_t, Vector3>> translations;
    for (const auto &[frame, keys] : translations_by_frame) {
        if (keys) {
            translations.emplace_back(frame, Vector3{(*keys)[0].value[0], (*keys)[0].value[1], (*keys)[0].value[2]});
        }
    }
    std::map<std::vector<std::string>, std::vector<std::size_t>> families;
    for (std::size_t i = 0; i < rigs.size(); i++) {
        if (rigs[i]->names.size() >= needed) {
            families[rigs[i]->names].push_back(i);
        }
    }
    std::vector<std::pair<float, std::vector<std::size_t>>> scores;
    for (auto &[names, members] : families) {
        float best = 0;
        for (const std::size_t member : members) {
            const std::vector<Vector3> &rest = rigs[member]->translations;
            std::size_t                 matched = 0;
            for (const auto &[frame, value] : translations) {
                const Vector3 &r = rest[frame];
                const float    length = std::sqrt(-0.0f + r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
                float          distance = -0.0f;
                for (int i = 0; i < 3; i++) {
                    distance += (r[i] - value[i]) * (r[i] - value[i]);
                }
                if (std::sqrt(distance) <= 1e-3f * std::max(length, 1.0f)) {
                    matched++;
                }
            }
            best = std::max(best, static_cast<float>(matched) / static_cast<float>(std::max<std::size_t>(translations.size(), 1)));
        }
        scores.emplace_back(translations.empty() ? 0.0f : best, std::move(members));
    }
    return scores;
}

/** The candidates whose skeleton the motion drives: each has every frame it keys, and its family scores within 0.2 of the best, which
 * matches at least half the translation keys. */
std::set<std::size_t> FittingRigs(const ExternalMotion &motion, const std::vector<Rig> &rigs, const std::set<std::size_t> &candidates) {
    std::vector<const Rig *>  subset;
    std::vector<std::size_t> index;
    for (const std::size_t i : candidates) {
        subset.push_back(&rigs[i]);
        index.push_back(i);
    }
    const auto scores = FamilyScores(motion, subset);
    float      best = 0;
    for (const auto &[score, members] : scores) {
        best = std::max(best, score);
    }
    std::set<std::size_t> out;
    if (best < 0.5f) {
        return out;
    }
    for (const auto &[score, members] : scores) {
        if (score >= best - 0.2f) {
            for (const std::size_t m : members) {
                out.insert(index[m]);
            }
        }
    }
    return out;
}

std::string BundleOf(const std::string &key) {
    return LowerAscii(std::string_view(key).substr(0, key.find('#')));
}

/** The models each motion of another pack is published into, from the loads the game's scripts make: a motion pack loaded into an actor
 * plays on the character the same script function last loaded into that actor (or any it loads there). A motion nothing loads goes
 * where the game loads a copy of it, or into the one model its skeleton fits best.
 *
 * Kazarov's converter also places motions on the player's unit (actor 0, the packs its main unit can load), from a list of packs game
 * code loads, and prefers the main unit's models among equal fits. Every pack those name is Dark Cloud 2's (mainchr/, menu/, sg/, chara/
 * c01_base and c02_base), and Dark Cloud's data has none of them, so this stage, which reads only Dark Cloud's, leaves them out. */
std::vector<std::set<std::size_t>> PlaceExternals(const std::vector<Rig> &rigs, const std::vector<ExternalMotion> &externals,
                                                  const std::vector<std::pair<std::string, ActorLoad>> &loads,
                                                  const std::map<std::string, std::set<std::string>> &literals) {
    const auto published = [](std::string_view raw) { return LowerAscii(NativePath(raw, "gltf")); };
    std::map<std::string, std::set<std::size_t>> by_path;
    for (std::size_t i = 0; i < rigs.size(); i++) {
        by_path[LowerAscii(rigs[i].path)].insert(i);
    }
    std::map<std::string, std::set<std::string>> leaves;
    const auto                                   add_leaf = [&](const std::string &path) {
        leaves[path.substr(path.rfind('/') == std::string::npos ? 0 : path.rfind('/') + 1)].insert(path);
    };
    for (const ExternalMotion &motion : externals) {
        add_leaf(BundleOf(motion.key));
    }
    for (const auto &[path, members] : by_path) {
        add_leaf(path);
    }
    const auto resolve = [&](const std::string &raw) -> std::set<std::string> {
        const std::string path = published(raw);
        if (raw.find('/') != std::string::npos) {
            return {path};
        }
        const auto found = leaves.find(path);
        return found == leaves.end() ? std::set<std::string>() : found->second;
    };
    std::map<std::pair<std::string, std::int32_t>, std::vector<const ActorLoad *>> characters;
    for (const auto &[script, load] : loads) {
        if (!load.motion) {
            characters[{script, load.actor}].push_back(&load);
        }
    }
    std::vector<std::string>           methods;
    std::vector<std::size_t>           orphans;
    std::vector<std::set<std::size_t>> out;
    std::set<std::size_t>              all;
    for (std::size_t i = 0; i < rigs.size(); i++) {
        all.insert(i);
    }
    for (const ExternalMotion &motion : externals) {
        const std::string     bundle = BundleOf(motion.key);
        std::set<std::size_t> owners;
        std::set<std::size_t> wider;
        for (const auto &[script, load] : loads) {
            if (!resolve(load.path).contains(bundle)) {
                continue;
            }
            if (!load.motion) {
                // The pack's own profile builds or extends the actor: its own models are candidates.
                if (const auto found = by_path.find(bundle); found != by_path.end()) {
                    owners.insert(found->second.begin(), found->second.end());
                }
            }
            if (load.actor == 0) {
                continue; // the player's unit: only Dark Cloud 2's packs are placed there (see above)
            }
            std::vector<const ActorLoad *> others;
            if (const auto found = characters.find({script, load.actor}); found != characters.end()) {
                for (const ActorLoad *character : found->second) {
                    if (!resolve(character->path).contains(bundle)) {
                        others.push_back(character);
                    }
                }
            }
            const ActorLoad *last = nullptr;
            for (const ActorLoad *character : others) {
                if (character->function == load.function && character->instruction < load.instruction &&
                    (last == nullptr || character->instruction >= last->instruction)) {
                    last = character;
                }
            }
            for (const ActorLoad *character : others) {
                std::set<std::size_t> &into = last == nullptr || last == character ? owners : wider;
                for (const std::string &path : resolve(character->path)) {
                    if (const auto found = by_path.find(path); found != by_path.end()) {
                        into.insert(found->second.begin(), found->second.end());
                    }
                }
            }
        }
        std::set<std::size_t> fitting = FittingRigs(motion, rigs, owners);
        if (fitting.empty() && !wider.empty()) {
            owners.insert(wider.begin(), wider.end());
            fitting = FittingRigs(motion, rigs, owners);
        }
        if (!fitting.empty()) {
            methods.push_back("linked");
            out.push_back(std::move(fitting));
            continue;
        }
        std::string leaf = bundle.substr(bundle.rfind('/') == std::string::npos ? 0 : bundle.rfind('/') + 1);
        while (leaf.ends_with(".gltf")) {
            leaf.resize(leaf.size() - 5);
        }
        const std::string pack = leaf + ".chr";
        bool              mentioned = false;
        for (const auto &[script, strings] : literals) {
            for (const std::string &literal : strings) {
                if (literal.find('/') != std::string::npos ? published(literal) == bundle : literal == pack) {
                    mentioned = true;
                    break;
                }
            }
            if (mentioned) {
                break;
            }
        }
        // A motion nothing loads is placed after every other, from its loaded copies.
        if (!mentioned && owners.empty()) {
            orphans.push_back(out.size());
            out.emplace_back();
        } else {
            out.push_back(FittingRigs(motion, rigs, all));
        }
        methods.push_back("heuristic");
    }
    for (const std::size_t index : orphans) {
        const ExternalMotion &motion = externals[index];
        const std::string     bundle = BundleOf(motion.key);
        const std::string     leaf = bundle.substr(bundle.rfind('/') == std::string::npos ? 0 : bundle.rfind('/') + 1);
        std::set<std::size_t> copies;
        for (std::size_t copy = 0; copy < externals.size(); copy++) {
            const std::string path = BundleOf(externals[copy].key);
            if (path != bundle && path.ends_with("/" + leaf) && methods[copy] == "linked") {
                copies.insert(out[copy].begin(), out[copy].end());
            }
        }
        std::set<std::size_t> placed = FittingRigs(motion, rigs, copies);
        if (placed.empty()) {
            const std::set<std::size_t> fitting = FittingRigs(motion, rigs, all);
            std::vector<const Rig *>    every;
            for (const Rig &rig : rigs) {
                every.push_back(&rig);
            }
            std::optional<std::pair<float, std::size_t>> best;
            for (const auto &[score, members] : FamilyScores(motion, every)) {
                for (const std::size_t member : members) {
                    if (!fitting.contains(member)) {
                        continue;
                    }
                    // The best score, and of equals the first model (Kazarov first prefers Dark Cloud 2's main-unit models; see above).
                    if (!best || score > best->first || (score == best->first && member < best->second)) {
                        best = std::pair(score, member);
                    }
                }
            }
            if (best) {
                placed = {best->second};
            }
        }
        out[index] = std::move(placed);
    }
    return out;
}

// Places the motions of other packs that `list` names (motion, rig) into the character bundle at `path`: their clips, and their entries
// among its animations.
void Stage::PlaceInto(const std::string &path, const std::vector<std::pair<std::size_t, std::size_t>> &list,
                      const std::vector<std::set<std::uint64_t>> &rebaked) {
    const std::string sidecar_path = WithExtension(path, "game.json");
    GltfDocument      gltf{ReadJson(path), {}};
    Json              sidecar = ReadJson(sidecar_path);
    if (gltf.doc.contains("buffers")) {
        for (const Json &buffer : gltf.doc["buffers"]) {
            gltf.buffers.push_back(ReadWhole(PathOf(data_, OnDisk(path + ".bin"))));
            gltf.buffers.back().resize(buffer.at("byteLength").get<std::size_t>());
        }
    }
    GltfBuilder temp;
    temp.doc["nodes"] = gltf.doc["nodes"];
    std::map<std::string, std::string> prefixes;
    std::map<std::size_t, Json>        entries;
    for (const auto &[motion_index, rig_index] : list) {
        const ExternalMotion &motion = externals_[motion_index];
        const Rig            &rig = rigs_[rig_index];
        const std::string     bundle = motion.key.substr(0, motion.key.find('#'));
        if (!prefixes.contains(bundle)) {
            std::set<std::string> taken;
            for (const auto &[_, prefix] : prefixes) {
                taken.insert(prefix);
            }
            const std::string base = LeafStem(bundle);
            std::string       name = base;
            for (int suffix = 2; taken.contains(name); suffix++) {
                name = std::format("{}_{}", base, suffix);
            }
            prefixes[bundle] = name;
        }
        const std::string prefix = prefixes[bundle];
        temp.rotation_nodes.clear();
        for (const auto &[frame, helper] : rig.helpers) {
            temp.rotation_nodes[rig.node_offset + frame] = helper;
        }
        if (!entries.contains(motion_index)) {
            Json actions = Json::array();
            for (const auto &[name, start, end] : motion.actions) {
                Json auxiliary = Json::array();
                for (const MotionChannel &channel : motion.channels) {
                    if (channel.type > 2) {
                        auxiliary.push_back(SliceAuxiliary(channel, start, end));
                    }
                }
                actions.push_back({{"name", name}, {"duration", end - start}, {"channels", std::move(auxiliary)}, {"start", start}, {"end", end}});
            }
            Json entry = {{"external", motion.key}, {"actions", std::move(actions)}, {"variants", Json::array()}};
            // A motion of no bundle of its own is found, and rebuilt, where it was placed.
            if (!motion.sidecar) {
                std::vector<std::pair<std::uint64_t, std::uint64_t>> spans;
                for (const auto &[name, start, end] : motion.actions) {
                    spans.emplace_back(start, end);
                }
                entry["source"] = motion.source;
                entry["retail_channels"] = RetailResidue(motion.channels, spans, rebaked[motion_index]);
            }
            entries.emplace(motion_index, std::move(entry));
        }
        Json             &entry = entries[motion_index];
        const std::size_t previous = entry["variants"].size();
        std::string       scene;
        const std::size_t scene_index = Unsigned(sidecar["models"][rig.model].value("scene", Json(0))).value_or(0);
        if (gltf.doc.contains("scenes") && scene_index < gltf.doc["scenes"].size()) {
            scene = gltf.doc["scenes"][scene_index].value("name", "");
        }
        Json clips = Json::array();
        for (const auto &[name, start, end] : motion.actions) {
            const auto clip = AnimationClip(temp, ClipName(std::format("{}/{}", prefix, name), previous, scene), motion.channels, start, end,
                                            rig.node_offset, false);
            clips.push_back(clip ? Json(*clip) : Json());
        }
        entry["variants"].push_back({{"model", rig.model}, {"node_offset", rig.node_offset}, {"animations", std::move(clips)}});
    }
    stats_.Add(temp.stats);
    gltf.doc["nodes"] = temp.doc["nodes"];
    const GltfDocument                 added = temp.Finish();
    std::map<std::string, std::size_t> offsets;
    for (const char *key : {"buffers", "bufferViews", "accessors", "animations"}) {
        offsets[key] = gltf.doc.contains(key) && gltf.doc[key].is_array() ? gltf.doc[key].size() : 0;
    }
    for (const char *key : {"buffers", "bufferViews", "accessors", "animations"}) {
        if (!added.doc.contains(key)) {
            continue;
        }
        const std::string_view name = key;
        for (Json value : added.doc[key]) {
            if (name == "bufferViews") {
                value["buffer"] = value["buffer"].get<std::size_t>() + offsets["buffers"];
            } else if (name == "accessors" && value.contains("bufferView") && Unsigned(value["bufferView"])) {
                value["bufferView"] = value["bufferView"].get<std::size_t>() + offsets["bufferViews"];
            } else if (name == "animations") {
                for (Json &sampler : value["samplers"]) {
                    sampler["input"] = sampler["input"].get<std::size_t>() + offsets["accessors"];
                    sampler["output"] = sampler["output"].get<std::size_t>() + offsets["accessors"];
                }
            }
            if (!gltf.doc.contains(key)) {
                gltf.doc[key] = Json::array();
            }
            gltf.doc[key].push_back(std::move(value));
        }
    }
    gltf.buffers.insert(gltf.buffers.end(), added.buffers.begin(), added.buffers.end());
    for (auto &[index, entry] : entries) {
        for (Json &variant : entry["variants"]) {
            for (Json &clip : variant["animations"]) {
                if (const auto at = Unsigned(clip)) {
                    clip = *at + offsets["animations"];
                }
            }
        }
        Prune(entry);
        if (!sidecar.contains("resources") || !sidecar["resources"].contains("animations") || !sidecar["resources"]["animations"].is_array()) {
            Fail("a motion was placed into {}, which isn't a character", path);
        }
        sidecar["resources"]["animations"].push_back(std::move(entry));
    }
    if (std::optional<Bytes> buffer = Externalize(gltf, path)) {
        Write(path + ".bin", *buffer);
        if (std::ranges::find(files_, path + ".bin") == files_.end()) {
            files_.push_back(path + ".bin");
        }
    }
    WriteJson(path, gltf.doc);
    WriteJson(sidecar_path, sidecar);
    Indexed(sidecar_path, sidecar);
}

void Stage::PublishExternal() {
    const std::vector<std::set<std::size_t>>                       placed = PlaceExternals(rigs_, externals_, loads_, literals_);
    std::map<std::string, std::vector<std::pair<std::size_t, std::size_t>>> work;
    std::vector<std::set<std::string>>                             targets(externals_.size());
    std::vector<std::set<std::uint64_t>>                           rebaked(externals_.size());
    for (std::size_t index = 0; index < placed.size(); index++) {
        for (const std::size_t rig : placed[index]) {
            rebaked[index].insert(rigs_[rig].rebaked.begin(), rigs_[rig].rebaked.end());
            work[rigs_[rig].path].emplace_back(index, rig);
            targets[index].insert(rigs_[rig].path);
        }
    }
    // Each bundle placed into and each motion's own sidecar are a step of what follows the last file.
    const std::size_t steps = std::max<std::size_t>(work.size() + externals_.size(), 1);
    std::size_t       step = 0;
    const auto        advance = [&] { Advance(finish_from_ + finish_span_ * step++ / steps); };
    for (const auto &[path, list] : work) {
        advance();
        try {
            PlaceInto(path, list, rebaked);
        } catch (...) {
            Fail("{}: {}", path, Why(std::current_exception()));
        }
    }
    std::vector<std::pair<std::string, Json>> own_bundles;
    for (std::size_t index = 0; index < externals_.size(); index++) {
        advance();
        const ExternalMotion &motion = externals_[index];
        if (!motion.sidecar) {
            // A motion no model plays and no bundle holds keeps all its keys in a bundle of its own, beside a model of its name.
            if (targets[index].empty()) {
                Json channels = Json::array();
                for (Json &channel : RetailResidue(motion.channels, {}, {})) {
                    channel["complete"] = true;
                    channel["alias"] = motion.source;
                    channels.push_back(std::move(channel));
                }
                own_bundles.emplace_back(NativePath(motion.source, "motion.gltf"),
                                         Json{{"schema_version", 1}, {"kind", "animation"}, {"source", motion.source}, {"motion_channels", std::move(channels)}});
            }
            continue;
        }
        Json document = ReadJson(*motion.sidecar);
        Json residue = Json::array();
        if (targets[index].empty()) {
            // A motion no model plays has no clips, so it keeps every key.
            for (Json &channel : RetailResidue(motion.channels, {}, {})) {
                channel["complete"] = true;
                residue.push_back(std::move(channel));
            }
        } else {
            std::vector<std::pair<std::uint64_t, std::uint64_t>> spans;
            for (const auto &[name, start, end] : motion.actions) {
                spans.emplace_back(start, end);
            }
            for (Json &channel : RetailResidue(motion.channels, spans, rebaked[index])) {
                residue.push_back(std::move(channel));
            }
        }
        Prune(residue);
        Json &resource = document["resources"]["animations"][motion.resource];
        resource["retail_channels"] = std::move(residue);
        resource["targets"] = targets[index];
        WriteJson(*motion.sidecar, document);
        Indexed(*motion.sidecar, document);
    }
    for (auto &[path, metadata] : own_bundles) {
        GltfDocument gltf = EmptyGltf();
        PublishPair(path, gltf, metadata, files_);
    }
}

void Stage::WriteIndex() {
    Json index = Json::object();
    for (const auto &[sidecar, entries] : index_) {
        for (const auto &[alias, entry] : entries) {
            if (!index.contains(alias)) {
                index[alias] = entry;
            }
        }
    }
    // Each source's size and CRC-32, so the game rebuilding it can tell it's writing over the very bytes it was converted from.
    for (auto &[alias, entry] : index.items()) {
        if (const auto found = checksums_.find(alias); found != checksums_.end()) {
            entry["crc32"] = found->second.first;
            entry["size"] = found->second.second;
        }
    }
    const std::string text = Dump(index);
    WriteWhole(data_ / "models.json", std::span(reinterpret_cast<const unsigned char *>(text.data()), text.size()));
}

std::size_t Stage::Run() {
    const auto started = std::chrono::steady_clock::now();
    const auto seconds = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count(); };

    std::vector<File> files;
    for (File &file : ModelFiles(data_)) {
        keys_.insert(file.key);
        const std::string lower = LowerAscii(file.key);
        if (lower.ends_with(".pss") || lower == "sound/sound.dat" || lower == "sound/sound.hd3") {
            continue;
        }
        files.push_back(std::move(file));
    }
    // Models and meshes first, so that a motion beside one is taken in with it before it's read on its own.
    const auto loose_model = [](const File &file) {
        const std::string_view name = std::string_view(file.key).substr(file.key.rfind('/') == std::string::npos ? 0 : file.key.rfind('/') + 1);
        const std::size_t      dot = name.rfind('.');
        const std::string_view extension = dot == std::string_view::npos || dot == 0 ? std::string_view() : name.substr(dot + 1);
        return extension == "mds" || extension == "mdt";
    };
    std::ranges::stable_sort(files, [&](const File &a, const File &b) { return std::pair(!loose_model(a), a.key) < std::pair(!loose_model(b), b.key); });
    std::uint64_t total = 0;
    for (const File &file : files) {
        total += file.size;
    }
    // The bar, in the files' bytes: the textures' names first, then each file read and published, then what follows the last.
    const std::uint64_t planning = std::max<std::uint64_t>(total / 8, 1);
    const std::uint64_t finishing = std::max<std::uint64_t>(total / 16, 1);
    progress_ = {.bytes = 0, .total_bytes = planning + total + finishing, .files = 0, .total_files = files.size()};

    Report plan;
    plan.say = report_.say;
    plan.progress = [&](const RawProgress &now) {
        if (now.total_bytes != 0) {
            progress_.bytes = std::max(progress_.bytes, static_cast<std::uint64_t>(static_cast<double>(planning) * now.bytes / now.total_bytes));
        }
        return report_.progress(progress_);
    };
    textures_ = LoadTextures(PlanTextureDocuments(data_, plan, threads_));
    const double planned = seconds();
    Advance(planning);

    for (std::size_t first = 0; first < files.size(); first += kChunk) {
        const std::size_t count = std::min(kChunk, files.size() - first);
        struct Result {
            std::optional<Analysis>                                         analysis;
            std::exception_ptr                                              error;
            std::vector<std::tuple<std::string, std::uint32_t, std::size_t>> checksums;
        };
        std::vector<Result> results(count);
        Parallel(
            count,
            [&](std::size_t i) {
                const File &file = files[first + i];
                if (file.size > kLargest) {
                    return;
                }
                // Any failure is the file's: kept until it's committed, and dropped if another file has converted it already.
                try {
                    results[i].analysis = AnalyzeFile(file, results[i].checksums);
                } catch (...) {
                    results[i].analysis.reset();
                    results[i].error = std::current_exception();
                }
            },
            [&](std::size_t i) { return files[first + i].size; });
        // Committed in order: a file another has already converted is left alone, its failure too.
        std::vector<Job> jobs;
        for (std::size_t i = 0; i < count; i++) {
            Result &result = results[i];
            for (auto &[alias, crc, size] : result.checksums) {
                checksums_[alias] = {crc, size};
            }
            const std::string &alias = files[first + i].key;
            if (result.error) {
                if (converted_.contains(alias)) {
                    continue;
                }
                Fail("{}: {}", alias, Why(result.error));
            }
            if (!result.analysis || converted_.contains(alias)) {
                continue;
            }
            Analysis &analysis = *result.analysis;
            Job       job;
            for (Resource &icon : analysis.icons) {
                converted_.insert(icon.alias);
                icons_.push_back(std::move(icon));
            }
            for (auto &load : analysis.loads) {
                loads_.push_back(std::move(load));
            }
            for (auto &[script, strings] : analysis.literals) {
                literals_[script] = std::move(strings);
            }
            for (ModelOutput &model : analysis.models) {
                stats_.Add(model.stats);
                converted_.insert(model.alias);
                catalog_.insert(model.catalog.begin(), model.catalog.end());
                job.artifacts.insert_or_assign(model.alias, std::move(model.artifact));
            }
            for (auto &[resource, step] : analysis.standalone) {
                if (converted_.contains(resource)) {
                    continue;
                }
                switch (step.step) {
                    case Step::Skip: continue;
                    case Step::Invalid: Fail("{} isn't a model resource this can publish", resource);
                    case Step::Done: break;
                    case Step::Motion:
                        if (!catalog_.contains(resource) && step.external) {
                            job.externals.push_back(std::move(*step.external));
                        }
                        break;
                    case Step::Standalone:
                        if (!catalog_.contains(resource)) {
                            job.artifacts.insert_or_assign(resource, std::move(step.artifact));
                            catalog_.insert(resource);
                        }
                        break;
                }
                converted_.insert(resource);
            }
            // What a character takes in is its, whichever file it's met in again.
            for (const Resource &character : analysis.resources) {
                if (!IsCharacter(character.alias)) {
                    continue;
                }
                for (const Resource &r : analysis.resources) {
                    const auto             parent = CharacterParent(r.alias);
                    const std::string_view extension = AliasExtension(r.alias);
                    static const std::set<std::string_view> kClaimed = {"mot", "bbp", "wgt", "clo", "stb", "chr", "chr_", "cfg"};
                    if (parent && *parent == character.alias && kClaimed.contains(extension)) {
                        converted_.insert(r.alias);
                    }
                }
                converted_.insert(character.alias);
            }
            job.resources = std::move(analysis.resources);
            jobs.push_back(std::move(job));
        }
        results.clear();

        // Published together; a bundle two files would write is written again in their order, the later one kept.
        std::vector<Published> published(jobs.size());
        const auto publish = [&](const Job &job) {
            try {
                return PublishNative(job);
            } catch (...) {
                Fail("{}: {}", job.resources.empty() ? std::string("a model") : job.resources.front().alias, Why(std::current_exception()));
            }
        };
        Parallel(jobs.size(), [&](std::size_t j) { published[j] = publish(jobs[j]); }, [](std::size_t) { return std::uint64_t{0}; });
        std::map<std::string, std::size_t> writers;
        for (const Published &p : published) {
            for (const std::string &file : p.files) {
                writers[file]++;
            }
        }
        for (std::size_t j = 0; j < jobs.size(); j++) {
            if (std::ranges::any_of(published[j].files, [&](const std::string &file) { return writers[file] > 1; })) {
                publish(jobs[j]);
                Advance(progress_.bytes);
            }
        }
        for (std::size_t j = 0; j < jobs.size(); j++) {
            files_.insert(files_.end(), published[j].files.begin(), published[j].files.end());
            for (ExternalMotion &motion : jobs[j].externals) {
                externals_.push_back(std::move(motion));
            }
            for (ExternalMotion &motion : published[j].externals) {
                externals_.push_back(std::move(motion));
            }
            for (Rig &rig : published[j].rigs) {
                rigs_.push_back(std::move(rig));
            }
        }
        progress_.files += count;
        Advance(progress_.bytes);
    }
    finish_from_ = progress_.bytes;
    finish_span_ = finishing;

    PublishExternal();

    // Memory card icons, named beside the textures' pictures.
    std::set<std::string> used;
    for (const std::string &picture : textures_.pictures) {
        used.insert(LowerAscii(picture));
    }
    std::ranges::sort(icons_, {}, &Resource::alias);
    for (const Resource &icon : icons_) {
        Advance(progress_.bytes);
        std::string candidate = UntaggedDocumentPath(WithExtension(icon.alias, "img"));
        for (std::size_t at; (at = candidate.find(".json")) != std::string::npos;) {
            candidate.replace(at, 5, ".png");
        }
        const std::string image = Reserve(candidate, icon.alias, used);
        const std::string path = NativePath(icon.alias, "gltf");
        GltfDocument      gltf;
        try {
            gltf = MemoryCardIcon(icon.data, RelativeUri(path, image));
        } catch (...) {
            Fail("{}: {}", icon.alias, Why(std::current_exception()));
        }
        WriteJson(path, gltf.doc);
    }

    WriteIndex();
    progress_.files = progress_.total_files;
    Advance(progress_.total_bytes);
    std::size_t helpers = stats_.helpers.size();
    report_.say(std::format("models: {} plain, {} rebaked (largest pose error {:.2e}), {} shear helpers, {} boundary keys, {} motions of other packs",
                            stats_.plain, stats_.baked, stats_.baked_error, helpers, stats_.boundary_keys, externals_.size()));
    report_.say(std::format("published {} model files and models.json, textures planned in {:.1f} s, in {:.1f} s", written_.size(), planned, seconds()));
    return written_.size();
}

} // namespace

std::size_t PublishModels(const fs::path &data, const Report &report, unsigned threads, const fs::path &motion_names) {
    const unsigned count = threads != 0 ? threads : std::clamp(std::thread::hardware_concurrency(), 1u, 16u);
    Stage          stage(data, report, count, motion_names);
    return stage.Run();
}

} // namespace noktus::convert
