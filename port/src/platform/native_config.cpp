#include "platform/native_config.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <limits>
#include <print>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "data/data_read.hpp"
#include "platform/datapacks.hpp"
#include "platform/mod_report.hpp"
#include "platform/paths.hpp"

namespace dc::platform::native_config {

namespace {

thread_local Parsing *parsing = nullptr;

// Checks a document is of the kind, and brings it up to the kind's version.
void Prepare(Json &document, const Kind &kind) {
    if (!document.is_object()) {
        throw std::runtime_error("document is not an object");
    }
    const auto found = document.find("kind");
    if (found == document.end() || !found->is_string() || found->get_ref<const std::string &>() != kind.name) {
        throw std::runtime_error(std::format("document is not a {} document", kind.name));
    }
    const auto stated = document.find("schema_version");
    if (stated == document.end() || !stated->is_number_integer()) {
        throw std::runtime_error("schema_version is missing");
    }
    const bool fits = stated->is_number_unsigned() ? std::cmp_less_equal(stated->get<std::uint64_t>(), std::numeric_limits<int>::max())
                                                   : std::in_range<int>(stated->get<std::int64_t>());
    if (!fits) {
        throw std::runtime_error(std::format("schema_version {} is no version", stated->dump()));
    }
    const int version = stated->get<int>();
    if (version > kind.version) {
        throw std::runtime_error(std::format("schema_version {} is for a later version of the game (this one reads {} to {})",
                                             version, kind.Oldest(), kind.version));
    }
    if (version < kind.Oldest()) {
        throw std::runtime_error(std::format("schema_version {} is older than this version reads ({} to {})", version,
                                             kind.Oldest(), kind.version));
    }
    for (int at = version; at < kind.version; at++) {
        kind.upgrades[static_cast<std::size_t>(at - kind.Oldest())](document);
    }
    document["schema_version"] = kind.version;
}

// Hands one document to parse, reporting why when it cannot be used, and otherwise the fields it holds that its reader
// does not read.
bool Use(std::string_view display, bool read, const std::vector<std::uint8_t> &bytes, const Kind &kind,
         const std::function<void(const Json &)> &parse) {
    Json    document = read ? Json::parse(bytes, nullptr, false) : Json(Json::value_t::discarded);
    Parsing current(display);
    try {
        if (document.is_discarded()) {
            throw std::runtime_error("document is not JSON");
        }
        Prepare(document, kind);
        parse(document);
    } catch (const std::exception &exception) {
        Report(display, exception.what());
        return false;
    }
    current.Finish();
    return true;
}

// The data's own document, which the setup writes from the documents tracked in port/gameplay. Only read
// once the data is indexed, since indexing stops the program when there is no data.
bool UseData(const std::string &path, const Kind &kind, const std::function<void(const Json &)> &parse) {
    std::vector<std::uint8_t> bytes;
    return data::DataReadIndexed() && data::DataReadReadFile(path, bytes) && Use(path, true, bytes, kind, parse);
}

} // namespace

bool Read(std::string_view relative, const Kind &kind, const std::function<void(const Json &)> &parse) {
    const std::string path = std::format("gameplay/{}", relative);
    for (const vfs::Ref &file : datapacks::Find(path)) {
        std::vector<std::uint8_t> bytes;
        const bool                read = vfs::Read(file, bytes);
        if (Use(file.Display(), read, bytes, kind, parse)) {
            return true;
        }
    }
    return UseData(path, kind, parse);
}

bool ReadOwn(std::string_view relative, const Kind &kind, const std::function<void(const Json &)> &parse, std::string_view refused) {
    const std::string path = std::format("gameplay/{}", relative);
    for (const vfs::Ref &file : datapacks::Find(path)) {
        Report(file.Display(), refused);
    }
    const std::filesystem::path shipped = PathsExecutable().parent_path() / "assets" / path;
    std::error_code             error;
    if (std::filesystem::is_regular_file(shipped, error)) {
        std::ifstream             file(shipped, std::ios::binary);
        std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        if (Use(PathsDisplay(shipped), file.is_open() && !file.bad(), bytes, kind, parse)) {
            return true;
        }
    }
    return UseData(path, kind, parse);
}

int ReadEach(std::string_view relative, const Kind &kind, const std::function<void(const Json &)> &parse) {
    return ReadEach(relative, kind, [&parse](const Json &document, std::string_view) { parse(document); });
}

int ReadEach(std::string_view relative, const Kind &kind, const std::function<void(const Json &, std::string_view)> &parse) {
    const std::string path = std::format("gameplay/{}", relative);
    int               used = UseData(path, kind, [&](const Json &document) { parse(document, path); }) ? 1 : 0;
    const auto        files = datapacks::Find(path);
    for (auto file = files.rbegin(); file != files.rend(); ++file) {
        std::vector<std::uint8_t> bytes;
        const bool                read = vfs::Read(*file, bytes);
        const std::string         display = file->Display();
        if (Use(display, read, bytes, kind, [&](const Json &document) { parse(document, display); })) {
            used++;
        }
    }
    return used;
}

Parsing::Parsing(std::string_view source) : source_(source), outer_(parsing) {
    parsing = this;
}

Parsing::~Parsing() {
    if (open_) {
        parsing = outer_;
    }
}

void Parsing::Finish() {
    if (!open_) {
        return;
    }
    open_ = false;
    parsing = outer_;
    if (!unknown_.empty()) {
        std::string names;
        for (const std::string &name : unknown_) {
            names += names.empty() ? name : ", " + name;
        }
        Report(source_, "fields this version does not read: " + names);
    }
}

std::string_view Current() {
    return parsing != nullptr ? parsing->Source() : std::string_view{};
}

void NoteUnknown(const Json &object, std::initializer_list<std::string_view> known, std::string_view prefix) {
    NoteUnknown(object, [known](std::string_view name) { return std::ranges::find(known, name) != known.end(); }, prefix);
}

void NoteUnknown(const Json &object, const std::function<bool(std::string_view)> &known, std::string_view prefix) {
    if (parsing == nullptr || !object.is_object()) {
        return;
    }
    for (const auto &[key, value] : object.items()) {
        if (!known(key)) {
            parsing->Note(std::format("{}{}", prefix, key));
        }
    }
}

void NoteUnknown(std::string_view name) {
    if (parsing != nullptr) {
        parsing->Note(std::string(name));
    }
}

void Changes::Set(std::string part, const Json &value) {
    pending_.push_back({
        .part = std::move(part), .change = {.source = std::string(Current()), .value = value, .edit = false},
             .replaces = true
    });
}

void Changes::Edit(std::string part) {
    pending_.push_back({
        .part = std::move(part), .change = {.source = std::string(Current()), .value = {}, .edit = true},
             .replaces = false
    });
}

void Changes::Commit() {
    // Only the patch being read: what a patch refused before it noted is dropped.
    const std::string_view source = Current();
    for (Pending &pending : pending_) {
        if (pending.change.source != source) {
            continue;
        }
        if (pending.replaces) {
            // The part itself, a part within it, or one around it (a whole list of lists another pack replaced).
            for (const auto &[part, change] : changed_) {
                const bool within = part.starts_with(pending.part + " ");
                const bool around = pending.part.starts_with(part + " ");
                // Another pack's (one pack's files are its own changes), and otherwise: a value it set differs, or a part
                // within or around it.
                const bool        same_value = !change.edit && change.value == pending.change.value;
                const std::string earlier = datapacks::PackOf(change.source);
                // A change to the data's own (no pack) is never a conflict: only one pack's against another's.
                if ((part == pending.part || within || around) && !earlier.empty() && earlier != datapacks::PackOf(pending.change.source) &&
                    (part != pending.part || !same_value)) {
                    const std::string message = std::format("{}: replaces what {} set", pending.part, change.source);
                    std::println(stderr, "config: {}: {}", pending.change.source, message);
                    mod_report::AddConflict(pending.part, {.source = change.source, .value = change.edit ? std::string() : change.value.dump()},
                                            {.source = pending.change.source, .value = pending.change.value.dump()}, message);
                    break;
                }
            }
            std::erase_if(changed_, [&pending](const auto &entry) { return entry.first.starts_with(pending.part + " "); });
        }
        changed_[pending.part] = std::move(pending.change);
    }
    pending_.clear();
}

void Report(std::string_view path, std::string_view message) {
    std::println(stderr, "config: {}: {}", path, message);
    mod_report::Add(mod_report::Kind::Problem, path, message);
}

void ReportConflict(std::string_view path, std::string_view message) {
    std::println(stderr, "config: {}: {}", path, message);
    mod_report::Add(mod_report::Kind::Conflict, path, message);
}

const Json &At(const Json &object, const char *key) {
    if (!object.is_object()) {
        throw std::runtime_error(std::format("expected an object holding {}", key));
    }
    const auto found = object.find(key);
    if (found == object.end()) {
        throw std::runtime_error(std::format("missing {}", key));
    }
    return *found;
}

int Int(const Json &object, const char *key) {
    const Json &value = At(object, key);
    if (!value.is_number_integer()) {
        throw std::runtime_error(std::format("{} is not an integer", key));
    }
    const bool fits = value.is_number_unsigned()
                          ? std::cmp_less_equal(value.get<std::uint64_t>(), std::numeric_limits<int>::max())
                          : std::in_range<int>(value.get<std::int64_t>());
    if (!fits) {
        throw std::runtime_error(std::format("{} is out of range", key));
    }
    return value.get<int>();
}

float Float(const Json &value) {
    if (!value.is_number()) {
        throw std::runtime_error("expected a number");
    }
    const auto number = static_cast<float>(value.get<double>());
    if (!std::isfinite(number)) {
        throw std::runtime_error("non-finite number");
    }
    return number;
}

const Json &Array(const Json &object, const char *key) {
    const Json &value = At(object, key);
    if (!value.is_array()) {
        throw std::runtime_error(std::format("{} is not an array", key));
    }
    return value;
}

} // namespace dc::platform::native_config
