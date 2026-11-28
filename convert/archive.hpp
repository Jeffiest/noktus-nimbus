#pragma once

// data.zip: the whole data folder in one stored (uncompressed) ZIP, which the game reads in place of the loose files, so that it opens one
// file rather than thousands (on Windows an antivirus scans each open). Classic ZIP while the archive fits it, ZIP64 records where it doesn't.
// Laid out exactly as Chronicle's `dcdata pack` lays it out, so that either tool's archive of the same folder is the same bytes.

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string_view>

#include "bytes.hpp"
#include "raw.hpp"

namespace noktus::convert {

/**
 * Packs every regular file under `data` (symbolic links left out) into a stored ZIP at `zip`, replacing what's there only once the archive is
 * whole: it's written as `zip` + ".part" first. Files are read on `threads` threads (0: the machine's, up to 16). Returns the archive's size.
 * A Failure says why it couldn't; stopping through Report::progress is one too, and leaves no .part behind.
 */
std::uint64_t PackData(const std::filesystem::path &data, const std::filesystem::path &zip, const Report &report, unsigned threads = 0);

/**
 * One file of a stored ZIP archive (ZIP64 or not), found by its folded path, its CRC-32 checked; none if the archive doesn't hold it. A
 * Failure if the archive is malformed, the file is compressed or encrypted, or it's larger than `most` bytes.
 */
std::optional<Bytes> ReadStored(const std::filesystem::path &zip, std::string_view name, std::uint64_t most = UINT64_MAX);

} // namespace noktus::convert
