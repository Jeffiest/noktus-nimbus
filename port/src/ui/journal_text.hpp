#pragma once

#include <string>

namespace dc::ui::journal_text {

/**
 * A party member's name as the player has it, as the message window fills it in for {nameN}: the
 * player may rename them. Empty with no save loaded.
 */
std::string PartyName(int chara);

/**
 * An item's name in the current language: a custom item's from its document, retail's from the game's
 * messages. Empty for no item (-1) or one with no name.
 */
std::string ItemName(int number);

} // namespace dc::ui::journal_text
