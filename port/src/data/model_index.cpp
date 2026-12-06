#include "data/model_index.hpp"

#include <algorithm>
#include <cstdlib>
#include <format>
#include <map>
#include <mutex>
#include <print>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <nlohmann/json.hpp>

#include "data/data_read.hpp"
#include "dcdata.hpp"
#include "model_handles.hpp"

namespace dc::data::model_index {

namespace {

// models.json, by folded name, and each folded pack's bundle; made again when the data is.
struct Index {
    std::uint64_t                                generation = ~0ull;
    std::unordered_map<std::string, Entry>       entries;
    std::unordered_map<std::string, std::string> bundles;  // a source's folded parent, its bundle
    std::map<std::string, std::set<std::string>> profiles; // a document's profiles, read when first asked
    std::unordered_map<std::string, bool>        converted; // a source's loaded bytes are those converted, once asked
};

std::mutex lock;
Index      index;

std::string Fold(std::string_view alias) {
    return dcdata::FoldPath(alias);
}

// A name's parent: before its last "/", leaving any "#" marker on the part it belongs to.
std::string_view Parent(std::string_view alias) {
    const std::size_t slash = alias.rfind('/');
    return slash == std::string_view::npos ? std::string_view() : alias.substr(0, slash);
}

void Fresh() {
    const std::uint64_t generation = DataReadGeneration();
    if (index.generation == generation) {
        return;
    }
    index = Index{};
    index.generation = generation;
    std::vector<std::uint8_t> bytes;
    if (!DataReadReadFile("models.json", bytes)) {
        return;
    }
    try {
        const nlohmann::json json = nlohmann::json::parse(bytes.begin(), bytes.end());
        for (const auto &[alias, value] : json.items()) {
            if (!value.is_object() || !value.contains("bundle") || !value["bundle"].is_string()) {
                continue;
            }
            Entry entry;
            entry.alias = alias;
            entry.bundle = value["bundle"].get<std::string>();
            entry.kind = value.value("kind", "");
            if (value.contains("name") && value["name"].is_string()) {
                entry.name = value["name"].get<std::string>();
            }
            if (value.contains("index") && value["index"].is_number_unsigned()) {
                entry.index = value["index"].get<std::size_t>();
            }
            if (value.contains("motion") && value["motion"].is_string()) {
                entry.motion = value["motion"].get<std::string>();
            }
            if (value.contains("crc32") && value["crc32"].is_number_unsigned()) {
                entry.crc32 = value["crc32"].get<std::uint32_t>();
            }
            if (value.contains("records") && value["records"].is_object() && value["records"].value("offset", nlohmann::json()).is_number_unsigned()) {
                const nlohmann::json &records = value["records"];
                const auto            count = [&](const char *key) { return records.contains(key) && records[key].is_number_unsigned() ? records[key].get<std::uint64_t>() : 0; };
                entry.records = MotionPlace{.offset = records["offset"].get<std::uint64_t>(),
                                            .channels = count("channels"),
                                            .keys = count("keys"),
                                            .matrices = count("matrices"),
                                            .bind = records.contains("matrices")};
            }
            if (value.contains("size") && value["size"].is_number_unsigned()) {
                entry.size = value["size"].get<std::uint64_t>();
            }
            index.bundles.try_emplace(Fold(Parent(alias)), entry.bundle);
            index.entries.emplace(Fold(alias), std::move(entry));
        }
    } catch (const nlohmann::json::exception &error) {
        std::println(stderr, "models.json can't be read: {}", error.what());
    }
}

// A document's profile names, read once.
const std::set<std::string> &Profiles(const std::string &document) {
    if (const auto found = index.profiles.find(document); found != index.profiles.end()) {
        return found->second;
    }
    std::set<std::string>     names;
    std::vector<std::uint8_t> bytes;
    if (DataReadReadFile(document, bytes)) {
        try {
            const nlohmann::json json = nlohmann::json::parse(bytes.begin(), bytes.end());
            if (json.contains("profiles") && json["profiles"].is_object()) {
                for (const auto &[name, profile] : json["profiles"].items()) {
                    names.insert(Fold(name));
                }
            }
        } catch (const nlohmann::json::exception &) {
        }
    }
    return index.profiles[document] = std::move(names);
}

struct Tally {
    Counts                          counts;
    std::unordered_set<std::string> said;
    std::unordered_set<std::string> verified; // where a source's bytes were found as converted, and which
};
Tally tally;

} // namespace

std::uint32_t Crc32(std::span<const std::uint8_t> bytes) {
    return ~dcdata::ZipCrcUpdate(~0u, bytes);
}

std::optional<std::string> AliasOf(const void *bytes) {
    if (bytes == nullptr) {
        return std::nullopt;
    }
    // A handle names its model itself (C8.2), wherever the game keeps it.
    if (const std::optional<std::string_view> named = noktus::convert::ModelHandleName(bytes)) {
        return std::string(*named);
    }
    DataReadSource source;
    if (!DataReadSourceRange(bytes, 1, source)) {
        return std::nullopt;
    }
    std::string alias = source.path;
    if (!source.member.empty()) {
        alias += '/';
        alias += source.member;
    }
    const std::uint64_t start = source.member_source_offsets.empty() ? 0 : source.member_source_offsets.back();
    if (source.offset > start) {
        alias += std::format("#offset:{}", source.offset - start);
    }
    return alias;
}

bool IsHandle(const void *bytes, const Entry &entry) {
    const std::optional<std::string_view> named = bytes != nullptr ? noktus::convert::ModelHandleName(bytes) : std::nullopt;
    return named && Fold(*named) == Fold(entry.alias);
}

void ByName(const void *bytes, const Entry &entry) {
    if (IsHandle(bytes, entry) || Converted(bytes, entry)) {
        return;
    }
    std::lock_guard guard(lock);
    if (tally.said.insert(std::format("foreign {}", Fold(entry.alias))).second) {
        std::println(stderr, "route C: {} isn't the file the data converted (a datapack's own?): its converted model is read, as packs replace "
                             "models with glTF",
                     entry.alias);
    }
}

bool Converted(const void *bytes, const Entry &entry) {
    if (IsHandle(bytes, entry)) {
        return true;
    }
    if (bytes == nullptr || !entry.size || !entry.crc32) {
        return false;
    }
    {
        std::lock_guard guard(lock);
        Fresh();
        if (const auto known = index.converted.find(Fold(entry.alias)); known != index.converted.end()) {
            return known->second;
        }
    }
    // As many bytes as the source had, within the loaded member or file, and the same CRC-32.
    DataReadSource source;
    bool           same = false;
    if (DataReadSourceRange(bytes, 1, source)) {
        const std::uint64_t start = source.member_source_offsets.empty() ? 0 : source.member_source_offsets.back();
        const std::uint64_t end = source.member_sizes.empty() ? start + source.range_size : start + source.member_sizes.back();
        const std::uint64_t held = end > source.offset ? end - source.offset : 0;
        same = held >= *entry.size &&
               Crc32({static_cast<const std::uint8_t *>(bytes), static_cast<std::size_t>(*entry.size)}) == *entry.crc32;
    }
    std::lock_guard guard(lock);
    index.converted[Fold(entry.alias)] = same;
    return same;
}

std::optional<Entry> Find(std::string_view alias) {
    std::lock_guard guard(lock);
    Fresh();
    auto found = index.entries.find(Fold(alias));
    if (found == index.entries.end()) {
        // A file of a kind the converter doesn't know is searched for models, one at its very start named by its offset.
        found = index.entries.find(Fold(std::format("{}#offset:0", alias)));
    }
    return found == index.entries.end() ? std::nullopt : std::optional(found->second);
}

std::optional<Profile> FindProfile(std::string_view alias) {
    std::lock_guard guard(lock);
    Fresh();
    const std::size_t slash = alias.rfind('/');
    if (slash == std::string_view::npos) {
        return std::nullopt;
    }
    // A character's pack converts into one bundle (its document holds every model and profile), so its sources' first bundle is it.
    const auto bundle = index.bundles.find(Fold(alias.substr(0, slash)));
    if (bundle == index.bundles.end() || !bundle->second.ends_with(".gltf")) {
        return std::nullopt;
    }
    std::string_view stem = alias.substr(slash + 1);
    stem = stem.substr(0, stem.find('#'));
    stem = stem.substr(0, stem.rfind('.'));
    // Where the data keeps the document: inside a pack's own folder for a pack member's character (dcdata::PublishedPath).
    const std::string logical = bundle->second.substr(0, bundle->second.size() - 5) + ".game.json";
    Profile profile{dcdata::PublishedPath(logical, [](std::string_view prefix) { return DataFileExists(prefix); }), std::string(stem)};
    if (!Profiles(profile.document).contains(Fold(profile.name))) {
        return std::nullopt;
    }
    return profile;
}

bool Checking() {
    static const bool checking = [] {
        const char *value = std::getenv("DC_ROUTE_C_CHECK");
        return value != nullptr && std::string_view(value) == "1";
    }();
    return checking;
}

void Check(std::string_view loader, const void *bytes, std::initializer_list<std::string_view> kinds, std::size_t size) {
    if (!Checking() || bytes == nullptr) {
        return;
    }
    static const bool summed = [] {
        return std::atexit([] {
            const Counts counts = Counted();
            std::println(stderr, "route C check: {} loads resolved, {} not, {} read differently from documents", counts.resolved,
                         counts.unresolved, counts.differing);
        }) == 0;
    }();
    (void)summed;
    const std::optional<std::string> alias = AliasOf(bytes);
    std::string                      problem;
    if (!alias) {
        problem = "bytes the data layer can't place";
    } else if (const std::optional<Entry> entry = Find(*alias); !entry) {
        problem = "not in models.json";
    } else if (std::ranges::find(kinds, std::string_view(entry->kind)) == kinds.end()) {
        problem = std::format("indexed as {}", entry->kind);
    } else if (IsHandle(bytes, *entry)) {
        // A handle is the model it names.
    } else if (size != 0 && entry->size && size != *entry->size) {
        problem = std::format("{} bytes where {} were converted", size, *entry->size);
    } else if (entry->crc32 && entry->size) {
        DataReadSource source;
        if (!DataReadSourceRange(bytes, static_cast<std::size_t>(*entry->size), source)) {
            problem = std::format("shorter than the {} bytes converted", *entry->size);
        } else if (Crc32({static_cast<const std::uint8_t *>(bytes), static_cast<std::size_t>(*entry->size)}) != *entry->crc32) {
            problem = "not the bytes converted";
        }
    }
    std::lock_guard   guard(lock);
    const std::string where = std::format("{} {}", bytes, alias.value_or(""));
    // The game writes into some files it loads (a shadow model's edge flags, ArrangeShadowMDT), so the same bytes loaded again differ: once
    // found as converted there, they count.
    if (problem == "not the bytes converted" && tally.verified.contains(where)) {
        problem.clear();
    }
    if (problem.empty() && alias) {
        tally.verified.insert(where);
    }
    if (problem.empty()) {
        tally.counts.resolved++;
        return;
    }
    tally.counts.unresolved++;
    const std::string name = alias.value_or("?");
    if (tally.said.insert(std::format("{} {}", loader, name)).second) {
        std::println(stderr, "route C check: {}: {}: {} ({} resolved, {} not so far)", loader, name, problem, tally.counts.resolved,
                     tally.counts.unresolved);
    }
}

void Differs(std::string_view loader, std::string_view alias, std::string_view what) {
    if (!Checking()) {
        return;
    }
    std::lock_guard guard(lock);
    tally.counts.differing++;
    if (tally.said.insert(std::format("differs {} {}", loader, alias)).second) {
        std::println(stderr, "route C check: {}: {}: its document differs: {} ({} so far)", loader, alias, what, tally.counts.differing);
    }
}

Counts Counted() {
    std::lock_guard guard(lock);
    return tally.counts;
}

} // namespace dc::data::model_index
