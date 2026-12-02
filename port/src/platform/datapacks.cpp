#include "platform/datapacks.hpp"

#include <nlohmann/json.hpp>

#include <atomic>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <print>
#include <ranges>
#include <stdexcept>
#include <string>
#include <system_error>
#include <unordered_map>
#include <utility>

#include "platform/paths.hpp"

namespace dc::platform::datapacks {

namespace {

constexpr int kSchemaVersion = 1;

/**
 * An enabled pack and the files it held when it loaded.
 */
struct Pack {
    std::shared_ptr<const vfs::Mount>            mount;
    std::unordered_map<std::string, std::size_t> files; /**< Each file's entry, by its case-folded path. */
};

/**
 * Enabled packs, highest priority first. A lookup reads only what each pack held when it loaded: the mount would look on disk for a
 * file it doesn't know, a check per pack on every miss, and on Windows the antivirus scans each one (docs/PC.md, on `pack`). Loaded
 * once, before anything reads the packs from another thread.
 */
std::vector<Pack> packs;
std::atomic<std::uint64_t> generation = 0;

void Diagnostic(const std::filesystem::path &path, std::string_view message) {
    std::println(stderr, "datapacks: {}: {}", PathsDisplay(path), message);
}

std::vector<std::shared_ptr<const vfs::Mount>> ReadConfig(const std::filesystem::path &directory,
                                                          const std::filesystem::path &shipped,
                                                          const std::filesystem::path &config) {
    std::ifstream stream(config, std::ios::binary);
    const auto    root = nlohmann::json::parse(stream, nullptr, false);
    const auto    version = root.is_object() ? root.find("schema_version") : root.end();
    if (!root.is_object() || version == root.end() || !version->is_number_integer() || *version != kSchemaVersion ||
        !root.contains("load_order") || !root["load_order"].is_array()) {
        throw std::runtime_error("expected schema_version 1 and a load_order array");
    }
    std::vector<std::shared_ptr<const vfs::Mount>> configured;
    for (const auto &entry : root["load_order"]) {
        if (!entry.is_string()) {
            throw std::runtime_error("load_order entries must be pack names");
        }
        const auto                 &folder = entry.get_ref<const std::string &>();
        const std::filesystem::path name = PathsFromUtf8(folder);
        if (!vfs::SafeRelative(folder) || std::distance(name.begin(), name.end()) != 1) {
            throw std::runtime_error("load_order contains an unsafe pack name");
        }
        // The player's own copy of a pack the game ships wins over the game's.
        std::error_code error;
        if (std::filesystem::is_directory(directory / name, error)) {
            configured.push_back(vfs::OpenDirectory(directory / name, true));
        } else if (!shipped.empty() && std::filesystem::is_directory(shipped / name, error)) {
            configured.push_back(vfs::OpenDirectory(shipped / name, true));
        } else {
            Diagnostic(directory / name, "pack is missing or not a folder; skipped");
        }
    }
    return configured;
}

} // namespace

std::filesystem::path ShippedDirectory() {
    return PathsExecutable().parent_path() / "assets" / "datapacks";
}

void Load(const std::filesystem::path &data_root, const std::filesystem::path &shipped) {
    Clear();
    std::error_code error;
    const auto      data = std::filesystem::weakly_canonical(data_root, error);
    if (error) {
        Diagnostic(data_root, "cannot establish the data location; packs disabled");
        return;
    }
    const auto directory = data.parent_path() / "datapacks";
    auto       config = directory / "datapacks.json";
    if (!std::filesystem::exists(config, error)) {
        // No choice of the player's yet: the packs the game turns on by itself, listed beside them.
        if (shipped.empty() || !std::filesystem::exists(shipped / "datapacks.json", error)) {
            return;
        }
        config = shipped / "datapacks.json";
    }
    std::vector<std::shared_ptr<const vfs::Mount>> mounts;
    try {
        mounts = ReadConfig(directory, shipped, config);
    } catch (const std::exception &exception) {
        Diagnostic(config, std::string(exception.what()) + "; packs disabled");
        return;
    }
    for (std::shared_ptr<const vfs::Mount> &mount : std::views::reverse(mounts)) {
        Pack pack{.mount = std::move(mount), .files = {}};
        for (std::size_t entry = 0; entry < pack.mount->Count(); entry++) {
            pack.files.emplace(vfs::FoldKey(pack.mount->Name(entry)), entry);
        }
        packs.push_back(std::move(pack));
    }
}

void Clear() {
    packs.clear();
    generation++;
}

bool HoldsAny(std::string_view extension) {
    const std::string folded = vfs::FoldKey(extension);
    for (const Pack &pack : packs) {
        for (const auto &[path, entry] : pack.files) {
            if (path.ends_with(folded)) {
                return true;
            }
        }
    }
    return false;
}

std::uint64_t Generation() {
    return generation.load();
}

std::vector<vfs::Ref> Find(std::string_view relative) {
    std::vector<vfs::Ref> found;
    if (!vfs::SafeRelative(relative)) {
        return found;
    }
    const std::string key = vfs::FoldKey(relative);
    for (const Pack &pack : packs) {
        if (const auto file = pack.files.find(key); file != pack.files.end()) {
            found.emplace_back(pack.mount, file->second);
        }
    }
    return found;
}

vfs::Ref FindFirst(std::span<const std::string> alternatives) {
    for (const Pack &pack : packs) {
        for (const std::string &relative : alternatives) {
            if (!vfs::SafeRelative(relative)) {
                continue;
            }
            if (const auto file = pack.files.find(vfs::FoldKey(relative)); file != pack.files.end()) {
                return {pack.mount, file->second};
            }
        }
    }
    return {};
}

std::vector<std::string> Members(std::string_view directory) {
    std::map<std::string, std::string> names;
    if (!vfs::SafeRelative(directory)) {
        return {};
    }
    const std::string prefix = vfs::FoldKey(directory) + "/";
    // The lowest pack's spelling of a name, as each pack listed its own folder.
    for (const Pack &pack : std::views::reverse(packs)) {
        for (const auto &[key, entry] : pack.files) {
            if (key.starts_with(prefix) && key.find('/', prefix.size()) == std::string::npos) {
                const std::string name = pack.mount->Name(entry);
                names.try_emplace(key.substr(prefix.size()), name.substr(name.size() - (key.size() - prefix.size())));
            }
        }
    }
    auto values = std::views::values(names);
    return {values.begin(), values.end()};
}

} // namespace dc::platform::datapacks
