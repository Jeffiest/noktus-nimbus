#pragma once

namespace dc::ui {

struct MenuPointerTake;

/**
 * Notes that the pause menu was drawn this tick, so its screen takes the mouse next tick.
 */
void MenuMouseNoteBattleMenu();

/**
 * Draws the Journal reading pointer and item-discard confirmation over the pause menu.
 */
void MenuMouseDrawOverlay();

/**
 * The Journal (menu_manual.cpp) as the pointer at (x, y) works it, from the battle menu's or the Georama menu's pointer: a category or
 * entry clicked, the catalogues' wheel and page arrows, a pack's page taking the pointer itself, the right button as Circle.
 */
void JournalPointer(const MenuPointerTake &take, float x, float y);

} // namespace dc::ui
