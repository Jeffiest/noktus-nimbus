#include "ui/menu_mouse.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <numbers>
#include <span>
#include <string_view>

#include "battlemenu.hpp"
#include "battlemenu/internal.hpp"
#include "battlemenu/main_ring.hpp"
#include "clsmes.hpp"
#include "dialog/npc.hpp"
#include "dngstatusdata.hpp"
#include "editmenu.hpp"
#include "editpartsinfo.hpp"
#include "gamepad.hpp"
#include "itemdata.hpp"
#include "memcard.hpp"
#include "menu_draw.hpp"
#include "menu_dungeon.hpp"
#include "menu_inventory.hpp"
#include "menu_manual.hpp"
#include "menu_misc.hpp"
#include "dialog/script_question.hpp"
#include "menu_save.hpp"
#include "menu_tree.hpp"
#include "shop.hpp"
#include "options/menu_option.hpp"
#include "platform/input.hpp"
#include "save/save_slots.hpp"
#include "text/gametext.hpp"
#include "ui/journal_bestiary.hpp"
#include "ui/journal_chest.hpp"
#include "ui/journal_fishing.hpp"
#include "ui/menu_pointer.hpp"
#include "ui/name_mouse.hpp"
#include "weapon_buildup.hpp"

// The mouse in the game's menus. Each tick, ahead of the game's read of the pad, the screen that is
// open (the Register Name screen, or a page of the pause menu) takes the mouse as a pointer: what
// the pointer is over becomes the game's own cursor, a click a pad press the game reads, so the
// game's code does the rest. A screen with no handler leaves the mouse to the pad.

namespace dc::ui {

using namespace dc::game;
using namespace dc::battlemenu;
using namespace dc::dialog;
using namespace dc::options;
using namespace dc::save;
using namespace dc::text;

namespace {

struct Rect {
    int left;
    int top;
    int right;
    int bottom;

    [[nodiscard]] bool Contains(float x, float y) const { return x >= left && x < right && y >= top && y < bottom; }
};

// Which pause-menu screen is on, drawn since the last tick.
bool        g_battle_drawn = false;
MenuPointer g_save;
bool        g_save_open = false;

MenuPointer g_battle;

// As GetMenuModeMax: the Town ring adds Journal and Quit.
int RingIconCount() {
    return BtlMenuMode == BATTLE_MENU_MODE_DUNGEON ? 8 : 9;
}

// The row of one ring icon: its icon and the label beside it, where the brackets stand.
Rect RingRow(int icon) {
    float icon_x = 0.0f;
    float icon_y = 0.0f;
    battlemenu::BattleMenuIconPosition(icon, icon_x, icon_y);
    int left = static_cast<int>(icon_x) - 18;
    int top = static_cast<int>(icon_y) - 8;
    return Rect{left, top, left + 250, top + 34};
}

// Hit-test for ui::ConfirmModal's centred Yes (0) and No (1) buttons.
int ConfirmModalHit(float px, float py, int btn_y0 = 232) {
    constexpr int k_btn_w = 100;
    constexpr int k_btn_x = (640 - k_btn_w) / 2;
    constexpr int k_btn_h = 26;
    const int     btn_y1 = btn_y0 + k_btn_h + 6;

    if (px < k_btn_x - 14 || px >= k_btn_x + k_btn_w + 14) {
        return -1;
    }
    if (py >= btn_y0 - 4 && py < btn_y0 + k_btn_h + 2) {
        return 0;
    }
    if (py >= btn_y1 - 2 && py < btn_y1 + k_btn_h + 4) {
        return 1;
    }
    return -1;
}

// Hover and click on a confirmation modal's buttons, hit is the one under the pointer (-1 for none).
template <typename T>
void ConfirmModalAnswer(const MenuPointerTake &take, T *answer, int hit) {
    if (hit >= 0 && hit != *answer && take.moved) {
        *answer = static_cast<T>(hit);
        ComMenuSePlay(MENU_SOUND_CURSOR);
    }
    if ((take.clicked & 1) != 0 && hit >= 0) {
        *answer = static_cast<T>(hit);
        MenuPointerPress(kInputCross);
    } else if ((take.clicked & 2) != 0) {
        MenuPointerPress(kInputCircle);
    }
}

template <typename T>
void ConfirmModalMouse(const MenuPointerTake &take, T *answer, int btn_y0 = 232) {
    ConfirmModalAnswer(take, answer, take.pointing ? ConfirmModalHit(g_battle.x, g_battle.y, btn_y0) : -1);
}

// The bar of icons that opens the pause menu (and the Quit Game confirmation modal when active).
void RingMouse(const MenuPointerTake &take) {
    if (MenuWarningMsgFlag != 0) {
        // A warning is up: any click dismisses it, as Cross and Circle do.
        if (take.clicked != 0) {
            MenuPointerPress(kInputCross);
        }
        return;
    }
    if (BattleMenuQuitConfirmActive()) {
        // The modal says where its buttons are; their place moves with the length of its text.
        ConfirmModalAnswer(take, BattleMenuQuitConfirmChoicePtr(),
                           take.pointing ? BattleMenuQuitConfirmHit(g_battle.x, g_battle.y) : -1);
        return;
    }
    if (!take.pointing) {
        return;
    }
    int hit = -1;
    for (int icon = 0; icon < RingIconCount(); ++icon) {
        if (RingRow(icon).Contains(g_battle.x, g_battle.y)) {
            hit = icon;
        }
    }
    if (hit >= 0 && hit != MenuSelect[1] && (take.moved || (take.clicked & 1) != 0)) {
        MenuSelect[1] = hit;
        ComMenuSePlay(MENU_SOUND_CURSOR);
    }
    if ((take.clicked & 1) != 0) {
        if (hit >= 0) {
            MenuPointerPress(kInputCross);
        }
    } else if ((take.clicked & 2) != 0) {
        MenuPointerPress(kInputCircle);
    }
}

// A screen's control as a place to point at.
Rect RectOf(const node::Rect2 &place) {
    return {static_cast<int>(place.x), static_cast<int>(place.y), static_cast<int>(place.Right()), static_cast<int>(place.Bottom())};
}

// The YES and NO plates, one a little over the other.
struct YesNoPlaces {
    Rect yes;
    Rect no;
};

// Where game:yes_no's stand, for one at x and y.
constexpr YesNoPlaces YesNoAt(int x, int y) { return {{x, y, x + 0x60, y + 0x20}, {x, y + 0x1C, x + 0x60, y + 0x3C}}; }

// Returns 0 over Yes, 1 over No (which lies over Yes's foot), -1 elsewhere.
int YesNoHit(const YesNoPlaces &at, float px, float py) { return at.no.Contains(px, py) ? 1 : at.yes.Contains(px, py) ? 0 : -1; }

// Hover and click on a yes-or-no plate whose answer the game keeps in *answer (0 is Yes).
template <typename T>
void YesNoMouse(const MenuPointerTake &take, const YesNoPlaces &at, T *answer) {
    int hit = take.pointing ? YesNoHit(at, g_battle.x, g_battle.y) : -1;
    if (hit >= 0 && hit != *answer && take.moved) {
        *answer = static_cast<T>(hit);
        ComMenuSePlay(MENU_SOUND_CURSOR);
    }
    if ((take.clicked & 1) != 0 && hit >= 0) {
        *answer = static_cast<T>(hit);
        MenuPointerPress(kInputCross);
    } else if ((take.clicked & 2) != 0) {
        MenuPointerPress(kInputCircle);
    }
}

// The scroll bar of the personal board (the item board, the attachments board, the Georama board):
// arrows at its ends step a row, a press on the track takes hold of the thumb, which follows the
// pointer while the button is held.
struct ScrollPlaces {
    Rect up;
    Rect track;
    Rect down;
};

// On a board standing at (340, 120).
const ScrollPlaces kScroll = {{566, 124, 588, 142}, {566, 142, 588, 254}, {566, 254, 588, 272}};
bool               g_scroll_drag = false;

// Scrolls a board to top_row, and brings the cursor into the rows shown if it sat on the cells.
void ScrollBoardTo(PERSONAL_BOARD &board, int max, int top_row, bool follow) {
    int last_top = std::max(max / 5 - 4, 0);
    top_row = std::clamp(top_row, 0, last_top);
    if (top_row == board.top_row) {
        return;
    }
    board.top_row = top_row;
    if (follow && board.cursor_area == PERSONAL_BOARD_AREA_CELLS) {
        int row = board.cursor / 5;
        int column = board.cursor % 5;
        if (row < top_row) {
            board.cursor = top_row * 5 + column;
        } else if (row > top_row + 3) {
            board.cursor = (top_row + 3) * 5 + column;
        }
    }
}

// Returns true when the pointer is working the scroll bar.
bool BoardScrollBar(const MenuPointerTake &take, PERSONAL_BOARD &board, int max, bool follow, const ScrollPlaces &at = kScroll) {
    if ((take.held & 1) == 0) {
        g_scroll_drag = false;
    }
    if (!take.pointing) {
        return false;
    }
    float x = g_battle.x;
    float y = g_battle.y;
    if ((take.clicked & 1) != 0) {
        if (at.up.Contains(x, y)) {
            ScrollBoardTo(board, max, board.top_row - 1, follow);
            return true;
        }
        if (at.down.Contains(x, y)) {
            ScrollBoardTo(board, max, board.top_row + 1, follow);
            return true;
        }
        if (at.track.Contains(x, y)) {
            g_scroll_drag = true;
        }
    }
    if (g_scroll_drag) {
        int   last_top = std::max(max / 5 - 4, 0);
        float fraction = (y - at.track.top - 8.0f) / static_cast<float>(at.track.bottom - at.track.top - 16);
        ScrollBoardTo(board, max, static_cast<int>(std::lround(std::clamp(fraction, 0.0f, 1.0f) * last_top)), follow);
        return true;
    }
    return false;
}

// A wheel notch over a board scrolls it a row.
void BoardWheel(const MenuPointerTake &take, PERSONAL_BOARD &board, int max, bool follow) {
    ScrollBoardTo(board, max, board.top_row + (take.wheel < 0.0f ? 1 : -1), follow);
}

// The question asked before a held item is thrown away: dropped on empty ground, an item has nowhere
// to go, and the trash can is the game's own way to lose one.
struct Discard {
    bool active = false;
    int  answer = 1;
};

Discard g_discard;
bool    g_item_dragging = false;
int     g_item_drag_mode = -1;
int     g_item_drag_cursor = -1;
int     g_item_drag_area = -1;

node::GameScreen &DiscardScreen() {
    static node::GameScreen screen("game:discard_question");
    return screen;
}

// Where YES and NO stand.
YesNoPlaces DiscardAnswers() {
    return {RectOf(DiscardScreen().PlaceOf("discard_question/answers/yes_no/yes")), RectOf(DiscardScreen().PlaceOf("discard_question/answers/yes_no/no"))};
}

bool HoldingItem() { return BtlHaveItemPt != nullptr && BtlHaveItemPt->item_no >= ITEM_ATTACH_START; }

void AskToDiscard() {
    // Nor is it asked where there's nothing to ask it with: it would be answered unseen.
    if (IsEnableTrushThrow(BtlHaveItemPt->item_no) == 0 || DiscardScreen().Tree() == nullptr) {
        ComMenuSePlay(MENU_SOUND_REFUSE);
        return;
    }
    g_discard.active = true;
    g_discard.answer = 1;
    ComMenuSePlay(MENU_SOUND_CONFIRM);
}

void DiscardMouse(const MenuPointerTake &take) {
    if (!take.pointing || !HoldingItem()) {
        g_discard.active = false;
        return;
    }
    int hit = YesNoHit(DiscardAnswers(), g_battle.x, g_battle.y);
    if (hit >= 0 && hit != g_discard.answer && take.moved) {
        g_discard.answer = hit;
        ComMenuSePlay(MENU_SOUND_CURSOR);
    }
    if ((take.clicked & 1) != 0 && hit >= 0) {
        g_discard.active = false;
        if (hit == 0) {
            // Through the trash can, as the pad throws an item away.
            ItemMenuMode.mode = ITEM_MENU_BOARD;
            ItemMenuMode.board.cursor_area = PERSONAL_BOARD_AREA_TRASH;
            MenuPointerPress(kInputCross);
        } else {
            ComMenuSePlay(MENU_SOUND_REFUSE);
        }
    } else if ((take.clicked & 2) != 0) {
        g_discard.active = false;
        ComMenuSePlay(MENU_SOUND_REFUSE);
    }
}

// Leave Dungeon, Enter Divine Beast Cave, and Go Outside confirmation modals.
void MoveMouse(const MenuPointerTake &take) {
    if (MenuMove.state != MENU_MOVE_STATE_SELECT) {
        return;
    }
    switch (MenuMove.mode) {
        case MENU_MOVE_DUNGEON_ESCAPE:
        case MENU_MOVE_FIRST_DUNGEON:
        case MENU_MOVE_INTERIOR_OUT:
            ConfirmModalMouse(take, &MenuMove.cursor);
            break;
        default:
            // The world map is a pad affair for now.
            if ((take.clicked & 2) != 0) {
                MenuPointerPress(kInputCircle);
            }
            break;
    }
}

void SaveMouse() {
    bool open = SaveMenu.texture_ready != 0 && SaveMenu.key_no != SAVE_KEY_FADE_OUT &&
                SaveMenu.key_no != SAVE_KEY_FADE_IN;
    if (!open) {
        if (g_save_open) {
            g_save.Close();
            g_save_open = false;
        }
        return;
    }
    if (!g_save_open) {
        g_save.Open();
        g_save_open = true;
    }
    MenuPointerTake take = g_save.Take(320.0f, 240.0f);
    MenuPointerShow(&g_save);
    if ((take.clicked & 2) != 0) {
        MenuPointerPress(SaveMenu.key_no == SAVE_KEY_END_SAVE_ENDING ? kInputCross : kInputCircle);
        return;
    }
    bool slots = SaveMenu.key_no == SAVE_KEY_FILE_SELECT;
    if (slots) {
        int count = SaveSlotRows(SaveSlots, SaveMenu.access_kind == SAVE_ACCESS_SAVE);
        int selected = SaveSlotRow(SaveSlots, SaveMenu.file_no, SaveMenu.access_kind == SAVE_ACCESS_SAVE);
        if (take.pointing) {
            for (int row = 0; row < count; ++row) {
                const node::Rect2 board = SaveBoardArea(row);
                if (g_save.x >= board.x && g_save.x < board.Right() && g_save.y >= board.y && g_save.y < board.Bottom()) {
                    if (row != selected && take.moved) {
                        SaveMenu.file_no = SaveSlotFileAt(SaveSlots, row);
                        ComMenuSePlay(MENU_SOUND_CURSOR);
                    }
                    if ((take.clicked & 1) != 0) {
                        MenuPointerPress(kInputCross);
                    }
                    break;
                }
            }
        }
    } else {
        bool confirm = SaveMenu.key_no == SAVE_KEY_LOAD_DECIDE || SaveMenu.key_no == SAVE_KEY_SAVE_DECIDE ||
                       SaveMenu.key_no == SAVE_KEY_AFTER_ENDING;
        if (!take.pointing || (take.clicked & 1) == 0) {
            return;
        }
        const auto &mes = CommonMenuMes2;
        if (confirm) {
            // These are inline Cross/Yes and Circle/No prompts in a centred message,
            // not the dungeon's vertical yes/no plate. Follow the laid-out glyphs.
            for (int i = 0; i < mes.win_line_num; ++i) {
                const auto &line = mes.win_line[i];
                if (line.code != -0x2F8 && line.code != -0x2FA) {
                    continue;
                }
                float     left = mes.text_x + line.x;
                const int row_offset = mes.fukidashi == 0 && mes.centre_rows != 0
                                           ? (mes.char_height * (mes.rows - mes.text_rows)) >> 1
                                           : 0;
                float     top = mes.text_y + row_offset + line.y;
                float     right = mes.text_x + mes.text_width;
                for (int j = i + 1; j < mes.win_line_num && mes.win_line[j].y == line.y; ++j) {
                    if (mes.win_line[j].code == -0x2F8 || mes.win_line[j].code == -0x2FA) {
                        right = mes.text_x + mes.win_line[j].x;
                        break;
                    }
                }
                if (g_save.x >= left && g_save.x < right && g_save.y >= top && g_save.y < top + mes.char_height) {
                    MenuPointerPress(line.code == -0x2F8 ? kInputCross : kInputCircle);
                    break;
                }
            }
        } else if (SaveMenu.key_no == SAVE_KEY_END_SAVE || SaveMenu.key_no == SAVE_KEY_END_SAVE_ENDING ||
                   SaveMenu.key_no == SAVE_KEY_ALERT) {
            // Informational messages have no choice: a click anywhere acknowledges them.
            MenuPointerPress(kInputCross);
        }
    }
}

// The turntable of party members. The one at the front is the one the page acts on; a click on any
// other turns it to the front, a wheel notch turns one place.
int g_allies_turns = 0;

// The front member's panel, as the page's cursor frames it.
Rect AlliesFront() { return RectOf(AlliesScreen().PlaceOf("allies/member_cursor")); }

Rect AlliesFace(int place) {
    const node::Rect2 middle = AlliesScreen().PlaceOf("allies/turntable");
    float             angle = std::numbers::pi_v<float> + (PosAngle * static_cast<float>(place));
    int               x = static_cast<int>(middle.x + chara_r_long * std::cos(angle));
    int               y = static_cast<int>(middle.y + chara_r_long * std::sin(angle));
    return Rect{x, y, x + 90, y + 90};
}

void AlliesMouse(const MenuPointerTake &take) {
    if (MenuChara.state != MENU_CHARA_SELECT) {
        if (MenuChara.state != MENU_CHARA_TURN) {
            g_allies_turns = 0;
        }
        return;
    }
    // One place a turn, as the d-pad turns it; Up and Right bring the one behind round, Down and Left the next.
    if (g_allies_turns != 0) {
        MenuPointerPress(g_allies_turns > 0 ? kInputUp : kInputDown);
        g_allies_turns += g_allies_turns > 0 ? -1 : 1;
        return;
    }
    if (!take.pointing) {
        return;
    }
    if (take.wheel != 0.0f) {
        g_allies_turns = take.wheel > 0.0f ? 1 : -1;
        return;
    }
    if ((take.clicked & 1) != 0) {
        if (AlliesFront().Contains(g_battle.x, g_battle.y)) {
            MenuPointerPress(kInputCross);
            return;
        }
        for (const SYS_CHARA_INFO &member : SysChara) {
            int place = member.place;
            if (place != 0 && AlliesFace(place).Contains(g_battle.x, g_battle.y)) {
                // Up and Right move every place up one, so a member at place p needs 6 - p of them, or p Downs.
                g_allies_turns = place > 3 ? 6 - place : -place;
                return;
            }
        }
    } else if ((take.clicked & 2) != 0) {
        MenuPointerPress(kInputCircle);
    }
}

// A place in the item menu's scene, which says where each thing the pointer can be over is: what its cursor frames, and more.
Rect ItemPlace(std::string_view path) { return RectOf(ItemMenuScreen().PlaceOf(std::format("item_menu/{}", path))); }

// The arrows either side of what they turn, each the pointer's a little beyond its picture, wherever it has bobbed to.
struct ArrowPlaces {
    Rect left;
    Rect right;
};

ArrowPlaces ItemArrowPlaces(std::string_view path) {
    constexpr int kWidth = 34;
    const Rect    both = ItemPlace(path);
    const int     left = both.left - 4;
    const int     right = both.right + 4;
    return {{left, both.top - 6, left + kWidth, both.bottom + 6}, {right - kWidth, both.top - 6, right, both.bottom + 6}};
}

bool ItemPanelMode(int mode) {
    return mode == ITEM_MENU_QUICK_SLOTS || mode == ITEM_MENU_CHARA || mode == ITEM_MENU_WEAPON ||
           mode == ITEM_MENU_DEFENSE;
}

void ItemMouse(const MenuPointerTake &take) {
    if (ItemMenuMode.state == ITEM_MENU_STATE_POWERUP_CONFIRM) {
        YesNoMouse(take, {ItemPlace("question/powerup_question/answers/yes_no/yes"), ItemPlace("question/powerup_question/answers/yes_no/no")},
                   &ItemMenuMode.confirm);
        return;
    }
    if (ItemMenuMode.state != ITEM_MENU_STATE_IDLE) {
        if ((take.clicked & 2) != 0) {
            MenuPointerPress(kInputCircle);
        }
        return;
    }
    if (g_discard.active) {
        DiscardMouse(take);
        return;
    }
    if (!take.pointing) {
        return;
    }
    float           x = g_battle.x;
    float           y = g_battle.y;
    PERSONAL_BOARD &board = ItemMenuMode.board;
    bool            clicked = (take.clicked & 1) != 0;
    bool            act = take.moved || clicked;

    const ScrollPlaces scroll = {ItemPlace("board/item_board/scroll_bar/board_scroll_bar/up_area"),
                                 ItemPlace("board/item_board/scroll_bar/board_scroll_bar/travel_area"),
                                 ItemPlace("board/item_board/scroll_bar/board_scroll_bar/down_area")};
    const Rect         cells = ItemPlace("board/item_board/cell_area");

    if (BoardScrollBar(take, board, PersonalRetMax(board.page), ItemMenuMode.mode == ITEM_MENU_BOARD, scroll)) {
        return;
    }

    // The place the pointer is over, as the mode and cursor the game would be in with its hand there.
    int mode = -1;
    int cursor = board.cursor;
    int area = board.cursor_area;
    int tab = -1;
    int arrow = 0;
    for (int i = 0; i < 3; ++i) {
        if (ItemPlace(std::format("active_items/active_items/cursors/{}/cursor", i)).Contains(x, y)) {
            mode = ITEM_MENU_QUICK_SLOTS;
            cursor = i;
        }
    }
    if (ItemPlace("member/member_panel/weapon_cursor").Contains(x, y)) {
        mode = ITEM_MENU_WEAPON;
    } else if (ItemPlace("member/member_panel/defense_cursor").Contains(x, y)) {
        mode = ITEM_MENU_DEFENSE;
    } else if (ItemPlace("member/member_panel/member_cursor").Contains(x, y)) {
        mode = ITEM_MENU_CHARA;
    } else if (cells.Contains(x, y)) {
        // Five to a row, four rows.
        int column = static_cast<int>((x - static_cast<float>(cells.left)) / (static_cast<float>(cells.right - cells.left) / 5.0f));
        int row = static_cast<int>((y - static_cast<float>(cells.top)) / (static_cast<float>(cells.bottom - cells.top) / 4.0f));
        int index = (board.top_row + row) * 5 + column;
        if (index < PersonalRetMax(board.page)) {
            mode = ITEM_MENU_BOARD;
            area = PERSONAL_BOARD_AREA_CELLS;
            cursor = index;
        }
    } else if (ItemPlace("trash_can/trash_can/area").Contains(x, y)) {
        mode = ITEM_MENU_BOARD;
        area = PERSONAL_BOARD_AREA_TRASH;
    }
    for (int i = 0; i < 3; ++i) {
        if (ItemPlace(std::format("board/item_board/tabs/board_tabs/areas/{}/area", i)).Contains(x, y)) {
            tab = i;
        }
    }
    if (BtlMenuStatusPt->party_size > 1 && ItemPanelMode(ItemMenuMode.mode)) {
        const ArrowPlaces arrows = ItemArrowPlaces("member_arrows");
        if (arrows.left.Contains(x, y)) {
            arrow = -1;
        } else if (arrows.right.Contains(x, y)) {
            arrow = 1;
        }
    }
    if (!ItemPanelMode(ItemMenuMode.mode)) {
        const ArrowPlaces arrows = ItemArrowPlaces("board_arrows");
        if (arrows.left.Contains(x, y)) {
            arrow = -1;
        } else if (arrows.right.Contains(x, y)) {
            arrow = 1;
        }
    }

    if (take.wheel != 0.0f) {
        // Over the board it scrolls; elsewhere it turns the page or the party member.
        bool forward = take.wheel < 0.0f;
        if (cells.Contains(x, y)) {
            BoardWheel(take, board, PersonalRetMax(board.page), ItemMenuMode.mode == ITEM_MENU_BOARD);
        } else {
            MenuPointerPress(forward ? kInputR1 : kInputL1);
        }
        return;
    }

    if (mode >= 0 && act) {
        bool moved = mode != ItemMenuMode.mode || cursor != board.cursor ||
                     (mode == ITEM_MENU_BOARD && area != board.cursor_area);
        if (moved) {
            ItemMenuMode.mode = static_cast<short>(mode);
            board.cursor = cursor;
            board.cursor_area = area;
            ComMenuSePlay(MENU_SOUND_CURSOR);
        }
    }

    // An item picked up with the button held rides the pointer: let go over another place and it goes there,
    // over empty ground and the question about throwing it away comes up, over the same place and it stays held.
    if ((take.released & 1) != 0 && g_item_dragging) {
        g_item_dragging = false;
        if (HoldingItem()) {
            bool same = mode == g_item_drag_mode && cursor == g_item_drag_cursor && area == g_item_drag_area;
            if (mode >= 0 && !same) {
                MenuPointerPress(kInputCross);
            } else if (mode < 0 && tab < 0 && arrow == 0 && !scroll.track.Contains(x, y)) {
                AskToDiscard();
            }
        }
        return;
    }

    if (clicked) {
        if (mode >= 0) {
            if (!HoldingItem() && mode == ITEM_MENU_BOARD) {
                g_item_dragging = true;
                g_item_drag_mode = mode;
                g_item_drag_cursor = cursor;
                g_item_drag_area = area;
            }
            MenuPointerPress(kInputCross);
        } else if (HoldingItem() && tab < 0 && arrow == 0) {
            // Set down on empty ground.
            AskToDiscard();
        } else if (tab >= 0 || (arrow != 0 && !ItemPanelMode(ItemMenuMode.mode))) {
            // The page tabs and arrows work on the board's pages, as L1 and R1 do from the board.
            if (ItemPanelMode(ItemMenuMode.mode)) {
                ItemMenuMode.mode = ITEM_MENU_BOARD;
                board.cursor_area = PERSONAL_BOARD_AREA_CELLS;
                board.cursor = board.top_row * 5;
            }
            int steps = arrow;
            if (steps == 0) {
                int forward = (tab - board.page + 3) % 3;
                steps = forward == 2 ? -1 : forward;
            }
            if (steps > 0) {
                MenuPointerPress(kInputR1);
            } else if (steps < 0) {
                MenuPointerPress(kInputL1);
            }
        } else if (arrow != 0) {
            MenuPointerPress(arrow > 0 ? kInputR1 : kInputL1);
        }
    } else if ((take.clicked & 2) != 0) {
        MenuPointerPress(kInputCircle);
    }
}

// The Georama Parts page: the list of parts on the left, with a cell for the part and one for each
// of its six chips, and the board of chips the player holds on the right.
EDITPARTS_INFO *AtlaPartsInfo(int index) {
    int parts = CommonMenuAtoraInfo->GetNextParts(-1);
    int count = -1;
    while (parts != -1) {
        count++;
        if (index == count) {
            return CommonMenuAtoraInfo->GetPartsInfo(parts);
        }
        parts = CommonMenuAtoraInfo->GetNextParts(parts);
    }
    return nullptr;
}

// A place in the Georama parts' page's scene.
Rect AtlaPlace(std::string_view path) { return RectOf(GeoramaPartsScreen().PlaceOf(std::format("georama_parts/{}", path))); }

// Where the page's brackets stand for the part (cursor 0) and each chip (1 to 6), a little over each chip's.
Rect AtlaPartCell(int cursor) {
    node::Rect2 frame;
    GeoramaPartsCursor(ATORA_SIDE_BOARD, cursor, frame);
    const Rect at = RectOf(frame);
    return cursor == 0 ? at : Rect{at.left - 4, at.top - 4, at.right + 4, at.bottom + 4};
}

void AtlaMouse(const MenuPointerTake &take) {
    if (MenuAtoraSel.step != ATORA_STEP_RUN) {
        return;
    }
    if (!take.pointing) {
        return;
    }
    float           x = g_battle.x;
    float           y = g_battle.y;
    bool            clicked = (take.clicked & 1) != 0;
    MENU_ATORA_SEL &sel = MenuAtoraSel;
    int             mode = -1;
    int             cursor = -1;
    const Rect      board = AtlaPlace("board/georama_board/cell_area");

    if (board.Contains(x, y)) {
        int column = static_cast<int>((x - board.left) / 40);
        int row = static_cast<int>((y - board.top) / 40);
        mode = ATORA_SIDE_CHIP_LIST;
        cursor = (sel.board.top_row + row) * 5 + column;
        if (cursor >= PersonalRetMax(sel.board.page)) {
            mode = -1;
        }
    } else {
        EDITPARTS_INFO *info = AtlaPartsInfo(sel.board_pos);
        if (info != nullptr) {
            for (int c = 0; c <= 6; ++c) {
                // A chip's cell answers only where the part has a chip for it.
                if (c > 0 && info->elements[c - 1].id < 0) {
                    continue;
                }
                if (AtlaPartCell(c).Contains(x, y)) {
                    mode = ATORA_SIDE_BOARD;
                    cursor = c;
                }
            }
        }
    }

    if (BoardScrollBar(take, sel.board, PersonalRetMax(sel.board.page), sel.mode == ATORA_SIDE_CHIP_LIST)) {
        return;
    }
    if (take.wheel != 0.0f) {
        bool forward = take.wheel < 0.0f;
        if (board.Contains(x, y)) {
            BoardWheel(take, sel.board, PersonalRetMax(sel.board.page), sel.mode == ATORA_SIDE_CHIP_LIST);
        } else {
            if (sel.mode == ATORA_SIDE_BOARD) {
                sel.board.cursor = 0;
            }
            MenuPointerPress(forward ? kInputDown : kInputUp);
        }
        return;
    }

    if (mode >= 0 && (take.moved || clicked) && (sel.mode != mode || sel.board.cursor != cursor)) {
        sel.mode = mode;
        sel.board.cursor = cursor;
        sel.board.cursor_area = PERSONAL_BOARD_AREA_CELLS;
        ComMenuSePlay(MENU_SOUND_CURSOR);
    }
    if (clicked) {
        if (mode >= 0) {
            MenuPointerPress(kInputCross);
        } else if (GetAtoraMaxVillage() - 3 > 0) {
            // The arrows over the board turn to the next town's parts.
            const Rect left = AtlaPlace("left_arrow_area");
            const Rect right = AtlaPlace("right_arrow_area");
            if (left.Contains(x, y)) {
                MenuPointerPress(kInputL1);
            } else if (right.Contains(x, y)) {
                MenuPointerPress(kInputR1);
            }
        }
    } else if ((take.clicked & 2) != 0) {
        MenuPointerPress(kInputCircle);
    }
}

// The YES and NO of a question of the weapon menu's, where its scene puts them.
YesNoPlaces WeaponAnswers(std::string_view question) {
    const node::Rect2 at = WeaponMenuScreen().PlaceOf(std::format("weapon_menu/{}_answers", question));
    return YesNoAt(static_cast<int>(at.x), static_cast<int>(at.y));
}

// Where the game's brackets stand for a row of the tag board under the weapon (WeaponMenuDraw), or an
// empty rectangle where the page has no such row.
Rect WepTagRow(int page, int row) {
    const int rows = page == WEP_TAG_STATUS ? 6 : page == WEP_TAG_ELEMENT ? 5 : 10;
    if (row < 0 || row >= rows) {
        return {0, 0, 0, 0};
    }
    // As far down as the next row's frame, which a frame reaches over.
    Rect       at = RectOf(WeaponBoardRowPlace(page, row));
    const int  step = page != WEP_TAG_STATUS ? 24 : row < 2 ? 20 : 16;
    at.bottom = at.top + step;
    return at;
}

// The weapon page. WeaponMouse returns false in the modes the mouse does not handle, which leave it
// to the pad.
int g_weapon_chara_target = -1;

// The rows of the action dialog the cursor can be on, top to bottom: Equip, Attach, Element and Repair,
// then Level up, Break down and Build up where the weapon allows them. Gives how many.
int WeaponActionRows(std::span<int, 7> cursors) {
    int count = 0;
    for (int i = 0; i < 4; ++i) {
        cursors[count++] = i;
    }
    // The game's NowWeaponStatusValue: bit 1 is Level up, bit 2 Break down, bit 3 Build up.
    WEAPON_HAVE *weapon = &DngWepHavePt[static_cast<int>(WepMenu.weapon_slot)];
    int          options = 0;
    if (weapon->experience >= GetWeaponMaxExp(weapon) || GetNowItemNum(ITEM_POWERUP_POWDER, MenuItemPackPt) > 0) {
        options |= 2;
    }
    if (WeaponStatusBreakEnable(weapon) != 0) {
        options |= 4;
    }
    options |= 8;
    int build_up = 0;
    if (WeaponStatusBuildUp(weapon, build_up) <= 0 || GetNowWeaponAttachNum(weapon) != 0 || build_up <= 0) {
        // Build up is on offer only for a weapon with something to build up to.
        options &= ~0x10;
    }
    if (IsNotBuildUpWeapon(weapon->item_no) != 0) {
        options &= ~8;
    }
    for (int i = 1; i <= 3; ++i) {
        if ((options & (1 << i)) != 0) {
            cursors[count++] = i + 3;
        }
    }
    return count;
}

bool WeaponMouse(const MenuPointerTake &take) {
    bool clicked = (take.clicked & 1) != 0;
    switch (WepMenu.state) {
        case WEP_STATE_WARNING:
        case WEP_STATE_SCRAP_REFUSED:
        case WEP_STATE_LEVELUP_EFFECT:
        case WEP_STATE_STATUS_BREAK_EFFECT:
        case WEP_STATE_BUILDUP_EFFECT:
        case WEP_STATE_REPAIR_EFFECT:
            // A message or an effect that waits for a button.
            if (take.clicked != 0) {
                MenuPointerPress((take.clicked & 2) != 0 ? kInputCircle : kInputCross);
            }
            return true;
        case WEP_STATE_OPEN:
        case WEP_STATE_CLOSE:
        case WEP_STATE_CHARA_CHANGE:
        case WEP_STATE_EQUIP:
            return true;
        case WEP_STATE_IDLE:
            break;
        default:
            return false;
    }
    if (WepMenu.mode != WEP_MENU_LIST) {
        g_weapon_chara_target = -1;
    }
    float x = g_battle.x;
    float y = g_battle.y;

    switch (WepMenu.mode) {
        case WEP_MENU_LIST: {
            // Walking to the party member clicked on: one L1 or R1 a tick.
            if (g_weapon_chara_target >= 0) {
                if (WepMenu.chara == g_weapon_chara_target) {
                    g_weapon_chara_target = -1;
                } else {
                    int forward = (g_weapon_chara_target - WepMenu.chara + 6) % 6;
                    MenuPointerPress(forward <= 3 ? kInputR1 : kInputL1);
                    return true;
                }
            }
            if (!take.pointing) {
                return true;
            }
            if (take.wheel != 0.0f) {
                MenuPointerPress(take.wheel < 0.0f ? kInputRight : kInputLeft);
                return true;
            }
            if (clicked) {
                if (y < 120.0f && BtlMenuStatusPt->party_size > 1) {
                    // The row of faces: the one clicked comes to the front.
                    for (const SYS_CHARA_INFO &member : SysChara) {
                        int left = static_cast<int>(member.x);
                        if (member.chara != WepMenu.chara && x >= left && x < left + 100 && y >= 14.0f) {
                            g_weapon_chara_target = member.chara;
                        }
                    }
                } else if (y >= 130.0f && y < 280.0f) {
                    if (x >= 228.0f && x < 408.0f) {
                        MenuPointerPress(kInputCross);
                    } else if (x < 228.0f) {
                        MenuPointerPress(kInputLeft);
                    } else {
                        MenuPointerPress(kInputRight);
                    }
                }
            } else if ((take.clicked & 2) != 0) {
                MenuPointerPress(kInputCircle);
            }
            return true;
        }
        case WEP_MENU_ACTION: {
            if (!take.pointing) {
                return true;
            }
            std::array<int, 7> cursors{};
            int                count = WeaponActionRows(cursors);
            int                hit = -1;
            for (int k = 0; k < count; ++k) {
                if (RectOf(WeaponActionPlace(k)).Contains(x, y)) {
                    hit = cursors[k];
                }
            }
            if (hit >= 0 && hit != WepMenu.board.cursor && (take.moved || clicked)) {
                WepMenu.board.cursor = hit;
                ComMenuSePlay(MENU_SOUND_CURSOR);
            }
            if (take.wheel != 0.0f) {
                MenuPointerPress(take.wheel < 0.0f ? kInputDown : kInputUp);
            } else if (clicked) {
                if (hit >= 0) {
                    MenuPointerPress(kInputCross);
                }
            } else if ((take.clicked & 2) != 0) {
                MenuPointerPress(kInputCircle);
            }
            return true;
        }
        case WEP_MENU_ELEMENT: {
            if (!take.pointing) {
                return true;
            }
            int hit = -1;
            for (int e = 0; e < 5; ++e) {
                if (RectOf(WeaponElementPlace(e)).Contains(x, y)) {
                    hit = e;
                }
            }
            if (hit >= 0 && hit != WepMenu.element && (take.moved || clicked)) {
                WepMenu.element = static_cast<char>(hit);
                ComMenuSePlay(MENU_SOUND_CURSOR);
            }
            if (clicked) {
                if (hit >= 0) {
                    MenuPointerPress(kInputCross);
                }
            } else if ((take.clicked & 2) != 0) {
                MenuPointerPress(kInputCircle);
            }
            return true;
        }
        case WEP_MENU_BUILDUP_SELECT: {
            // The list of targets: a row under the pointer takes the cursor, a click picks it, the wheel scrolls.
            if (!take.pointing) {
                return true;
            }
            const int hit = BuildUpTargetAt(x, y);
            if (hit >= 0 && hit != WepMenu.board.cursor && (take.moved || clicked)) {
                WepMenu.board.cursor = hit;
                ComMenuSePlay(MENU_SOUND_CURSOR);
            }
            if (take.wheel != 0.0f) {
                MenuPointerPress(take.wheel < 0.0f ? kInputDown : kInputUp);
            } else if (clicked) {
                if (hit >= 0) {
                    MenuPointerPress(kInputCross);
                }
            } else if ((take.clicked & 2) != 0) {
                MenuPointerPress(kInputCircle);
            }
            return true;
        }
        case WEP_MENU_BUILDUP_PREVIEW:
            // A target's needs over the list: the wheel turns its pages as L1 and R1 do, a right click goes back.
            if (take.wheel != 0.0f) {
                MenuPointerPress(take.wheel < 0.0f ? kInputR1 : kInputL1);
            } else if ((take.clicked & 2) != 0) {
                MenuPointerPress(kInputCircle);
            }
            return true;
        case WEP_MENU_LEVELUP_CONFIRM:
        case WEP_MENU_BUILDUP_CONFIRM:
            YesNoMouse(take, WeaponAnswers("confirm"), &WepMenu.board.cursor);
            return true;
        case WEP_MENU_STATUS_BREAK_CONFIRM:
            YesNoMouse(take, WeaponAnswers("break"), &WepMenu.board.cursor);
            return true;
        case WEP_MENU_ATTACH_WEAPON:
        case WEP_MENU_ATTACH_SOCKETS:
        case WEP_MENU_ATTACH_TAGS:
        case WEP_MENU_ATTACH_BOARD: {
            // The attachment screen: the weapon's sockets on the left, the board of attachments on the right.
            if (!take.pointing) {
                return true;
            }
            PERSONAL_BOARD &board = WepMenu.board;
            int             holes = GetWeaponHoleNum(DngWepHavePt[static_cast<int>(WepMenu.weapon_slot)].item_no);
            int             mode = -1;
            int             cursor = board.cursor;
            int             area = board.cursor_area;
            const auto         place = [](std::string_view path) { return RectOf(WeaponMenuScreen().PlaceOf(std::format("weapon_menu/{}", path))); };
            const Rect         cells = place("board/item_board/cell_area");
            const ScrollPlaces scroll = {place("board/item_board/scroll_bar/board_scroll_bar/up_area"),
                                         place("board/item_board/scroll_bar/board_scroll_bar/travel_area"),
                                         place("board/item_board/scroll_bar/board_scroll_bar/down_area")};
            if (cells.Contains(x, y)) {
                int column = static_cast<int>((x - static_cast<float>(cells.left)) / (static_cast<float>(cells.right - cells.left) / 5.0f));
                int row = static_cast<int>((y - static_cast<float>(cells.top)) / (static_cast<float>(cells.bottom - cells.top) / 4.0f));
                int index = (board.top_row + row) * 5 + column;
                if (index < PersonalRetMax(BOARD_PAGE_ATTACH)) {
                    mode = WEP_MENU_ATTACH_BOARD;
                    area = PERSONAL_BOARD_AREA_CELLS;
                    cursor = index;
                }
            } else if (place("trash/trash_can/area").Contains(x, y)) {
                mode = WEP_MENU_ATTACH_BOARD;
                area = PERSONAL_BOARD_AREA_TRASH;
            } else if (WepMenu.sockets_enabled != 0) {
                for (int i = 0; i < holes; ++i) {
                    // The socket itself, which its frame stands 6 left of and 8 above.
                    const Rect frame = RectOf(WeaponSocketPlace(i));
                    if (Rect{frame.left + 6, frame.top + 8, frame.left + 46, frame.top + 50}.Contains(x, y)) {
                        mode = WEP_MENU_ATTACH_SOCKETS;
                        cursor = i;
                    }
                }
            }
            if (BoardScrollBar(take, board, PersonalRetMax(BOARD_PAGE_ATTACH), WepMenu.mode == WEP_MENU_ATTACH_BOARD, scroll)) {
                return true;
            }
            if (take.wheel != 0.0f) {
                if (cells.Contains(x, y)) {
                    BoardWheel(take, board, PersonalRetMax(BOARD_PAGE_ATTACH), WepMenu.mode == WEP_MENU_ATTACH_BOARD);
                }
                return true;
            }
            // The tag board under the weapon: its three tabs, and the rows of the one showing.
            int tag_tab = -1;
            for (int t = 0; t < 3; ++t) {
                if (RectOf(WeaponBoardTabPlace(t)).Contains(x, y)) {
                    tag_tab = t;
                }
            }
            int tag_row = -1;
            for (int r = 0; r < 10; ++r) {
                if (WepTagRow(WepMenu.tag_page, r).Contains(x, y)) {
                    tag_row = r;
                }
            }
            if (tag_row >= 0 && (take.moved || clicked) &&
                (WepMenu.mode != WEP_MENU_ATTACH_TAGS || WepMenu.tag_row != tag_row)) {
                WepMenu.mode = WEP_MENU_ATTACH_TAGS;
                WepMenu.tag_row = static_cast<char>(tag_row);
                ComMenuSePlay(MENU_SOUND_CURSOR);
            }
            if (clicked && tag_tab >= 0) {
                int steps = (tag_tab - WepMenu.tag_page + 3) % 3;
                if (steps == 1) {
                    MenuPointerPress(kInputR1);
                } else if (steps == 2) {
                    MenuPointerPress(kInputL1);
                }
                return true;
            }
            if (mode >= 0 && (take.moved || clicked)) {
                bool moved = mode != WepMenu.mode || cursor != board.cursor ||
                             (mode == WEP_MENU_ATTACH_BOARD && area != board.cursor_area);
                if (moved) {
                    WepMenu.mode = static_cast<short>(mode);
                    board.cursor = cursor;
                    board.cursor_area = area;
                    ComMenuSePlay(MENU_SOUND_CURSOR);
                }
            }
            if (clicked) {
                if (mode >= 0) {
                    MenuPointerPress(kInputCross);
                }
            } else if ((take.clicked & 2) != 0) {
                MenuPointerPress(kInputCircle);
            }
            return true;
        }
        default:
            return false;
    }
}

} // namespace

// The new journal categories and tracker use their displayed row positions.
void JournalPointer(const MenuPointerTake &take, float x, float y) {
    if ((take.clicked & 2) != 0) {
        MenuPointerPress(kInputCircle);
        return;
    }
    // A pack's page takes the mouse itself, as its controls do (Cancel above, from the right button).
    if (ManualMenu.mode == kManualModePack) {
        if (take.pointing) {
            JournalPackPagePointer(x, y, take.moved, take.clicked, take.released, take.wheel);
        }
        return;
    }
    // The bestiary and the fishing log are catalogues: their lists follow the hand themselves (ListView), the
    // wheel moves through them, and the page arrows turn the pages, as Georama's requests.
    if (ManualMenu.mode == kManualModeBestiary || ManualMenu.mode == kManualModeFishing) {
        int pressed = take.wheel > 0.0f ? kInputUp : take.wheel < 0.0f ? kInputDown : 0;
        if (pressed == 0 && take.pointing && (take.clicked & 1) != 0) {
            const int arrow = ManualMenu.mode == kManualModeBestiary ? journal_bestiary::PageArrowAt(x, y)
                                                                     : journal_fishing::PageArrowAt(x, y);
            pressed = arrow < 0 ? kInputLeft : arrow > 0 ? kInputRight : 0;
        }
        MenuPointerPress(pressed);
        return;
    }
    // The categories' wheel moves the choice, scrolling a list longer than the window.
    if (ManualMenu.mode == MANUAL_MODE_SELECT && ManualMenu.selection_level == -2 && take.wheel != 0.0f) {
        MenuPointerPress(take.wheel > 0.0f ? kInputUp : kInputDown);
        return;
    }
    if (!take.pointing || (take.clicked & 1) == 0) {
        return;
    }
    if (ManualMenu.mode == kManualModeChests) {
        journal_chest::HandlePointer(x, y);
    } else if (ManualMenu.mode == MANUAL_MODE_SELECT && ManualMenu.selection_level == -2) {
        if (x >= 135 && x < 355 && y >= 96 && y < 96 + (JournalCategoryShown() * 28)) {
            ManualMenu.category = JournalCategoryTop() + static_cast<int>((y - 96) / 28);
            MenuPointerPress(kInputCross);
        }
    } else if (ManualMenu.mode == MANUAL_MODE_SELECT && ManualMenu.selection_level == -1) {
        constexpr int counts[] = {5, 5, 4, 3};
        const auto   &text = CommonMenuMes3;
        if (ManualMenu.category >= 0 && ManualMenu.category < 4 && text.char_height > 0 &&
            x >= text.text_x && x < text.text_x + text.char_width * text.text_columns &&
            y >= text.text_y && y < text.text_y + counts[ManualMenu.category] * text.char_height) {
            ManualMenu.entry = static_cast<int>((y - text.text_y) / text.char_height);
            MenuPointerPress(kInputCross);
        }
    } else if (ManualMenu.mode == MANUAL_MODE_READING && x >= 0 && x < 640 && y >= 0 && y < 480) {
        MenuPointerPress(x < 160 ? kInputLeft : kInputCross);
    }
}

namespace {

void BattleMouse() {
    if (!g_battle.IsOpen()) {
        g_battle.Open();
    }
    MenuPointerShow(&g_battle);
    MenuPointerTake take = g_battle.Take(SysCur[0], SysCur[1]);

    switch (BattleMenuFlag) {
        case BTLMENU_STATE_MAIN:
            RingMouse(take);
            break;
        case BTLMENU_STATE_WEAPON:
            if (!WeaponMouse(take)) {
                MenuPointerShow(nullptr);
                g_battle.Close();
            }
            break;
        case BTLMENU_STATE_ITEM:
            ItemMouse(take);
            break;
        case BTLMENU_STATE_ATLA:
            AtlaMouse(take);
            break;
        case BTLMENU_STATE_ATLA_OPEN:
            // The Georama page never leaves its opening state; it runs once the page has slid in.
            if (BtlEffectFlag == BTLEFFECT_NONE) {
                AtlaMouse(take);
            }
            break;
        case BTLMENU_STATE_CHARA:
            AlliesMouse(take);
            break;
        case BTLMENU_STATE_MANUAL:
        case BTLMENU_STATE_MANUAL_OPEN:
            // Like Georama, the manual keeps its OPEN state after the slide finishes.
            if (BtlEffectFlag == BTLEFFECT_NONE) {
                JournalPointer(take, g_battle.x, g_battle.y);
            }
            break;
        case BTLMENU_STATE_MOVE:
            MoveMouse(take);
            break;
        default:
            if (BattleMenuFlag >= BTLMENU_STATE_ITEM_OPEN && BattleMenuFlag <= BTLMENU_STATE_MANUAL_CLOSE &&
                BattleMenuFlag != BTLMENU_STATE_ATLA_OPEN) {
                // A page sliding in or out: the pointer stays where it is, and clicks wait for the page.
                break;
            }
            // A page without a handler: the mouse goes back to the pad.
            MenuPointerShow(nullptr);
            g_battle.Close();
            break;
    }
}

} // namespace

void MenuMouseNoteBattleMenu() { g_battle_drawn = true; }

void MenuMouseUpdate() {
    MenuPointerClearPresses();
    MenuPointerShow(nullptr);
    bool battle = g_battle_drawn;
    g_battle_drawn = false;

    if (EventItemPointerUpdate() || FishingListPointerUpdate() || FloorSelectPointerUpdate() || dialog::ScriptQuestionPointerUpdate()) {
        g_battle.Abandon();
        g_save.Abandon();
        g_save_open = false;
        return;
    }

    bool save = SaveMenu.texture_ready != 0 && SaveMenu.key_no != SAVE_KEY_FADE_OUT;
    if (save) {
        g_battle.Abandon();
        if (MenuOptionOpen() || NameMouseOpen()) {
            g_save.Abandon();
            g_save_open = false;
        }
        SaveMouse();
        return;
    }
    if (g_save_open) {
        g_save.Close();
        g_save_open = false;
    }

    if (MenuOptionOpen()) {
        // The Options screen takes the mouse for itself (options/screen.cpp).
        g_battle.Abandon();
        return;
    }
    if (NameMouseOpen()) {
        g_battle.Close();
        NameMouseUpdate();
        return;
    }
    NameMouseRelease();

    if (DialogNpcMouseOpen()) {
        // A villager's conversation through the dialog framework (dialog_npc.cpp).
        g_battle.Close();
        DialogNpcMouseUpdate();
        return;
    }
    DialogNpcMouseRelease();

    if (EditMenuMouseOpen()) {
        // The Georama menu's pages on the UI framework (editmenu.cpp).
        g_battle.Close();
        EditMenuMouseUpdate();
        return;
    }
    EditMenuMouseRelease();

    if (battle && BattleMenuFlag != BTLMENU_STATE_EXIT && BattleMenuFlag != BTLMENU_STATE_APPEAR) {
        BattleMouse();
    } else {
        g_battle.Close();
    }
}

void MenuMouseDrawOverlay() {
    if ((BattleMenuFlag == BTLMENU_STATE_MANUAL || BattleMenuFlag == BTLMENU_STATE_MANUAL_OPEN) &&
        ManualMenu.mode == MANUAL_MODE_READING && g_battle.IsOpen() && g_battle.pointing) {
        DrawMenuObjectVibe(0, 0, 1, 0x40);
    }
    if (!g_discard.active) {
        return;
    }
    MenuTextureReload(BtlMenuReadBlock);

    node::GameScreen   &screen = DiscardScreen();
    node::ScreenValues &values = screen.Values();
    // Its window is as wide as the words need in each language, about its place, and the frame is about the answer.
    node::Control *const tree = screen.Tree();
    if (tree == nullptr) {
        return;
    }
    const node::Label *words = tree->Find<node::Label>("discard_question/question");
    const int          across = std::max(words != nullptr ? static_cast<int>(std::ceil(words->MinimumSize().x)) + 12 : 0, 176);
    const node::Rect2  window = screen.PlaceOf("discard_question/window_place");
    const node::Rect2  chosen = screen.PlaceOf(std::format("discard_question/answers/yes_no/{}_cursor", g_discard.answer == 0 ? "yes" : "no"));
    SetHelpWindowPixels(values, "window.", static_cast<int>(window.x) - (across + 48) / 2, static_cast<int>(window.y), across, 17, 0x80);
    SetYesNo(values, "answers.");
    SetCursorFrame(values, "cursor.frame.", chosen.x, chosen.y, static_cast<int>(chosen.w), static_cast<int>(chosen.h), 0, StayTex, 0x80);
    SetCursorHand(values, "cursor.hand.", static_cast<int>(SysCur[0]), static_cast<int>(SysCur[1]), 1, 0x40);
    DrawGameScreen(screen);
}

} // namespace dc::ui
