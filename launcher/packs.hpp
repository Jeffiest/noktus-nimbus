#pragma once

#include <string>
#include <vector>

#include "places.hpp"

namespace noktus::launcher {

/** A datapack the game can load: a folder of the player's, or one that comes with the game. */
struct Pack {
    std::string folder;      /**< Its folder's name, which datapacks.json names it by. */
    std::string name;        /**< modpack.json's, or the folder's. */
    std::string version;
    std::string author;
    std::string description;
    bool        shipped = false; /**< One that comes with the game. */
    bool        player = false;  /**< In the player's folder, which wins over a shipped one of the same name. */
    bool        on = false;
    bool        missing = false; /**< datapacks.json names it, but no folder holds it. */
};

struct PackList {
    std::vector<Pack> packs;   /**< Those switched on first, in datapacks.json's order, then the rest by name. */
    std::string       problem; /**< Why datapacks.json couldn't be read, if it couldn't: the game then loads none. */
    bool              defaults = false; /**< The player has no datapacks.json: these are the packs the game turns on by itself. */
};

/** Every pack there is, and which the game loads. */
PackList ReadPacks(const Places &places);

/** Writes datapacks.json with the packs switched on, in this order, keeping anything else it holds. False, with the reason, if it can't. */
bool WritePacks(const Places &places, const std::vector<Pack> &packs, std::string &error);

} // namespace noktus::launcher
