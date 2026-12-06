#pragma once

// Standard motions (docs/STANDARD_MOTIONS.md): a motion file's every channel and key, its whole timeline, as one standard glTF 2.0 binary
// (.glb), from which the game's key lists come back word for word (port/src/data/standard_motions.hpp reads it).
//
// Rotation, scale and translation channels are glTF animation channels on nodes named "frame_<n>": key times the frame / 30 seconds,
// LINEAR as the game interpolates them (QuatSlerp, sceVu0InterVectorXYZ), rotations ordered as glTF orders a quaternion (-v1, -v2, -v3, v0)
// and not normalised, as the game reads them (the PAL disc's are unit within 7e-7, measured 2026-12-05). What glTF has no channel for in a file of its own
// (cameras, materials, visibility, vertices, a .mot's weights) and any channel glTF can't hold exactly keeps the game's words in buffer views
// that the document's "extras" name, with every channel's row and every key's three words after its frame.

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

#include "bytes.hpp"

namespace noktus::convert {

/** The motion whose records are `words` (MotionRecords: `channels` rows of four words, then every key's eight words) as a .glb. */
Bytes MotionGlb(std::span<const std::uint32_t> words, std::size_t channels);

/** Where it lies in the data: "motions/<FNV-1a of its words>-<how many>.glb", so a motion the disc holds in several files is one file. */
std::string MotionGlbPath(std::span<const std::uint32_t> words);

/** Whether `path` is named as MotionGlbPath names a motion's file: the converter removes only those it no longer writes. */
bool IsMotionGlbPath(std::string_view path);

} // namespace noktus::convert
