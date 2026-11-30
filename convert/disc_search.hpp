#pragma once

// Finding the player's disc without asking them: which disc images and folders in a few places are a Dark Cloud disc this game can be set
// up from. Where to look is the caller's (the launcher's: beside the game, and inserted or mounted discs); this only looks.

#include <filesystem>
#include <span>
#include <stop_token>
#include <vector>

namespace noktus::convert {

/** Whether `source`, an image or a folder, is a disc OpenDisc reads and CheckSupported takes (the PAL release). */
bool IsSupportedDisc(const std::filesystem::path &source);

/**
 * The supported discs in `folders`: each folder itself if it holds the disc's files, its .iso images, and the same in its subfolders down to
 * `depth` levels. What's in `leave_out` (or inside it) is neither a disc nor looked into. Each disc once, in the order found; a folder that's
 * missing or can't be read is passed over. Stopped, it returns what it had found.
 */
std::vector<std::filesystem::path> FindDiscs(std::span<const std::filesystem::path> folders, int depth,
                                             std::span<const std::filesystem::path> leave_out = {}, std::stop_token stop = {});

} // namespace noktus::convert
