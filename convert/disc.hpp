#pragma once

// The player's disc: an ISO 9660 image, or a folder of its files (the disc itself, mounted, or a copy). The game's data is two files at its
// root: DATA.HD2, the index of every file, and DATA.DAT, their bytes.

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "bytes.hpp"

namespace noktus::convert {

/** Where a file's bytes are: a file of their own, or a run of an image. */
struct Extent {
    std::filesystem::path file;
    std::uint64_t         offset = 0;
    std::uint64_t         size = 0;
};

struct Disc {
    std::filesystem::path source;
    bool                  image = false; /**< An ISO 9660 image rather than a folder. */
    Extent                data;          /**< DATA.DAT */
    Extent                index;         /**< DATA.HD2 */
};

/** The disc at `source`, or a Failure saying why it isn't one. */
Disc OpenDisc(const std::filesystem::path &source);

/** Reads parts of one file; each thread keeps its own. */
class Reader {
public:
    explicit Reader(const std::filesystem::path &file);
    void Read(std::uint64_t offset, unsigned char *into, std::size_t size);

private:
    std::filesystem::path file_;
    std::ifstream         stream_;
    std::uint64_t         size_ = 0;
};

Bytes ReadExtent(const Extent &extent);

} // namespace noktus::convert
