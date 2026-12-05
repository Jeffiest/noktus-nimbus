#include "model_handles.hpp"

#include <algorithm>
#include <cstring>
#include <format>
#include <map>
#include <system_error>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "containers.hpp"
#include "index.hpp"

namespace noktus::convert {

namespace fs = std::filesystem;

namespace {

constexpr std::size_t kHandleHeader = 16;

bool IsHandle(std::span<const unsigned char> bytes) {
    return bytes.size() >= kHandleHeader && std::memcmp(bytes.data(), kModelHandleMagic, sizeof(kModelHandleMagic)) == 0;
}

// The kinds a whole file of which the game reads only through its loaders, which find the converted documents by name.
bool Replaced(std::string_view kind) {
    return kind == "model" || kind == "animations" || kind == "motion_channels" || kind == "weights" || kind == "bind_poses";
}

struct Item {
    std::vector<std::string> parts; // the members after the file, each a name, or "name#entry:N" for the Nth member
    std::string              source;
};

struct Counts {
    std::size_t handles = 0;
    std::size_t already = 0; // handles an earlier run made
    std::size_t missing = 0;
};

// The member a part names, as the model stage named it (model_records.cpp, Discover): the first of that name that isn't empty, or the Nth
// member where the name repeats.
std::optional<std::size_t> MemberOf(const std::vector<Member> &members, std::string_view part) {
    if (const std::size_t mark = part.find("#entry:"); mark != std::string_view::npos) {
        std::size_t index = 0;
        for (const char c : part.substr(mark + 7)) {
            if (c < '0' || c > '9') {
                return std::nullopt;
            }
            index = index * 10 + static_cast<std::size_t>(c - '0');
        }
        return index < members.size() && members[index].name == part.substr(0, mark) ? std::optional(index) : std::nullopt;
    }
    for (std::size_t i = 0; i < members.size(); i++) {
        if (!members[i].bytes.empty() && members[i].name == part) {
            return i;
        }
    }
    return std::nullopt;
}

// Replaces the items' members in a pack, nested packs taken in turn; true if anything changed.
bool InPack(Bytes &pack, const std::vector<const Item *> &items, std::size_t depth, Counts &counts, const Report &report) {
    std::vector<Member>                              members = ReadPack(pack);
    std::map<std::size_t, std::vector<const Item *>> deeper;
    bool                                             changed = false;
    for (const Item *item : items) {
        const std::optional<std::size_t> found = MemberOf(members, item->parts[depth]);
        if (!found) {
            if (counts.missing++ < 5) {
                report.say(std::format("model handles: {} isn't where its name says; left as it is", item->source));
            }
            continue;
        }
        if (depth + 1 < item->parts.size()) {
            deeper[*found].push_back(item);
            continue;
        }
        counts.handles++;
        if (IsHandle(members[*found].bytes)) {
            counts.already++;
        } else {
            members[*found].bytes = ModelHandle(item->source);
            changed = true;
        }
    }
    for (const auto &[index, nested] : deeper) {
        changed = InPack(members[index].bytes, nested, depth + 1, counts, report) || changed;
    }
    if (changed) {
        pack = WritePack(members);
    }
    return changed;
}

// The data's files by their folded names, as models.json's sources start; what a conversion published left out.
std::map<std::string, fs::path> DataFiles(const fs::path &data) {
    std::map<std::string, fs::path> files;
    std::error_code                 error;
    for (fs::recursive_directory_iterator it(data, error), end; !error && it != end; it.increment(error)) {
        std::error_code kind;
        if (it->is_directory(kind)) {
            const std::string name = Text(it->path().filename());
            if ((it.depth() == 0 && name == "textures") || name.ends_with(".assets")) {
                it.disable_recursion_pending();
            }
            continue;
        }
        if (it->is_regular_file(kind)) {
            files.emplace(FoldPath(Text(it->path().lexically_relative(data))), it->path());
        }
    }
    if (error) {
        Fail("can't list {}: {}", Text(data), error.message());
    }
    return files;
}

// Writes `bytes` beside `path`, to be moved over it, so a setup stopped part way leaves the file whole, one way or the other.
fs::path WriteBeside(const fs::path &path, std::span<const unsigned char> bytes) {
    fs::path part = fs::path(path).concat(".part");
    WriteWhole(part, bytes);
    return part;
}

void MoveOver(const fs::path &part, const fs::path &path) {
    std::error_code error;
    fs::rename(part, path, error);
    if (error) {
        Fail("can't replace {}: {}", Text(path), error.message());
    }
}

std::vector<std::string> Parts(std::string_view path) {
    std::vector<std::string> parts;
    for (std::size_t start = 0; start <= path.size();) {
        const std::size_t slash = std::min(path.find('/', start), path.size());
        parts.emplace_back(path.substr(start, slash - start));
        start = slash + 1;
    }
    return parts;
}

} // namespace

Bytes ModelHandle(std::string_view source) {
    if (source.size() > kModelHandleLongestName) {
        Fail("a model's name is too long for its handle: {}", source);
    }
    Bytes handle(kHandleHeader + ((source.size() + 1 + 15) & ~std::size_t{15}), 0);
    std::memcpy(handle.data(), kModelHandleMagic, sizeof(kModelHandleMagic));
    PutWord(handle, 8, kModelHandleVersion);
    PutWord(handle, 12, static_cast<std::uint32_t>(source.size()));
    std::memcpy(handle.data() + kHandleHeader, source.data(), source.size());
    return handle;
}

std::optional<std::string_view> ModelHandleName(const void *bytes) {
    const auto *at = static_cast<const unsigned char *>(bytes);
    if (at == nullptr) {
        return std::nullopt;
    }
    // A byte at a time, so bytes that aren't a handle, a short text among them, are read no further than their first difference.
    for (std::size_t i = 0; i < sizeof(kModelHandleMagic); i++) {
        if (at[i] != kModelHandleMagic[i]) {
            return std::nullopt;
        }
    }
    std::uint32_t version = 0;
    std::uint32_t length = 0;
    std::memcpy(&version, at + 8, 4);
    std::memcpy(&length, at + 12, 4);
    if (version != kModelHandleVersion || length == 0 || length > kModelHandleLongestName || at[kHandleHeader + length] != 0) {
        return std::nullopt;
    }
    return std::string_view(reinterpret_cast<const char *>(at + kHandleHeader), length);
}

ModelHandlesSummary ReplaceModelsWithHandles(const fs::path &data, const Report &report) {
    const Bytes          index_bytes = ReadWhole(data / "models.json");
    const nlohmann::json index = nlohmann::json::parse(index_bytes.begin(), index_bytes.end());

    // Each whole source by the file it lies in: the first of its name's leading parts that is one of the data's files.
    const std::map<std::string, fs::path> files = DataFiles(data);
    std::map<std::string, std::vector<Item>> by_file;
    std::size_t                              unplaced = 0;
    for (const auto &[source, entry] : index.items()) {
        if (!entry.is_object() || !Replaced(entry.value("kind", "")) || source.find("#offset:") != std::string::npos) {
            continue;
        }
        const std::vector<std::string> parts = Parts(source);
        std::string                    file;
        std::size_t                    used = 0;
        for (std::string prefix; used < parts.size(); used++) {
            prefix += (used == 0 ? "" : "/") + parts[used];
            if (files.contains(FoldPath(prefix))) {
                file = FoldPath(prefix);
                break;
            }
        }
        if (file.empty()) {
            if (unplaced++ < 5) {
                report.say(std::format("model handles: no file holds {}; left as it is", source));
            }
            continue;
        }
        // The parts after the file's own: the members it holds the source at, none for a whole file.
        by_file[file].push_back({std::vector<std::string>(parts.begin() + static_cast<std::ptrdiff_t>(used + 1), parts.end()), source});
    }

    // What an earlier run listed: the disc's sizes of the files it changed.
    nlohmann::json listed = nlohmann::json::object();
    if (std::error_code error; fs::exists(data / kModelHandlesName, error)) {
        const Bytes before = ReadWhole(data / kModelHandlesName);
        const auto  parsed = nlohmann::json::parse(before.begin(), before.end(), nullptr, false);
        if (parsed.is_object() && parsed.contains("files") && parsed["files"].is_object()) {
            listed = parsed["files"];
        }
    }

    // The new files sit beside the old until the list is written: room for each not yet at the size the list gives it (not listed, or a run
    // stopped before moving it), at most its size now, is checked first.
    std::uint64_t needed = std::uint64_t{16} << 20;
    for (const auto &[folded, items] : by_file) {
        for (const std::string &copy : {folded, "normalized/" + folded}) {
            const auto file = files.find(copy);
            if (file == files.end()) {
                continue;
            }
            std::error_code     error;
            const std::uintmax_t size = fs::file_size(file->second, error);
            if (error) {
                continue;
            }
            const std::string name = Text(file->second.lexically_relative(data));
            const bool        done = listed.contains(name) && listed[name].contains("size") && listed[name]["size"].is_number_unsigned() &&
                              listed[name]["size"].get<std::uint64_t>() == size;
            if (!done) {
                needed += size;
            }
        }
    }
    if (std::error_code error; needed > (std::uint64_t{16} << 20)) {
        const fs::space_info room = fs::space(data, error);
        if (!error && room.available < needed) {
            Fail("there isn't room to finish the models: it needs up to {:.1f} GB more, and {:.1f} GB is free. Make room and set up again.",
                 static_cast<double>(needed) / 1e9, static_cast<double>(room.available) / 1e9);
        }
    }

    // The changed files are written beside their originals first and moved over them only once the list names them all: a run stopped
    // before then leaves the originals, and one stopped after leaves a list the next run keeps, whatever it finds changed.
    struct Changed {
        fs::path part;
        fs::path path;
    };
    std::vector<Changed> moves;
    ModelHandlesSummary summary;
    Counts              counts;
    Counts              again; // a fixed copy's: its models are counted once, in the file
    for (const auto &[folded, items] : by_file) {
        // The file the game reads, and the raw stage's fixed copy of it, which the game reads in its place, where there's one.
        std::vector<std::string> copies = {folded};
        if (files.contains("normalized/" + folded)) {
            copies.push_back("normalized/" + folded);
        }
        for (const std::string &copy : copies) {
            Counts        &counted = copy == folded ? counts : again;
            const fs::path path = files.at(copy);
            Bytes          bytes = ReadWhole(path);
            const auto     disc_size = static_cast<std::uint64_t>(bytes.size());
            bool           changed = false;
            const bool     whole = items.size() == 1 && items.front().parts.empty();
            const std::size_t already = counted.already;
            if (whole) {
                counted.handles++;
                if (IsHandle(bytes)) {
                    counted.already++;
                } else {
                    bytes = ModelHandle(items.front().source);
                    changed = true;
                }
            } else {
                std::vector<const Item *> pointers;
                for (const Item &item : items) {
                    if (item.parts.empty()) {
                        Fail("{} is a model and holds models too", item.source);
                    }
                    pointers.push_back(&item);
                }
                changed = InPack(bytes, pointers, 0, counted, report);
            }
            const std::string name = Text(path.lexically_relative(data));
            if (counted.already != already && !listed.contains(name)) {
                // Only where the list was taken away: the disc's size is gone, and the game's check of the data will call the file wrong.
                report.say(std::format("model handles: {} held handles the list doesn't name; set up again from the disc", name));
            }
            if (changed) {
                moves.push_back({WriteBeside(path, bytes), path});
                summary.files++;
                if (!listed.contains(name)) {
                    listed[name] = {{"disc_size", disc_size}};
                }
            }
            if (changed || listed.contains(name)) {
                listed[name]["size"] = static_cast<std::uint64_t>(bytes.size());
            }
        }
    }
    summary.handles = counts.handles;
    for (const auto &[name, file] : listed.items()) {
        if (file.contains("disc_size") && file.contains("size")) {
            summary.saved += file["disc_size"].get<std::uint64_t>() - std::min(file["disc_size"].get<std::uint64_t>(), file["size"].get<std::uint64_t>());
        }
    }
    const nlohmann::json document = {{"schema_version", 1}, {"kind", "model_handles"}, {"handles", summary.handles}, {"saved", summary.saved},
                                     {"files", listed}};
    const std::string text = document.dump(1);
    MoveOver(WriteBeside(data / kModelHandlesName, std::span(reinterpret_cast<const unsigned char *>(text.data()), text.size())),
             data / kModelHandlesName);
    for (const Changed &move : moves) {
        MoveOver(move.part, move.path);
    }
    report.say(std::format("model handles: {} models stand as handles in {} files ({} changed now), {:.1f} MB smaller than the disc's", summary.handles,
                           listed.size(), summary.files, static_cast<double>(summary.saved) / 1e6));
    if (counts.missing + unplaced != 0) {
        report.say(std::format("model handles: {} sources left as they are", counts.missing + unplaced));
    }
    return summary;
}

} // namespace noktus::convert
