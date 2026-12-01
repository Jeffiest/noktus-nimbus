#pragma once

// The data's files as an export reads them: from a data folder, or the data.zip the game reads in its place.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "archive.hpp"
#include "bytes.hpp"

namespace noktus::convert {

/** A name the archive or folder keeps ('/' between parts) as a path. */
std::filesystem::path FromName(std::string_view name);

/** A name an export can write under its folder: relative, '/' between plain parts. An archive or a folder could hold any other. */
bool PlainName(std::string_view name);

/** A name a file of the data gives relative to its own folder, from the data's root, any ".." taken back; none if it climbs out. */
std::optional<std::string> RelativeName(std::string_view file, std::string_view relative);

/** The data's files, from a folder or its data.zip, by name ('/' between parts, as the archive has them). Several threads may read at once. */
class DataFiles {
public:
    explicit DataFiles(const std::filesystem::path &data);

    struct File {
        std::string   name;
        std::uint64_t size = 0;
        std::size_t   index = 0; /**< In the archive. */
    };

    const std::vector<File> &files() const { return files_; }

    /** A file's bytes; a Failure if it's larger than `most`. */
    Bytes Read(const File &file, std::uint64_t most = UINT64_MAX) const;

private:
    std::unique_ptr<StoredArchive> archive_;
    std::filesystem::path          folder_;
    std::vector<File>              files_;
};

} // namespace noktus::convert
