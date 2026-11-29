#include "packs.hpp"

#include <algorithm>
#include <fstream>
#include <map>
#include <string_view>
#include <system_error>

#include <nlohmann/json.hpp>

namespace noktus::launcher {

namespace fs = std::filesystem;

namespace {

constexpr int kSchemaVersion = 1; // datapacks.json's, as the game reads it

nlohmann::json ReadJson(const fs::path &path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        return nlohmann::json();
    }
    return nlohmann::json::parse(stream, nullptr, false);
}

std::string Text(const nlohmann::json &object, const char *key) {
    const auto found = object.is_object() ? object.find(key) : object.end();
    return found != object.end() && found->is_string() ? found->get<std::string>() : std::string();
}

void Describe(Pack &pack, const fs::path &folder) {
    const nlohmann::json manifest = ReadJson(folder / "modpack.json");
    pack.name = Text(manifest, "name");
    pack.version = Text(manifest, "version");
    pack.author = Text(manifest, "author");
    pack.description = Text(manifest, "description");
    if (pack.name.empty()) {
        pack.name = pack.folder;
    }
}

// Each pack folder under one place, by folder name.
void Gather(const fs::path &place, bool shipped, std::map<std::string, Pack> &found) {
    std::error_code error;
    for (fs::directory_iterator it(place, error), end; !error && it != end; it.increment(error)) {
        if (!it->is_directory(error)) {
            continue;
        }
        const std::string folder = ToUtf8(it->path().filename());
        Pack             &pack = found[folder];
        pack.folder = folder;
        // The player's copy is the one the game loads, so it's the one described.
        if (shipped) {
            pack.shipped = true;
            if (!pack.player) {
                Describe(pack, it->path());
            }
        } else {
            pack.player = true;
            Describe(pack, it->path());
        }
    }
}

// One folder's name, as the game takes a pack's: nothing that leaves the datapacks folder or names a drive.
bool SafeName(std::string_view name) {
    return !name.empty() && name != "." && name != ".." && name.find_first_of("/\\:") == std::string_view::npos;
}

fs::path Config(const Places &places) {
    return places.packs / "datapacks.json";
}

} // namespace

PackList ReadPacks(const Places &places) {
    PackList                    list;
    std::map<std::string, Pack> found;
    Gather(places.packs, false, found);
    Gather(places.shipped_packs, true, found);

    std::vector<std::string> order;
    std::error_code          error;
    // No list of the player's: the game turns on the packs its own list names (assets/datapacks/datapacks.json), and so does this.
    fs::path config = Config(places);
    if (!fs::exists(config, error) && fs::exists(places.shipped_packs / "datapacks.json", error)) {
        config = places.shipped_packs / "datapacks.json";
        list.defaults = true;
    }
    if (fs::exists(config, error)) {
        const nlohmann::json root = ReadJson(config);
        const auto           version = root.is_object() ? root.find("schema_version") : root.end();
        if (!root.is_object() || version == root.end() || !version->is_number_integer() || *version != kSchemaVersion || !root.contains("load_order") ||
            !root["load_order"].is_array()) {
            list.problem = "datapacks.json isn't one the game reads (schema_version 1 and a load_order list), so the game loads no packs. "
                           "Saving here writes a new one.";
        } else {
            // The game turns every pack off if any name isn't one folder's: so does this, saying why.
            for (const auto &entry : root["load_order"]) {
                if (!entry.is_string() || !SafeName(entry.get<std::string>())) {
                    list.problem = "datapacks.json names a pack by something other than a folder's name, so the game loads no packs. Saving here "
                                   "writes a new one.";
                    order.clear();
                    break;
                }
                if (std::ranges::find(order, entry.get<std::string>()) == order.end()) {
                    order.push_back(entry.get<std::string>());
                }
            }
        }
    }
    for (const std::string &folder : order) {
        const auto it = found.find(folder);
        Pack       pack;
        if (it != found.end()) {
            pack = it->second;
            found.erase(it);
        } else {
            pack.folder = pack.name = folder;
            pack.missing = true;
        }
        pack.on = true;
        list.packs.push_back(std::move(pack));
    }
    std::vector<Pack> rest;
    for (auto &[folder, pack] : found) {
        rest.push_back(std::move(pack));
    }
    std::ranges::sort(rest, [](const Pack &a, const Pack &b) { return a.name < b.name; });
    list.packs.insert(list.packs.end(), rest.begin(), rest.end());
    return list;
}

bool WritePacks(const Places &places, const std::vector<Pack> &packs, std::string &error) {
    nlohmann::json root = nlohmann::json::object();
    {
        std::error_code exists_error;
        if (fs::exists(Config(places), exists_error)) {
            nlohmann::json old = ReadJson(Config(places));
            if (old.is_object()) {
                root = std::move(old);
            }
        }
    }
    root["schema_version"] = kSchemaVersion;
    nlohmann::json order = nlohmann::json::array();
    for (const Pack &pack : packs) {
        if (pack.on) {
            order.push_back(pack.folder);
        }
    }
    root["load_order"] = std::move(order);

    std::error_code made;
    fs::create_directories(places.packs, made);
    if (made) {
        error = "Can't make the datapacks folder: " + made.message();
        return false;
    }
    // Written beside and then moved over, so the game never reads half of one.
    fs::path written = Config(places);
    written += ".new";
    {
        std::ofstream stream(written, std::ios::binary | std::ios::trunc);
        stream << root.dump(2) << '\n';
        if (!stream) {
            error = "Can't write " + ToUtf8(written);
            return false;
        }
    }
    std::error_code moved;
    fs::rename(written, Config(places), moved);
    if (moved) {
        error = "Can't replace datapacks.json: " + moved.message();
        return false;
    }
    return true;
}

} // namespace noktus::launcher
