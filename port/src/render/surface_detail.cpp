#include "render/surface_detail.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <print>
#include <unordered_map>

#include <nlohmann/json.hpp>

namespace dc::render::surface_detail {

namespace {

const Detail *g_current = nullptr; // game thread

const std::unordered_map<std::string, Detail> &Table() {
    static const std::unordered_map<std::string, Detail> table = [] {
        std::unordered_map<std::string, Detail> read;
        const char *folder = std::getenv("DC_SURFACE_DETAIL");
        if (folder == nullptr || *folder == '\0') {
            return read;
        }
        const std::filesystem::path root(folder);
        std::ifstream               stream(root / "surface_detail.json");
        const nlohmann::json        document = nlohmann::json::parse(stream, nullptr, false);
        if (!document.is_object() || !document.contains("textures") || !document["textures"].is_object()) {
            std::println(stderr, "surface detail: {} has no readable surface_detail.json", folder);
            return read;
        }
        for (const auto &[name, entry] : document["textures"].items()) {
            if (!entry.is_object() || !entry.contains("normal") || !entry["normal"].is_string()) {
                continue;
            }
            read[name] = {.normal = (root / entry["normal"].get<std::string>()).string(),
                          .strength = entry.value("strength", 1.0f),
                          .tiles = entry.value("tiles", 1.0f)};
        }
        std::println(stderr, "surface detail: {} textures from {}", read.size(), folder);
        return read;
    }();
    return table;
}

} // namespace

const Detail *Find(std::string_view texture) {
    const auto &table = Table();
    if (table.empty()) {
        return nullptr;
    }
    const auto found = table.find(std::string(texture));
    return found == table.end() ? nullptr : &found->second;
}

Scope::Scope(const Detail *detail) : previous(g_current) {
    g_current = detail;
}

Scope::~Scope() {
    g_current = previous;
}

const Detail *Current() {
    return g_current;
}

} // namespace dc::render::surface_detail
