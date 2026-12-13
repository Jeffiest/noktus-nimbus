// nlohmann/json before the game headers, whose one-letter macros it cannot stand.
#include "world/vegetation.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <format>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "crowns.hpp"
#include "platform/native_config.hpp"

namespace dc::world::vegetation {

using Json = nlohmann::json;
namespace native_config = platform::native_config;

namespace {

constexpr const char         *kPath = "visuals/vegetation.json";
constexpr native_config::Kind kKind{.name = "vegetation"};

std::string Text(const Json &row, const char *key) {
    const Json &value = native_config::At(row, key);
    if (!value.is_string() || value.get<std::string>().empty()) {
        throw std::runtime_error(std::format("{} must be a name", key));
    }
    return value.get<std::string>();
}

} // namespace

void Load() {
    std::vector<game::crowns::Rule> crowns;
    native_config::Read(kPath, kKind, [&](const Json &document) {
        std::vector<game::crowns::Rule> read;
        if (document.contains("crowns")) {
            for (const Json &row : native_config::Array(document, "crowns")) {
                game::crowns::Rule rule;
                rule.picture = Text(row, "picture");
                rule.model = Text(row, "model");
                const Json &region = native_config::At(row, "region");
                if (!region.is_array() || region.size() != 4) {
                    throw std::runtime_error(std::format("{}: region must be four numbers, u0, v0, u1, v1", rule.picture));
                }
                for (std::size_t i = 0; i < 4; i++) {
                    rule.region[i] = native_config::Float(region[i]);
                }
                if (!(rule.region[0] >= 0.0f && rule.region[0] < rule.region[2] && rule.region[2] <= 1.0f && rule.region[1] >= 0.0f &&
                      rule.region[1] < rule.region[3] && rule.region[3] <= 1.0f)) {
                    throw std::runtime_error(std::format("{}: region must lie within the picture, its first corner before its second", rule.picture));
                }
                if (std::ranges::any_of(read, [&](const game::crowns::Rule &other) {
                        return other.picture == rule.picture && other.region[0] < rule.region[2] && rule.region[0] < other.region[2] &&
                               other.region[1] < rule.region[3] && rule.region[1] < other.region[3];
                    })) {
                    throw std::runtime_error(std::format("{}: two crowns' regions overlap", rule.picture));
                }
                if (row.contains("only_joining")) {
                    const Json &joining = native_config::At(row, "only_joining");
                    if (!joining.is_boolean()) {
                        throw std::runtime_error(std::format("{}: only_joining must be true or false", rule.picture));
                    }
                    rule.only_joining = joining.get<bool>();
                }
                if (row.contains("by_corners")) {
                    const Json &corners = native_config::At(row, "by_corners");
                    if (!corners.is_boolean()) {
                        throw std::runtime_error(std::format("{}: by_corners must be true or false", rule.picture));
                    }
                    rule.by_corners = corners.get<bool>();
                    if (rule.by_corners && rule.only_joining) {
                        throw std::runtime_error(std::format("{}: a rule is by_corners or only_joining, not both", rule.picture));
                    }
                }
                if (row.contains("each_card")) {
                    const Json &each = native_config::At(row, "each_card");
                    if (!each.is_boolean()) {
                        throw std::runtime_error(std::format("{}: each_card must be true or false", rule.picture));
                    }
                    rule.each_card = each.get<bool>();
                }
                if (row.contains("poles")) {
                    const Json &poles = native_config::At(row, "poles");
                    if (!poles.is_boolean()) {
                        throw std::runtime_error(std::format("{}: poles must be true or false", rule.picture));
                    }
                    rule.poles = poles.get<bool>();
                    if (rule.poles && rule.each_card) {
                        throw std::runtime_error(std::format("{}: a rule is each_card or poles, not both", rule.picture));
                    }
                }
                if (row.contains("trunk")) {
                    const Json &trunk = native_config::At(row, "trunk");
                    if (!trunk.is_boolean()) {
                        throw std::runtime_error(std::format("{}: trunk must be true or false", rule.picture));
                    }
                    rule.trunk = trunk.get<bool>();
                    if (rule.trunk && (rule.poles || rule.each_card)) {
                        throw std::runtime_error(std::format("{}: a rule is one of each_card, poles and trunk", rule.picture));
                    }
                }
                if (row.contains("rock")) {
                    const Json &rock = native_config::At(row, "rock");
                    if (!rock.is_boolean()) {
                        throw std::runtime_error(std::format("{}: rock must be true or false", rule.picture));
                    }
                    rule.rock = rock.get<bool>();
                    if (rule.rock && (rule.poles || rule.each_card || rule.trunk)) {
                        throw std::runtime_error(std::format("{}: a rule is one of each_card, poles, trunk and rock", rule.picture));
                    }
                }
                if (row.contains("bark")) {
                    const Json &bark = native_config::At(row, "bark");
                    if (!bark.is_boolean()) {
                        throw std::runtime_error(std::format("{}: bark must be true or false", rule.picture));
                    }
                    rule.bark = bark.get<bool>();
                    if (rule.bark && (rule.poles || rule.each_card || rule.trunk || rule.rock)) {
                        throw std::runtime_error(std::format("{}: a rule is one of each_card, poles, trunk, rock and bark", rule.picture));
                    }
                }
                if (row.contains("overgrown")) {
                    const Json &overgrown = native_config::At(row, "overgrown");
                    if (!overgrown.is_boolean()) {
                        throw std::runtime_error(std::format("{}: overgrown must be true or false", rule.picture));
                    }
                    rule.overgrown = overgrown.get<bool>();
                    if (rule.overgrown && (rule.poles || rule.each_card || rule.trunk || rule.rock || rule.bark)) {
                        throw std::runtime_error(std::format("{}: a rule is one of each_card, poles, trunk, rock, bark and overgrown", rule.picture));
                    }
                }
                if (row.contains("mat")) {
                    const Json &mat = native_config::At(row, "mat");
                    if (!mat.is_boolean()) {
                        throw std::runtime_error(std::format("{}: mat must be true or false", rule.picture));
                    }
                    rule.mat = mat.get<bool>();
                    if (rule.mat && (rule.poles || rule.each_card || rule.trunk || rule.rock || rule.bark || rule.overgrown)) {
                        throw std::runtime_error(std::format("{}: a rule is one of each_card, poles, trunk, rock, bark, overgrown and mat", rule.picture));
                    }
                }
                if (row.contains("fringe")) {
                    const Json &fringe = native_config::At(row, "fringe");
                    if (!fringe.is_boolean()) {
                        throw std::runtime_error(std::format("{}: fringe must be true or false", rule.picture));
                    }
                    rule.fringe = fringe.get<bool>();
                    if (rule.fringe && (rule.poles || rule.each_card || rule.trunk || rule.rock || rule.bark || rule.overgrown || rule.mat)) {
                        throw std::runtime_error(std::format("{}: a rule is one of each_card, poles, trunk, rock, bark, overgrown, mat and fringe", rule.picture));
                    }
                }
                if (row.contains("moss")) {
                    const Json &moss = native_config::At(row, "moss");
                    if (!rule.bark) {
                        throw std::runtime_error(std::format("{}: moss is a bark rule's", rule.picture));
                    }
                    if (!moss.is_object()) {
                        throw std::runtime_error(std::format("{}: moss must be an object: way, thick, edge", rule.picture));
                    }
                    const std::string way = Text(moss, "way");
                    if (way != "u" && way != "v") {
                        throw std::runtime_error(std::format("{}: moss's way must be u or v", rule.picture));
                    }
                    game::crowns::MossPlace place{.way_u = way == "u",
                                                  .thick = native_config::Float(native_config::At(moss, "thick")),
                                                  .edge = native_config::Float(native_config::At(moss, "edge"))};
                    if (!(place.thick >= 0.0f && place.thick <= 1.0f && place.edge >= 0.0f && place.edge <= 1.0f && place.thick != place.edge)) {
                        throw std::runtime_error(std::format("{}: moss's thick and edge must be from 0 to 1, apart", rule.picture));
                    }
                    native_config::NoteUnknown(moss, {"way", "thick", "edge"}, "crowns.moss.");
                    rule.moss = place;
                }
                if (rule.by_corners && (rule.each_card || rule.poles || rule.trunk || rule.rock || rule.bark || rule.overgrown || rule.mat || rule.fringe)) {
                    throw std::runtime_error(std::format("{}: by_corners is a crown's, not with each_card, poles, trunk, rock, bark, overgrown, mat or fringe", rule.picture));
                }
                native_config::NoteUnknown(row, {"picture", "region", "model", "only_joining", "by_corners", "each_card", "poles", "trunk", "rock", "bark", "moss", "overgrown", "mat", "fringe"}, "crowns.");
                read.push_back(std::move(rule));
            }
        }
        native_config::NoteUnknown(document, {"schema_version", "kind", "crowns"});
        crowns = std::move(read);
    });
    game::crowns::SetRules(std::move(crowns));
}

} // namespace dc::world::vegetation
