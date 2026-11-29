#pragma once

#include <cstdint>
#include <optional>

#include "save/extension.hpp"

/**
 * What the player has met of the monsters, for the journal's bestiary: each of the monster table's
 * entries (MonstorTable) once one is seen, how many have been defeated, and in which dungeons. Kept per
 * save in chronicle.dat's BSTY chunk (save/extension.hpp); a new game and a save without the chunk have
 * met none.
 */
namespace dc::journal::bestiary {

/**
 * What the player has met of one monster table entry.
 */
struct Record {
    bool          seen = false;
    int           defeated = 0;
    std::uint8_t  dungeons = 0; /**< A bit for each dungeon (selectMapNo) it was seen in. */
};

/**
 * Notes that the floor's kind of monster slot (CMonstorUnit::model, a monster's base_model) was set up
 * from MonstorTable[entry].
 */
void NoteFloorKind(int slot, int entry);

/**
 * Notes that a monster of the floor's kind slot was seen, in the dungeon being played: its name shown
 * on locking on, or a hit landed, as the bosses can't be locked onto.
 */
void NoteSeen(int slot);

/**
 * Notes that a monster of the floor's kind slot was defeated, which sees it too.
 */
void NoteDefeated(int slot);

/**
 * What the player has met of MonstorTable[entry].
 */
Record Of(int entry);

/**
 * Registers the BSTY chunk with the save.
 */
void RegisterSaveChunk();

/**
 * The chunk a save would keep, nothing when nothing has been seen; and taking one back, null for none.
 * The registered chunk's writer and reader, here for tests.
 */
std::optional<save::ExtensionChunk> SaveChunk();
void                                LoadChunk(const save::ExtensionChunk *chunk);

} // namespace dc::journal::bestiary
