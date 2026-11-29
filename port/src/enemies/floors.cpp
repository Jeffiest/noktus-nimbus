// nlohmann/json before the game headers, whose one-letter macros it cannot stand.
#include "enemies/floors.hpp"

#include <nlohmann/json.hpp>

#include <array>
#include <charconv>
#include <format>
#include <fstream>
#include <map>
#include <optional>
#include <print>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "enemies/species.hpp"
#include "monstorunit.hpp"
#include "platform/native_config.hpp"
#include "platform/paths.hpp"

namespace dc::enemies {

using Json = nlohmann::json;
namespace native_config = platform::native_config;

namespace {

constexpr const char *kPath = "enemies/floors.json";
constexpr const char *kPatchPath = "enemies/floors.patch.json";
constexpr const char *kKind = "enemy_floors";
constexpr const char *kPatchKind = "enemy_floors_patch";
constexpr int         kDungeons = 7;
// How many floors each dungeon's compiled lists have (monstorunit_floor_data.inc): the Gallery of Time's one
// more than its floor select shows.
constexpr std::array<int, kDungeons> kCompiledFloors = {15, 17, 18, 18, 15, 26, 100};

// A dungeon's lists, front and back, each floor's the table entries it lays out.
struct DungeonFloors {
    std::array<std::vector<std::vector<int>>, 2> sides;
};

std::array<DungeonFloors, kDungeons> g_floors;

std::array<DungeonFloors, kDungeons> Compiled() {
    std::array<DungeonFloors, kDungeons> floors;
    for (int dungeon = 0; dungeon < kDungeons; dungeon++) {
        for (int back = 0; back < 2; back++) {
            const game::BT_ENEMY_FLOOR *lists = back == 0 ? game::BtEnemyLayoutList[dungeon] : game::BtUraEnemyLayoutList[dungeon];
            auto                       &out = floors[dungeon].sides[back];
            out.resize(kCompiledFloors[dungeon]);
            for (int floor = 0; floor < kCompiledFloors[dungeon]; floor++) {
                for (const game::BT_ENEMY_LAYOUT &entry : lists[floor].monster) {
                    if (entry.monster_no == -1) {
                        break;
                    }
                    out[floor].push_back(entry.monster_no);
                }
            }
        }
    }
    return floors;
}

Json SideJson(const std::vector<std::vector<int>> &floors) {
    Json out = Json::array();
    for (const std::vector<int> &floor : floors) {
        Json ids = Json::array();
        for (int entry : floor) {
            ids.push_back(SpeciesId(entry));
        }
        out.push_back(std::move(ids));
    }
    return out;
}

Json Document(const std::array<DungeonFloors, kDungeons> &floors) {
    Json dungeons = Json::array();
    for (int dungeon = 0; dungeon < kDungeons; dungeon++) {
        dungeons.push_back({
            {"dungeon",     dungeon                                },
            {"floors",      SideJson(floors[dungeon].sides[0])},
            {"back_floors", SideJson(floors[dungeon].sides[1])}
        });
    }
    return {
        {"schema_version", native_config::kSchemaVersion},
        {"kind",           kKind                        },
        {"dungeons",       std::move(dungeons)          }
    };
}

// Reads documents' species IDs, noting the ones no species has; those are left out.
struct Reader {
    std::set<std::string> missing;
    std::set<std::string> unknown;

    std::vector<int> Floor(const Json &ids, std::string_view where) {
        if (!ids.is_array()) {
            throw std::runtime_error(std::format("{} must be a list of species IDs", where));
        }
        if (ids.size() > kMostFloorSpecies) {
            throw std::runtime_error(std::format("{} holds more than {} species", where, kMostFloorSpecies));
        }
        std::vector<int> entries;
        for (const Json &id : ids) {
            if (!id.is_string()) {
                throw std::runtime_error(std::format("{} names {}, which is not a species ID", where, id.dump()));
            }
            const int entry = SpeciesEntry(id.get_ref<const std::string &>());
            if (entry < 0) {
                missing.insert(id.get<std::string>());
                continue;
            }
            entries.push_back(entry);
        }
        return entries;
    }

    // A side's every floor, which must be the dungeon's whole count.
    std::vector<std::vector<int>> Side(const Json &floors, int dungeon, std::string_view side) {
        const std::string where = std::format("dungeon {} {}", dungeon, side);
        if (!floors.is_array() || std::cmp_not_equal(floors.size(), kCompiledFloors[dungeon])) {
            throw std::runtime_error(std::format("{} must list each of its {} floors", where, kCompiledFloors[dungeon]));
        }
        std::vector<std::vector<int>> out;
        for (std::size_t floor = 0; floor < floors.size(); floor++) {
            out.push_back(Floor(floors[floor], std::format("{} floor {}", where, floor + 1)));
        }
        return out;
    }

    // A patch's floors of a side, by their numbers from one: each named floor's list replaces its own.
    void PatchSide(const Json &floors, int dungeon, std::string_view side, std::vector<std::vector<int>> &out) {
        const std::string where = std::format("dungeon {} {}", dungeon, side);
        if (!floors.is_object()) {
            throw std::runtime_error(std::format("{} must map floor numbers to lists", where));
        }
        for (const auto &[key, ids] : floors.items()) {
            int floor = 0;
            const auto [end, error] = std::from_chars(key.data(), key.data() + key.size(), floor);
            if (error != std::errc() || end != key.data() + key.size() || floor < 1 || floor > kCompiledFloors[dungeon]) {
                throw std::runtime_error(std::format("{} floor {} is not one from 1 to {}", where, key, kCompiledFloors[dungeon]));
            }
            out[static_cast<std::size_t>(floor - 1)] = Floor(ids, std::format("{} floor {}", where, floor));
        }
    }

    void Unknown(const Json &row) {
        for (const auto &[key, value] : row.items()) {
            if (key != "dungeon" && key != "floors" && key != "back_floors") {
                unknown.insert(key);
            }
        }
    }

    // The rows of a document by dungeon, each once.
    static std::map<int, const Json *> Rows(const Json &document) {
        std::map<int, const Json *> rows;
        for (const Json &row : native_config::Array(document, "dungeons")) {
            const int dungeon = native_config::Int(row, "dungeon");
            if (dungeon < 0 || dungeon >= kDungeons) {
                throw std::runtime_error(std::format("dungeon {} is not one from 0 to {}", dungeon, kDungeons - 1));
            }
            if (!rows.emplace(dungeon, &row).second) {
                throw std::runtime_error(std::format("dungeon {} is listed twice", dungeon));
            }
        }
        return rows;
    }
};

void Report(const char *path, const Reader &reader) {
    for (const std::string &id : reader.missing) {
        native_config::Report(std::format("gameplay/{}", path), std::format("no species is {}; left out", id));
    }
    if (!reader.unknown.empty()) {
        std::string names;
        for (const std::string &name : reader.unknown) {
            names += names.empty() ? name : ", " + name;
        }
        native_config::Report(std::format("gameplay/{}", path), "fields this version does not read: " + names);
    }
}

} // namespace

void LoadFloors() {
    std::optional<std::array<DungeonFloors, kDungeons>> floors;
    Reader                                              reader;
    native_config::Read(kPath, kKind, [&](const Json &document) {
        Reader                               attempt;
        std::array<DungeonFloors, kDungeons> parsed;
        const auto                           rows = Reader::Rows(document);
        for (int dungeon = 0; dungeon < kDungeons; dungeon++) {
            const auto found = rows.find(dungeon);
            if (found == rows.end()) {
                throw std::runtime_error(std::format("dungeon {} is missing", dungeon));
            }
            const Json &row = *found->second;
            parsed[dungeon].sides[0] = attempt.Side(native_config::At(row, "floors"), dungeon, "floors");
            parsed[dungeon].sides[1] = attempt.Side(native_config::At(row, "back_floors"), dungeon, "back_floors");
            attempt.Unknown(row);
        }
        floors = std::move(parsed);
        reader = std::move(attempt);
    });
    g_floors = floors ? std::move(*floors) : Compiled();
    Report(kPath, reader);

    // Every pack's patch over that, the lowest priority's first; one is applied whole or not at all.
    native_config::ReadEach(kPatchPath, kPatchKind, [&](const Json &document) {
        Reader     attempt;
        auto       patched = g_floors;
        const auto rows = Reader::Rows(document);
        for (const auto &[dungeon, row] : rows) {
            if (const auto found = row->find("floors"); found != row->end()) {
                attempt.PatchSide(*found, dungeon, "floors", patched[dungeon].sides[0]);
            }
            if (const auto found = row->find("back_floors"); found != row->end()) {
                attempt.PatchSide(*found, dungeon, "back_floors", patched[dungeon].sides[1]);
            }
            attempt.Unknown(*row);
        }
        g_floors = std::move(patched);
        Report(kPatchPath, attempt);
    });
}

int FloorCount(int dungeon) {
    return dungeon >= 0 && dungeon < kDungeons ? static_cast<int>(g_floors[dungeon].sides[0].size()) : 0;
}

std::span<const int> FloorSpecies(int dungeon, int floor, bool back) {
    if (dungeon < 0 || dungeon >= kDungeons) {
        return {};
    }
    const std::vector<std::vector<int>> &side = g_floors[dungeon].sides[back ? 1 : 0];
    return floor >= 0 && std::cmp_less(floor, side.size()) ? std::span<const int>(side[static_cast<std::size_t>(floor)]) : std::span<const int>();
}

bool ExportFloors(const std::filesystem::path &directory) {
    const std::filesystem::path file = directory / "gameplay" / kPath;
    std::error_code             error;
    std::filesystem::create_directories(file.parent_path(), error);
    std::ofstream stream(file, std::ios::binary | std::ios::trunc);
    stream << Document(Compiled()).dump(2) << '\n';
    if (error || !stream) {
        std::println(stderr, "cannot write {}", PathsDisplay(file));
        return false;
    }
    return true;
}

} // namespace dc::enemies
