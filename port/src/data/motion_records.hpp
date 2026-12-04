#pragma once

/**
 * @file
 * Route C's motions (Chronicle roadmap/ROUTE_C_M4.md, C5): a motion's, weights' or bind pose's records as the converter published them in
 * motion_records.bin, for CreateAnimeDataEX to build the game's key lists and bind matrices from instead of the disc's file: each channel's
 * frame, target, type and key count, its keys' eight words each in order; a bind pose's matrices' words.
 */

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace dc::data::motion_records {

struct Records {
    std::string                               alias;
    bool                                      bind = false;
    std::vector<std::array<std::uint32_t, 4>> channels; /**< frame, target, type, key count */
    std::vector<std::array<std::uint32_t, 8>> keys;     /**< Every channel's keys, in order: Mot_Key's words. */
    std::vector<std::uint32_t>                matrices; /**< A bind pose's: sixteen words a matrix. */
};

/** The records of the loaded motion, weights or bind pose at `bytes`, if the data has them whole (their keys as many as the channels say). */
std::shared_ptr<const Records> Find(const void *bytes);

/** Where records differ from the file the game would read (`size` bytes at `bytes`), as CreateAnimeDataEX reads it: or nothing. */
std::string Differ(const Records &records, const void *bytes, std::size_t size);

} // namespace dc::data::motion_records
