// nlohmann/json before the game headers, whose one-letter macros it cannot stand.
#include <nlohmann/json.hpp>

#include "item/buildup.hpp"

#include <algorithm>
#include <exception>
#include <array>
#include <cstddef>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "battlemenu.hpp"
#include "item/framework.hpp"
#include "item/host.hpp"
#include "itemdata.hpp"
#include "platform/native_config.hpp"

namespace dc::item {

using namespace dc::game;

namespace {

using Json = nlohmann::json;
namespace native_config = dc::platform::native_config;

constexpr std::string_view kPatchPath = "items/buildup.patch.json";
constexpr std::string_view kPatchKind = "weapon_buildup_patch";
constexpr std::string_view kWeaponsSource = "gameplay/items/weapons.json";

constexpr const auto &kElements = kWeaponElements;
constexpr const auto &kFamilies = kMonsterFamilies;

// Retail's Mardan Eins and Twei build up by the Mardan Garayan caught alone (EnableBuildUpModelSpecial).
constexpr int kMardanEinsFish = 5;
constexpr int kMardanTweiFish = 15;

// A link as the packs left it, in the order it was first stated; a removed one keeps its place should a later pack
// state it again.
struct Entry {
    int          from = -1;
    int          into = -1;
    BuildUpNeeds needs;
    std::string  source;
    bool         removed = false;
};

// A link as a patch states it: the needs it names, and whether it says what the unstated ones are.
struct Stated {
    int                 from = -1;
    int                 into = -1;
    BuildUpNeeds        needs;
    std::optional<bool> from_target;
    bool                remove = false;
};

std::map<int, std::vector<BuildUpLink>> chart;
const std::vector<BuildUpLink>          kNoLinks;

std::string Name(int number) {
    const Def *def = Find(number);
    return def != nullptr ? def->id : std::format("weapon {}", number);
}

// The links the weapon table's masks give, in retail's order (EnableBuildUpModel): each weapon's targets by their place
// in its owner's run.
void AddVanilla(std::vector<Entry> &entries) {
    for (std::size_t index = 0; index < std::size(WeaponList); index++) {
        const int          from = ITEM_WEAPON_START + static_cast<int>(index);
        const WEAPON_DATA &weapon = WeaponList[index];
        if (from == ITEM_WEAPON_MARDAN_EINS || from == ITEM_WEAPON_MARDAN_TWEI) {
            BuildUpNeeds needs;
            needs.mardan_caught = from == ITEM_WEAPON_MARDAN_EINS ? kMardanEinsFish : kMardanTweiFish;
            needs.from_target = false;
            entries.push_back({.from = from, .into = from + 1, .needs = needs, .source = std::string(kWeaponsSource)});
            continue;
        }
        if (weapon.owner < 0 || weapon.owner >= 6) {
            continue;
        }
        const int first = GetDefaultWeaponNo(weapon.owner);
        // Positions up to 20 are bits of buildup_mask0, those above bits of buildup_mask1 counted from 20.
        for (int position = 2; position <= MenuCharaWeaponMax[weapon.owner]; position++) {
            const bool low = position > 20 || (weapon.buildup_mask0 & (1U << position)) != 0;
            const bool high = position <= 20 || (weapon.buildup_mask1 & (1U << (position - 20))) != 0;
            if (low && high) {
                entries.push_back({.from = from, .into = first + position, .source = std::string(kWeaponsSource)});
            }
        }
    }
}

int Ranged(const Json &object, const char *key, int lowest, int highest) {
    const int value = native_config::Int(object, key);
    if (value < lowest || value > highest) {
        throw std::runtime_error(std::format("{} is {}, outside {} to {}", key, value, lowest, highest));
    }
    return value;
}

// A needs object's values; the names it doesn't know go into unknown.
void ParseNeeds(const Json &needs, Stated &stated, std::set<std::string> &unknown) {
    if (!needs.is_object()) {
        throw std::runtime_error("needs is not an object");
    }
    for (const auto &[key, value] : needs.items()) {
        if (key == "attack" || key == "magic") {
            // The held weapon's attack and magic are compared as retail's 16-bit numbers.
            (key == "attack" ? stated.needs.attack : stated.needs.magic) = Ranged(needs, key.c_str(), -32767, 32767);
        } else if (key == "mardan_caught") {
            stated.needs.mardan_caught = Ranged(needs, key.c_str(), 0, 10000);
        } else if (key == "unstated") {
            if (!value.is_string() || (value != "target" && value != "none")) {
                throw std::runtime_error(R"(unstated is not "target" or "none")");
            }
            stated.from_target = value == "target";
        } else if (const auto element = std::ranges::find(kElements, key); element != kElements.end()) {
            // Elements and families are compared as retail's 8-bit numbers.
            stated.needs.elements[static_cast<std::size_t>(element - kElements.begin())] = Ranged(needs, key.c_str(), -127, 127);
        } else if (const auto family = std::ranges::find(kFamilies, key); family != kFamilies.end()) {
            stated.needs.families[static_cast<std::size_t>(family - kFamilies.begin())] = Ranged(needs, key.c_str(), -127, 127);
        } else {
            unknown.insert(std::format("needs.{}", key));
        }
    }
}

// Why a link can't stand, or nothing.
std::optional<std::string> Unfit(int from, int into) {
    const int owner = WeaponOwner(from);
    if (owner < 0 || WeaponOwner(into) < 0) {
        return "not a weapon of a character's";
    }
    if (owner != WeaponOwner(into)) {
        return std::format("{} is another character's weapon", Name(into));
    }
    if (from == into) {
        return "a weapon can't build up into itself";
    }
    if (WeaponModelIndex(from) < 1) {
        return std::format("{} is a broken weapon", Name(from));
    }
    // Retail's broken and starting weapons are where a character's weapons begin; a custom weapon is neither, whatever its base.
    if (into < kCustomFirst && WeaponModelIndex(into) < 2) {
        return std::format("{} is a broken or starting weapon", Name(into));
    }
    return std::nullopt;
}

// A weapon's number by its ID, or nothing (reported) when no loaded weapon has it.
std::optional<int> WeaponNamed(const Json &link, const char *key, std::string_view source) {
    const Json &value = native_config::At(link, key);
    if (!value.is_string()) {
        throw std::runtime_error(std::format("{} is not an ID", key));
    }
    const std::string &id = value.get_ref<const std::string &>();
    const Def         *def = Find(id);
    if (def == nullptr || !def->Has<Weapon>()) {
        native_config::Report(source, std::format("no loaded weapon is {}; its link is left out", id));
        return std::nullopt;
    }
    return def->number;
}

// A patch's links, checked whole before any is applied: a document that can't be read is refused, a link naming a
// weapon no loaded pack has, or one that can't stand, is left out.
std::vector<Stated> ParsePatch(const Json &document, std::string_view source) {
    std::vector<Stated>             links;
    std::set<std::string>           unknown;
    std::set<std::pair<int, int>>   seen;
    for (const auto &[key, value] : document.items()) {
        if (key != "schema_version" && key != "kind" && key != "links") {
            unknown.insert(key);
        }
    }
    for (const Json &link : native_config::Array(document, "links")) {
        if (!link.is_object()) {
            throw std::runtime_error("a link is not an object");
        }
        Stated stated;
        for (const auto &[key, value] : link.items()) {
            if (key == "needs") {
                ParseNeeds(value, stated, unknown);
            } else if (key == "remove") {
                if (!value.is_boolean()) {
                    throw std::runtime_error("remove is not true or false");
                }
                stated.remove = value.get<bool>();
            } else if (key != "from" && key != "into") {
                unknown.insert(key);
            }
        }
        if (stated.remove && link.contains("needs")) {
            throw std::runtime_error("a link to remove states needs");
        }
        const std::optional<int> from = WeaponNamed(link, "from", source);
        const std::optional<int> into = WeaponNamed(link, "into", source);
        if (!from || !into) {
            continue;
        }
        if (!seen.emplace(*from, *into).second) {
            throw std::runtime_error(std::format("{} into {} is listed twice", Name(*from), Name(*into)));
        }
        if (const std::optional<std::string> reason = Unfit(*from, *into)) {
            native_config::Report(source, std::format("{} into {} left out: {}", Name(*from), Name(*into), *reason));
            continue;
        }
        stated.from = *from;
        stated.into = *into;
        links.push_back(stated);
    }
    if (!unknown.empty()) {
        std::string names;
        for (const std::string &name : unknown) {
            names += names.empty() ? name : ", " + name;
        }
        native_config::Report(source, "fields this version does not read: " + names);
    }
    return links;
}

template <class T>
void Over(std::optional<T> &value, const std::optional<T> &stated) {
    if (stated) {
        value = stated;
    }
}

void Apply(std::vector<Entry> &entries, const Stated &stated, std::string_view source) {
    const auto found = std::ranges::find_if(entries, [&](const Entry &entry) { return entry.from == stated.from && entry.into == stated.into; });
    const std::string link = std::format("{} into {}", Name(stated.from), Name(stated.into));
    if (found == entries.end()) {
        if (stated.remove) {
            native_config::Report(source, std::format("{}: no such link to remove", link));
            return;
        }
        Entry entry{.from = stated.from, .into = stated.into, .needs = stated.needs, .source = std::string(source)};
        entry.needs.from_target = stated.from_target.value_or(true);
        entries.push_back(std::move(entry));
        return;
    }
    const Entry before = *found;
    if (stated.remove) {
        found->removed = true;
    } else {
        if (found->removed) {
            // Stated again after a removal: what this pack says, not what was removed.
            found->removed = false;
            found->needs = BuildUpNeeds{};
        }
        Over(found->needs.attack, stated.needs.attack);
        Over(found->needs.magic, stated.needs.magic);
        for (std::size_t i = 0; i < kElements.size(); i++) {
            Over(found->needs.elements[i], stated.needs.elements[i]);
        }
        for (std::size_t i = 0; i < kFamilies.size(); i++) {
            Over(found->needs.families[i], stated.needs.families[i]);
        }
        Over(found->needs.mardan_caught, stated.needs.mardan_caught);
        if (stated.from_target) {
            found->needs.from_target = *stated.from_target;
        }
    }
    if (found->removed == before.removed && found->needs == before.needs) {
        // Stated as it already stands: nothing to tell, and the link stays the earlier pack's.
        return;
    }
    if (before.source != source) {
        // Once each time a pack changes another's link, so a player or modder sees whose stands.
        native_config::Report(source, std::format("{}: {} what {} set", link, stated.remove ? "removes" : "changes", before.source));
    }
    found->source = std::string(source);
}

// The weapons from start to goal through the links taken so far, or none when goal can't be reached.
std::vector<int> Chain(const std::map<int, std::vector<int>> &taken, int start, int goal) {
    std::map<int, int> came_from{{start, start}};
    std::vector<int>   frontier{start};
    while (!frontier.empty()) {
        std::vector<int> next;
        for (const int weapon : frontier) {
            if (weapon == goal) {
                std::vector<int> chain{goal};
                while (chain.back() != start) {
                    chain.push_back(came_from.at(chain.back()));
                }
                std::ranges::reverse(chain);
                return chain;
            }
            if (const auto links = taken.find(weapon); links != taken.end()) {
                for (const int into : links->second) {
                    if (came_from.emplace(into, weapon).second) {
                        next.push_back(into);
                    }
                }
            }
        }
        frontier = std::move(next);
    }
    return {};
}

} // namespace

void LoadBuildUp() {
    chart.clear();
    std::vector<Entry> entries;
    AddVanilla(entries);
    // Custom weapons' own links, in ID order, before the patches, which may change or remove them.
    for (const CustomWeaponLinks &weapon : CustomWeaponBuilds()) {
        const Json builds = Json::parse(weapon.builds);
        Json       links = Json::array();
        bool       readable = true;
        for (const auto &[key, from_this] : {std::pair{"builds_into", true}, std::pair{"builds_from", false}}) {
            if (!readable || !builds.contains(key)) {
                continue;
            }
            for (const Json &link : builds[key]) {
                if (!link.is_object()) {
                    native_config::Report(weapon.file, std::format("a link of {} is not an object; the weapon's links are left out", key));
                    readable = false;
                    break;
                }
                Json stated = link;
                const Json other = stated.contains("weapon") ? stated["weapon"] : Json();
                stated.erase("weapon");
                stated["from"] = from_this ? Json(weapon.id) : other;
                stated["into"] = from_this ? other : Json(weapon.id);
                links.push_back(std::move(stated));
            }
        }
        if (!readable) {
            continue;
        }
        try {
            for (const Stated &stated : ParsePatch(Json{{"links", links}}, weapon.file)) {
                Apply(entries, stated, weapon.file);
            }
        } catch (const std::exception &exception) {
            native_config::Report(weapon.file, std::format("its build-up links are left out: {}", exception.what()));
        }
    }
    native_config::ReadEach(kPatchPath, kPatchKind, [&entries](const Json &document, std::string_view source) {
        for (const Stated &stated : ParsePatch(document, source)) {
            Apply(entries, stated, source);
        }
    });
    // In the order the links were first stated, so the earlier pack's always stand: vanilla's chart has no loop.
    std::map<int, std::vector<int>> taken;
    for (const Entry &entry : entries) {
        if (entry.removed) {
            continue;
        }
        if (const std::vector<int> chain = Chain(taken, entry.into, entry.from); !chain.empty()) {
            std::string names = Name(entry.from);
            for (const int weapon : chain) {
                names += " into " + Name(weapon);
            }
            native_config::Report(entry.source, std::format("{} into {} left out: it would close a loop ({})", Name(entry.from),
                                                            Name(entry.into), names));
            continue;
        }
        taken[entry.from].push_back(entry.into);
        chart[entry.from].push_back({.into = entry.into, .needs = entry.needs});
    }
}

const std::vector<BuildUpLink> &BuildUpLinks(int from) {
    const auto found = chart.find(from);
    return found != chart.end() ? found->second : kNoLinks;
}

} // namespace dc::item
