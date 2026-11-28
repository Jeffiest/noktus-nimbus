#include "gameplay.hpp"

#include <algorithm>
#include <format>
#include <set>
#include <system_error>
#include <vector>

#include "index.hpp"

namespace noktus::convert {

namespace fs = std::filesystem;

namespace {

// Every JSON file under a folder, by its path from it with forward slashes.
std::vector<std::string> JsonUnder(const fs::path &folder) {
    std::vector<std::string> found;
    std::error_code          error;
    if (!fs::is_directory(folder, error)) {
        return found;
    }
    for (fs::recursive_directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
        std::error_code kind;
        if (it->is_regular_file(kind) && it->path().extension() == ".json") {
            found.push_back(Text(it->path().lexically_relative(folder)));
        }
    }
    if (error) {
        Fail("can't list {}: {}", Text(folder), error.message());
    }
    std::ranges::sort(found);
    return found;
}

} // namespace

std::size_t PublishGameplay(const fs::path &shipped, const fs::path &data, const Report &report) {
    const std::vector<std::string> documents = JsonUnder(shipped);
    if (documents.empty()) {
        Fail("the game's gameplay documents aren't beside it, in {}", Text(shipped));
    }
    const fs::path        target = data / "gameplay";
    std::set<std::string> kept;
    for (const std::string &name : documents) {
        if (!SafeRelative(name)) {
            Fail("a gameplay document's name isn't a path inside the data: {}", name);
        }
        // Lower-cased, as the data keeps every path.
        const fs::path destination = target / fs::path(FoldPath(name));
        // Written beside and moved over, so a stopped setup never leaves half a document the game would trust.
        fs::path partial = destination;
        partial += ".part";
        WriteWhole(partial, ReadWhole(shipped / fs::path(name)));
        std::error_code moved;
        fs::rename(partial, destination, moved);
        if (moved) {
            Fail("can't put {} in place: {}", Text(destination), moved.message());
        }
        kept.insert(FoldPath(name));
    }
    // A document the game no longer has would otherwise still be read.
    for (const std::string &name : JsonUnder(target)) {
        if (!kept.contains(FoldPath(name))) {
            std::error_code removed;
            fs::remove(target / fs::path(name), removed);
            if (removed) {
                Fail("can't remove {}, which the game no longer has: {}", name, removed.message());
            }
            report.say(std::format("removed {}, which the game no longer has", name));
        }
    }
    report.say(std::format("published {} gameplay documents", documents.size()));
    return documents.size();
}

} // namespace noktus::convert
