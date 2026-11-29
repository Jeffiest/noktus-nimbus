#include "ui/journal_fishing.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <string>
#include <utility>
#include <vector>

#include "fishing/framework.hpp"
#include "fishing/host.hpp"
#include "item/framework.hpp"
#include "localize/localize.hpp"
#include "main.hpp"
#include "savedata.hpp"
#include "text/gametext.hpp"
#include "ui/framework.hpp"
#include "ui/journal_text.hpp"

namespace dc::ui::journal_fishing {

using namespace dc::localize;

namespace {

// The spots the town scripts open (fishing::Place::spot), each named for the water it is.
constexpr int kSpots = 5;
constexpr std::array<const char *, kSpots> kSpotNames = {"Norune (river)", "Matataki (river)", "Matataki (falls)", "Queens (sea)",
                                                         "Muska Lacka (oasis)"};
// The times of day in the day's order, with TimeOfDay's numbers.
constexpr std::array kTimes = {fishing::TimeOfDay::Morning, fishing::TimeOfDay::Day, fishing::TimeOfDay::Evening, fishing::TimeOfDay::Night};
constexpr std::array<const char *, 4> kTimeNames = {"Day", "Evening", "Night", "Morning"};

constexpr const char *kControls = "{up} / {down} Select   {left} / {right} Page   {circle} Back";

ui::Catalogue                         s_catalogue;
std::vector<const fishing::Species *> s_species;

std::string SpotName(int spot) {
    return LocalizeText(std::format("journal_fish.spot.{}", spot), kSpotNames[static_cast<std::size_t>(spot)]);
}

std::string TimeName(fishing::TimeOfDay time) {
    const auto index = static_cast<std::size_t>(time);
    return LocalizeText(std::format("journal_fish.time.{}", index), kTimeNames[index]);
}

std::string SpeciesName(const fishing::Species &species) {
    if (species.IsCustom()) {
        return fishing::SpeciesName(species, LocalizeLanguageFile());
    }
    return text::GameTextMessage(game::SystemMes, species.name_msg);
}

// What the player has caught of a species: its record, else for retail's kinds what the leaderboard kept of
// catches made before the records took them (caught is then how many it kept).
struct Caught {
    int                             count = 0;
    int                             largest = 0;
    const fishing::SpeciesRecord   *record = nullptr;
};

Caught CaughtOf(const fishing::Species &species) {
    Caught caught{.record = fishing::RecordOf(species.id)};
    if (caught.record != nullptr) {
        caught.count = caught.record->caught;
        caught.largest = caught.record->largest;
    }
    if (species.IsCustom() || game::SaveData == nullptr) {
        return caught;
    }
    int kept = 0;
    for (int rank = 0; rank < 64; rank++) {
        if (const game::SV_FISH_DATA *fish = game::SaveData->GetFishingRank(rank); fish != nullptr && fish->fish_id == species.kind) {
            kept++;
            caught.largest = std::max(caught.largest, static_cast<int>(fish->rank));
        }
    }
    caught.count = std::max(caught.count, kept);
    return caught;
}

const fishing::Species *SpeciesAt(int index) {
    return index >= 0 && std::cmp_less(index, s_species.size()) ? s_species[static_cast<std::size_t>(index)] : nullptr;
}

ui::CatalogueEntry Entry(int index) {
    const fishing::Species *species = SpeciesAt(index);
    if (species == nullptr || CaughtOf(*species).count == 0) {
        return {.label = LocalizeText("journal_fish.unknown", "???"), .color = ColorGrey};
    }
    return {.label = SpeciesName(*species), .color = ColorWhite};
}

// The records' number as the game shows it, its catch message's "({value1}cm)" and the records board's: the tenths of a size
// unit read as centimetres.
std::string Size(int size) {
    return LocalizeFormat(LocalizeText("journal_fish.size", "%1 cm"), {std::to_string(size)});
}

std::string Percent(double share) {
    const double percent = share * 100.0;
    return percent >= 10.0 || percent == std::floor(percent) ? std::format("{:.0f}%", percent) : std::format("{:.1f}%", percent);
}

std::string RecordsText(const Caught &caught) {
    std::string text = LocalizeFormat(LocalizeText("journal_fish.largest", "Largest: %1"), {Size(caught.largest)});
    const fishing::SpeciesRecord *record = caught.record;
    if (record == nullptr) {
        return text;
    }
    if (record->smallest > 0) {
        text += '\n' + LocalizeFormat(LocalizeText("journal_fish.smallest", "Smallest: %1"), {Size(record->smallest)});
    }
    text += '\n' + LocalizeFormat(LocalizeText("journal_fish.best", "Best catch: %1 FP"), {std::to_string(record->best_points)});
    text += '\n' + LocalizeFormat(LocalizeText("journal_fish.total", "All catches: %1 FP"), {std::to_string(record->total_points)});
    std::string times;
    for (fishing::TimeOfDay time : kTimes) {
        if ((record->times & (1U << static_cast<int>(time))) != 0) {
            times += (times.empty() ? "" : ", ") + TimeName(time);
        }
    }
    if (!times.empty()) {
        text += '\n' + LocalizeFormat(LocalizeText("journal_fish.caught_at", "Times of day caught: %1"), {times});
    }
    return text;
}

// Each spot whose fish can be the species, with how many of the fish there are, by time of day where that
// changes; from the spot's spawn stage, so a pack's places say their own.
std::string WhereText(const fishing::Species &species) {
    std::string text;
    for (int spot = 0; spot < kSpots; spot++) {
        const fishing::Place *place = fishing::PlaceAtSpot(spot);
        if (place == nullptr || place->spawn == nullptr) {
            continue;
        }
        std::array<double, kTimes.size()> shares{};
        for (std::size_t time = 0; time < kTimes.size(); time++) {
            for (const fishing::SpawnShare &share : place->spawn->Shares(kTimes[time])) {
                shares[time] += share.species == &species ? share.share : 0.0;
            }
        }
        if (std::ranges::all_of(shares, [](double share) { return share <= 0.0; })) {
            continue;
        }
        std::string odds;
        if (std::ranges::all_of(shares, [&](double share) { return Percent(share) == Percent(shares[0]); })) {
            odds = LocalizeFormat(LocalizeText("journal_fish.share", "%1 of the fish"), {Percent(shares[0])});
        } else {
            for (std::size_t time = 0; time < kTimes.size(); time++) {
                odds += std::format("{}{} {}", time == 0 ? "" : ", ", TimeName(kTimes[time]), Percent(shares[time]));
            }
        }
        text += std::format("{}{}: {}", text.empty() ? "" : "\n", SpotName(spot), odds);
    }
    return text.empty() ? LocalizeText("journal_fish.nowhere", "No water holds it now.") : text;
}

// The baits it likes, the best first.
std::string BaitText(const fishing::Species &species) {
    std::vector<std::pair<float, std::string>> liked;
    for (const auto &[id, liking] : species.food_affinity) {
        const item::Def *bait = item::Find(id);
        if (liking > 0.0f && bait != nullptr) {
            liked.emplace_back(liking, journal_text::ItemName(bait->number));
        }
    }
    if (liked.empty()) {
        return LocalizeText("journal_fish.no_bait", "It takes no bait.");
    }
    std::ranges::stable_sort(liked, std::greater<>(), &std::pair<float, std::string>::first);
    // On wrapping lines, so that a fish that likes all thirteen still fits the page.
    std::string text;
    for (const auto &[liking, name] : liked) {
        text += (text.empty() ? "" : ", ") + name;
    }
    return text;
}

ui::CatalogueDetail Detail(int index) {
    const fishing::Species *species = SpeciesAt(index);
    const Caught            caught = species != nullptr ? CaughtOf(*species) : Caught{};
    if (caught.count == 0) {
        return {.heading = LocalizeText("journal_fish.unknown", "???"),
                .status = LocalizeText("journal_fish.not_caught", "Not caught yet."),
                .status_color = ColorGrey};
    }
    return {.heading = SpeciesName(*species),
            .status = LocalizeFormat(LocalizeText("journal_fish.caught", "Caught: %1"), {std::to_string(caught.count)}),
            .status_color = ColorGreen,
            .pages = {{.title = LocalizeText("journal_fish.page.records", "Records"), .text = RecordsText(caught)},
                      {.title = LocalizeText("journal_fish.page.where", "Where It Bites"), .text = WhereText(*species)},
                      {.title = LocalizeText("journal_fish.page.bait", "Bait It Likes, Best First"), .text = BaitText(*species)}}};
}

ui::TrackerTally Summary() {
    ui::TrackerTally tally{.done = 0, .total = static_cast<int>(s_species.size())};
    for (const fishing::Species *species : s_species) {
        tally.done += CaughtOf(*species).count > 0 ? 1 : 0;
    }
    return tally;
}

} // namespace

void Open() {
    s_species = fishing::AllSpecies();
    s_catalogue.Open({.title = LocalizeText("journal_fish.title", "JOURNAL: FISH"),
                      .list_heading = LocalizeText("journal_fish.list", "FISH"),
                      .summary_label = LocalizeText("journal_fish.summary", "Species Caught"),
                      .controls = LocalizeText("journal_fish.controls", kControls),
                      .count = [] { return static_cast<int>(s_species.size()); },
                      .entry = Entry,
                      .detail = Detail,
                      .summary = Summary});
}

bool HandleKey() {
    return s_catalogue.HandleKey();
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
    std::vector<std::pair<std::string, std::string>> strings = {
        {"journal_fish.title",        "JOURNAL: FISH"             },
        {"journal_fish.list",         "FISH"                      },
        {"journal_fish.summary",      "Species Caught"            },
        {"journal_fish.controls",     kControls                   },
        {"journal_fish.unknown",      "???"                       },
        {"journal_fish.not_caught",   "Not caught yet."           },
        {"journal_fish.caught",       "Caught: %1"                },
        {"journal_fish.page.records", "Records"                   },
        {"journal_fish.page.where",   "Where It Bites"            },
        {"journal_fish.page.bait",    "Bait It Likes, Best First" },
        {"journal_fish.size",         "%1 cm"                     },
        {"journal_fish.largest",      "Largest: %1"               },
        {"journal_fish.smallest",     "Smallest: %1"              },
        {"journal_fish.best",         "Best catch: %1 FP"         },
        {"journal_fish.total",        "All catches: %1 FP"        },
        {"journal_fish.caught_at",    "Times of day caught: %1"          },
        {"journal_fish.share",        "%1 of the fish"            },
        {"journal_fish.nowhere",      "No water holds it now."    },
        {"journal_fish.no_bait",      "It takes no bait."         },
    };
    for (int spot = 0; spot < kSpots; spot++) {
        strings.emplace_back(std::format("journal_fish.spot.{}", spot), kSpotNames[static_cast<std::size_t>(spot)]);
    }
    for (std::size_t time = 0; time < kTimeNames.size(); time++) {
        strings.emplace_back(std::format("journal_fish.time.{}", time), kTimeNames[time]);
    }
    for (auto &entry : strings) {
        out.push_back(std::move(entry));
    }
}

} // namespace dc::ui::journal_fishing
