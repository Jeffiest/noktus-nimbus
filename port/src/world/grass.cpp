// nlohmann/json before the game headers, whose one-letter macros it cannot stand.
#include "world/grass.hpp"
#include "render/path_map.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <format>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "character.hpp"
#include "dun/gameloop.hpp"
#include "editloop.hpp"
#include "editmapscript.hpp"
#include "main.hpp"
#include "platform/native_config.hpp"
#include "world/georama_view.hpp"
#include "world/ids.hpp"

namespace dc::world::grass {

using Json = nlohmann::json;
namespace native_config = platform::native_config;

namespace {

constexpr const char         *kPath = "visuals/grass.json";
constexpr native_config::Kind kKind{.name = "grass"};

std::array<float, kTowns> Defaults() {
    std::array<float, kTowns> heights{};
    heights.fill(kDefaultHeight);
    return heights;
}

std::array<float, kTowns> g_heights = Defaults();
std::array<float, kDungeons>    g_dungeons{};
std::map<std::string, float, std::less<>> g_scenes;

// A height as a document gives it, where (a town's, a dungeon's, a scene's) to name in what's refused.
float Height(const Json &row, std::string_view where) {
    const float height = native_config::Float(native_config::At(row, "height"));
    if (height < 0.0f || height > kMostHeight) {
        throw std::runtime_error(std::format("{} height must be from 0 to {}", where, kMostHeight));
    }
    return height;
}

// A scene is a town's sub-map, named as its folder under gedit is: s and two digits.
bool SceneName(std::string_view name) {
    return name.size() == 3 && name[0] == 's' && name[1] >= '0' && name[1] <= '9' && name[2] >= '0' && name[2] <= '9';
}

} // namespace

void Load() {
    std::array<float, kTowns> heights = Defaults();
    std::array<float, kDungeons> dungeons{};
    std::map<std::string, float, std::less<>> scenes;
    std::vector<std::string>  paths;
    native_config::Read(kPath, kKind, [&](const Json &document) {
        std::array<float, kTowns> read = Defaults();
        std::array<float, kDungeons> read_dungeons{};
        std::map<std::string, float, std::less<>> read_scenes;
        std::vector<std::string>  read_paths;
        if (document.contains("paths")) {
            for (const Json &picture : native_config::Array(document, "paths")) {
                if (!picture.is_string() || picture.get<std::string>().empty()) {
                    throw std::runtime_error("paths must be pictures' names");
                }
                if (std::ranges::contains(read_paths, picture.get<std::string>())) {
                    throw std::runtime_error(std::format("{} is listed twice", picture.get<std::string>()));
                }
                read_paths.push_back(picture.get<std::string>());
            }
        }
        std::array<bool, kTowns>  seen{};
        if (document.contains("towns")) {
            for (const Json &row : native_config::Array(document, "towns")) {
                const int         town = world::Town(native_config::At(row, "town"), "town");
                const std::string where(TownId(town));
                if (std::exchange(seen[static_cast<std::size_t>(town)], true)) {
                    throw std::runtime_error(std::format("{} is listed twice", where));
                }
                read[static_cast<std::size_t>(town)] = Height(row, where);
                native_config::NoteUnknown(row, {"town", "height"}, "towns.");
            }
        }
        if (document.contains("dungeons")) {
            std::array<bool, kDungeons> seen_dungeon{};
            for (const Json &row : native_config::Array(document, "dungeons")) {
                const int         dungeon = world::Dungeon(native_config::At(row, "dungeon"), "dungeon");
                const std::string where(DungeonId(dungeon));
                if (std::exchange(seen_dungeon[static_cast<std::size_t>(dungeon)], true)) {
                    throw std::runtime_error(std::format("{} is listed twice", where));
                }
                read_dungeons[static_cast<std::size_t>(dungeon)] = Height(row, where);
                native_config::NoteUnknown(row, {"dungeon", "height"}, "dungeons.");
            }
        }
        if (document.contains("scenes")) {
            for (const Json &row : native_config::Array(document, "scenes")) {
                const Json &name = native_config::At(row, "scene");
                if (!name.is_string() || !SceneName(name.get<std::string>())) {
                    throw std::runtime_error("a scene is named as its folder: s and two digits (s41)");
                }
                const std::string scene = name.get<std::string>();
                if (read_scenes.contains(scene)) {
                    throw std::runtime_error(std::format("{} is listed twice", scene));
                }
                read_scenes[scene] = Height(row, scene);
                native_config::NoteUnknown(row, {"scene", "height"}, "scenes.");
            }
        }
        native_config::NoteUnknown(document, {"schema_version", "kind", "towns", "dungeons", "scenes", "paths"});
        heights = read;
        dungeons = read_dungeons;
        scenes = std::move(read_scenes);
        paths = std::move(read_paths);
    });
    g_heights = heights;
    g_dungeons = dungeons;
    g_scenes = std::move(scenes);
    render::SetPathPictures(std::move(paths));
}

float TownHeight(int town) {
    return town >= 0 && town < kTowns ? g_heights[static_cast<std::size_t>(town)] : 0.0f;
}

std::optional<float> CeilingHere() {
    if (game::mode != game::GAME_MODE_DUNGEON) {
        return std::nullopt;
    }
    float place[4] = {};
    game::CharaMain.GetPosition(place);
    return place[1] + kCeilingAbovePlayer;
}

float DungeonHeight(int dungeon) {
    return dungeon >= 0 && dungeon < kDungeons ? g_dungeons[static_cast<std::size_t>(dungeon)] : 0.0f;
}

float SceneHeight(std::string_view scene) {
    const auto found = g_scenes.find(scene);
    return found != g_scenes.end() ? found->second : 0.0f;
}

float HeightHere() {
    if (game::mode == game::GAME_MODE_DUNGEON) {
        return DungeonHeight(game::selectMapNo);
    }
    if (game::mode != game::GAME_MODE_EDIT) {
        return 0.0f;
    }
    // None in Georama for now (the owner, 2026-12-07: it doesn't look right from its view), nor its menus.
    if (InGeorama()) {
        return 0.0f;
    }
    // A town's sub-map (the editloop numbers them from 11, its folder sNN: EditMapName).
    if (game::NowEditMap > 10) {
        return SceneHeight(game::EditMapName);
    }
    return TownHeight(game::NowEditMap);
}

} // namespace dc::world::grass
