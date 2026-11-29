#include "saves.hpp"

#include <algorithm>
#include <cstdint>
#include <format>
#include <system_error>

#include <SDL3/SDL.h>

#include "places.hpp"

namespace noktus::launcher {

namespace fs = std::filesystem;

namespace {

constexpr const char   *kStaging = "saves.importing";      // the copy, until it's whole
constexpr const char   *kAside = "saves.before-chronicle"; // an empty saves/ that was in the way
constexpr std::uintmax_t kMostBytes = std::uintmax_t{1} << 30; // saves are kilobytes: a folder past this isn't one

std::optional<fs::path> Environment(const char *name) {
    const char *value = SDL_getenv(name);
    if (value == nullptr || *value == '\0') {
        return std::nullopt;
    }
    return FromUtf8(value);
}

// A save's folder: a number from 1, as its board shows it, or the autosave's.
bool SaveName(const std::string &name) {
    if (name == "autosave") {
        return true;
    }
    return !name.empty() && name.size() <= 4 && name.front() != '0' && std::ranges::all_of(name, [](unsigned char c) { return c >= '0' && c <= '9'; });
}

bool Same(const fs::path &a, const fs::path &b) {
    std::error_code error;
    return fs::equivalent(a, b, error) && !error;
}

} // namespace

int CountSaves(const fs::path &save) {
    int             count = 0;
    std::error_code error;
    for (fs::directory_iterator it(save / "saves", error), end; !error && it != end; it.increment(error)) {
        std::error_code each;
        if (it->is_directory(each) && !it->is_symlink(each) && SaveName(ToUtf8(it->path().filename())) &&
            fs::is_regular_file(fs::symlink_status(it->path() / "save.dat", each))) {
            count++;
        }
    }
    return count;
}

std::vector<ChronicleSaves> FindChronicleSaves(const fs::path &own) {
    // Where Chronicle keeps its saves when not run from a folder of its own: the player's data folder, which in its Flatpak is the app's.
    std::vector<fs::path> places;
#ifdef _WIN32
    if (const auto local = Environment("LOCALAPPDATA")) {
        places.push_back(*local / "chronicle" / "save");
    }
#else
    if (const auto home = Environment("HOME")) {
        places.push_back(*home / ".var" / "app" / "org.themoonpeople.Chronicle" / "data" / "chronicle" / "save");
        places.push_back(*home / ".local" / "share" / "chronicle" / "save");
    }
    if (const auto xdg = Environment("XDG_DATA_HOME"); xdg && xdg->is_absolute()) {
        places.push_back(*xdg / "chronicle" / "save");
    }
#endif
    std::vector<ChronicleSaves> found;
    for (const fs::path &place : places) {
        if (Same(place, own) || std::ranges::any_of(found, [&](const ChronicleSaves &each) { return Same(each.folder, place); })) {
            continue;
        }
        if (const int count = CountSaves(place); count > 0) {
            found.push_back({place, count});
        }
    }
    return found;
}

std::optional<ChronicleSaves> ChronicleSavesIn(const fs::path &picked) {
    // The folder picked may be Chronicle's own, its save folder, or saves/ inside that.
    const fs::path folder = picked.lexically_normal();
    for (const fs::path &candidate : {folder / "save", folder, folder.parent_path()}) {
        if (const int count = CountSaves(candidate); count > 0) {
            return ChronicleSaves{candidate, count};
        }
    }
    return std::nullopt;
}

bool CopyChronicleSaves(const fs::path &from, const fs::path &own, std::string &error, fs::path *kept_aside) {
    if (Same(from, own)) {
        error = "That's this game's own save folder.";
        return false;
    }
    if (CountSaves(own) > 0) {
        error = "There are saves here already, which copying would mix with Chronicle's. Move them elsewhere first to copy Chronicle's instead.";
        return false;
    }
    const fs::path source = from / "saves";
    const fs::path staging = own / kStaging;
    std::error_code failed;
    // The copy: whole, regular files only (a link could lead anywhere), before anything of this game's is touched. A staging folder left by an
    // earlier copy that stopped is the launcher's own.
    fs::remove_all(staging, failed);
    fs::create_directories(staging, failed);
    if (failed) {
        error = std::format("Can't make {}: {}.", ToUtf8(staging), failed.message());
        return false;
    }
    std::uintmax_t bytes = 0;
    for (fs::recursive_directory_iterator it(source, fs::directory_options::none, failed), end; !failed && it != end; it.increment(failed)) {
        std::error_code each;
        if (it->is_symlink(each)) {
            it.disable_recursion_pending();
            continue;
        }
        const fs::path into = staging / it->path().lexically_relative(source);
        if (it->is_directory(each)) {
            fs::create_directories(into, each);
        } else if (it->is_regular_file(each)) {
            bytes += it->file_size(each);
            if (bytes > kMostBytes) {
                error = "Chronicle's saves folder holds far more than saves: nothing was copied.";
                fs::remove_all(staging, each);
                return false;
            }
            fs::copy_file(it->path(), into, fs::copy_options::overwrite_existing, each);
        }
        if (each) {
            error = std::format("Can't copy {}: {}. Nothing was changed.", ToUtf8(it->path()), each.message());
            fs::remove_all(staging, each);
            return false;
        }
    }
    if (failed) {
        error = std::format("Can't read {}: {}. Nothing was changed.", ToUtf8(source), failed.message());
        fs::remove_all(staging, failed);
        return false;
    }

    // In place: a saves/ already here holds no saves, but may hold something, so it's kept aside rather than deleted.
    const fs::path          saves = own / "saves";
    std::optional<fs::path> moved;
    if (fs::exists(fs::symlink_status(saves, failed))) {
        fs::path aside = own / kAside;
        for (int n = 2; fs::exists(fs::symlink_status(aside, failed)); n++) {
            aside = own / std::format("{}-{}", kAside, n);
        }
        fs::rename(saves, aside, failed);
        if (failed) {
            error = std::format("Can't move {} aside: {}. Nothing was changed.", ToUtf8(saves), failed.message());
            std::error_code ignored;
            fs::remove_all(staging, ignored);
            return false;
        }
        moved = aside;
    }
    fs::rename(staging, saves, failed);
    if (failed) {
        std::error_code ignored;
        if (moved) {
            fs::rename(*moved, saves, ignored);
        }
        error = std::format("Can't put the saves in place in {}: {}. The copy is in {}.", ToUtf8(own), failed.message(), ToUtf8(staging));
        return false;
    }
    if (moved && kept_aside != nullptr) {
        *kept_aside = *moved;
    }
    return true;
}

} // namespace noktus::launcher
