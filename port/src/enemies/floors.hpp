#pragma once

#include <filesystem>
#include <span>

/**
 * Each dungeon's floor lists (docs/ENEMIES.md): the monster species a floor lays out,
 * front and back, which the dungeon loads as the floor starts and the journal's bestiary tells. Read from
 * gameplay/enemies/floors.json as the item documents are, patched by each pack's floors.patch.json, or as
 * compiled (monstorunit_floor_data.inc's BtEnemyLayoutList). See docs/ENEMIES.md.
 */
namespace dc::enemies {

/**
 * The most species a floor loads: a monster unit's kinds (CMonstorUnit::model).
 */
inline constexpr int kMostFloorSpecies = 9;

/**
 * Reads the floor lists from the documents, else as compiled.
 */
void LoadFloors();

/**
 * How many floors a dungeon's lists have, 0 for none.
 */
int FloorCount(int dungeon);

/**
 * The monster table entries a floor (counted from 0, as cur_floor) lays out, its back side's for back,
 * in the order they load; none for a floor that lays out none (most story floors, and a back side the
 * floor hasn't) or past the dungeon's floors.
 */
std::span<const int> FloorSpecies(int dungeon, int floor, bool back);

/**
 * Writes the lists as compiled to directory/gameplay/enemies/floors.json. False when it cannot.
 */
bool ExportFloors(const std::filesystem::path &directory);

} // namespace dc::enemies
