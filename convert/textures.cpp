#include "textures.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cstring>
#include <exception>
#include <format>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "bytes.hpp"
#include "index.hpp"
#include "ktx2.hpp"
#include "pictures.hpp"
#include "texture_names.hpp"
#include "texture_plan.hpp"

namespace noktus::convert {

namespace fs = std::filesystem;

// Keys sorted, as the documents have always had them.
using Json = nlohmann::json;

namespace {

bool Starts(View bytes, std::string_view magic) {
    return bytes.size() >= magic.size() && std::memcmp(bytes.data(), magic.data(), magic.size()) == 0;
}

constexpr std::string_view kTim2 = "TIM2";
constexpr std::string_view kImg("IMG\0", 4);
constexpr std::string_view kIm2("IM2\0", 4);
constexpr std::string_view kIm3("IM3\0", 4);

bool StartsBank(View bytes) {
    return Starts(bytes, kImg) || Starts(bytes, kIm2) || Starts(bytes, kIm3);
}

// A file name's extension as a path library gives it: after its last dot, none for a name that only starts with one.
std::string_view Extension(std::string_view key) {
    const std::string_view name = key.substr(key.rfind('/') + 1);
    const std::size_t      dot = name.rfind('.');
    return dot == std::string_view::npos || dot == 0 ? std::string_view() : name.substr(dot + 1);
}

// A file name's stem, likewise: before its last dot.
std::string Stem(std::string_view key) {
    const std::string_view name = key.substr(key.rfind('/') + 1);
    const std::size_t      dot = name.rfind('.');
    return std::string(dot == std::string_view::npos || dot == 0 || name == ".." ? name : name.substr(0, dot));
}

// ---- What a source holds ----

/** Its levels under a palette: its own, named for the picture, or one a script copies in, named for the picture it's from. */
struct Variant {
    std::string              palette_source;
    std::vector<std::string> levels; // each level's raster, by the name it was first given
};

/** A picture of a source, or a bank's script. */
struct Item {
    bool                 script = false;
    std::string          name;
    Json                 commands; // a script's
    std::size_t          header = 0; // which of the bank's entries it's from: a TIM2 file's pictures share one
    int                  width = 0;
    int                  height = 0;
    int                  source_bpp = 0;
    std::int64_t         block = 0;
    std::uint64_t        clamp = 0;
    std::vector<Variant> variants;
};

struct Source {
    std::string       key;
    std::string       kind;
    std::vector<Item> items;
    bool              loose = false; // a file of its own, not inside another
};

/** An indexed picture, which a script may give another's palette. */
struct Recolourable {
    std::size_t source = 0;
    std::size_t item = 0;
    std::size_t levels = 0;
    std::string key;
    std::string name;
    std::string document; // what its rasters are first named for
    Bytes       palette;
};

/** A script's animation: the picture `to`, in the bank `container`, is shown in `from`'s palette. */
struct Pair {
    std::string container;
    std::string from;
    std::string to;
    auto        operator<=>(const Pair &) const = default;
};

struct Raster {
    std::string name;   // as first named, which the documents say until the names are planned
    std::string source; // the source's key
};

/** What one of the data's files holds. */
struct Found {
    std::vector<Source>                sources;
    std::vector<Recolourable>          recolourable;
    std::vector<Pair>                  pairs;
    std::vector<Raster>                rasters;
    std::map<std::string, std::size_t> counts; // rasters first named for each document
};

/** A raster in another palette, and its levels' first names. */
struct Recolour {
    Bytes                    palette;
    std::vector<std::string> names;
};

using Recolours = std::map<std::pair<std::string, std::size_t>, std::vector<Recolour>>; // by source key and item

/** The second pass's: where each raster goes, and writing it. */
struct Painting {
    const fs::path                           &data;
    const std::map<std::string, std::string> &names; // first name to published (a .png, which is published .ktx2)
    const Recolours                          &recolours;
    mutable std::atomic<std::size_t>          painted = 0;

    void Paint(const std::string &first, const Image::Level &level, View palette) const {
        const auto name = names.find(first);
        if (name == names.end()) {
            Fail("a picture the plan didn't name: {}", first);
        }
        const Bytes rgba = Colours(level, palette);
        const fs::path path = data / fs::path(name->second.substr(0, name->second.size() - 4) + ".ktx2");
        WriteWhole(path, Ktx2(static_cast<std::uint32_t>(level.width), static_cast<std::uint32_t>(level.height), rgba));
        painted++;
    }

    void Recolour(const std::string &key, std::size_t item, const Image &image) const {
        const auto found = recolours.find({key, item});
        if (found == recolours.end()) {
            return;
        }
        for (const struct Recolour &recolour : found->second) {
            for (std::size_t i = 0; i < image.levels.size(); i++) {
                Paint(recolour.names.at(i), image.levels[i], recolour.palette);
            }
        }
    }
};

// ---- Scripts ----

std::string_view Trimmed(std::string_view text) {
    constexpr std::string_view kSpace = " \t\n\f\r";
    const std::size_t          first = text.find_first_not_of(kSpace);
    if (first == std::string_view::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(kSpace) - first + 1);
}

// A whole integer, signed or not, in `base`; none for anything else.
std::optional<std::int64_t> Integer(std::string_view text, int base) {
    bool negative = false;
    if (!text.empty() && (text[0] == '+' || text[0] == '-')) {
        negative = text[0] == '-';
        text.remove_prefix(1);
    }
    std::uint64_t magnitude = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), magnitude, base);
    if (text.empty() || text[0] == '+' || text[0] == '-' || error != std::errc{} || end != text.data() + text.size()) {
        return std::nullopt;
    }
    if (magnitude > std::uint64_t(INT64_MAX) + (negative ? 1 : 0)) {
        return std::nullopt;
    }
    return negative ? static_cast<std::int64_t>(0 - magnitude) : static_cast<std::int64_t>(magnitude);
}

std::optional<double> Real(std::string_view text) {
    if (!text.empty() && text[0] == '+') {
        text.remove_prefix(1);
        if (!text.empty() && (text[0] == '+' || text[0] == '-')) {
            return std::nullopt;
        }
    }
    double value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (text.empty() || error != std::errc{} || end != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

// A bank's script: statements to ';', each a command and its arguments after the first space, separated by commas: a quoted text, a number
// with a point, or a whole number (hex after 0x). Lines starting // are comments.
Json ReadScript(View raw) {
    std::size_t end = raw.size();
    while (end > 0 && raw[end - 1] == 0) {
        end--;
    }
    const std::string_view text(reinterpret_cast<const char *>(raw.data()), end);
    Json                   statements = Json::array();
    for (std::size_t at = 0; at <= text.size();) {
        const std::size_t      stop = std::min(text.find(';', at), text.size());
        const std::string_view statement = Trimmed(text.substr(at, stop - at));
        at = stop + 1;
        if (statement.empty() || statement.starts_with("//")) {
            continue;
        }
        const std::size_t      split = std::min(statement.find(' '), statement.size());
        const std::string_view command = statement.substr(0, split);
        const std::string_view arguments = split < statement.size() ? statement.substr(split + 1) : std::string_view();
        if (!std::ranges::all_of(command, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; })) {
            Fail("a picture bank's script has a command that isn't a word: {}", command);
        }
        Json args = Json::array();
        for (std::size_t from = 0; !arguments.empty() && from <= arguments.size();) {
            const std::size_t      comma = std::min(arguments.find(',', from), arguments.size());
            const std::string_view value = Trimmed(arguments.substr(from, comma - from));
            from = comma + 1;
            if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
                const std::string_view inside = value.substr(1, value.size() - 2);
                args.push_back({{"text", Encoded(View(reinterpret_cast<const unsigned char *>(inside.data()), inside.size()))}});
                continue;
            }
            if (value.size() == 1 && value.front() == '"') {
                Fail("a picture bank's script has a lone quote");
            }
            if (value.find('.') != std::string_view::npos) {
                const std::optional<double> number = Real(value);
                if (!number) {
                    Fail("a picture bank's script has an argument that isn't a number: {}", value);
                }
                args.push_back({{"number", *number}});
                continue;
            }
            const std::optional<std::int64_t> number = value.starts_with("0x") ? Integer(value.substr(2), 16) : Integer(value, 10);
            if (!number) {
                Fail("a picture bank's script has an argument that isn't a number: {}", value);
            }
            args.push_back({{"number", *number}});
        }
        statements.push_back({{"command", std::string(command)}, {"args", std::move(args)}});
    }
    return statements;
}

// The animations a script sets up: from SRC_TEX's picture to DEST_TEX's, at each TEX_ANIME_DATA_END.
void ReadPairs(const std::string &container, const Json &script, std::vector<Pair> &pairs) {
    std::optional<std::string> from;
    std::optional<std::string> to;
    const auto                 first_text = [](const Json &statement) -> std::optional<std::string> {
        const Json &args = statement["args"];
        if (args.empty() || !args[0].contains("text")) {
            return std::nullopt;
        }
        return args[0]["text"].get<std::string>();
    };
    for (const Json &statement : script) {
        const std::string command = statement["command"].get<std::string>();
        if (command == "SRC_TEX") {
            from = first_text(statement);
        } else if (command == "DEST_TEX") {
            to = first_text(statement);
        } else if (command == "TEX_ANIME_DATA_END") {
            if (from && to) {
                pairs.push_back({container, *from, *to});
            }
            from.reset();
            to.reset();
        }
    }
}

// ---- Packs ----

struct Member {
    std::string name;
    std::size_t start = 0;
    std::size_t size = 0;
};

// The game's scripts start so, and most of them would pass for a pack too (226 of the PAL disc's 289). Kazarov's converter also checked a
// script's code decodes before ruling it out as a pack; this doesn't, which only matters to a script that's broken and holds a picture, and
// none of the disc's holds even a picture's magic.
bool Script(View bytes) {
    return Starts(bytes, std::string_view("SB2\0", 4)) || Starts(bytes, std::string_view("STB\0", 4));
}

// A pack's members, or none if the bytes aren't a pack: every entry's name printable and without slashes, every member inside, and an
// empty-named entry, whole, at the end. Stricter than the game's own reading, as it must be to tell a pack from any other file.
std::optional<std::vector<Member>> PackMembers(View bytes) {
    constexpr std::size_t kEntry = 76; // the 64-byte name, then where the member starts, its size, and where the next entry starts
    if (bytes.size() < kEntry || Script(bytes)) {
        return std::nullopt;
    }
    std::vector<Member>   members;
    std::set<std::size_t> visited;
    for (std::size_t at = 0; visited.insert(at).second && members.size() < 16384;) {
        if (bytes.size() - at < kEntry) {
            return std::nullopt;
        }
        const View        entry = bytes.subspan(at, kEntry);
        const std::size_t name_end = static_cast<std::size_t>(std::find(entry.data(), entry.data() + 64, 0) - entry.data());
        if (name_end == 0) {
            return members.empty() ? std::nullopt : std::optional(std::move(members));
        }
        const View name = entry.first(name_end);
        if (name_end == 64 || std::ranges::any_of(name, [](unsigned char c) { return c < 32 || c == '/' || c == '\\'; })) {
            return std::nullopt;
        }
        const std::size_t start = Word(entry, 64);
        const std::size_t size = Word(entry, 68);
        const std::size_t next = Word(entry, 72);
        if (start < kEntry || at + start + size > bytes.size() || next < kEntry) {
            return std::nullopt;
        }
        members.push_back({Encoded(name), at + start, size});
        at += next;
        if (at > bytes.size()) {
            return std::nullopt;
        }
    }
    return std::nullopt;
}

// ---- Reading a file ----

/** How a bank entry's pictures are kept. */
struct Placing {
    std::int64_t  block = 0;
    std::uint64_t clamp = 0;
    std::size_t   header = 0;
};

class Scan {
public:
    /** Plans when `painting` is null; otherwise writes each picture too. */
    explicit Scan(const Painting *painting) : painting_(painting) {}

    Found found;

    /** Returns whether the bytes were a picture source, which nothing else is read in. */
    bool Read(View bytes, const std::string &key, int depth) {
        if (depth > 8) {
            Fail("containers nested deeper than 8 at {}", key);
        }
        if (StartsBank(bytes)) {
            ReadBankFile(bytes, key, depth == 0);
            return true;
        }
        if (Starts(bytes, kTim2)) {
            std::vector<Image> images = ReadTim2(bytes, false, false, painting_ != nullptr);
            found.sources.push_back({key, "tm2", {}, depth == 0});
            Pictures(key, Stem(key), std::move(images), {});
            return true;
        }
        if (const std::optional<std::vector<Member>> members = PackMembers(bytes)) {
            ReadPack(bytes, *members, key, depth);
            return false;
        }
        Search(bytes, key, depth);
        return false;
    }

private:
    void ReadBankFile(View bytes, const std::string &key, bool loose) {
        Bank bank;
        try {
            bank = ReadBank(bytes);
        } catch (const Failure &) {
            std::optional<std::pair<std::string, std::vector<Image>>> wrapped;
            if (Starts(bytes, kImg)) {
                wrapped = ReadWrappedPicture(bytes);
            }
            if (!wrapped) {
                throw;
            }
            found.sources.push_back({key, "img", {}, loose});
            Pictures(key, wrapped->first, std::move(wrapped->second), {});
            return;
        }
        if (bank.kind == "img3") {
            // IM3's pictures in the order of their groups, as the game's loader takes them; a script stays where it is.
            std::vector<BankEntry> &entries = bank.entries;
            for (std::size_t a = 0; a < entries.size(); a++) {
                for (std::size_t b = a + 1; b < entries.size(); b++) {
                    if (entries[a].block > entries[b].block && !entries[b].name.starts_with('#')) {
                        std::swap(entries[a], entries[b]);
                    }
                }
            }
        }
        found.sources.push_back({key, bank.kind, {}, loose});
        for (std::size_t ordinal = 0; ordinal < bank.entries.size(); ordinal++) {
            const BankEntry &entry = bank.entries[ordinal];
            if (entry.name.starts_with('#')) {
                if (entry.offset > bytes.size() || entry.size > bytes.size() - entry.offset) {
                    Fail("a script in {} lies past its end", key);
                }
                Json script = ReadScript(bytes.subspan(entry.offset, entry.size));
                ReadPairs(key, script, found.pairs);
                found.sources.back().items.push_back({.script = true, .name = entry.name, .commands = std::move(script), .variants = {}});
                continue;
            }
            std::vector<Image> images = ReadTim2(bytes.subspan(entry.offset), entry.swizzled, entry.no_image, painting_ != nullptr);
            Pictures(key, entry.name, std::move(images), {entry.block, entry.clamp, ordinal});
        }
    }

    void ReadPack(View bytes, const std::vector<Member> &members, const std::string &key, int depth) {
        // Where a pack has an empty member, its pictures are named for where they lie in it rather than for the members they're in. A pack
        // inside such a pack goes on counting from the outer one.
        std::optional<std::pair<std::string, std::size_t>> origin;
        if (const auto moved = moved_.find(key); moved != moved_.end()) {
            origin = moved->second;
        } else if (std::ranges::any_of(members, [](const Member &member) { return member.size == 0; })) {
            origin = std::pair{key, std::size_t{0}};
        }
        std::set<std::string> named;
        for (std::size_t ordinal = 0; ordinal < members.size(); ordinal++) {
            const Member     &member = members[ordinal];
            const std::string child =
                named.insert(member.name).second ? key + "/" + member.name : std::format("{}/{}#entry:{}", key, member.name, ordinal);
            if (member.size == 0) {
                continue;
            }
            if (origin) {
                moved_[child] = {origin->first, origin->second + member.start};
            }
            Read(bytes.subspan(member.start, member.size), child, depth + 1);
        }
    }

    // Any other file may hold banks and TIM2 files anywhere in it: each one whole is a source of its own, named for where it starts.
    void Search(View bytes, const std::string &key, int depth) {
        for (std::size_t position = 0; position + 4 <= bytes.size();) {
            std::size_t at = position;
            while (at + 4 <= bytes.size() && !((bytes[at] == 'T' || bytes[at] == 'I') && (Starts(bytes.subspan(at), kTim2) || StartsBank(bytes.subspan(at))))) {
                at++;
            }
            if (at + 4 > bytes.size()) {
                break;
            }
            const View  candidate = bytes.subspan(at);
            std::size_t size = 0;
            try {
                size = Starts(candidate, kTim2) ? Tim2Extent(candidate) : BankExtent(candidate);
            } catch (const Failure &) {
                size = 0; // only looked like one
            }
            if (size > 0) {
                const std::string child = std::format("{}#offset:{}", key, at);
                if (const auto moved = moved_.find(key); moved != moved_.end()) {
                    const auto [parent, offset] = moved->second;
                    moved_[child] = {parent, offset + at};
                }
                if (Read(candidate.first(size), child, depth + 1)) {
                    position = at + size;
                    continue;
                }
            }
            position = at + 4;
        }
    }

    // The next raster named for a document: its name with _<n>.png.
    std::string NextRaster(const std::string &document) {
        if (!document.ends_with(".json")) {
            Fail("a texture document's name doesn't end .json: {}", document);
        }
        return std::format("{}_{}.png", std::string_view(document).substr(0, document.size() - 5), found.counts[document]++);
    }

    void Pictures(const std::string &key, const std::string &name, std::vector<Image> images, const Placing &placing) {
        const std::size_t source_index = found.sources.size() - 1;
        const std::string logical = SourceDocument(key);
        const auto        moved = moved_.find(key);
        const std::string document =
            moved == moved_.end() ? logical : SourceDocument(std::format("{}#offset:{}", moved->second.first, moved->second.second));
        for (Image &image : images) {
            Item item{.name = name,
                      .commands = {},
                      .header = placing.header,
                      .width = image.width,
                      .height = image.height,
                      .source_bpp = image.source_bpp,
                      .block = placing.block,
                      .clamp = placing.clamp,
                      .variants = {}};
            Variant own{.palette_source = name, .levels = {}};
            for (const Image::Level &level : image.levels) {
                std::string raster = NextRaster(document);
                found.rasters.push_back({raster, key});
                if (painting_ != nullptr) {
                    painting_->Paint(raster, level, image.palette);
                }
                own.levels.push_back(std::move(raster));
            }
            item.variants.push_back(std::move(own));
            Source           &source = found.sources.back();
            const std::size_t item_index = source.items.size();
            if (!image.palette.empty()) {
                if (painting_ != nullptr) {
                    painting_->Recolour(key, item_index, image);
                }
                found.recolourable.push_back({source_index, item_index, image.levels.size(), key, name, document, std::move(image.palette)});
            }
            source.items.push_back(std::move(item));
        }
    }

    const Painting                                              *painting_;
    std::map<std::string, std::pair<std::string, std::size_t>> moved_; // a source in a pack with an empty member: that pack's root, and where it lies
};

// ---- The data's files ----

struct File {
    std::string   key;
    fs::path      path;
    std::uintmax_t size = 0;
};

// Every file the stage reads: all of the data's but what a conversion published into it, its textures and models, so that a second run
// reads only what the first did.
std::vector<File> Files(const fs::path &data) {
    std::vector<File> files;
    std::error_code   error;
    for (fs::recursive_directory_iterator it(data, error), end; !error && it != end; it.increment(error)) {
        const std::string name = Lower(Text(it->path().filename()));
        std::error_code   kind;
        if (it->is_directory(kind)) {
            if ((it.depth() == 0 && (name == "textures" || name == "motions")) || name.ends_with(".assets")) {
                it.disable_recursion_pending();
            }
            continue;
        }
        if (!it->is_regular_file(kind)) {
            continue;
        }
        // The conversion's own outputs, and a root manifest.txt, which Kazarov leaves out too.
        if (name.ends_with(".gltf") || name.ends_with(".gltf.bin") || name.ends_with(".game.json") || name.ends_with(".profile.json") ||
            (it.depth() == 0 && (name == "models.json" || name == "model_meshes.json" || name == "models.stripped" || name == "manifest.txt" ||
                                  name == "motion_records.bin"))) {
            continue;
        }
        files.push_back({Text(it->path().lexically_relative(data)), it->path(), it->file_size(kind)});
    }
    if (error) {
        Fail("can't list {}: {}", Text(data), error.message());
    }
    std::ranges::sort(files, {}, &File::key);
    return files;
}

// The sound's files, which the sound stage reads and nothing here should: its packs, banks, sequences and recordings by their extension, a
// bank's or sequence's settings beside it, and the few the sound engine reads whole.
bool SoundFile(const std::string &key, const std::set<std::string> &keys) {
    const std::string lower = Lower(key);
    if (lower == "sound/sound.dat" || lower == "sound/sound.hd3" || lower == "snd2/rev.bin" || lower == "snd2/map_index.txt") {
        return true;
    }
    const std::string_view last = std::string_view(lower).substr(lower.rfind('.') + 1);
    if (last == "snd" || last == "hd" || last == "bd" || last == "sq" || last == "mid" || last == "wav" || last == "pss") {
        return true;
    }
    const std::string_view extension = Extension(key);
    if (extension != "cfg" && extension != "vol") {
        return false;
    }
    const std::string stem = key.substr(0, key.size() - extension.size());
    return keys.contains(stem + "hd") || keys.contains(stem + "sq") || keys.contains(stem + "mid");
}

// ---- Putting the files' findings together ----

struct Plan {
    std::vector<Source>                sources;
    std::vector<Recolourable>          recolourable;
    std::vector<Pair>                  pairs;
    std::map<std::string, std::string> rasters; // first name to its source's key, in name order
    std::map<std::string, std::size_t> counts;
};

void Merge(Plan &plan, Found &found) {
    const std::size_t base = plan.sources.size();
    for (Source &source : found.sources) {
        plan.sources.push_back(std::move(source));
    }
    for (Recolourable &recolourable : found.recolourable) {
        recolourable.source += base;
        plan.recolourable.push_back(std::move(recolourable));
    }
    plan.pairs.insert(plan.pairs.end(), found.pairs.begin(), found.pairs.end());
    for (const auto &[document, count] : found.counts) {
        if (!plan.counts.emplace(document, count).second) {
            Fail("two files' pictures would be named for one document, {}", document);
        }
    }
    for (Raster &raster : found.rasters) {
        plan.rasters.emplace(std::move(raster.name), std::move(raster.source));
    }
}

// The palettes scripts swap in, baked as variants of the pictures they're swapped into. A script names pictures, which are looked for in its
// own bank first, then among its pack's other members, then anywhere, so long as one source alone has a picture of that name. A picture
// animated in a chain (a to b, b to c) takes every palette before it in the chain.
Recolours BakeVariants(Plan &plan, const std::set<std::string> &keys) {
    if (plan.pairs.empty()) {
        return {};
    }
    std::map<std::pair<std::string, std::string>, std::vector<std::size_t>> by_source;
    std::map<std::string, std::vector<std::size_t>>                         by_name;
    for (std::size_t i = 0; i < plan.recolourable.size(); i++) {
        by_source[{plan.recolourable[i].key, plan.recolourable[i].name}].push_back(i);
        by_name[plan.recolourable[i].name].push_back(i);
    }
    const auto one_source = [&](const std::vector<std::size_t> &found) {
        std::set<std::string_view> sources;
        for (const std::size_t i : found) {
            sources.insert(plan.recolourable[i].key);
        }
        return sources.size() == 1;
    };
    const auto resolve = [&](const std::string &container, const std::string &name) -> std::vector<std::size_t> {
        if (const auto local = by_source.find({container, name}); local != by_source.end()) {
            return local->second;
        }
        const auto                     named = by_name.find(name);
        const std::vector<std::size_t> everywhere = named == by_name.end() ? std::vector<std::size_t>() : named->second;
        // Inside one of the data's files: the pack's other members first.
        if (const std::size_t slash = container.rfind('/'); slash != std::string::npos) {
            const std::string parent = container.substr(0, slash);
            bool              inside = false;
            for (std::string ancestor = parent;;) {
                if (keys.contains(ancestor)) {
                    inside = true;
                    break;
                }
                const std::size_t up = ancestor.rfind('/');
                if (up == std::string::npos) {
                    break;
                }
                ancestor.resize(up);
            }
            if (inside) {
                std::vector<std::size_t> siblings;
                for (const std::size_t i : everywhere) {
                    if (plan.recolourable[i].key.starts_with(parent + "/")) {
                        siblings.push_back(i);
                    }
                }
                if (one_source(siblings)) {
                    return siblings;
                }
            }
        }
        return one_source(everywhere) ? everywhere : std::vector<std::size_t>();
    };

    const std::set<Pair>                                              pairs(plan.pairs.begin(), plan.pairs.end());
    std::map<std::pair<std::string, std::string>, std::set<std::string>> palettes; // each picture's, by its bank and name
    for (const Pair &pair : pairs) {
        palettes[{pair.container, pair.from}].insert(pair.from);
        palettes[{pair.container, pair.to}].insert(pair.to);
    }
    for (bool changed = true; changed;) {
        changed = false;
        for (const Pair &pair : pairs) {
            const std::set<std::string> inherited = palettes[{pair.container, pair.from}];
            std::set<std::string>      &into = palettes[{pair.container, pair.to}];
            const std::size_t           before = into.size();
            into.insert(inherited.begin(), inherited.end());
            changed = changed || into.size() != before;
        }
    }

    struct Request {
        std::size_t from;
        std::size_t to;
        std::string origin;
    };
    std::vector<Request> requests;
    for (const auto &[picture, origins] : palettes) {
        const std::vector<std::size_t> targets = resolve(picture.first, picture.second);
        for (const std::string &origin : origins) {
            if (origin == picture.second) {
                continue;
            }
            const std::vector<std::size_t> from = resolve(picture.first, origin);
            if (from.empty()) {
                continue;
            }
            for (const std::size_t target : targets) {
                requests.push_back({from.front(), target, origin});
            }
        }
    }

    Recolours recolours;
    for (const Request &request : requests) {
        const Recolourable &to = plan.recolourable[request.to];
        Item               &item = plan.sources[to.source].items[to.item];
        if (std::ranges::any_of(item.variants, [&](const Variant &variant) { return variant.palette_source == request.origin; })) {
            continue;
        }
        Variant  variant{.palette_source = request.origin, .levels = {}};
        Recolour recolour{.palette = plan.recolourable[request.from].palette, .names = {}};
        for (std::size_t level = 0; level < to.levels; level++) {
            std::string name = std::format("{}_{}.png", std::string_view(to.document).substr(0, to.document.size() - 5), plan.counts[to.document]++);
            plan.rasters.emplace(name, to.key);
            variant.levels.push_back(name);
            recolour.names.push_back(std::move(name));
        }
        item.variants.push_back(std::move(variant));
        recolours[{to.key, to.item}].push_back(std::move(recolour));
    }
    return recolours;
}

// ---- Names ----

struct Layout {
    std::map<std::string, std::string> documents; // by source key
    std::map<std::string, std::string> rasters;   // by first name: the published .png's name, published as .ktx2
};

Layout PlanNames(const Plan &plan) {
    Layout                layout;
    std::set<std::string> used;
    // Files of their own first, so that each keeps the name the game finds it by; then everything inside another, by key.
    const auto nested = [](const std::string &key) {
        const std::string_view parents = std::string_view(key).substr(0, key.rfind('/') == std::string::npos ? 0 : key.rfind('/'));
        return parents.find('.') != std::string_view::npos || key.find('#') != std::string::npos;
    };
    std::vector<const Source *> order;
    for (const Source &source : plan.sources) {
        order.push_back(&source);
    }
    std::ranges::sort(order, [&](const Source *a, const Source *b) {
        return std::pair(nested(a->key), std::string_view(a->key)) < std::pair(nested(b->key), std::string_view(b->key));
    });
    for (const Source *source : order) {
        const std::string document = Reserve(DocumentPath(source->key), source->key, used);
        if (source->loose && document != "textures/" + SourceDocument(source->key)) {
            Fail("a texture outside any pack can't keep its name: {} would be {}", source->key, document);
        }
        if (!layout.documents.emplace(source->key, document).second) {
            Fail("two texture sources named {}", source->key);
        }
    }

    // A character's pictures are named for it, numbered in the folder its document is in.
    std::map<std::string, std::size_t> counts;
    std::map<std::string, std::string> owners;
    std::set<std::string>              owner_names;
    for (const auto &[first, key] : plan.rasters) {
        std::vector<std::string_view> parts;
        for (std::size_t at = 0;;) {
            const std::size_t slash = key.find('/', at);
            parts.push_back(std::string_view(key).substr(at, slash == std::string::npos ? std::string::npos : slash - at));
            if (slash == std::string::npos) {
                break;
            }
            at = slash + 1;
        }
        std::optional<std::size_t> owner_at;
        for (std::size_t i = 0; i < parts.size(); i++) {
            const std::string base = Lower(parts[i].substr(0, parts[i].find('#')));
            if (base.ends_with(".chr") || base.ends_with(".chr_")) {
                owner_at = i;
            }
        }
        std::string candidate;
        if (owner_at) {
            const std::string_view part = parts[*owner_at];
            const std::string      owner = SafeComponent(part.substr(0, part.find('#')));
            const std::string      base = DocumentPath(key);
            const std::string      folder = base.substr(0, base.rfind('/'));
            const std::string_view raw_owner = part.substr(0, part.find("#offset:"));
            std::string            identity;
            for (std::size_t i = 0; i < *owner_at; i++) {
                identity += (i == 0 ? "" : "/") + std::string(parts[i]);
            }
            identity += std::format("/{}@{}", raw_owner, folder);
            auto stem = owners.find(identity);
            if (stem == owners.end()) {
                const std::size_t entry = raw_owner.find("#entry:");
                const std::string marker = entry == std::string_view::npos ? "" : "-entry-" + SafeComponent(raw_owner.substr(entry + 7));
                const std::string name = std::format("{}/{}{}{}.png", folder, owner.substr(0, owner.rfind('.')), Lower(owner).ends_with(".chr_") ? "_" : "", marker);
                const std::string reserved = Reserve(name, identity, owner_names);
                stem = owners.emplace(identity, reserved.substr(0, reserved.size() - 4)).first;
            }
            candidate = std::format("{}_{}.png", stem->second, counts[stem->second]++);
        } else {
            const std::string own = SourceDocument(key);
            const std::string own_stem = own.substr(0, own.size() - 5);
            if (first.starts_with(own_stem)) {
                const std::string &document = layout.documents.at(key);
                candidate = document.substr(0, document.size() - 5) + first.substr(own_stem.size());
            } else {
                // Named for where it lies in a pack with an empty member: kept by that, as its own picture would be.
                std::string as_picture = first;
                for (std::size_t at; (at = as_picture.find(".png")) != std::string::npos;) {
                    as_picture.replace(at, 4, ".img");
                }
                candidate = DocumentPath(as_picture);
                for (std::size_t at; (at = candidate.find(".json")) != std::string::npos;) {
                    candidate.replace(at, 5, ".png");
                }
            }
        }
        layout.rasters.emplace(first, Reserve(candidate, first, used));
    }
    return layout;
}

// ---- Documents ----

// `asset`'s path from `document`'s folder.
std::string RelativePath(std::string_view document, std::string_view asset) {
    std::vector<std::string_view> folder;
    std::vector<std::string_view> parts;
    for (auto [text, into] : {std::pair{document, &folder}, std::pair{asset, &parts}}) {
        for (std::size_t at = 0;;) {
            const std::size_t slash = text.find('/', at);
            into->push_back(text.substr(at, slash == std::string_view::npos ? std::string_view::npos : slash - at));
            if (slash == std::string_view::npos) {
                break;
            }
            at = slash + 1;
        }
    }
    folder.pop_back();
    std::size_t common = 0;
    while (common < folder.size() && common < parts.size() && folder[common] == parts[common]) {
        common++;
    }
    std::string path;
    for (std::size_t i = common; i < folder.size(); i++) {
        path += "../";
    }
    for (std::size_t i = common; i < parts.size(); i++) {
        path += parts[i];
        path += i + 1 < parts.size() ? "/" : "";
    }
    return path;
}

Json Document(const Source &source, const std::string &published, const Layout &layout) {
    const auto levels = [&](const std::vector<std::string> &rasters) {
        Json list = Json::array();
        for (const std::string &raster : rasters) {
            const std::string png = RelativePath(published, layout.rasters.at(raster));
            list.push_back(png.substr(0, png.size() - 4) + ".ktx2");
        }
        return list;
    };
    std::set<std::int64_t>     groups;
    Json                       entries = Json::array();
    std::optional<std::size_t> header;
    for (const Item &item : source.items) {
        if (item.script) {
            entries.push_back({{"name", item.name}, {"script", item.commands}});
            header.reset();
            continue;
        }
        groups.insert(item.block);
        // A TIM2 file's pictures make one entry.
        if (header != item.header) {
            Json entry = {{"name", item.name}, {"pictures", Json::array()}};
            if (item.block != 0) {
                entry["block"] = item.block;
            }
            entries.push_back(std::move(entry));
            header = item.header;
        }
        const Variant &own = item.variants.front();
        Json           picture = Json::object();
        if (own.levels.empty()) {
            picture["canvas"] = {{"width", item.width}, {"height", item.height}}; // kept without texels: the size alone
        } else {
            picture["levels"] = levels(own.levels);
        }
        if (item.variants.size() > 1) {
            Json variants = Json::array();
            for (std::size_t i = 1; i < item.variants.size(); i++) {
                variants.push_back({{"selector", item.variants[i].palette_source}, {"levels", levels(item.variants[i].levels)}});
            }
            picture["variants"] = std::move(variants);
        }
        // How the game animates it: a colour picture by copying texels, an 8-bit one by its palette.
        switch (item.source_bpp) {
            case 24:
            case 32: break;
            case 4:
            case 16: picture["animation"] = "copy"; break;
            case 8: picture["animation"] = "copy_variant"; break;
            default: Fail("a picture of {} bits a texel can't animate", item.source_bpp);
        }
        Json sampler = Json::object();
        if ((item.clamp & 3) != 0) {
            sampler["wrap_u"] = "clamp";
        }
        if (((item.clamp >> 2) & 3) != 0) {
            sampler["wrap_v"] = "clamp";
        }
        if (!sampler.empty()) {
            picture["sampler"] = std::move(sampler);
        }
        entries.back()["pictures"].push_back(std::move(picture));
    }
    // Only an IM3 loads its pictures into groups.
    if (source.kind != "img3") {
        groups = {0};
    }
    return {{"schema_version", 3}, {"groups", groups}, {"entries", std::move(entries)}};
}

// ---- Running the passes ----

constexpr auto kReportEvery = std::chrono::milliseconds(100);

// The share of the stage's time each pass takes, by bytes read: the second, which packs every picture, nearly all of it.
constexpr std::uint64_t kPlanWeight = 1;
constexpr std::uint64_t kPaintWeight = 15;

struct Pass {
    Pass(const std::vector<File> &every, const std::set<std::string> &every_key, const Painting *paints)
        : files(every), keys(every_key), painting(paints), found(paints == nullptr ? every.size() : 0) {}

    const std::vector<File>       &files;
    const std::set<std::string>   &keys;
    const Painting                *painting;
    std::vector<Found>             found;
    std::vector<std::size_t>       order; // largest first, so the big ones don't finish last on one thread
    std::atomic<std::size_t>       next = 0;
    std::atomic<std::size_t>       done = 0;
    std::atomic<std::uint64_t>     bytes = 0;
    std::atomic<bool>              stop = false;
    std::mutex                     failure_lock;
    std::exception_ptr             failure;

    void ReadFile(std::size_t index) {
        const File &file = files[index];
        Scan        scan(painting);
        const bool  picture_file = SameFolded(Extension(file.key), "img") || SameFolded(Extension(file.key), "tm2");
        if (file.size == 0) {
            // An empty picture file still has a document, saying it has no pictures.
            if (picture_file) {
                scan.found.sources.push_back({file.key, "empty", {}, true});
            }
        } else if (!SoundFile(file.key, keys)) {
            if (file.size > (128u << 20)) {
                const std::string lower = Lower(file.key);
                if (lower != "sound/sound.dat" && !(lower.starts_with("movie/") && lower.ends_with(".pss"))) {
                    Fail("{} is too large to look for pictures in", file.key);
                }
            } else {
                const Bytes contents = ReadWhole(file.path);
                if (!scan.Read(contents, file.key, 0) && picture_file) {
                    Fail("{} isn't a picture in any of the game's formats", file.key);
                }
            }
        }
        if (painting == nullptr) {
            found[index] = std::move(scan.found);
        }
    }

    void Work() {
        try {
            for (std::size_t i; !stop && (i = next.fetch_add(1)) < order.size();) {
                const std::size_t index = order[i];
                try {
                    ReadFile(index);
                } catch (const Failure &failed) {
                    Fail("{}: {}", files[index].key, failed.what());
                }
                bytes += files[index].size;
                done++;
            }
        } catch (...) {
            std::lock_guard lock(failure_lock);
            if (!failure) {
                failure = std::current_exception();
            }
            stop = true;
        }
    }
};

/** Reads every file on `threads` threads, reporting progress from this one; returns what each holds when planning. */
std::vector<Found> RunPass(const std::vector<File> &files, const std::set<std::string> &keys, const Painting *painting, unsigned threads,
                           const Report &report, RawProgress &progress, std::uint64_t weight) {
    Pass pass(files, keys, painting);
    pass.order.resize(files.size());
    for (std::size_t i = 0; i < files.size(); i++) {
        pass.order[i] = i;
    }
    std::ranges::stable_sort(pass.order, [&](std::size_t a, std::size_t b) { return files[a].size > files[b].size; });
    const std::uint64_t before = progress.bytes;
    {
        std::vector<std::jthread> workers;
        try {
            for (unsigned i = 0; i < threads; i++) {
                workers.emplace_back([&pass] { pass.Work(); });
            }
            // Progress from this thread, so the caller's callback never runs on a worker.
            while (pass.done < files.size() && !pass.stop) {
                std::this_thread::sleep_for(kReportEvery);
                progress.bytes = before + pass.bytes * weight;
                progress.files = painting != nullptr ? pass.done.load() : 0;
                if (!report.progress(progress)) {
                    pass.stop = true;
                }
            }
        } catch (...) {
            pass.stop = true; // the workers are joined as this leaves
            throw;
        }
    }
    if (pass.failure) {
        std::rethrow_exception(pass.failure);
    }
    if (pass.done < files.size()) {
        Fail("stopped while converting the textures");
    }
    progress.bytes = before + pass.bytes * weight;
    return std::move(pass.found);
}

} // namespace

namespace {

/** Everything the first pass decides: what each source holds, the palettes scripts swap in, and every name. */
struct Planned {
    std::vector<File>     files;
    std::set<std::string> keys;
    Plan                  plan;
    Recolours             recolours;
    Layout                layout;
    RawProgress           progress;
    unsigned              threads = 0;
};

// `painting`: whether the second pass follows, which the progress then counts in.
Planned PlanAll(const fs::path &data, const Report &report, unsigned threads, bool painting) {
    Planned planned;
    planned.files = Files(data);
    std::uint64_t total = 0;
    for (const File &file : planned.files) {
        planned.keys.insert(file.key);
        total += file.size;
    }
    // Packing pictures is all arithmetic, so every thread the machine has.
    planned.threads = threads != 0 ? threads : std::clamp(std::thread::hardware_concurrency(), 1u, 64u);
    planned.progress = {.bytes = 0, .total_bytes = total * (kPlanWeight + (painting ? kPaintWeight : 0)), .files = 0, .total_files = planned.files.size()};
    for (Found &found : RunPass(planned.files, planned.keys, nullptr, planned.threads, report, planned.progress, kPlanWeight)) {
        Merge(planned.plan, found);
    }
    planned.recolours = BakeVariants(planned.plan, planned.keys);
    planned.layout = PlanNames(planned.plan);
    std::set<std::string> aliases;
    for (const Source &source : planned.plan.sources) {
        if (!aliases.insert(Lower(source.key)).second) {
            Fail("two texture sources differ only in case: {}", source.key);
        }
    }
    return planned;
}

} // namespace

std::size_t PublishTextures(const fs::path &data, const Report &report, unsigned threads) {
    const auto started = std::chrono::steady_clock::now();
    // The first pass: what every file holds, and so every name.
    Planned           planned = PlanAll(data, report, threads, true);
    const Plan       &plan = planned.plan;
    const Layout     &layout = planned.layout;
    RawProgress      &progress = planned.progress;
    const double      planned_in = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();

    // The second: every picture written where it's named.
    const Painting painting{.data = data, .names = layout.rasters, .recolours = planned.recolours};
    RunPass(planned.files, planned.keys, &painting, planned.threads, report, progress, kPaintWeight);
    if (painting.painted != layout.rasters.size()) {
        Fail("{} pictures were planned but {} written", layout.rasters.size(), painting.painted.load());
    }

    for (const Source &source : plan.sources) {
        const std::string &published = layout.documents.at(source.key);
        const std::string  text = Document(source, published, layout).dump(2) + "\n";
        WriteWhole(data / fs::path(published), std::span(reinterpret_cast<const unsigned char *>(text.data()), text.size()));
    }
    progress.files = progress.total_files;
    report.progress(progress);
    report.say(std::format("published {} texture documents and {} pictures, planned in {:.1f} s, in {:.1f} s", plan.sources.size(),
                           layout.rasters.size(), planned_in, std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count()));
    return plan.sources.size();
}

std::vector<TextureDocument> PlanTextureDocuments(const fs::path &data, const Report &report, unsigned threads) {
    const Planned                planned = PlanAll(data, report, threads, false);
    std::vector<TextureDocument> documents;
    documents.reserve(planned.plan.sources.size());
    for (const Source &source : planned.plan.sources) {
        const std::string &published = planned.layout.documents.at(source.key);
        documents.push_back({source.key, published, Document(source, published, planned.layout)});
    }
    return documents;
}

} // namespace noktus::convert
