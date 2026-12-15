#pragma once

#include <nlohmann/json.hpp>

#include <algorithm>
#include <format>
#include <functional>
#include <initializer_list>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

/**
 * Gameplay documents (docs/ITEM_FRAMEWORK.md): JSON files under gameplay/ in a datapack or the data,
 * each an object with the schema_version and kind ChronicleTwo's native documents use. A document that
 * cannot be used prints "config: <path>: <reason>" and the next one is tried.
 */
namespace dc::platform::native_config {

using Json = nlohmann::json;

/**
 * The schema version every kind had when each took a version of its own.
 */
inline constexpr int kBaseVersion = 2;

/**
 * Brings a document of one schema version up to the next, in place.
 */
using Upgrade = void (*)(Json &document);

/**
 * A kind of gameplay document: its name, the schema version this build reads and writes, and the upgrades that bring a
 * document of an older version up to it, so a pack made for an earlier version keeps working. upgrades[i] takes version
 * Oldest() + i to the next. Raising a kind's version means adding its upgrade, never refusing what was read before.
 */
struct Kind {
    std::string_view         name;
    int                      version = kBaseVersion;
    std::span<const Upgrade> upgrades = {};

    [[nodiscard]] constexpr int Oldest() const { return version - static_cast<int>(upgrades.size()); }
};

/**
 * Passes the documents at a path under gameplay/ to parse, highest-priority pack first and then the
 * data's own, until one is of this kind, at a version it reads (brought up to its own), and parse
 * returns without throwing. Returns whether one did.
 */
bool Read(std::string_view relative, const Kind &kind, const std::function<void(const Json &)> &parse);

/**
 * Passes the game's own document at a path under gameplay/ to parse, never a pack's: the copy shipped beside the game
 * (assets/gameplay), which always matches the code reading it, or else the data's, which a setup published from it. Each
 * pack holding one there is reported with `refused` (why packs can't change it). Returns whether one was used.
 */
bool ReadOwn(std::string_view relative, const Kind &kind, const std::function<void(const Json &)> &parse, std::string_view refused);

/**
 * Passes every document at a path under gameplay/ to parse, the data's own and then each pack's from the
 * lowest priority up, so a later one can build on an earlier: a patch. One not of this kind, at a version
 * it doesn't read, or that parse throws for, is reported and skipped. Returns how many were used.
 */
int ReadEach(std::string_view relative, const Kind &kind, const std::function<void(const Json &)> &parse);

/**
 * ReadEach, also passing where each document was read from (a pack's file as the log names it, or the data's path), for
 * a reader that says which pack changed what after the document is read.
 */
int ReadEach(std::string_view relative, const Kind &kind, const std::function<void(const Json &, std::string_view)> &parse);

/**
 * Parsing a document, or a part of one parsed after it was read (a custom weapon's build-up links): while it lasts,
 * Current names its source and NoteUnknown collects for it. Finish reports the fields noted; one left unfinished (the
 * document refused) reports none. Read and ReadEach make one for each document they try.
 */
class Parsing {
public:
    explicit Parsing(std::string_view source);
    ~Parsing();
    Parsing(const Parsing &) = delete;
    Parsing &operator=(const Parsing &) = delete;

    /**
     * Ends it, reporting the fields noted that this version does not read.
     */
    void Finish();

    [[nodiscard]] std::string_view Source() const { return source_; }

    void Note(std::string name) { unknown_.insert(std::move(name)); }

private:
    std::string_view      source_;
    std::set<std::string> unknown_;
    Parsing              *outer_;
    bool                  open_ = true;
};

/**
 * Where the document being parsed was read from, as the log names it (a pack's file, or the data's path); empty outside
 * a read. A reader's own reports name it.
 */
std::string_view Current();

/**
 * Notes the members of object that known doesn't name, prefixed with prefix (as "bait."), as fields this version does
 * not read. Once the document is parsed they are reported together, naming its file; a document that can't be used
 * reports only why. Outside a read (a compiled table's document), nothing.
 */
void NoteUnknown(const Json &object, std::initializer_list<std::string_view> known, std::string_view prefix = {});

/**
 * NoteUnknown, with known answering for each member's name.
 */
void NoteUnknown(const Json &object, const std::function<bool(std::string_view)> &known, std::string_view prefix = {});

/**
 * Notes one field this version does not read, by its full name.
 */
void NoteUnknown(std::string_view name);

/**
 * Prints one diagnostic about a gameplay document, a problem in the mod report (platform/mod_report.hpp).
 */
void Report(std::string_view path, std::string_view message);

/**
 * Prints that a pack's document changes what an earlier pack's set, the later winning: a conflict in the mod report.
 */
void ReportConflict(std::string_view path, std::string_view message);

/**
 * A required member of an object; throws std::runtime_error when it is missing.
 */
const Json &At(const Json &object, const char *key);

/**
 * A required member that is a 32-bit integer; throws std::runtime_error otherwise.
 */
int Int(const Json &object, const char *key);

/**
 * A finite number as a float; throws std::runtime_error otherwise.
 */
float Float(const Json &value);

/**
 * A required member that is an array; throws std::runtime_error otherwise.
 */
const Json &Array(const Json &object, const char *key);

/**
 * What the packs' patches of one kind have changed, part by part, so that a later pack replacing what an earlier one set
 * is said: a conflict, the later winning (docs/DOCUMENTS.md, "What is reported"). A part is named as its report names it,
 * the parts within it after a space ("vanilla:shipwreck chests", then "vanilla:shipwreck chests floor 3"). What a patch
 * notes counts once the patch is used: Commit then; a patch refused notes nothing.
 */
class Changes {
public:
    /**
     * The patch being read replaces part with value: a conflict if another pack's patch (another pack's file: one pack's
     * files are its own) set it, or a part within or around it, otherwise.
     */
    void Set(std::string part, const Json &value);

    /**
     * The patch being read adds to or takes from part, building on what was there: no conflict, but a later replacement
     * of it is one.
     */
    void Edit(std::string part);

    /**
     * The patch being read is used: says its conflicts and keeps what it changed. Call it while that patch is read (its
     * parse function); what an earlier patch noted and was refused for is dropped.
     */
    void Commit();

private:
    struct Change {
        std::string source;
        Json        value; /**< What it was set to. */
        bool        edit = false;
    };

    struct Pending {
        std::string part;
        Change      change;
        bool        replaces = false;
    };

    std::map<std::string, Change> changed_;
    std::vector<Pending>          pending_;
};

/**
 * Changes a list as a patch says (docs/DOCUMENTS.md, "Patches"): an array replaces it; an object takes away every copy of
 * each entry its "remove" names, then puts its "add" at the end, so packs that add to the same list all keep theirs.
 * Where once is set, an entry the list already holds isn't added again. entry makes a list's own value from a
 * document's, or nothing to leave it out (the caller says why). where names the list in errors, field as the document
 * spells it for the fields this version does not read. Throws, changing nothing, for a value that is neither; the
 * caller checks the list's size after.
 */
template <class T>
void EditList(std::vector<T> &list, const Json &patch, bool once, const std::function<std::optional<T>(const Json &)> &entry,
              std::string_view where, std::string_view field) {
    const auto entries = [&](const Json &values, const char *name) {
        if (!values.is_array()) {
            throw std::runtime_error(std::format("{} {} must be a list", where, name));
        }
        std::vector<T> out;
        for (const Json &value : values) {
            if (std::optional<T> made = entry(value)) {
                out.push_back(std::move(*made));
            }
        }
        return out;
    };
    if (patch.is_array()) {
        list = entries(patch, "list");
        return;
    }
    if (!patch.is_object()) {
        throw std::runtime_error(std::format("{} must be a list, or an object with add and remove", where));
    }
    NoteUnknown(patch, {"add", "remove"}, std::format("{}.", field));
    const std::vector<T> remove = patch.contains("remove") ? entries(patch["remove"], "remove") : std::vector<T>{};
    const std::vector<T> add = patch.contains("add") ? entries(patch["add"], "add") : std::vector<T>{};
    std::erase_if(list, [&remove](const T &value) { return std::ranges::find(remove, value) != remove.end(); });
    for (const T &value : add) {
        if (!once || std::ranges::find(list, value) == list.end()) {
            list.push_back(value);
        }
    }
}

} // namespace dc::platform::native_config
