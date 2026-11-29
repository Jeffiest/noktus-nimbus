#include "ui/journal_bestiary.hpp"

#include <array>
#include <bit>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "data/data_read.hpp"
#include "dun/gameloop.hpp"
#include "dataread.hpp"
#include "dcdata.hpp"
#include "enemies/floors.hpp"
#include "enemies/species.hpp"
#include "journal/bestiary.hpp"
#include "localize/localize.hpp"
#include "main.hpp"
#include "mainselect.hpp"
#include "monstorunit.hpp"
#include "text/gametext.hpp"
#include "ui/framework.hpp"
#include "ui/journal_text.hpp"

namespace dc::ui::journal_bestiary {

using namespace dc::game;
using namespace dc::localize;

namespace {

// A monster's name is message 3000 + name_no of the dungeon's messages (MonsterNameMake).
constexpr int kNameMessage = 3000;
// The system messages naming each dungeon (selectMapNo's order), the weapon stat that hurts each family
// (Dinoslayer on), and each element (Fire on).
constexpr std::array kDungeonNames = {11, 13, 16, 23, 21, 22, 25};
constexpr int        kFamilyNames = 211;
constexpr int        kElementNames = 181;
constexpr int        kElements = 5;
constexpr int        kParty = 6;

constexpr const char *kControls = "{up} / {down} Select   {left} / {right} Page   {circle} Back";

// Named entries that are no monster of their own: a boss's projectile, the Dark Genie's hands, the kegs of the
// Moon Sea's boss floor.
constexpr std::array<std::string_view, 4> kNotMonsters = {"vanilla:ice_arrow", "vanilla:dark_genie_right_hand",
                                                           "vanilla:dark_genie_left_hand", "vanilla:wine_keg"};

// A species as the bestiary lists it: the table's entries sharing a name, such as a monster and its
// Demon Shaft copy, or each dungeon's Mimic.
struct Species {
    std::string      name;
    std::vector<int> entries;
};

ui::Catalogue        s_catalogue;
std::vector<Species> s_species;

std::string SystemText(int message) {
    return text::GameTextMessage(SystemMes, message);
}

// The dungeon's messages in the current language, as the dungeon loads them, or nothing.
std::vector<s16> DungeonMessages() {
    std::string          path = std::format("dun/message/ww_mes/dunmsd00_{}.mes", LanguageCode);
    const std::uintmax_t size = data::DataFileSize(path);
    if (size == 0) {
        return {};
    }
    // The loader fills whole sectors, and lays the language's text over the file within them.
    std::vector<s16> file((dcdata::SectorsFor(size) * dcdata::kSector) / sizeof(s16));
    if (LoadFile2(path.data(), file.data(), nullptr, 0) == 0) {
        return {};
    }
    return file;
}

std::vector<Species> ReadSpecies() {
    const std::vector<s16> names = DungeonMessages();
    std::vector<Species>   species;
    for (int entry = 0; std::cmp_less(entry, std::size(MonstorTable)); entry++) {
        const int number = MonstorTable[entry].name_no;
        // Effects and parts of a boss that show no name are no monster of the bestiary's, nor those that do but aren't one.
        const std::string name = number > 0 && !names.empty() ? text::GameTextMessage(names.data(), kNameMessage + number) : std::string();
        if (name.empty() || std::ranges::find(kNotMonsters, enemies::SpeciesId(entry)) != kNotMonsters.end()) {
            continue;
        }
        auto found = std::ranges::find(species, name, &Species::name);
        if (found == species.end()) {
            species.push_back({.name = name});
            found = species.end() - 1;
        }
        found->entries.push_back(entry);
    }
    return species;
}

struct Met {
    bool seen = false;
    int  defeated = 0;
};

Met MetOf(const Species &species) {
    Met met;
    for (int entry : species.entries) {
        const journal::bestiary::Record record = journal::bestiary::Of(entry);
        met.seen = met.seen || record.seen;
        met.defeated += record.defeated;
    }
    return met;
}

const Species *SpeciesAt(int index) {
    return index >= 0 && std::cmp_less(index, s_species.size()) ? &s_species[static_cast<std::size_t>(index)] : nullptr;
}

ui::CatalogueEntry Entry(int index) {
    const Species *species = SpeciesAt(index);
    const Met      met = species != nullptr ? MetOf(*species) : Met{};
    if (!met.seen) {
        return {.label = LocalizeText("bestiary.unknown", "???"), .color = ColorGrey};
    }
    return {.label = species->name, .color = met.defeated > 0 ? ColorGreen : ColorWhite};
}

// Each dungeon's floors as its floor select names them, a pattern around the floor's number (the painted words of
// dunenter's "kaisou", each language's own): B1, Territory 1, No. 4 Craters, 300 Years ago.
constexpr std::array<const char *, 7> kFloorNames = {"B%1", "Territory %1", "Layer %1", "Level %1", "No. %1 Craters", "%1 Years ago", "Floor %1"};

// The number the floor select shows for a floor counted from one: the Gallery of Time's is how many years ago
// (BtGetFloorLevel), 0 for its last list, the final battle's, which the select doesn't show.
int FloorNumber(std::size_t dungeon, int floor) {
    return dungeon == 5 ? BtGetFloorLevel(floor - 1) : floor;
}

// Floors counted from one as runs, each named as the floor select names it: B1-4, B6, 300-356 Years ago.
std::string Runs(std::size_t dungeon, const std::vector<int> &floors) {
    const std::string pattern = LocalizeText(std::format("bestiary.floor.{}", dungeon), kFloorNames[dungeon]);
    std::string       out;
    for (std::size_t at = 0; at < floors.size();) {
        std::size_t end = at;
        while (end + 1 < floors.size() && floors[end + 1] == floors[end] + 1 && FloorNumber(dungeon, floors[end + 1]) != 0) {
            end++;
        }
        const int   first = FloorNumber(dungeon, floors[at]);
        const int   last = FloorNumber(dungeon, floors[end]);
        std::string named = first == 0 ? LocalizeText("bestiary.floor.final", "the final battle")
                                       : LocalizeFormat(pattern, {end == at ? std::to_string(first) : std::format("{}-{}", first, last)});
        out += (out.empty() ? "" : ", ") + named;
        at = end + 1;
    }
    return out;
}

// The floors whose lists lay the entry out (enemies/floors.hpp), a line for each dungeon.
std::string FloorsText(int entry) {
    std::string text;
    for (std::size_t dungeon = 0; dungeon < kDungeonNames.size(); dungeon++) {
        std::array<std::vector<int>, 2> sides;
        for (int back = 0; back < 2; back++) {
            for (int floor = 0; floor < enemies::FloorCount(static_cast<int>(dungeon)); floor++) {
                if (std::ranges::contains(enemies::FloorSpecies(static_cast<int>(dungeon), floor, back != 0), entry)) {
                    sides[back].push_back(floor + 1);
                }
            }
        }
        if (sides[0].empty() && sides[1].empty()) {
            continue;
        }
        std::string runs = Runs(dungeon, sides[0]);
        if (!sides[1].empty()) {
            const std::string back = LocalizeFormat(LocalizeText("bestiary.back", "back side %1"), {Runs(dungeon, sides[1])});
            runs += (runs.empty() ? "" : ", ") + back;
        }
        text += std::format("{}{}: {}", text.empty() ? "" : "\n", SystemText(kDungeonNames[dungeon]), runs);
    }
    return text.empty() ? LocalizeText("bestiary.no_floors", "On no floor's list.") : text;
}

std::string Percent(std::string_view label, int value) {
    return LocalizeFormat(LocalizeText("bestiary.percent", "%1  %2%"), {std::string(label), std::to_string(value)});
}

// One table entry's pages: what it is, the elements and party members it takes from, what it carries.
void AddPages(std::vector<ui::CataloguePage> &pages, int entry, std::string_view where) {
    const MONSTOR_MODEL                  &monster = MonstorTable[entry];
    const journal::bestiary::Record       record = journal::bestiary::Of(entry);
    const auto titled = [&](std::string title) { return where.empty() ? title : std::format("{} ({})", title, where); };

    std::string profile = LocalizeFormat(LocalizeText("bestiary.hp", "HP %1   Defence %2"),
                                         {std::to_string(monster.max_hp), std::to_string(monster.defense)});
    profile += '\n' + LocalizeFormat(LocalizeText("bestiary.wear", "ABS %1   Weapon wear %2"),
                                     {std::to_string(monster.exp), std::to_string(monster.hardness)});
    if (monster.drops_items != 0 && monster.money_chance > 0) {
        profile += '\n' + LocalizeFormat(LocalizeText("bestiary.gilda", "Gilda %1 or more, %2% of the time"),
                                         {std::to_string(monster.money), std::to_string(monster.money_chance)});
    }
    if (monster.attachment_kind >= 0 && monster.attachment_kind <= 9) {
        profile += '\n' + LocalizeFormat(LocalizeText("bestiary.family", "Weak to %1"), {SystemText(kFamilyNames + monster.attachment_kind)});
    }
    pages.push_back({.title = titled(LocalizeText("bestiary.page.profile", "Profile")), .text = profile});
    pages.push_back({.title = titled(LocalizeText("bestiary.page.floors", "Floors")), .text = FloorsText(entry)});

    std::string elements;
    for (int element = 0; element < kElements; element++) {
        elements += (element == 0 ? "" : "\n") + Percent(SystemText(kElementNames + element), monster.attachment_weight[element]);
    }
    pages.push_back({.title = titled(LocalizeText("bestiary.page.elements", "Damage from Elements")), .text = elements});

    // Only where the party differ: most monsters take every member's hits alike.
    if (std::ranges::any_of(monster.effect_parameter, [](s16 share) { return share != 100; })) {
        std::string party;
        for (int chara = 0; chara < kParty; chara++) {
            party += (chara == 0 ? "" : "\n") + Percent(journal_text::PartyName(chara), monster.effect_parameter[chara]);
        }
        pages.push_back({.title = titled(LocalizeText("bestiary.page.party", "Damage from the Party")), .text = party});
    }

    if (record.defeated == 0) {
        pages.push_back({.title = titled(LocalizeText("bestiary.page.items", "Items")),
                         .text = LocalizeText("bestiary.items_hidden", "Defeat one to learn what it carries."),
                         .color = ColorGrey});
        return;
    }
    const std::string nothing = LocalizeText("bestiary.nothing", "Nothing");
    const std::string steal = journal_text::ItemName(monster.steal_item);
    const std::string rare = monster.drops_items != 0 ? journal_text::ItemName(monster.rare_item) : std::string();
    pages.push_back({.title = titled(LocalizeText("bestiary.page.items", "Items")),
                     .text = LocalizeFormat(LocalizeText("bestiary.steal", "Steal: %1"), {steal.empty() ? nothing : steal}) + '\n' +
                             LocalizeFormat(LocalizeText("bestiary.rare", "Rare drop: %1"), {rare.empty() ? nothing : rare})});
}

ui::CatalogueDetail Detail(int index) {
    const Species *species = SpeciesAt(index);
    const Met      met = species != nullptr ? MetOf(*species) : Met{};
    if (!met.seen) {
        return {.heading = LocalizeText("bestiary.unknown", "???"),
                .status = LocalizeText("bestiary.not_seen", "Not seen yet."),
                .status_color = ColorGrey};
    }
    ui::CatalogueDetail detail{.heading = species->name};
    if (met.defeated > 0) {
        detail.status = LocalizeFormat(LocalizeText("bestiary.defeated", "Defeated: %1"), {std::to_string(met.defeated)});
        detail.status_color = ColorGreen;
    } else {
        detail.status = LocalizeText("bestiary.seen", "Seen, not yet defeated.");
        detail.status_color = ColorYellow;
    }
    // Each of the species' entries met, told apart by where it was seen when it has more than one.
    std::vector<int> met_entries;
    std::ranges::copy_if(species->entries, std::back_inserter(met_entries), [](int entry) { return journal::bestiary::Of(entry).seen; });
    for (int entry : met_entries) {
        const std::uint8_t dungeons = journal::bestiary::Of(entry).dungeons;
        const std::string  where = met_entries.size() > 1 && dungeons != 0 ? SystemText(kDungeonNames[std::countr_zero(dungeons)]) : std::string();
        AddPages(detail.pages, entry, where);
    }
    return detail;
}

ui::TrackerTally Summary() {
    ui::TrackerTally tally{.done = 0, .total = static_cast<int>(s_species.size())};
    for (const Species &species : s_species) {
        tally.done += MetOf(species).seen ? 1 : 0;
    }
    return tally;
}

} // namespace

void Open() {
    s_species = ReadSpecies();
    s_catalogue.Open({.title = LocalizeText("bestiary.title", "JOURNAL: BESTIARY"),
                      .list_heading = LocalizeText("bestiary.list", "MONSTERS"),
                      .summary_label = LocalizeText("bestiary.summary", "Monsters Seen"),
                      .controls = LocalizeText("bestiary.controls", kControls),
                      .count = [] { return static_cast<int>(s_species.size()); },
                      .entry = Entry,
                      .detail = Detail,
                      .summary = Summary});
}

bool HandleKey() {
    if (!s_catalogue.HandleKey()) {
        return false;
    }
    s_species.clear();
    return true;
}

void Draw() {
    s_catalogue.Draw();
}

int PageArrowAt(float x, float y) {
    if (s_catalogue.PageArrowRect(-1).Contains(x, y)) {
        return -1;
    }
    return s_catalogue.PageArrowRect(1).Contains(x, y) ? 1 : 0;
}

void AppendStrings(std::vector<std::pair<std::string, std::string>> &out) {
    const std::pair<std::string, std::string> strings[] = {
        {"bestiary.title",         "JOURNAL: BESTIARY"                    },
        {"bestiary.list",          "MONSTERS"                             },
        {"bestiary.summary",       "Monsters Seen"                        },
        {"bestiary.controls",      kControls                              },
        {"bestiary.unknown",       "???"                                  },
        {"bestiary.not_seen",      "Not seen yet."                        },
        {"bestiary.seen",          "Seen, not yet defeated."              },
        {"bestiary.defeated",      "Defeated: %1"                         },
        {"bestiary.page.profile",  "Profile"                              },
        {"bestiary.page.elements", "Damage from Elements"                 },
        {"bestiary.page.party",    "Damage from the Party"                },
        {"bestiary.page.items",    "Items"                                },
        {"bestiary.hp",            "HP %1   Defence %2"                   },
        {"bestiary.wear",          "ABS %1   Weapon wear %2"              },
        {"bestiary.gilda",         "Gilda %1 or more, %2% of the time"    },
        {"bestiary.family",        "Weak to %1"                           },
        {"bestiary.page.floors",   "Floors"                               },
        {"bestiary.back",          "back side %1"                         },
        {"bestiary.floor.0",       kFloorNames[0]                         },
        {"bestiary.floor.1",       kFloorNames[1]                         },
        {"bestiary.floor.2",       kFloorNames[2]                         },
        {"bestiary.floor.3",       kFloorNames[3]                         },
        {"bestiary.floor.4",       kFloorNames[4]                         },
        {"bestiary.floor.5",       kFloorNames[5]                         },
        {"bestiary.floor.6",       kFloorNames[6]                         },
        {"bestiary.floor.final",   "the final battle"                     },
        {"bestiary.no_floors",     "On no floor's list."},
        {"bestiary.percent",       "%1  %2%"                              },
        {"bestiary.items_hidden",  "Defeat one to learn what it carries."},
        {"bestiary.nothing",       "Nothing"                              },
        {"bestiary.steal",         "Steal: %1"                            },
        {"bestiary.rare",          "Rare drop: %1"                        },
    };
    for (const auto &entry : strings) {
        out.push_back(entry);
    }
}

} // namespace dc::ui::journal_bestiary
