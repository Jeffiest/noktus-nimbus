#include "data/profiles.hpp"

#include <algorithm>
#include <charconv>
#include <format>
#include <mutex>
#include <print>
#include <unordered_map>
#include <vector>

#include <simdjson.h>

#include "data/data_read.hpp"
#include "data/model_index.hpp"
#include "data/model_scenes.hpp"
#include "data_version.hpp"
#include "dcdata.hpp"

namespace dc::data::profiles {

namespace {

std::string OnDisk(std::string_view path) {
    return dcdata::PublishedPath(path, [](std::string_view prefix) { return DataFileExists(prefix); });
}

std::string Lower(std::string_view text) {
    std::string out(text);
    for (char &c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

// Why a word can't be written for the parsers to read back, or nothing. They end a word at a space, a tab, a line's end or a comma and
// know no escapes, so a quoted string can't hold those or a quote; PreProcess blanks a comment wherever "//" or "/*" starts one, quotes
// or not; and they compare strings as Shift-JIS bytes where the profile holds
// UTF-8, so only ASCII reads the same either way (on the PAL disc the only configuration with other text is the cloth template,
// dun/cloth/default.clo).
std::optional<std::string> Unwritable(std::string_view text) {
    if (text.find("//") != std::string_view::npos || text.find("/*") != std::string_view::npos) {
        return std::format("\"{}\" holds what starts a comment", text);
    }
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if (byte >= 0x80) {
            return std::format("\"{}\" isn't ASCII", text);
        }
        if (byte <= 0x20 || c == ',' || c == '"' || byte == 0x7F) {
            return std::format("\"{}\" holds a character that ends a word", text);
        }
    }
    return std::nullopt;
}

// A float as the shortest fixed text that reads back the same: the parser takes digits, '.' and '-', no exponent.
std::string FloatText(double value) {
    char       text[128];
    const auto result = std::to_chars(text, text + sizeof(text), static_cast<float>(value), std::chars_format::fixed);
    return result.ec == std::errc() ? std::string(text, result.ptr) : std::string("?");
}

// Where a resource argument names a file: the document's model or resource list of its kind.
const char *ListOf(std::string_view kind) {
    return kind == "animation" ? "animations" : kind == "bind_pose" ? "bind_poses" : kind == "weights" ? "weights" : kind == "texture_set" ? "texture_sets"
                                           : kind == "cloth"        ? "cloths"
                                           : kind == "character"    ? "children"
                                                                     : nullptr;
}

struct Rendered {
    std::optional<std::string> text;
    std::string                why; // where there's no text
};

Rendered Refused(std::string why) {
    return {std::nullopt, std::move(why)};
}

// The commands rendered, each a line.
Rendered RenderCommands(simdjson::dom::array commands, simdjson::dom::element document, std::string_view container) {
    std::string text;
    for (simdjson::dom::element command : commands) {
        std::string_view     name;
        simdjson::dom::array args;
        if (command["command"].get(name) != simdjson::SUCCESS || command["args"].get(args) != simdjson::SUCCESS) {
            return Refused("a command without its name or arguments");
        }
        if (const auto why = Unwritable(name)) {
            return Refused(*why);
        }
        text += name;
        bool first = true;
        // KEY's first argument is its name, which the game only ever saw in a comment (PreProcess blanks it): not a word it reads.
        bool skip_name = name == "KEY";
        for (simdjson::dom::element arg : args) {
            if (skip_name) {
                skip_name = false;
                continue;
            }
            std::string_view type;
            if (arg["type"].get(type) != simdjson::SUCCESS) {
                return Refused(std::format("{}'s argument without its type", name));
            }
            std::string word;
            if (type == "int") {
                int64_t value = 0;
                if (arg["value"].get(value) != simdjson::SUCCESS) {
                    return Refused(std::format("{}'s int without its value", name));
                }
                word = std::to_string(value); // a negative one as the text would have it, which most of the parsers reject
            } else if (type == "float") {
                double value = 0;
                if (arg["value"].get(value) != simdjson::SUCCESS) {
                    return Refused(std::format("{}'s float without its value", name));
                }
                word = FloatText(value);
            } else if (type == "string") {
                std::string_view value;
                if (arg["value"].get(value) != simdjson::SUCCESS) {
                    return Refused(std::format("{}'s string without its value", name));
                }
                if (const auto why = Unwritable(value)) {
                    return Refused(*why);
                }
                word = std::format("\"{}\"", value);
            } else if (type == "resource") {
                std::string_view game;
                const bool       has_game = arg["game"].get(game) == simdjson::SUCCESS;
                std::string_view kind;
                uint64_t         index = 0;
                std::string      named;
                if (arg["kind"].get(kind) == simdjson::SUCCESS && arg["index"].get(index) == simdjson::SUCCESS) {
                    simdjson::dom::array list;
                    const char          *key = ListOf(kind);
                    const bool           found = kind == "model" ? document["models"].get(list) == simdjson::SUCCESS
                                                                 : key != nullptr && document["resources"][key].get(list) == simdjson::SUCCESS;
                    std::string_view     source;
                    if (found && index < list.size() && list.at(index)["source"].get(source) == simdjson::SUCCESS && source.size() > container.size() &&
                        Lower(source.substr(0, container.size())) == Lower(container) && source[container.size()] == '/') {
                        named = std::string(source.substr(container.size() + 1));
                    }
                }
                // The game's own text where the reference still names it (any spelling, or none: an empty name), else the file referred to.
                if (has_game && (named.empty() || Lower(named) == Lower(game))) {
                    named = std::string(game);
                } else if (named.empty()) {
                    return Refused(std::format("{} refers to a file outside its pack", name));
                }
                if (const auto why = Unwritable(named)) {
                    return Refused(*why);
                }
                word = std::format("\"{}\"", named);
            } else if (type == "invalid") {
                word = "?"; // a word the parser rejects in any slot, as it rejected the disc's
            } else {
                return Refused(std::format("{}'s argument of type {}", name, type));
            }
            text += first ? " " : ", ";
            text += word;
            first = false;
        }
        text += '\n';
    }
    return {std::move(text), {}};
}

Rendered RenderParsed(simdjson::dom::element document, const model_index::Entry &entry) {
    // What holds the commands, marked with the syntax they were written for: documents an older converter made aren't read so.
    simdjson::dom::element holder;
    if (entry.kind == "profile" && entry.bundle.ends_with(".profile.json")) {
        holder = document;
    } else if (entry.kind == "profile") {
        if (document["profiles"][entry.name].get(holder) != simdjson::SUCCESS) {
            return Refused(std::format("no profile {}", entry.name));
        }
    } else if (entry.kind == "cloths" && entry.index) {
        simdjson::dom::array cloths;
        if (document["resources"]["cloths"].get(cloths) != simdjson::SUCCESS || *entry.index >= cloths.size()) {
            return Refused(std::format("no cloth {}", *entry.index));
        }
        holder = cloths.at(*entry.index);
    } else {
        return Refused("not a profile");
    }
    int64_t syntax = 0;
    if (holder["syntax"].get(syntax) != simdjson::SUCCESS || syntax != noktus::convert::kProfileSyntax) {
        return Refused(std::format("written for syntax {}, not {}", syntax, noktus::convert::kProfileSyntax));
    }
    simdjson::dom::array commands;
    if (holder["commands"].get(commands) != simdjson::SUCCESS) {
        return Refused("no commands");
    }
    return RenderCommands(commands, document, entry.alias.substr(0, entry.alias.rfind('/')));
}

Rendered RenderBytes(const std::uint8_t *bytes, std::size_t size, const model_index::Entry &entry) {
    simdjson::dom::parser  parser;
    simdjson::dom::element document;
    if (parser.parse(bytes, size).get(document) != simdjson::SUCCESS) {
        return Refused("a malformed document");
    }
    return RenderParsed(document, entry);
}

struct Cache {
    std::uint64_t                                               generation = ~0ull;
    std::unordered_map<std::string, std::optional<std::string>> rendered;
};
std::mutex lock;
Cache      cache;

std::optional<std::string> RenderEntry(const model_index::Entry &entry) {
    std::string document_path = entry.bundle;
    if (document_path.ends_with(".gltf")) {
        document_path = document_path.substr(0, document_path.size() - 5) + ".game.json";
    }
    std::vector<std::uint8_t> bytes;
    Rendered rendered = DataReadReadFile(OnDisk(document_path), bytes) ? RenderBytes(bytes.data(), bytes.size(), entry)
                                                                        : Refused(std::format("{} can't be read", document_path));
    if (!rendered.text) {
        std::println(stderr, "route C: {} read as its text, its profile not rendered: {}", entry.alias, rendered.why);
    }
    return std::move(rendered.text);
}

} // namespace

bool On() {
    return model_scenes::On();
}

std::optional<std::string> RenderDocument(std::string_view document, const model_index::Entry &entry) {
    return RenderBytes(reinterpret_cast<const std::uint8_t *>(document.data()), document.size(), entry).text;
}

std::optional<std::string> Render(const void *text) {
    if (!On()) {
        return std::nullopt;
    }
    const std::optional<std::string> alias = model_index::AliasOf(text);
    if (!alias) {
        return std::nullopt;
    }
    const std::optional<model_index::Entry> entry = model_index::Find(*alias);
    if (!entry || (entry->kind != "profile" && entry->kind != "cloths") || !model_index::Converted(text, *entry)) {
        return std::nullopt;
    }
    std::lock_guard guard(lock);
    if (const std::uint64_t now = DataReadGeneration(); cache.generation != now) {
        cache = Cache{};
        cache.generation = now;
    }
    const std::string key = Lower(entry->alias);
    if (const auto found = cache.rendered.find(key); found != cache.rendered.end()) {
        return found->second;
    }
    return cache.rendered[key] = RenderEntry(*entry);
}

} // namespace dc::data::profiles
