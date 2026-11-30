#include "disc_search.hpp"

#include <exception>
#include <string>
#include <system_error>
#include <utility>

#include "bytes.hpp"
#include "disc.hpp"
#include "index.hpp"
#include "raw.hpp"

namespace noktus::convert {

namespace fs = std::filesystem;

bool IsSupportedDisc(const fs::path &source) {
    try {
        CheckSupported(OpenDisc(source));
        return true;
    } catch (const std::exception &) {
        // Not a disc, another release, cut short or unreadable: none of them one to set up from unasked.
        return false;
    }
}

namespace {

struct Search {
    std::vector<fs::path> leave_out; // made canonical, to compare with
    std::stop_token       stop;
    std::vector<fs::path> found;

    // Whether `path` is one of leave_out or inside one.
    bool LeftOut(const fs::path &path) const {
        std::error_code error;
        const fs::path  same = fs::weakly_canonical(path, error);
        for (const fs::path &folder : leave_out) {
            const fs::path relative = same.lexically_relative(folder);
            if (!relative.empty() && *relative.begin() != "..") {
                return true;
            }
        }
        return false;
    }

    void Consider(const fs::path &candidate) {
        std::error_code error;
        fs::path        same = fs::weakly_canonical(candidate, error);
        if (error) {
            same = candidate;
        }
        for (const fs::path &known : found) {
            std::error_code known_error;
            if (fs::equivalent(known, same, known_error)) {
                return;
            }
        }
        if (IsSupportedDisc(same)) {
            found.push_back(same);
        }
    }

    void In(const fs::path &folder, int depth) {
        if (stop.stop_requested() || LeftOut(folder)) {
            return;
        }
        if (HoldsDiscFiles(folder)) {
            Consider(folder);
        }
        std::vector<fs::path> below;
        std::error_code       error;
        // Links aren't followed into, so a link back up can't loop; a linked image is still read.
        for (fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, error), end;
             !error && it != end && !stop.stop_requested(); it.increment(error)) {
            std::error_code entry_error;
            if (it->is_regular_file(entry_error) && IsImageName(it->path()) && !LeftOut(it->path())) {
                Consider(it->path());
            } else if (depth > 0 && it->is_directory(entry_error) && !it->is_symlink(entry_error)) {
                below.push_back(it->path());
            }
        }
        for (const fs::path &next : below) {
            In(next, depth - 1);
        }
    }

    // Whether `folder` holds DATA.DAT and DATA.HD2, as a disc's root does: a mounted disc, or a copy of its files.
    static bool HoldsDiscFiles(const fs::path &folder) {
        bool            data = false;
        bool            index = false;
        std::error_code error;
        for (fs::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
            std::error_code entry_error;
            if (!it->is_regular_file(entry_error)) {
                continue;
            }
            const std::string name = Text(it->path().filename());
            data = data || SameFolded(name, "DATA.DAT");
            index = index || SameFolded(name, "DATA.HD2");
        }
        return data && index;
    }

    static bool IsImageName(const fs::path &file) {
        return SameFolded(Text(file.extension()), ".iso");
    }
};

} // namespace

std::vector<fs::path> FindDiscs(std::span<const fs::path> folders, int depth, std::span<const fs::path> leave_out, std::stop_token stop) {
    Search search{.stop = std::move(stop)};
    for (const fs::path &folder : leave_out) {
        std::error_code error;
        if (!folder.empty()) {
            search.leave_out.push_back(fs::weakly_canonical(folder, error));
        }
    }
    for (const fs::path &folder : folders) {
        std::error_code error;
        if (fs::is_directory(folder, error)) {
            search.In(folder, depth);
        }
    }
    return std::move(search.found);
}

} // namespace noktus::convert
