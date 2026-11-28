#pragma once

// Reading a release's ZIP for the launcher's updates (docs/LAUNCHER_PLAN.md, slice 9): its index, and each file stored or deflated, which is
// what PowerShell's Compress-Archive and Python's zipfile write. Deflate (RFC 1951) is undone here, written for Noktus rather than borrowed.

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "bytes.hpp"

namespace noktus::launcher {

struct ZipEntry {
    std::string   stored;          // the name as the archive gives it
    std::string   name;            // as a safe relative path, '/' between its parts; empty if it isn't one (see SafeName)
    bool          folder = false;  // a folder's own entry, which holds nothing
    bool          link = false;    // a symbolic link, which an update never makes
    bool          executable = false;
    std::uint16_t method = 0;      // 0 stored, 8 deflated
    std::uint32_t crc = 0;
    std::uint64_t packed = 0;      // its bytes in the archive
    std::uint64_t size = 0;        // its bytes once undone
    std::uint64_t header = 0;      // where its local header is
};

/** The archive's files, from its central directory, ZIP64 or not. A convert::Failure if it isn't a ZIP this reads. */
std::vector<ZipEntry> ReadZipIndex(std::ifstream &zip);

/** One file's bytes, undone and CRC-checked. A convert::Failure if they can't be. */
convert::Bytes ReadZipEntry(std::ifstream &zip, const ZipEntry &entry);

/** RFC 1951's raw deflate undone, into exactly `size` bytes: a convert::Failure if the stream is malformed or makes any other number. */
convert::Bytes Inflate(std::span<const unsigned char> deflated, std::size_t size);

/**
 * A stored name as a relative path that stays inside the folder it's unpacked in, on Windows and elsewhere: '\' read as '/', no leading '/',
 * no "..", no drive or stream (':'), none of the characters or device names Windows refuses, nor a part ending in a dot or space, which
 * Windows would trim into another name, nor '~', which could be another file's short name there (DATAPA~1). Empty and "." parts are dropped. Nothing if it isn't safe.
 */
std::optional<std::string> SafeName(std::string_view stored);

} // namespace noktus::launcher
