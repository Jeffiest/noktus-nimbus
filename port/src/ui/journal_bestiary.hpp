#pragma once

#include <string>
#include <utility>
#include <vector>

/**
 * The journal's bestiary: every monster the table names, each one "???" until seen, then its profile,
 * the elements and party members it takes most from, and what it carries once one is defeated
 * (journal/bestiary.hpp keeps what has been met). A catalogue (docs/UI_FRAMEWORK.md, section 11).
 */
namespace dc::ui::journal_bestiary {

/**
 * Opens the bestiary, reading the monsters' names from the dungeon's messages.
 */
void Open();

/**
 * Reads the pad. Returns true when the player backs out to the Journal menu.
 */
bool HandleKey();

void Draw();

/**
 * The page arrow at (x, y): -1 back, 1 on, 0 for none.
 */
int PageArrowAt(float x, float y);

/**
 * Appends the bestiary's localization keys and their default English strings to out.
 */
void AppendStrings(std::vector<std::pair<std::string, std::string>> &out);

} // namespace dc::ui::journal_bestiary
