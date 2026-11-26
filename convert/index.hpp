#pragma once

// DATA.HD2: the index of every file on the disc, as the game reads it. 32-byte records (where its name is, three words the game doesn't
// use, then offset, size, first sector and sector count), then the names. The game looks files up by name with an ASCII-only case
// fold, front to back, so a name listed twice is only ever found the first time.

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace noktus::convert {

struct Entry {
    std::string   name;    /**< As the index spells it, with forward slashes. */
    std::string   path;    /**< Folded, as the data keeps it. */
    std::uint32_t size = 0;
    std::uint32_t sector = 0;
    std::uint32_t sectors = 0;
};

/** Every record, in the index's order. */
std::vector<Entry> ReadIndex(std::span<const unsigned char> index);

/** The first record of each path: those the game can reach, in order. */
std::vector<const Entry *> Reachable(const std::vector<Entry> &entries, std::vector<const Entry *> *unreached = nullptr);

/**
 * The key a path is kept under: forward slashes, no leading slash, A to Z folded to a to z and nothing else, as the game compares. Where
 * the file system can't be trusted with other bytes (Windows, macOS), a byte past ASCII is written %xx.
 */
std::string FoldPath(std::string_view path);
bool        SameFolded(std::string_view a, std::string_view b);

/** A path inside the data: no empty, "." or ".." part, no drive, no trailing slash. */
bool SafeRelative(std::string_view path);

inline constexpr std::uint64_t kSector = 2048;
inline std::uint64_t           SectorsFor(std::uint64_t bytes) { return (bytes + kSector - 1) / kSector; }

} // namespace noktus::convert
