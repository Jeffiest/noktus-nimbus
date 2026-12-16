#pragma once

#include <array>
#include <string>

#include "common.h"
#include "ui/node/screen_values.hpp"

namespace dc::game {

/**
 * Describes one item icon flying from where the party picked it up to the
 * inventory slot it lands in.
 */
struct MENU_AUTO_GET_ICON {
    float x;      /**< Screen x the icon draws at, eased toward the slot. */
    float y;      /**< Screen y the icon draws at, eased toward the slot. */
    s16   item;   /**< Item the icon stands for; not positive while the slot is free. */
    s16   slot;   /**< Quick item slot the icon is flying to. */
    s16   volume; /**< Item volume the slot takes when the icon lands. */
    u8    unk_0E[2];
};

STATIC_ASSERT(sizeof(MENU_AUTO_GET_ICON) == 0x10);

/**
 * Flies the icons of newly collected items into the inventory.
 */
class CMenuIconAutoGet {
public:
    MENU_AUTO_GET_ICON icon[3]; /**< Icons that can be in flight at once. */

    /**
     * Reports whether an icon is still flying to its slot.
     */
    int IsMoveIcon();

    /**
     * Counts the icons already flying with one item.
     */
    int IsSameItem(int item);

    /**
     * Counts the icons flying to one slot with one item.
     */
    int GetMoveIconGole(int slot, int item);

    /**
     * Gives a free slot among the three flying icons, or -1.
     */
    int GetSpace();

    /**
     * Advances the flying icons towards the active items' slots, puts what lands into the inventory, and reports activity.
     */
    int IconAutoMove(const std::array<ui::node::Rect2, 3> &slots);

    /**
     * Starts one icon flying from a position to a slot.
     */
    void IconMoveTarSet(int index, int slot, int item, int count, float x, float y);

    /**
     * Sets the values of the icons part-way through their flight, for a screen's parts repeated over them (game:item_menu's).
     */
    void SetIcons(ui::node::ScreenValues &values, const std::string &over) const;
};

} // namespace dc::game
