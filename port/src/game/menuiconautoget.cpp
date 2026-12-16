#include "menuiconautoget.hpp"

#include <array>
#include <cmath>
#include <cstring>
#include <format>
#include <iterator>
#include <string>

#include "menu_draw.hpp"
#include "menu_tree.hpp"
#include "savedata.hpp"

namespace dc::game {

int CMenuIconAutoGet::IsMoveIcon() {
    int moving = 0;

    for (const MENU_AUTO_GET_ICON &entry : icon) {
        if (entry.item > 0) {
            moving = 1;
        }
    }

    return moving;
}

int CMenuIconAutoGet::IsSameItem(int item) {
    int found = 0;

    for (const MENU_AUTO_GET_ICON &entry : icon) {
        if (item == entry.item) {
            found++;
        }
    }

    return found;
}

int CMenuIconAutoGet::GetMoveIconGole(int slot, int item) {
    int found = 0;

    for (const MENU_AUTO_GET_ICON &entry : icon) {
        if (slot == entry.slot && item == entry.item) {
            found++;
        }
    }

    return found;
}

int CMenuIconAutoGet::GetSpace() {
    for (int i = 0; i < 3; i++) {
        if (icon[i].item < ITEM_ATTACH_START) {
            return i;
        }
    }

    return -1;
}

int CMenuIconAutoGet::IconAutoMove(const std::array<ui::node::Rect2, 3> &slots) {
    int             moving = 0;
    CDngStatusData *dungeon_status = SaveData->GetDngStatus();
    ITEM_PACK      &pack = dungeon_status->item_pack;

    for (MENU_AUTO_GET_ICON &entry : icon) {
        if (entry.item > 0) {
            moving = 1;
            const ui::node::Rect2 &goal = slots[entry.slot];
            entry.x += (goal.x - entry.x) / 4.0f;
            entry.y += (goal.y - entry.y) / 4.0f;

            if (std::abs(entry.x - goal.x) < 4.0f) {
                int slot = entry.slot;

                if (pack.quick_item_slot[slot] <= 0) {
                    pack.quick_item_slot[slot] = entry.item;
                    pack.quick_item_qty[slot] = 1;
                    dungeon_status->active_item_vol[slot] = entry.volume;
                } else {
                    pack.quick_item_qty[slot]++;
                }

                // A cleared icon reads back as item -1, which marks the slot free.
                std::memset(&entry, -1, sizeof(entry));
            }
        }
    }

    return moving;
}

void CMenuIconAutoGet::IconMoveTarSet(int index, int slot, int item, int count, float x, float y) {
    icon[index].slot = static_cast<s16>(slot);
    icon[index].item = static_cast<s16>(item);
    icon[index].volume = static_cast<s16>(count);
    icon[index].x = x;
    icon[index].y = y;
}

void CMenuIconAutoGet::SetIcons(ui::node::ScreenValues &values, const std::string &over) const {
    for (std::size_t i = 0; i < std::size(icon); i++) {
        const MENU_AUTO_GET_ICON &entry = icon[i];
        const std::string         under = std::format("{}.{}.", over, i);
        bool                      shown = false;
        // A landed icon's place is no number, so it's read only of one in flight.
        if (entry.item >= ITEM_DUNGEON_START) {
            const int x = static_cast<int>(entry.x);
            const int y = static_cast<int>(entry.y);
            shown = SetItemIcon(values, under + "icon.", entry.item, y, 0, 640, 128, 0);
            values.Set(under + "icon.position", ui::node::Vec2{static_cast<float>(x), static_cast<float>(y)});
        }
        values.Set(under + "shown", shown);
    }
}

} // namespace dc::game
