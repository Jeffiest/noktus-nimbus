#include "sound.hpp"

#include <algorithm>
#include <charconv>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include <nlohmann/json.hpp>

#include "bytes.hpp"
#include "containers.hpp"
#include "index.hpp"
#include "sound_formats.hpp"

namespace noktus::convert {

namespace fs = std::filesystem;

using Json = nlohmann::ordered_json;

namespace {

std::string_view AsText(std::span<const unsigned char> bytes) {
    const std::string_view text(reinterpret_cast<const char *>(bytes.data()), bytes.size());
    return text.substr(0, text.find('\0')); // the game reads its text files as C strings
}

bool EndsFolded(std::string_view text, std::string_view ending) {
    return text.size() >= ending.size() && SameFolded(text.substr(text.size() - ending.size()), ending);
}

/** The member the game finds by a name: the first so called, ignoring case. */
const Member *Find(const std::vector<Member> &members, std::string_view name) {
    const auto found = std::ranges::find_if(members, [&](const Member &member) { return SameFolded(member.name, name); });
    return found == members.end() ? nullptr : &*found;
}

std::string Lower(std::string_view text) {
    std::string lower(text);
    for (char &c : lower) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c + ('a' - 'A'));
        }
    }
    return lower;
}

void PublishDocument(const fs::path &path, const Json &document) {
    const std::string text = document.dump(2) + '\n';
    PublishFile(path, std::span(reinterpret_cast<const unsigned char *>(text.data()), text.size()));
}

Json Document(std::string_view kind) {
    return Json{
        {"schema_version", 1   },
        {"kind",           kind},
    };
}

// ---- A pack's load lists and settings ----

// A line of a load list, as CSound::LoadSoundFileFromPack reads it: its first nine characters name a bank ("e01a_c.hd") or a sequence
// ("e01a_c.sq"), and the name's sixth letter is the driver slot it loads into. Shorter lines, and any other names, load nothing.
struct Load {
    std::string member;
    char        slot = 0;
    bool        bank = false;
};

std::vector<Load> ReadLoadList(std::string_view text) {
    std::vector<Load> loads;
    while (!text.empty()) {
        const std::size_t      end = std::min(text.find('\n'), text.size());
        const std::string_view line = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        if (line.size() < 9) {
            continue;
        }
        const std::string_view member = line.substr(0, 9);
        if (member.ends_with(".hd") || member.ends_with(".sq")) {
            loads.push_back({std::string(member), member[5], member.ends_with(".hd")});
        }
    }
    return loads;
}

// A .cfg's commands as LoadSoundInfo reads them: a word, then its two numbers, each the next run of digits (with a leading minus) wherever
// it is, even past another word. Only REVERBE (the reverb's mode and depth) and TABLE (the effect volume table and its type) matter; a
// command left out leaves zeros.
class Commands {
public:
    explicit Commands(std::string_view text) : text_(text) {}

    /** The next word, or an empty one at the end. */
    std::string_view Word() {
        while (at_ < text_.size() && !Letter(text_[at_])) {
            at_++;
        }
        const std::size_t start = at_;
        while (at_ < text_.size() && (Letter(text_[at_]) || Digit(text_[at_]))) {
            at_++;
        }
        return text_.substr(start, at_ - start);
    }

    /** The next number, or 0 where none can be read (past the end, a lone minus, one too large for an int). */
    int Number() {
        at_ = std::min(text_.find_first_of("-0123456789", at_), text_.size());
        const char *first = text_.data() + at_;
        int         value = 0;
        const auto [last, error] = std::from_chars(first, text_.data() + text_.size(), value);
        if (last == first) {
            at_ = std::min(at_ + 1, text_.size()); // a minus with no digits after it, or the end
            return 0;
        }
        at_ = static_cast<std::size_t>(last - text_.data());
        return error == std::errc{} ? value : 0;
    }

private:
    static bool Letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
    static bool Digit(char c) { return c >= '0' && c <= '9'; }

    std::string_view text_;
    std::size_t      at_ = 0;
};

Json ReadConfig(std::string_view text) {
    int      settings[4] = {}; // reverb mode and depth, effect table and its type
    Commands commands(text);
    for (std::string_view word = commands.Word(); !word.empty(); word = commands.Word()) {
        if (word == "REVERBE") {
            settings[0] = commands.Number();
            settings[1] = commands.Number();
        } else if (word == "TABLE") {
            settings[2] = commands.Number();
            settings[3] = commands.Number();
        }
    }
    return Json{
        {"reverb_mode",   settings[0]},
        {"reverb_depth",  settings[1]},
        {"se_table",      settings[2]},
        {"se_table_type", settings[3]},
    };
}

// Where a bank is published: once for each distinct HD and BD, named for the member that loads it, made safe for a path, and the FNV-1a of
// both, since the same bank sits in many packs.
std::string BankKey(std::string_view member, std::span<const unsigned char> hd, std::span<const unsigned char> bd) {
    std::string stem;
    for (const char c : member.substr(0, std::min(member.rfind('.'), member.size()))) {
        const bool kept = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        stem += kept ? c : (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : '_';
    }
    Bytes both(hd.begin(), hd.end());
    both.insert(both.end(), bd.begin(), bd.end());
    return std::format("sound/banks/{}-{:016x}.hd", stem.empty() ? "unnamed" : stem, Fnv1a(both));
}

struct Publishing {
    const fs::path                    &data;
    std::map<std::string, std::string> banks; // by key, what each was published as
};

// A pack's load lists, each member they load naming what it was published as. `pack` is the pack's path as a .snd, under whose name its
// sequences are published. A .snd keeps every list, with its .cfg's settings; any other pack holds other text too, so only its lists that
// load something are kept.
Json PackLists(Publishing &publishing, const std::vector<Member> &members, const std::string &pack, bool every_list) {
    std::map<std::string, std::string> sequences; // by member, lower case
    Json                               lists = Json::array();
    for (const Member &list : members) {
        if (!EndsFolded(list.name, ".txt")) {
            continue;
        }
        Json loads = Json::array();
        for (const Load &load : ReadLoadList(AsText(list.bytes))) {
            // The game skips a member that's missing or empty, as the dummy banks some packs carry are.
            const Member *source = Find(members, load.member);
            if (source == nullptr || source->bytes.empty()) {
                continue;
            }
            Json entry = Json{
                {"member", load.member                },
                {"slot",   std::string(1, load.slot)},
            };
            if (load.bank) {
                const Member *samples = Find(members, load.member.substr(0, 7) + "bd");
                if (samples == nullptr || samples->bytes.empty()) {
                    continue;
                }
                const std::string key = BankKey(load.member, source->bytes, samples->bytes);
                auto              published = publishing.banks.find(key);
                if (published == publishing.banks.end()) {
                    published = publishing.banks.emplace(key, PublishBank(publishing.data, key, source->bytes, samples->bytes)).first;
                }
                entry["bank"] = published->second;
            } else {
                const std::string name = Lower(load.member);
                auto              published = sequences.find(name);
                if (published == sequences.end()) {
                    published = sequences.emplace(name, PublishSequence(publishing.data, pack + "/" + name, source->bytes)).first;
                }
                entry["sequence"] = published->second;
            }
            loads.push_back(std::move(entry));
        }
        Json              config = nullptr;
        const std::string stem = list.name.substr(0, list.name.find('.'));
        if (const Member *settings = Find(members, stem + ".cfg")) {
            config = ReadConfig(AsText(settings->bytes));
        }
        if (!every_list && loads.empty()) {
            continue;
        }
        lists.push_back(Json{
            {"name",   list.name       },
            {"config", std::move(config)},
            {"load",   std::move(loads)},
        });
    }
    return lists;
}

// ---- The volume tables ----

// A table's values, as CSound's table readers take them: past the first line, which is a header, separated by whitespace, commas and
// semicolons.
std::vector<std::string_view> TableValues(std::string_view text) {
    constexpr std::string_view    kBetween = " ;,\t\n\r";
    std::vector<std::string_view> values;
    std::size_t                   at = text.find_first_of("\n\r");
    while ((at = text.find_first_not_of(kBetween, at)) != std::string_view::npos) {
        const std::size_t end = std::min(text.find_first_of(kBetween, at), text.size());
        values.push_back(text.substr(at, end - at));
        at = end;
    }
    return values;
}

// The integer a value starts with, or 0, as the game's atoi gives it for the tables' values.
int Number(std::string_view value) {
    int number = 0;
    if (std::from_chars(value.data(), value.data() + value.size(), number).ec != std::errc{}) {
        return 0;
    }
    return number;
}

// sqtbl.txt as CSound::LoadSqInf reads it: a sequence's name (nine characters at most, as MIDI_SEQUENCE keeps it) and its volume, 400 rows at
// most.
Json SequenceVolumes(std::string_view text) {
    const std::vector<std::string_view> values = TableValues(text);
    Json                                rows = Json::array();
    for (std::size_t i = 0; i + 1 < values.size() && rows.size() < 400; i += 2) {
        rows.push_back(Json{
            {"name",   std::string(values[i].substr(0, 9))},
            {"volume", Number(values[i + 1])              },
        });
    }
    return rows;
}

// setbl.txt as CSound::LoadSeInf reads it: an effect's bank, program and volume, each the number in a value's first four characters, 3,000
// rows at most.
Json EffectVolumes(std::string_view text) {
    const std::vector<std::string_view> values = TableValues(text);
    const auto                          first_four = [](std::string_view value) { return Number(value.substr(0, 4)); };
    Json                                rows = Json::array();
    for (std::size_t i = 0; i + 2 < values.size() && rows.size() < 3000; i += 3) {
        rows.push_back(Json{
            {"bank",    first_four(values[i])    },
            {"program", first_four(values[i + 1])},
            {"volume",  first_four(values[i + 2])},
        });
    }
    return rows;
}

void PublishTable(const fs::path &tables, std::string_view name, std::string_view kind, Json (*read)(std::string_view)) {
    const fs::path source = tables / std::format("{}.txt", name);
    std::error_code error;
    if (!fs::is_regular_file(source, error)) {
        return;
    }
    Json document = Document(kind);
    document["rows"] = read(AsText(ReadWhole(source)));
    PublishDocument(tables / std::format("{}.json", name), document);
}

// Whether a pack's members include a bank or a sequence, as the title's and the opening's .pak hold their sound beside their pictures.
bool HoldsSound(const std::vector<Member> &members) {
    return std::ranges::any_of(members, [](const Member &member) { return EndsFolded(member.name, ".hd") || EndsFolded(member.name, ".sq"); });
}

struct Pack {
    fs::path      relative;
    std::uint64_t size = 0;
};

// Every .snd and .pak in the data, outside normalized/ (the raw stage's fixed copies, which the game reaches by their own names), in path
// order.
std::vector<Pack> FindPacks(const fs::path &data) {
    std::vector<Pack> packs;
    std::error_code   error;
    for (fs::recursive_directory_iterator it(data, error), end; !error && it != end; it.increment(error)) {
        const fs::path relative = it->path().lexically_relative(data);
        if (it.depth() == 0 && relative == "normalized") {
            it.disable_recursion_pending();
            continue;
        }
        std::error_code   kind;
        const std::string extension = Text(relative.extension());
        if (it->is_regular_file(kind) && (SameFolded(extension, ".snd") || SameFolded(extension, ".pak"))) {
            packs.push_back({relative, it->file_size(kind)});
        }
    }
    if (error) {
        Fail("can't list {}: {}", Text(data), error.message());
    }
    std::ranges::sort(packs, {}, &Pack::relative);
    return packs;
}

} // namespace

std::size_t PublishSound(const fs::path &data, const Report &report) {
    const std::vector<Pack> packs = FindPacks(data);
    RawProgress             progress{.total_bytes = 0, .total_files = packs.size()};
    for (const Pack &pack : packs) {
        progress.total_bytes += pack.size;
    }

    Publishing  publishing{.data = data, .banks = {}};
    std::size_t published = 0;
    for (const Pack &pack : packs) {
        if (!report.progress(progress)) {
            Fail("stopped while publishing the sound");
        }
        progress.files++;
        progress.bytes += pack.size;

        const bool          snd = SameFolded(Text(pack.relative.extension()), ".snd");
        std::vector<Member> members;
        try {
            members = ReadPack(ReadWhole(data / pack.relative));
        } catch (const Failure &) {
            // A .pak that can't be read or isn't a pack has no sound the game could use; a .snd must be one.
            if (snd) {
                throw;
            }
            continue;
        }
        if (!snd && !HoldsSound(members)) {
            continue;
        }
        // A .pak's sequences are published where a .snd's of its name would be: title.pak's beside title.sound.json.
        fs::path as_snd = pack.relative;
        as_snd.replace_extension(".snd");
        Json document = Document("sound_pack");
        document["lists"] = PackLists(publishing, members, Text(as_snd), snd);
        if (!snd && document["lists"].empty()) {
            continue;
        }
        fs::path target = pack.relative;
        target.replace_extension(".sound.json");
        PublishDocument(data / target, document);
        published++;
    }
    report.progress(progress);

    const fs::path tables = data / "sound" / "tbl";
    PublishTable(tables, "sqtbl", "sequence_volumes", SequenceVolumes);
    PublishTable(tables, "setbl", "effect_volumes", EffectVolumes);
    report.say(std::format("published {} sound packs sharing {} banks", published, publishing.banks.size()));
    return published;
}

} // namespace noktus::convert
