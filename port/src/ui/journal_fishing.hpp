#pragma once

#include <string>
#include <utility>
#include <vector>

/**
 * The journal's fish: every species the fishing framework has, each one "???" until caught, then its
 * records, where and at what time of day it bites, and the baits it likes. A catalogue
 * (docs/UI_FRAMEWORK.md, section 11) on the fishing framework's records and places (fishing/host.hpp).
 */
namespace dc::ui::journal_fishing {

/**
 * Opens the page at its first species.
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
 * Appends the page's localization keys and their default English strings to out.
 */
void AppendStrings(std::vector<std::pair<std::string, std::string>> &out);

} // namespace dc::ui::journal_fishing
