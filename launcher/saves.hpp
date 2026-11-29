#pragma once

// Saves from Chronicle, the port this game grew from: the same game writes the same saves, so a player who played it can carry on here. A
// save folder holds saves/: a folder for each save (1, 2, ... and autosave) with its save.dat and what goes with it, and state.json beside
// them. Chronicle's are copied, never moved or changed.

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace noktus::launcher {

/** A save folder of Chronicle's with saves in it. */
struct ChronicleSaves {
    std::filesystem::path folder; /**< The save folder, which holds saves/. */
    int                   count = 0;
};

/** How many saves a save folder holds: the folders in its saves/ with a save.dat. */
int CountSaves(const std::filesystem::path &save);

/** Chronicle's save folders on this computer where it keeps them by itself (its Flatpak's, the player's data folder), with saves in them,
 * other than `own`, this game's. */
std::vector<ChronicleSaves> FindChronicleSaves(const std::filesystem::path &own);

/** The saves in a folder the player picked: a copy of Chronicle (with save/ in it), its save folder, or the saves/ folder itself. */
std::optional<ChronicleSaves> ChronicleSavesIn(const std::filesystem::path &picked);

/**
 * Copies the saves in `from` into `own`, this game's save folder, which must have none of its own yet: they're copied whole first, then put
 * in place, and a saves/ already there with no saves in it is kept aside as saves.before-chronicle, named in `kept_aside`. Nothing in `from`
 * is changed. False, with the reason, if it can't.
 */
bool CopyChronicleSaves(const std::filesystem::path &from, const std::filesystem::path &own, std::string &error,
                        std::filesystem::path *kept_aside = nullptr);

} // namespace noktus::launcher
