#include "places.hpp"

#include <SDL3/SDL.h>

#include <optional>
#include <system_error>

#include "archive.hpp"
#include "bytes.hpp"
#include "data_version.hpp"

namespace noktus::launcher {

namespace fs = std::filesystem;

namespace {

#ifdef _WIN32
constexpr const char *kExecutableSuffix = ".exe";
#else
constexpr const char *kExecutableSuffix = "";
#endif

std::optional<fs::path> Environment(const char *name) {
    const char *value = SDL_getenv(name);
    if (value == nullptr || *value == '\0') {
        return std::nullopt;
    }
    return FromUtf8(value);
}

// Whole and without a separator at its end: "data/" names the folder, as "data" does, and its siblings are the folder's.
fs::path Absolute(const fs::path &path) {
    std::error_code error;
    fs::path        absolute = fs::absolute(path, error);
    absolute = error ? path : absolute.lexically_normal();
    if (!absolute.has_filename() && absolute.has_relative_path()) {
        absolute = absolute.parent_path();
    }
    return absolute;
}

bool IsDirectory(const fs::path &path) {
    std::error_code error;
    return fs::is_directory(path, error);
}

bool ArchiveBeside(const fs::path &data) {
    std::error_code error;
    return fs::is_regular_file(data.parent_path() / "data.zip", error);
}

fs::path WorkingFolder() {
    std::error_code error;
    const fs::path  here = fs::current_path(error);
    return error ? fs::path() : here;
}

// A folder of that name in the working folder, else beside the game: how a checkout or an unpacked copy finds its own.
std::optional<fs::path> Local(const fs::path &folder, const char *name) {
    const fs::path here = WorkingFolder();
    if (!here.empty() && IsDirectory(here / name)) {
        return here / name;
    }
    if (IsDirectory(folder / name)) {
        return folder / name;
    }
    return std::nullopt;
}

// An installed copy, the Flatpak above all, keeps its data in the player's own folder: inside the sandbox XDG_DATA_HOME is the app's.
fs::path Installed(const char *name) {
#ifdef _WIN32
    if (std::optional<fs::path> local = Environment("LOCALAPPDATA")) {
        return *local / "chronicle" / name;
    }
#endif
    if (std::optional<fs::path> xdg = Environment("XDG_DATA_HOME"); xdg && xdg->is_absolute()) {
        return *xdg / "chronicle" / name;
    }
    if (std::optional<fs::path> home = Environment("HOME")) {
        return *home / ".local" / "share" / "chronicle" / name;
    }
    return WorkingFolder() / name;
}

fs::path DataRoot(const fs::path &folder) {
    if (std::optional<fs::path> asked = Environment("DC_DATA")) {
        return Absolute(*asked);
    }
    // A data.zip wins over a data/ folder's absence: the working folder's first, then the game's.
    const fs::path here = WorkingFolder() / "data";
    if (!WorkingFolder().empty() && ArchiveBeside(here)) {
        return Absolute(here);
    }
    if (WorkingFolder().empty() || !IsDirectory(here)) {
        if (ArchiveBeside(folder / "data")) {
            return Absolute(folder / "data");
        }
    }
    return Absolute(Local(folder, "data").value_or(Installed("data")));
}

fs::path SaveRoot(const fs::path &folder) {
    if (std::optional<fs::path> asked = Environment("DC_SAVE")) {
        return Absolute(*asked);
    }
    if (std::optional<fs::path> save = Local(folder, "save")) {
        return Absolute(*save);
    }
    if (std::optional<fs::path> data = Local(folder, "data")) {
        // Beside a local data/, unless it can't be made there (an unpacked copy in a folder the player can't write): then the player's own.
        const fs::path beside = Absolute(data->parent_path() / "save");
        std::error_code made;
        if (fs::create_directories(beside, made), !made) {
            return beside;
        }
    }
    return Absolute(Installed("save"));
}

} // namespace

fs::path FromUtf8(std::string_view text) {
    return fs::path(std::u8string(reinterpret_cast<const char8_t *>(text.data()), text.size()));
}

std::string ToUtf8(const fs::path &path) {
    const std::u8string text = path.u8string();
    return std::string(reinterpret_cast<const char *>(text.data()), text.size());
}

Places FindPlaces() {
    Places      places;
    const char *base = SDL_GetBasePath();
    places.folder = base != nullptr ? Absolute(FromUtf8(base)) : Absolute(WorkingFolder());
    places.game = places.folder / (std::string("darkcloud") + kExecutableSuffix);
    places.launcher = places.folder / (std::string("noktus-launcher") + kExecutableSuffix);
    places.data = DataRoot(places.folder);
    places.archive = places.data.parent_path() / "data.zip";
    // A data folder linked from elsewhere is set up where it really is: the link stays, and so do the packs beside its target.
    if (std::error_code linked; fs::is_symlink(places.data, linked)) {
        std::error_code resolved;
        if (const fs::path target = fs::canonical(places.data, resolved); !resolved) {
            places.data = target;
            places.linked = true;
        }
    }
    places.save = SaveRoot(places.folder);
    // Beside where the data really is, as the game finds them: a data folder linked from elsewhere has its packs beside its target.
    std::error_code real_error;
    const fs::path  real = fs::weakly_canonical(places.data, real_error);
    places.packs = (real_error ? places.data : real).parent_path() / "datapacks";
    places.shipped_packs = places.folder / "assets" / "datapacks";
    return places;
}

DataState Examine(const Places &places) {
    const fs::path &data = places.data;
    std::error_code archived;
    if (fs::is_regular_file(places.archive, archived)) {
        return DataState::Archive;
    }
    std::error_code error;
    if (IsDirectory(data)) {
        for (fs::recursive_directory_iterator it(data, fs::directory_options::skip_permission_denied, error), end; !error && it != end;
             it.increment(error)) {
            if (it->is_regular_file(error)) {
                return DataState::Folder;
            }
        }
    }
    return fs::exists(Unfinished(data), error) ? DataState::Unfinished : DataState::Missing;
}

std::optional<int> DataVersionOf(const Places &places, DataState state) {
    // A version document is a few lines: a crafted archive mustn't make the launcher read gigabytes.
    constexpr std::uint64_t kMost = 64 << 10;
    const fs::path         &data = places.data;
    try {
        if (state == DataState::Archive) {
            const std::optional<convert::Bytes> document = convert::ReadStored(places.archive, convert::kDataVersionName, kMost);
            return document ? convert::DataVersionIn(*document) : std::nullopt;
        }
        if (state == DataState::Folder) {
            std::error_code error;
            if (fs::is_regular_file(data / convert::kDataVersionName, error) && fs::file_size(data / convert::kDataVersionName, error) <= kMost) {
                return convert::DataVersionIn(convert::ReadWhole(data / convert::kDataVersionName));
            }
        }
    } catch (const std::exception &) {
    }
    return std::nullopt;
}

fs::path Unfinished(const fs::path &data) {
    fs::path path = data;
    path += ".partial";
    return path;
}

fs::path GameplayDocuments(const Places &places) {
    return places.folder / "assets" / "gameplay";
}

} // namespace noktus::launcher
