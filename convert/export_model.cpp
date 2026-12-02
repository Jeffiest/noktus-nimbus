#include "export_model.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <exception>
#include <format>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "bytes.hpp"
#include "data_files.hpp"
#include "gltf_builder.hpp"
#include "index.hpp"
#include "ktx2.hpp"
#include "png.hpp"

namespace noktus::convert {

namespace fs = std::filesystem;
using Json = nlohmann::json;

std::optional<std::string> GameTexture(std::string_view image) {
    // The model stage names a texture's own picture "<its picture file>/<the game's name>" (models.cpp), and the frames of its animation
    // and its palette variants "<file>:<reference>".
    const std::size_t slash = image.rfind('/');
    if (slash == std::string_view::npos || slash + 1 == image.size() || image.find(':') != std::string_view::npos) {
        return std::nullopt;
    }
    const std::string_view name = image.substr(slash + 1);
    if (name.find('.') != std::string_view::npos) {
        return std::nullopt;
    }
    return std::string(name);
}

namespace {

constexpr auto          kReportEvery = std::chrono::milliseconds(100);
constexpr std::uint64_t kLargestDocument = std::uint64_t{512} << 20;

std::string Lower(std::string_view text) {
    std::string lower(text);
    std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c); });
    return lower;
}

// A buffer the converter put in its document (data:...;base64,), as a memory card icon's.
std::optional<Bytes> Inline(std::string_view uri) {
    const std::size_t comma = uri.find(',');
    if (!uri.starts_with("data:") || comma == std::string_view::npos || !uri.substr(0, comma).ends_with(";base64")) {
        return std::nullopt;
    }
    const auto value = [](char c) -> int {
        return c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
    };
    Bytes         out;
    std::uint32_t bits = 0;
    int           count = 0;
    for (const char c : uri.substr(comma + 1)) {
        if (c == '=') {
            break;
        }
        const int v = value(c);
        if (v < 0) {
            return std::nullopt;
        }
        bits = (bits << 6) | static_cast<std::uint32_t>(v);
        if (++count == 4) {
            out.insert(out.end(), {static_cast<unsigned char>(bits >> 16), static_cast<unsigned char>(bits >> 8), static_cast<unsigned char>(bits)});
            bits = 0;
            count = 0;
        }
    }
    if (count == 3) {
        out.insert(out.end(), {static_cast<unsigned char>(bits >> 10), static_cast<unsigned char>(bits >> 2)});
    } else if (count == 2) {
        out.push_back(static_cast<unsigned char>(bits >> 4));
    } else if (count == 1) {
        return std::nullopt;
    }
    return out;
}

std::optional<std::size_t> Index(const Json &object, const char *key) {
    const auto found = object.find(key);
    return found != object.end() && found->is_number_unsigned() ? std::optional(found->get<std::size_t>()) : std::nullopt;
}

Json Parse(const Bytes &bytes, std::string_view name) {
    Json document = Json::parse(bytes.begin(), bytes.end(), nullptr, false);
    if (document.is_discarded() || !document.is_object()) {
        Fail("{} isn't a JSON object", name);
    }
    return document;
}

// A frame's name as the game compares it: before any "__", in any case.
std::string FrameStem(std::string_view name) {
    return Lower(name.substr(0, name.find("__")));
}

/** One model of a bundle, its parts copied out into a document and buffer of their own, every index renumbered. */
class Subset {
public:
    using Picture = std::function<std::optional<Bytes>(const Json &image)>;

    Subset(const Json &in, std::span<const unsigned char> bin, const Picture &picture) : in_(in), bin_(bin), picture_(picture) {}

    Json  doc = {{"asset", {{"version", "2.0"}, {"generator", "noktus-convert export-model"}}}};
    Bytes data;
    std::size_t pictures = 0;
    std::size_t missing = 0;

    /** The scene's nodes, every node below them, and what they reach; its clips' channels on those nodes. */
    void Scene(std::size_t scene, std::string_view suffix) {
        const Json &source = in_.at("scenes").at(scene);
        std::vector<std::size_t> stack;
        for (const Json &root : source.value("nodes", Json::array())) {
            stack.push_back(root.get<std::size_t>());
        }
        std::set<std::size_t> reached;
        while (!stack.empty()) {
            const std::size_t node = stack.back();
            stack.pop_back();
            if (node >= in_.at("nodes").size()) {
                Fail("a scene reaches node {}, which the bundle hasn't", node);
            }
            if (!reached.insert(node).second) {
                continue;
            }
            for (const Json &child : in_["nodes"][node].value("children", Json::array())) {
                stack.push_back(child.get<std::size_t>());
            }
        }
        // In the bundle's order, so a parent stays before its children as the converter wrote them.
        std::size_t placed = 0;
        for (const std::size_t node : reached) {
            nodes_[node] = placed++;
        }
        doc["nodes"] = Json::array();
        for (const std::size_t node : reached) {
            doc["nodes"].push_back(Node(in_["nodes"][node]));
        }
        Json roots = Json::array();
        for (const Json &root : source.value("nodes", Json::array())) {
            roots.push_back(nodes_.at(root.get<std::size_t>()));
        }
        Json scene_json = {{"nodes", std::move(roots)}};
        if (source.contains("name")) {
            scene_json["name"] = source["name"];
        }
        doc["scenes"] = Json::array({std::move(scene_json)});
        doc["scene"] = 0;
        Animations(suffix);
        NameExtensions(doc);
        if (!data.empty()) {
            doc["buffers"] = Json::array({{{"byteLength", data.size()}}});
        }
    }

    /** Where each of the bundle's clips went, if it did. */
    const std::map<std::size_t, std::size_t> &animations() const { return animations_; }
    const std::map<std::size_t, std::size_t> &nodes() const { return nodes_; }

private:
    const Json                    &in_;
    std::span<const unsigned char> bin_;
    const Picture                 &picture_;
    std::map<std::size_t, std::size_t> nodes_, meshes_, skins_, materials_, samplers_, accessors_, views_, animations_;
    std::map<std::size_t, std::optional<std::size_t>> textures_, images_;

    static std::size_t Add(Json &doc, const char *list, Json value) {
        if (!doc.contains(list)) {
            doc[list] = Json::array();
        }
        doc[list].push_back(std::move(value));
        return doc[list].size() - 1;
    }

    const Json &Item(const char *list, std::size_t index) const {
        const auto found = in_.find(list);
        if (found == in_.end() || !found->is_array() || index >= found->size()) {
            Fail("the bundle names {} {}, which it hasn't", list, index);
        }
        return (*found)[index];
    }

    std::size_t Append(std::span<const unsigned char> bytes) {
        while (data.size() % 4 != 0) {
            data.push_back(0);
        }
        const std::size_t at = data.size();
        data.insert(data.end(), bytes.begin(), bytes.end());
        return at;
    }

    std::size_t View(std::size_t index) {
        if (const auto found = views_.find(index); found != views_.end()) {
            return found->second;
        }
        const Json        &view = Item("bufferViews", index);
        const std::size_t  offset = view.value("byteOffset", std::size_t{0});
        const std::size_t  length = view.at("byteLength").get<std::size_t>();
        if (view.value("buffer", std::size_t{0}) != 0 || offset > bin_.size() || length > bin_.size() - offset) {
            Fail("a buffer view of the bundle reaches past its buffer");
        }
        Json copy = view;
        copy["buffer"] = 0;
        copy["byteOffset"] = Append(bin_.subspan(offset, length));
        return views_[index] = Add(doc, "bufferViews", std::move(copy));
    }

    std::size_t Accessor(std::size_t index) {
        if (const auto found = accessors_.find(index); found != accessors_.end()) {
            return found->second;
        }
        Json copy = Item("accessors", index);
        if (const auto view = Index(copy, "bufferView")) {
            copy["bufferView"] = View(*view);
        }
        if (copy.contains("sparse")) {
            Json &sparse = copy["sparse"];
            sparse["indices"]["bufferView"] = View(sparse.at("indices").at("bufferView").get<std::size_t>());
            sparse["values"]["bufferView"] = View(sparse.at("values").at("bufferView").get<std::size_t>());
        }
        return accessors_[index] = Add(doc, "accessors", std::move(copy));
    }

    std::optional<std::size_t> Image(std::size_t index) {
        if (const auto found = images_.find(index); found != images_.end()) {
            return found->second;
        }
        const Json                 &image = Item("images", index);
        const std::optional<convert::Bytes> png = picture_(image);
        std::optional<std::size_t>  placed;
        if (png) {
            Json copy = {{"mimeType", "image/png"}};
            if (image.contains("name")) {
                copy["name"] = image["name"];
                if (const std::optional<std::string> game = GameTexture(image["name"].get<std::string>())) {
                    copy["extras"] = {{"game_texture", *game}};
                }
            }
            const std::size_t at = Append(*png);
            copy["bufferView"] = Add(doc, "bufferViews", {{"buffer", 0}, {"byteOffset", at}, {"byteLength", png->size()}});
            placed = Add(doc, "images", std::move(copy));
            pictures++;
        } else {
            missing++;
        }
        return images_[index] = placed;
    }

    std::optional<std::size_t> Texture(std::size_t index) {
        if (const auto found = textures_.find(index); found != textures_.end()) {
            return found->second;
        }
        Json                       copy = Item("textures", index);
        std::optional<std::size_t> placed;
        if (const auto image = Index(copy, "source")) {
            if (const auto at = Image(*image)) {
                copy["source"] = *at;
                if (const auto sampler = Index(copy, "sampler")) {
                    if (const auto found = samplers_.find(*sampler); found != samplers_.end()) {
                        copy["sampler"] = found->second;
                    } else {
                        copy["sampler"] = samplers_[*sampler] = Add(doc, "samplers", Item("samplers", *sampler));
                    }
                }
                placed = Add(doc, "textures", std::move(copy));
            }
        }
        return textures_[index] = placed;
    }

    // A texture reference renumbered, or taken away where its picture is missing.
    void TextureIn(Json &holder, const char *key) {
        if (!holder.contains(key)) {
            return;
        }
        if (const auto index = Index(holder[key], "index")) {
            if (const auto at = Texture(*index)) {
                holder[key]["index"] = *at;
                return;
            }
        }
        holder.erase(key);
    }

    std::size_t Material(std::size_t index) {
        if (const auto found = materials_.find(index); found != materials_.end()) {
            return found->second;
        }
        Json copy = Item("materials", index);
        if (copy.contains("pbrMetallicRoughness")) {
            TextureIn(copy["pbrMetallicRoughness"], "baseColorTexture");
            TextureIn(copy["pbrMetallicRoughness"], "metallicRoughnessTexture");
        }
        for (const char *key : {"normalTexture", "occlusionTexture", "emissiveTexture"}) {
            TextureIn(copy, key);
        }
        return materials_[index] = Add(doc, "materials", std::move(copy));
    }

    std::size_t Mesh(std::size_t index) {
        if (const auto found = meshes_.find(index); found != meshes_.end()) {
            return found->second;
        }
        Json copy = Item("meshes", index);
        for (Json &primitive : copy.at("primitives")) {
            for (auto &[name, accessor] : primitive.at("attributes").items()) {
                accessor = Accessor(accessor.get<std::size_t>());
            }
            if (const auto indices = Index(primitive, "indices")) {
                primitive["indices"] = Accessor(*indices);
            }
            if (const auto material = Index(primitive, "material")) {
                primitive["material"] = Material(*material);
            }
            if (primitive.contains("targets")) {
                for (Json &target : primitive["targets"]) {
                    for (auto &[name, accessor] : target.items()) {
                        accessor = Accessor(accessor.get<std::size_t>());
                    }
                }
            }
        }
        return meshes_[index] = Add(doc, "meshes", std::move(copy));
    }

    std::size_t Skin(std::size_t index) {
        if (const auto found = skins_.find(index); found != skins_.end()) {
            return found->second;
        }
        Json copy = Item("skins", index);
        for (Json &joint : copy.at("joints")) {
            const auto found = nodes_.find(joint.get<std::size_t>());
            if (found == nodes_.end()) {
                Fail("a skin names node {}, outside its model", joint.get<std::size_t>());
            }
            joint = found->second;
        }
        if (const auto skeleton = Index(copy, "skeleton")) {
            const auto found = nodes_.find(*skeleton);
            if (found == nodes_.end()) {
                copy.erase("skeleton");
            } else {
                copy["skeleton"] = found->second;
            }
        }
        if (const auto matrices = Index(copy, "inverseBindMatrices")) {
            copy["inverseBindMatrices"] = Accessor(*matrices);
        }
        return skins_[index] = Add(doc, "skins", std::move(copy));
    }

    Json Node(const Json &node) {
        Json copy = node;
        if (copy.contains("children")) {
            Json children = Json::array();
            for (const Json &child : copy["children"]) {
                children.push_back(nodes_.at(child.get<std::size_t>()));
            }
            copy["children"] = std::move(children);
        }
        if (const auto mesh = Index(copy, "mesh")) {
            copy["mesh"] = Mesh(*mesh);
        }
        if (const auto skin = Index(copy, "skin")) {
            copy["skin"] = Skin(*skin);
        }
        return copy;
    }

    // Each clip's channels on the model's nodes; a clip of the bundle's other models left out. A clip the converter named for this model's
    // scene ("walk@c01s") is named as its motion's.
    void Animations(std::string_view suffix) {
        const auto list = in_.find("animations");
        if (list == in_.end() || !list->is_array()) {
            return;
        }
        for (std::size_t a = 0; a < list->size(); a++) {
            const Json            &animation = (*list)[a];
            Json                   channels = Json::array();
            Json                   samplers = Json::array();
            std::map<std::size_t, std::size_t> sampler_at;
            for (const Json &channel : animation.at("channels")) {
                const auto node = Index(channel.at("target"), "node");
                if (!node || !nodes_.contains(*node)) {
                    continue;
                }
                const std::size_t sampler = channel.at("sampler").get<std::size_t>();
                if (!sampler_at.contains(sampler)) {
                    Json copy = animation.at("samplers").at(sampler);
                    copy["input"] = Accessor(copy.at("input").get<std::size_t>());
                    copy["output"] = Accessor(copy.at("output").get<std::size_t>());
                    sampler_at[sampler] = samplers.size();
                    samplers.push_back(std::move(copy));
                }
                Json copy = channel;
                copy["sampler"] = sampler_at[sampler];
                copy["target"]["node"] = nodes_.at(*node);
                channels.push_back(std::move(copy));
            }
            if (channels.empty()) {
                continue;
            }
            Json copy = {{"channels", std::move(channels)}, {"samplers", std::move(samplers)}};
            if (animation.contains("name") && animation["name"].is_string()) {
                std::string name = animation["name"].get<std::string>();
                if (!suffix.empty() && name.ends_with(suffix) && name.size() > suffix.size()) {
                    name.resize(name.size() - suffix.size());
                }
                copy["name"] = std::move(name);
            }
            animations_[a] = Add(doc, "animations", std::move(copy));
        }
    }
};

Bytes Glb(const Json &doc, const Bytes &bin) {
    std::string text = doc.dump();
    while (text.size() % 4 != 0) {
        text.push_back(' ');
    }
    std::size_t padded = bin.size();
    while (padded % 4 != 0) {
        padded++;
    }
    const std::size_t total = 12 + 8 + text.size() + (bin.empty() ? 0 : 8 + padded);
    if (total > 0xFFFFFFFFu) {
        Fail("a model is too large for a .glb");
    }
    Bytes out;
    out.reserve(total);
    const auto word = [&out](std::uint32_t value) {
        for (int i = 0; i < 4; i++) {
            out.push_back(static_cast<unsigned char>(value >> (i * 8)));
        }
    };
    word(0x46546C67); // "glTF"
    word(2);
    word(static_cast<std::uint32_t>(total));
    word(static_cast<std::uint32_t>(text.size()));
    word(0x4E4F534A); // "JSON"
    out.insert(out.end(), text.begin(), text.end());
    if (!bin.empty()) {
        word(static_cast<std::uint32_t>(padded));
        word(0x004E4942); // "BIN"
        out.insert(out.end(), bin.begin(), bin.end());
        out.resize(total, 0);
    }
    return out;
}

/** What the game knows of a model that glTF can't say: each clip's source frames, and what the game does with each frame. */
Json Companion(const std::string &bundle, const Json &sidecar, std::size_t scene, const std::vector<std::string> &scene_names, const Json &gltf,
               const Subset &subset) {
    Json out = {{"schema_version", 1}, {"kind", "model_export"}, {"bundle", bundle}, {"model", scene_names[scene]}};
    std::optional<std::size_t> model;
    const Json                 models = sidecar.value("models", Json::array());
    for (std::size_t m = 0; m < models.size(); m++) {
        if (Index(models[m], "scene").value_or(m) == scene) {
            model = m;
            break;
        }
    }
    const auto scene_of = [&](std::size_t m) -> std::optional<std::string> {
        if (m < models.size()) {
            const std::size_t s = Index(models[m], "scene").value_or(m);
            if (s < scene_names.size()) {
                return scene_names[s];
            }
        }
        return std::nullopt;
    };
    if (model && models[*model].contains("source")) {
        out["source"] = models[*model]["source"];
    }

    // The configuration's MODEL and SHADOW_MODEL: which model draws the other's shadow.
    std::set<std::string> cloth_frames;
    std::set<std::string> cloth_bounds;
    const Json            resources = sidecar.value("resources", Json::object());
    if (sidecar.contains("profiles") && sidecar["profiles"].is_object()) {
        for (const auto &[name, profile] : sidecar["profiles"].items()) {
            std::optional<std::size_t> main;
            std::optional<std::size_t> shadow;
            for (const Json &command : profile.value("commands", Json::array())) {
                const std::string word = command.value("command", "");
                const Json        args = command.value("args", Json::array());
                const auto        resource = [&](const char *kind) -> std::optional<std::size_t> {
                    if (!args.empty() && args[0].value("type", "") == "resource" && args[0].value("kind", "") == kind) {
                        return Index(args[0], "index");
                    }
                    return std::nullopt;
                };
                if (word == "MODEL") {
                    main = resource("model");
                } else if (word == "SHADOW_MODEL") {
                    shadow = resource("model");
                } else if (word == "CLOTH") {
                    const auto cloth = resource("cloth");
                    const Json cloths = resources.value("cloths", Json::array());
                    if (cloth && *cloth < cloths.size()) {
                        for (const Json &line : cloths[*cloth].value("commands", Json::array())) {
                            const Json values = line.value("args", Json::array());
                            if (values.empty() || values[0].value("type", "") != "string") {
                                continue;
                            }
                            const std::string frame = FrameStem(values[0].value("value", ""));
                            if (line.value("command", "") == "FRAME") {
                                cloth_frames.insert(frame);
                            } else if (line.value("command", "") == "BOUND") {
                                cloth_bounds.insert(frame);
                            }
                        }
                    }
                }
            }
            if (main && shadow && model) {
                if (*model == *main && scene_of(*shadow)) {
                    out["shadow_model"] = *scene_of(*shadow);
                } else if (*model == *shadow && scene_of(*main)) {
                    out["shadow_of"] = *scene_of(*main);
                }
            }
        }
    }

    // Each clip by its motion and the frames it took there, in the .glb's order.
    std::map<std::size_t, Json> actions;
    for (const Json &motion : resources.value("animations", Json::array())) {
        const Json list = motion.value("actions", Json::array());
        for (const Json &variant : motion.value("variants", Json::array())) {
            if (!model || Index(variant, "model") != model) {
                continue;
            }
            const Json clips = variant.value("animations", Json::array());
            for (std::size_t k = 0; k < clips.size() && k < list.size(); k++) {
                const auto clip = clips[k].is_number_unsigned() ? std::optional(clips[k].get<std::size_t>()) : std::nullopt;
                if (!clip) {
                    continue;
                }
                const auto placed = subset.animations().find(*clip);
                if (placed == subset.animations().end()) {
                    continue;
                }
                Json action = {{"name", subset.doc["animations"][placed->second].value("name", "")},
                               {"motion", motion.contains("source") ? motion["source"] : motion.value("external", Json())},
                               {"start", list[k].value("start", Json())},
                               {"end", list[k].value("end", Json())}};
                actions[placed->second] = std::move(action);
            }
        }
    }
    Json action_list = Json::array();
    for (auto &[index, action] : actions) {
        action_list.push_back(std::move(action));
    }
    out["actions"] = std::move(action_list);

    // Each of the model's frames, by its node's name, and what the game does with it besides posing it.
    std::set<std::size_t> joints;
    for (const Json &skin : subset.doc.value("skins", Json::array())) {
        for (const Json &joint : skin.at("joints")) {
            joints.insert(joint.get<std::size_t>());
        }
    }
    Json frames = Json::array();
    if (model) {
        const Json        list = models[*model].value("frames", Json::array());
        const Json        meshes = models[*model].value("meshes", Json::array());
        const std::size_t offset = Index(models[*model], "node_offset").value_or(0);
        for (std::size_t f = 0; f < list.size(); f++) {
            const auto node = subset.nodes().find(offset + f);
            if (node == subset.nodes().end()) {
                continue;
            }
            const std::string name = gltf.at("nodes").at(offset + f).value("name", "");
            Json              roles = Json::array();
            if (const auto mdt = Index(list[f], "mdt"); mdt && *mdt < meshes.size()) {
                roles.push_back(meshes[*mdt].value("kind", "") == "collision" ? "collision" : "mesh");
            }
            if (joints.contains(node->second)) {
                roles.push_back("joint");
            }
            if (cloth_frames.contains(FrameStem(name))) {
                roles.push_back("cloth");
            }
            if (cloth_bounds.contains(FrameStem(name))) {
                roles.push_back("cloth_bound");
            }
            Json frame = {{"name", name}, {"node", node->second}};
            if (const auto parent = list[f].value("parent", -1); parent >= 0) {
                frame["parent"] = gltf.at("nodes").at(offset + static_cast<std::size_t>(parent)).value("name", "");
            }
            if (!roles.empty()) {
                frame["roles"] = std::move(roles);
            }
            frames.push_back(std::move(frame));
        }
    }
    out["frames"] = std::move(frames);
    return out;
}

/** Where a bundle's models go: `<bundle>.glb` for its only one, `<bundle>/<scene>.glb` for each of several. */
std::vector<std::string> ModelPaths(std::string_view bundle, const std::vector<std::string> &scenes) {
    const std::string        stem(bundle.substr(0, bundle.size() - 5));
    std::vector<std::string> paths;
    if (scenes.size() == 1) {
        paths.push_back(stem);
        return paths;
    }
    std::set<std::string> taken;
    for (std::size_t s = 0; s < scenes.size(); s++) {
        const std::string base = PlainName(scenes[s]) && scenes[s].find('/') == std::string::npos ? scenes[s] : std::format("scene_{}", s);
        std::string       name = base;
        for (int suffix = 2; !taken.insert(Lower(name)).second; suffix++) {
            name = std::format("{}_{}", base, suffix);
        }
        paths.push_back(stem + "/" + name);
    }
    return paths;
}

struct Bundle {
    const DataFiles::File *file = nullptr;
    std::uint64_t          bytes = 0; // with its buffer, for the progress
};

struct Exporting {
    const DataFiles                                   &source;
    const std::map<std::string, const DataFiles::File *> &by_name; // folded
    const fs::path                                    &out;
    std::vector<Bundle>                                bundles; // largest first
    std::atomic<std::size_t>                           next = 0;
    std::atomic<std::size_t>                           done = 0;
    std::atomic<std::uint64_t>                         bytes = 0;
    std::atomic<std::size_t>                           models = 0;
    std::atomic<std::size_t>                           pictures = 0;
    std::atomic<std::size_t>                           missing = 0;
    std::atomic<bool>                                  stop = false;
    std::mutex                                         lock;
    std::set<std::string>                              written; // folded, under lock
    std::exception_ptr                                 failure;

    const DataFiles::File *Find(std::string_view name) const {
        const auto found = by_name.find(FoldPath(name));
        return found == by_name.end() ? nullptr : found->second;
    }

    void Write(const std::string &name, std::span<const unsigned char> bytes_out) {
        {
            std::lock_guard guard(lock);
            if (!written.insert(FoldPath(name)).second) {
                Fail("two models would both be written as {}", name);
            }
        }
        WriteWhole(out / FromName(name), bytes_out);
    }

    void One(const Bundle &bundle) {
        const std::string &name = bundle.file->name;
        const Json         gltf = Parse(source.Read(*bundle.file, kLargestDocument), name);
        if (!gltf.contains("scenes") || !gltf["scenes"].is_array() || gltf["scenes"].empty()) {
            return;
        }
        convert::Bytes bin;
        if (gltf.contains("buffers") && gltf["buffers"].is_array() && !gltf["buffers"].empty()) {
            const std::string uri = gltf["buffers"][0].value("uri", "");
            if (std::optional<convert::Bytes> inline_bytes = Inline(uri)) {
                bin = std::move(*inline_bytes);
            } else {
                const auto             path = uri.starts_with("data:") ? std::nullopt : RelativeName(name, uri);
                const DataFiles::File *file = path ? Find(*path) : nullptr;
                if (file == nullptr) {
                    Fail("it names a buffer the data hasn't: {}", uri.substr(0, 64));
                }
                bin = source.Read(*file);
            }
        }
        Json sidecar = Json::object();
        if (const DataFiles::File *file = Find(name.substr(0, name.size() - 5) + ".game.json")) {
            sidecar = Parse(source.Read(*file, kLargestDocument), file->name);
        }
        // Each picture once a bundle: its models share them.
        std::map<std::string, std::optional<convert::Bytes>> cache;
        const Subset::Picture picture = [&](const Json &image) -> std::optional<convert::Bytes> {
            const std::string uri = image.value("uri", "");
            if (!Lower(uri).ends_with(".png")) {
                return std::nullopt;
            }
            const auto path = RelativeName(name, uri);
            if (!path) {
                return std::nullopt;
            }
            if (const auto found = cache.find(*path); found != cache.end()) {
                return found->second;
            }
            std::optional<convert::Bytes> png;
            if (const DataFiles::File *file = Find(path->substr(0, path->size() - 4) + ".ktx2")) {
                Rgba8 rgba;
                try {
                    rgba = ReadKtx2(source.Read(*file));
                } catch (const Failure &failure) {
                    Fail("{}: {}", file->name, failure.what());
                }
                png = Png(rgba.width, rgba.height, rgba.rgba);
            }
            return cache[*path] = png;
        };
        std::vector<std::string> scenes;
        for (std::size_t s = 0; s < gltf["scenes"].size(); s++) {
            scenes.push_back(gltf["scenes"][s].value("name", std::format("scene_{}", s)));
        }
        const std::vector<std::string> paths = ModelPaths(name, scenes);
        for (std::size_t s = 0; s < scenes.size(); s++) {
            Subset subset(gltf, bin, picture);
            subset.Scene(s, "@" + scenes[s]);
            Write(paths[s] + ".glb", Glb(subset.doc, subset.data));
            const std::string text = Companion(name, sidecar, s, scenes, gltf, subset).dump(2) + "\n";
            Write(paths[s] + ".json", std::span(reinterpret_cast<const unsigned char *>(text.data()), text.size()));
            models++;
            pictures += subset.pictures;
            missing += subset.missing;
        }
    }

    void Work() {
        try {
            for (std::size_t i; !stop && (i = next.fetch_add(1)) < bundles.size();) {
                try {
                    One(bundles[i]);
                } catch (const std::exception &error) {
                    Fail("{}: {}", bundles[i].file->name, error.what());
                }
                bytes += bundles[i].bytes;
                done++;
            }
        } catch (...) {
            std::lock_guard guard(lock);
            if (!failure) {
                failure = std::current_exception();
            }
            stop = true;
        }
    }
};

} // namespace

ModelExportSummary ExportModels(const fs::path &data, const fs::path &out, const Report &report, unsigned threads) {
    std::error_code error;
    if (fs::exists(fs::symlink_status(out, error))) {
        Fail("{} is there already: the export goes into a folder of its own", Text(out));
    }
    fs::path part = out;
    part += ".part";
    if (fs::exists(fs::symlink_status(part, error))) {
        Fail("{} is there already, from an export that didn't finish: remove it first", Text(part));
    }
    if (fs::is_directory(data, error)) {
        const fs::path folder = fs::weakly_canonical(fs::absolute(data, error), error);
        const fs::path into = fs::weakly_canonical(fs::absolute(out, error), error);
        const auto [ends, at] = std::ranges::mismatch(folder, into);
        if (!error && ends == folder.end()) {
            Fail("{} is inside the data it exports: choose a folder outside {}", Text(out), Text(data));
        }
    }

    const DataFiles                                source(data);
    std::map<std::string, const DataFiles::File *> by_name;
    for (const DataFiles::File &file : source.files()) {
        by_name.emplace(FoldPath(file.name), &file);
    }
    std::vector<Bundle> bundles;
    std::uint64_t       total = 0;
    for (const DataFiles::File &file : source.files()) {
        if (!Lower(file.name).ends_with(".gltf")) {
            continue;
        }
        if (!PlainName(file.name)) {
            Fail("the data names a file {}, which can't be written under the export's folder", file.name);
        }
        Bundle bundle{&file, file.size};
        if (const auto found = by_name.find(FoldPath(file.name + ".bin")); found != by_name.end()) {
            bundle.bytes += found->second->size;
        }
        total += bundle.bytes;
        bundles.push_back(bundle);
    }
    if (bundles.empty()) {
        Fail("{} has no models to export", Text(data));
    }

    ModelExportSummary summary;
    try {
        fs::create_directories(part, error);
        if (error) {
            Fail("can't make {}: {}", Text(part), error.message());
        }
        Exporting exporting{source, by_name, part, std::move(bundles)};
        std::ranges::stable_sort(exporting.bundles, [](const Bundle &a, const Bundle &b) { return a.bytes > b.bytes; });
        // Each thread holds a bundle's document parsed, its buffer and a model's copy: fewer than the pictures' export.
        const unsigned count = threads != 0 ? threads : std::clamp(std::thread::hardware_concurrency(), 1u, 8u);
        {
            std::vector<std::jthread> workers;
            try {
                for (unsigned i = 0; i < count; i++) {
                    workers.emplace_back([&exporting] { exporting.Work(); });
                }
                while (exporting.done < exporting.bundles.size() && !exporting.stop) {
                    std::this_thread::sleep_for(kReportEvery);
                    if (!report.progress(RawProgress{exporting.bytes, total, exporting.done, exporting.bundles.size()})) {
                        exporting.stop = true;
                    }
                }
            } catch (...) {
                exporting.stop = true;
                throw;
            }
        }
        if (exporting.failure) {
            std::rethrow_exception(exporting.failure);
        }
        if (exporting.done < exporting.bundles.size()) {
            Fail("stopped while exporting");
        }
        report.progress(RawProgress{total, total, exporting.bundles.size(), exporting.bundles.size()});
        summary = {exporting.bundles.size(), exporting.models, exporting.pictures, exporting.missing};
        fs::rename(part, out, error);
        if (error) {
            Fail("can't move {} to {}: {}", Text(part), Text(out), error.message());
        }
    } catch (...) {
        std::error_code ignored;
        fs::remove_all(part, ignored);
        throw;
    }
    return summary;
}

std::vector<std::string> ExportPaths(std::string_view bundle, const std::vector<std::string> &scenes) {
    return ModelPaths(bundle, scenes);
}

} // namespace noktus::convert
