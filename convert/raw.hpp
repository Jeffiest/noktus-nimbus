#pragma once

// The converter's first stage: the disc's files as the game reads them, each at its folded path in the data folder, then what the game
// needs fixed or added beside them (normalized/, a few files under their PAL names on NTSC discs), a copy of the index (data.hd2), and which
// release the disc is and which languages it carries (languages.json).

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

#include "disc.hpp"

namespace noktus::convert {

struct RawProgress {
    std::uint64_t bytes = 0;       /**< Copied, or already there. */
    std::uint64_t total_bytes = 0;
    std::size_t   files = 0;
    std::size_t   total_files = 0;
};

struct Report {
    /** A line for the player's log. */
    std::function<void(std::string_view)> say = [](std::string_view) {};
    /** Called a few times a second while files are copied; false stops the stage. */
    std::function<bool(const RawProgress &)> progress = [](const RawProgress &) { return true; };
};

struct RawSummary {
    std::size_t   files = 0;   /**< The files the game can reach. */
    std::size_t   written = 0; /**< Copied this time. */
    std::size_t   kept = 0;    /**< Already there at their size, from an earlier run. */
    std::uint64_t bytes = 0;
    std::string   release;
};

/**
 * Fails, saying why, if the disc is a release Noktus doesn't support (an NTSC one), so a caller can refuse it before touching anything.
 * ExtractRaw checks too.
 */
void CheckSupported(const Disc &disc);

/**
 * Writes the disc's files into `data`. A file already there at its size is kept, so a stopped run carries on. Copies on `threads`
 * threads (0: the machine's, up to 16). A Failure says what went wrong; stopping through Report::progress is one too.
 */
RawSummary ExtractRaw(const Disc &disc, const std::filesystem::path &data, const Report &report, unsigned threads = 0);

} // namespace noktus::convert
