#pragma once

#include <string>
#include <string_view>

/**
 * The enemies as data (docs/ENEMIES.md): an ID for each species, and each dungeon's floor lists
 * (enemies/floors.hpp). The species are retail's monster table's entries (MonstorTable).
 */
namespace dc::enemies {

/**
 * The ID the enemy documents name a monster table entry by ("vanilla:cave_bat"); empty for none.
 */
std::string SpeciesId(int entry);

/**
 * The monster table entry an ID names, -1 for none.
 */
int SpeciesEntry(std::string_view id);

} // namespace dc::enemies
