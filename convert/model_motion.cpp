#include "model_motion.hpp"

#include <algorithm>
#include <bit>
#include <format>
#include <optional>
#include <variant>

#include "bytes.hpp"

namespace noktus::convert {

using Json = nlohmann::json;

extern const unsigned char kMotionNamesTable[];
extern const std::size_t   kMotionNamesTableSize;

namespace {

std::map<std::string, std::string> ReadNames(std::span<const unsigned char> bytes, std::string_view what) {
    const Json names = Json::parse(bytes.begin(), bytes.end(), nullptr, false);
    if (!names.is_object()) {
        Fail("{} isn't a table of motion names", what);
    }
    std::map<std::string, std::string> read;
    for (const auto &[game, english] : names.items()) {
        if (!english.is_string()) {
            Fail("{} names {} with something other than a name", what, game);
        }
        read.emplace(game, english.get<std::string>());
    }
    return read;
}

} // namespace

MotionNames::MotionNames() : names_(ReadNames({kMotionNamesTable, kMotionNamesTableSize}, "the built-in table")) {}

MotionNames::MotionNames(const std::filesystem::path &table) : names_(ReadNames(ReadWhole(table), Text(table))) {}

std::string MotionNames::English(const std::string &game) const {
    if (const auto found = names_.find(game); found != names_.end()) {
        return found->second;
    }
    // A name the table lacks names itself when it's written in ASCII, as modded configurations name new motions.
    std::string name = SnakeCase(game);
    const bool  ascii = std::ranges::all_of(game, [](char c) { return static_cast<unsigned char>(c) < 0x80; });
    if (!ascii || name.empty()) {
        Fail("the motion name {} has no English name in the table", game);
    }
    return name;
}

std::string SnakeCase(std::string_view text) {
    std::string name;
    for (const char c : text) {
        const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        if (letter) {
            name += c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
        } else if (!name.empty() && !name.ends_with('_')) {
            name += '_';
        }
    }
    while (name.ends_with('_')) {
        name.pop_back();
    }
    return name;
}

std::string StemName(std::string_view stem) {
    std::string name = SnakeCase(stem);
    return name.empty() ? "motion" : name;
}

std::string UnboundMotion(std::string_view profile, std::size_t command) {
    return std::format("{}#{}", profile, command);
}

namespace {

std::string Slashed(std::string_view value) {
    std::string out(value);
    std::ranges::replace(out, '\\', '/');
    return out;
}

const Json *Argument(const Json &args, std::size_t index) {
    return args.is_array() && index < args.size() ? &args[index] : nullptr;
}

std::optional<std::int64_t> IntegerValue(const Json *argument) {
    if (argument == nullptr || !argument->is_object()) {
        return std::nullopt;
    }
    const auto value = argument->find("value");
    if (value == argument->end() || !value->is_number_integer()) {
        return std::nullopt;
    }
    return value->get<std::int64_t>();
}

} // namespace

ProfileActions KeyActions(const std::vector<std::pair<std::string, Json>> &profiles) {
    ProfileActions actions;
    for (const auto &[profile, document] : profiles) {
        const std::string_view container = profile.rfind('/') == std::string::npos ? std::string_view() : std::string_view(profile).substr(0, profile.rfind('/'));
        // The motion the KEY lines belong to: a file's alias, or a MOTION naming none.
        std::optional<std::variant<std::string, std::pair<std::string, std::size_t>>> current;
        const Json &commands = document.at("commands");
        if (!commands.is_array()) {
            Fail("{}: no commands", profile);
        }
        for (std::size_t index = 0; index < commands.size(); index++) {
            const Json       &statement = commands[index];
            const Json        args = statement.contains("args") && statement["args"].is_array() ? statement["args"] : Json::array();
            const std::string command = statement.value("command", "");
            if (command == "MOTION") {
                const Json *motion = Argument(args, 1);
                if (motion != nullptr && motion->contains("value") && (*motion)["value"].is_string() && !(*motion)["value"].get<std::string>().empty()) {
                    current = std::format("{}/{}", container, Slashed((*motion)["value"].get<std::string>()));
                } else {
                    current = std::pair{profile, index};
                }
            } else if (command == "KEY") {
                if (!current) {
                    Fail("a KEY outside any MOTION in {}", profile);
                }
                const Json *name = Argument(args, 0);
                const auto  start = IntegerValue(Argument(args, 1));
                const auto  end = IntegerValue(Argument(args, 2));
                const bool  named = name != nullptr && name->is_object() && name->contains("type") &&
                                   ((*name)["type"] == "string" || (*name)["type"] == "none");
                if (!named || !start || !end) {
                    Fail("a KEY {} can't read in {}", index, profile);
                }
                if (*start < 0) {
                    Fail("a KEY starting before 0 in {}", profile);
                }
                // A KEY ending before it starts plays as a still pose at its start.
                const KeyAction action{(*name)["type"] == "string" ? *name : Json(nullptr), static_cast<std::uint64_t>(*start),
                                       static_cast<std::uint64_t>(std::max(*end, *start))};
                std::vector<KeyAction> *list = nullptr;
                if (const auto *motion = std::get_if<std::string>(&*current)) {
                    actions.order.emplace_back(*motion, action);
                    list = &actions.motions[*motion];
                } else {
                    const auto &key = std::get<std::pair<std::string, std::size_t>>(*current);
                    actions.order.emplace_back(UnboundMotion(key.first, key.second), action);
                    list = &actions.unbound[key];
                }
                if (std::ranges::find(*list, action) == list->end()) {
                    list->push_back(action);
                }
            }
        }
    }
    return actions;
}

std::string NameBook::Allocate(const std::string &base, const Json &game, bool reuse) {
    if (reuse) {
        for (const auto &[name, value] : names_) {
            if (value == game) {
                return name;
            }
        }
    }
    std::string name = base;
    for (int suffix = 2; names_.contains(name); suffix++) {
        name = std::format("{}_v{}", base, suffix);
    }
    names_.emplace(name, game);
    return name;
}

std::string NameBook::Action(const std::string &motion, const KeyAction &action, std::string_view fallback) {
    const std::string text = action.game.is_object() && action.game.contains("value") && action.game["value"].is_string()
                                 ? action.game["value"].get<std::string>()
                                 : std::string();
    const auto key = std::tuple(motion, text, action.start, action.end);
    if (const auto found = actions_.find(key); found != actions_.end()) {
        return found->second;
    }
    std::string name;
    if (action.game.is_null()) {
        const std::string base = StemName(fallback);
        name = base;
        for (int suffix = 2; names_.contains(name); suffix++) {
            name = std::format("{}_v{}", base, suffix);
        }
        names_.emplace(name, nullptr);
    } else {
        name = Allocate(table_->English(text), action.game, false);
    }
    actions_.emplace(key, name);
    return name;
}

std::string NameBook::Reference(const Json &game) {
    if (!game.is_object() || !game.contains("value") || !game["value"].is_string()) {
        Fail("a motion reference that isn't a string");
    }
    return Allocate(table_->English(game["value"].get<std::string>()), game, true);
}

LocalKeys SliceKeys(std::span<const MotionKey> keys, bool rotation, std::uint64_t start, std::uint64_t end, std::size_t &sampled) {
    LocalKeys out;
    const auto has = [&](std::uint64_t frame) { return std::ranges::any_of(keys, [&](const MotionKey &key) { return key.frame == frame; }); };
    if (!has(start)) {
        sampled++;
        out.emplace_back(0, SampleTransform(keys, rotation, static_cast<float>(start)));
    }
    for (const MotionKey &key : keys) {
        if (key.frame >= start && key.frame <= end) {
            out.emplace_back(key.frame - start, SampleTransform(keys, rotation, static_cast<float>(key.frame)));
        }
    }
    if (end != start && !has(end)) {
        sampled++;
        out.emplace_back(end - start, SampleTransform(keys, rotation, static_cast<float>(end)));
    }
    return out;
}

namespace {

Json Floats4(const std::array<float, 4> &values) {
    return Json::array({double(values[0]), double(values[1]), double(values[2]), double(values[3])});
}

// An auxiliary channel's lanes at a source frame, as the game's evaluator reads them: stepped for visibility (50, 51), otherwise linear,
// in double precision rounded to single.
Json SampleAuxiliary(std::span<const MotionKey> keys, std::int32_t kind, std::uint64_t frame) {
    const std::size_t    upper = PartitionPoint(keys.size(), [&](std::size_t i) { return keys[i].frame <= frame; });
    std::array<float, 4> result{};
    if (upper == 0) {
        result = keys[0].value;
    } else if (upper == keys.size() || kind == 50 || kind == 51) {
        result = keys[upper - 1].value;
    } else {
        const MotionKey &a = keys[upper - 1];
        const MotionKey &b = keys[upper];
        const double     t = (static_cast<double>(frame) - static_cast<double>(a.frame)) / (static_cast<double>(b.frame) - static_cast<double>(a.frame));
        for (int i = 0; i < 4; i++) {
            const double x = a.value[i];
            const double y = b.value[i];
            result[i] = static_cast<float>(x * (1. - t) + y * t);
        }
    }
    return {{"frame", 0}, {"value", Floats4(result)}};
}

std::array<std::uint32_t, 7> DiscWords(const MotionKey &key) {
    std::array<std::uint32_t, 7> words{key.reserved[0], key.reserved[1], key.reserved[2]};
    for (int i = 0; i < 4; i++) {
        words[3 + i] = key.words ? (*key.words)[i] : std::bit_cast<std::uint32_t>(key.value[i]);
    }
    return words;
}

// The words a rebuild writes for a key it reads from a clip: no reserved words; a rotation turned back to the game's w-first, conjugated
// form; a translation or scale with a zero fourth lane.
std::array<std::uint32_t, 7> ClipWords(std::span<const MotionKey> keys, bool rotation, std::uint64_t frame) {
    const std::vector<float> value = SampleTransform(keys, rotation, static_cast<float>(frame));
    const std::array<float, 4> lanes = rotation ? std::array<float, 4>{value[3], -value[0], -value[1], -value[2]}
                                                : std::array<float, 4>{value[0], value[1], value[2], 0.0f};
    return {0, 0, 0, std::bit_cast<std::uint32_t>(lanes[0]), std::bit_cast<std::uint32_t>(lanes[1]), std::bit_cast<std::uint32_t>(lanes[2]),
            std::bit_cast<std::uint32_t>(lanes[3])};
}

} // namespace

Json KeyJson(const MotionKey &key) {
    Json out = {{"frame", key.frame}, {"reserved_u32", key.reserved}, {"value", Floats4(key.value)}};
    if (key.words) {
        out["value_u32"] = *key.words;
    }
    return out;
}

Json ChannelJson(const MotionChannel &channel) {
    Json keys = Json::array();
    for (const MotionKey &key : channel.keys) {
        keys.push_back(KeyJson(key));
    }
    return {{"alias", channel.alias}, {"frame", channel.frame},       {"target", channel.target},
            {"type", channel.type},   {"reserved_u32", channel.reserved}, {"keys", std::move(keys)}};
}

Json SliceAuxiliary(const MotionChannel &channel, std::uint64_t start, std::uint64_t end) {
    Json sliced = ChannelJson(channel);
    if (channel.keys.empty()) {
        return sliced;
    }
    const auto has = [&](std::uint64_t frame) { return std::ranges::any_of(channel.keys, [&](const MotionKey &key) { return key.frame == frame; }); };
    Json keys = Json::array();
    if (!has(start)) {
        keys.push_back(SampleAuxiliary(channel.keys, channel.type, start));
    }
    for (const MotionKey &key : channel.keys) {
        if (key.frame >= start && key.frame <= end) {
            Json local = KeyJson(key);
            local["frame"] = key.frame - start;
            keys.push_back(std::move(local));
        }
    }
    if (end != start && !has(end)) {
        Json last = SampleAuxiliary(channel.keys, channel.type, end);
        last["frame"] = end - start;
        keys.push_back(std::move(last));
    }
    sliced["keys"] = std::move(keys);
    return sliced;
}

Json Ratio(double frame, std::uint64_t start, std::uint64_t end) {
    const double span = end > start ? static_cast<double>(end - start) : 0.0;
    double       value = 0;
    if (span != 0) {
        value = (frame - static_cast<double>(start)) / span;
        value = value < 0 ? 0 : (value > 1 ? 1 : value);
    }
    return {{"type", "float"}, {"value", value}};
}

std::uint64_t MotionExtent(std::span<const MotionChannel> channels) {
    std::uint64_t last = 0;
    for (const MotionChannel &channel : channels) {
        for (const MotionKey &key : channel.keys) {
            last = std::max<std::uint64_t>(last, key.frame);
        }
    }
    return last;
}

std::vector<Json> RetailResidue(std::span<const MotionChannel> channels, std::span<const std::pair<std::uint64_t, std::uint64_t>> actions,
                                const std::set<std::uint64_t> &rebaked) {
    std::vector<Json> residue;
    residue.reserve(channels.size());
    for (const MotionChannel &channel : channels) {
        Json kept = ChannelJson(channel);
        // A channel no frame drives keeps its place, whole.
        if (channel.frame < 0) {
            kept["complete"] = true;
            residue.push_back(std::move(kept));
            continue;
        }
        const auto          frame = static_cast<std::uint64_t>(channel.frame);
        const std::int32_t  kind = channel.type;
        if (kind > 2 || (kind < 2 && rebaked.contains(frame))) {
            kept["complete"] = true;
            residue.push_back(std::move(kept));
            continue;
        }
        const auto standard = [&](const MotionKey &key) {
            return kind == 0 ? KeyValue(key, true) : std::vector<float>{key.value[0], key.value[1], key.value[2]};
        };
        // A clip keeps one key of a channel that doesn't change within its action, so such an action's inner keys are kept here.
        std::vector<std::pair<std::uint64_t, std::uint64_t>> constant;
        for (const auto &[start, end] : actions) {
            std::vector<std::vector<float>> inside;
            for (const MotionKey &key : channel.keys) {
                if (key.frame > start && key.frame < end) {
                    inside.push_back(standard(key));
                }
            }
            bool same = true;
            for (std::size_t i = 1; i < inside.size() && same; i++) {
                same = inside[i - 1] == inside[i];
            }
            if (same) {
                constant.emplace_back(start, end);
            }
        }
        const auto within = [](std::uint64_t f, const std::pair<std::uint64_t, std::uint64_t> &span) { return span.first < f && f < span.second; };
        Json       keys = Json::array();
        for (const MotionKey &key : channel.keys) {
            const std::uint64_t f = key.frame;
            const bool in_action = std::ranges::any_of(actions, [&](const auto &span) { return within(f, span); });
            const bool in_constant = std::ranges::any_of(constant, [&](const auto &span) { return within(f, span); });
            if (!in_action || in_constant) {
                keys.push_back(KeyJson(key));
                continue;
            }
            const std::array<std::uint32_t, 7> disc = DiscWords(key);
            if (ClipWords(channel.keys, kind == 0, f) != disc) {
                Json exact = KeyJson(key);
                exact["value_u32"] = std::array<std::uint32_t, 4>{disc[3], disc[4], disc[5], disc[6]};
                keys.push_back(std::move(exact));
            }
        }
        kept["keys"] = std::move(keys);
        residue.push_back(std::move(kept));
    }
    return residue;
}

} // namespace noktus::convert
