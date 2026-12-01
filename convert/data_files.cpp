#include "data_files.hpp"

#include <system_error>

namespace noktus::convert {

namespace fs = std::filesystem;

fs::path FromName(std::string_view name) {
    return fs::path(std::u8string(reinterpret_cast<const char8_t *>(name.data()), name.size()));
}

bool PlainName(std::string_view name) {
    if (name.empty() || name.front() == '/' || name.find('\\') != std::string_view::npos || name.find(':') != std::string_view::npos) {
        return false;
    }
    for (std::size_t at = 0;;) {
        const std::size_t      slash = name.find('/', at);
        const std::string_view part = name.substr(at, slash - at);
        if (part.empty() || part == "." || part == "..") {
            return false;
        }
        if (slash == std::string_view::npos) {
            return true;
        }
        at = slash + 1;
    }
}

std::optional<std::string> RelativeName(std::string_view document, std::string_view level) {
    std::vector<std::string_view> parts;
    const auto                    add = [&parts](std::string_view path) {
        for (std::size_t at = 0;;) {
            const std::size_t      slash = path.find('/', at);
            const std::string_view part = path.substr(at, slash - at);
            if (part == "..") {
                if (parts.empty()) {
                    return false;
                }
                parts.pop_back();
            } else if (!part.empty() && part != ".") {
                parts.push_back(part);
            }
            if (slash == std::string_view::npos) {
                return true;
            }
            at = slash + 1;
        }
    };
    const std::size_t slash = document.rfind('/');
    if (!add(slash == std::string_view::npos ? std::string_view() : document.substr(0, slash)) || !add(level)) {
        return std::nullopt;
    }
    std::string path;
    for (const std::string_view part : parts) {
        path += path.empty() ? "" : "/";
        path += part;
    }
    return path;
}

DataFiles::DataFiles(const fs::path &data) {
    std::error_code error;
    if (fs::is_regular_file(data, error)) {
        archive_ = std::make_unique<StoredArchive>(data);
        std::size_t index = 0;
        for (const StoredFile &file : archive_->files()) {
            if (!file.name.ends_with('/')) { // a folder's own entry, which pack never writes
                files_.push_back({file.name, file.size, index});
            }
            index++;
        }
        return;
    }
    if (!fs::is_directory(data, error)) {
        Fail("{} is neither a data folder nor a data.zip", Text(data));
    }
    folder_ = data;
    // Symbolic links aren't followed: what's exported is what's in the folder.
    for (fs::recursive_directory_iterator it(data, error), end; !error && it != end; it.increment(error)) {
        if (it->is_symlink(error) || !it->is_regular_file(error)) {
            continue;
        }
        const std::u8string name = it->path().lexically_relative(data).generic_u8string();
        files_.push_back({std::string(name.begin(), name.end()), it->file_size(error), 0});
    }
    if (error) {
        Fail("can't list {}: {}", Text(data), error.message());
    }
}

Bytes DataFiles::Read(const File &file, std::uint64_t most) const {
    if (archive_) {
        return archive_->Read(file.index, most);
    }
    if (file.size > most) {
        Fail("{} is {} bytes, more than the {} expected", file.name, file.size, most);
    }
    return ReadWhole(folder_ / FromName(file.name));
}

} // namespace noktus::convert
